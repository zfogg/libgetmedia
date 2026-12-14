use std::env;
use std::path::Path;

const LIB_NAME: &str = "getmedia";

fn main() {
    println!("cargo:rerun-if-env-changed=GETMEDIA_LIB_DIR");
    println!("cargo:rerun-if-env-changed=GETMEDIA_LINK");
    println!("cargo:rerun-if-env-changed=GETMEDIA_STATIC_DEPENDENCIES");
    println!("cargo:rerun-if-env-changed=PKG_CONFIG");
    let dir = env::var("GETMEDIA_LIB_DIR")
        .expect("Set GETMEDIA_LIB_DIR to the installed native library directory");
    println!("cargo:rustc-link-search=native={dir}");
    let linkage = env::var("GETMEDIA_LINK").unwrap_or_else(|_| "static".into());
    let candidates = if linkage == "static" {
        vec![
            format!("{LIB_NAME}-static.lib"),
            format!("lib{LIB_NAME}-static.a"),
            format!("lib{LIB_NAME}.a"),
        ]
    } else {
        vec![
            format!("{LIB_NAME}.lib"),
            format!("lib{LIB_NAME}.dll.a"),
            format!("lib{LIB_NAME}.so"),
            format!("lib{LIB_NAME}.dylib"),
        ]
    };
    for name in candidates {
        let path = Path::new(&dir).join(name);
        if path.exists() {
            println!("cargo:rerun-if-changed={}", path.display());
        }
    }
    match linkage.as_str() {
        "static" => {
            let name = if env::var("CARGO_CFG_TARGET_OS").unwrap() == "windows" {
                format!("{LIB_NAME}-static")
            } else {
                LIB_NAME.to_owned()
            };
            println!("cargo:rustc-link-lib=static={name}");
            if env::var("CARGO_CFG_TARGET_FAMILY").as_deref() == Ok("unix") {
                println!("cargo:rustc-link-lib=m");
            }
            let mut packages = vec!["--libs", "libcurl", "libuv >= 1.34.0", "libxml-2.0"];
            if env::var_os("GETMEDIA_STATIC_DEPENDENCIES").is_some() {
                packages.insert(0, "--static");
            }
            if env::var_os("CARGO_FEATURE_FFMPEG").is_some() {
                packages.extend(["libavformat", "libavcodec", "libavutil", "libswresample"]);
            }
            let output = std::process::Command::new(
                env::var_os("PKG_CONFIG").unwrap_or_else(|| "pkg-config".into()),
            )
            .args(packages)
            .output()
            .expect("pkg-config is required for native static linking");
            assert!(
                output.status.success(),
                "pkg-config could not resolve the native static dependencies"
            );
            let flags = String::from_utf8(output.stdout).expect("pkg-config output is not UTF-8");
            for flag in flags.split_whitespace() {
                if let Some(path) = flag.strip_prefix("-L") {
                    println!("cargo:rustc-link-search=native={path}");
                } else if let Some(library) = flag.strip_prefix("-l") {
                    println!("cargo:rustc-link-lib={library}");
                } else {
                    println!("cargo:rustc-link-arg={flag}");
                }
            }
        }
        "shared" => println!("cargo:rustc-link-lib=dylib={LIB_NAME}"),
        _ => panic!("GETMEDIA_LINK must be static or shared"),
    }
}
