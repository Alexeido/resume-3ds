//! New versions of this program, from the releases of its repository on GitHub. They have a tag of their own, pc-v0.1.5,
//! and are never the repository's "latest": that one is what the consoles look at.
use crate::{engine, lang::{t, tf}, net, os, worker::why};
use std::io::{Cursor, Read, Write};

const REPO: &str = env!("APP_REPO");
const TAG: &str = "pc-v";
const SUMS: &str = "SHA256SUMS.txt";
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

fn package(v: &str) -> String { if cfg!(windows) { format!("resume-{v}-windows-x86_64.zip") } else { format!("resume-{v}-linux-x86_64.tar.gz") } }
fn file(v: &str, name: &str) -> String { format!("/{REPO}/releases/download/{TAG}{v}/{name}") }

fn newest(list: &[u8]) -> Option<String> {
    let list: serde_json::Value = serde_json::from_slice(list).ok()?;
    list.as_array()?.iter().filter_map(|r| r["ref"].as_str()?.strip_prefix("refs/tags/")?.strip_prefix(TAG)).filter(|v| number(v).is_some()).max_by_key(|v| number(v)).map(str::to_owned)
}
/// "<64 digits>  <file>", as sha256sum writes it.
fn sum(sums: &str, name: &str) -> Option<String> {
    sums.lines().filter_map(|l| l.trim_end().split_once(' ')).find(|(h, f)| h.len() == 64 && f.trim_start_matches([' ', '*']) == name).map(|(h, _)| h.to_ascii_lowercase())
}
/// What is published for this system, and its hash. None: nothing, or still going up.
fn hash(v: &str) -> Result<Option<String>, i32> {
    Ok(match net::download("github.com", &file(v, SUMS), 65536, &mut |_, _| {})? {
        (200, b) => sum(&String::from_utf8_lossy(&b), &package(v)),
        (404, _) => None,
        _ => return Err(net::ERR_SERVER),
    })
}
/// The version to change to, if there is any. Nobody is told who asks.
pub fn look() -> Result<Option<String>, i32> {
    let (status, list) = net::download("api.github.com", &format!("/repos/{REPO}/git/matching-refs/tags/{TAG}"), 1 << 20, &mut |_, _| {})?;
    if status != 200 { return Err(net::ERR_SERVER); }
    let Some(v) = newest(&list).filter(|v| newer(v)) else { return Ok(None) };
    Ok(hash(&v)?.map(|_| v))
}

/// Downloads it, checks it and leaves it in the place of this one, which goes on running until it is opened again.
pub fn get(v: &str, progress: &mut dyn FnMut(usize, usize)) -> Result<(), String> {
    let bad = || t("La descarga no ha llegado bien. Inténtalo de nuevo.");
    let want = hash(v).map_err(why)?.ok_or_else(bad)?;
    let (status, b) = net::download("github.com", &file(v, &package(v)), MAX, progress).map_err(why)?;
    if status != 200 || engine::sha256(&b) != want { return Err(bad()); }
    let exe = unpack(&b).ok_or_else(bad)?;
    drop(b);
    put(&exe, v).map_err(|e| tf("No se ha podido actualizar: {}", &[&e.to_string()]))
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
        let tags = br#"[{"ref":"refs/tags/pc-v0.1.9"},{"ref":"refs/tags/pc-v0.1.10"},{"ref":"refs/tags/pc-v0.2.0-beta"},{"ref":"refs/tags/pc-v1"},{"ref":"refs/tags/v9.9.9"}]"#;
        assert_eq!(newest(tags).as_deref(), Some("0.1.10"));
        assert_eq!(newest(b"[]"), None);
        assert_eq!(newest(b"<html>"), None);
        assert!(newer("99.0.0") && !newer(&mine()) && !newer("0.0.1") && !newer("") && !newer("+9.0.0"));
        let h = "AB".repeat(32);
        assert_eq!(sum(&format!("{h}  otro\n{h} *a.zip\r\n"), "a.zip"), Some(h.to_lowercase()));
        assert_eq!(sum("abc  a.zip\n", "a.zip"), None);
        assert!(unpack(b"nada").is_none());
    }
    /// With the real GitHub, which sends every download to another of its sites: cargo test -- --ignored
    #[test]
    #[ignore]
    fn the_real_one() {
        let (status, b) = net::download("github.com", &format!("/{REPO}/releases/latest/download/{SUMS}"), 65536, &mut |_, _| {}).unwrap();
        assert_eq!((status, sum(&String::from_utf8_lossy(&b), "Resume.cia").map(|h| h.len())), (200, Some(64)));
        assert_eq!(net::download("github.com", &file("0.0.0", SUMS), 65536, &mut |_, _| {}).unwrap().0, 404);
        look().unwrap();
    }
}
