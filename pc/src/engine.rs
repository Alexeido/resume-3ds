//! The engine shared with the consoles (common/), through csrc/shim.c.
use std::ffi::{CStr, CString, c_char, c_int, c_void};

type Sink = unsafe extern "C" fn(*mut c_void, *const c_void, u32) -> bool;
unsafe extern "C" {
    #[cfg(feature = "test-hooks")]
    fn rs_fake_github(port: *const c_char);
    fn rs_sync(only: u64, pending: *mut c_int) -> c_int;
    fn rs_live(tid: u64, what: *mut c_int) -> c_int;
    fn rs_official(tid: u64) -> c_int;
    fn rs_folder(tid: u64) -> *const c_char;
    fn rs_config(text: *const u8, len: usize, repo: *mut c_char, host: *mut c_char, device: *mut c_char, acct: *mut c_char) -> c_int;
    fn rs_config_text(out: *mut u8, cap: usize) -> usize;
    fn rs_config_forget();
    fn rs_hello() -> c_int;
    fn rs_close();
    fn rs_ask(method: *const c_char, path: *const c_char, body: *const c_void, len: u32, max: u32, sink: Sink, ctx: *mut c_void, status: *mut c_int) -> c_int;
    fn rs_state(text: *const u8, len: usize, base: *mut u32, remote: *mut u32, backups: *mut u32) -> c_int;
    fn rs_login_start(client: *const c_char, scope: *const c_char, user: *mut c_char, interval: *mut u32, expires: *mut u32) -> c_int;
    fn rs_login_poll(answer: *mut c_int, interval: *mut u32) -> c_int;
    fn rs_join(prefer: *const c_char, name: *const c_char, status: *mut c_int) -> c_int;
    fn rs_pair(address: *const c_char, code: *const c_char, name: *const c_char) -> c_int;
    fn rs_pack(tid: u64, out: *const c_char) -> c_int;
    fn rs_pack_check(tid: u64, path: *const c_char) -> c_int;
    fn rs_put(tid: u64, pack: *const c_char) -> c_int;
    fn rs_hmac(key: *const u8, klen: usize, data: *const u8, len: usize, out: *mut u8);
    fn rs_sha256(data: *const u8, len: usize, out: *mut u8);
    fn rs_report(about: *const c_char, status: *mut c_int, number: *mut u32) -> c_int;
}

fn c(s: &str) -> CString { CString::new(s.replace('\0', "")).unwrap() }
fn str(b: &[u8]) -> String { String::from_utf8_lossy(b.split(|&c| c == 0).next().unwrap()).into_owned() }

#[derive(Clone, Default, Debug, PartialEq)]
pub struct Account { pub repo: String, pub host: String, pub device: String, pub acct: String }

pub fn config(text: &str) -> Option<Account> {
    let (mut r, mut h, mut d, mut a) = ([0u8; 141], [0u8; 80], [0u8; 17], [0u8; 17]);
    let ok = unsafe { rs_config(text.as_ptr(), text.len(), r.as_mut_ptr().cast(), h.as_mut_ptr().cast(), d.as_mut_ptr().cast(), a.as_mut_ptr().cast()) };
    (ok != 0).then(|| Account { repo: str(&r), host: str(&h), device: str(&d), acct: str(&a) })
}
pub fn config_text() -> String {
    let mut b = [0u8; 512];
    let n = unsafe { rs_config_text(b.as_mut_ptr(), b.len()) };
    String::from_utf8_lossy(&b[..n]).into_owned()
}
pub fn config_forget() { unsafe { rs_config_forget() } }

#[cfg(feature = "test-hooks")]
pub fn fake_github(port: &str) {
    crate::net::FAKE.store(port.parse().unwrap_or(0), std::sync::atomic::Ordering::Relaxed);
    unsafe { rs_fake_github(c(port).as_ptr()) }
}

pub fn sync(only: u64) -> (c_int, bool) {
    let mut p = 0;
    let r = unsafe { rs_sync(only, &mut p) };
    (r, p != 0)
}
/// 0 the same, 1 uploaded, 2 later, 3 it was changing, 4 can't be read
pub fn live(tid: u64) -> (c_int, c_int) {
    let mut w = 0;
    let r = unsafe { rs_live(tid, &mut w) };
    (r, w)
}
pub fn official(tid: u64) -> bool { unsafe { rs_official(tid) != 0 } }
pub fn folder(tid: u64) -> Option<&'static str> {
    let p = unsafe { rs_folder(tid) };
    if p.is_null() { None } else { unsafe { CStr::from_ptr(p) }.to_str().ok() }
}
pub fn hello() -> c_int { unsafe { rs_hello() } }
pub fn close() { unsafe { rs_close() } }

/// One request of the account's (see server/ and common/github_app.c). `body` None: GET, or POST if `post`.
pub fn ask(post: bool, path: &str, body: Option<&[u8]>, max: u32) -> Result<(c_int, Vec<u8>), c_int> {
    unsafe extern "C" fn keep(ctx: *mut c_void, data: *const c_void, len: u32) -> bool {
        let out = unsafe { &mut *(ctx as *mut Vec<u8>) };
        if len > 0 { out.extend_from_slice(unsafe { std::slice::from_raw_parts(data as *const u8, len as usize) }); }
        true
    }
    let (mut out, mut status) = (Vec::new(), 0);
    // The engine looks for things in the text as if it were a string.
    let mut text = body.unwrap_or(&[]).to_vec();
    let len = text.len() as u32;
    text.push(0);
    let r = unsafe { rs_ask(c(if post || body.is_some() { "POST" } else { "GET" }).as_ptr(), c(path).as_ptr(), text.as_ptr().cast(), len, max, keep, (&raw mut out).cast(), &mut status) };
    if r == 0 { Ok((status, out)) } else { Err(r) }
}

#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct State { pub status: u8, pub base: u32, pub remote: u32, pub backups: u32 }
pub fn state(text: &str) -> State {
    let mut s = State::default();
    s.status = unsafe { rs_state(text.as_ptr(), text.len(), &mut s.base, &mut s.remote, &mut s.backups) } as u8;
    s
}

pub fn login_start(client: &str) -> Result<(String, u32, u32), c_int> {
    let (mut u, mut i, mut e) = ([0u8; 16], 0, 0);
    let r = unsafe { rs_login_start(c(client).as_ptr(), c("repo").as_ptr(), u.as_mut_ptr().cast(), &mut i, &mut e) };
    if r == 0 { Ok((str(&u), i, e)) } else { Err(r) }
}
/// 0 not yet, 1 yes, 2 too late, 3 the user said no
pub fn login_poll() -> Result<(c_int, u32), c_int> {
    let (mut a, mut i) = (0, 0);
    let r = unsafe { rs_login_poll(&mut a, &mut i) };
    if r == 0 { Ok((a, i)) } else { Err(r) }
}
pub fn join(prefer: &str, name: &str) -> Result<c_int, c_int> {
    let mut status = 0;
    let r = unsafe { rs_join(c(prefer).as_ptr(), c(name).as_ptr(), &mut status) };
    if r == 0 { Ok(status) } else { Err(r) }
}
pub fn pair(address: &str, code: &str, name: &str) -> c_int { unsafe { rs_pair(c(address).as_ptr(), c(code).as_ptr(), c(name).as_ptr()) } }

/// The paths are the engine's (/3ds/SaveSync/...).
pub fn pack(tid: u64, out: &str) -> bool { unsafe { rs_pack(tid, c(out).as_ptr()) == 0 } }
pub fn pack_check(tid: u64, path: &str) -> bool { unsafe { rs_pack_check(tid, c(path).as_ptr()) != 0 } }
pub fn put(tid: u64, pack: &str) -> c_int { unsafe { rs_put(tid, c(pack).as_ptr()) } }
pub fn report(about: &str) -> Result<(c_int, u32), c_int> {
    let (mut s, mut n) = (0, 0);
    let r = unsafe { rs_report(c(about).as_ptr(), &mut s, &mut n) };
    if r == 0 { Ok((s, n)) } else { Err(r) }
}
pub fn sha256(data: &[u8]) -> String {
    let mut out = [0; 32];
    unsafe { rs_sha256(data.as_ptr(), data.len(), out.as_mut_ptr()) };
    out.iter().map(|b| format!("{b:02x}")).collect()
}
pub fn hmac(key: &[u8], data: &[u8]) -> [u8; 32] {
    let mut out = [0; 32];
    unsafe { rs_hmac(key.as_ptr(), key.len(), data.as_ptr(), data.len(), out.as_mut_ptr()) };
    out
}
