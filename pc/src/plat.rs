//! common/plat.h for a computer: where the engine's files and the emulator's saves are. The engine only uses one
//! thread, and so does all of this.
use crate::{azahar, vault};
use std::collections::{HashMap, HashSet};
use std::ffi::{CStr, c_char, c_int};
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::sync::Mutex;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering::Relaxed};

const PL_OK: c_int = 0;
const PL_NOSAVE: c_int = 1;
const PL_BUSY: c_int = 2;
const PL_ERR: c_int = 3;
const NAME_MAX: usize = 262;
const ENGINE: &str = "/3ds/SaveSync"; // what the engine believes its folder is called
const TOKENS: &str = "/3ds/SaveSync/github.txt";

#[derive(Default)]
pub struct Plat {
    pub data: PathBuf,
    pub emu: Option<azahar::Emu>,
    pub titles: HashMap<u64, azahar::Title>,
    pub names: HashMap<u64, String>,
    pub played: HashMap<u64, u32>,
    pub news: Vec<(u64, c_int)>,
    pub all: bool,            // also the saves of games that are not here
    pub early: HashSet<u64>,  // saves put here before their game
    held: Option<u64>,
    open: HashMap<u64, Open>,
    next: u64,
}
struct Open { tid: u64, base: PathBuf, staging: Option<PathBuf> }

pub static PLAT: Mutex<Option<Plat>> = Mutex::new(None);
pub static LIVE: AtomicBool = AtomicBool::new(false); // the save of an open game may be read (never written)
pub static EPOCH: AtomicU32 = AtomicU32::new(1);
pub static MOVED: AtomicU32 = AtomicU32::new(0); // saves uploaded or downloaded

pub fn with<T>(f: impl FnOnce(&mut Plat) -> T) -> T { f(PLAT.lock().unwrap_or_else(|e| e.into_inner()).get_or_insert_default()) }

/// Local time, as the console's clock has it: the account converts it by itself.
pub fn now() -> u32 { local(chrono::Local::now()) }
fn local(t: chrono::DateTime<chrono::Local>) -> u32 { t.naive_local().and_utc().timestamp().try_into().unwrap_or(0) }

fn text(p: *const c_char) -> String { unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned() }
fn mine(p: &str) -> PathBuf { with(|s| s.data.join(p.strip_prefix(ENGINE).unwrap_or(p).trim_start_matches('/'))) }

// ---- Files. GitHub's permission never goes through the disk: vault.rs keeps it ----

enum Handle { File(File), Tokens { data: Vec<u8>, write: Option<String> } }
static TOKENS_NEW: Mutex<Vec<u8>> = Mutex::new(Vec::new());

fn give(h: Handle) -> usize { Box::into_raw(Box::new(h)) as usize }
fn handle<'a>(f: usize) -> &'a mut Handle { unsafe { &mut *(f as *mut Handle) } }

#[unsafe(no_mangle)]
extern "C" fn plExists(path: *const c_char) -> bool { mine(&text(path)).exists() }

#[unsafe(no_mangle)]
unsafe extern "C" fn plOpenRead(path: *const c_char, f: *mut usize, size: *mut u32) -> bool {
    let p = text(path);
    let (h, n) = if p == TOKENS {
        let Some(t) = vault::get() else { return false };
        let n = t.len() as u64;
        (Handle::Tokens { data: t.into_bytes(), write: None }, n)
    } else {
        let Ok(h) = File::open(mine(&p)) else { return false };
        let n = h.metadata().map_or(u64::MAX, |m| m.len());
        (Handle::File(h), n)
    };
    let Ok(n) = u32::try_from(n) else { return false };
    unsafe { *size = n; *f = give(h); }
    true
}
#[unsafe(no_mangle)]
unsafe extern "C" fn plOpenWrite(path: *const c_char, f: *mut usize) -> bool {
    let p = text(path);
    let h = if p.starts_with(TOKENS) { Handle::Tokens { data: Vec::new(), write: Some(p) } } else {
        let to = mine(&p);
        let _ = fs::create_dir_all(to.parent().unwrap_or(Path::new("/")));
        match File::create(to) { Ok(h) => Handle::File(h), Err(_) => return false }
    };
    unsafe { *f = give(h) };
    true
}
#[unsafe(no_mangle)]
unsafe extern "C" fn plRead(f: usize, off: u32, buf: *mut u8, len: u32) -> bool {
    if len == 0 { return true; }
    let buf = unsafe { std::slice::from_raw_parts_mut(buf, len as usize) };
    match handle(f) {
        Handle::File(h) => h.seek(SeekFrom::Start(off as u64)).is_ok() && h.read_exact(buf).is_ok(),
        Handle::Tokens { data, .. } => data.get(off as usize..off as usize + buf.len()).map(|d| buf.copy_from_slice(d)).is_some(),
    }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn plWrite(f: usize, off: u32, buf: *const u8, len: u32) -> bool {
    if len == 0 { return true; }
    let buf = unsafe { std::slice::from_raw_parts(buf, len as usize) };
    match handle(f) {
        Handle::File(h) => h.seek(SeekFrom::Start(off as u64)).is_ok() && h.write_all(buf).is_ok(),
        Handle::Tokens { data, .. } => { data.truncate(off as usize); data.extend_from_slice(buf); true }
    }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn plClose(f: usize) -> bool {
    match *unsafe { Box::from_raw(f as *mut Handle) } {
        Handle::File(h) => match h.metadata() {
            Ok(m) if m.permissions().readonly() => true,
            _ => h.sync_all().is_ok() || h.sync_data().is_ok(), // read-only handles can be synced too
        },
        Handle::Tokens { data, write: Some(p) } if p == TOKENS => vault::set(&String::from_utf8_lossy(&data)),
        Handle::Tokens { data, write: Some(_) } => { *TOKENS_NEW.lock().unwrap() = data; true }
        Handle::Tokens { .. } => true,
    }
}
#[unsafe(no_mangle)]
extern "C" fn plDelete(path: *const c_char) -> bool {
    let path = text(path);
    if path == TOKENS { vault::forget(); return true; }
    fs::remove_file(mine(&path)).is_ok()
}
#[unsafe(no_mangle)]
extern "C" fn plRename(from: *const c_char, to: *const c_char) -> bool {
    let (from, to) = (text(from), text(to));
    if to == TOKENS {
        let t = std::mem::take(&mut *TOKENS_NEW.lock().unwrap());
        return vault::set(&String::from_utf8_lossy(&t));
    }
    crate::os::rename(&mine(&from), &mine(&to)).is_ok()
}

// ---- Saves ----

fn free(tid: u64) -> bool {
    let r = crate::os::running();
    if r.blocks(tid) { crate::log(&format!("{tid:016X}: el juego esta abierto; se deja para luego")); }
    !r.blocks(tid)
}

struct Place { dir: PathBuf, folder: bool }
fn place(tid: u64) -> Option<Place> {
    let sdmc = with(|s| s.emu.as_ref().map(|e| e.sdmc.clone()))?;
    if let Some(root) = crate::engine::folder(tid) { return Some(Place { dir: sdmc.join(root.trim_start_matches('/')), folder: true }); }
    let dir = azahar::title_dir(&sdmc, tid).join("data/00000001");
    // Somebody may keep it elsewhere with a link: then it is changed there, and the link stays.
    let dir = if dir.is_symlink() { fs::canonicalize(&dir).unwrap_or(dir) } else { dir };
    Some(Place { dir, folder: false })
}
fn beside(dir: &Path, end: &str) -> PathBuf {
    let mut n = dir.file_name().unwrap_or_default().to_os_string();
    n.push(end);
    dir.with_file_name(n)
}
/// A change cut off between its two steps: puts the old one back. The engine then does it again.
fn heal(dir: &Path) {
    let old = beside(dir, ".resume-old");
    if !old.is_dir() { return; }
    if dir.exists() { let _ = fs::remove_dir_all(&old); } else { let _ = crate::os::rename(&old, dir); }
}

#[unsafe(no_mangle)]
extern "C" fn plCanWrite() -> bool { with(|s| s.emu.is_some()) }
#[unsafe(no_mangle)]
extern "C" fn plHold(tid: u64) -> c_int {
    if !free(tid) { return PL_BUSY; }
    with(|s| s.held = Some(tid));
    PL_OK
}
#[unsafe(no_mangle)]
extern "C" fn plRelease() { with(|s| s.held = None) }

#[unsafe(no_mangle)]
unsafe extern "C" fn plSaveOpen(tid: u64, write: bool, out: *mut u64) -> c_int {
    let Some(p) = place(tid) else { return PL_NOSAVE };
    if !p.folder { heal(&p.dir); }
    if !p.dir.is_dir() { return PL_NOSAVE; }
    if write && with(|s| s.held) != Some(tid) { return PL_BUSY; }
    if (write || !LIVE.load(Relaxed)) && !free(tid) { return PL_BUSY; }
    let mut o = Open { tid, base: p.dir, staging: None };
    if write && !p.folder { // prepared aside, and swapped all at once
        let new = beside(&o.base, ".resume-new");
        let _ = fs::remove_dir_all(&new);
        if fs::create_dir(&new).is_err() { return PL_ERR; }
        o.staging = Some(new);
    }
    unsafe { *out = with(|s| { s.next += 1; let n = s.next; s.open.insert(n, o); n }) };
    PL_OK
}
#[unsafe(no_mangle)]
extern "C" fn plSaveClose(s: u64) {
    if let Some(Open { staging: Some(new), .. }) = with(|p| p.open.remove(&s)) { let _ = fs::remove_dir_all(new); }
}
#[unsafe(no_mangle)]
extern "C" fn plSaveCommit(s: u64) -> bool {
    let Some((tid, base, staging)) = with(|p| p.open.get(&s).map(|o| (o.tid, o.base.clone(), o.staging.clone()))) else { return false };
    let Some(new) = staging else { return true };
    if !free(tid) { return false; } // it may have been opened meanwhile
    let old = beside(&base, ".resume-old");
    if let Ok(m) = fs::metadata(&base) { let _ = fs::set_permissions(&new, m.permissions()); }
    if crate::os::rename(&base, &old).is_err() { return false; }
    if crate::os::rename(&new, &base).is_err() { let _ = crate::os::rename(&old, &base); return false; }
    let _ = File::open(base.parent().unwrap()).and_then(|d| d.sync_all());
    let _ = fs::remove_dir_all(&old);
    with(|p| if let Some(o) = p.open.get_mut(&s) { o.staging = None; });
    true
}

#[repr(C)]
struct PlFormat { dirs: u32, files: u32, dup: bool }

fn metadata_file(dir: &Path) -> PathBuf { beside(dir, ".metadata") }
#[unsafe(no_mangle)]
extern "C" fn plSaveFormat(s: u64) -> PlFormat {
    let none = PlFormat { dirs: 0, files: 0, dup: false };
    let Some((tid, base)) = with(|p| p.open.get(&s).map(|o| (o.tid, o.base.clone()))) else { return none };
    if crate::engine::folder(tid).is_some() { return none; }
    // Azahar's ArchiveFormatInfo: size, folders, files, duplicated data.
    let Ok(b) = fs::read(metadata_file(&base)) else { return none };
    if b.len() < 13 { return none; }
    let n = |i: usize| u32::from_le_bytes(b[i..i + 4].try_into().unwrap());
    PlFormat { dirs: n(4), files: n(8), dup: b[12] != 0 }
}
#[unsafe(no_mangle)]
extern "C" fn plSaveUnused(tid: u64) -> bool { place(tid).is_some_and(|p| { if !p.folder { heal(&p.dir); } !p.dir.exists() }) }
#[unsafe(no_mangle)]
extern "C" fn plSaveCreate(tid: u64, f: PlFormat) -> c_int {
    if with(|s| s.held) != Some(tid) { return PL_BUSY; }
    let Some(p) = place(tid) else { return PL_NOSAVE };
    if p.dir.exists() { return PL_NOSAVE; }
    // How big it is comes from the game itself. If it can't be read, what most of them have, until the game comes.
    let (size, game) = with(|s| s.titles.get(&tid).map_or((0, false), |t| (t.info.save_size, t.file.is_some())));
    let size = if size == 0 { 0x80000 } else { size };
    if fs::create_dir_all(&p.dir).is_err() { return PL_ERR; }
    if !game { with(|s| if s.early.insert(tid) { s.keep_early() }); }
    if p.folder { return PL_OK; }
    let mut b = Vec::new();
    for v in [size, f.dirs, f.files, f.dup as u32] { b.extend(v.to_le_bytes()); }
    if fs::write(metadata_file(&p.dir), b).is_err() { let _ = fs::remove_dir(&p.dir); return PL_ERR; }
    PL_OK
}

impl Plat {
    fn keep_early(&self) { let _ = fs::write(self.data.join("early.txt"), self.early.iter().map(|t| format!("{t:016X}\n")).collect::<String>()); }
    pub fn load_early(&mut self) { self.early = fs::read_to_string(self.data.join("early.txt")).unwrap_or_default().lines().filter_map(|l| u64::from_str_radix(l, 16).ok()).collect(); }
    /// The game was here after all.
    pub fn arrived(&mut self, tid: u64) { if self.early.remove(&tid) { self.keep_early(); } }
}
/// Games that have come after their save: now the size of the save is known.
pub fn settle() {
    let come: Vec<(u64, u32)> = with(|s| s.early.iter().filter_map(|t| s.titles.get(t).filter(|l| l.file.is_some()).map(|l| (*t, l.info.save_size))).collect());
    for (tid, size) in come {
        if !free(tid) { continue; }
        if let Some(p) = place(tid).filter(|p| !p.folder && size > 0) {
            let m = metadata_file(&p.dir);
            if let Some(mut b) = fs::read(&m).ok().filter(|b| b.len() == 16) {
                b[..4].copy_from_slice(&size.to_le_bytes());
                if fs::write(&m, b).is_err() { continue; }
            }
        }
        with(|s| s.arrived(tid));
    }
}

/// A path of the save. The engine has already thrown away the odd ones; here it is checked again.
fn inside(s: u64, path: *const u16) -> Option<PathBuf> {
    let mut u = Vec::new();
    if !path.is_null() { unsafe { let mut p = path; while *p != 0 { u.push(*p); p = p.add(1); } } }
    let rel = String::from_utf16(&u).ok()?;
    let mut out = with(|p| p.open.get(&s).map(|o| o.staging.clone().unwrap_or_else(|| o.base.clone())))?;
    for part in rel.split('/').filter(|p| !p.is_empty()) {
        if part == "." || part == ".." || part.contains('\0') || !crate::os::valid_name(part) { return None; }
        out.push(part);
    }
    Some(out)
}

#[repr(C)]
struct PlDirEnt { name: [u16; NAME_MAX], is_dir: bool, size: u32 }

#[unsafe(no_mangle)]
unsafe extern "C" fn plSaveDirOpen(s: u64, path: *const u16, d: *mut usize) -> bool {
    let Some(dir) = inside(s, path).and_then(|p| fs::read_dir(p).ok()) else { return false };
    unsafe { *d = Box::into_raw(Box::new(dir)) as usize };
    true
}
#[unsafe(no_mangle)]
unsafe extern "C" fn plSaveDirNext(d: usize, e: *mut PlDirEnt) -> c_int {
    let (dir, e) = unsafe { (&mut *(d as *mut fs::ReadDir), &mut *e) };
    let f = match dir.next() { None => return 0, Some(Err(_)) => return -1, Some(Ok(f)) => f };
    let Ok(m) = fs::metadata(f.path()) else { return -1 };
    let Ok(name) = f.file_name().into_string() else { return -1 };
    let u: Vec<u16> = name.encode_utf16().collect();
    let Ok(size) = u32::try_from(m.len()) else { return -1 };
    if u.len() >= NAME_MAX || !(m.is_dir() || m.is_file()) { return -1; }
    e.name = [0; NAME_MAX];
    e.name[..u.len()].copy_from_slice(&u);
    e.is_dir = m.is_dir();
    e.size = if m.is_dir() { 0 } else { size };
    1
}
#[unsafe(no_mangle)]
unsafe extern "C" fn plSaveDirClose(d: usize) { drop(unsafe { Box::from_raw(d as *mut fs::ReadDir) }) }
#[unsafe(no_mangle)]
unsafe extern "C" fn plSaveFileOpen(s: u64, path: *const u16, create: bool, size: u32, f: *mut usize) -> bool {
    let Some(p) = inside(s, path) else { return false };
    let h = if create { File::create(p).and_then(|h| h.set_len(size as u64).map(|_| h)) } else { File::open(p) };
    let Ok(h) = h else { return false };
    unsafe { *f = give(Handle::File(h)) };
    true
}
#[unsafe(no_mangle)]
extern "C" fn plSaveMkdir(s: u64, path: *const u16) -> bool { inside(s, path).is_some_and(|p| fs::create_dir(p).is_ok()) }
#[unsafe(no_mangle)]
extern "C" fn plSaveRemove(s: u64, path: *const u16, is_dir: bool) -> bool {
    let Some(p) = inside(s, path) else { return false };
    if with(|x| x.open.get(&s).is_some_and(|o| p == o.base)) { return false; }
    if is_dir { fs::remove_dir_all(p).is_ok() } else { fs::remove_file(p).is_ok() }
}
// Azahar has none: it answers every game that it was never set, which they accept with any save.
#[unsafe(no_mangle)]
unsafe extern "C" fn plSecureGet(_: u64, has: *mut bool, value: *mut u64) -> bool { unsafe { *has = false; *value = 0; } true }
#[unsafe(no_mangle)]
extern "C" fn plSecureSet(_: u64, _: bool, _: u64) -> bool { true }

// ---- Everything else ----

#[unsafe(no_mangle)]
extern "C" fn plNow() -> u32 { now() }
/// The most recent of its files.
pub fn save_time(tid: u64) -> u32 {
    fn newest(d: &Path, deep: u32) -> Option<std::time::SystemTime> {
        fs::read_dir(d).ok()?.flatten().filter_map(|f| {
            let m = f.metadata().ok()?;
            if m.is_dir() { if deep > 0 { newest(&f.path(), deep - 1) } else { None } } else { m.modified().ok() }
        }).max()
    }
    place(tid).and_then(|p| newest(&p.dir, 6)).map_or(0, |t| local(t.into()))
}
#[unsafe(no_mangle)]
extern "C" fn plSaveTime(tid: u64) -> u32 { save_time(tid) }
#[unsafe(no_mangle)]
extern "C" fn plFolderFiles(_: u64) -> c_int { -1 }
#[unsafe(no_mangle)]
extern "C" fn plPlayed(tid: u64) -> u32 { with(|s| s.played.get(&tid).copied().unwrap_or(0)) }
#[unsafe(no_mangle)]
extern "C" fn plNews(tid: u64, kind: c_int) { with(|s| s.news.push((tid, kind))) }
#[unsafe(no_mangle)]
extern "C" fn plMoved() { MOVED.fetch_add(1, Relaxed); }
#[unsafe(no_mangle)]
extern "C" fn plLight(what: c_int) { crate::tray::moving(what == 1); } // PL_LIGHT_BUSY
#[unsafe(no_mangle)]
unsafe extern "C" fn plTitleName(tid: u64, out: *mut c_char, cap: u32) -> bool {
    let Some(name) = with(|s| {
        let name = s.names.get(&tid);
        if s.titles.contains_key(&tid) { Some(name.cloned().unwrap_or_default()) } else { name.filter(|n| s.all && !n.starts_with("0004")).cloned() }
    }) else { return false };
    let mut n = name.len().min(cap as usize - 1);
    while !name.is_char_boundary(n) { n -= 1; }
    unsafe { std::ptr::copy_nonoverlapping(name.as_ptr(), out as *mut u8, n); *out.add(n) = 0; }
    true
}
#[unsafe(no_mangle)]
extern "C" fn plNetUp() -> bool { true }
#[unsafe(no_mangle)]
extern "C" fn plNetDown() {}
#[unsafe(no_mangle)]
extern "C" fn plServerAlive() {}
#[unsafe(no_mangle)]
extern "C" fn plTired(_tid: u64, _version: u32) -> c_int { 0 }
#[unsafe(no_mangle)]
extern "C" fn plOutcome(_tid: u64, _version: u32, _r: c_int) {}
#[unsafe(no_mangle)]
extern "C" fn plAppEpoch() -> u32 { EPOCH.load(Relaxed) }
#[unsafe(no_mangle)]
extern "C" fn plTimeFor(_secs: u32, _up: bool) -> bool { true }
#[unsafe(no_mangle)]
extern "C" fn plCancelled() -> bool { crate::net::CANCEL.load(Relaxed) }
#[unsafe(no_mangle)]
unsafe extern "C" fn plRandom(out: *mut u8) {
    getrandom::fill(unsafe { std::slice::from_raw_parts_mut(out, 32) }).expect("random numbers");
}
#[unsafe(no_mangle)]
unsafe extern "C" fn rs_log(line: *const c_char) { crate::log(&text(line)) }
