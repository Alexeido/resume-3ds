//! New versions of this program. Which is the last one, and where, is in the repository, in a file for each system:
//! metadata/linux.txt and metadata/windows.txt.
use crate::{engine, lang::{t, tf}, net, os, worker::why};
use std::io::{Cursor, Read, Write};

const REPO: &str = env!("APP_REPO");
/// "HEAD": the main branch. Through github.com, which still knows where it is if the repository changes its name.
const LATEST: &str = if cfg!(windows) { "raw/HEAD/metadata/windows.txt" } else { "raw/HEAD/metadata/linux.txt" };
const MAX: usize = 64 << 20;

/// This one.
pub fn mine() -> String {
    #[cfg(feature = "test-hooks")]
    if let Ok(v) = std::env::var("RESUME_VERSION") { return v; }
    env!("CARGO_PKG_VERSION").into()
}
fn number(v: &str) -> Option<[u32; 3]> {
    let n: Vec<u32> = v.split('.').map(|p| p.parse().ok().filter(|_| p.bytes().all(|b| b.is_ascii_digit()))).collect::<Option<_>>()?;
    n.try_into().ok()
}
pub fn newer(v: &str) -> bool { number(v) > number(&mine()) }

#[derive(Debug, PartialEq)]
struct Published { version: String, release: String, file: String, hash: String }

/// "version 0.1.6", "release v0.5.7" and "<SHA-256>  <file>", as sha256sum writes it.
fn parse(text: &str) -> Option<Published> {
    let field = |k: &str| text.lines().find_map(|l| l.strip_prefix(k)?.strip_prefix(' ')).map(|v| v.trim().to_owned());
    let plain = |s: &str| !s.is_empty() && s.bytes().all(|b| b.is_ascii_alphanumeric() || b".-_".contains(&b));
    let (hash, file) = text.lines().filter_map(|l| l.split_once("  ")).find(|(h, _)| h.len() == 64 && h.bytes().all(|b| b.is_ascii_hexdigit()))?;
    let p = Published { version: field("version")?, release: field("release")?, file: file.trim().into(), hash: hash.to_ascii_lowercase() };
    (number(&p.version).is_some() && plain(&p.release) && plain(&p.file)).then_some(p)
}
/// What there is to change to, if anything. Nobody is told who asks.
fn published() -> Result<Option<Published>, i32> {
    match net::download("github.com", &format!("/{REPO}/{LATEST}"), 65536, &mut |_, _| {})? {
        (200, b) => Ok(Some(parse(&String::from_utf8_lossy(&b)).ok_or(net::ERR_SERVER)?).filter(|p| newer(&p.version))),
        (404, _) => Ok(None),
        _ => Err(net::ERR_SERVER),
    }
}
pub fn look() -> Result<Option<String>, i32> { Ok(published()?.map(|p| p.version)) }

/// Downloads the last one, checks it and leaves it in the place of this one, which goes on running until it is opened
/// again. Says which one it was: there may be another since it was offered.
pub fn get(progress: &mut dyn FnMut(usize, usize)) -> Result<String, String> {
    let bad = || t("La descarga no ha llegado bien. Inténtalo de nuevo.");
    let p = published().map_err(why)?.ok_or_else(bad)?;
    let (status, b) = net::download("github.com", &format!("/{REPO}/releases/download/{}/{}", p.release, p.file), MAX, progress).map_err(why)?;
    if status != 200 || engine::sha256(&b) != p.hash { return Err(bad()); }
    let exe = unpack(&b).ok_or_else(bad)?;
    drop(b);
    put(&exe, &p.version).map_err(|e| tf("No se ha podido actualizar: {}", &[&e.to_string()]))?;
    Ok(p.version)
}

fn put(exe: &[u8], v: &str) -> std::io::Result<()> {
    let me = os::me()?;
    let new = me.with_file_name(if cfg!(windows) { "Resume-new.exe" } else { ".resume-new" });
    let r = (|| {
        let mut f = std::fs::File::create(&new)?;
        f.write_all(exe)?;
        f.sync_all()?;
        drop(f);
        os::runnable(&new)?;
        // One that can't even start here must not replace one that does.
        let said = os::quiet_command(&new.to_string_lossy()).arg("--version").env_remove("RESUME_VERSION").output()?;
        if String::from_utf8_lossy(&said.stdout).trim() != format!("Resume {v}") { return Err(std::io::Error::other(t("la versión nueva no funciona en este PC"))); }
        os::swap(&new, &me)
    })();
    if r.is_err() { let _ = std::fs::remove_file(&new); }
    r
}

/// The program, from inside its package.
#[cfg(windows)]
fn unpack(b: &[u8]) -> Option<Vec<u8>> {
    let mut z = zip::ZipArchive::new(Cursor::new(b)).ok()?;
    let name = z.file_names().find(|n| n.ends_with("/Resume.exe"))?.to_owned();
    let mut out = Vec::new();
    z.by_name(&name).ok()?.take(4 * MAX as u64).read_to_end(&mut out).ok()?;
    Some(out)
}
#[cfg(not(windows))]
fn unpack(b: &[u8]) -> Option<Vec<u8>> {
    let mut tar = Vec::new();
    flate2::read::GzDecoder::new(Cursor::new(b)).take(4 * MAX as u64).read_to_end(&mut tar).ok()?;
    let mut at = 0;
    loop {
        let head = tar.get(at..at + 512)?;
        let text = |r: std::ops::Range<usize>| std::str::from_utf8(head[r].split(|&c| c == 0).next().unwrap()).ok();
        let (name, size) = (text(0..100)?, usize::from_str_radix(text(124..136)?.trim(), 8).ok()?);
        if matches!(head[156], b'0' | 0) && name.ends_with("/resume") { return tar.get(at + 512..at + 512 + size).map(<[u8]>::to_vec); }
        at += 512 + size.next_multiple_of(512);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn versions() {
        assert!(newer("99.0.0") && !newer(&mine()) && !newer("0.0.1") && !newer("") && !newer("+9.0.0"));
        let h = "AB".repeat(32);
        let good = format!("version 0.1.10\r\nrelease v0.5.7\r\n{h}  a-1_x.zip\r\n");
        let p = parse(&good).unwrap();
        assert_eq!((&*p.version, &*p.release, &*p.file, p.hash), ("0.1.10", "v0.5.7", "a-1_x.zip", h.to_lowercase()));
        for (a, b) in [("0.1.10", "0.1"), ("version", "versions"), ("v0.5.7", "../../otro"), ("v0.5.7", ""), ("a-1_x", "a/b"), ("AB", "ZZ"), ("ABAB", "AB")] {
            assert_eq!(parse(&good.replacen(a, b, 1)), None, "{a} {b}");
        }
        assert_eq!(parse("<html>"), None);
        assert!(unpack(b"nada").is_none());
    }
    /// The ones that are published from here are well written.
    #[test]
    fn the_files() {
        for (text, system) in [(include_str!("../../metadata/linux.txt"), "linux"), (include_str!("../../metadata/windows.txt"), "windows")] {
            assert!(parse(text).unwrap().file.contains(system));
        }
    }
    /// With the real GitHub, which sends every download to another of its sites: cargo test -- --ignored
    #[test]
    #[ignore]
    fn the_real_one() {
        look().unwrap();
        let p = parse(if cfg!(windows) { include_str!("../../metadata/windows.txt") } else { include_str!("../../metadata/linux.txt") }).unwrap();
        let (status, b) = net::download("github.com", &format!("/{REPO}/releases/download/{}/{}", p.release, p.file), MAX, &mut |_, _| {}).unwrap();
        assert_eq!((status, engine::sha256(&b)), (200, p.hash));
        assert!(unpack(&b).is_some());
    }
}
