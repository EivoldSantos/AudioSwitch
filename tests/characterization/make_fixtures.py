"""Gera as fixtures sinteticas da fase 1 de forma deterministica.

Conteudo: 8 cenas de 6 s (48 s, 320x180, 25 fps) com cortes secos. A referencia e as variantes
estrangeiras derivam do mesmo conteudo, entao a verdade de terreno do sincronismo e conhecida:

  foreign_offset  intro de 2.0 s antes do conteudo (atraso fixo)
  foreign_drift   intro de 1.5 s e conteudo 1% mais lento (deriva progressiva)
  foreign_cut     intro de 1.0 s e remocao de [18 s, 24 s) (corte no meio)

Uso: python make_fixtures.py [--check]   (--check compara com tests/fixtures/fixtures.lock.json)
"""
from __future__ import annotations

import argparse
import hashlib
import shutil
import sys
from pathlib import Path

from common import FIXTURES, ROOT, ffmpeg_dir, ffprobe_json, run, tool_env, write_json

LOCK = ROOT / "tests" / "fixtures" / "fixtures.lock.json"
SCENES = 8
SCENE_S = 6
TOTAL_S = SCENES * SCENE_S
SIZE = "320x180"
FPS = 25
TONE_REF, TONE_POR, TONE_SPA = 440, 330, 262

# (filtro lavfi, opcoes): fontes deterministicas e visualmente distintas.
SCENE_SOURCES = [
    f"testsrc2=s={SIZE}:r={FPS}:d={SCENE_S}",
    f"rgbtestsrc=s={SIZE}:r={FPS}:d={SCENE_S}",
    f"mandelbrot=s={SIZE}:r={FPS}:end_scale=0.05",
    f"smptehdbars=s={SIZE}:r={FPS}:d={SCENE_S}",
    f"life=s={SIZE}:r={FPS}:ratio=0.2:seed=7:mold=10:life_color=#00ff00:death_color=#aa0000",
    f"sierpinski=s={SIZE}:r={FPS}:seed=3:jump=2",
    f"cellauto=s={SIZE}:r={FPS}:rule=110:random_seed=5:random_fill_ratio=0.3",
    f"yuvtestsrc=s={SIZE}:r={FPS}:d={SCENE_S}",
]

# Eventos de legenda no tempo do conteudo: (inicio, fim, texto).
SUB_EVENTS = [
    (1.0, 4.0, "Cena 1: abertura"),
    (7.5, 10.5, "Cena 2: caf\u00e9 com a\u00e7\u00facar"),
    (13.0, 16.0, "Cena 3: n\u00famero tr\u00eas"),
    (19.0, 23.0, "Cena 4: dentro do corte"),
    (26.0, 29.0, "Cena 5: continua\u00e7\u00e3o"),
    (32.0, 35.5, "Cena 6: meio"),
    (38.0, 41.0, "Cena 7: quase fim"),
    (43.0, 47.0, "Cena 8: fim"),
]

HIDDEN_FONT = bytes(range(256)) * 8  # anexo binario com conteudo conhecido


def ts(seconds: float) -> str:
    ms = round(seconds * 1000)
    h, rest = divmod(ms, 3_600_000)
    m, rest = divmod(rest, 60_000)
    s, ms = divmod(rest, 1000)
    return f"{h:02d}:{m:02d}:{s:02d},{ms:03d}"


def ffmpeg(args: list[str]) -> None:
    exe = str(ffmpeg_dir() / "ffmpeg.exe")
    result = run([exe, "-hide_banner", "-loglevel", "error", "-y", "-nostdin", *args], env=tool_env(False))
    if result.returncode != 0:
        sys.exit("ffmpeg falhou:\n" + " ".join(args) + "\n" + result.stderr.decode("utf-8", "replace"))


def content_video_filter() -> str:
    parts = []
    for i, source in enumerate(SCENE_SOURCES):
        parts.append(f"{source},trim=duration={SCENE_S},setpts=PTS-STARTPTS,format=yuv420p[s{i}]")
    inputs = "".join(f"[s{i}]" for i in range(SCENES))
    parts.append(f"{inputs}concat=n={SCENES}:v=1:a=0[v]")
    return ";".join(parts)


def write_srt(path: Path, mapper) -> None:
    lines = []
    index = 1
    for start, end, text in SUB_EVENTS:
        mapped = mapper(start, end)
        if mapped is None:
            continue
        lines += [str(index), f"{ts(mapped[0])} --> {ts(mapped[1])}", text, ""]
        index += 1
    path.write_text("\n".join(lines), encoding="utf-8")


def build_content(directory: Path) -> Path:
    """Video bruto sem audio, reutilizado por todas as variantes."""
    out = directory / "content_video.mkv"
    graph = content_video_filter()
    ffmpeg(["-filter_complex", graph, "-map", "[v]", "-r", str(FPS), "-c:v", "libx264", "-preset", "ultrafast",
            "-crf", "16", "-pix_fmt", "yuv420p", "-threads", "1", "-fflags", "+bitexact",
            "-flags:v", "+bitexact", str(out)])
    return out


def tone(frequency: int, duration: float) -> str:
    """1 s de silencio, tom, 1 s de silencio, para o detector de limites de audio."""
    return (f"sine=frequency={frequency}:sample_rate=48000:duration={duration - 2},"
            f"adelay=1000|1000,apad=whole_dur={duration},aformat=channel_layouts=stereo")


def build_reference(directory: Path, content: Path, name: str = "ref", attach: bool = True) -> Path:
    out = directory / f"{name}.mkv"
    chapters = directory / "ref_chapters.ffmeta"
    chapters.write_text(
        ";FFMETADATA1\n"
        + "".join(
            f"[CHAPTER]\nTIMEBASE=1/1000\nSTART={i * 12000}\nEND={(i + 1) * 12000 - 1}\ntitle=Capitulo {i + 1}\n"
            for i in range(4)),
        encoding="utf-8")
    font = directory / "attachment.ttf"
    font.write_bytes(HIDDEN_FONT)
    attachment_args = ["-attach", str(font), "-metadata:s:t:0", "mimetype=application/x-truetype-font",
                       "-metadata:s:t:0", "filename=attachment.ttf"] if attach else []
    ffmpeg(["-i", str(content), "-f", "lavfi", "-i", tone(TONE_REF, TOTAL_S), "-i", str(chapters),
            "-map", "0:v", "-map", "1:a", "-map_metadata", "2", "-map_chapters", "2",
            *attachment_args,
            "-c:v", "copy", "-c:a", "aac", "-b:a", "128k", "-ar", "48000",
            "-metadata:s:a:0", "language=eng", "-metadata:s:a:0", "title=Original English",
            "-metadata:s:v:0", "title=Reference Video", "-fflags", "+bitexact", "-flags:a", "+bitexact",
            "-t", str(TOTAL_S), str(out)])
    return out


def build_foreign(directory: Path, content: Path, name: str, offset: float, speed: float,
                  cut: tuple[float, float] | None, extra_audio: bool, with_ass: bool) -> Path:
    """Variante estrangeira com verdade de terreno conhecida."""
    out = directory / f"{name}.mkv"
    segments = [(0.0, TOTAL_S)] if cut is None else [(0.0, cut[0]), (cut[1], float(TOTAL_S))]
    removed = 0.0 if cut is None else cut[1] - cut[0]

    def mapper(start: float, end: float):
        """Tempo do conteudo -> tempo da variante; None se cair dentro do corte."""
        if cut is not None:
            if start >= cut[0] and end <= cut[1]:
                return None
            if start >= cut[1]:
                start, end = start - removed, end - removed
        return offset + start * speed, offset + end * speed

    srt = directory / f"{name}.srt"
    write_srt(srt, mapper)

    def audio_chain(frequency: int, label: str) -> list[str]:
        pieces, labels = [], []
        for i, (a, b) in enumerate(segments):
            pieces.append(f"[{label}_s{i}]atrim={a}:{b},asetpts=PTS-STARTPTS[{label}_p{i}]")
            labels.append(f"[{label}_p{i}]")
        splits = "".join(f"[{label}_s{i}]" for i in range(len(segments)))
        chain = [f"{tone(frequency, TOTAL_S)},asplit={len(segments)}{splits}"] + pieces
        chain.append(f"{''.join(labels)}concat=n={len(segments)}:v=0:a=1[{label}_c]")
        stage = f"{label}_c"
        if speed != 1.0:
            chain.append(f"[{stage}]atempo={1 / speed:.8f}[{label}_t]")
            stage = f"{label}_t"
        if offset > 0:
            chain.append(f"[{stage}]adelay={round(offset * 1000)}|{round(offset * 1000)}[{label}_o]")
            stage = f"{label}_o"
        chain.append(f"[{stage}]anull[{label}]")
        return chain

    video_parts, vlabels = [], []
    for i, (a, b) in enumerate(segments):
        video_parts.append(f"[0:v]trim={a}:{b},setpts=PTS-STARTPTS[v{i}]")
        vlabels.append(f"[v{i}]")
    video_parts.append(f"{''.join(vlabels)}concat=n={len(segments)}:v=1:a=0[vc]")
    stage = "vc"
    if speed != 1.0:
        video_parts.append(f"[{stage}]setpts=PTS*{speed}[vs]")
        stage = "vs"
    if offset > 0:
        video_parts.append(f"[{stage}]tpad=start_duration={offset}:color=black[vo]")
        stage = "vo"
    video_parts.append(f"[{stage}]fps={FPS}[vout]")

    graph = ";".join(video_parts + audio_chain(TONE_POR, "a1") + (audio_chain(TONE_SPA, "a2") if extra_audio else []))
    args = ["-i", str(content), "-i", str(srt), "-filter_complex", graph,
            "-map", "[vout]", "-map", "[a1]"]
    if extra_audio:
        args += ["-map", "[a2]"]
    args += ["-map", "1:s"]
    if with_ass:
        args += ["-map", "1:s"]
    args += ["-c:v", "libx264", "-preset", "ultrafast", "-crf", "16", "-pix_fmt", "yuv420p", "-threads", "1",
             "-c:a", "ac3", "-b:a", "192k", "-ar", "48000",
             "-metadata:s:a:0", "language=por", "-metadata:s:a:0", "title=Dublagem PT",
             "-fflags", "+bitexact", "-flags:v", "+bitexact", "-flags:a", "+bitexact"]
    next_audio = 1
    if extra_audio:
        args += ["-metadata:s:a:1", "language=spa", "-metadata:s:a:1", "title=Doblaje ES"]
        next_audio = 2
    args += ["-c:s:0", "srt", "-metadata:s:s:0", "language=por", "-metadata:s:s:0", "title=Legenda SRT"]
    if with_ass:
        args += ["-c:s:1", "ass", "-metadata:s:s:1", "language=por", "-metadata:s:s:1", "title=Legenda ASS"]
    args += [str(out)]
    ffmpeg(args)
    del next_audio
    return out


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true", help="falha se os hashes diferirem do lock")
    args = parser.parse_args()

    FIXTURES.mkdir(parents=True, exist_ok=True)
    work = FIXTURES / "_work"
    work.mkdir(exist_ok=True)
    content = build_content(work)
    outputs = {
        "ref.mkv": build_reference(FIXTURES, content),
        "ref_plain.mkv": build_reference(FIXTURES, content, name="ref_plain", attach=False),
        "foreign_offset.mkv": build_foreign(FIXTURES, content, "foreign_offset", 2.0, 1.0, None, True, True),
        "foreign_drift.mkv": build_foreign(FIXTURES, content, "foreign_drift", 1.5, 1.01, None, False, False),
        "foreign_cut.mkv": build_foreign(FIXTURES, content, "foreign_cut", 1.0, 1.0, (18.0, 24.0), False, False),
    }
    shutil.rmtree(work, ignore_errors=True)

    # Pasta com caminho Unicode e espacos, para os casos de caminho.
    unicode_dir = FIXTURES / "v\u00eddeos \u00f1and\u00fa"
    unicode_dir.mkdir(exist_ok=True)
    shutil.copyfile(outputs["ref.mkv"], unicode_dir / "refer\u00eancia.mkv")
    shutil.copyfile(outputs["foreign_offset.mkv"], unicode_dir / "dublagem \u00e1udio.mkv")

    lock = {}
    for name, path in sorted(outputs.items()):
        info = ffprobe_json(path)
        lock[name] = {
            "sha256": sha256(path),
            "bytes": path.stat().st_size,
            "duration": info["format"]["duration"],
            "streams": [(s["codec_type"], s["codec_name"]) for s in info["streams"]],
            "chapters": len(info.get("chapters", [])),
        }
    for name, entry in lock.items():
        print(f"{name}: {entry['bytes']} bytes, {entry['duration']} s, sha256 {entry['sha256'][:16]}")

    if args.check:
        expected = __import__("json").loads(LOCK.read_text(encoding="utf-8"))
        diff = [n for n in lock if expected.get(n, {}).get("sha256") != lock[n]["sha256"]]
        if diff:
            print("Fixtures divergentes do lock:", ", ".join(diff))
            return 1
        print("Fixtures reproduzem o lock.")
        return 0
    write_json(LOCK, lock)
    print(f"Lock escrito em {LOCK}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
