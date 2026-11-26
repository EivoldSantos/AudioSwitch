"""Registra o ambiente exato do oraculo em tests/golden/oracle.lock.json.

  python capture_oracle.py [--check]   (--check falha se o ambiente atual divergir do lock)
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.metadata as metadata
import json
import platform
import subprocess
import sys
from pathlib import Path

from common import GOLDEN, avsync_py, ffmpeg_dir, mkvtoolnix_dir, tool_env, write_json

LOCK = GOLDEN / "oracle.lock.json"

# Pacotes baixados e verificados contra o SHA-256 publicado pelo distribuidor.
PACKAGES = {
    "ffmpeg": {
        "url": "https://www.gyan.dev/ffmpeg/builds/packages/ffmpeg-9.1-full_build.7z",
        "sha256": "1a86f2c8b51b4990ae9a0b0f8bd4f345f5c79389d293ac3fda128a58ec507b16",
        "why_full": "O AVSync.py exige aresample=resampler=soxr; o build 'essentials' nao tem libsoxr.",
    },
    "mkvtoolnix": {
        "url": "https://mkvtoolnix.download/windows/releases/75.0.0/mkvtoolnix-64-bit-75.0.0.7z",
        "sha256": "411e4dc6e199b6cd7ee4f81380ed242e89258909008db4a28c80ac439cf44f8b",
    },
}
PY_PACKAGES = ["opencv-python", "numpy", "scipy", "Pillow", "ImageHash", "tqdm"]


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def first_line(cmd: list[str]) -> str:
    out = subprocess.run(cmd, capture_output=True, env=tool_env(False))
    return out.stdout.decode("utf-8", "replace").splitlines()[0].strip()


def git(args: list[str], cwd: Path) -> str:
    out = subprocess.run(["git", *args], cwd=cwd, capture_output=True)
    return out.stdout.decode("utf-8", "replace").strip()


def capture() -> dict:
    engine = avsync_py()
    repo = engine.parent
    ffdir = ffmpeg_dir()
    mkv = mkvtoolnix_dir()
    ffmpeg_exe = ffdir / "ffmpeg.exe"
    config = subprocess.run([str(ffmpeg_exe), "-hide_banner", "-version"], capture_output=True).stdout.decode("utf-8", "replace")
    soxr = "--enable-libsoxr" in config
    lock = {
        "schema": 1,
        "avsync": {
            "AVSync.py": {"sha256": sha256(engine)},
            "AVSync_batch.py": {"sha256": sha256(engine.with_name("AVSync_batch.py"))},
            "git_commit": git(["rev-parse", "HEAD"], repo),
            "git_tracked_changes": git(["status", "--porcelain", "--untracked-files=no"], repo) or "clean",
        },
        "python": {"version": platform.python_version(), "implementation": platform.python_implementation(),
                   "packages": {name: metadata.version(name) for name in PY_PACKAGES}},
        "ffmpeg": {**PACKAGES["ffmpeg"], "version_line": first_line([str(ffmpeg_exe), "-version"]),
                   "libsoxr_enabled": soxr,
                   "ffmpeg.exe": sha256(ffmpeg_exe), "ffprobe.exe": sha256(ffdir / "ffprobe.exe")},
        "os": platform.platform(),
    }
    if mkv is not None:
        lock["mkvtoolnix"] = {**PACKAGES["mkvtoolnix"],
                              "version_line": first_line([str(mkv / "mkvmerge.exe"), "--version"]),
                              "mkvmerge.exe": sha256(mkv / "mkvmerge.exe"),
                              "mkvpropedit.exe": sha256(mkv / "mkvpropedit.exe")}
    return lock


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    current = capture()
    if args.check:
        expected = json.loads(LOCK.read_text(encoding="utf-8"))
        problems = []
        for key in ("avsync", "python", "ffmpeg", "mkvtoolnix"):
            if expected.get(key) != current.get(key):
                problems.append(key)
        if problems:
            print("Ambiente diverge do oraculo registrado em:", ", ".join(problems))
            return 1
        print("Ambiente coincide com oracle.lock.json")
        return 0
    write_json(LOCK, current)
    print(json.dumps(current, indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
