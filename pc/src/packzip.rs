//! A save as a .zip that anybody can open, and back. Inside are the game's files as they are, plus a small note
//! that says which game it is from.
use std::io::{Cursor, Read, Write};

const NOTE: &str = "resume.txt";

fn u32le(b: &[u8], at: usize) -> Option<u32> { Some(u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?)) }

/// From our package (common/pack.h).
pub fn from_pack(b: &[u8]) -> Option<Vec<u8>> {
    let tid = u64::from_le_bytes(b.get(8..16)?.try_into().ok()?);
    let mut z = zip::ZipWriter::new(Cursor::new(Vec::new()));
    let o = zip::write::SimpleFileOptions::default();
    let mut at = 32;
    loop {
        let (kind, path, size) = (*b.get(at)?, u16::from_le_bytes([*b.get(at + 2)?, *b.get(at + 3)?]) as usize, u32le(b, at + 4)? as usize);
        if kind == 0 { break; }
        let u: Vec<u16> = b.get(at + 8..at + 8 + path)?.chunks(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect();
        let name = String::from_utf16(&u).ok()?.trim_start_matches('/').to_owned();
        let data = b.get(at + 8 + path..at + 8 + path + size)?;
        if kind == 2 { z.add_directory(name, o).ok()?; } else { z.start_file(name, o).ok()?; z.write_all(data).ok()?; }
        at += 8 + path + size;
    }
    z.start_file(NOTE, o).ok()?;
    write!(z, "Resume\n{tid:016X}\n{} {}\n", u16::from_le_bytes([b[20], b[21]]), u16::from_le_bytes([b[22], b[23]])).ok()?;
    Some(z.finish().ok()?.into_inner())
}

/// To our package. A .zip without the note is also fine: then the game is the one the user chose.
pub fn to_pack(b: &[u8], tid: u64) -> Option<Vec<u8>> {
    let mut z = zip::ZipArchive::new(Cursor::new(b)).ok()?;
    let (mut dirs, mut files, mut total) = (Vec::<String>::new(), Vec::<(String, Vec<u8>)>::new(), 0u64);
    let (mut from, mut format) = (tid, [0u8; 4]);
    for i in 0..z.len() {
        let mut f = z.by_index(i).ok()?;
        let name = f.name().to_owned();
        if name == NOTE {
            let mut t = String::new();
            f.take(200).read_to_string(&mut t).ok()?;
            let l: Vec<&str> = t.lines().collect();
            from = u64::from_str_radix(l.get(1)?, 16).ok()?;
            let n: Vec<u16> = l.get(2)?.split(' ').filter_map(|n| n.parse().ok()).collect();
            if n.len() == 2 { format[..2].copy_from_slice(&n[0].to_le_bytes()); format[2..].copy_from_slice(&n[1].to_le_bytes()); }
            continue;
        }
        let clean = name.trim_end_matches('/');
        if clean.is_empty() || clean.contains('\\') || clean.split('/').any(|p| p.is_empty() || p == "." || p == "..") { return None; }
        for (i, _) in clean.match_indices('/') { if !dirs.iter().any(|d| d == &clean[..i]) { dirs.push(clean[..i].into()); } }
        if f.is_dir() { if !dirs.iter().any(|d| d == clean) { dirs.push(clean.into()); } continue; }
        total += f.size();
        if total > 32 << 20 || files.len() > 4000 { return None; }
        let mut data = Vec::new();
        f.by_ref().take(33 << 20).read_to_end(&mut data).ok()?;
        files.push((clean.into(), data));
    }
    if files.is_empty() || from != tid { return None; }
    let mut out = b"SSPK\x01\0\0\0".to_vec();
    out.extend(tid.to_le_bytes());
    out.extend([0; 4]);
    out.extend(format);
    out.extend([0; 8]);
    let mut entry = |kind: u8, path: &str, data: &[u8]| {
        let p: Vec<u8> = format!("/{path}").encode_utf16().flat_map(u16::to_le_bytes).collect();
        out.extend([kind, 0]);
        out.extend((p.len() as u16).to_le_bytes());
        out.extend((data.len() as u32).to_le_bytes());
        out.extend(p);
        out.extend(data);
    };
    dirs.sort(); // a folder always goes before what is inside
    for d in &dirs { entry(2, d, &[]); }
    for (n, d) in &files { entry(1, n, d); }
    out.extend([0; 8]);
    Some(out)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn there_and_back() {
        let mut z = zip::ZipWriter::new(Cursor::new(Vec::new()));
        let o = zip::write::SimpleFileOptions::default();
        z.start_file("sub/dentro ñ", o).unwrap();
        z.write_all(b"hola").unwrap();
        z.start_file("main", o).unwrap();
        z.write_all(&[7; 5000]).unwrap();
        let z = z.finish().unwrap().into_inner();
        let p = to_pack(&z, 0x0004000000055D00).unwrap();
        let back = to_pack(&from_pack(&p).unwrap(), 0x0004000000055D00).unwrap();
        assert_eq!(p, back);
        assert!(to_pack(&from_pack(&p).unwrap(), 0x000400000011C400).is_none(), "from another game");
        assert!(to_pack(b"nada", 1).is_none());
        for bad in ["../fuera", "a/../../b", "/raiz", "a\\b"] {
            let mut z = zip::ZipWriter::new(Cursor::new(Vec::new()));
            z.start_file(bad, o).unwrap();
            z.write_all(b"x").unwrap();
            assert!(to_pack(&z.finish().unwrap().into_inner(), 1).is_none(), "{bad}");
        }
    }
}
