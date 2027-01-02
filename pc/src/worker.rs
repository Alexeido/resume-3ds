//! The thread that does everything: it uses the engine, keeps an eye on the emulator and talks to the account. The
//! window only sends it requests (Cmd) and draws what it answers (View).
use crate::{azahar, conf, engine, lang::{t, tf}, log, ncch, net, os, plat, update, vault};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering::Relaxed;
use std::sync::mpsc::{Receiver, RecvTimeoutError, Sender, channel};
use std::time::{Duration, Instant};

#[derive(Debug)]
pub enum Cmd {
    Sync, Rescan, SetEmu(PathBuf), Folder(PathBuf, bool), UseGh(String), Login, Pair(String, String), Me(String, String), Adopt(String), Remove(String), Ready,
    Select(Vec<(u64, bool)>), Choose(u64, &'static str), History(u64), Restore(u64, u32), Pin(u64, u32, bool),
    Export(u64, PathBuf), Import(u64, PathBuf), Report, Look, Update, Disconnect, Quit,
    #[cfg(feature = "test-hooks")]
    Crash,
    #[cfg(feature = "test-hooks")]
    Wait(Sender<()>), // answers when everything before it is done
}

#[derive(Clone, Default, Debug, PartialEq)]
pub struct Device { pub id: String, pub name: String, pub design: String, pub seen: u32, pub hw: String }
#[derive(Clone, Default, Debug, PartialEq)]
pub struct Game {
    pub tid: u64,
    pub name: String,
    pub selected: bool,
    pub here: bool,          // the game, or its save, is on this computer
    pub save: bool,
    pub file: Option<PathBuf>,
    pub early: bool,         // its save was put here before the game
    pub official: bool,
    pub state: engine::State,
    pub version: u32,
    pub created: u32,
    pub saved: u32,
    pub size: u32,
    pub by: String,
    pub by_design: String,
    pub on: Vec<usize>,      // devices that have it
    pub local_time: u32,
    pub open: bool,
    pub icon: bool,          // the account has its picture
}
#[derive(Clone, Default, Debug, PartialEq)]
pub struct Version { pub n: u32, pub created: u32, pub saved: u32, pub size: u32, pub pinned: bool, pub by: String, pub design: String }
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub enum Tone { #[default] Quiet, Good, Warn, Bad }
#[derive(Clone, Default, Debug)]
pub struct View {
    pub account: Option<engine::Account>,
    pub devices: Vec<Device>,
    pub games: Vec<Game>,
    pub emu: Option<azahar::Emu>,
    pub emus: Vec<azahar::Emu>,
    pub folders: Vec<(PathBuf, bool)>, // with games; true: chosen here, false: in the emulator
    pub running: azahar::Running,
    pub busy: String,
    pub status: (Tone, String),
    pub code: String,                // the one to type at github.com/login/device
    pub matches: Vec<Device>,        // computers of the account that may be this one
    pub history: Option<(u64, Vec<Version>)>,
    pub synced: Option<u32>,
    pub failed: bool,                // worth offering the report
    pub update: String,              // the version there is to change to
}
impl View { pub fn me(&self) -> Option<&Device> { let a = self.account.as_ref()?; self.devices.iter().find(|d| d.id == a.device) } }

pub enum Event { View(Box<View>), Notify(String, String), Icons, Done(&'static str, bool) }

const EVERY: Duration = Duration::from_secs(15 * 60);
const ENOUGH: u64 = 100 << 20; // under this, every save is kept here, whether or not its game is
const TICK: Duration = Duration::from_secs(3);
const CONFIG: &str = "server.txt";
const DAY: u32 = 24 * 3600; // between looking for new versions
const UPDATED: &str = "updated.txt"; // the version just changed to

pub fn start(out: impl Fn(Event) + Send + 'static) -> Sender<Cmd> {
    let (tx, rx) = channel();
    std::thread::Builder::new().name("engine".into()).stack_size(4 << 20).spawn(move || {
        let mut w = Worker { out: Box::new(out), rx, view: View::default(), seen: azahar::Seen::new(), last: None, retry: None, fails: 0, sent: String::new(), live: HashMap::new(), told: HashSet::new(), icons_tried: HashSet::new(), places: Vec::new(), stamp: 0, looked: 0, offered: String::new(), look_after: None, crashed: false };
        w.begin();
        w.run();
        *OVER.0.lock().unwrap() = true;
        OVER.1.notify_all();
    }).expect("thread");
    tx
}

static OVER: (std::sync::Mutex<bool>, std::sync::Condvar) = (std::sync::Mutex::new(false), std::sync::Condvar::new());
/// Until the thread has finished what it had in hand.
pub fn wait() {
    let o = OVER.0.lock().unwrap();
    drop(OVER.1.wait_timeout_while(o, Duration::from_secs(20), |over| !*over));
}

struct Watch { mtime: u32, since: Instant, uploaded: Option<Instant>, done: u32 }
struct Worker {
    out: Box<dyn Fn(Event) + Send>,
    rx: Receiver<Cmd>,
    view: View,
    seen: azahar::Seen,
    last: Option<Instant>,       // the last whole pass
    retry: Option<Instant>,
    fails: u32,
    sent: String,                // the library as the account has it
    live: HashMap<u64, Watch>,   // open games
    told: HashSet<(u64, u32, i32)>,
    icons_tried: HashSet<u64>,
    places: Vec<PathBuf>,        // where new games would appear, and how it was the last time
    stamp: u64,
    looked: u32,                 // when a new version was last looked for
    offered: String,             // the last one that was told
    look_after: Option<Instant>, // it couldn't be: not before this
    crashed: bool,               // the last time it closed because of an error, and it hasn't been reported
}
/// Left behind by an unexpected end (main.rs).
pub const CRASH: &str = "crash.txt";

fn data(p: &str) -> PathBuf { plat::with(|s| s.data.join(p)) }
fn hex(s: &str) -> String { s.bytes().map(|b| format!("{b:02x}")).collect() }
fn unhex(s: &str) -> String {
    if s == "-" { return String::new(); }
    let b: Vec<u8> = (0..s.len() / 2).filter_map(|i| s.get(i * 2..i * 2 + 2).and_then(|h| u8::from_str_radix(h, 16).ok())).collect();
    String::from_utf8_lossy(&b).into_owned()
}
fn write(p: &Path, text: &str) -> bool {
    let tmp = p.with_extension("new");
    std::fs::create_dir_all(p.parent().unwrap()).and_then(|_| std::fs::write(&tmp, text)).and_then(|_| os::rename(&tmp, p)).is_ok()
}

pub fn why(r: i32) -> String {
    match r {
        net::NOT_PAIRED => t("Todavía no hay una cuenta conectada."),
        net::OFFLINE | net::ERR_NET if net::clock_wrong() => t("La hora de este PC no es correcta, y así no se puede comprobar que sea GitHub."),
        net::OFFLINE | net::ERR_NET => tf("No se puede conectar. ¿Tienes internet? ({})", &[&net::why()]),
        net::ERR_AUTH => t("La cuenta ya no reconoce este PC. Conéctalo otra vez en Ajustes."),
        net::ERR_IO => t("No se pudo leer o escribir en el disco."),
        net::ERR_SERVER => t("La cuenta ha rechazado la petición."),
        net::CANCELLED => t("Interrumpido. Se reintentará."),
        net::ERR_SAVE => t("No se pudo leer o escribir una partida."),
        _ => t("La respuesta de la cuenta no es válida."),
    }
}

impl Worker {
    fn push(&self) { (self.out)(Event::View(Box::new(self.view.clone()))); }
    fn busy(&mut self, text: &str) { self.view.busy = if text.is_empty() { String::new() } else { t(text) }; self.push(); }
    fn done(&self, what: &'static str, ok: bool) { (self.out)(Event::Done(what, ok)); }

    fn begin(&mut self) {
        let _ = std::fs::create_dir_all(conf::dir());
        plat::with(|p| { p.data = conf::dir(); p.load_early(); });
        for d in ["state", "req", "backups", "tmp", "icons"] { let _ = std::fs::create_dir_all(data(d)); }
        self.view.account = std::fs::read_to_string(data(CONFIG)).ok().and_then(|s| engine::config(&s));
        self.emulator();
        if let Ok(s) = std::fs::read_to_string(data("cloud.txt")) { if self.view.account.is_some() { self.parse(&s); } }
        self.scan();
        self.merge();
        self.crashed = std::fs::remove_file(data(CRASH)).is_ok();
        self.about();
        self.versions();
        self.push();
    }

    // ---- New versions of this program ----

    /// What was known, and whether this one is new.
    fn versions(&mut self) {
        if let Ok(s) = std::fs::read_to_string(data("update.txt")) {
            let f: Vec<&str> = s.split_whitespace().collect();
            self.looked = f.first().and_then(|n| n.parse().ok()).unwrap_or(0);
            self.view.update = f.get(1).filter(|v| update::newer(v)).map(|v| v.to_string()).unwrap_or_default();
            self.offered = f.get(2).unwrap_or(&"-").to_string();
        }
        if let Ok(v) = std::fs::read_to_string(data(UPDATED)) {
            let _ = std::fs::remove_file(data(UPDATED));
            if v.trim() != env!("CARGO_PKG_VERSION") { return; }
            if os::installed() { if let Err(e) = os::install() { log(&format!("no se pudo poner al dia el menu: {e}")); } } // its entries say the version
            self.view.status = (Tone::Good, tf("Resume se ha actualizado a la versión {}.", &[v.trim()]));
        }
    }
    /// Once a day, by itself. Without a window, it is told once for each version.
    fn look(&mut self, by_hand: bool) {
        if !by_hand {
            if cfg!(feature = "test-hooks") && std::env::var_os("RESUME_VERSION").is_none() { return; }
            if plat::now().abs_diff(self.looked) < DAY || self.look_after.is_some_and(|l| Instant::now() < l) { return; }
        }
        match update::look() {
            Ok(v) => {
                self.look_after = None;
                self.looked = plat::now();
                self.view.update = v.unwrap_or_default();
                let new = !self.view.update.is_empty() && self.view.update != self.offered;
                if new {
                    log(&format!("hay una version nueva: {}", self.view.update));
                    self.offered = self.view.update.clone();
                    if crate::tray::HIDDEN.load(Relaxed) { (self.out)(Event::Notify(t("Hay una versión nueva de Resume"), t("Abre Resume y pulsa «Actualizar Resume»."))); }
                }
                let word = |s: &str| if s.is_empty() { "-".to_owned() } else { s.to_owned() };
                write(&data("update.txt"), &format!("{} {} {}\n", self.looked, word(&self.view.update), word(&self.offered)));
                if by_hand { self.view.status = if self.view.update.is_empty() { (Tone::Good, t("Tienes la última versión de Resume.")) } else { Default::default() }; }
            }
            Err(e) => {
                self.look_after = Some(Instant::now() + Duration::from_secs(3600));
                if by_hand { self.view.status = (Tone::Bad, why(e)); }
            }
        }
        self.push();
    }
    fn change_version(&mut self) {
        let v = self.view.update.clone();
        if v.is_empty() { return; }
        let mut view = self.view.clone();
        let (out, mut last) = (&self.out, 101);
        let mut show = |got: usize, all: usize| {
            let p = got * 100 / all.max(1);
            if p != last { last = p; view.busy = tf("Descargando la versión {}… {} %", &[&v, &p.to_string()]); out(Event::View(Box::new(view.clone()))); }
        };
        show(0, 1);
        let r = update::get(&mut show);
        log(&format!("actualizar a {v}: {}", r.as_ref().map_or_else(|e| e.clone(), |v| format!("hecho, {v}"))));
        let ok = r.is_ok();
        match r { Ok(v) => { write(&data(UPDATED), &v); } Err(e) => self.view.status = (Tone::Bad, e) }
        self.done("update", ok);
    }

    /// For the log, as the console app does.
    fn about(&self) {
        let system = os::system();
        log(&format!("---- iniciado, Resume PC {}, {system}, {}", env!("CARGO_PKG_VERSION"), self.view.emu.as_ref().map_or("sin emulador", |e| &e.name)));
    }

    fn emulator(&mut self) {
        self.view.emus = azahar::find();
        let picked = conf::get().emu.and_then(|p| azahar::at(&p, None).or_else(|| self.view.emus.iter().find(|e| e.user == p).cloned()));
        // The one found knows where its settings are, which may be in another folder.
        self.view.emu = picked.map(|p| self.view.emus.iter().find(|e| e.user == p.user).cloned().unwrap_or(p)).or_else(|| self.view.emus.first().cloned());
        plat::with(|p| p.emu = self.view.emu.clone());
        if !conf::get().program.is_some_and(|p| azahar::runs(&p)) { if let Some(p) = os::guess_program() { conf::change(|c| c.program = Some(p)); } }
    }

    fn run(&mut self) {
        let mut settled = false;
        loop {
            let ready = self.view.account.is_some() && conf::get().ready;
            // In the background, and with no emulator open, there is even less hurry.
            let slow = crate::tray::HIDDEN.load(Relaxed) && !self.view.running.emulator;
            match self.rx.recv_timeout(if slow { TICK * 2 } else { TICK }) {
                Ok(Cmd::Quit) | Err(RecvTimeoutError::Disconnected) => return,
                Ok(c) => { net::CANCEL.store(false, Relaxed); self.handle(c); self.busy(""); os::rest(); continue; }
                Err(RecvTimeoutError::Timeout) => {}
            }
            let was = self.watch();
            let now = self.view.running.clone();
            if !std::mem::replace(&mut settled, true) { os::rest(); } // what starting took
            else if now.games.is_empty() { self.look(false); }
            if !ready { continue; }
            let closed = was.games.difference(&now.games).next().is_some() || (was.unsure && !now.unsure);
            let due = self.retry.map_or_else(|| self.last.is_none_or(|l| l.elapsed() >= EVERY), |r| Instant::now() >= r);
            // On opening one, to know right away whether there is a newer save; and a game just copied gets its own.
            let opened = now.games.difference(&was.games).any(|t| self.view.games.iter().any(|g| g.tid == *t && g.selected));
            let fresh = self.look_around();
            if closed || opened || fresh || (now.emulator && !was.emulator) || due { self.sync(false); self.busy(""); os::rest(); }
            else { self.playing(&now); }
        }
    }

    /// The games whose file is on this computer.
    fn present() -> HashSet<u64> { plat::with(|p| p.titles.iter().filter(|t| t.1.file.is_some()).map(|t| *t.0).collect()) }

    /// Whether a game has appeared since the last time. Almost always it only checks some dates.
    fn look_around(&mut self) -> bool {
        if self.view.emu.is_none() {
            if self.view.running.emulator { self.emulator(); } // the first time, it makes its folders on opening
            return self.view.emu.is_some();
        }
        if azahar::stamp(&self.places, &self.seen) == self.stamp { return false; }
        let was = Self::present();
        self.emulator();
        self.scan();
        self.merge();
        self.push();
        let new: Vec<u64> = Self::present().difference(&was).copied().collect();
        for g in &new { log(&format!("{g:016X}: juego nuevo en este PC")); }
        !new.is_empty()
    }

    /// Looks at the emulator, and answers how it was before.
    fn watch(&mut self) -> azahar::Running {
        let now = os::running();
        if let Some(p) = &now.program { if !conf::get().program.is_some_and(|p| azahar::runs(&p)) { let p = p.clone(); conf::change(|c| c.program = Some(p)); } }
        for g in &now.games { plat::with(|p| { p.played.insert(*g, plat::now()); p.arrived(*g); }); }
        // Opened from a folder that nobody had told us about: from now on it is known where it is.
        if now.files != self.view.running.files {
            let (have, known) = (Self::present(), conf::get().files);
            let new: Vec<PathBuf> = now.files.iter().filter(|(t, f)| !have.contains(t) && !known.contains(f) && f.is_file()).map(|(_, f)| f.clone()).collect();
            if !new.is_empty() { conf::change(|c| c.files.extend(new)); self.stamp = 0; }
        }
        let was = std::mem::replace(&mut self.view.running, now.clone());
        if now != was {
            for g in &mut self.view.games { g.open = now.games.contains(&g.tid); }
            self.push();
            for g in now.games.difference(&was.games) { log(&format!("{g:016X}: abierto en el emulador")); }
            for g in was.games.difference(&now.games) { log(&format!("{g:016X}: cerrado")); self.live.remove(g); }
        }
        was
    }

    /// The save of an open game: it is uploaded when it has been still for a while, and at most every 15 minutes.
    fn playing(&mut self, now: &azahar::Running) {
        for &g in &now.games {
            if !self.view.games.iter().any(|x| x.tid == g && x.selected) { continue; }
            let m = plat::save_time(g);
            let w = self.live.entry(g).or_insert(Watch { mtime: m, since: Instant::now(), uploaded: None, done: 0 }); // the first look is free: it only reads the save here
            if m != w.mtime { w.mtime = m; w.since = Instant::now(); }
            if m == w.done || w.since.elapsed() < quiet() || w.uploaded.is_some_and(|u| u.elapsed() < EVERY) { continue; }
            w.done = m;
            w.uploaded = Some(Instant::now());
            self.busy("Subiendo la partida que acabas de guardar…");
            plat::LIVE.store(true, Relaxed);
            let (r, what) = engine::live(g);
            plat::LIVE.store(false, Relaxed);
            log(&format!("{g:016X}: jugando, {}", match (r, what) { (0, 0) => "sin cambios", (0, 1) => "subida", (0, 2) => "se deja para cuando se cierre", (0, 3) => "estaba guardando", _ => "no se pudo" }));
            if r != 0 || what == 3 { if let Some(w) = self.live.get_mut(&g) { w.done = 0; w.uploaded = None; w.since = Instant::now(); } }
            if r == 0 && what == 0 { if let Some(w) = self.live.get_mut(&g) { w.uploaded = None; } }
            if r == 0 && what == 1 { let _ = self.overview(); self.merge(); }
            self.busy("");
        }
    }

    fn handle(&mut self, c: Cmd) {
        match c {
            Cmd::Sync => { self.sync(true); self.done("sync", true); }
            Cmd::Rescan => { self.emulator(); self.scan(); self.merge(); }
            Cmd::SetEmu(p) => match azahar::at(&p, None).or_else(|| azahar::find().into_iter().find(|e| e.user == p)) {
                Some(_) => { conf::change(|c| c.emu = Some(p)); self.emulator(); self.scan(); self.merge(); self.view.status = Default::default(); self.done("emu", true); }
                None => { self.view.status = (Tone::Bad, t("Ahí no está Azahar. Elige la carpeta que contiene «sdmc».")); self.done("emu", false); }
            },
            Cmd::Folder(p, on) => {
                self.busy("Buscando juegos…");
                let was = Self::present();
                conf::change(|c| { c.folders.retain(|f| *f != p); if on { c.folders.push(p.clone()); } });
                self.emulator();
                self.scan();
                self.merge();
                let n = plat::with(|s| s.titles.values().filter(|t| t.file.as_ref().is_some_and(|f| f.starts_with(&p))).count());
                self.view.status = match (on, n) {
                    (false, _) => Default::default(),
                    _ if self.view.emu.is_none() => (Tone::Warn, t("No se ha encontrado Azahar. Ábrelo una vez, o elige su carpeta.")),
                    (_, 0) => (Tone::Warn, t("En esa carpeta no hay juegos que Azahar pueda abrir.")),
                    _ => (Tone::Good, tf("Carpeta añadida. Juegos encontrados: {}.", &[&n.to_string()])),
                };
                if Self::present().difference(&was).next().is_some() { self.retry = Some(Instant::now()); } // their saves, if the account has them
            }
            Cmd::UseGh(user) => {
                conf::change(|c| c.gh_user = Some(user));
                vault::drop_cached();
                self.join();
            }
            Cmd::Login => self.login(),
            Cmd::Pair(address, code) => {
                self.busy("Conectando con tu servidor…");
                engine::config_forget();
                let r = engine::pair(&address, &code, &self.name());
                if r == 0 { self.joined(); } else {
                    self.view.status = (Tone::Bad, if r == net::ERR_AUTH { t("El código no es válido. Pide uno nuevo en la página de tu servidor.") } else { why(r) });
                    self.reload();
                    self.done("join", false);
                }
            }
            Cmd::Me(name, design) => {
                conf::change(|c| { c.name = name.clone(); c.design = design.clone(); });
                self.busy("Guardando…");
                self.asking("me", |_| engine::ask(true, "/v1/me", Some(format!("{} {design}", hex(&name)).as_bytes()), 1024).map(|r| r.0));
                self.after();
            }
            Cmd::Adopt(id) => {
                self.busy("Recuperando este PC…");
                if self.asking("adopt", |_| engine::ask(true, "/v1/adopt", Some(id.as_bytes()), 1024).map(|r| r.0)) {
                    let _ = self.overview();
                    if let Some((n, d)) = self.view.me().map(|m| (m.name.clone(), m.design.clone())) { conf::change(|c| { c.name = n; c.design = d; }); }
                }
                engine::close();
            }
            Cmd::Ready => { conf::change(|c| c.ready = true); self.sync(true); }
            Cmd::Select(list) => { self.select(&list); if conf::get().ready { self.sync(true); } else { self.merge(); } }
            Cmd::Choose(tid, what) => {
                let v = self.view.games.iter().find(|g| g.tid == tid).map_or(0, |g| g.state.remote);
                write(&data(&format!("req/{tid:016X}.txt")), &if what == "undo" { what.into() } else { format!("{what} {v}") });
                if conf::get().ready { self.sync(true); }
            }
            Cmd::History(tid) => { self.busy("Consultando el historial…"); self.history(tid); engine::close(); }
            Cmd::Restore(tid, v) => {
                self.busy("Recuperando esa partida…");
                let parent = self.view.games.iter().find(|g| g.tid == tid).map_or(0, |g| g.version);
                let ok = self.asking("restore", |_| engine::ask(true, &format!("/v1/restore/{tid:016X}/{v}?parent={parent}"), None, 1024).map(|r| r.0));
                if ok { self.sync(true); self.history(tid); }
                engine::close();
            }
            Cmd::Pin(tid, v, on) => {
                if self.asking("pin", |_| engine::ask(true, &format!("/v1/pin/{tid:016X}/{v}?on={}", on as u8), None, 1024).map(|r| r.0)) { self.history(tid); }
                engine::close();
            }
            Cmd::Export(tid, to) => { self.busy("Exportando…"); let r = self.export(tid, &to); self.tell(r, "Partida exportada."); }
            Cmd::Import(tid, from) => {
                self.busy("Importando…");
                let r = self.import(tid, &from);
                let ok = r.is_ok();
                self.tell(r, "Partida importada. La anterior está en las copias de este PC.");
                if ok && conf::get().ready { let s = self.view.status.clone(); self.sync(true); if !self.view.failed { self.view.status = s; } }
            }
            Cmd::Report => self.report(),
            Cmd::Look => { self.busy("Buscando una versión nueva…"); self.look(true); }
            Cmd::Update => self.change_version(),
            Cmd::Remove(id) => {
                self.busy("Quitando el equipo…");
                if self.asking("remove", |_| engine::ask(true, "/v1/remove", Some(id.as_bytes()), 1024).map(|r| r.0)) {
                    let _ = self.overview();
                    self.view.status = (Tone::Good, t("Equipo quitado de tu cuenta."));
                }
                engine::close();
                self.merge();
            }
            Cmd::Disconnect => {
                if let Some(a) = self.view.account.as_ref().map(|a| a.device.clone()) { // without a connection, it stays in the list
                    self.busy("Cerrando sesión…");
                    let r = match engine::hello() { 0 => engine::ask(true, "/v1/remove", Some(a.as_bytes()), 1024).map(|r| r.0), e => Err(e) };
                    engine::close();
                    if r != Ok(200) { log(&format!("no se ha podido quitar este PC de la lista de la cuenta: {r:?}")); }
                }
                self.sign_out();
            }
            Cmd::Quit => {}
            #[cfg(feature = "test-hooks")]
            Cmd::Crash => panic!("en {}", std::env::home_dir().unwrap().join("x").display()),
            #[cfg(feature = "test-hooks")]
            Cmd::Wait(t) => { self.push(); let _ = t.send(()); }
        }
    }

    fn sign_out(&mut self) {
        let _ = std::fs::remove_file(data(CONFIG));
        let _ = std::fs::remove_file(data("cloud.txt"));
        let _ = std::fs::remove_file(data("games.synced"));
        let _ = std::fs::remove_file(data("games.txt")); // another account has its own choice
        conf::change(|c| { c.gh_user = None; c.ready = false; });
        vault::forget();
        engine::config_forget();
        self.view = View { emu: self.view.emu.take(), emus: std::mem::take(&mut self.view.emus), running: std::mem::take(&mut self.view.running), folders: std::mem::take(&mut self.view.folders), update: std::mem::take(&mut self.view.update), ..View::default() };
        self.sent.clear();
        self.merge();
        self.done("disconnect", true);
    }

    /// Removed from the account on another device: the engine has already deleted the permission.
    fn gone(&mut self) -> bool {
        if self.view.account.is_none() || data(CONFIG).exists() { return false; }
        plat::with(|p| p.news.clear());
        self.sign_out();
        let text = t("Este PC se ha quitado de tu cuenta desde otro equipo. Tus partidas siguen aquí.");
        self.view.status = (Tone::Warn, text.clone());
        (self.out)(Event::Notify(t("Sesión cerrada"), text));
        true
    }

    fn tell(&mut self, r: Result<(), String>, ok: &str) {
        let good = r.is_ok();
        self.view.status = match r { Ok(()) => (Tone::Good, t(ok)), Err(e) => (Tone::Bad, e) };
        self.done("file", good);
    }
    fn reload(&mut self) { self.view.account = std::fs::read_to_string(data(CONFIG)).ok().and_then(|s| engine::config(&s)); }
    fn after(&mut self) { let _ = self.overview(); engine::close(); self.merge(); }

    /// One request that changes something in the account.
    fn asking(&mut self, what: &'static str, f: impl Fn(&Self) -> Result<i32, i32>) -> bool {
        let r = match engine::hello() { 0 => f(self), e => Err(e) };
        let ok = r == Ok(200);
        if r == Err(net::ERR_AUTH) && self.gone() { return false; }
        if !ok { self.view.status = (Tone::Bad, match r { Err(e) => why(e),
            Ok(404) if what == "remove" => t("Tu servidor tiene una versión antigua de Resume. Actualízalo para poder quitar equipos."), Ok(409) => t("Otro equipo se ha adelantado. Revisa cómo está ahora e inténtalo de nuevo."), Ok(s) => tf("La cuenta ha rechazado la petición. ({})", &[&s.to_string()]) }); }
        self.done(what, ok);
        ok
    }

    // ---- Connecting ----

    fn name(&self) -> String {
        let n = conf::get().name;
        if !n.is_empty() { return n; }
        Some(os::host().trim().chars().take(20).collect::<String>()).filter(|s| !s.is_empty()).unwrap_or_else(|| "PC".into())
    }
    fn login(&mut self) {
        self.busy("Pidiendo un código a GitHub…");
        conf::change(|c| c.gh_user = None);
        vault::drop_cached();
        let (code, mut every, expires) = match engine::login_start(if cfg!(feature = "test-hooks") { "Ov23prueba" } else { env!("GH_OAUTH_ID") }) {
            Ok(l) => l,
            Err(e) => { self.view.status = (Tone::Bad, why(e)); self.done("join", false); return; }
        };
        self.view.code = code;
        self.view.status = Default::default();
        self.busy("Esperando a que lo escribas en GitHub…");
        let end = Instant::now() + Duration::from_secs(expires.into());
        let mut lost = 0;
        let r = loop {
            let next = Instant::now() + Duration::from_secs(every.into());
            while Instant::now() < next && !net::CANCEL.load(Relaxed) { std::thread::sleep(Duration::from_millis(100)); }
            if net::CANCEL.load(Relaxed) { break Err(String::new()); }
            if Instant::now() >= end { break Err(t("El código ha caducado. Pide otro.")); }
            match engine::login_poll() {
                Ok((0, i)) => { every = i; lost = 0; }
                Ok((1, _)) => break Ok(()),
                Ok((2, _)) => break Err(t("El código ha caducado. Pide otro.")),
                Ok(_) => break Err(t("Has rechazado el acceso en GitHub.")),
                Err(net::ERR_NET) if lost < 6 => lost += 1,
                Err(e) => break Err(why(e)),
            }
        };
        self.view.code.clear();
        match r {
            Ok(()) => self.join(),
            Err(e) => { net::CANCEL.store(false, Relaxed); self.view.status = (if e.is_empty() { Tone::Quiet } else { Tone::Bad }, e); self.done("join", false); }
        }
    }
    /// With the permission already kept: finds the repository, or creates it, and adds this computer.
    fn join(&mut self) {
        self.busy("Preparando tu cuenta…");
        let prefer = self.view.account.as_ref().map(|a| a.repo.clone()).unwrap_or_default();
        let bad = match engine::join(&prefer, &self.name()) {
            Ok(200) => return self.joined(),
            Ok(301) => t("Tu repositorio de partidas ha cambiado de nombre. Vuelve a llamarlo «resume-3ds-saves»."),
            Ok(s) => tf("GitHub no ha permitido preparar la cuenta. ({})", &[&s.to_string()]),
            Err(e) => why(e),
        };
        self.view.status = (Tone::Bad, bad);
        self.done("join", false);
    }
    fn joined(&mut self) {
        if !os::private(&data(CONFIG), engine::config_text().as_bytes()) { self.view.status = (Tone::Bad, why(net::ERR_IO)); return self.done("join", false); }
        self.reload();
        self.sent.clear();
        self.view.status = Default::default();
        self.scan();
        let r = if engine::hello() == 0 { self.overview() } else { net::ERR_NET };
        // The account's choice is the starting point. It is written down as already agreed with it, so that
        // what is removed before the first sync is removed there too.
        if r == 0 && !data("games.txt").exists() {
            let list: String = self.view.games.iter().filter(|g| g.selected).map(|g| format!("{:016X}\n", g.tid)).collect();
            let acct = self.view.account.as_ref().map(|a| a.acct.clone()).unwrap_or_default();
            write(&data("games.synced"), &format!("#{acct}\n{list}"));
            write(&data("games.txt"), &list);
        }
        self.merge();
        self.icons();
        engine::close();
        if r != 0 { self.view.status = (Tone::Bad, why(r)); }
        // Computers that are already there: this one may be one of them, with its disk wiped.
        let me = self.view.account.as_ref().map(|a| a.device.clone()).unwrap_or_default();
        let mine = self.fingerprint();
        let mut like: Vec<Device> = self.view.devices.iter().filter(|d| d.id != me && (d.design.starts_with("pc-") || (!mine.is_empty() && d.hw == mine))).cloned().collect();
        like.sort_by_key(|d| (d.hw != mine, std::cmp::Reverse(d.seen)));
        self.view.matches = like;
        self.done("join", r == 0);
    }
    /// It tells this computer apart if it ever comes back empty. The account never sees where it comes from.
    fn fingerprint(&self) -> String {
        let Some(a) = &self.view.account else { return String::new() };
        let id = os::machine();
        if id.trim().len() < 16 { return String::new(); }
        let mut h = engine::hmac(a.acct.as_bytes(), format!("Resume computer {}", id.trim()).as_bytes());
        for _ in 0..4000 { h = engine::hmac(a.acct.as_bytes(), &h); }
        h[..8].iter().map(|b| format!("{b:02x}")).collect()
    }

    // ---- Games ----

    fn scan(&mut self) {
        let c = conf::get();
        let titles = self.view.emu.as_ref().map(|e| azahar::library(e, &c.folders, &c.files, &mut self.seen)).unwrap_or_default();
        self.view.folders = c.folders.iter().map(|p| (p.clone(), true)).chain(self.view.emu.iter().flat_map(azahar::listed).filter(|(p, _)| !c.folders.contains(p)).map(|(p, _)| (p, false))).collect();
        plat::with(|p| p.titles = titles);
        plat::settle();
        self.places = self.view.emu.as_ref().map(|e| azahar::places(e, &c.folders)).unwrap_or_default();
        self.stamp = azahar::stamp(&self.places, &self.seen);
    }
    /// If all the saves together are small, they all come, so that they are already there when the game does.
    fn all(&self) -> bool { self.view.games.iter().filter(|g| g.selected && g.version > 0).map(|g| g.size as u64).sum::<u64>() < enough() }
    fn select(&mut self, list: &[(u64, bool)]) {
        let f = data("games.txt");
        let mut now: Vec<u64> = std::fs::read_to_string(&f).unwrap_or_default().lines().filter_map(|l| u64::from_str_radix(l.trim(), 16).ok()).collect();
        for &(tid, on) in list { now.retain(|&x| x != tid); if on { now.push(tid); } }
        write(&f, &now.iter().map(|x| format!("{x:016X}\n")).collect::<String>());
    }

    /// Everything known about each game, in a single list: the account's and this computer's.
    fn merge(&mut self) {
        let chosen: HashSet<u64> = std::fs::read_to_string(data("games.txt")).unwrap_or_default().lines().filter_map(|l| u64::from_str_radix(l.trim(), 16).ok()).collect();
        let titles = plat::with(|p| p.titles.clone());
        let mut all: HashMap<u64, Game> = self.view.games.drain(..).filter(|g| g.version > 0 || !g.on.is_empty() || !g.by.is_empty() || (g.selected && !g.here)).map(|g| (g.tid, g)).collect();
        for tid in titles.keys().chain(&chosen) { all.entry(*tid).or_insert_with(|| Game { tid: *tid, ..Game::default() }); }
        let order = crate::lang::title_order();
        for g in all.values_mut() {
            let l = titles.get(&g.tid);
            g.save = l.is_some_and(|l| l.save) || (engine::folder(g.tid).is_some() && plat::save_time(g.tid) > 0);
            g.here = l.is_some() || g.save;
            g.early = g.save && plat::with(|p| p.early.contains(&g.tid));
            g.file = l.and_then(|l| l.file.clone());
            g.selected = chosen.contains(&g.tid);
            g.official = engine::official(g.tid);
            g.open = self.view.running.games.contains(&g.tid);
            g.local_time = if g.save { plat::save_time(g.tid) } else { 0 };
            if let Some(n) = l.and_then(|l| order.iter().filter_map(|&i| l.info.names.get(i)).chain(&l.info.names).find(|n| !n.is_empty())) { if g.name.is_empty() || g.name.starts_with("0004") { g.name = n.clone(); } }
            if g.name.is_empty() { g.name = format!("{:016X}", g.tid); }
            g.state = engine::state(&std::fs::read_to_string(data(&format!("state/{:016X}.txt", g.tid))).unwrap_or_default());
        }
        let mut v: Vec<Game> = all.into_values().collect();
        v.sort_by_key(|g| (g.name.to_lowercase(), g.tid));
        plat::with(|p| p.names = v.iter().map(|g| (g.tid, g.name.clone())).collect());
        self.view.games = v;
        // The icon that came with the game: the best there is.
        for (tid, l) in titles {
            let to = data(&format!("icons/{tid:016X}.png"));
            if let Some(px) = l.info.icon.as_deref().and_then(ncch::icon_rgb).filter(|_| !to.exists()) { let _ = image::save_buffer(&to, &px, 48, 48, image::ExtendedColorType::Rgb8); }
        }
    }

    // ---- The account ----

    fn sync(&mut self, asked: bool) {
        if self.view.account.is_none() { return; }
        self.busy("Sincronizando…");
        self.retry = None;
        self.last = Some(Instant::now());
        self.watch();
        if self.view.emu.is_none() { self.emulator(); }
        plat::EPOCH.fetch_add(1, Relaxed); // here nobody warns when a save changes: they are all read
        self.scan();
        self.names();
        let moved = plat::MOVED.load(Relaxed);
        let (mut r, mut o);
        loop {
            let all = self.all();
            plat::with(|p| p.all = all);
            r = engine::sync(0).0;
            let hello = if net::CANCEL.load(Relaxed) { net::CANCELLED } else if r == net::ERR_NET || r == net::ERR_AUTH { r } else { engine::hello() };
            o = if hello == 0 { self.overview() } else { hello };
            self.scan();
            self.merge();
            // Something new in the account, which wasn't known when starting: one more pass, once per save.
            if o != 0 || self.view.emu.is_none() || !self.all() { break; }
            let new: Vec<_> = self.view.games.iter().filter(|g| g.selected && g.version > 0 && !g.here).map(|g| (g.tid, g.version, 8)).collect();
            if new.into_iter().filter(|n| self.told.insert(*n)).count() == 0 { break; }
            self.names();
        }
        if o == 0 { self.icons(); }
        engine::close();
        if self.gone() { return; }
        let r = if r != 0 { r } else { o };
        let waiting = r == net::CANCELLED && !self.view.running.games.is_empty() && !net::CANCEL.load(Relaxed); // the open game is not an error
        self.view.failed = !(r == 0 || waiting || r == net::CANCELLED || r == net::ERR_NET || r == net::OFFLINE);
        if r == 0 || waiting {
            self.fails = 0;
            self.view.synced = Some(plat::now());
            let n = plat::MOVED.load(Relaxed) - moved;
            let choose = self.view.games.iter().filter(|g| g.selected && matches!(g.state.status, b'C' | b'F')).count();
            self.view.status = if choose > 0 { (Tone::Warn, t("Hay partidas distintas aquí y en la nube: elige cuál conservar.")) }
                else if waiting { (Tone::Quiet, t("El juego abierto se sincronizará cuando lo cierres.")) }
                else if n == 1 { (Tone::Good, t("Todo al día. Una partida sincronizada.")) }
                else if n > 1 { (Tone::Good, tf("Todo al día. {} partidas sincronizadas.", &[&n.to_string()])) }
                else { (Tone::Good, t("Todo al día.")) };
            if self.crashed {
                self.view.failed = true;
                self.view.status = (Tone::Warn, t("La última vez, Resume se cerró por un error. Si informas, se podrá corregir."));
            }
        } else {
            log(&format!("sincronizar: resultado {r}, {}", net::why()));
            // By itself, and with nobody looking, a cut in the network isn't news.
            self.view.status = (if asked || self.view.failed { Tone::Bad } else { Tone::Quiet }, why(r));
            self.fails += 1;
            self.retry = Some(Instant::now() + Duration::from_secs([30, 60, 120, 300, 900][(self.fails as usize - 1).min(4)]));
        }
        self.notify();
    }

    /// Only what the user has to solve, and once each.
    fn notify(&mut self) {
        let news = plat::with(|p| std::mem::take(&mut p.news));
        for (tid, kind) in news {
            let Some(name) = (if tid == 0 { Some(String::new()) } else { self.view.games.iter().find(|g| g.tid == tid).map(|g| g.name.clone()) }) else { continue };
            let (title, text) = match kind {
                0 => (name, t("Hay una partida distinta en la nube. Abre Resume y elige cuál conservar.")),
                2 => (t("Resume ya no puede acceder a tu cuenta"), t("Abre Resume y conéctala otra vez en Ajustes.")),
                _ => continue,
            };
            (self.out)(Event::Notify(title, text));
        }
        for g in &self.view.games { // newer one in the cloud, with the game open: it can't be put in place
            if g.open && g.selected && g.version > g.state.base && self.told.insert((g.tid, g.version, 9)) {
                (self.out)(Event::Notify(g.name.clone(), tf("Hay una partida más nueva, de {}. Cierra el juego para descargarla.", &[&g.by])));
            }
        }
    }

    fn names(&self) { plat::with(|p| p.names = self.view.games.iter().map(|g| (g.tid, g.name.clone())).collect()); }

    /// Tells the account which games are here and brings how everything is. The connection stays open.
    fn overview(&mut self) -> i32 {
        let names: HashMap<u64, String> = self.view.games.iter().map(|g| (g.tid, g.name.clone())).collect();
        let mut lib: Vec<String> = plat::with(|p| p.titles.iter().filter(|(tid, l)| l.file.is_some() || !p.early.contains(tid)).filter_map(|(tid, l)| {
            let n = names.get(tid).filter(|n| !n.starts_with("0004")).cloned().or_else(|| l.info.names.iter().find(|n| !n.is_empty()).cloned())?;
            Some(format!("{tid:016X} {} {}\n", l.save as u8, hex(&n)))
        }).collect());
        lib.sort();
        let lib = lib.concat();
        if lib != self.sent {
            match engine::ask(true, "/v1/library", Some(lib.as_bytes()), 4096) { Ok((200, _)) => self.sent = lib, Ok(_) => {} Err(e) => return e }
        }
        let text = match engine::ask(false, &format!("/v1/overview?now={}", plat::now()), None, 1 << 20) {
            Ok((200, b)) => String::from_utf8_lossy(&b).into_owned(),
            Ok(_) => return net::ERR_SERVER,
            Err(e) => return e,
        };
        self.parse(&text);
        write(&data("cloud.txt"), &text);
        let hw = self.fingerprint();
        if !hw.is_empty() && self.view.me().is_some_and(|m| m.hw != hw) { let _ = engine::ask(true, "/v1/hw", Some(hw.as_bytes()), 1024); }
        0
    }

    fn parse(&mut self, text: &str) {
        let n = |s: &str| s.parse::<u32>().unwrap_or(0);
        let (mut devices, mut games) = (Vec::new(), Vec::new());
        for l in text.lines() {
            let f: Vec<&str> = l.split(' ').collect();
            match f[0] {
                "d" if f.len() >= 6 => devices.push(Device { id: f[1].into(), name: unhex(f[2]), design: f[3].into(), seen: n(f[4]), hw: f[5].into() }),
                "g" if f.len() >= 13 => games.push(Game {
                    tid: u64::from_str_radix(f[1], 16).unwrap_or(0), version: n(f[4]), created: n(f[5]), saved: n(f[6]), size: n(f[7]),
                    by: unhex(f[9]), by_design: f[10].into(), on: f[11].split(',').filter_map(|i| i.parse().ok()).collect(), name: unhex(f[12]), selected: f[2] == "1", icon: f[3] == "1", ..Game::default()
                }),
                _ => {}
            }
        }
        self.view.devices = devices;
        self.view.games = games;
    }

    fn history(&mut self, tid: u64) {
        let r = match engine::hello() { 0 => engine::ask(false, &format!("/v1/history/{tid:016X}?now={}", plat::now()), None, 1 << 20), e => Err(e) };
        let n = |s: &str| s.parse::<u32>().unwrap_or(0);
        match r {
            Ok((200, b)) => {
                let list = String::from_utf8_lossy(&b).lines().filter_map(|l| {
                    let f: Vec<&str> = l.split(' ').collect();
                    (f.len() >= 7).then(|| Version { n: n(f[0]), created: n(f[1]), size: n(f[2]), pinned: f[3] == "1", by: unhex(f[4]), design: f[5].into(), saved: n(f[6]) })
                }).collect();
                self.view.history = Some((tid, list));
            }
            Ok(_) => self.view.status = (Tone::Bad, why(net::ERR_SERVER)),
            Err(e) => self.view.status = (Tone::Bad, why(e)),
        }
    }

    /// Icons that are not here: from the public list of official games, and the rest from the account.
    fn icons(&mut self) {
        let there = |t: u64| data(&format!("icons/{t:016X}.png"));
        let missing: Vec<u64> = self.view.games.iter().map(|g| g.tid).filter(|&g| !self.icons_tried.contains(&g) && !there(g).exists()).collect();
        if cfg!(feature = "test-hooks") { return; }
        let (public, own): (Vec<u64>, Vec<u64>) = missing.into_iter().partition(|&g| icondb::path(g).is_some());
        let mut got = 0;
        let paths: Vec<String> = public.iter().filter_map(|&g| icondb::path(g)).collect();
        let mut asked = Vec::new();
        net::fetch("raw.githubusercontent.com", &paths, 65536, |i, body| {
            asked.push(public[i]);
            if let Some(px) = body.and_then(|b| image::load_from_memory_with_format(&b, image::ImageFormat::Jpeg).ok()) { if px.save(there(public[i])).is_ok() { got += 1; } }
        });
        // Ours that nobody has uploaded: homebrew that is only on this computer.
        let raw: Vec<u8> = plat::with(|p| self.view.games.iter().filter(|g| !g.icon && g.on.len() > 0 && icondb::path(g.tid).is_none())
            .filter_map(|g| p.titles.get(&g.tid).and_then(|t| t.info.icon.clone()).filter(|i| i.len() == 4608).map(|i| [&g.tid.to_le_bytes()[..], &i].concat())).take(16).flatten().collect());
        if !raw.is_empty() { let _ = engine::ask(true, "/v1/icons", Some(&raw), 4096); }
        for part in own.chunks(16) {
            let list: String = part.iter().map(|g| format!("{g:016X} ")).collect();
            let Ok((200, b)) = engine::ask(true, "/v1/icons/get", Some(list.as_bytes()), 16 * 4616) else { break };
            asked.extend(part);
            for r in b.chunks_exact(8 + 4608) {
                let tid = u64::from_le_bytes(r[..8].try_into().unwrap());
                if let Some(px) = ncch::icon_rgb(&r[8..]) { if part.contains(&tid) && image::save_buffer(there(tid), &px, 48, 48, image::ExtendedColorType::Rgb8).is_ok() { got += 1; } }
            }
        }
        self.icons_tried.extend(asked);
        if got > 0 { (self.out)(Event::Icons); }
    }

    // ---- By hand ----

    fn export(&mut self, tid: u64, to: &Path) -> Result<(), String> {
        let (path, here) = ("/3ds/SaveSync/tmp/export.sspk", data("tmp/export.sspk"));
        let open = self.view.running.games.contains(&tid);
        plat::LIVE.store(true, Relaxed); // reading is all it does
        let ok = engine::pack(tid, path);
        plat::LIVE.store(false, Relaxed);
        if !ok { return Err(t("No se ha podido leer la partida de este juego.")); }
        let r = std::fs::read(&here).ok().and_then(|b| crate::packzip::from_pack(&b)).and_then(|z| std::fs::write(to, z).ok());
        let _ = std::fs::remove_file(&here);
        if open { log("exportada con el juego abierto"); }
        r.ok_or_else(|| why(net::ERR_IO))
    }
    fn import(&mut self, tid: u64, from: &Path) -> Result<(), String> {
        if self.view.running.blocks(tid) { return Err(t("Cierra primero el juego en Azahar.")); }
        let b = std::fs::metadata(from).ok().filter(|m| m.len() < 64 << 20).and_then(|_| std::fs::read(from).ok()).ok_or_else(|| t("No se puede leer ese archivo."))?;
        let pack = if b.starts_with(b"SSPK") { b } else { crate::packzip::to_pack(&b, tid).ok_or_else(|| t("Ese archivo no es una partida exportada, o está dañado."))? };
        let (path, here) = ("/3ds/SaveSync/tmp/import.sspk", data("tmp/import.sspk"));
        std::fs::write(&here, pack).map_err(|_| why(net::ERR_IO))?;
        if !engine::pack_check(tid, path) { let _ = std::fs::remove_file(&here); return Err(t("Esa partida es de otro juego, o está dañada.")); }
        plat::EPOCH.fetch_add(1, Relaxed);
        let r = engine::put(tid, path);
        if !data("restore.txt").exists() { let _ = std::fs::remove_file(&here); }
        self.scan();
        self.merge();
        if r == 0 { Ok(()) } else if r == net::CANCELLED { Err(t("Cierra primero el juego en Azahar.")) } else { Err(why(r)) }
    }
    fn report(&mut self) {
        self.busy("Enviando el informe…");
        let system = os::system();
        let about = format!("Resume PC {}, {}", env!("CARGO_PKG_VERSION"), system.chars().filter(|c| c.is_ascii_graphic() || *c == ' ').take(40).collect::<String>());
        let r = engine::report(&about);
        engine::close();
        let ok = matches!(r, Ok((201, _)));
        self.view.status = match r {
            Ok((201, n)) => (Tone::Good, tf("Enviado. Es el informe {} de la página de Resume.", &[&n.to_string()])),
            Ok(_) => (Tone::Bad, t("Con esta cuenta no se puede enviar. El registro está en la carpeta de datos de Resume.")),
            Err(e) => (Tone::Bad, why(e)),
        };
        if ok { self.view.failed = false; self.crashed = false; }
        self.done("report", ok);
    }
}

fn enough() -> u64 {
    #[cfg(feature = "test-hooks")]
    if let Some(n) = std::env::var("RESUME_ENOUGH").ok().and_then(|n| n.parse().ok()) { return n; }
    ENOUGH
}
fn quiet() -> Duration {
    #[cfg(feature = "test-hooks")]
    if std::env::var_os("RESUME_FAST").is_some() { return Duration::from_secs(1); }
    Duration::from_secs(20)
}

/// Which official games have a public icon (app/icondb.txt, the same list as the console's).
mod icondb {
    use std::collections::HashMap;
    use std::sync::LazyLock;
    static LIST: LazyLock<(&str, HashMap<u32, &str>)> = LazyLock::new(|| {
        let mut l = include_str!("../../app/icondb.txt").lines();
        let commit = l.next().unwrap_or("");
        let mut m = HashMap::new();
        for line in l { let mut w = line.split(' '); let kind = w.next().unwrap_or(""); for id in w { if let Ok(id) = u32::from_str_radix(id, 16) { m.entry(id).or_insert(kind); } } }
        (commit, m)
    });
    pub fn path(tid: u64) -> Option<String> {
        if tid >> 32 != 0x0004_0000 || tid & 0xFF != 0 { return None; }
        LIST.1.get(&((tid as u32) >> 8)).map(|k| format!("/ghost-land/3dsdb/{}/db/3ds/{k}/{tid:016X}/icon.jpg", LIST.0))
    }
}
