//! Texts are written in Spanish and translated here, as in the console app. Missing ones are caught by pc/tests.
use serde_json::Value;
use std::sync::LazyLock;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};

static EN: LazyLock<Value> = LazyLock::new(|| serde_json::from_str(include_str!("../lang/en.json")).unwrap());
static SPANISH: AtomicBool = AtomicBool::new(false);

pub fn set(l: Option<&str>) { SPANISH.store(l.map_or_else(|| crate::os::spanish(), |l| l == "es"), Relaxed); }
pub fn now() -> &'static str { if SPANISH.load(Relaxed) { "es" } else { "en" } }
pub fn t(es: &str) -> String {
    if SPANISH.load(Relaxed) { return es.into(); }
    EN[es].as_str().unwrap_or(es).into()
}
/// With its blanks filled, in order.
pub fn tf(es: &str, with: &[&str]) -> String {
    let s = t(es);
    let mut parts = s.split("{}");
    let mut out = parts.next().unwrap_or("").to_owned();
    for (i, p) in parts.enumerate() { out.push_str(with.get(i).unwrap_or(&"")); out.push_str(p); }
    out
}
