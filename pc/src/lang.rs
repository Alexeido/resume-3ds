//! Texts are written in Spanish and translated in pc/lang, a file for each language, as in the console app. Missing ones
//! are caught by pc/tests. Only the one in use is read, and English if something isn't in it.
use serde_json::Value;
use std::sync::OnceLock;
use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};

/// Code, its own name, its texts, and where its games' names are in their header.
const ALL: [(&str, &str, &str, usize); 7] = [
    ("en", "English", include_str!("../lang/en.json"), 1),
    ("es", "Español", "{}", 5), // as it is in the code
    ("fr", "Français", include_str!("../lang/fr.json"), 2),
    ("de", "Deutsch", include_str!("../lang/de.json"), 3),
    ("it", "Italiano", include_str!("../lang/it.json"), 4),
    ("pt", "Português", include_str!("../lang/pt.json"), 9),
    ("ja", "日本語", include_str!("../lang/ja.json"), 0),
];
const ENGLISH: usize = 0;
const SPANISH: usize = 1;
static TEXTS: [OnceLock<Value>; ALL.len()] = [const { OnceLock::new() }; ALL.len()];
static NOW: AtomicUsize = AtomicUsize::new(ENGLISH);

/// "es", "es_ES.UTF-8", "es-ES"; English if it is none of them.
fn find(l: &str) -> usize {
    let code = l.split(['-', '_', '.', '@']).next().unwrap_or("").to_ascii_lowercase();
    ALL.iter().position(|a| a.0 == code).unwrap_or(ENGLISH)
}
fn texts(i: usize) -> &'static Value { TEXTS[i].get_or_init(|| serde_json::from_str(ALL[i].2).unwrap_or_default()) }

/// None: the system's.
pub fn set(l: Option<&str>) { NOW.store(l.map_or_else(|| find(&crate::os::language()), find), Relaxed); }
pub fn now() -> &'static str { ALL[NOW.load(Relaxed)].0 }
pub fn names() -> impl Iterator<Item = (&'static str, &'static str)> { ALL.iter().map(|a| (a.0, a.1)) }
/// The order in which a game's names are looked at.
pub fn title_order() -> [usize; 4] { [ALL[NOW.load(Relaxed)].3, 1, 5, 0] }

pub fn t(es: &str) -> String {
    let i = NOW.load(Relaxed);
    if i == SPANISH { return es.into(); }
    texts(i)[es].as_str().or_else(|| texts(ENGLISH)[es].as_str()).unwrap_or(es).into()
}
/// With its blanks filled, in order.
pub fn tf(es: &str, with: &[&str]) -> String {
    let s = t(es);
    let mut parts = s.split("{}");
    let mut out = parts.next().unwrap_or("").to_owned();
    for (i, p) in parts.enumerate() { out.push_str(with.get(i).unwrap_or(&"")); out.push_str(p); }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn every_language() {
        for (i, a) in ALL.iter().enumerate() {
            assert!(texts(i).is_object() && (i == SPANISH || texts(i).as_object().unwrap().len() > 200), "{}", a.0);
            assert_eq!(find(a.0), i);
        }
        for (l, want) in [("es_ES.UTF-8", "es"), ("pt-BR", "pt"), ("ja_JP.eucJP", "ja"), ("DE", "de"), ("sr@latin", "en"), ("C.UTF-8", "en"), ("", "en"), ("est", "en")] { assert_eq!(ALL[find(l)].0, want, "{l}"); }
    }
}
