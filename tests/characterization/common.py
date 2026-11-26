"""Configuracao compartilhada do harness de caracterizacao (fase 1).

O harness usa o AVSync Python como oraculo. Nada aqui faz parte do produto final.

Variaveis de ambiente (todas obrigatorias, exceto quando indicado):
  AVSYNC_PY        caminho do AVSync.py (oraculo)
  FFMPEG_BIN_DIR   pasta com ffmpeg.exe e ffprobe.exe
  MKVTOOLNIX_DIR   pasta com mkvmerge.exe e mkvpropedit.exe (opcional: sem ela so roda o fallback)
O interpretador Python que executa os scripts tambem executa o AVSync.py.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

# Evita UnicodeEncodeError ao imprimir nomes e diffs em consoles cp1252 do Windows.
for _stream in (sys.stdout, sys.stderr):
    if hasattr(_stream, "reconfigure"):
        _stream.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parents[2]
HARNESS = ROOT / "tests" / "characterization"
FIXTURES = ROOT / "tests" / "fixtures" / "generated"
GOLDEN = ROOT / "tests" / "golden"
WORK = ROOT / "tests" / "characterization" / "work"


def _require(name: str) -> Path:
    value = os.environ.get(name)
    if not value:
        sys.exit(f"Defina a variavel de ambiente {name} (veja tests/characterization/README.md)")
    return Path(value)


def avsync_py() -> Path:
    path = _require("AVSYNC_PY")
    if not path.is_file():
        sys.exit(f"AVSYNC_PY nao aponta para um arquivo: {path}")
    return path


def ffmpeg_dir() -> Path:
    path = _require("FFMPEG_BIN_DIR")
    for exe in ("ffmpeg.exe", "ffprobe.exe"):
        if not (path / exe).is_file():
            sys.exit(f"{exe} nao encontrado em {path}")
    return path


def mkvtoolnix_dir() -> Path | None:
    value = os.environ.get("MKVTOOLNIX_DIR")
    if not value:
        return None
    path = Path(value)
    if not (path / "mkvmerge.exe").is_file():
        sys.exit(f"mkvmerge.exe nao encontrado em {path}")
    return path


def tool_env(with_mkvtoolnix: bool) -> dict[str, str]:
    """Ambiente com PATH controlado: so o minimo do sistema + as ferramentas escolhidas."""
    system_root = os.environ.get("SystemRoot", r"C:\Windows")
    parts = [str(ffmpeg_dir())]
    if with_mkvtoolnix:
        mkv = mkvtoolnix_dir()
        if mkv is None:
            sys.exit("Este caso exige MKVTOOLNIX_DIR")
        parts.append(str(mkv))
    parts += [os.path.join(system_root, "System32"), system_root]
    env = {k: v for k, v in os.environ.items() if k.upper() not in ("PATH", "PYTHONPATH")}
    env["PATH"] = os.pathsep.join(parts)
    env["PYTHONIOENCODING"] = "utf-8"
    env["PYTHONUTF8"] = "1"
    return env


def run(cmd: list[str], env: dict[str, str] | None = None, timeout: int = 900, stdin_devnull: bool = True):
    return subprocess.run(
        cmd, env=env, capture_output=True, timeout=timeout,
        stdin=subprocess.DEVNULL if stdin_devnull else None,
    )


def ffprobe_json(path: Path) -> dict:
    """Inventario de streams, capitulos e anexos via ffprobe do oraculo."""
    exe = str(ffmpeg_dir() / "ffprobe.exe")
    out = run([exe, "-v", "error", "-show_format", "-show_streams", "-show_chapters",
               "-of", "json", str(path)], env=tool_env(False))
    if out.returncode != 0:
        return {"error": out.stderr.decode("utf-8", "replace").strip()}
    return json.loads(out.stdout.decode("utf-8"))


def write_json(path: Path, data) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False, sort_keys=True) + "\n", encoding="utf-8")
