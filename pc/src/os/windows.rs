//! What each system does in its own way: here, Windows. The same functions as linux.rs.
use crate::azahar::{FAMILY, Running, is_emulator};
use crate::{conf, lang::t, log, tray::Ask};
use std::ffi::c_void;
use std::fs;
use std::os::windows::{io::AsRawHandle, process::CommandExt};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::Mutex;
use std::sync::atomic::{AtomicIsize, AtomicU32, Ordering::Relaxed};
use std::sync::mpsc::Sender;
use std::time::{Duration, Instant};
use windows::Win32::Foundation::*;
use windows::Win32::Globalization::GetUserDefaultLocaleName;
use windows::Win32::Storage::FileSystem::{FILE_TYPE_DISK, GetFileType, GetFinalPathNameByHandleW, GETFINALPATHNAMEBYHANDLE_FLAGS};
use windows::Win32::System::Com::{CLSCTX_INPROC_SERVER, COINIT_APARTMENTTHREADED, CoCreateInstance, CoInitializeEx, IPersistFile};
use windows::Win32::System::Console::{ATTACH_PARENT_PROCESS, AttachConsole};
use windows::Win32::System::DataExchange::{CloseClipboard, EmptyClipboard, OpenClipboard, SetClipboardData};
use windows::Win32::System::Diagnostics::ToolHelp::*;
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::System::Memory::{GMEM_MOVEABLE, GlobalAlloc, GlobalLock, GlobalUnlock, SetProcessWorkingSetSizeEx, SETPROCESSWORKINGSETSIZEEX_FLAGS};
use windows::Win32::System::Power::{GetSystemPowerStatus, SYSTEM_POWER_STATUS};
use windows::Win32::System::Registry::*;
use windows::Win32::System::RemoteDesktop::ProcessIdToSessionId;
use windows::Win32::System::Threading::*;
use windows::Win32::UI::Shell::*;
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{BOOL, HSTRING, Interface, PCWSTR, PWSTR, w};

const ID: &str = "resume-3ds";
const NO_CONSOLE: u32 = 0x0800_0000;

fn var(k: &str) -> PathBuf { std::env::var_os(k).map(PathBuf::from).unwrap_or_default() }
fn text(b: &[u16]) -> String { String::from_utf16_lossy(&b[..b.iter().position(|&c| c == 0).unwrap_or(b.len())]) }

fn folder(name: &str) -> PathBuf {
    #[cfg(feature = "test-hooks")]
    if let Some(d) = std::env::var_os(format!("RESUME_{name}")) { return d.into(); }
    var(name)
}
/// Where programs keep what doesn't travel to other computers, and what does.
pub fn data() -> PathBuf { folder("LOCALAPPDATA") }
fn roaming() -> PathBuf { folder("APPDATA") }

fn reg(root: HKEY, path: &str, name: &str) -> Option<String> {
    let mut b = [0u16; 512];
    let mut n = 1024u32;
    let r = unsafe { RegGetValueW(root, &HSTRING::from(path), &HSTRING::from(name), RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, None, Some(b.as_mut_ptr().cast()), Some(&mut n)) };
    (r == ERROR_SUCCESS).then(|| text(&b)).filter(|s| !s.is_empty())
}
fn reg_set(path: &str, name: &str, value: &str) -> std::io::Result<()> {
    let v: Vec<u16> = value.encode_utf16().chain([0]).collect();
    win(unsafe { RegSetKeyValueW(HKEY_CURRENT_USER, &HSTRING::from(path), &HSTRING::from(name), REG_SZ.0, Some(v.as_ptr().cast()), v.len() as u32 * 2) })
}
fn win(r: WIN32_ERROR) -> std::io::Result<()> { if r == ERROR_SUCCESS { Ok(()) } else { Err(std::io::Error::from_raw_os_error(r.0 as i32)) } }

const VERSION: &str = r"SOFTWARE\Microsoft\Windows NT\CurrentVersion";
fn build() -> u32 { reg(HKEY_LOCAL_MACHINE, VERSION, "CurrentBuildNumber").and_then(|b| b.parse().ok()).unwrap_or(0) }
pub fn system() -> String {
    let b = build(); // the name in the registry still says 10 on 11
    format!("Windows {} {} ({b})", if b >= 22000 { "11" } else { "10" }, reg(HKEY_LOCAL_MACHINE, VERSION, "DisplayVersion").unwrap_or_default())
}
pub fn host() -> String { std::env::var("COMPUTERNAME").unwrap_or_default() }
pub fn machine() -> String { reg(HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Cryptography", "MachineGuid").unwrap_or_default() }
pub fn language() -> String {
    let mut b = [0u16; 85];
    unsafe { GetUserDefaultLocaleName(&mut b) };
    text(&b)
}
/// The logo and the shape that suit this computer (pcart.rs).
pub fn looks() -> (&'static str, &'static str) {
    let product = reg(HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\BIOS", "SystemProductName").unwrap_or_default().to_lowercase();
    let mut p = SYSTEM_POWER_STATUS::default();
    let battery = unsafe { GetSystemPowerStatus(&mut p) }.is_ok() && p.BatteryFlag & 128 == 0 && p.BatteryFlag != 255;
    let form = if ["jupiter", "galileo", "rog ally", "legion go", "83e1", "claw"].iter().any(|n| product.contains(n)) { "deck" } else if battery { "laptop" } else { "tower" };
    (if build() >= 22000 { "win11" } else { "win10" }, form)
}
/// Whole or not at all. The user's folder can already only be read by its owner.
pub fn private(p: &Path, data: &[u8]) -> bool {
    use std::io::Write;
    let tmp = p.with_extension("new");
    fs::File::create(&tmp).and_then(|mut f| f.write_all(data).and_then(|_| f.sync_all())).and_then(|_| rename(&tmp, p)).is_ok()
}
/// An antivirus, or the folder being looked at, can hold something for an instant.
pub fn rename(from: &Path, to: &Path) -> std::io::Result<()> {
    let mut left = 12;
    loop {
        match fs::rename(from, to) {
            Err(e) if left > 0 && matches!(e.raw_os_error(), Some(5 | 32 | 33)) => { left -= 1; std::thread::sleep(Duration::from_millis(50)); }
            r => return r,
        }
    }
}
/// Names that here would mean something else: a device, another drive, or a hidden part of another file.
pub fn valid_name(n: &str) -> bool {
    let stem = n.split('.').next().unwrap_or("").trim_end().to_ascii_uppercase();
    let device = ["CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"].contains(&stem.as_str())
        || (["COM", "LPT"].iter().any(|d| stem.strip_prefix(d).is_some_and(|r| r.chars().count() == 1 && r.chars().all(|c| "0123456789¹²³".contains(c)))));
    !device && !n.ends_with(['.', ' ']) && !n.chars().any(|c| (c as u32) < 32 || "<>:\"|?*/\\".contains(c))
}

// ---- The emulator ----

/// Name, folder and, if they are apart, that of its settings.
pub fn emulators() -> Vec<(&'static str, PathBuf, Option<PathBuf>)> {
    let name = |p: &str| if p.contains("lime") { "Lime3DS" } else if p.contains("citra") { "Citra" } else { "Azahar" };
    let mut out: Vec<_> = ["Azahar", "Lime3DS", "Citra"].into_iter().map(|n| (n, roaming().join(n), None)).collect();
    // The ones that need no installing keep everything in a folder next to the program.
    for p in conf::get().program.into_iter().chain(guess_program()) {
        let user = Path::new(&p).with_file_name("user");
        if user.is_dir() { out.push((name(&p.to_lowercase()), user, None)); }
    }
    out
}

struct Handle(HANDLE);
impl Drop for Handle { fn drop(&mut self) { unsafe { let _ = CloseHandle(self.0); } } }

/// The emulator keeps the game's file open for as long as it runs, and closes it afterwards.
pub fn running() -> Running {
    let mut out = Running::default();
    let Ok(all) = (unsafe { CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0) }).map(Handle) else { return Running { unsure: true, ..out } };
    let mut e = PROCESSENTRY32W { dwSize: size_of::<PROCESSENTRY32W>() as u32, ..Default::default() };
    let session = |pid| { let mut s = 0; unsafe { ProcessIdToSessionId(pid, &mut s) }.is_ok().then_some(s) };
    let mine = session(std::process::id());
    let mut more = unsafe { Process32FirstW(all.0, &mut e) }.is_ok();
    while more {
        let pid = e.th32ProcessID;
        if is_emulator(&text(&e.szExeFile)) && session(pid) == mine { let mut one = Running::default(); look(pid, &mut one); out.join(one, pid); }
        more = unsafe { Process32NextW(all.0, &mut e) }.is_ok();
    }
    out
}
fn look(pid: u32, out: &mut Running) {
    out.emulator = true;
    if let Ok(p) = unsafe { OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, pid) }.map(Handle) {
        let mut b = [0u16; 1024];
        let mut n = b.len() as u32;
        if unsafe { QueryFullProcessImageNameW(p.0, PROCESS_NAME_WIN32, PWSTR(b.as_mut_ptr()), &mut n) }.is_ok() { out.program = Some(text(&b)); }
    }
    // Started as administrator it can't be looked into: better touch nothing until it is closed.
    let Ok(p) = unsafe { OpenProcess(PROCESS_DUP_HANDLE | PROCESS_QUERY_INFORMATION, false, pid) }.map(Handle) else { out.unsure = true; return };
    let Some(list) = handles(p.0, pid) else { out.unsure = true; return };
    for (h, access) in list {
        // Open for reading only, as games are. 0x120189 is one end of a pipe, which could keep us waiting.
        if access & 3 != 1 || access == 0x0012_0189 { continue; }
        let mut d = HANDLE::default();
        if unsafe { DuplicateHandle(p.0, HANDLE(h as *mut c_void), GetCurrentProcess(), &mut d, 0, false, DUPLICATE_SAME_ACCESS) }.is_err() { continue; }
        let d = Handle(d);
        if unsafe { GetFileType(d.0) } != FILE_TYPE_DISK { continue; }
        let mut b = [0u16; 2048];
        let n = unsafe { GetFinalPathNameByHandleW(d.0, &mut b, GETFINALPATHNAMEBYHANDLE_FLAGS(0)) } as usize;
        if n == 0 || n >= b.len() { continue; }
        // It is opened again by its name: reading from this handle would move the emulator's own place in the file.
        let f = PathBuf::from(text(&b[..n]));
        if fs::metadata(&f).is_ok_and(|m| m.is_file() && m.len() >= 0x200) { out.has_open(&f, || plain(&f)); }
    }
}

/// A path as people and other programs write it, without the prefix that Windows gives to the whole ones.
fn plain(p: &Path) -> PathBuf {
    let s = p.to_string_lossy();
    match (s.strip_prefix(r"\\?\UNC\"), s.strip_prefix(r"\\?\")) { (Some(x), _) => format!(r"\\{x}").into(), (_, Some(x)) => x.into(), _ => p.into() }
}

#[link(name = "ntdll")]
unsafe extern "system" {
    fn NtQueryInformationProcess(p: HANDLE, class: u32, out: *mut c_void, len: u32, need: *mut u32) -> i32;
    fn NtQuerySystemInformation(class: u32, out: *mut c_void, len: u32, need: *mut u32) -> i32;
}
/// Every handle of a process, with its permissions. Windows 8 and later tell them for one process only; if not,
/// they are taken from the list of the whole system. In both, 5 words per entry after 2 of heading.
fn handles(p: HANDLE, pid: u32) -> Option<Vec<(usize, u32)>> {
    const TOO_SMALL: i32 = 0xC000_0004u32 as i32;
    let ask = |all: bool| {
        let mut b = vec![0u64; 8192];
        for _ in 0..12 {
            let (mut need, len) = (0, (b.len() * 8) as u32);
            let r = unsafe { if all { NtQuerySystemInformation(64, b.as_mut_ptr().cast(), len, &mut need) } else { NtQueryInformationProcess(p, 51, b.as_mut_ptr().cast(), len, &mut need) } };
            if r == TOO_SMALL { b = vec![0; (b.len() * 2).max(need as usize / 8 + 4096)]; continue; }
            return (r >= 0).then_some(b);
        }
        None
    };
    let list = |b: Vec<u64>| -> Vec<[u64; 5]> { b[2..].chunks_exact(5).take(b[0] as usize).map(|c| c.try_into().unwrap()).collect() };
    if let Some(b) = ask(false) { return Some(list(b).iter().map(|e| (e[0] as usize, e[3] as u32)).collect()); }
    Some(list(ask(true)?).iter().filter(|e| e[1] == pid as u64).map(|e| (e[2] as usize, e[3] as u32)).collect())
}

/// How to open the emulator when it has never been seen running.
pub fn guess_program() -> Option<String> {
    let key = r"Software\Microsoft\Windows\CurrentVersion\App Paths\Azahar.exe";
    let mut maybe: Vec<PathBuf> = [HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE].into_iter().filter_map(|r| reg(r, key, "")).map(PathBuf::from).collect();
    for d in [var("ProgramFiles"), data().join("Programs"), var("USERPROFILE").join(r"scoop\apps")] {
        for f in FAMILY { maybe.extend([d.join(f).join(format!("{f}.exe")), d.join(f).join("current").join(format!("{f}.exe"))]); }
    }
    // Unzipped, where people usually leave it.
    for d in ["Downloads", "Desktop", "Documents", "Games"] {
        for f in fs::read_dir(var("USERPROFILE").join(d)).into_iter().flatten().flatten().filter(|f| is_emulator(&f.file_name().to_string_lossy())) {
            maybe.extend(FAMILY.map(|n| f.path().join(format!("{n}.exe"))));
            for g in fs::read_dir(f.path()).into_iter().flatten().flatten().filter(|g| is_emulator(&g.file_name().to_string_lossy())) { maybe.extend(FAMILY.map(|n| g.path().join(format!("{n}.exe")))); }
        }
    }
    maybe.into_iter().find(|p| p.is_file()).map(|p| p.to_string_lossy().into_owned())
}
pub fn play(program: &str, game: Option<&Path>) -> std::io::Result<()> {
    let mut c = Command::new(program);
    if let Some(d) = Path::new(program).parent().filter(|d| d.is_dir()) { c.current_dir(d); }
    c.args(game).spawn().map(|_| ())
}
/// As with the X of its window: it saves its settings and, unless told not to, asks first. False: there is no window.
pub fn close(pids: &[u32]) -> bool {
    struct Found<'a> { pids: &'a [u32], list: Vec<(HWND, String)> }
    unsafe extern "system" fn each(w: HWND, to: LPARAM) -> BOOL {
        let f = unsafe { &mut *(to.0 as *mut Found) };
        let (mut pid, mut b) = (0, [0u16; 512]);
        unsafe {
            GetWindowThreadProcessId(w, Some(&mut pid));
            if f.pids.contains(&pid) && IsWindowVisible(w).as_bool() && GetWindow(w, GW_OWNER).is_err() { GetWindowTextW(w, &mut b); f.list.push((w, text(&b))); }
        }
        true.into()
    }
    let mut f = Found { pids, list: Vec::new() };
    let _ = unsafe { EnumWindows(Some(each), LPARAM(&mut f as *mut Found as isize)) };
    let Some(w) = crate::azahar::main_window(f.list) else { return false };
    unsafe {
        if IsIconic(w).as_bool() { let _ = ShowWindow(w, SW_RESTORE); }
        // It may have something to ask: to the front, and that it may do so by itself too.
        let mut pid = 0;
        GetWindowThreadProcessId(w, Some(&mut pid));
        let _ = AllowSetForegroundWindow(pid);
        let _ = SetForegroundWindow(w);
        let _ = BringWindowToTop(w);
        PostMessageW(Some(w), WM_CLOSE, WPARAM(0), LPARAM(0)).is_ok()
    }
}
/// One of the console, without its black window.
pub fn quiet_command(name: &str) -> Command { let mut c = Command::new(name); c.creation_flags(NO_CONSOLE); c }

// ---- Only one at a time: opening it again shows the window of the one that is there ----

fn door(word: &str) -> HSTRING {
    let tag = conf::dir().to_string_lossy().bytes().fold(5381u32, |h, b| h.wrapping_mul(33) ^ b as u32);
    HSTRING::from(format!(r"Local\{ID}-{tag:08x}-{word}"))
}
/// Two signals that only one process can have made. Whoever finds them there already isn't the first.
fn take_door() -> bool {
    let mut mine = DOOR.lock().unwrap();
    if mine.is_some() { return true; }
    let make = |w: &str| unsafe {
        let h = CreateEventW(None, false, false, &door(w));
        let there = GetLastError() == ERROR_ALREADY_EXISTS;
        h.map(|h| (Handle(h), there))
    };
    let (Ok((show, there)), Ok((quit, _))) = (make("show"), make("quit")) else { return true };
    let keep = |h: Handle| { let n = h.0.0 as usize; std::mem::forget(h); n }; // until the process ends
    *mine = Some((keep(show), keep(quit)));
    !there
}
static DOOR: Mutex<Option<(usize, usize)>> = Mutex::new(None);
fn event(n: usize) -> HANDLE { HANDLE(n as *mut c_void) }

pub fn already_running(word: &str) -> bool {
    if take_door() { return false; }
    let Some((show, quit)) = DOOR.lock().unwrap().take() else { return true };
    unsafe {
        let _ = AllowSetForegroundWindow(ASFW_ANY);
        match word { "show" => { let _ = SetEvent(event(show)); } "quit" => { let _ = SetEvent(event(quit)); } _ => {} }
        let _ = CloseHandle(event(show));
        let _ = CloseHandle(event(quit));
    }
    true
}
/// `heard`: "show", because it was opened again, or "quit". Also what was said before getting here.
pub fn listen(heard: impl Fn(&str) + Send + 'static) {
    let Some((show, quit)) = *DOOR.lock().unwrap() else { return };
    std::thread::spawn(move || loop {
        match unsafe { WaitForMultipleObjects(&[event(show), event(quit)], false, INFINITE) } {
            WAIT_OBJECT_0 => heard("show"),
            r if r.0 == WAIT_OBJECT_0.0 + 1 => heard("quit"),
            _ => return,
        }
    });
}
/// It closes with the process.
pub fn close_door() {}

/// Another process like this one, with a window or without it, that waits for this one to end.
pub fn become_(hidden: bool) {
    let Ok(me) = std::env::current_exe() else { return };
    let mut c = Command::new(me);
    if hidden { c.arg("--background"); }
    match c.args(["--after", &std::process::id().to_string()]).spawn() {
        Ok(p) => unsafe {
            // The door is also the new one's from now on, even if this one ends before it has begun.
            if let Some((show, quit)) = *DOOR.lock().unwrap() {
                for n in [show, quit] { let _ = DuplicateHandle(GetCurrentProcess(), event(n), HANDLE(p.as_raw_handle()), &mut HANDLE::default(), 0, false, DUPLICATE_SAME_ACCESS); }
            }
            let _ = AllowSetForegroundWindow(p.id());
        },
        Err(e) => log(&format!("no se pudo cambiar de modo: {e}")),
    }
}
/// Before anything else.
pub fn start(args: &[String]) {
    if args.iter().any(|a| a == "--version") { unsafe { let _ = AttachConsole(ATTACH_PARENT_PROCESS); } }
    if let Some(pid) = args.iter().position(|a| a == "--after").and_then(|i| args.get(i + 1)).and_then(|p| p.parse().ok()) {
        #[cfg(feature = "test-hooks")]
        if let Some(ms) = std::env::var("RESUME_SLOW").ok().and_then(|v| v.parse().ok()) { std::thread::sleep(std::time::Duration::from_millis(ms)); } // a busy computer
        take_door(); // shared with the one that is leaving, so that nobody gets in between
        if let Ok(p) = unsafe { OpenProcess(PROCESS_SYNCHRONIZE, false, pid) }.map(Handle) { unsafe { WaitForSingleObject(p.0, 25_000); } }
    }
    let _ = fs::remove_file(program().with_extension("old"));
    if let Ok(me) = me() { let _ = fs::remove_file(me.with_extension("old")); }
}

pub fn copy(text: &str) {
    let b: Vec<u16> = text.encode_utf16().chain([0]).collect();
    unsafe {
        if OpenClipboard(None).is_err() { return; }
        let _ = EmptyClipboard();
        if let Ok(m) = GlobalAlloc(GMEM_MOVEABLE, b.len() * 2) {
            let p = GlobalLock(m) as *mut u16;
            if !p.is_null() {
                std::ptr::copy_nonoverlapping(b.as_ptr(), p, b.len());
                let _ = GlobalUnlock(m);
                let _ = SetClipboardData(13, Some(HANDLE(m.0))); // CF_UNICODETEXT: from now on it belongs to the system
            }
        }
        let _ = CloseClipboard();
    }
}
/// A page or a folder.
pub fn open(what: &str) { unsafe { ShellExecuteW(None, w!("open"), &HSTRING::from(what), None, None, SW_SHOWNORMAL); } }
/// Our window, in front of the others.
/// This program's window.
fn window() -> Option<HWND> {
    unsafe extern "system" fn each(h: HWND, found: LPARAM) -> BOOL {
        let mut pid = 0;
        let mut b = [0u16; 16];
        unsafe {
            GetWindowThreadProcessId(h, Some(&mut pid));
            GetWindowTextW(h, &mut b);
            if pid == std::process::id() && IsWindowVisible(h).as_bool() && text(&b) == "Resume" { *(found.0 as *mut HWND) = h; }
        }
        true.into()
    }
    let mut found = HWND::default();
    unsafe { let _ = EnumWindows(Some(each), LPARAM(&mut found as *mut HWND as isize)); }
    (!found.is_invalid()).then_some(found)
}
pub fn raise() { if let Some(h) = window() { unsafe { let _ = SetForegroundWindow(h); } } }
/// The icon in each of its sizes: the taskbar uses the big one, which the window doesn't come with.
pub fn dress() {
    let Some(h) = window() else { return };
    for (big, which) in [(false, ICON_SMALL), (true, ICON_BIG)] {
        unsafe { SendMessageW(h, WM_SETICON, Some(WPARAM(which as usize)), Some(LPARAM(picture(big).0 as isize))); }
    }
}
pub fn fail(text: &str) { unsafe { MessageBoxW(None, &HSTRING::from(text), w!("Resume"), MB_ICONERROR | MB_SETFOREGROUND); } }

// ---- The icon next to the clock, and the notifications ----

const CALL: u32 = WM_APP + 1;
static ASK: Mutex<Option<Sender<Ask>>> = Mutex::new(None);
static ICON: AtomicIsize = AtomicIsize::new(0); // the window behind the icon
static DOT: AtomicIsize = AtomicIsize::new(0);  // the picture with the dot, while it has it
static AGAIN: AtomicU32 = AtomicU32::new(0);    // the bar has restarted: put the icon back

fn wide<const N: usize>(s: &str) -> [u16; N] {
    let mut out = [0; N];
    let mut n = 0;
    for c in s.chars() { let l = c.len_utf16(); if n + l >= N { break; } c.encode_utf16(&mut out[n..]); n += l; }
    out
}
fn picture(big: bool) -> HICON {
    let (x, y) = if big { (SM_CXICON, SM_CYICON) } else { (SM_CXSMICON, SM_CYSMICON) };
    unsafe {
        let me = GetModuleHandleW(None).unwrap_or_default();
        LoadImageW(Some(me.into()), PCWSTR(1 as *const u16), IMAGE_ICON, GetSystemMetrics(x), GetSystemMetrics(y), LR_SHARED).map(|h| HICON(h.0)).unwrap_or_default()
    }
}
/// The icon with its dot, or without it (tray::paint).
pub fn dot(size: u8) {
    let h = ICON.load(Relaxed);
    let new = if size == 0 { None } else { dotted(size) };
    let old = DOT.swap(new.map_or(0, |i| i.0 as isize), Relaxed);
    if h != 0 { shell(HWND(h as *mut c_void), NIM_MODIFY, None); }
    if old != 0 { unsafe { let _ = DestroyIcon(HICON(old as *mut c_void)); } }
}
fn dotted(size: u8) -> Option<HICON> {
    let (w, h) = unsafe { (GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON)) };
    let i = image::load_from_memory(include_bytes!("../../ui/icons/tray.png")).ok()?;
    let mut i = i.resize_exact(w as u32, h as u32, image::imageops::FilterType::CatmullRom).into_rgba8();
    crate::tray::paint(&mut i, size);
    let mut png = std::io::Cursor::new(Vec::new());
    i.write_to(&mut png, image::ImageFormat::Png).ok()?;
    unsafe { CreateIconFromResourceEx(png.get_ref(), true, 0x0003_0000, w, h, LR_DEFAULTCOLOR) }.ok()
}
fn shell(h: HWND, what: NOTIFY_ICON_MESSAGE, say: Option<(&str, &str)>) -> bool {
    let small = match DOT.load(Relaxed) { 0 => picture(false), i => HICON(i as *mut c_void) };
    let mut n = NOTIFYICONDATAW { cbSize: size_of::<NOTIFYICONDATAW>() as u32, hWnd: h, uID: 1, uFlags: NIF_MESSAGE | NIF_ICON | NIF_TIP, uCallbackMessage: CALL, hIcon: small, szTip: wide("Resume"), ..Default::default() };
    if let Some((title, text)) = say {
        n.uFlags |= NIF_INFO;
        n.szInfoTitle = wide(title);
        n.szInfo = wide(text);
        n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
        n.hBalloonIcon = picture(true);
    }
    unsafe { Shell_NotifyIconW(what, &n) }.as_bool()
}
fn ask(a: Ask) { if let Some(s) = &*ASK.lock().unwrap() { let _ = s.send(a); } }

unsafe extern "system" fn message(h: HWND, m: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    match m {
        CALL => {
            match l.0 as u32 {
                WM_LBUTTONUP | NIN_BALLOONUSERCLICK => ask(Ask::Open),
                WM_RBUTTONUP | WM_CONTEXTMENU => unsafe { menu(h) },
                _ => {}
            }
            LRESULT(0)
        }
        WM_DESTROY => { shell(h, NIM_DELETE, None); unsafe { PostQuitMessage(0) }; LRESULT(0) }
        _ => {
            if m != 0 && m == AGAIN.load(Relaxed) { shell(h, NIM_ADD, None); }
            unsafe { DefWindowProcW(h, m, w, l) }
        }
    }
}
unsafe fn menu(h: HWND) {
    if ASK.lock().unwrap().is_none() { return; }
    unsafe {
        let Ok(m) = CreatePopupMenu() else { return };
        for (id, text) in [(1, t("Abrir Resume")), (2, t("Sincronizar")), (0, String::new()), (3, t("Salir"))] {
            let _ = AppendMenuW(m, if id == 0 { MF_SEPARATOR } else { MF_STRING }, id, &HSTRING::from(text));
        }
        let mut p = POINT::default();
        let _ = GetCursorPos(&mut p);
        let _ = SetForegroundWindow(h); // without it the menu wouldn't close on clicking elsewhere
        match TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, None, h, None).0 { 1 => ask(Ask::Open), 2 => ask(Ask::Sync), 3 => ask(Ask::Quit), _ => {} }
        let _ = DestroyMenu(m);
    }
}
/// The window behind the icon, which is never seen, for as long as it lasts.
fn icon(say: Option<(String, String)>, life: Option<Duration>, ready: impl FnOnce(HWND)) {
    unsafe {
        let me: HINSTANCE = GetModuleHandleW(None).unwrap_or_default().into();
        let class = WNDCLASSW { lpfnWndProc: Some(message), hInstance: me, lpszClassName: w!("ResumeIcon"), ..Default::default() };
        RegisterClassW(&class);
        AGAIN.store(RegisterWindowMessageW(w!("TaskbarCreated")), Relaxed);
        let Ok(h) = CreateWindowExW(WINDOW_EX_STYLE(0), w!("ResumeIcon"), w!("Resume"), WS_OVERLAPPED, 0, 0, 0, 0, None, None, Some(me), None) else { return };
        if !shell(h, NIM_ADD, None) { log("sin icono junto al reloj"); }
        if let Some((a, b)) = &say { shell(h, NIM_MODIFY, Some((a, b))); }
        if let Some(l) = life { SetTimer(Some(h), 1, l.as_millis() as u32, None); }
        ready(h);
        let mut m = MSG::default();
        while GetMessageW(&mut m, None, 0, 0).as_bool() {
            if m.message == WM_TIMER && m.hwnd == h { let _ = DestroyWindow(h); continue; }
            DispatchMessageW(&m);
        }
    }
}
pub fn tray(ask: Sender<Ask>) -> Option<impl FnOnce()> {
    *ASK.lock().unwrap() = Some(ask);
    let (tx, rx) = std::sync::mpsc::channel();
    let t = std::thread::spawn(move || icon(None, None, |h| { ICON.store(h.0 as isize, Relaxed); let _ = tx.send(()); }));
    rx.recv().ok()?;
    Some(move || {
        let h = HWND(ICON.swap(0, Relaxed) as *mut c_void);
        unsafe { let _ = PostMessageW(Some(h), WM_CLOSE, WPARAM(0), LPARAM(0)); }
        let _ = t.join();
    })
}
pub fn notify(title: String, text: String) {
    let h = ICON.load(Relaxed);
    if h != 0 { shell(HWND(h as *mut c_void), NIM_MODIFY, Some((&title, &text))); return; }
    // With the window open there is no icon: one that lasts as long as the message.
    std::thread::spawn(move || icon(Some((title, text)), Some(Duration::from_secs(12)), |_| {}));
}

// ---- Memory ----

pub fn frugal() {}
/// What a sync used goes back to the system: this program spends its life waiting.
pub fn rest() {
    if crate::tray::HIDDEN.load(Relaxed) { unsafe { let _ = SetProcessWorkingSetSizeEx(GetCurrentProcess(), usize::MAX, usize::MAX, SETPROCESSWORKINGSETSIZEEX_FLAGS(0)); } }
}

// ---- Installing is copying this same file to the user's folder, with its entries in the start menu and in the
// list of programs. Nothing needs an administrator, and nothing is left when it is removed ----

const RUN: &str = r"Software\Microsoft\Windows\CurrentVersion\Run";
const LIST: &str = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\Resume";
fn program() -> PathBuf { data().join(r"Programs\Resume\Resume.exe") }
fn shortcut() -> PathBuf { roaming().join(r"Microsoft\Windows\Start Menu\Programs\Resume.lnk") }
pub fn me() -> std::io::Result<PathBuf> { std::env::current_exe() }
pub fn runnable(_: &Path) -> std::io::Result<()> { Ok(()) }
/// The new one in the place of this one, which is running: it can't be replaced, but it can change its name.
pub fn swap(new: &Path, me: &Path) -> std::io::Result<()> {
    let old = me.with_extension("old");
    let _ = fs::remove_file(&old);
    rename(me, &old)?;
    rename(new, me).inspect_err(|_| { let _ = rename(&old, me); })
}
fn same(a: &Path, b: &Path) -> bool { fs::canonicalize(a).ok().is_some_and(|a| Some(a) == fs::canonicalize(b).ok()) }

/// Installed, and this same version.
pub fn installed() -> bool {
    let p = program();
    if !p.is_file() || !shortcut().is_file() { return false; }
    let Ok(me) = me() else { return true };
    same(&me, &p) || (fs::metadata(&me).map(|m| m.len()).ok() == fs::metadata(&p).map(|m| m.len()).ok() && fs::read(me).ok() == fs::read(p).ok())
}
pub fn install() -> std::io::Result<()> {
    let (from, to) = (me()?, program());
    fs::create_dir_all(to.parent().unwrap())?;
    if !same(&from, &to) {
        let new = to.with_extension("new");
        fs::write(&new, fs::read(&from)?)?;
        // The old one may be running: it can't be replaced, but it can change its name.
        if to.exists() { let old = to.with_extension("old"); let _ = fs::remove_file(&old); rename(&to, &old)?; }
        rename(&new, &to)?;
    }
    link(&to).map_err(|e| std::io::Error::other(e.message()))?;
    let exe = to.to_string_lossy().into_owned();
    for (k, v) in [("DisplayName", "Resume"), ("DisplayVersion", env!("CARGO_PKG_VERSION")), ("Publisher", "Alexeido"), ("DisplayIcon", &exe), ("UninstallString", &format!("\"{exe}\" --uninstall")), ("URLInfoAbout", "https://github.com/Alexeido/resume-3ds")] { reg_set(LIST, k, v)?; }
    if autostart() { set_autostart(true)?; } // from now on, the installed one
    Ok(())
}
fn link(to: &Path) -> windows::core::Result<()> {
    let to = to.to_path_buf();
    // In a thread of its own: the window has already chosen how it uses this part of the system.
    std::thread::spawn(move || unsafe {
        let _ = CoInitializeEx(None, COINIT_APARTMENTTHREADED);
        let l: IShellLinkW = CoCreateInstance(&ShellLink, None, CLSCTX_INPROC_SERVER)?;
        l.SetPath(&HSTRING::from(to.as_path()))?;
        l.SetWorkingDirectory(&HSTRING::from(to.parent().unwrap()))?;
        l.SetDescription(&HSTRING::from(t("Las partidas de tu 3DS, en tus consolas y en el PC")))?;
        let _ = fs::create_dir_all(shortcut().parent().unwrap());
        l.cast::<IPersistFile>()?.Save(&HSTRING::from(shortcut().as_path()), true)
    }).join().unwrap_or_else(|_| Err(E_FAIL.into()))
}
pub fn uninstall() -> std::io::Result<()> {
    if autostart() { set_autostart(false)?; }
    if shortcut().exists() { fs::remove_file(shortcut())?; }
    unsafe { let _ = RegDeleteTreeW(HKEY_CURRENT_USER, &HSTRING::from(LIST)); }
    let p = program();
    if p.exists() && fs::remove_file(&p).is_err() {
        // It is this very one, running: it goes to the temporary folder, which the system empties. This one is always
        // on the same drive; the one in the settings may not be, and then a file in use can't be moved there.
        let temp = data().join("Temp");
        let _ = fs::create_dir_all(&temp);
        rename(&p, &temp.join(format!("Resume-{}.old", std::process::id())))?;
    }
    let _ = fs::remove_file(p.with_extension("old"));
    let _ = fs::remove_dir(p.parent().unwrap());
    Ok(())
}
/// From the system's list of programs: first it closes the one that is running.
pub fn leave() -> std::io::Result<()> {
    if already_running("quit") { let t = Instant::now(); while already_running("") && t.elapsed() < Duration::from_secs(25) { std::thread::sleep(Duration::from_millis(200)); } }
    uninstall()
}
pub fn uninstall_alone() {
    match leave() {
        Ok(()) => unsafe { MessageBoxW(None, &HSTRING::from(t("Resume se ha quitado. Tus partidas siguen donde estaban.")), w!("Resume"), MB_ICONINFORMATION | MB_SETFOREGROUND); },
        Err(e) => fail(&e.to_string()),
    }
}
pub fn autostart() -> bool { reg(HKEY_CURRENT_USER, RUN, "Resume").is_some() }
pub fn set_autostart(on: bool) -> std::io::Result<()> {
    if !on { return if autostart() { win(unsafe { RegDeleteKeyValueW(HKEY_CURRENT_USER, &HSTRING::from(RUN), w!("Resume")) }) } else { Ok(()) }; }
    let exe = if program().is_file() { program() } else { me()? };
    reg_set(RUN, "Resume", &format!("\"{}\" --background", exe.display()))
}

#[cfg(test)]
mod tests {
    #[test]
    fn names() {
        for ok in ["main", "b ñ", "save0.bin", "console", "COM", "COM12", ".x"] { assert!(super::valid_name(ok), "{ok}"); }
        for bad in ["a:b", "C:", "nul", "CON.txt", "com1", "a.", "a ", "a\\b", "x?", "a\u{1}"] { assert!(!super::valid_name(bad), "{bad}"); }
    }
}

#[cfg(test)]
mod icon_tests {
    #[test]
    fn the_icon_takes_its_dot() { for size in [1, 2] { assert!(super::dotted(size).is_some()); } super::dot(2); super::dot(1); super::dot(0); }
}
