use std::path::Path;

fn main() {
    let root = Path::new("..");
    let common = ["engine", "folder", "github", "github_app", "http", "pack", "proto", "savesync", "sha256", "state"];
    const REPO: &str = "Alexeido/resume-3ds";
    println!("cargo:rustc-env=APP_REPO={REPO}");
    let mut c = cc::Build::new();
    c.include(root.join("common")).include(root.join("app/source")).define("SS_PC", None).define("APP_REPO", format!("\"{REPO}\"").as_str()).define("_GNU_SOURCE", None).define("__USE_MINGW_ANSI_STDIO", "1").std("gnu11");
    for f in common { c.file(root.join(format!("common/{f}.c"))); }
    c.file(root.join("app/source/report.c")).file("csrc/shim.c").compile("engine");
    for d in ["../common", "../app/source/report.c", "../github.mk", "../server/consoles.json", "../app/icondb.txt", "csrc", "ui", "art"] { println!("cargo:rerun-if-changed={d}"); }

    if std::env::var("CARGO_CFG_WINDOWS").is_ok() { resources(); }

    // The same identifier as the console app. It isn't a secret.
    let mk = std::fs::read_to_string(root.join("github.mk")).unwrap();
    let id = mk.lines().find_map(|l| l.strip_prefix("GH_OAUTH_ID")).and_then(|l| l.split_once(":=")).unwrap().1.trim().to_owned();
    println!("cargo:rustc-env=GH_OAUTH_ID={id}");
    slint_build::compile_with_config("ui/app.slint", slint_build::CompilerConfiguration::new().with_style("fluent-light".into())).unwrap();
}

/// The icon, the version and what the program asks of Windows, inside the .exe.
fn resources() {
    let out = std::env::var("OUT_DIR").unwrap();
    let v = std::env::var("CARGO_PKG_VERSION").unwrap();
    let rc = std::fs::read_to_string("windows/app.rc").unwrap().replace("@NUMBERS@", &format!("{},0", v.replace('.', ","))).replace("@VERSION@", &v);
    std::fs::write(format!("{out}/app.rc"), rc).unwrap();
    println!("cargo:rerun-if-changed=windows");
    let tool = std::env::var("WINDRES").unwrap_or_else(|_| if cfg!(windows) { "windres".into() } else { "x86_64-w64-mingw32-windres".into() });
    let ok = std::process::Command::new(&tool).args(["-I", "windows", "-I", "ui/icons", "-o", &format!("{out}/app.res.o"), &format!("{out}/app.rc")]).status();
    assert!(ok.is_ok_and(|s| s.success()), "{tool} is needed for the icon: it comes with mingw-w64");
    println!("cargo:rustc-link-arg-bins={out}/app.res.o");
}
