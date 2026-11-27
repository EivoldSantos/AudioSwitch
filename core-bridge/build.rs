use std::{env, path::PathBuf};

/// Resolves a dependency prefix from an environment variable, or from the sibling
/// directory that the scripts under `scripts/` install into (next to the FFmpeg prefix).
fn dependency_prefix(variable: &str, sibling: &str, ffmpeg: &std::path::Path) -> PathBuf {
    println!("cargo:rerun-if-env-changed={variable}");
    let path = match env::var_os(variable) {
        Some(value) => PathBuf::from(value),
        None => ffmpeg.parent().expect("FFmpeg prefix has a parent").join(sibling),
    };
    path.canonicalize()
        .unwrap_or_else(|_| panic!("{variable} (or ../{sibling} next to the FFmpeg prefix) must exist: {}", path.display()))
}

/// Strips the Windows verbatim prefix for CMake's path parser.
fn plain(path: &std::path::Path) -> String {
    let text = path.to_string_lossy();
    text.strip_prefix(r"\\?\").unwrap_or(&text).replace('\\', "/")
}

fn main() {
    println!("cargo:rerun-if-env-changed=AUDIOSWITCH_FFMPEG_PREFIX");
    println!("cargo:rerun-if-changed=../core");
    println!("cargo:rerun-if-changed=../native/sqlite");
    println!("cargo:rerun-if-changed=../native/mkvtoolnix/lib/nlohmann-json/include");
    let ffmpeg = PathBuf::from(
        env::var_os("AUDIOSWITCH_FFMPEG_PREFIX").expect("Build the vendored FFmpeg using scripts/build-ffmpeg.sh and set AUDIOSWITCH_FFMPEG_PREFIX"),
    ).canonicalize().expect("FFmpeg prefix must exist");
    let opencv = dependency_prefix("AUDIOSWITCH_OPENCV_PREFIX", "opencv-install", &ffmpeg);
    let zlib = dependency_prefix("AUDIOSWITCH_ZLIB_PREFIX", "zlib-install", &ffmpeg);
    let ffmpeg_text = plain(&ffmpeg);
    let opencv_text = plain(&opencv);
    println!("cargo:rerun-if-changed={ffmpeg_text}/lib/avfilter.lib");
    println!("cargo:rerun-if-changed={ffmpeg_text}/lib/avcodec.lib");
    println!("cargo:rerun-if-changed={ffmpeg_text}/lib/avformat.lib");
    let build = cmake::Config::new("../core")
        .define("AUDIOSWITCH_FFMPEG_PREFIX", &ffmpeg_text)
        .define("AUDIOSWITCH_OPENCV_PREFIX", &opencv_text)
        .profile("Release")
        .build();
    println!("cargo:rustc-link-search=native={}", build.join("lib").display());
    println!("cargo:rustc-link-search=native={ffmpeg_text}/lib");
    println!("cargo:rustc-link-search=native={opencv_text}/lib");
    println!("cargo:rustc-link-search=native={}/lib", plain(&zlib));
    for name in [
        "audioswitch_core", "avfilter", "avformat", "avcodec", "swscale", "swresample", "avutil",
        "opencv_imgproc", "opencv_geometry", "opencv_flann", "opencv_core", "z",
    ] {
        println!("cargo:rustc-link-lib=static={name}");
    }
    for name in [
        "bcrypt", "ole32", "psapi", "user32", "advapi32", "shell32", "d3d11", "dxgi", "dxguid", "uuid", "mfplat",
        "mf", "mfuuid", "strmiids", "pdh",
    ] {
        println!("cargo:rustc-link-lib={name}");
    }
}
