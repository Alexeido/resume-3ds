//! The emulator: where its things are, which games it has, and which one is open right now.
use crate::ncch;
use std::collections::{HashMap, HashSet, VecDeque};
use std::fs::{self, File};
use std::path::{Path, PathBuf};
use std::time::UNIX_EPOCH;

pub const ZEROS: &str = "00000000000000000000000000000000";
pub const FAMILY: [&str; 3] = ["azahar", "lime3ds", "citra"];

#[derive(Clone, Debug, PartialEq)]
pub struct Emu {
    pub name: String,
    pub user: PathBuf, // its folder
    pub sdmc: PathBuf,
    pub ini: Option<PathBuf>,
}

/// The usual places, the most used first. `extra`: one picked by hand.
pub fn find() -> Vec<Emu> {
    let mut out: Vec<Emu> = Vec::new();
    for (name, user, conf) in crate::os::emulators() {
        if let Some(mut e) = at(&user, conf.as_deref()) { if !out.iter().any(|o| o.user == e.user) { e.name = name.into(); out.push(e); } }
    }
    let saves = |e: &Emu| fs::read_dir(titles(&e.sdmc)).map_or(0, |d| d.count());
    out.sort_by_key(|e| std::cmp::Reverse(saves(e))); // stable: with a tie, Azahar goes first
    out
}

/// An emulator whose folder is `user` (or, for a portable one, the folder with the program).
pub fn at(user: &Path, conf: Option<&Path>) -> Option<Emu> {
    let user = if user.join("user").is_dir() && !user.join("sdmc").is_dir() { user.join("user") } else { user.to_path_buf() };
    let ini = [conf.map(|c| c.join("qt-config.ini")), Some(user.join("config/qt-config.ini"))].into_iter().flatten().find(|p| p.is_file());
    let set = ini.as_deref().map(settings).unwrap_or_default();
    let custom = (set.get("use_custom_storage").map(String::as_str) == Some("true")).then(|| set.get("sdmc_directory")).flatten().filter(|s| !s.is_empty());
    let sdmc = custom.map(PathBuf::from).unwrap_or_else(|| user.join("sdmc"));
    if !sdmc.is_dir() && ini.is_none() { return None; }
    let low = user.to_string_lossy().to_lowercase();
    let name = if low.contains("lime") { "Lime3DS" } else if low.contains("citra") { "Citra" } else { "Azahar" };
    Some(Emu { name: name.into(), user, sdmc, ini })
}

/// qt-config.ini, with the names of the keys without their section.
fn settings(p: &Path) -> HashMap<String, String> {
    let Ok(b) = fs::read(p) else { return HashMap::new() };
    String::from_utf8_lossy(&b).lines().filter_map(|l| l.split_once('=')).map(|(k, v)| (k.trim().to_owned(), unquote(v.trim()))).collect()
}
fn unquote(v: &str) -> String { // as QSettings writes it
    let v = v.strip_prefix('"').and_then(|v| v.strip_suffix('"')).unwrap_or(v);
    let (mut out, mut c) = (String::new(), v.chars().peekable());
    while let Some(ch) = c.next() {
        if ch != '\\' { out.push(ch); continue; }
        match c.next() {
            Some('x') => {
                let mut n = 0;
                while let Some(d) = c.peek().and_then(|c| c.to_digit(16)) { n = (n << 4 | d) & 0x1F_FFFF; c.next(); }
                out.extend(char::from_u32(n));
            }
            Some('n') => out.push('\n'),
            Some('t') => out.push('\t'),
            Some(o) => out.push(o),
            None => {}
        }
    }
    out
}

pub fn titles(sdmc: &Path) -> PathBuf { sdmc.join("Nintendo 3DS").join(ZEROS).join(ZEROS).join("title/00040000") }
pub fn title_dir(sdmc: &Path, tid: u64) -> PathBuf { titles(sdmc).join(format!("{:08x}", tid as u32)) }

#[derive(Clone, Default, Debug)]
pub struct Title {
    pub info: ncch::Info,
    pub file: Option<PathBuf>, // the game itself; None: there is only its save
    pub save: bool,
}

/// What each file was the last time, so as not to open them all every time.
pub type Seen = HashMap<PathBuf, (u64, u64, Option<ncch::Info>)>;

fn look(p: &Path, seen: &mut Seen) -> Option<ncch::Info> {
    let m = fs::metadata(p).ok()?;
    let when = m.modified().ok()?.duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs());
    if let Some((s, w, i)) = seen.get(p) { if (*s, *w) == (m.len(), when) { return i.clone(); } }
    let info = File::open(p).ok().and_then(ncch::read);
    seen.insert(p.to_path_buf(), (m.len(), when, info.clone()));
    info
}

pub fn is_game(tid: u64) -> bool { tid >> 32 == 0x0004_0000 && tid != 0x0004_0000_005A_5D00 }

/// `own`: folders chosen in Resume. `loose`: games that aren't in any folder.
pub fn library(e: &Emu, own: &[PathBuf], loose: &[PathBuf], seen: &mut Seen) -> HashMap<u64, Title> {
    let mut out: HashMap<u64, Title> = HashMap::new();
    let mut add = |info: ncch::Info, file: PathBuf| {
        if !is_game(info.tid) { return; }
        let t = out.entry(info.tid).or_default();
        if t.file.is_none() || (t.info.icon.is_none() && info.icon.is_some()) { t.file = Some(file); t.info = info; }
    };
    // Installed ones.
    for d in fs::read_dir(titles(&e.sdmc)).into_iter().flatten().flatten() {
        let Some(tid) = d.file_name().to_str().and_then(|n| u32::from_str_radix(n, 16).ok()).map(|l| 0x0004_0000_0000_0000 | l as u64) else { continue };
        for f in fs::read_dir(d.path().join("content")).into_iter().flatten().flatten() {
            if f.path().extension().is_some_and(|x| x == "app") {
                if let Some(i) = look(&f.path(), seen).filter(|i| i.tid == tid) { add(i, f.path()); }
            }
        }
    }
    for d in walk(e, own) {
        for f in fs::read_dir(d).into_iter().flatten().flatten() {
            let p = f.path();
            let ext = p.extension().map(|x| x.to_string_lossy().to_lowercase()).unwrap_or_default();
            if ["3ds", "cci", "cxi", "app", "zcci", "zcxi"].contains(&ext.as_str()) && p.is_file() { if let Some(i) = look(&p, seen) { add(i, p); } }
        }
    }
    for p in loose { if let Some(i) = look(p, seen) { add(i, p.clone()); } }
    // Saves, whether or not we know where the game is.
    for d in fs::read_dir(titles(&e.sdmc)).into_iter().flatten().flatten() {
        let Some(low) = d.file_name().to_str().and_then(|n| u32::from_str_radix(n, 16).ok()) else { continue };
        let tid = 0x0004_0000_0000_0000 | low as u64;
        let save = d.path().join("data/00000001");
        if is_game(tid) && fs::read_dir(save).is_ok_and(|mut d| d.next().is_some()) {
            let t = out.entry(tid).or_default();
            t.info.tid = tid;
            t.save = true;
        }
    }
    out
}

/// The folders with games that the emulator lists, and whether it looks inside the ones they have. It only writes them
/// down when it opens a game or is closed: until then, one just added there isn't known here.
pub fn listed(e: &Emu) -> Vec<(PathBuf, bool)> {
    let set = e.ini.as_deref().map(settings).unwrap_or_default();
    let mut out: Vec<(PathBuf, bool)> = set.iter().filter_map(|(k, v)| {
        let n = k.strip_prefix("Paths\\gamedirs\\")?.strip_suffix("\\path")?;
        Path::new(v).is_absolute().then(|| (PathBuf::from(v), set.get(&format!("Paths\\gamedirs\\{n}\\deep_scan")).is_some_and(|d| d == "true")))
    }).collect();
    out.sort();
    out
}
/// Every folder where there may be games, nearest first. Many people have each game in a folder of its own and open it
/// by hand, so the ones inside are looked at even if the emulator isn't told to. With a limit: someone may choose a whole disk.
fn walk(e: &Emu, own: &[PathBuf]) -> Vec<PathBuf> {
    let mut left: VecDeque<(PathBuf, u32)> = own.iter().map(|p| (p.clone(), 8)).chain(listed(e).into_iter().map(|(p, deep)| (p, if deep { 8 } else { 2 }))).collect();
    let (mut been, mut out) = (HashSet::new(), Vec::new());
    while let Some((d, deep)) = left.pop_front() {
        if out.len() >= 2000 { break; }
        if !been.insert(d.clone()) { continue; }
        if deep > 0 { left.extend(fs::read_dir(&d).into_iter().flatten().flatten().map(|f| f.path()).filter(|p| p.is_dir()).map(|p| (p, deep - 1))); }
        out.push(d);
    }
    out
}

// ---- Which game is open ----

#[derive(Clone, Default, Debug, PartialEq)]
pub struct Running {
    pub emulator: bool,
    pub games: HashSet<u64>,
    pub unsure: bool,            // it has something open that we can't tell what it is: better touch nothing
    pub program: Option<String>, // how it was started, to be able to do it too
    pub files: HashMap<u64, PathBuf>, // where each of those games is
    pub pids: Vec<u32>,          // the processes that have something open
}
impl Running {
    /// What one process has open, added to the rest.
    pub fn join(&mut self, one: Running, pid: u32) {
        if one.unsure || !one.games.is_empty() { self.pids.push(pid); }
        self.emulator |= one.emulator;
        self.unsure |= one.unsure;
        self.games.extend(one.games);
        self.files.extend(one.files);
        if one.program.is_some() { self.program = one.program; }
    }
    pub fn blocks(&self, tid: u64) -> bool { self.unsure || self.games.contains(&tid) }
    /// A file the emulator has open. `real`: its name, which `p` may not be.
    pub fn has_open(&mut self, p: &Path, real: impl Fn() -> PathBuf) {
        match File::open(p).ok().and_then(ncch::title_id) {
            Some(tid) if is_game(tid) => { self.games.insert(tid); self.files.entry(tid).or_insert_with(real); }
            Some(_) => {} // an update, or something of the system
            None => {
                let to = real().to_string_lossy().to_lowercase();
                // Homebrew without a number, or a kind of file from a version newer than us.
                if [".3dsx", ".elf", ".axf", ".3ds", ".cci", ".cxi", ".zcci", ".zcxi"].iter().any(|x| to.ends_with(x)) { self.unsure = true; }
            }
        }
    }
}
/// Which of its windows is the main one, the one that asks before closing and saves its settings: the emulator may have
/// others for the game, with the same title and something else behind.
pub fn main_window<W>(all: Vec<(W, String)>) -> Option<W> {
    all.into_iter().filter(|(_, t)| FAMILY.iter().any(|f| t.to_lowercase().starts_with(f))).min_by_key(|(_, t)| t.matches(" | ").count()).map(|w| w.0)
}
/// By the name of its process or its file. The server for playing in groups isn't one.
pub fn is_emulator(name: &str) -> bool {
    let n = name.trim().to_lowercase();
    FAMILY.iter().any(|f| n.starts_with(f)) && !["room", "install", "setup"].iter().any(|x| n.contains(x))
}

/// Whether what we have noted as the emulator's program is still there.
pub fn runs(program: &str) -> bool { program.starts_with("flatpak:") || Path::new(program).is_file() }

/// Where a new game would show up: each folder, down to where the emulator looks, and its settings.
pub fn places(e: &Emu, own: &[PathBuf]) -> Vec<PathBuf> {
    let mut out: Vec<PathBuf> = e.ini.iter().cloned().collect();
    out.push(titles(&e.sdmc));
    for d in fs::read_dir(titles(&e.sdmc)).into_iter().flatten().flatten() { out.extend([d.path(), d.path().join("content")]); }
    out.extend(walk(e, own));
    out
}
/// Changes when something in those places does. Files that couldn't be read count too: they may be half copied.
pub fn stamp(places: &[PathBuf], seen: &Seen) -> u64 {
    use std::hash::{Hash, Hasher};
    let mut h = std::hash::DefaultHasher::new();
    let mut add = |p: &Path, len: bool| fs::metadata(p).ok().map(|m| (m.modified().ok(), if len { m.len() } else { 0 })).hash(&mut h);
    for p in places { add(p, false); }
    let mut odd: Vec<&PathBuf> = seen.iter().filter(|(_, s)| s.2.is_none()).map(|(p, _)| p).collect();
    odd.sort();
    for p in odd { add(p, true); }
    h.finish()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn finds_games_and_saves() {
        let d = std::env::temp_dir().join(format!("resume-lib-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        let roms = d.join("mis juegos ñ");
        fs::create_dir_all(roms.join("sub/1/2")).unwrap();
        fs::create_dir_all(d.join("e/config")).unwrap();
        fs::write(roms.join("a.cxi"), ncch::tests::game(0x0004000000055D00, "X", 1)).unwrap();
        fs::write(roms.join("sub/1/2/b.CXI"), ncch::tests::game(0x000400000011C400, "OR", 1)).unwrap();
        fs::write(roms.join("nada.txt"), "x").unwrap();
        let ini = |deep: &str| format!("[UI]\nPaths\\gamedirs\\1\\path=INSTALLED\nPaths\\gamedirs\\2\\path=\"{}\"\nPaths\\gamedirs\\2\\deep_scan={deep}\n", roms.display().to_string().replace('\\', "/"));
        fs::write(d.join("e/config/qt-config.ini"), ini("false")).unwrap();
        let sd = d.join("e/sdmc");
        fs::create_dir_all(title_dir(&sd, 0x0004000000033500).join("data/00000001")).unwrap();
        fs::write(title_dir(&sd, 0x0004000000033500).join("data/00000001/main"), "s").unwrap();
        fs::create_dir_all(title_dir(&sd, 0x0004000000033600).join("data/00000001")).unwrap(); // empty: as if it weren't there
        let e = at(&d.join("e"), None).unwrap();
        let mut seen = Seen::new();
        let l = library(&e, &[], &[], &mut seen);
        let mut ids: Vec<_> = l.keys().copied().collect();
        ids.sort();
        assert_eq!(ids, [0x0004000000033500, 0x0004000000055D00]);
        assert!(l[&0x0004000000033500].save && l[&0x0004000000033500].file.is_none());
        fs::write(d.join("e/config/qt-config.ini"), ini("true")).unwrap();
        let e = at(&d.join("e"), None).unwrap();
        assert_eq!(library(&e, &[], &[], &mut seen).len(), 3);
        // Chosen in Resume: to the bottom, whatever the emulator does, and without repeating.
        fs::write(d.join("e/config/qt-config.ini"), ini("false")).unwrap();
        let e = at(&d.join("e"), None).unwrap();
        assert_eq!(listed(&e), [(roms.clone(), false)]);
        let own = [roms.clone()];
        let l = library(&e, &own, &[], &mut seen);
        assert_eq!(l[&0x000400000011C400].file, Some(roms.join("sub/1/2/b.CXI")));
        let p = places(&e, &own);
        assert_eq!(p.iter().filter(|p| **p == roms).count(), 1);
        // Only the game, and what isn't there any more.
        assert!(library(&e, &[], &[roms.join("sub/1/2/b.CXI"), roms.join("no.cxi")], &mut seen)[&0x000400000011C400].file.is_some());
        fs::write(d.join("e/config/qt-config.ini"), ini("true")).unwrap();
        let e = at(&d.join("e"), None).unwrap();
        // A game that arrives little by little, in a folder inside another.
        let (at_first, all) = (places(&e, &[]), ncch::tests::game(0x000400000011C500, "AS", 1));
        let before = stamp(&at_first, &seen);
        assert_eq!(before, stamp(&at_first, &seen));
        fs::write(roms.join("sub/1/2/c.cxi"), &all[..0x90]).unwrap();
        let half = stamp(&at_first, &seen);
        assert_ne!(before, half);
        assert_eq!(library(&e, &[], &[], &mut seen).len(), 3);
        let half = (stamp(&at_first, &seen), half).0;
        fs::write(roms.join("sub/1/2/c.cxi"), &all).unwrap();
        assert_ne!(half, stamp(&at_first, &seen));
        assert_eq!(library(&e, &[], &[], &mut seen).len(), 4);
        // Its SD card somewhere else.
        fs::write(d.join("e/config/qt-config.ini"), format!("use_custom_storage=true\nsdmc_directory={}/otra/\n", d.display().to_string().replace('\\', "/"))).unwrap();
        assert_eq!(at(&d.join("e"), None).unwrap().sdmc, d.join("otra/"));
        let _ = fs::remove_dir_all(&d);
    }
    #[test]
    fn the_main_window() {
        let w = |l: &[&str]| main_window(l.iter().enumerate().map(|(i, t)| (i, t.to_string())).collect());
        assert_eq!(w(&["Default IME", "Azahar 2127 | Zelda | Primary Window", "Azahar 2127 | Zelda"]), Some(1 + 1));
        assert_eq!(w(&["Azahar 2127"]), Some(0));
        assert_eq!(w(&["otra", ""]), None);
    }
    #[test]
    fn qt_strings() {
        assert_eq!(unquote("\"C:\\\\a b\""), "C:\\a b");
        assert_eq!(unquote("/home/\\xf1u"), "/home/ñu");
    }
}
