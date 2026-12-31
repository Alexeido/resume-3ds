//! GitHub's permission. It goes in the system's keyring; if there is none, in a file only this user can read.
//! When it comes from the `gh` program it isn't kept at all: it is asked for again every time.
use crate::os;
use std::path::PathBuf;
use std::sync::Mutex;

static NOW: Mutex<Option<String>> = Mutex::new(None); // "app token refresh|-"

fn entry() -> Option<keyring::Entry> { keyring::Entry::new("Resume", "github").ok() }
fn file() -> PathBuf { crate::plat::with(|p| p.data.join("github.txt")) }
/// Tests, and whoever doesn't want the keyring to open.
fn no_ring() -> bool { std::env::var_os("RESUME_NO_KEYRING").is_some() }

pub fn get() -> Option<String> {
    let mut now = NOW.lock().unwrap();
    if now.is_none() {
        *now = crate::conf::get().gh_user.as_deref().and_then(gh_token).map(|t| line(&t));
        if now.is_none() && !no_ring() { *now = entry().and_then(|e| e.get_password().ok()); }
        if now.is_none() { *now = std::fs::read_to_string(file()).ok(); }
    }
    now.clone()
}
fn line(token: &str) -> String { format!("gh {token} -\n") }

pub fn set(text: &str) -> bool {
    *NOW.lock().unwrap() = Some(text.to_owned());
    if crate::conf::get().gh_user.is_some() { return true; }
    if !no_ring() && entry().is_some_and(|e| e.set_password(text).is_ok()) { let _ = std::fs::remove_file(file()); return true; }
    os::private(&file(), text.as_bytes())
}
pub fn forget() {
    *NOW.lock().unwrap() = None;
    if !no_ring() { if let Some(e) = entry() { let _ = e.delete_credential(); } }
    let _ = std::fs::remove_file(file());
}
/// The one in memory only, for `gh` to be asked again.
pub fn drop_cached() { *NOW.lock().unwrap() = None; }

// ---- The accounts of the `gh` program, if it is installed ----

fn gh(args: &[&str]) -> Option<String> {
    let o = os::quiet_command("gh").args(args).env("GH_PROMPT_DISABLED", "1").env("NO_COLOR", "1").env_remove("GH_TOKEN").env_remove("GITHUB_TOKEN")
        .stdin(std::process::Stdio::null()).output().ok()?;
    let mut t = String::from_utf8_lossy(&o.stdout).into_owned();
    if args[0] == "auth" && args[1] == "status" { t.push_str(&String::from_utf8_lossy(&o.stderr)); }
    Some(t)
}
/// Only their names, and only the ones that may write to repositories.
pub fn gh_accounts() -> Vec<String> { gh(&["auth", "status", "--hostname", "github.com"]).map(|t| accounts(&t)).unwrap_or_default() }
fn accounts(t: &str) -> Vec<String> {
    let mut out: Vec<(String, bool)> = Vec::new();
    for l in t.lines() {
        if let Some((_, rest)) = l.split_once("Logged in to github.com account ") {
            if let Some(u) = rest.split_whitespace().next() { out.push((u.to_owned(), true)); }
        } else if let Some((_, scopes)) = l.split_once("Token scopes:") {
            if let Some(last) = out.last_mut() { last.1 = scopes.contains("'repo'"); }
        }
    }
    out.into_iter().filter(|a| a.1).map(|a| a.0).collect()
}
pub fn gh_token(user: &str) -> Option<String> {
    let t = gh(&["auth", "token", "--hostname", "github.com", "--user", user])?.trim().to_owned();
    (t.len() > 10 && t.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_')).then_some(t)
}

#[cfg(test)]
mod tests {
    #[test]
    fn reads_the_accounts() {
        let t = "github.com\n  ✓ Logged in to github.com account ana (keyring)\n  - Active account: true\n  - Token scopes: 'gist', 'repo'\n\n  ✓ Logged in to github.com account eva (/x)\n  - Token scopes: 'gist'\n";
        assert_eq!(super::accounts(t), ["ana"]);
    }
}
