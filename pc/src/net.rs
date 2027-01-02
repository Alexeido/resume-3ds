//! common/net.h for a computer: one connection at a time, with a deadline and cancellation. The same rules as
//! on the console, but with rustls and up to date authorities.
use rustls::client::danger::{HandshakeSignatureValid, ServerCertVerified, ServerCertVerifier};
use rustls::pki_types::{CertificateDer, ServerName, UnixTime};
use rustls::{ClientConfig, ClientConnection, DigitallySignedStruct, RootCertStore, SignatureScheme};
use std::ffi::{CStr, CString, c_char, c_int, c_void};
use std::io::{ErrorKind, Read, Write};
use std::net::{TcpStream, ToSocketAddrs};
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

const SLICE: Duration = Duration::from_millis(200);
const TIMEOUT: Duration = Duration::from_secs(20);

// SsResult
pub const OK: c_int = 0;
pub const NOT_PAIRED: c_int = 1;
pub const OFFLINE: c_int = 2;
pub const ERR_NET: c_int = 3;
pub const ERR_AUTH: c_int = 4;
pub const ERR_IO: c_int = 6;
pub const ERR_SERVER: c_int = 7;
pub const CANCELLED: c_int = 8;
pub const ERR_SAVE: c_int = 9;

pub static CANCEL: AtomicBool = AtomicBool::new(false);
#[unsafe(no_mangle)]
#[allow(non_upper_case_globals)]
pub static g_netHold: AtomicBool = AtomicBool::new(false); // what is being asked can't be asked again

struct Conn {
    tcp: TcpStream,
    tls: Option<ClientConnection>,
}
static CONN: Mutex<Option<Conn>> = Mutex::new(None);
static FAILED: Mutex<Option<CString>> = Mutex::new(None);
static CLOCK: AtomicBool = AtomicBool::new(false);

fn failed(step: &str, why: impl std::fmt::Display) -> c_int {
    let text = format!("{step}: {why}").replace('\0', "");
    *FAILED.lock().unwrap() = CString::new(text).ok();
    ERR_NET
}
pub fn why() -> String {
    FAILED.lock().unwrap().as_ref().map(|s| s.to_string_lossy().into_owned()).unwrap_or_default()
}
pub fn clock_wrong() -> bool {
    CLOCK.load(Relaxed)
}

/// For our own server (NET_TLS): it already signs what it says, with a key only the two ends have.
#[derive(Debug)]
struct Anyone(rustls::crypto::WebPkiSupportedAlgorithms);
impl ServerCertVerifier for Anyone {
    fn verify_server_cert(&self, _: &CertificateDer, _: &[CertificateDer], _: &ServerName, _: &[u8], _: UnixTime) -> Result<ServerCertVerified, rustls::Error> {
        Ok(ServerCertVerified::assertion())
    }
    fn verify_tls12_signature(&self, m: &[u8], c: &CertificateDer, d: &DigitallySignedStruct) -> Result<HandshakeSignatureValid, rustls::Error> {
        rustls::crypto::verify_tls12_signature(m, c, d, &self.0)
    }
    fn verify_tls13_signature(&self, m: &[u8], c: &CertificateDer, d: &DigitallySignedStruct) -> Result<HandshakeSignatureValid, rustls::Error> {
        rustls::crypto::verify_tls13_signature(m, c, d, &self.0)
    }
    fn supported_verify_schemes(&self) -> Vec<SignatureScheme> {
        self.0.supported_schemes()
    }
}

#[allow(deprecated)] // ring: smaller, and it builds everywhere
fn config(check: bool) -> Arc<ClientConfig> {
    static REAL: OnceLock<Arc<ClientConfig>> = OnceLock::new();
    static ANY: OnceLock<Arc<ClientConfig>> = OnceLock::new();
    let provider = || Arc::new(rustls::crypto::ring::default_provider());
    let base = |p| ClientConfig::builder_with_provider(p).with_safe_default_protocol_versions().expect("TLS versions");
    if check {
        REAL.get_or_init(|| {
            let roots = RootCertStore { roots: webpki_roots::TLS_SERVER_ROOTS.to_vec() };
            Arc::new(base(provider()).with_root_certificates(roots).with_no_client_auth())
        })
    } else {
        ANY.get_or_init(|| {
            let p = provider();
            let any = Arc::new(Anyone(p.signature_verification_algorithms));
            Arc::new(base(p).dangerous().with_custom_certificate_verifier(any).with_no_client_auth())
        })
    }
    .clone()
}

fn again(e: &std::io::Error) -> bool {
    matches!(e.kind(), ErrorKind::WouldBlock | ErrorKind::TimedOut | ErrorKind::Interrupted)
}
fn stop() -> bool {
    !g_netHold.load(Relaxed) && CANCEL.load(Relaxed)
}

fn send_all(tcp: &mut TcpStream, mut data: &[u8]) -> c_int {
    let mut since = Instant::now();
    while !data.is_empty() {
        match tcp.write(data) {
            Ok(0) => return failed("send", "closed"),
            Ok(n) => { data = &data[n..]; since = Instant::now(); }
            Err(e) if again(&e) => {
                if stop() { return CANCELLED; }
                if since.elapsed() > TIMEOUT { return failed("send", "timed out"); }
            }
            Err(e) => return failed("send", e),
        }
    }
    OK
}

fn recv_some(tcp: &mut TcpStream, buf: &mut [u8]) -> Result<usize, c_int> {
    let since = Instant::now();
    loop {
        match tcp.read(buf) {
            Ok(n) => return Ok(n),
            Err(e) if again(&e) => {
                if stop() { return Err(CANCELLED); }
                if since.elapsed() > TIMEOUT { return Err(failed("receive", "timed out")); }
            }
            Err(e) => return Err(failed("receive", e)),
        }
    }
}

impl Conn {
    /// Sends what is pending in TLS.
    fn push(&mut self) -> c_int {
        let Some(tls) = &mut self.tls else { return OK };
        let mut out = Vec::new();
        while tls.wants_write() {
            if tls.write_tls(&mut out).is_err() { return ERR_NET; }
        }
        send_all(&mut self.tcp, &out)
    }
    /// Receives one round of TLS. Ok(false): the other side closed.
    fn pull(&mut self) -> Result<bool, c_int> {
        let mut buf = [0u8; 16384];
        let n = recv_some(&mut self.tcp, &mut buf)?;
        if n == 0 { return Ok(false); }
        let tls = self.tls.as_mut().unwrap();
        let mut data = &buf[..n];
        while !data.is_empty() {
            tls.read_tls(&mut data).map_err(|e| failed("tls", e))?;
            if let Err(e) = tls.process_new_packets() {
                use rustls::{CertificateError as C, Error as E};
                CLOCK.store(matches!(&e, E::InvalidCertificate(C::Expired | C::ExpiredContext { .. } | C::NotValidYet | C::NotValidYetContext { .. })), Relaxed);
                return Err(failed("tls", e));
            }
        }
        Ok(true)
    }
    fn open(host: &str, port: u16, kind: c_int) -> Result<Conn, c_int> {
        let all = (host, port).to_socket_addrs().map_err(|e| failed("dns", e))?;
        let mut tcp = Err(ERR_NET);
        for a in all {
            if stop() { return Err(CANCELLED); }
            tcp = TcpStream::connect_timeout(&a, Duration::from_secs(8)).map_err(|e| failed("connect", e));
            if tcp.is_ok() { break; }
        }
        let tcp = tcp?;
        let _ = tcp.set_nodelay(true);
        tcp.set_read_timeout(Some(SLICE)).and(tcp.set_write_timeout(Some(SLICE))).map_err(|e| failed("socket", e))?;
        let mut c = Conn { tcp, tls: None };
        if kind == 0 { return Ok(c); }
        let name = ServerName::try_from(host.to_owned()).map_err(|e| failed("tls", e))?;
        c.tls = Some(ClientConnection::new(config(kind == 2), name).map_err(|e| failed("tls", e))?);
        while c.tls.as_ref().unwrap().is_handshaking() {
            match c.push() { OK => {} e => return Err(e) }
            if c.tls.as_ref().unwrap().is_handshaking() && !c.pull()? { return Err(failed("tls", "closed")); }
        }
        match c.push() { OK => Ok(c), e => Err(e) }
    }
    fn send(&mut self, data: &[u8]) -> c_int {
        match &mut self.tls {
            None => send_all(&mut self.tcp, data),
            Some(t) => {
                if t.writer().write_all(data).is_err() { return ERR_NET; }
                self.push()
            }
        }
    }
    fn recv(&mut self, buf: &mut [u8]) -> Result<usize, c_int> {
        if self.tls.is_none() { return recv_some(&mut self.tcp, buf); }
        loop {
            match self.tls.as_mut().unwrap().reader().read(buf) {
                Ok(n) => return Ok(n),
                Err(e) if e.kind() == ErrorKind::WouldBlock => if !self.pull()? { return Ok(0); },
                Err(_) => return Ok(0), // closed without saying goodbye: http.c knows whether something was missing
            }
        }
    }
}

// ---- What common/ calls ----

#[unsafe(no_mangle)]
extern "C" fn netFailed() -> *const c_char {
    static LAST: Mutex<Option<CString>> = Mutex::new(None);
    let mut last = LAST.lock().unwrap();
    *last = Some(FAILED.lock().unwrap().clone().unwrap_or_default());
    last.as_ref().unwrap().as_ptr()
}
#[unsafe(no_mangle)]
extern "C" fn netClockWrong() -> bool { clock_wrong() }
#[unsafe(no_mangle)]
extern "C" fn netIsOpen() -> bool { CONN.lock().unwrap().is_some() }
#[unsafe(no_mangle)]
extern "C" fn netClose() { *CONN.lock().unwrap() = None; }
#[unsafe(no_mangle)]
unsafe extern "C" fn netOpen(host: *const c_char, port: u16, kind: c_int) -> c_int {
    netClose();
    *FAILED.lock().unwrap() = None;
    CLOCK.store(false, Relaxed);
    let host = unsafe { CStr::from_ptr(host) }.to_string_lossy().into_owned();
    match Conn::open(&host, port, kind) {
        Ok(c) => { *CONN.lock().unwrap() = Some(c); OK }
        Err(e) => e,
    }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn netSend(data: *const c_void, len: u32) -> c_int {
    if len == 0 { return OK; }
    let data = unsafe { std::slice::from_raw_parts(data as *const u8, len as usize) };
    CONN.lock().unwrap().as_mut().map_or(ERR_NET, |c| c.send(data))
}
#[unsafe(no_mangle)]
extern "C" fn netFlush() -> c_int { CONN.lock().unwrap().as_mut().map_or(ERR_NET, |c| c.push()) }
#[unsafe(no_mangle)]
unsafe extern "C" fn netRecv(buf: *mut c_void, cap: u32, got: *mut u32) -> c_int {
    let buf = unsafe { std::slice::from_raw_parts_mut(buf as *mut u8, cap as usize) };
    let r = CONN.lock().unwrap().as_mut().map_or(Err(ERR_NET), |c| c.recv(buf));
    unsafe { *got = *r.as_ref().unwrap_or(&0) as u32 };
    r.err().unwrap_or(OK)
}

/// The tests' GitHub, which is also every other site.
#[cfg(feature = "test-hooks")]
pub static FAKE: std::sync::atomic::AtomicU16 = std::sync::atomic::AtomicU16::new(0);
fn site(host: &str) -> Result<Conn, c_int> {
    #[cfg(feature = "test-hooks")]
    if FAKE.load(Relaxed) != 0 { return Conn::open("127.0.0.1", FAKE.load(Relaxed), 0); }
    Conn::open(host, 443, 2)
}

/// Public files over HTTPS, on their own connection. Only for the icons: small, and nothing depends on them.
pub fn fetch(host: &str, paths: &[String], max: usize, mut each: impl FnMut(usize, Option<Vec<u8>>)) {
    let mut conn: Option<Conn> = None;
    for (i, path) in paths.iter().enumerate() {
        if CANCEL.load(Relaxed) { return; }
        let mut body = None;
        for _ in 0..2 { // a kept connection may have been closed meanwhile
            let reused = conn.is_some();
            if conn.is_none() { conn = site(host).ok(); }
            let Some(c) = &mut conn else { return };
            match get(c, host, path, max, &mut |_, _| {}) {
                Ok(a) => { body = a.body.filter(|_| a.status == 200); if !a.keep { conn = None; } break; }
                Err(_) => { conn = None; if !reused { break; } }
            }
        }
        each(i, body);
    }
}

/// One public file of GitHub's, wherever it sends us within its own sites. `progress`: so much, of so much.
pub fn download(host: &str, path: &str, max: usize, progress: &mut dyn FnMut(usize, usize)) -> Result<(u32, Vec<u8>), c_int> {
    let (mut host, mut path) = (host.to_owned(), path.to_owned());
    for _ in 0..5 {
        let a = get(&mut site(&host)?, &host, &path, max, progress)?;
        if !(300..400).contains(&a.status) {
            return match a.body { Some(b) => Ok((a.status, b)), None if a.status != 200 => Ok((a.status, Vec::new())), None => Err(failed("receive", "unexpected length")) };
        }
        let to = a.to.unwrap_or_default();
        let next = to.strip_prefix("https://").and_then(|u| u.split_once('/')).filter(|(h, _)| ["github.com", "api.github.com"].contains(h) || h.ends_with(".githubusercontent.com"));
        let Some((h, p)) = next else { return Err(failed("receive", "sent to another site")) };
        (host, path) = (h.to_owned(), format!("/{p}"));
    }
    Err(failed("receive", "sent around in circles"))
}

struct Answer { status: u32, body: Option<Vec<u8>>, to: Option<String>, keep: bool }
fn get(c: &mut Conn, host: &str, path: &str, max: usize, progress: &mut dyn FnMut(usize, usize)) -> Result<Answer, c_int> {
    let ask = format!("GET {path} HTTP/1.1\r\nHost: {host}\r\nUser-Agent: Resume\r\nAccept: */*\r\n\r\n");
    match c.send(ask.as_bytes()) { OK => {} e => return Err(e) }
    let (mut all, mut buf) = (Vec::new(), [0u8; 8192]);
    let head = loop {
        if let Some(p) = all.windows(4).position(|w| w == b"\r\n\r\n") { break p + 4; }
        let n = c.recv(&mut buf)?;
        if n == 0 || all.len() > 65536 { return Err(failed("receive", "closed")); }
        all.extend_from_slice(&buf[..n]);
    };
    let text = String::from_utf8_lossy(&all[..head]).into_owned();
    let status = text.split(' ').nth(1).and_then(|s| s.parse::<u32>().ok()).ok_or_else(|| failed("receive", "not HTTP"))?;
    let field = |k: &str| text.lines().filter_map(|l| l.split_once(':')).find(|(n, _)| n.eq_ignore_ascii_case(k)).map(|(_, v)| v.trim().to_owned());
    let to = field("location");
    // These sites always say how long it is; anything else isn't worth the trouble.
    let Some(len) = field("content-length").and_then(|v| v.parse::<usize>().ok()).filter(|&n| n <= max) else { return Ok(Answer { status, body: None, to, keep: false }) };
    let mut body = all.split_off(head);
    while body.len() < len {
        let n = c.recv(&mut buf)?;
        if n == 0 { return Err(failed("receive", "closed")); }
        body.extend_from_slice(&buf[..n]);
        progress(body.len(), len);
    }
    body.truncate(len);
    Ok(Answer { status, body: Some(body), to, keep: !field("connection").is_some_and(|v| v.eq_ignore_ascii_case("close")) })
}
