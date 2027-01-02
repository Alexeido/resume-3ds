//! Resume for PC: one more "console" of the account, which keeps its saves in Azahar.
#![cfg_attr(windows, windows_subsystem = "windows")]
mod azahar;
mod conf;
mod engine;
mod lang;
mod ncch;
mod net;
#[cfg_attr(windows, path = "os/windows.rs")]
#[cfg_attr(not(windows), path = "os/linux.rs")]
mod os;
mod packzip;
mod pcart;
mod plat;
mod tray;
mod update;
mod vault;
mod worker;

use lang::{t, tf};
use slint::{Image, ModelRc, SharedString, VecModel};
use std::cell::RefCell;
use std::collections::HashMap;
use std::io::Write;
use std::path::{Path, PathBuf};
use std::rc::Rc;
use std::sync::atomic::Ordering::Relaxed;
use std::sync::mpsc::Sender;
use worker::{Cmd, Event, Game, Tone, View};

slint::include_modules!();

/// log.txt, next to the settings; when it gets big it starts again and the previous one is kept.
pub fn log(line: &str) {
    let p = conf::dir().join("log.txt");
    if std::fs::metadata(&p).is_ok_and(|m| m.len() > 256 * 1024) { let _ = std::fs::rename(&p, p.with_file_name("log.old.txt")); }
    let home = std::env::var(if cfg!(windows) { "USERPROFILE" } else { "HOME" }).unwrap_or_default(); // it has the user's name, and the log may be sent
    let line = if home.len() > 3 { line.replace(&home, "~") } else { line.to_owned() };
    if let Ok(mut f) = std::fs::OpenOptions::new().create(true).append(true).open(p) { let _ = writeln!(f, "{} {line}", chrono::Local::now().format("%Y-%m-%d %H:%M:%S")); }
}

struct Ui {
    app: slint::Weak<App>,
    tx: Sender<Cmd>,
    view: View,
    icons: HashMap<(u64, u32), Option<Image>>, // by size too
    scale: f32,
    arts: HashMap<String, Image>,
    design: pcart::Design,
    picks: Vec<(u64, bool)>,
    rows: Vec<GameRow>,
    editing: bool, // the picture is being changed from the settings, not for the first time
}
type Shared = Rc<RefCell<Ui>>;

fn model<T: Clone + 'static>(v: Vec<T>) -> ModelRc<T> { ModelRc::new(VecModel::from(v)) }
fn draw(svg: &str) -> Image { Image::load_from_svg_data(svg.as_bytes()).unwrap_or_default() }
fn tint(hex: &str) -> slint::Color {
    let v = u32::from_str_radix(hex.trim_start_matches('#'), 16).unwrap_or(0xFFFFFF);
    slint::Color::from_argb_encoded(0xFF00_0000 | v)
}

/// "hoy 14:03", "ayer 9:10", "26 dic"
fn when(at: u32) -> String {
    if at == 0 { return String::new(); }
    let Some(d) = chrono::DateTime::from_timestamp(at as i64, 0).map(|d| d.naive_utc()) else { return String::new() };
    let today = chrono::Local::now().naive_local();
    let days = (today.date() - d.date()).num_days();
    use chrono::{Datelike, Timelike};
    let hour = format!("{}:{:02}", d.hour(), d.minute());
    let month = t(["ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"][d.month0() as usize]);
    let ja = lang::now() == "ja"; // the other way round, and with no spaces
    match days {
        0 => tf("hoy {}", &[&hour]),
        1 => tf("ayer {}", &[&hour]),
        _ if ja && d.year() == today.year() => format!("{month}{}日 {hour}", d.day()),
        _ if ja => format!("{}年{month}{}日", d.year(), d.day()),
        _ if d.year() == today.year() => format!("{} {month}, {hour}", d.day()),
        _ => format!("{} {month} {}", d.day(), d.year()),
    }
}

/// The badge and the sentence of a game.
fn look(g: &Game, me: &str) -> (i32, String) {
    let by = if g.by == me || g.by.is_empty() { t("este PC") } else { g.by.clone() };
    if !g.selected { return (0, t("No se sincroniza.")); }
    if !g.here { return (6, if g.version > 0 { t("Su partida está en la nube. Falta el juego en este PC.") } else { t("Se sincroniza en tus otros equipos.") }); }
    if g.open { return (if g.state.status == b'O' { 1 } else { 2 }, t("Abierto ahora. Se actualizará cuando lo cierres.")); }
    match g.state.status {
        b'O' if g.early => (1, t("Su partida ya está en este PC. Falta el juego.")),
        b'O' => (1, tf("Al día. Última partida: {}.", &[&by])),
        b'U' => (2, t("Pendiente de subir.")),
        b'D' => (3, tf("Hay una partida más nueva, de {}.", &[&by])),
        b'C' | b'F' => (4, t("Dos partidas distintas: elige una.")),
        b'N' => (3, t("No se ha podido crear su partida. Abre el juego una vez en Azahar.")),
        b'E' => (5, t("No ha funcionado. Inténtalo de nuevo y, si se repite, informa del error.")),
        _ if g.version > 0 || g.save => (0, t("Elegido. Aún sin sincronizar.")),
        _ => (0, t("Elegido. Todavía no tiene partida.")),
    }
}

/// The games' icons are only 48 pixels wide. Enlarged as they are, every pixel can be seen; with xBRZ, the filter of the
/// emulators, lines and edges stay clean.
fn smooth(from: &Path, px: u32) -> Option<Image> {
    let mut i = image::open(from).ok()?.to_rgba8();
    let (w, h) = i.dimensions();
    if w == 0 || h == 0 || px == 0 { return None; }
    if px > w && w.max(h) <= 128 {
        let by = (px.div_ceil(w) + 1).clamp(2, 6);
        i = image::RgbaImage::from_raw(w * by, h * by, xbrz::scale_rgba(&i, w as usize, h as usize, by as usize))?;
    }
    if i.width() != px { i = image::imageops::resize(&i, px, (px * h / w).max(1), image::imageops::FilterType::CatmullRom); }
    Some(Image::from_rgba8(slint::SharedPixelBuffer::clone_from_slice(&i, i.width(), i.height())))
}

impl Ui {
    /// At the size it is drawn with, in the window's units.
    fn icon(&mut self, tid: u64, size: f32) -> Image {
        let px = (size * self.scale).round() as u32;
        self.icons.entry((tid, px)).or_insert_with(|| smooth(&conf::dir().join(format!("icons/{tid:016X}.png")), px)).clone()
            .unwrap_or_else(|| draw("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 48 48\"><rect width=\"48\" height=\"48\" rx=\"8\" fill=\"#C9D8E6\"/><path d=\"M15 18h18a8 8 0 0 1 7.800 6.600l1 6a4 4 0 0 1-7 3L32 31H16l-2.800 2.600a4 4 0 0 1-7-3l1-6A8 8 0 0 1 15 18z\" fill=\"#fff\"/></svg>"))
    }
    fn art(&mut self, design: &str) -> Image { self.arts.entry(design.to_owned()).or_insert_with(|| draw(&pcart::svg(design))).clone() }
    fn my_name(&self) -> String { self.view.me().map(|m| m.name.clone()).unwrap_or_else(|| conf::get().name) }
    fn my_design(&self) -> String { self.view.me().map(|m| m.design.clone()).filter(|d| d.len() > 1).unwrap_or_else(|| conf::get().design) }
    fn size(n: u32) -> String { if n >= 1 << 20 { format!("{:.1} MB", n as f32 / 1048576.0) } else { format!("{} KB", n.div_ceil(1024)) } }

    /// Not synced, and nowhere else.
    fn only_here(&self, g: &Game) -> bool {
        let me = self.view.account.as_ref().and_then(|a| self.view.devices.iter().position(|d| d.id == a.device));
        !g.selected && g.version == 0 && g.on.iter().all(|&d| Some(d) == me)
    }
    /// The first tab is what can be played here; the other two, the account. A save without its game has to be somewhere too.
    fn in_tab(&self, g: &Game, tab: usize) -> bool {
        match tab { 0 => g.file.is_some() || g.open || self.only_here(g), 1 => g.selected, _ => !g.selected && !self.only_here(g) }
    }

    /// Everything that depends on the page, the tab and the search, and on what the worker says.
    fn refresh(&mut self) {
        let Some(app) = self.app.upgrade() else { return };
        let me = self.my_name();
        let scale = app.window().scale_factor();
        if scale != self.scale { self.scale = scale; self.icons.clear(); self.rows.clear(); } // on another screen
        let v = self.view.clone();
        let search = app.get_search().to_lowercase();
        let tab = app.get_tab() as usize;
        let mut counts = [0; 3];
        let mut rows = Vec::new();
        for g in &v.games {
            for (i, n) in counts.iter_mut().enumerate() { *n += self.in_tab(g, i) as i32; }
            if !self.in_tab(g, tab) || !g.name.to_lowercase().contains(&search) { continue; }
            let (badge, sub) = look(g, &me);
            rows.push(GameRow { id: format!("{:016X}", g.tid).into(), name: g.name.strip_prefix("The Legend of ").unwrap_or(&g.name).into(), icon: self.icon(g.tid, 76.0), gray: g.file.is_none() && !g.open, badge, open: g.open, sub: sub.into() });
        }
        rows.sort_by_key(|r| (r.badge != 4, tab == 0 && r.gray)); // what has to be solved, first
        if rows != self.rows { app.set_games(model(rows.clone())); self.rows = rows; }
        app.set_counts(model(counts.to_vec()));
        app.set_version(env!("CARGO_PKG_VERSION").into());
        app.set_update(v.update.as_str().into());
        app.set_account(v.account.as_ref().map(|a| if a.repo.is_empty() { a.host.clone() } else { format!("github.com/{}", a.repo) }).unwrap_or_default().into());
        app.set_can_report(v.account.as_ref().is_some_and(|a| !a.repo.is_empty()));
        app.set_my_name(me.as_str().into());
        let mine = self.my_design();
        app.set_my_art(self.art(&mine));
        app.set_busy(v.busy.as_str().into());
        app.set_status(v.status.1.as_str().into());
        app.set_tone(match v.status.0 { Tone::Quiet => 0, Tone::Good => 1, Tone::Warn => 2, Tone::Bad => 3 });
        app.set_last(v.synced.map(|s| when(s)).unwrap_or_default().into());
        app.set_failed(v.failed);
        app.set_code(v.code.as_str().into());
        app.set_emulator_open(v.running.emulator);
        app.set_game_open(!v.running.games.is_empty() || v.running.unsure);
        app.set_folders(model(v.folders.iter().map(|(p, own)| Folder { path: p.to_string_lossy().as_ref().into(), own: *own }).collect()));
        let open: Vec<&str> = v.games.iter().filter(|g| g.open).map(|g| g.name.as_str()).collect();
        app.set_playing(if open.is_empty() { t("Azahar está abierto") } else { open.join(", ") }.into());
        app.set_emu_name(v.emu.as_ref().map(|e| e.name.as_str()).unwrap_or("").into());
        app.set_emu_path(v.emu.as_ref().map(|e| e.user.to_string_lossy().into_owned()).unwrap_or_default().into());
        app.set_emu_others(model(v.emus.iter().filter(|e| Some(&e.user) != v.emu.as_ref().map(|e| &e.user)).map(|e| SharedString::from(e.user.to_string_lossy().as_ref())).collect()));
        let c = conf::get();
        app.set_background_on(c.background);
        app.set_autostart(os::autostart());
        app.set_language(lang::now().into());
        app.set_languages(model(lang::names().map(|(code, name)| Tongue { code: code.into(), name: name.into() }).collect()));
        app.set_program(c.program.unwrap_or_default().into());
        let mut devs = Vec::new();
        for d in &v.devices {
            let is_me = v.account.as_ref().is_some_and(|a| a.device == d.id);
            let games = v.games.iter().filter(|g| g.on.contains(&devs.len())).count();
            let sub = if is_me { tf("Este PC · {} juegos", &[&games.to_string()]) } else { format!("{}\n{}", tf("{} juegos", &[&games.to_string()]), when(d.seen)) };
            devs.push(Dev { id: d.id.as_str().into(), name: d.name.as_str().into(), art: self.art(&d.design), sub: sub.into(), me: is_me });
        }
        app.set_devices(model(devs.clone()));
        app.set_matches(model(v.matches.iter().take(4).map(|d| Dev { id: d.id.as_str().into(), name: d.name.as_str().into(), art: self.art(&d.design), sub: tf("Última vez: {}", &[&when(d.seen)]).into(), me: false }).collect()));

        // News: the latest saves, from anywhere.
        let mut last: Vec<&Game> = v.games.iter().filter(|g| g.version > 0 && g.created > 0).collect();
        last.sort_by_key(|g| std::cmp::Reverse(g.created));
        app.set_has_news(last.iter().any(|g| g.created > c.seen && g.by != me));
        let news = last.iter().take(60).map(|g| News { id: format!("{:016X}", g.tid).into(), name: g.name.as_str().into(), icon: self.icon(g.tid, 48.0), text: tf("Partida {}, guardada en {}", &[&g.version.to_string(), &g.by]).into(), when: when(g.created).into(), art: self.art(&g.by_design) }).collect();
        app.set_news(model(news));

        // The game being looked at.
        let id = app.get_current();
        let Some(g) = v.games.iter().find(|g| format!("{:016X}", g.tid) == id.as_str()) else { app.set_current("".into()); return };
        let (badge, state) = look(g, &me);
        let conflict = g.selected && g.here && matches!(g.state.status, b'C' | b'F');
        app.set_info(GameInfo {
            id: id.clone(), name: g.name.as_str().into(), icon: self.icon(g.tid, 66.0), kind: format!("{} · {id}", if g.official { t("Oficial") } else { t("Homebrew u otros") }).into(),
            badge, state: state.into(), selected: g.selected, here: g.here, playable: g.file.is_some(), save: g.save, conflict, undo: g.state.backups > 0, cloud: g.version > 0,
            local_when: when(g.local_time).into(), cloud_when: when(if g.saved > 0 { g.saved } else { g.created }).into(), cloud_by: g.by.as_str().into(), cloud_art: self.art(&g.by_design), open: g.open,
        });
        app.set_on_devices(model(g.on.iter().filter_map(|&i| devs.get(i).cloned()).collect()));
        let hist = v.history.as_ref().filter(|h| h.0 == g.tid);
        app.set_history_open(hist.is_some());
        let list = hist.map(|h| h.1.iter().map(|x| Ver { n: x.n as i32, title: when(if x.saved > 0 { x.saved } else { x.created }).into(), sub: format!("{} · {} · {}", tf("Partida {}", &[&x.n.to_string()]), x.by, Ui::size(x.size)).into(), art: self.art(&x.design), pinned: x.pinned, current: x.n == g.version }).collect()).unwrap_or_default();
        app.set_history(model(list));
    }

    // ---- The picture ----

    fn builder(&mut self) {
        let Some(app) = self.app.upgrade() else { return };
        let d = self.design.clone();
        app.set_art(draw(&d.svg()));
        app.set_forms(model((0..pcart::FORMS.len()).map(|form| Pic { name: t(pcart::FORMS[form].1).into(), art: draw(&pcart::Design { form, ..d.clone() }.svg()), ..Pic::default() }).collect()));
        app.set_b_form(d.form as i32);
        app.set_b_color(d.color as i32);
        app.set_b_light(d.light as i32);
        app.set_b_os(d.os as i32);
        app.set_b_glass(d.window);
        app.set_b_can_glass(d.has_window());
    }
    fn builder_lists(&mut self) {
        let Some(app) = self.app.upgrade() else { return };
        app.set_colors(model(pcart::COLORS.iter().map(|c| Pic { name: t(c.1).into(), tint: tint(c.2), ..Pic::default() }).collect()));
        app.set_lights(model(pcart::LIGHTS.iter().map(|c| Pic { name: t(c.1).into(), tint: tint(c.2), ..Pic::default() }).collect()));
        app.set_systems(model(pcart::systems().iter().map(|o| Pic { name: t(&o.name).into(), art: draw(&o.tile()), group: o.group.as_str().into(), ..Pic::default() }).collect()));
    }
    fn edit_me(&mut self) {
        let Some(app) = self.app.upgrade() else { return };
        self.design = pcart::Design::parse(&self.my_design()).unwrap_or_else(pcart::Design::guess);
        let name = self.my_name();
        app.set_b_name(if name.is_empty() { "PC".into() } else { name.into() });
        self.builder_lists();
        self.builder();
        app.set_step(6);
    }

    // ---- The first time ----

    fn next(&mut self, after: i32) {
        let Some(app) = self.app.upgrade() else { return };
        let c = conf::get();
        let mut step = after + 1;
        if step == 1 && (os::installed() || c.no_install) { step = 2; }
        if step == 2 && self.view.account.is_some() { step = 6; }
        if step == 2 {
            app.set_gh_accounts(model(Vec::new()));
            let weak = self.app.clone();
            std::thread::spawn(move || { // asking `gh` takes a moment
                let l = vault::gh_accounts();
                let _ = weak.upgrade_in_event_loop(move |a| a.set_gh_accounts(model(l.into_iter().map(SharedString::from).collect())));
            });
        }
        if c.ready { step = 0; }
        if step == 6 { return self.edit_me(); }
        if step == 8 { self.pick_games(); }
        app.set_step(step);
    }
    fn pick_games(&mut self) {
        let Some(app) = self.app.upgrade() else { return };
        let first = self.picks.is_empty();
        let old: HashMap<u64, bool> = self.picks.drain(..).collect();
        // The account's choice counts; what is only here starts chosen if it is official and has a save.
        let mut list: Vec<(&Game, bool)> = self.view.games.iter().map(|g| (g, if first { g.selected || (self.only_here(g) && g.official && g.save) } else { old.get(&g.tid).copied().unwrap_or(g.selected) })).collect();
        list.sort_by_key(|(g, on)| (!g.here, !(if first { *on } else { g.save })));
        self.picks = list.iter().map(|(g, on)| (g.tid, *on)).collect();
        let games: Vec<Game> = list.into_iter().map(|(g, _)| g.clone()).collect();
        let rows = games.iter().enumerate().map(|(i, g)| Pick { id: format!("{:016X}", g.tid).into(), name: g.name.as_str().into(), icon: self.icon(g.tid, 42.0), on: self.picks[i].1,
            sub: match (g.save, g.version > 0) { (true, true) => t("Con partida aquí y en la nube"), (true, false) => t("Con partida aquí"), (false, true) => t("Con partida en la nube"), _ => t("Todavía sin partida") }.into() }).collect();
        app.set_picks(model(rows));
    }
}

fn question(app: &App, id: String, title: String, text: String, ok: String, danger: bool) {
    app.set_ask_title(title.into());
    app.set_ask_text(text.into());
    app.set_ask_ok(ok.into());
    app.set_ask_danger(danger);
    app.set_ask_id(id.into());
}

fn act(ui: &Shared, what: &str, arg: &str) {
    let mut u = ui.borrow_mut();
    let Some(app) = u.app.upgrade() else { return };
    let tid = u64::from_str_radix(arg, 16).unwrap_or(0);
    let game = u.view.games.iter().find(|g| g.tid == tid).cloned();
    let name = game.as_ref().map(|g| g.name.clone()).unwrap_or_default();
    let send = |c: Cmd| { let _ = u.tx.send(c); };
    match what {
        "sync" => send(Cmd::Sync),
        "open" => { u.view.history = None; u.refresh(); }
        "go" => { app.set_page(0); if let Some(g) = &game { app.set_tab((0..3).find(|&i| u.in_tab(g, i)).unwrap_or(0) as i32); } app.set_search("".into()); app.set_current(arg.into()); u.refresh(); }
        "seen" => { let last = u.view.games.iter().map(|g| g.created).max().unwrap_or(0); conf::change(|c| c.seen = last); u.refresh(); }
        "select" => send(Cmd::Select(vec![(tid, true)])),
        "ask-unselect" => question(&app, format!("unselect {arg}"), tf("¿Dejar de sincronizar {}?", &[&name]), t("Dejará de sincronizarse en todos tus equipos. No se borra ninguna partida, ni aquí ni en la nube."), t("Dejar de sincronizar"), false),
        "local" | "cloud" => {
            let here = what == "local";
            question(&app, format!("{what} {arg}"), if here { t("¿Conservar la de este PC?") } else { t("¿Conservar la de la nube?") },
                if here { t("Se subirá, y tus otros equipos la descargarán. La de la nube seguirá en el historial.") } else { t("Sustituirá a la de este PC. Antes se guarda una copia, y podrás volver a ella.") }, t("Sí, esta"), false);
        }
        "ask-undo" => question(&app, format!("undo {arg}"), t("¿Volver a la partida anterior?"), t("Se recupera la que había en este PC antes de la última descarga. La de ahora también se guarda."), t("Volver"), false),
        "ask-restore" => { let id = app.get_current(); question(&app, format!("restore {id} {arg}"), tf("¿Recuperar la partida {}?", &[arg]), t("Pasará a ser la última en todos tus equipos. Las demás siguen en el historial."), t("Recuperar"), false) }
        "ask-import" => question(&app, format!("import {arg}"), tf("¿Importar una partida de {}?", &[&name]), t("Sustituirá a la de este PC. Antes se guarda una copia, y podrás volver a ella."), t("Elegir archivo"), false),
        "ask-disconnect" => question(&app, "disconnect".into(), t("¿Cerrar sesión en este PC?"), t("Dejará de sincronizar y saldrá de la lista de tus equipos. Tus partidas no se borran, ni aquí ni en la nube."), t("Cerrar sesión"), true),
        "ask-remove" => {
            let Some(d) = u.view.devices.iter().find(|d| d.id == arg) else { return };
            let mut text = t("Dejará de sincronizar, y su sesión se cerrará cuando se conecte. Sus partidas no se borran.");
            if u.view.account.as_ref().is_some_and(|a| !a.repo.is_empty()) { text = format!("{text}\n\n{}", t("Si lo has perdido, quita también el permiso de Resume en la web de GitHub. Después tendrás que volver a entrar en los demás.")); }
            question(&app, format!("remove {arg}"), tf("¿Quitar {}?", &[&d.name]), text, t("Quitar"), true);
        }
        "ask-report" if !app.get_can_report() => question(&app, "by-hand".into(), t("Informar de un error"), t("Se abrirán la página de Resume en GitHub y la carpeta del registro. Adjunta solo el archivo log.txt: los demás son privados."), t("Abrir"), false),
        "ask-report" => question(&app, "report".into(), t("Informar de un error"), t("Se abrirá un informe público en GitHub, con tu usuario y el registro de Resume. No incluye partidas ni contraseñas."), t("Enviar"), false),
        "yes" => {
            let mut w = arg.split(' ');
            let (kind, tid) = (w.next().unwrap_or(""), w.next().and_then(|x| u64::from_str_radix(x, 16).ok()).unwrap_or(0));
            match kind {
                "remove" => send(Cmd::Remove(arg[7..].into())),
                "unselect" => send(Cmd::Select(vec![(tid, false)])),
                "local" => send(Cmd::Choose(tid, "local")),
                "cloud" => send(Cmd::Choose(tid, "cloud")),
                "undo" => send(Cmd::Choose(tid, "undo")),
                "restore" => send(Cmd::Restore(tid, w.next().and_then(|v| v.parse().ok()).unwrap_or(0))),
                "disconnect" => send(Cmd::Disconnect),
                "report" => send(Cmd::Report),
                "by-hand" => { os::open(&conf::dir().to_string_lossy()); os::open("https://github.com/Alexeido/resume-3ds/issues/new/choose"); }
                "import" => { let tx = u.tx.clone(); std::thread::spawn(move || if let Some(p) = rfd::FileDialog::new().add_filter("Resume", &["zip", "sspk"]).pick_file() { let _ = tx.send(Cmd::Import(tid, p)); }); }
                _ => {}
            }
        }
        "export" => {
            let tx = u.tx.clone();
            let clean: String = name.chars().map(|c| if c.is_alphanumeric() || " -_'!&.".contains(c) { c } else { ' ' }).collect();
            std::thread::spawn(move || if let Some(p) = rfd::FileDialog::new().set_file_name(format!("{}.zip", clean.trim())).save_file() { let _ = tx.send(Cmd::Export(tid, p)); });
        }
        "history" => send(Cmd::History(tid)),
        "play" => {
            let program = conf::get().program.filter(|p| azahar::runs(p)).or_else(os::guess_program);
            match (program, game.and_then(|g| g.file)) {
                (Some(p), Some(f)) => {
                    // First the newest save, and then the game.
                    PLAY.with(|x| *x.borrow_mut() = Some((p, f)));
                    send(Cmd::Sync);
                }
                _ => { u.view.status = (Tone::Warn, t("Resume no sabe cómo abrir Azahar. Elige el programa en Ajustes.")); u.refresh(); }
            }
        }
        "close-game" => {
            u.view.status = if os::close(&u.view.running.pids) { (Tone::Quiet, t("Cerrando el juego. Si Azahar te pregunta, confírmalo en su ventana.")) } else { (Tone::Warn, t("Cierra el juego desde la ventana de Azahar.")) };
            u.refresh();
        }
        "background" => { conf::change(|c| c.background = arg == "1"); u.refresh(); }
        "autostart" => {
            if let Err(e) = os::set_autostart(arg == "1") { u.view.status = (Tone::Bad, e.to_string()); }
            // Starting without a window only makes sense if it then stays.
            if arg == "1" { conf::change(|c| c.background = true); }
            u.refresh();
        }
        "install" | "install-yes" => {
            let r = os::install();
            u.view.status = match r { Ok(()) => (Tone::Good, t("Instalado. Está en tu menú de aplicaciones.")), Err(e) => (Tone::Bad, tf("No se ha podido instalar: {}", &[&e.to_string()])) };
            app.set_installed(os::installed());
            u.refresh();
            if what == "install-yes" { u.next(1); }
        }
        "install-later" => u.next(1),
        "install-never" => { conf::change(|c| c.no_install = true); u.next(1); }
        "uninstall" => { let r = os::uninstall(); if let Err(e) = r { u.view.status = (Tone::Bad, e.to_string()); } app.set_installed(os::installed()); u.refresh(); }
        "lang" => { lang::set(Some(arg)); u.view.status = Default::default(); conf::change(|c| c.lang = Some(arg.into())); let g = app.global::<Tr>(); g.set_v(g.get_v() + 1); u.rows.clear(); u.refresh(); }
        "look" => send(Cmd::Look),
        "update" => send(Cmd::Update),
        "data-folder" => os::open(&conf::dir().to_string_lossy()),
        "use-gh" => send(Cmd::UseGh(arg.into())),
        "login" => { app.set_step(3); send(Cmd::Login); }
        "open-login" => { os::copy(arg); os::open("https://github.com/login/device"); }
        "cancel" => { net::CANCEL.store(true, Relaxed); app.set_step(2); }
        "pair" => send(Cmd::Pair(app.get_address().trim().into(), app.get_pair_code().trim().into())),
        "adopt" => send(Cmd::Adopt(arg.into())),
        "new-pc" => u.next(5),
        "edit-me" => { u.editing = true; app.set_page(3); u.edit_me(); }
        "save-me" => send(Cmd::Me(app.get_b_name().trim().chars().take(20).collect(), u.design.slug())),
        "emu-step" => app.set_step(7),
        "emu-ok" => if conf::get().ready { app.set_step(0) } else { u.next(7) },
        "emu-other" => send(Cmd::SetEmu(arg.into())),
        "add-folder" => { let tx = u.tx.clone(); std::thread::spawn(move || if let Some(p) = rfd::FileDialog::new().pick_folder() { let _ = tx.send(Cmd::Folder(p, true)); }); }
        "drop-folder" => send(Cmd::Folder(arg.into(), false)),
        "emu-again" => send(Cmd::Rescan),
        "emu-pick" => { let tx = u.tx.clone(); std::thread::spawn(move || if let Some(p) = rfd::FileDialog::new().pick_folder() { let _ = tx.send(Cmd::SetEmu(p)); }); }
        "pick-program" => {
            let weak = u.app.clone();
            std::thread::spawn(move || if let Some(p) = rfd::FileDialog::new().pick_file() {
                conf::change(|c| c.program = Some(p.to_string_lossy().into_owned()));
                let _ = weak.upgrade_in_event_loop(|a| a.invoke_refresh());
            });
        }
        "start" => {
            let list = u.picks.clone();
            let changed: Vec<(u64, bool)> = list.into_iter().filter(|(t, on)| u.view.games.iter().any(|g| g.tid == *t && g.selected != *on)).collect();
            if !changed.is_empty() { send(Cmd::Select(changed)); }
            send(Cmd::Ready);
            HINT.set(!conf::get().background && !conf::get().hinted);
            app.set_step(0);
            app.set_page(0);
        }
        _ => {}
    }
}
thread_local! { static HINT: std::cell::Cell<bool> = const { std::cell::Cell::new(false) }; }
thread_local! { static PLAY: RefCell<Option<(String, PathBuf)>> = const { RefCell::new(None) }; }

fn event(ui: &Shared, e: Event) {
    match e {
        Event::View(v) => {
            let mut u = ui.borrow_mut();
            u.view = *v;
            u.refresh();
            let idle = u.view.busy.is_empty();
            // Said once, after the first sync, where it bothers nobody.
            if idle && u.view.status.0 == Tone::Good && HINT.replace(false) {
                conf::change(|c| c.hinted = true);
                if let Some(a) = u.app.upgrade() { a.set_status(format!("{} {}", u.view.status.1, t("Resume puede seguir en segundo plano si lo activas en Ajustes.")).into()); }
            }
        }
        Event::Icons => { let mut u = ui.borrow_mut(); u.icons.clear(); u.rows.clear(); u.refresh(); }
        Event::Notify(title, text) => os::notify(title, text),
        Event::Done("sync", _) => if let Some((p, f)) = PLAY.with(|x| x.borrow_mut().take()) { // now, with the newest save
            log("abriendo el juego en el emulador");
            if let Err(e) = os::play(&p, Some(&f)) { let mut u = ui.borrow_mut(); u.view.status = (Tone::Bad, tf("No se ha podido abrir Azahar: {}", &[&e.to_string()])); u.refresh(); }
        },
        Event::Done(what, ok) => {
            let mut u = ui.borrow_mut();
            let Some(app) = u.app.upgrade() else { return };
            let first = !conf::get().ready;
            match (what, ok) {
                ("join", true) => if u.view.matches.is_empty() { u.next(5) } else { app.set_step(5) },
                ("join", false) => if app.get_step() == 3 { app.set_step(2) },
                ("adopt", true) => u.next(6),
                ("me", true) => if first { u.next(6) } else { u.editing = false; app.set_step(0) },
                ("update", true) => { AGAIN.store(true, Relaxed); let _ = slint::quit_event_loop(); }
                ("disconnect", _) => { u.picks.clear(); app.set_page(0); app.set_current("".into()); u.next(1) }
                _ => {}
            }
        }
    }
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    os::start(&args);
    if args.iter().any(|a| a == "--version") { println!("Resume {}", env!("CARGO_PKG_VERSION")); return; }
    let _ = std::fs::create_dir_all(conf::dir());
    lang::set(conf::get().lang.as_deref());
    std::panic::set_hook(Box::new(|why| { // the program ends after this: it is told the next time
        log(&format!("cierre inesperado: {}", why.to_string().replace('\n', " ")));
        let _ = std::fs::write(conf::dir().join(worker::CRASH), "");
    }));
    if args.iter().any(|a| a == "--uninstall") { return os::uninstall_alone(); }
    #[cfg(feature = "test-hooks")]
    if args.first().is_some_and(|a| a == "hold") { // the tests' emulator
        let _f = std::fs::File::open(&args[1]);
        std::thread::sleep(std::time::Duration::from_secs(100));
        return;
    }
    #[cfg(feature = "test-hooks")]
    match args.first().map(String::as_str) { // without its messages
        Some("install") => { os::install().unwrap(); os::set_autostart(true).unwrap(); return assert!(os::installed() && os::autostart()); }
        Some("uninstall") => { let r = os::leave(); log(&format!("quitar: {r:?}")); return assert!(r.is_ok()); }
        _ => {}
    }
    #[cfg(feature = "test-hooks")]
    if let Ok(p) = std::env::var("RESUME_GH") { engine::fake_github(&p); }
    #[cfg(feature = "test-hooks")]
    if args.first().is_some_and(|a| a == "test") { return test_mode(); }
    if args.iter().any(|a| a == "--quit") { os::already_running("quit"); return; }
    let hidden = args.iter().any(|a| a == "--background");
    if os::already_running(if hidden { "" } else { "show" }) { return; }
    if hidden { return tray::run(); }

    let _ = slint::set_xdg_app_id("resume-3ds");
    let app = match App::new() {
        Ok(a) => a,
        Err(e) => { os::fail(&e.to_string()); log(&format!("no se pudo abrir la ventana: {e}")); std::process::exit(1); }
    };
    app.global::<Tr>().on_get(|s, _| t(&s).into());

    thread_local! { static UI: RefCell<Option<Shared>> = const { RefCell::new(None) }; }
    let tx = worker::start(|e| { let _ = slint::invoke_from_event_loop(move || UI.with(|u| { let u = u.borrow().clone(); if let Some(u) = u { event(&u, e); } })); });
    let ui: Shared = Rc::new(RefCell::new(Ui { app: app.as_weak(), tx: tx.clone(), view: View::default(), icons: HashMap::new(), scale: 1.0, arts: HashMap::new(), design: pcart::Design::guess(), picks: Vec::new(), rows: Vec::new(), editing: false }));
    UI.with(|u| *u.borrow_mut() = Some(ui.clone()));

    { let ui = ui.clone(); app.on_act(move |w, a| act(&ui, &w, &a)); }
    { let ui = ui.clone(); app.on_refresh(move || ui.borrow_mut().refresh()); }
    { let ui = ui.clone(); app.on_pin(move |n, on| { let u = ui.borrow(); if let Some((tid, _)) = u.view.history { let _ = u.tx.send(Cmd::Pin(tid, n as u32, on)); } }); }
    { let ui = ui.clone(); app.on_toggle_pick(move |i| { let mut u = ui.borrow_mut(); if let Some(p) = u.picks.get_mut(i as usize) { p.1 = !p.1; } let Some(a) = u.app.upgrade() else { return }; let m = a.get_picks(); use slint::Model; if let Some(mut r) = m.row_data(i as usize) { r.on = !r.on; m.set_row_data(i as usize, r); } }); }
    { let ui = ui.clone(); app.on_build(move |w, v| {
        let mut u = ui.borrow_mut();
        let v = v.max(0) as usize;
        match w.as_str() { "form" => u.design.form = v, "color" => u.design.color = v, "light" => u.design.light = v, "os" => u.design.os = v, _ => u.design.window = v == 1 }
        u.builder();
    }); }
    app.window().on_close_requested(|| { let _ = slint::quit_event_loop(); slint::CloseRequestResponse::HideWindow });
    app.set_installed(os::installed());
    { let weak = app.as_weak(); os::listen(move |w| {
        if w == "quit" { QUIT.store(true, Relaxed); let _ = slint::quit_event_loop(); return; }
        let _ = weak.upgrade_in_event_loop(|a| { let _ = a.show(); a.window().set_minimized(false); os::raise(); });
    }); }

    { // the worker has already read what there was: now it is known where to start
        let ui = ui.clone();
        slint::Timer::single_shot(std::time::Duration::from_millis(60), move || {
            let mut u = ui.borrow_mut();
            os::dress();
            u.refresh();
            u.next(0);
        });
    }
    if let Err(e) = app.show() { os::fail(&e.to_string()); std::process::exit(1); }
    let _ = slint::run_event_loop_until_quit();

    let _ = app.hide();
    tray::finish(&tx);
    if AGAIN.load(Relaxed) { os::become_(false); } else if conf::get().background && !QUIT.load(Relaxed) { os::become_(true); }
}

static QUIT: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false); // asked from outside: not even in the background
static AGAIN: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false); // there is a new version in the place of this one

/// For pc/tests: the same worker, without a window. Orders come in through the keyboard, one per line.
#[cfg(feature = "test-hooks")]
fn test_mode() {
    use std::io::BufRead;
    let last = std::sync::Arc::new(std::sync::Mutex::new(View::default()));
    let l = last.clone();
    let tx = worker::start(move |e| match e {
        Event::View(v) => *l.lock().unwrap() = *v,
        Event::Notify(a, b) => println!("notify {a}|{b}"),
        Event::Done(w, ok) => println!("done {w} {ok}"),
        Event::Icons => {}
    });
    for line in std::io::stdin().lock().lines().map_while(Result::ok) {
        let w: Vec<&str> = line.split('\t').collect();
        let tid = w.get(1).and_then(|x| u64::from_str_radix(x, 16).ok()).unwrap_or(0);
        let num = |i: usize| w.get(i).and_then(|x| x.parse().ok()).unwrap_or(0);
        let _ = tx.send(match w[0] {
            "sync" => Cmd::Sync, "login" => Cmd::Login, "ready" => Cmd::Ready, "rescan" => Cmd::Rescan, "folder" => Cmd::Folder(w[1].into(), w[2] == "1"), "disconnect" => Cmd::Disconnect, "report" => Cmd::Report, "crash" => Cmd::Crash, "look" => Cmd::Look, "update" => Cmd::Update,
            "pair" => Cmd::Pair(w[1].into(), w[2].into()), "me" => Cmd::Me(w[1].into(), w[2].into()), "adopt" => Cmd::Adopt(w[1].into()), "remove" => Cmd::Remove(w[1].into()),
            "select" => Cmd::Select(vec![(tid, w[2] == "1")]),
            "choose" => Cmd::Choose(tid, match w[2] { "local" => "local", "cloud" => "cloud", _ => "undo" }),
            "history" => Cmd::History(tid), "restore" => Cmd::Restore(tid, num(2)), "pin" => Cmd::Pin(tid, num(2), w[3] == "1"),
            "export" => Cmd::Export(tid, w[2].into()), "import" => Cmd::Import(tid, w[2].into()),
            "close" => { let pids = last.lock().unwrap().running.pids.clone(); println!("closed {}", os::close(&pids)); continue; }
            "sleep" => { std::thread::sleep(std::time::Duration::from_millis(num(1) as u64)); continue; }
            "view" => { // when the worker has finished with everything before
                let _ = tx.send(Cmd::Rescan);
                let (t, done) = std::sync::mpsc::channel();
                let _ = tx.send(Cmd::Wait(t));
                let _ = done.recv();
                let v = last.lock().unwrap().clone();
                println!("view update={:?} status={:?} busy={:?} account={:?} emu={:?} running={:?}", v.update, v.status, v.busy, v.account, v.emu.map(|e| e.user), v.running);
                for d in &v.devices { println!("device {} {} {} {}", d.id, d.name, d.design, d.hw); }
                for g in &v.games { println!("game {:016X} {} sel={} here={} save={} v={} by={} open={} base={} early={} mine={} play={} {}", g.tid, g.state.status as char, g.selected as u8, g.here as u8, g.save as u8, g.version, g.by.replace(' ', "_"), g.open as u8, g.state.base, g.early as u8, v.account.as_ref().is_some_and(|a| g.on.iter().any(|&i| v.devices.get(i).is_some_and(|d| d.id == a.device))) as u8, g.file.is_some() as u8, g.name); }
                for m in &v.matches { println!("match {} {}", m.id, m.name); }
                for h in v.history.iter().flat_map(|h| &h.1) { println!("version {} {} {} {}", h.n, h.by.replace(' ', "_"), h.size, h.pinned as u8); }
                println!("end");
                continue;
            }
            _ => continue,
        });
    }
    let _ = tx.send(Cmd::Quit);
    worker::wait();
}
