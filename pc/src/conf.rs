//! What the user has decided, in config.json. The engine's own files are next to it.
use serde_json::{Value, json};
use std::path::PathBuf;
use std::sync::Mutex;

#[derive(Clone, Default, PartialEq, Debug)]
pub struct Conf {
    pub lang: Option<String>,      // None: the system's
    pub emu: Option<PathBuf>,      // None: the first one found
    pub program: Option<String>,   // how to open the emulator
    pub folders: Vec<PathBuf>,     // with games, besides the ones the emulator lists
    pub files: Vec<PathBuf>,       // games opened in the emulator that weren't in any folder
    pub gh_user: Option<String>,   // the permission comes from this account of `gh`
    pub background: bool,          // closing the window leaves it working
    pub no_install: bool,          // "Never" to the question
    pub hinted: bool,              // told once that it can work in the background
    pub name: String,
    pub design: String,
    pub seen: u32,                 // how far the news have been seen
    pub ready: bool,               // the first setup is over
}
static CONF: Mutex<Option<Conf>> = Mutex::new(None);

pub fn dir() -> PathBuf {
    if let Some(d) = std::env::var_os("RESUME_DATA") { return d.into(); }
    crate::os::data().join("resume-3ds")
}
fn file() -> PathBuf { dir().join("config.json") }

pub fn get() -> Conf {
    CONF.lock().unwrap().get_or_insert_with(|| std::fs::read_to_string(file()).ok().and_then(|t| serde_json::from_str(&t).ok()).map(|v| parse(&v)).unwrap_or_default()).clone()
}
pub fn change(f: impl FnOnce(&mut Conf)) -> Conf {
    let mut c = get();
    f(&mut c);
    *CONF.lock().unwrap() = Some(c.clone());
    if !crate::os::private(&file(), serde_json::to_string_pretty(&text(&c)).unwrap().as_bytes()) { crate::log("no se pudo guardar config.json"); }
    c
}
fn parse(v: &Value) -> Conf {
    let s = |k: &str| v[k].as_str().map(str::to_owned);
    let l = |k: &str| v[k].as_array().into_iter().flatten().filter_map(|p| p.as_str().map(PathBuf::from)).collect();
    let b = |k: &str| v[k].as_bool().unwrap_or(false);
    Conf {
        lang: s("lang"), emu: s("emulator").map(PathBuf::from), program: s("program"), folders: l("folders"), files: l("files"), gh_user: s("gh_user"),
        background: b("background"), no_install: b("no_install"), hinted: b("hinted"), ready: b("ready"),
        seen: v["seen"].as_u64().unwrap_or(0) as u32, name: s("name").unwrap_or_default(), design: s("design").unwrap_or_default(),
    }
}
fn text(c: &Conf) -> Value {
    json!({"lang": c.lang, "emulator": c.emu, "program": c.program, "folders": c.folders, "files": c.files, "gh_user": c.gh_user, "background": c.background,
           "no_install": c.no_install, "hinted": c.hinted, "ready": c.ready, "seen": c.seen, "name": c.name, "design": c.design})
}
