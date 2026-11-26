"""Captura os limites exatos de conteudo de audio do oraculo para cada fixture.

O AVSync.py usa esses limites como primeira e ultima ancora, e o resultado depende deles na
casa de microssegundos (um inicio de 1,0000208 s em vez de 1,0 s muda qual ancora o filtro de
5 s descarta). O CSV so traz milissegundos truncados, entao a paridade temporal parte daqui.

Os valores vem das proprias funcoes do oraculo (extracao com soxr + `audio_boundaries`).
A secao `quick` replica a extracao a 8 kHz mono que o legado usa so no estagio uniforme.

Uso: python capture_audio_bounds.py [--check]
Saida: tests/golden/audio_bounds.json
"""
from __future__ import annotations

import importlib.util
import json
import sys
import tempfile
from pathlib import Path

from common import FIXTURES, GOLDEN, avsync_py, ffmpeg_dir, ffprobe_json, run, tool_env, write_json

DB_THRESHOLDS = (-40.0, -30.0)
SAMPLE_RATE = 48000
OUTPUT = GOLDEN / "audio_bounds.json"
FILES = ("ref.mkv", "ref_plain.mkv", "foreign_offset.mkv", "foreign_drift.mkv", "foreign_cut.mkv")


def load_oracle():
    spec = importlib.util.spec_from_file_location("avsync_oracle", avsync_py())
    module = importlib.util.module_from_spec(spec)
    sys.modules["avsync_oracle"] = module
    spec.loader.exec_module(module)
    return module


def extract_wav(oracle, media: Path, stream_index: int, wav: Path, sample_rate: int, channels: int) -> None:
    """Extracao PCM. 48 kHz estero = sync; 8 kHz mono = limites rapidos do estagio uniforme."""
    resample = f"aresample=resampler=soxr:precision=28:cutoff={0.99 if sample_rate >= 44100 else 0.90}"
    cmd = [str(ffmpeg_dir() / "ffmpeg.exe"), "-hide_banner", "-loglevel", "error", "-i", str(media),
           "-map", f"0:{stream_index}", "-vn", "-c:a", "pcm_s16le", "-ar", str(sample_rate),
           "-ac", str(channels), "-af", resample, "-y", "-f", "wav", str(wav)]
    out = run(cmd, env=tool_env(False))
    if out.returncode != 0:
        raise SystemExit(f"ffmpeg falhou em {media.name}:{stream_index}: {out.stderr.decode('utf-8', 'replace')}")


def bounds_for(oracle, media: Path, streams_info: list, tmp: Path, sample_rate: int, channels: int) -> dict:
    streams: dict = {}
    for stream in streams_info:
        if stream.get("codec_type") != "audio":
            continue
        index = int(stream["index"])
        wav = Path(tmp) / f"{media.name}.{index}.{sample_rate}.wav"
        extract_wav(oracle, media, index, wav, sample_rate, channels)
        per_db: dict = {}
        for db in DB_THRESHOLDS:
            start, end = oracle.find_audio_start_end(str(wav), db)
            per_db[str(int(db))] = {
                "start": start, "end": end,
                "startSample": round(start * sample_rate), "endSample": round(end * sample_rate),
            }
        streams[str(index)] = per_db
    return streams


def capture() -> dict:
    oracle = load_oracle()
    assert oracle.DEFAULT_SAMPLE_RATE == SAMPLE_RATE
    files: dict = {}
    quick: dict = {}
    with tempfile.TemporaryDirectory(prefix="avsync_bounds_") as tmp:
        for name in FILES:
            media = FIXTURES / name
            info = ffprobe_json(media)
            streams_info = info.get("streams", [])
            files[name] = bounds_for(oracle, media, streams_info, Path(tmp), SAMPLE_RATE, oracle.DEFAULT_CHANNELS)
            quick[name] = bounds_for(oracle, media, streams_info, Path(tmp), 8000, 1)
    return {"sampleRate": SAMPLE_RATE, "files": files,
            "quick": {"sampleRate": 8000, "channels": 1, "files": quick}}


def main() -> int:
    data = capture()
    if "--check" in sys.argv:
        if not OUTPUT.is_file():
            print(f"Sem golden: {OUTPUT}")
            return 1
        current = json.loads(OUTPUT.read_text(encoding="utf-8"))
        if current != data:
            print("DIFERE: os limites de audio mudaram")
            return 1
        print("OK")
        return 0
    write_json(OUTPUT, data)
    for name, streams in data["files"].items():
        for index, per_db in streams.items():
            b = per_db["-40"]
            q = data["quick"]["files"][name][index]["-40"]
            print(f"{name}:{index}  -40 dB  48k {b['start']!r} .. {b['end']!r}  |  8k {q['start']!r} .. {q['end']!r}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
