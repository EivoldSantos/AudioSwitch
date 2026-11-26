use std::{env, path::PathBuf};

fn main() {
    println!("cargo:rerun-if-env-changed=AUDIOSWITCH_FFMPEG_PREFIX");
    println!("cargo:rerun-if-changed=../core");
    println!("cargo:rerun-if-changed=../native/mkvtoolnix/lib/nlohmann-json/include");
    let prefix = PathBuf::from(
        env::var_os("AUDIOSWITCH_FFMPEG_PREFIX").expect("Build the vendored FFmpeg using scripts/build-ffmpeg.sh and set AUDIOSWITCH_FFMPEG_PREFIX"),
    ).canonicalize().expect("FFmpeg prefix must exist");
    // Strip the Windows verbatim prefix for CMake's path parser.
    let path = prefix.to_string_lossy();
    let prefix = path.strip_prefix(r"\\?\").unwrap_or(&path);
    let build = cmake::Config::new("../core")
        .define("AUDIOSWITCH_FFMPEG_PREFIX", prefix)
        .profile("Release")
        .build();
    println!("cargo:rustc-link-search=native={}", build.join("lib").display());
    println!("cargo:rustc-link-search=native={prefix}/lib");
    for name in ["audioswitch_core", "avformat", "avcodec", "swresample", "avutil"] {
        println!("cargo:rustc-link-lib=static={name}");
    }
    for name in ["bcrypt", "ole32", "psapi", "user32"] {
        println!("cargo:rustc-link-lib={name}");
    }
}
