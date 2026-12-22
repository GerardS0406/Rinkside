use std::{env, path::PathBuf, process::Command};

fn main() {
    println!("cargo:rustc-check-cfg=cfg(rinkside_sparkle)");
    println!("cargo:rerun-if-env-changed=RINKSIDE_SPARKLE_DIR");
    if env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("macos") {
        if let Some(frameworks) = env::var_os("RINKSIDE_SPARKLE_DIR") {
            let frameworks = PathBuf::from(frameworks).canonicalize().expect("Sparkle directory");
            let obj = PathBuf::from(env::var_os("OUT_DIR").unwrap()).join("updates.o");
            println!("cargo:rerun-if-changed=../macos/updates.m");
            println!("cargo:rerun-if-changed={}/Sparkle.framework", frameworks.display());
            let status = Command::new("xcrun")
                .args(["clang", "-fobjc-arc", "-arch", "arm64", "-mmacosx-version-min=15.0", "-F"])
                .arg(&frameworks)
                .args(["-c", "../macos/updates.m", "-o"])
                .arg(&obj)
                .status()
                .expect("compile Sparkle integration");
            assert!(status.success(), "compiling the Mac updater failed");
            println!("cargo:rustc-cfg=rinkside_sparkle");
            println!("cargo:rustc-link-arg={}", obj.display());
            println!("cargo:rustc-link-search=framework={}", frameworks.display());
            println!("cargo:rustc-link-lib=framework=Sparkle");
            println!("cargo:rustc-link-arg=-Wl,-rpath,@executable_path/../Frameworks");
        }
    }
    tauri_build::build();
}
