//! What a game's file says about itself without decrypting anything: number, name, icon and size of its save.
//! Encrypted parts are left alone: the number is always readable, and with it the account knows the rest.
use std::io::{Read, Seek, SeekFrom};

#[derive(Clone, Default, Debug, PartialEq)]
pub struct Info {
    pub tid: u64,
    pub names: Vec<String>, // by language, in the order of SMDH
    pub icon: Option<Vec<u8>>, // 48x48, as the console keeps it (RGB565 in blocks)
    pub save_size: u32,
}

fn u32le(b: &[u8], at: usize) -> u32 { u32::from_le_bytes(b[at..at + 4].try_into().unwrap()) }
fn u64le(b: &[u8], at: usize) -> u64 { u64::from_le_bytes(b[at..at + 8].try_into().unwrap()) }

trait Source { fn at(&mut self, off: u64, len: usize) -> Option<Vec<u8>>; }
struct Plain<R>(R);
impl<R: Read + Seek> Source for Plain<R> {
    fn at(&mut self, off: u64, len: usize) -> Option<Vec<u8>> {
        let mut b = vec![0; len];
        self.0.seek(SeekFrom::Start(off)).ok()?;
        self.0.read_exact(&mut b).ok()?;
        Some(b)
    }
}
/// A compressed game (Azahar's .zcci and .zcxi): only its beginning is decompressed, as far as it is asked for.
struct Packed<D> { from: D, have: Vec<u8> }
const PACKED_MAX: u64 = 48 << 20;
impl<D: Read> Source for Packed<D> {
    fn at(&mut self, off: u64, len: usize) -> Option<Vec<u8>> {
        let end = off.checked_add(len as u64).filter(|&e| e <= PACKED_MAX)? as usize;
        if end > self.have.len() {
            let more = (end - self.have.len()) as u64;
            self.from.by_ref().take(more).read_to_end(&mut self.have).ok()?;
        }
        self.have.get(off as usize..end).map(<[u8]>::to_vec)
    }
}

/// The file's number only. Reads very little: it is used on whatever the emulator has open.
pub fn title_id<R: Read + Seek>(r: R) -> Option<u64> { open(r, |s, base| Some(u64le(&s.at(base, 0x200)?, 0x118))) }

pub fn read<R: Read + Seek>(r: R) -> Option<Info> {
    open(r, |s, base| {
        let h = s.at(base, 0x200)?;
        let mut info = Info { tid: u64le(&h, 0x118), ..Info::default() };
        if u32le(&h, 0x180) != 0 && h[0x18F] & 4 != 0 { // not encrypted
            if let Some(x) = s.at(base + 0x200 + 0x1C0, 8) { info.save_size = u64le(&x, 0).try_into().unwrap_or(0); }
        }
        let exefs = base + u32le(&h, 0x1A0) as u64 * 0x200;
        if u32le(&h, 0x1A4) == 0 { return Some(info); }
        let Some(list) = s.at(exefs, 0x200) else { return Some(info) };
        if let Some(e) = list[..160].chunks(16).find(|e| e.starts_with(b"icon\0")) {
            if let Some(smdh) = s.at(exefs + 0x200 + u32le(e, 8) as u64, 0x36C0) { smdh_into(&smdh, &mut info); }
        }
        Some(info)
    })
}

fn open<R: Read + Seek, T>(mut r: R, what: impl Fn(&mut dyn Source, u64) -> Option<T>) -> Option<T> {
    let mut head = [0; 0x20];
    r.seek(SeekFrom::Start(0)).ok()?;
    r.read_exact(&mut head).ok()?;
    let run = |s: &mut dyn Source| {
        let h = s.at(0, 0x200)?;
        match &h[0x100..0x104] {
            b"NCCH" => what(s, 0),
            b"NCSD" => { // a cartridge: the game is the first part
                let base = u32le(&h, 0x120) as u64 * 0x200;
                if &s.at(base, 0x200)?[0x100..0x104] != b"NCCH" { return None; }
                what(s, base)
            }
            _ => None,
        }
    };
    if &head[..4] != b"Z3DS" { return run(&mut Plain(r)); }
    let skip = u16::from_le_bytes([head[10], head[11]]) as u64 + u32le(&head, 12) as u64;
    r.seek(SeekFrom::Start(skip)).ok()?;
    run(&mut Packed { from: Frames { r: std::io::BufReader::new(r), now: ruzstd::decoding::FrameDecoder::new(), open: false }, have: Vec::new() })
}

/// One zstd frame after another: that is how those files are made.
struct Frames<R> { r: R, now: ruzstd::decoding::FrameDecoder, open: bool }
impl<R: Read> Read for Frames<R> {
    fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
        let bad = |e: ruzstd::decoding::errors::FrameDecoderError| std::io::Error::other(e.to_string());
        loop {
            if self.open {
                let n = self.now.read(buf)?;
                if n > 0 || buf.is_empty() { return Ok(n); }
                if !self.now.is_finished() {
                    self.now.decode_blocks(&mut self.r, ruzstd::decoding::BlockDecodingStrategy::UptoBlocks(1)).map_err(bad)?;
                    continue;
                }
                self.open = false;
            }
            if self.now.reset(&mut self.r).is_err() { return Ok(0); }
            self.open = true;
        }
    }
}

fn smdh_into(b: &[u8], info: &mut Info) {
    if &b[..4] != b"SMDH" { return; }
    let text = |b: &[u8]| {
        let u: Vec<u16> = b.chunks(2).map(|c| u16::from_le_bytes([c[0], c[1]])).take_while(|&c| c != 0).collect();
        String::from_utf16_lossy(&u).split_whitespace().collect::<Vec<_>>().join(" ")
    };
    info.names = (0..16).map(|i| {
        let t = &b[8 + i * 0x200..][..0x200];
        let long = text(&t[0x80..0x180]);
        if long.is_empty() { text(&t[..0x80]) } else { long }
    }).collect();
    info.icon = Some(b[0x24C0..0x36C0].to_vec());
}

/// The console's icon as normal pixels, and back.
pub fn icon_rgb(b: &[u8]) -> Option<Vec<u8>> {
    if b.len() != 48 * 48 * 2 { return None; }
    let mut out = vec![0; 48 * 48 * 3];
    for i in 0..48 * 48 {
        let v = u16::from_le_bytes([b[i * 2], b[i * 2 + 1]]) as u32;
        let (r, g, bl) = (v >> 11, v >> 5 & 63, v & 31);
        let at = place(i) * 3;
        out[at..at + 3].copy_from_slice(&[(r << 3 | r >> 2) as u8, (g << 2 | g >> 4) as u8, (bl << 3 | bl >> 2) as u8]);
    }
    Some(out)
}
fn place(i: usize) -> usize { // inside each block, x and y take turns in the bits of the position
    let b = i / 64;
    let x = b % 6 * 8 + ((i & 1) | (i >> 1 & 2) | (i >> 2 & 4));
    let y = b / 6 * 8 + ((i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4));
    y * 48 + x
}

#[cfg(test)]
pub mod tests {
    use super::*;
    use std::io::Cursor;
    pub fn game(tid: u64, name: &str, save: u32) -> Vec<u8> {
        let mut b = vec![0u8; 0x1000 + 0x200 + 0x36C0];
        b[0x100..0x104].copy_from_slice(b"NCCH");
        b[0x118..0x120].copy_from_slice(&tid.to_le_bytes());
        b[0x180..0x184].copy_from_slice(&0x400u32.to_le_bytes());
        b[0x18F] = 4;
        b[0x1A0..0x1A4].copy_from_slice(&8u32.to_le_bytes());
        b[0x1A4..0x1A8].copy_from_slice(&0x20u32.to_le_bytes());
        b[0x3C0..0x3C4].copy_from_slice(&save.to_le_bytes());
        b[0x1000..0x1004].copy_from_slice(b"icon");
        b[0x100C..0x1010].copy_from_slice(&0x36C0u32.to_le_bytes());
        let s = 0x1200;
        b[s..s + 4].copy_from_slice(b"SMDH");
        for (i, c) in name.encode_utf16().enumerate() { b[s + 8 + 0x280 + i * 2..][..2].copy_from_slice(&c.to_le_bytes()); }
        b[s + 0x24C0..s + 0x24C2].copy_from_slice(&0xF800u16.to_le_bytes());
        b
    }
    #[test]
    fn reads_what_a_game_says() {
        let g = game(0x0004000000055D00, "Un\njuego ñ", 0x65800);
        let i = read(Cursor::new(&g)).unwrap();
        assert_eq!((i.tid, i.names[1].as_str(), i.save_size), (0x0004000000055D00, "Un juego ñ", 0x65800));
        assert_eq!(&icon_rgb(i.icon.as_ref().unwrap()).unwrap()[..4], &[255, 0, 0, 0]);
        // Inside a cartridge.
        let mut c = vec![0u8; 0x4000];
        c[0x100..0x104].copy_from_slice(b"NCSD");
        c[0x120..0x124].copy_from_slice(&0x20u32.to_le_bytes());
        c.extend(&g);
        assert_eq!(read(Cursor::new(&c)).unwrap(), i);
        // And compressed, in two frames.
        let mut z = b"Z3DSNCSD\x01\x00\x20\x00\x03\x00\x00\x00".to_vec();
        z.resize(0x23, 0);
        for part in [&c[..0x1234], &c[0x1234..]] {
            z.extend(ruzstd::encoding::compress_to_vec(part, ruzstd::encoding::CompressionLevel::Fastest));
        }
        assert_eq!(read(Cursor::new(&z)).unwrap(), i);
        assert_eq!(title_id(Cursor::new(&z)), Some(i.tid));
    }
    #[test]
    fn survives_rubbish() {
        for n in [0, 3, 0x20, 0x1FF, 0x200, 0x5000] { assert!(read(Cursor::new(vec![0xAA; n])).is_none()); }
        let mut g = game(1, "x", 0);
        g[0x1A0..0x1A4].copy_from_slice(&u32::MAX.to_le_bytes());
        assert_eq!(read(Cursor::new(&g)).unwrap().names.len(), 0);
        g[0x1A0..0x1A4].copy_from_slice(&8u32.to_le_bytes());
        g[0x1008..0x100C].copy_from_slice(&u32::MAX.to_le_bytes());
        assert!(read(Cursor::new(&g)).unwrap().icon.is_none());
    }
}
