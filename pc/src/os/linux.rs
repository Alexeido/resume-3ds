//! What each system does in its own way: here, Linux.
use crate::azahar::{FAMILY, Running, is_emulator};
use crate::{conf, lang::t, log, tray::Ask};
use std::fs;
use std::io::{Read, Write};
use std::os::fd::{AsRawFd, FromRawFd};
use std::os::unix::net::UnixStream;
use std::path::{Path, PathBuf};
use std::sync::{Mutex, mpsc::Sender};
use std::time::{Duration, Instant};

fn home() -> PathBuf { std::env::var_os("HOME").map(PathBuf::from).unwrap_or_default() }
/// Where programs keep their things.
pub fn data() -> PathBuf { std::env::var_os("XDG_DATA_HOME").map(PathBuf::from).filter(|p| p.is_absolute()).unwrap_or_else(|| home().join(".local/share")) }
pub fn system() -> String { fs::read_to_string("/etc/os-release").ok().and_then(|s| s.lines().find_map(|l| l.strip_prefix("PRETTY_NAME=").map(|v| v.trim_matches('"').to_owned()))).unwrap_or_default() }
pub fn host() -> String { fs::read_to_string("/etc/hostname").unwrap_or_default() }
pub fn machine() -> String { fs::read_to_string("/etc/machine-id").unwrap_or_default() }
pub fn language() -> String { ["LC_ALL", "LC_MESSAGES", "LANG"].iter().find_map(|k| std::env::var(k).ok().filter(|v| !v.is_empty())).unwrap_or_default() }
/// The logo and the shape that suit this computer (pcart.rs).
pub fn looks() -> (&'static str, &'static str) {
    let read = |p: &str| std::fs::read_to_string(p).unwrap_or_default().trim().to_lowercase();
    let release = read("/etc/os-release");
    let ids: String = release.lines().filter(|l| l.starts_with("id=") || l.starts_with("id_like=") || l.starts_with("variant_id=") || l.starts_with("name=")).collect::<Vec<_>>().join(" ");
    let known = [("steamos", "steamos"), ("bazzite", "bazzite"), ("cachyos", "cachyos"), ("nobara", "nobara"), ("garuda", "garuda"), ("endeavour", "endeavour"), ("manjaro", "manjaro"),
        ("pop", "popos"), ("linuxmint", "mint"), ("zorin", "zorin"), ("elementary", "elementary"), ("nixos", "nixos"), ("suse", "opensuse"), ("ubuntu", "ubuntu"), ("fedora", "fedora"), ("arch", "arch"), ("debian", "debian")];
    let os = known.iter().find(|k| ids.contains(k.0)).map_or("linux", |k| k.1);
    let product = read("/sys/class/dmi/id/product_name");
    let form = match read("/sys/class/dmi/id/chassis_type").as_str() {
        _ if ["jupiter", "galileo", "rog ally", "legion go", "83e1", "claw"].iter().any(|n| product.contains(n)) => "deck",
        "8" | "9" | "10" | "14" | "31" | "32" => "laptop",
        "11" | "30" => "deck",
        "13" => "aio",
        "35" | "36" => "mini",
        _ => "tower",
    };
    (os, form)
}
/// A file that only this user can read, whole or not at all.
pub fn private(p: &std::path::Path, data: &[u8]) -> bool {
    use std::io::Write;
    use std::os::unix::fs::OpenOptionsExt;
    let tmp = p.with_extension("new");
    let _ = std::fs::remove_file(&tmp);
    std::fs::OpenOptions::new().write(true).create_new(true).mode(0o600).open(&tmp)
        .and_then(|mut f| f.write_all(data).and_then(|_| f.sync_all())).and_then(|_| std::fs::rename(&tmp, p)).is_ok()
}

pub fn rename(from: &Path, to: &Path) -> std::io::Result<()> { fs::rename(from, to) }
/// Names that would mean something else.
pub fn valid_name(n: &str) -> bool { !n.contains('\\') }

// ---- The emulator ----

/// Name, folder and, if they are apart, that of its settings.
pub fn emulators() -> Vec<(&'static str, PathBuf, Option<PathBuf>)> {
    let home = home();
    let conf = std::env::var_os("XDG_CONFIG_HOME").map(PathBuf::from).unwrap_or_else(|| home.join(".config"));
    [("Azahar", "azahar-emu", "org.azahar_emu.Azahar"), ("Lime3DS", "lime3ds-emu", "io.github.lime3ds.Lime3DS"), ("Citra", "citra-emu", "org.citra_emu.citra")].into_iter().flat_map(|(name, dir, flat)| {
        let app = home.join(".var/app").join(flat);
        [(name, data().join(dir), Some(conf.join(dir))), (name, app.join("data").join(dir), Some(app.join("config").join(dir)))]
    }).collect()
}

/// The emulator keeps the game's file open for as long as it runs, and closes it afterwards.
pub fn running() -> Running {
    use std::os::unix::fs::{FileTypeExt, MetadataExt};
    let me = unsafe { libc::getuid() };
    let mut out = Running::default();
    let Ok(all) = fs::read_dir("/proc") else { return Running { unsure: true, ..out } };
    for p in all.flatten() {
        let Some(pid) = p.file_name().to_str().and_then(|n| n.parse::<u32>().ok()) else { continue };
        let dir = p.path();
        let Ok(name) = fs::read_to_string(dir.join("comm")) else { continue };
        // In an AppImage the process is called "AppRun.wrapped": the file it comes from does say it. Its launcher
        // and those of sandboxes are also called "azahar", and have nothing open.
        if !is_emulator(&name) && !fs::read_link(dir.join("exe")).is_ok_and(|e| is_emulator(&e.file_name().unwrap_or_default().to_string_lossy())) { continue; }
        if fs::metadata(&dir).map(|m| m.uid()).ok() != Some(me) { continue; }
        let mut one = Running { emulator: true, program: program(&dir), ..Running::default() };
        let fds = fs::read_dir(dir.join("fd"));
        one.unsure = fds.is_err();
        for fd in fds.into_iter().flatten().flatten() {
            let Ok(m) = fs::metadata(fd.path()) else { continue };
            let t = m.file_type();
            if !t.is_file() || t.is_char_device() || m.len() < 0x200 { continue; }
            // Through /proc: it works even if the emulator lives in a sandbox and sees other paths.
            one.has_open(&fd.path(), || fs::read_link(fd.path()).unwrap_or_default());
        }
        out.join(one, pid);
    }
    out
}
fn program(dir: &Path) -> Option<String> {
    let env = fs::read(dir.join("environ")).unwrap_or_default();
    let var = |k: &[u8]| env.split(|&b| b == 0).find_map(|v| v.strip_prefix(k)).map(|v| String::from_utf8_lossy(v).into_owned());
    if let Some(id) = var(b"FLATPAK_ID=") { return Some(format!("flatpak:{id}")); }
    if let Some(a) = var(b"APPIMAGE=").filter(|a| Path::new(a).is_file()) { return Some(a); }
    let exe = fs::read_link(dir.join("exe")).ok()?.to_string_lossy().into_owned();
    Path::new(&exe).is_file().then_some(exe)
}

/// How to open the emulator when it has never been seen running.
pub fn guess_program() -> Option<String> {
    let path = std::env::var_os("PATH").unwrap_or_default();
    let home = home();
    let named = std::env::split_paths(&path).flat_map(|d| FAMILY.map(|f| d.join(f))).find(|p| p.is_file());
    if let Some(p) = named { return Some(p.to_string_lossy().into_owned()); }
    for id in ["org.azahar_emu.Azahar", "io.github.lime3ds.Lime3DS"] {
        if home.join(".local/share/flatpak/app").join(id).is_dir() || Path::new("/var/lib/flatpak/app").join(id).is_dir() { return Some(format!("flatpak:{id}")); }
    }
    // An AppImage, where people usually leave them.
    ["Applications", "AppImages", "Aplicaciones", "Downloads", "Descargas", "Desktop", "Escritorio", ".local/bin", "Emulation/tools"].iter()
        .flat_map(|d| fs::read_dir(home.join(d)).into_iter().flatten().flatten())
        .map(|f| f.path())
        .find(|p| { let n = p.file_name().unwrap_or_default().to_string_lossy().to_lowercase(); n.ends_with(".appimage") && FAMILY.iter().any(|f| n.starts_with(f)) })
        .map(|p| p.to_string_lossy().into_owned())
}

pub fn play(program: &str, game: Option<&Path>) -> std::io::Result<()> {
    let mut c = match program.strip_prefix("flatpak:") {
        Some(id) => { let mut c = std::process::Command::new("flatpak"); c.args(["run", id]); c }
        None => std::process::Command::new(program),
    };
    use std::os::unix::process::CommandExt;
    let mut child = c.args(game).stdin(std::process::Stdio::null()).stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null()).process_group(0).spawn()?;
    std::thread::spawn(move || child.wait());
    Ok(())
}

/// As with the X of its window: it saves its settings and, unless told not to, asks first. False: there is no window
/// within reach, as happens when the emulator uses Wayland by itself.
pub fn close(pids: &[u32]) -> bool { ask_to_close(pids).unwrap_or(false) }
fn ask_to_close(pids: &[u32]) -> Result<bool, Box<dyn std::error::Error>> {
    use x11rb::{connection::Connection, protocol::xproto::*};
    let (c, screen) = x11rb::connect(None)?;
    let root = c.setup().roots[screen].root;
    let atom = |n: &str| -> Result<u32, Box<dyn std::error::Error>> { Ok(c.intern_atom(false, n.as_bytes())?.reply()?.atom) };
    let (pid, name, shut, front) = (atom("_NET_WM_PID")?, atom("_NET_WM_NAME")?, atom("_NET_CLOSE_WINDOW")?, atom("_NET_ACTIVE_WINDOW")?);
    let get = |w, what| -> Result<GetPropertyReply, Box<dyn std::error::Error>> { Ok(c.get_property(false, w, what, AtomEnum::ANY, 0, 4096)?.reply()?) };
    let (mut ours, mut named) = (Vec::new(), Vec::new());
    for w in get(root, atom("_NET_CLIENT_LIST")?)?.value32().into_iter().flatten() {
        let (Ok(p), Ok(n)) = (get(w, pid), get(w, name)) else { continue }; // it may have just been closed
        let (p, n) = (p.value32().and_then(|mut v| v.next()).unwrap_or(0), String::from_utf8_lossy(&n.value).into_owned());
        if pids.contains(&p) { ours.push((w, n)); } else if n.contains(" | ") { named.push((w, n)); } // in a sandbox its numbers are others
    }
    let Some(w) = crate::azahar::main_window(ours).or_else(|| crate::azahar::main_window(named)) else { return Ok(false) };
    for (what, data) in [(front, [2, 0, 0, 0, 0]), (shut, [0, 2, 0, 0, 0])] {
        c.send_event(false, root, EventMask::SUBSTRUCTURE_REDIRECT | EventMask::SUBSTRUCTURE_NOTIFY, ClientMessageEvent::new(32, w, what, data))?;
    }
    c.get_input_focus()?.reply()?; // so that everything has gone out before leaving
    Ok(true)
}

/// One of the console.
pub fn quiet_command(name: &str) -> std::process::Command { std::process::Command::new(name) }

// ---- Only one at a time: opening it again shows the window of the one that is there ----

fn door() -> PathBuf {
    let base = std::env::var_os("XDG_RUNTIME_DIR").map(PathBuf::from).unwrap_or_else(conf::dir);
    let tag = conf::dir().to_string_lossy().bytes().fold(5381u32, |h, b| h.wrapping_mul(33) ^ b as u32);
    base.join(format!("resume-3ds-{tag:08x}.sock"))
}
/// Only one process at a time has this file locked, also while it changes mode: the lock goes through `exec`.
static LOCK: Mutex<Option<fs::File>> = Mutex::new(None);
fn take_lock() -> bool {
    let mut mine = LOCK.lock().unwrap();
    if mine.is_some() { return true; }
    let inherited = std::env::var("RESUME_LOCK").ok().and_then(|v| { let (pid, fd) = v.split_once(':')?; (pid.parse() == Ok(std::process::id())).then(|| fd.parse::<i32>().ok())? });
    if let Some(fd) = inherited {
        keep_on_exec(fd, false); // the programs it opens must not have it
        *mine = Some(unsafe { fs::File::from_raw_fd(fd) });
        return true;
    }
    let Ok(f) = fs::OpenOptions::new().write(true).create(true).truncate(false).open(door().with_extension("lock")) else { return true };
    if f.try_lock().is_err() { return false; }
    *mine = Some(f);
    true
}
fn keep_on_exec(fd: i32, yes: bool) { unsafe { libc::fcntl(fd, libc::F_SETFD, if yes { 0 } else { libc::FD_CLOEXEC }); } }
/// Whoever is there has heard it.
fn say(word: &str) -> bool {
    let Ok(mut s) = UnixStream::connect(door()) else { return false };
    let _ = s.set_read_timeout(Some(Duration::from_secs(1)));
    s.write_all(word.as_bytes()).is_ok() && s.shutdown(std::net::Shutdown::Write).is_ok() && s.read_exact(&mut [0]).is_ok()
}
pub fn already_running(word: &str) -> bool {
    let end = Instant::now() + Duration::from_secs(8);
    loop {
        if take_lock() {
            // Up to 0.1.1 there was no lock, and it doesn't answer: being able to connect is enough.
            return UnixStream::connect(door()).is_ok_and(|mut s| s.write_all(word.as_bytes()).is_ok());
        }
        // It may be starting, changing mode or closing: it is asked again.
        if word.is_empty() || say(word) || Instant::now() > end { return true; }
        std::thread::sleep(Duration::from_millis(50));
    }
}
pub fn close_door() { let _ = fs::remove_file(door()); }
/// `heard`: "show", because it was opened again, or "quit".
pub fn listen(heard: impl Fn(&str) + Send + 'static) {
    let _ = std::fs::remove_file(door());
    let Ok(l) = std::os::unix::net::UnixListener::bind(door()) else { return };
    std::thread::spawn(move || for s in l.incoming().flatten() {
        let mut w = String::new();
        let _ = s.set_read_timeout(Some(std::time::Duration::from_secs(1)));
        let _ = (&s).take(16).read_to_string(&mut w);
        if !w.is_empty() { heard(&w); let _ = (&s).write_all(b"."); }
    });
}


/// To the clipboard, with whatever the desktop has; if there is nothing, the code can still be read.
pub fn copy(text: &str) {
    for (p, a) in [("wl-copy", &[][..]), ("xclip", &["-selection", "clipboard"][..]), ("xsel", &["-ib"][..])] {
        if p == "wl-copy" && std::env::var_os("WAYLAND_DISPLAY").is_none() { continue; }
        if let Ok(mut c) = std::process::Command::new(p).args(a).stdin(std::process::Stdio::piped()).stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null()).spawn() {
            if let Some(mut i) = c.stdin.take() { let _ = i.write_all(text.as_bytes()); }
            std::thread::spawn(move || c.wait());
            return;
        }
    }
}

pub fn open(what: &str) { let _ = play("xdg-open", Some(Path::new(what))); }
/// The window comes to the front by itself here.
pub fn raise() {}
pub fn dress() {}
pub fn fail(text: &str) { eprintln!("Resume: {text}"); }
/// Before anything else.
pub fn start(_: &[String]) {}

// ---- The icon next to the clock, and the notifications ----

struct Icon(Sender<Ask>, u8);
static HANDLE: std::sync::Mutex<Option<ksni::blocking::Handle<Icon>>> = std::sync::Mutex::new(None);
/// The icon with its dot, or without it (tray::paint).
pub fn dot(size: u8) { let h = HANDLE.lock().unwrap().clone(); if let Some(h) = h { h.update(|i| i.1 = size); } }

impl ksni::Tray for Icon {
    fn id(&self) -> String { "resume-3ds".into() }
    fn title(&self) -> String { "Resume".into() }
    fn tool_tip(&self) -> ksni::ToolTip { ksni::ToolTip { title: "Resume".into(), ..Default::default() } }
    fn icon_pixmap(&self) -> Vec<ksni::Icon> {
        let Ok(i) = image::load_from_memory(include_bytes!("../../ui/icons/tray.png")) else { return Vec::new() };
        let mut i = i.into_rgba8();
        crate::tray::paint(&mut i, self.1);
        let (width, height) = (i.width() as i32, i.height() as i32);
        let mut data = i.into_raw();
        for p in data.chunks_exact_mut(4) { p.rotate_right(1); } // ARGB
        vec![ksni::Icon { width, height, data }]
    }
    fn activate(&mut self, _: i32, _: i32) { let _ = self.0.send(Ask::Open); }
    fn menu(&self) -> Vec<ksni::MenuItem<Self>> {
        use ksni::menu::{MenuItem, StandardItem};
        let item = |label, ask: fn() -> Ask| StandardItem { label, activate: Box::new(move |i: &mut Self| { let _ = i.0.send(ask()); }), ..Default::default() }.into();
        vec![item(t("Abrir Resume"), || Ask::Open), item(t("Sincronizar"), || Ask::Sync), MenuItem::Separator, item(t("Salir"), || Ask::Quit)]
    }
}

pub fn notify(title: String, text: String) {
    std::thread::spawn(move || { let _ = notify_rust::Notification::new().appname("Resume").icon("resume-3ds").summary(&title).body(&text).show(); });
}


pub fn tray(ask: Sender<Ask>) -> Option<impl FnOnce()> {
    // On starting the computer the clock's bar may not be there yet: the icon waits for it.
    use ksni::blocking::TrayMethods;
    match Icon(ask, 0).assume_sni_available(true).spawn() {
        Ok(i) => { *HANDLE.lock().unwrap() = Some(i.clone()); Some(move || { *HANDLE.lock().unwrap() = None; i.shutdown().wait() }) }
        Err(e) => { log(&format!("sin icono junto al reloj: {e}")); None }
    }
}

/// This same process, from the start, with a window or without it.
pub fn become_(hidden: bool) {
    use std::os::unix::process::CommandExt;
    let Ok(me) = me() else { return };
    let mut c = std::process::Command::new(me);
    if hidden { c.arg("--background"); }
    if let Some(f) = &*LOCK.lock().unwrap() {
        keep_on_exec(f.as_raw_fd(), true);
        c.env("RESUME_LOCK", format!("{}:{}", std::process::id(), f.as_raw_fd()));
    }
    log(&format!("no se pudo cambiar de modo: {}", c.exec()));
}


// ---- Memory ----

/// One heap for all the threads: with one each, they add up.
pub fn frugal() {
    #[cfg(target_env = "gnu")]
    unsafe { libc::mallopt(libc::M_ARENA_MAX, 1); }
}
/// What a sync used goes back to the system: this program spends its life waiting.
pub fn rest() {
    #[cfg(target_env = "gnu")]
    unsafe { libc::malloc_trim(0); }
    drop_code();
}
/// Its own code too, without a window: most of what is loaded was only for starting. These parts of the file
/// are never written, so letting go of them is safe: the system reads again the little that is still used.
fn drop_code() {
    if !crate::tray::HIDDEN.load(std::sync::atomic::Ordering::Relaxed) { return; }
    let (Ok(me), Ok(maps)) = (std::env::current_exe(), std::fs::read_to_string("/proc/self/maps")) else { return };
    let me = me.to_string_lossy().into_owned();
    for l in maps.lines().filter(|l| l.ends_with(&me)) {
        let mut w = l.split_whitespace();
        let (Some((a, b)), Some(perms)) = (w.next().and_then(|r| r.split_once('-')), w.next()) else { return };
        let (Ok(a), Ok(b)) = (usize::from_str_radix(a, 16), usize::from_str_radix(b, 16)) else { return };
        if perms != "r--p" && perms != "r-xp" { return; }
        unsafe { libc::madvise(a as *mut libc::c_void, b - a, libc::MADV_DONTNEED); }
        if perms == "r-xp" { return; } // what comes after the code was filled in on starting
    }
}


// ---- Installing is copying this same file to the user's folder, with its entry in the menu. Nothing needs an
// administrator, and nothing is left when it is removed ----

const ID: &str = "resume-3ds";
fn installed_to() -> PathBuf { home().join(".local/bin").join(ID) }
fn menu() -> PathBuf { data().join("applications").join(format!("{ID}.desktop")) }
fn icon() -> PathBuf { data().join("icons/hicolor/512x512/apps").join(format!("{ID}.png")) }
fn auto() -> PathBuf { std::env::var_os("XDG_CONFIG_HOME").map(PathBuf::from).unwrap_or_else(|| home().join(".config")).join("autostart").join(format!("{ID}.desktop")) }

/// This program's file, even if an update has replaced it while it was running.
pub fn me() -> std::io::Result<PathBuf> { std::env::current_exe().map(|p| PathBuf::from(p.to_string_lossy().trim_end_matches(" (deleted)"))) }
pub fn runnable(p: &Path) -> std::io::Result<()> { use std::os::unix::fs::PermissionsExt; fs::set_permissions(p, fs::Permissions::from_mode(0o755)) }
/// The new one in the place of this one.
pub fn swap(new: &Path, me: &Path) -> std::io::Result<()> { fs::rename(new, me) }
fn write(p: &Path, b: &[u8]) -> std::io::Result<()> { fs::create_dir_all(p.parent().unwrap())?; fs::write(p, b) }
/// As the .desktop format wants it.
fn quoted(p: &Path) -> String {
    let s = p.to_string_lossy().replace('\\', "\\\\\\\\").replace('"', "\\\\\"").replace('`', "\\\\`").replace('$', "\\\\$").replace('%', "%%");
    format!("\"{s}\"")
}
fn entry(exe: &Path, args: &str, icon: &str) -> String {
    format!("[Desktop Entry]\nType=Application\nName=Resume\nComment=3DS saves on your consoles and your computer\nComment[es]=Las partidas de tu 3DS, en tus consolas y en el PC\nExec={}{args}\nIcon={icon}\nTerminal=false\nCategories=Game;Utility;\nStartupWMClass={ID}\n", quoted(exe))
}

/// Installed, and this same version.
pub fn installed() -> bool {
    let p = installed_to();
    if !p.is_file() || !menu().is_file() { return false; }
    let Ok(me) = me() else { return true };
    if fs::canonicalize(&me).ok() == fs::canonicalize(&p).ok() { return true; }
    fs::metadata(&me).map(|m| m.len()).ok() == fs::metadata(&p).map(|m| m.len()).ok() && fs::read(me).ok() == fs::read(p).ok()
}
pub fn install() -> std::io::Result<()> {
    let to = installed_to();
    let from = me()?;
    fs::create_dir_all(to.parent().unwrap())?;
    if fs::canonicalize(&from).ok() != fs::canonicalize(&to).ok() {
        let tmp = to.with_extension("new"); // the old one may be running
        fs::copy(&from, &tmp)?;
        runnable(&tmp)?;
        fs::rename(&tmp, &to)?;
    }
    write(&icon(), include_bytes!("../../ui/icons/app.png"))?;
    write(&menu(), entry(&to, "", ID).as_bytes())?;
    if autostart() { set_autostart(true)?; } // from now on, the installed one
    Ok(())
}
pub fn uninstall() -> std::io::Result<()> {
    let auto_was = autostart();
    for p in [installed_to(), menu(), icon()] { if p.exists() { fs::remove_file(p)?; } }
    if auto_was { set_autostart(false)?; }
    Ok(())
}
pub fn leave() -> std::io::Result<()> { already_running("quit"); uninstall() }
pub fn uninstall_alone() { if let Err(e) = leave() { fail(&e.to_string()); } }
pub fn autostart() -> bool { auto().is_file() }
pub fn set_autostart(on: bool) -> std::io::Result<()> {
    if !on { return if auto().exists() { fs::remove_file(auto()) } else { Ok(()) }; }
    let exe = if installed_to().is_file() { installed_to() } else { me()? };
    write(&auto(), entry(&exe, " --background", ID).as_bytes())
}
