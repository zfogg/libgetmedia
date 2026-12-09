use std::env;
use std::path::Path;

const LIB_NAME: &str = "cxx-template";

fn main() {
    println!("cargo:rerun-if-env-changed=CXX_TEMPLATE_LIB_DIR");
    println!("cargo:rerun-if-env-changed=CXX_TEMPLATE_LINK");
    let dir = env::var("CXX_TEMPLATE_LIB_DIR")
        .expect("Set CXX_TEMPLATE_LIB_DIR to the installed native library directory");
    println!("cargo:rustc-link-search=native={dir}");
    let linkage = env::var("CXX_TEMPLATE_LINK").unwrap_or_else(|_| "static".into());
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
        }
        "shared" => println!("cargo:rustc-link-lib=dylib={LIB_NAME}"),
        _ => panic!("CXX_TEMPLATE_LINK must be static or shared"),
    }
}
