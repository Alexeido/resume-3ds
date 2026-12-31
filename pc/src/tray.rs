//! Resume in the background: only the worker and the icon next to the clock. No window is ever made here, so
//! neither the drawing nor the fonts are loaded: opening it turns this same process into the one with the
//! window, and closing the window turns it back, with all its memory released.
use crate::{conf, net, os, worker};
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::mpsc::{Sender, channel};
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
