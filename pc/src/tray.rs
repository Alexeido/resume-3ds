//! Resume in the background: only the worker and the icon next to the clock. No window is ever made here, so
//! neither the drawing nor the fonts are loaded: opening it turns this same process into the one with the
//! window, and closing the window turns it back, with all its memory released.
use crate::{conf, net, os, worker};
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::Mutex;
use std::sync::mpsc::{Sender, channel};
use std::time::Duration;
use worker::{Cmd, Event};

pub static HIDDEN: AtomicBool = AtomicBool::new(false);
pub enum Ask { Open, Sync, Quit }
/// A save being written is finished; a download is dropped, and done again the next time.
pub fn finish(tx: &Sender<Cmd>) {
    net::CANCEL.store(true, Relaxed);
    let _ = tx.send(Cmd::Quit);
    worker::wait();
    os::close_door();
}

// ---- A dot on the icon while a save goes up or comes down: what the console does with its light ----

static MOVING: AtomicBool = AtomicBool::new(false);
static BLINKING: Mutex<bool> = Mutex::new(false); // the thread that draws it is running
pub fn moving(on: bool) {
    MOVING.store(on, Relaxed);
    if !on || !HIDDEN.load(Relaxed) { return; }
    let mut going = BLINKING.lock().unwrap();
    if *going { return; }
    // It only exists in the meantime. Even if it is over in no time, it is there long enough to be seen.
    *going = std::thread::Builder::new().stack_size(256 << 10).spawn(|| {
        for i in 0.. {
            os::dot(if i % 2 == 0 { 2 } else { 1 });
            std::thread::sleep(Duration::from_millis(700));
            let mut going = BLINKING.lock().unwrap();
            if i > 0 && !MOVING.load(Relaxed) { os::dot(0); *going = false; break; }
        }
        os::rest();
    }).is_ok();
}
/// Bottom right, with a gap around it so that it is seen on any picture. 2: big, 1: small, 0: none.
pub fn paint(i: &mut image::RgbaImage, size: u8) {
    if size == 0 { return; }
    let w = i.width() as f32;
    let (c, r) = (w * 0.76, w * if size == 2 { 0.2 } else { 0.14 });
    for (x, y, p) in i.enumerate_pixels_mut() {
        let d = (x as f32 + 0.5 - c).hypot(y as f32 + 0.5 - c);
        let (gap, dot) = ((w * 0.27 - d + 0.5).clamp(0.0, 1.0), (r - d + 0.5).clamp(0.0, 1.0));
        p.0[3] = (p.0[3] as f32 * (1.0 - gap)) as u8;
        if dot > 0.0 { p.0 = [0x1F, 0xD6, 0xC0, (255.0 * dot) as u8]; }
    }
}

pub fn run() {
    HIDDEN.store(true, Relaxed);
    os::frugal();
    let tx = worker::start(|e| if let Event::Notify(a, b) = e { os::notify(a, b) });
    let (ask, asked) = channel();
    { let ask = ask.clone(); os::listen(move |w| { let _ = ask.send(if w == "quit" { Ask::Quit } else { Ask::Open }); }); }
    let icon = os::tray(ask);
    let open = loop {
        match asked.recv() {
            Ok(Ask::Open) => break true,
            Ok(Ask::Sync) => { let _ = tx.send(Cmd::Sync); }
            Ok(Ask::Quit) | Err(_) => break false,
        }
    };
    if let Some(close) = icon { close(); }
    finish(&tx);
    if open && conf::dir().exists() { os::become_(false); }
}

#[cfg(test)]
mod tests {
    #[test]
    fn the_dot() {
        let plain = image::load_from_memory(include_bytes!("../ui/icons/tray.png")).unwrap().into_rgba8();
        for (size, seen) in [(0, false), (1, true), (2, true)] {
            let mut i = plain.clone();
            super::paint(&mut i, size);
            if let Ok(d) = std::env::var("RESUME_SHOTS") { i.save(format!("{d}/tray{size}.png")).unwrap(); }
            assert_eq!(i.get_pixel(46, 46).0 == [0x1F, 0xD6, 0xC0, 255], seen);
            assert_eq!(i.get_pixel(10, 30), plain.get_pixel(10, 30));
        }
    }
}
