//! The picture of a computer, built by hand: shape, color, window, lights and system. It travels in the account as
//! the consoles' do, in a word of at most 30 letters: pc-tower-white-1r-cachyos (1: with window; r: red lights).
//! The consoles draw it too: after a change here, app/art/pcs.py.
use serde_json::Value;
use std::sync::LazyLock;

pub struct Os { pub key: String, pub name: String, pub group: String, art: String }
static SYSTEMS: LazyLock<Vec<Os>> = LazyLock::new(|| {
    let v: Value = serde_json::from_str(include_str!("../art/os.json")).unwrap();
    let s = |o: &Value, k: &str| o[k].as_str().unwrap().to_owned();
    v.as_array().unwrap().iter().map(|o| Os { key: s(o, "key"), name: s(o, "name"), group: s(o, "group"), art: s(o, "art") }).collect()
});
impl Os {
    /// Alone, to choose it.
    pub fn tile(&self) -> String { format!("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 42 42\"><rect width=\"42\" height=\"42\" rx=\"10\" fill=\"#1B2638\"/><g transform=\"translate(9 9)\">{}</g></svg>", self.art) }
}
pub fn systems() -> &'static [Os] { &SYSTEMS }

pub const FORMS: [(&str, &str); 6] = [("tower", "Torre"), ("laptop", "Portátil"), ("mini", "Mini PC"), ("aio", "Todo en uno"), ("deck", "Consola portátil"), ("cube", "Consola de salón")];
pub const COLORS: [(&str, &str, &str); 3] = [("white", "Blanco", "#F1F4F7"), ("gray", "Gris", "#8A94A0"), ("black", "Negro", "#262B33")];
pub const LIGHTS: [(char, &str, &str); 10] = [('0', "Sin luces", ""), ('r', "Rojo", "#FF3B45"), ('o', "Naranja", "#FF8A1F"), ('y', "Amarillo", "#FFD21F"), ('g', "Verde", "#3DE06B"),
    ('c', "Cian", "#22E0E8"), ('b', "Azul", "#2F7DFF"), ('p', "Morado", "#A64DFF"), ('k', "Rosa", "#FF5CC0"), ('x', "Arcoíris", "url(#rb)")];

#[derive(Clone, Debug, PartialEq)]
pub struct Design { pub form: usize, pub color: usize, pub window: bool, pub light: usize, pub os: usize }

impl Design {
    pub fn parse(s: &str) -> Option<Design> {
        let mut p = s.split('-');
        if p.next() != Some("pc") { return None; }
        let form = p.next().and_then(|f| FORMS.iter().position(|x| x.0 == f))?;
        let color = p.next().and_then(|c| COLORS.iter().position(|x| x.0 == c))?;
        let mut look = p.next()?.chars();
        let window = look.next()? == '1';
        let l = look.next()?;
        let os = p.next().and_then(|o| systems().iter().position(|x| x.key == o))?;
        Some(Design { form, color, window, light: LIGHTS.iter().position(|x| x.0 == l)?, os })
    }
    pub fn slug(&self) -> String {
        format!("pc-{}-{}-{}{}-{}", FORMS[self.form].0, COLORS[self.color].0, self.window as u8, LIGHTS[self.light].0, systems()[self.os].key)
    }
    pub fn has_window(&self) -> bool { FORMS[self.form].0 == "tower" }

    /// This very computer, as far as it can be guessed.
    pub fn guess() -> Design {
        let (os, form) = crate::os::looks();
        let at = |k: &str| systems().iter().position(|o| o.key == k).unwrap();
        Design { form: FORMS.iter().position(|f| f.0 == form).unwrap(), color: 2, window: form == "tower", light: if form == "tower" { 6 } else { 0 }, os: at(os) }
    }

    pub fn svg(&self) -> String {
        // main, shade, edge, detail
        let (main, shade, edge, detail) = [("#F4F6F9", "#DCE2E9", "#B9C3CE", "#9AA6B3"), ("#98A2AE", "#7F8A97", "#626D7A", "#515B67"), ("#2B313A", "#1E232A", "#0F1216", "#4A535F")][self.color];
        let lit = LIGHTS[self.light].2;
        let on = !lit.is_empty();
        let mut s = String::from("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 96 96\"><defs><linearGradient id=\"sc\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"><stop offset=\"0\" stop-color=\"#24324A\"/><stop offset=\"1\" stop-color=\"#0E1523\"/></linearGradient>\
            <linearGradient id=\"rb\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"><stop offset=\"0\" stop-color=\"#FF3B45\"/><stop offset=\".25\" stop-color=\"#FFB81F\"/><stop offset=\".5\" stop-color=\"#3DE06B\"/><stop offset=\".75\" stop-color=\"#2F9DFF\"/><stop offset=\"1\" stop-color=\"#B44DFF\"/></linearGradient></defs>");
        let logo = |x: f32, y: f32, size: f32| format!("<g transform=\"translate({x} {y}) scale({})\">{}</g>", size / 24.0, systems()[self.os].art);
        let r = |x: f32, y: f32, w: f32, h: f32, rx: f32, fill: &str| format!("<rect x=\"{x}\" y=\"{y}\" width=\"{w}\" height=\"{h}\" rx=\"{rx}\" fill=\"{fill}\"/>");
        let c = |x: f32, y: f32, rad: f32, fill: &str| format!("<circle cx=\"{x}\" cy=\"{y}\" r=\"{rad}\" fill=\"{fill}\"/>");
        let ring = |x: f32, y: f32, rad: f32, w: f32| format!("<circle cx=\"{x}\" cy=\"{y}\" r=\"{rad}\" fill=\"none\" stroke=\"{lit}\" stroke-width=\"{w}\"/>");
        let glow = |x: f32, y: f32, w: f32, h: f32, rx: f32| (1..=3).map(|i| { let g = i as f32 * 1.3; format!("<rect x=\"{}\" y=\"{}\" width=\"{}\" height=\"{}\" rx=\"{}\" fill=\"{lit}\" opacity=\".14\"/>", x - g, y - g, w + 2.0 * g, h + 2.0 * g, rx + g) }).collect::<String>();
        let shadow = |x: f32, w: f32| format!("<ellipse cx=\"{}\" cy=\"88\" rx=\"{}\" ry=\"2.6\" fill=\"#0B2A4A\" opacity=\".16\"/>", x + w / 2.0, w / 2.0);
        let screen = |x: f32, y: f32, w: f32, h: f32, size: f32| r(x, y, w, h, 1.6, "url(#sc)")
            + &format!("<path d=\"M{} {y}h{}l{} {h}h{}z\" fill=\"#FFFFFF\" opacity=\".05\"/>", x + w * 0.55, w * 0.25, -w * 0.3, -w * 0.25)
            + &logo(x + (w - size) / 2.0, y + (h - size) / 2.0, size);
        let monitor = |x: f32, y: f32, w: f32, h: f32, size: f32| {
            r(x + w / 2.0 - 4.0, y + h - 1.0, 8.0, 87.0 - y - h, 0.0, shade) + &r(x + w / 2.0 - 12.0, 85.0, 24.0, 3.0, 1.5, edge)
                + &r(x, y, w, h, 3.2, edge) + &r(x, y, w, h - 1.2, 3.2, main) + &screen(x + 2.6, y + 2.6, w - 5.2, h - 7.4, size)
        };
        match FORMS[self.form].0 {
            "tower" => {
                s += &shadow(4.0, 88.0);
                s += &monitor(4.0, 26.0, 52.0, 40.0, 24.0);
                let (x, y, w, h) = (60.0, 14.0, 32.0, 74.0);
                if on { s += &glow(x, y, w, h, 3.5); }
                s += &(r(x, y, w, h, 3.5, edge) + &r(x, y, w, h - 1.6, 3.5, main) + &r(x, y, 3.0, h - 1.6, 1.5, shade));
                if self.window {
                    s += &(r(x + 5.0, y + 6.0, w - 8.0, 52.0, 2.2, "#0C1017") + &r(x + 7.0, y + 40.0, w - 12.0, 5.0, 1.0, "#323B48"));
                    for i in 0..2 {
                        let (fx, fy) = (x + w / 2.0 + 1.0, y + 16.0 + i as f32 * 16.0);
                        if on { s += &format!("<circle cx=\"{fx}\" cy=\"{fy}\" r=\"8\" fill=\"{lit}\" opacity=\".22\"/>"); }
                        s += &(c(fx, fy, 6.6, "#1B222D") + &if on { ring(fx, fy, 6.2, 1.6) } else { c(fx, fy, 5.6, "#2A3340") } + &c(fx, fy, 1.7, if on { lit } else { "#4B5666" }));
                        for a in 0..3 { s += &format!("<path d=\"M{fx} {fy}q3.6 -1.4 4.2 -3.8\" stroke=\"#8FA0B5\" stroke-width=\"1.2\" fill=\"none\" opacity=\".55\" transform=\"rotate({} {fx} {fy})\"/>", a * 120); }
                    }
                    if on { s += &r(x + 7.0, y + 49.0, w - 12.0, 1.6, 0.8, lit); }
                    s += &format!("<path d=\"M{} {}h8l-16 52h-8z\" fill=\"#FFFFFF\" opacity=\".06\"/>", x + 20.0, y + 6.0);
                } else {
                    s += &(r(x + 7.0, y + 7.0, w - 11.0, 4.0, 1.2, shade) + &r(x + 7.0, y + 14.0, w - 11.0, 4.0, 1.2, shade));
                    for i in 0..5 { s += &r(x + 9.0, y + 26.0 + i as f32 * 5.0, w - 15.0, 1.8, 0.9, shade); }
                    if on { s += &r(x + 1.0, y + 3.0, 1.8, h - 8.0, 0.9, lit); }
                }
                s += &(c(x + w / 2.0 + 1.0, y + 65.5, 2.6, detail) + &c(x + w / 2.0 + 1.0, y + 65.5, 1.3, if on { lit } else { shade }));
            }
            "laptop" => {
                s += &shadow(6.0, 84.0);
                if on { s += &glow(12.0, 64.0, 72.0, 16.0, 3.0); }
                s += &(r(14.0, 18.0, 68.0, 48.0, 3.6, edge) + &r(14.0, 18.0, 68.0, 47.0, 3.6, main) + &screen(16.8, 20.8, 62.4, 40.0, 27.0));
                s += &format!("<path d=\"M12 66h72l7 17a2.6 2.6 0 0 1 -2.5 3.6h-81a2.6 2.6 0 0 1 -2.5 -3.6z\" fill=\"{edge}\"/><path d=\"M12 65h72l7 16.6a2.4 2.4 0 0 1 -2.4 3.2h-81.2a2.4 2.4 0 0 1 -2.4 -3.2z\" fill=\"{main}\"/>");
                s += "<path d=\"M15.5 67.4h65l2.8 7.2h-70.6z\" fill=\"#12171F\"/>";
                for row in 0..3 {
                    let (y, x0, x1) = (68.4 + row as f32 * 2.1, 16.6 - row as f32 * 0.9, 79.4 + row as f32 * 0.9);
                    let step = (x1 - x0) / 13.0;
                    for k in 0..13 { s += &r(x0 + k as f32 * step + 0.4, y, step - 0.8, 1.4, 0.4, if on { if self.light == 9 { ["#FF3B45", "#FF8A1F", "#FFD21F", "#3DE06B", "#22E0E8", "#2F7DFF", "#A64DFF"][k * 7 / 13] } else { lit } } else { "#5B6675" }); }
                }
                s += &r(39.0, 76.6, 18.0, 6.0, 1.2, shade);
            }
            "mini" => {
                s += &shadow(4.0, 88.0);
                s += &monitor(4.0, 24.0, 56.0, 42.0, 26.0);
                if on { s += &glow(64.0, 68.0, 28.0, 20.0, 4.0); }
                s += &(r(64.0, 68.0, 28.0, 20.0, 4.0, edge) + &r(64.0, 68.0, 28.0, 18.6, 4.0, main) + &r(68.0, 73.0, 9.0, 1.8, 0.9, detail) + &r(68.0, 77.0, 5.0, 1.8, 0.9, detail) + &c(86.0, 76.0, 2.0, if on { lit } else { detail }));
                if on { s += &r(67.0, 83.0, 22.0, 1.4, 0.7, lit); }
            }
            "aio" => {
                s += &shadow(20.0, 56.0);
                if on { s += &glow(6.0, 12.0, 84.0, 60.0, 5.0); }
                s += &(r(38.0, 70.0, 20.0, 15.0, 0.0, shade) + &r(28.0, 84.0, 40.0, 4.0, 2.0, edge) + &r(6.0, 12.0, 84.0, 60.0, 5.0, edge) + &r(6.0, 12.0, 84.0, 58.6, 5.0, main) + &screen(9.4, 15.4, 77.2, 44.0, 30.0));
                s += &r(44.0, 64.0, 8.0, 1.8, 0.9, if on { lit } else { detail });
            }
            "deck" => {
                if on { s += &glow(3.0, 27.0, 90.0, 42.0, 15.0); }
                s += &format!("<path d=\"M17 26h62c9 0 15 6 15 15v14c0 9 -3 17 -10 17c-5 0 -7 -4 -12 -4h-48c-5 0 -7 4 -12 4c-7 0 -10 -8 -10 -17v-14c0 -9 6 -15 15 -15z\" fill=\"{edge}\"/><path d=\"M17 25h62c9 0 15 6 15 15v14c0 9 -3 16.6 -10 16.6c-5 0 -7 -4 -12 -4h-48c-5 0 -7 4 -12 4c-7 0 -10 -7.600 -10 -16.600v-14c0 -9 6 -15 15 -15z\" fill=\"{main}\"/>");
                s += &(r(22.0, 28.6, 52.0, 34.6, 2.6, "#0A0D12") + &screen(23.8, 30.4, 48.4, 31.0, 22.0));
                for x in [13.0, 83.0] {
                    if on { s += &(format!("<circle cx=\"{x}\" cy=\"37\" r=\"7.4\" fill=\"{lit}\" opacity=\".25\"/>") + &ring(x, 37.0, 5.6, 1.5)); }
                    s += &(c(x, 37.0, 4.8, edge) + &c(x, 36.6, 3.5, detail) + &r(x - 4.4, 54.0, 8.8, 8.8, 1.8, shade));
                }
                s += &(r(9.4, 46.6, 7.2, 2.4, 0.8, detail) + &r(11.8, 44.2, 2.4, 7.2, 0.8, detail));
                for (dx, dy) in [(0.0, -3.0), (3.0, 0.0), (0.0, 3.0), (-3.0, 0.0)] { s += &c(83.0 + dx, 47.8 + dy, 1.35, detail); }
            }
            _ => {
                s += &shadow(8.0, 80.0);
                if on { s += &glow(14.0, 18.0, 56.0, 56.0, 7.0); }
                s += &(r(14.0, 18.0, 56.0, 58.0, 7.0, edge) + &r(14.0, 18.0, 56.0, 56.4, 7.0, main) + &r(18.0, 22.0, 48.0, 42.0, 4.0, "url(#sc)") + &logo(28.0, 29.0, 28.0));
                s += &(r(20.0, 68.0, 44.0, 2.4, 1.2, if on { lit } else { detail }) + &r(20.0, 76.0, 8.0, 3.0, 1.0, edge) + &r(56.0, 76.0, 8.0, 3.0, 1.0, edge));
                // Its controller.
                s += &format!("<path d=\"M58 72h24c6 0 9 6 9.600 11.500c.3 3.500 -1.200 5 -3.400 5c-3 0 -4.400 -4 -7.200 -4h-22c-2.800 0 -4.200 4 -7.200 4c-2.200 0 -3.700 -1.500 -3.400 -5c.6 -5.500 3.600 -11.500 9.600 -11.500z\" fill=\"{edge}\"/><path d=\"M58 71h24c6 0 9 6 9.600 11.500c.3 3.500 -1.200 5 -3.400 5c-3 0 -4.400 -4 -7.200 -4h-22c-2.800 0 -4.200 4 -7.200 4c-2.200 0 -3.700 -1.500 -3.400 -5c.6 -5.500 3.600 -11.500 9.600 -11.500z\" fill=\"{shade}\"/>");
                s += &(r(54.6, 76.2, 6.4, 2.0, 0.7, detail) + &r(56.8, 74.0, 2.0, 6.4, 0.7, detail) + &c(64.6, 81.0, 2.0, detail) + &c(75.4, 81.0, 2.0, detail) + &c(82.0, 74.8, 1.2, if on { lit } else { detail }) + &c(82.0, 79.4, 1.2, detail) + &c(84.3, 77.1, 1.2, detail) + &c(79.7, 77.1, 1.2, detail));
            }
        }
        s + "</svg>"
    }
}

/// The consoles' pictures, the same ones the server draws.
static CONSOLES: LazyLock<Value> = LazyLock::new(|| serde_json::from_str(include_str!("../../server/consoles.json")).unwrap());

pub fn svg(design: &str) -> String {
    if let Some(d) = Design::parse(design) { return d.svg(); }
    if let Some(s) = CONSOLES[design]["svg"].as_str() { return s.replace("cID", "c"); }
    // Something newer than this program, or not chosen yet.
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 48 48\"><rect x=\"6\" y=\"4\" width=\"36\" height=\"19\" rx=\"3\" fill=\"#9FB2C6\"/><rect x=\"11\" y=\"7\" width=\"26\" height=\"13\" rx=\"1\" fill=\"#5F6E82\"/><rect x=\"6\" y=\"25\" width=\"36\" height=\"19\" rx=\"3\" fill=\"#9FB2C6\"/><rect x=\"15\" y=\"28\" width=\"18\" height=\"13\" rx=\"1\" fill=\"#5F6E82\"/></svg>".into()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn every_picture_fits_and_comes_back() {
        let mut n = 0;
        for form in 0..FORMS.len() { for color in 0..COLORS.len() { for light in 0..LIGHTS.len() { for os in 0..systems().len() { for window in [false, true] {
            let d = Design { form, color, window, light, os };
            let s = d.slug();
            assert!(s.len() <= 30 && s.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-'), "{s}");
            assert_eq!(Design::parse(&s), Some(d));
            n += 1;
        } } } } }
        assert_eq!(n, 6 * 3 * 10 * systems().len() * 2);
        for bad in ["", "pc", "pc-tower", "pc-tower-white-1r", "pc-tower-white-1r-nada", "3ds-negra", "pc-ñ-white-1r-linux", "pc-tower-white--linux"] { assert_eq!(Design::parse(bad), None, "{bad}"); }
        let g = Design::guess();
        assert_eq!(Design::parse(&g.slug()), Some(g));
    }
}
