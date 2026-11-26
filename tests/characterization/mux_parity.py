"""Paridade da fase 4 (saida): mux in-process, inventario, commit e extracao.

Compara quantidade/ordem de faixas, idiomas, capitulos, anexos (hash) e o commit
atomico contra os goldens de mux. O nativo nao dispara mkvmerge.exe; usa libavformat.

Variaveis: as mesmas do harness e AUDIOSWITCH_CLI.
Uso: python mux_parity.py [--cases a,b]
"""
from __future__ import annotations

import json
import sys
import tempfile
from pathlib import Path

from common import FIXTURES, GOLDEN
from temporal_parity import call, cli_path

SRT = "1\n00:00:01,000 --> 00:00:02,000\nOi\n"


def load_golden(case_id: str) -> dict:
    return json.loads((GOLDEN / "cases" / f"{case_id}.json").read_text(encoding="utf-8"))


def stream_view(stream: dict) -> dict:
    return {
        "type": stream.get("type"),
        "codec": stream.get("codec"),
        "language": stream.get("language"),
        "filename": stream.get("filename"),
        "mimetype": stream.get("mimetype"),
        "sha256": stream.get("sha256"),
        "title": stream.get("title"),
        "default": bool(stream.get("default")),
        "forced": bool(stream.get("forced")),
    }


def chapters_view(chapters: list) -> list:
    out = []
    for item in chapters:
        out.append({"title": item.get("title"), "start": round(float(item.get("start") or 0), 3),
                    "end": round(float(item.get("end") or 0), 3)})
    return out


def compare_inventory(native: dict, golden: dict, ignore_new_titles: bool = True) -> list[str]:
    problems = []
    g_streams = golden.get("streams") or []
    n_streams = native.get("streams") or []
    if len(n_streams) != len(g_streams):
        problems.append(f"streams {len(n_streams)} != {len(g_streams)}")
        return problems
    for i, (got, expected) in enumerate(zip(n_streams, g_streams)):
        a, b = stream_view(got), stream_view(expected)
        if ignore_new_titles and b.get("type") in ("audio", "subtitle") and i >= 2:
            a["title"] = b["title"]
        for key in ("type", "codec", "language", "filename", "mimetype", "sha256"):
            if a.get(key) != b.get(key) and not (a.get(key) in (None, "") and b.get(key) in (None, "")):
                problems.append(f"stream {i} {key}: {a.get(key)!r} != {b.get(key)!r}")
    g_chapters = chapters_view(golden.get("chapters") or [])
    n_chapters = chapters_view(native.get("chapters") or [])
    if n_chapters != g_chapters:
        problems.append(f"capitulos {n_chapters} != {g_chapters}")
    return problems


def extract_wav(cli: Path, media: Path, dest: Path) -> dict:
    return call(cli, "extract-audio", "-", stdin=json.dumps({"path": str(media), "output": str(dest)}))


def write_srt(path: Path) -> None:
    path.write_text(SRT, encoding="utf-8")


def mux(cli: Path, request: dict) -> dict:
    return call(cli, "mux", "-", stdin=json.dumps(request))


def check_matroska(cli: Path, tmp: Path) -> list[str]:
    problems = []
    ref = FIXTURES / "ref.mkv"
    foreign = FIXTURES / "foreign_offset.mkv"
    if not ref.is_file() or not foreign.is_file():
        return ["fixtures ausentes (rode make_fixtures.py)"]
    wav = tmp / "foreign.wav"
    srt = tmp / "por.srt"
    extracted = extract_wav(cli, foreign, wav)
    if not extracted.get("ok"):
        return [f"extract-audio falhou: {extracted}"]
    write_srt(srt)
    out = tmp / "out.mkv"
    result = mux(cli, {
        "reference": str(ref), "output": str(out), "overwrite": True, "verifyReentrancy": True,
        "codec": "aac", "audio": [{"path": str(wav), "language": "por"}],
        "subtitles": [{"path": str(srt), "language": "por"}],
    })
    if not result.get("ok"):
        return [f"mux mkv falhou: {result}"]
    if "reentrancy_ok" not in result.get("preservation", []):
        problems.append("reentrancy nao confirmada no mesmo processo")
    golden = load_golden("sync_offset")["output_inventory"]
    inventory = result.get("inventory") or {}
    # O golden tem SRT e ASS; este recorte injeta so um SRT. Confere prefixo copiado da ref + faixa nova.
    g_streams = golden["streams"]
    n_streams = inventory.get("streams") or []
    if len(n_streams) < 4:
        problems.append(f"esperava >=4 streams, veio {len(n_streams)}")
        return problems
    copied = [(s.get("type"), s.get("codec"), s.get("language")) for s in n_streams[:2]]
    expected_copied = [(s.get("type"), s.get("codec"), s.get("language")) for s in g_streams[:2]]
    if copied != expected_copied:
        problems.append(f"prefixo copiado {copied} != {expected_copied}")
    added_audio = n_streams[2]
    if added_audio.get("type") != "audio" or added_audio.get("codec") != "aac" or added_audio.get("language") != "por":
        problems.append(f"faixa injetada: {added_audio}")
    attachment = next((s for s in n_streams if s.get("type") == "attachment"), None)
    g_attach = next((s for s in g_streams if s.get("type") == "attachment"), None)
    if not attachment or not g_attach:
        problems.append("anexo ausente na saida")
    else:
        for key in ("filename", "mimetype", "sha256"):
            if attachment.get(key) != g_attach.get(key):
                problems.append(f"anexo {key}: {attachment.get(key)!r} != {g_attach.get(key)!r}")
    n_chapters = chapters_view(inventory.get("chapters") or [])
    g_chapters = chapters_view(golden.get("chapters") or [])
    if n_chapters != g_chapters:
        problems.append(f"capitulos {n_chapters} != {g_chapters}")
    if inventory.get("chapterCount") != 4:
        problems.append(f"chapterCount {inventory.get('chapterCount')} != 4")
    if n_streams[0].get("title") != g_streams[0].get("title"):
        problems.append(f"titulo video {n_streams[0].get('title')!r} != {g_streams[0].get('title')!r}")
    cleaned = mux(cli, {
        "reference": str(ref), "output": str(tmp / "clean.mkv"), "overwrite": True, "codec": "copy",
        "cleanTrackNames": True, "audio": [{"path": str(wav), "language": "por"}],
    })
    if cleaned.get("ok"):
        titles = [s.get("title") for s in (cleaned.get("inventory") or {}).get("streams") or []]
        if any(t for t in titles if t):
            problems.append(f"cleanTrackNames deixou titulos: {titles}")
    else:
        problems.append(f"cleanTrackNames falhou: {cleaned}")
    return problems


def check_codecs_and_copy(cli: Path, tmp: Path) -> list[str]:
    problems = []
    ref = FIXTURES / "ref.mkv"
    wav = tmp / "copy.wav"
    extracted = extract_wav(cli, FIXTURES / "foreign_offset.mkv", wav)
    if not extracted.get("ok"):
        return [f"extract-audio falhou: {extracted}"]
    for codec, expect in (("ac3", "ac3"), ("copy", "pcm_s16le")):
        out = tmp / f"out_{codec}.mkv"
        result = mux(cli, {
            "reference": str(ref), "output": str(out), "overwrite": True, "codec": codec,
            "audio": [{"path": str(wav), "language": "por"}],
        })
        if not result.get("ok"):
            problems.append(f"mux codec={codec} falhou: {result}")
            continue
        streams = result.get("inventory", {}).get("streams") or []
        injected = [s for s in streams if s.get("type") == "audio" and s.get("language") == "por"]
        if not injected or injected[-1].get("codec") != expect:
            problems.append(f"codec {codec}: veio {injected}")
    return problems


def check_mp4_rejects_subs(cli: Path, tmp: Path) -> list[str]:
    ref = FIXTURES / "ref.mkv"
    wav = tmp / "mp4.wav"
    srt = tmp / "mp4.srt"
    extracted = extract_wav(cli, FIXTURES / "foreign_offset.mkv", wav)
    if not extracted.get("ok"):
        return [f"extract-audio falhou: {extracted}"]
    write_srt(srt)
    result = mux(cli, {
        "reference": str(ref), "output": str(tmp / "out.mp4"), "overwrite": True,
        "audio": [{"path": str(wav), "language": "por"}],
        "subtitles": [{"path": str(srt), "language": "por"}],
    })
    if result.get("ok") or (result.get("error") or {}).get("code") != "incompatible_container":
        return [f"mp4+srt deveria falhar com incompatible_container: {result}"]
    return []


def check_fail_then_mux(cli: Path, tmp: Path) -> list[str]:
    wav = tmp / "retry.wav"
    extracted = extract_wav(cli, FIXTURES / "foreign_offset.mkv", wav)
    if not extracted.get("ok"):
        return [f"extract-audio falhou: {extracted}"]
    bad = mux(cli, {
        "reference": str(FIXTURES / "ref.mkv"), "output": str(tmp / "fail.mkv"), "overwrite": True,
        "audio": [{"path": str(tmp / "missing.wav"), "language": "por"}],
    })
    if bad.get("ok"):
        return [f"mux com wav ausente deveria falhar: {bad}"]
    good = mux(cli, {
        "reference": str(FIXTURES / "ref.mkv"), "output": str(tmp / "ok.mkv"), "overwrite": True,
        "audio": [{"path": str(wav), "language": "por"}],
    })
    if not good.get("ok"):
        return [f"mux depois da falha nao recuperou: {good}"]
    return []


def check_collision(cli: Path, tmp: Path) -> list[str]:
    dest = tmp / "exists.bin"
    staging = Path(str(dest) + ".as-tmp")
    dest.write_bytes(b"old")
    staging.write_bytes(b"new")
    denied = call(cli, "publish", "-", stdin=json.dumps({
        "staging": str(staging), "destination": str(dest), "overwrite": False,
    }))
    if denied.get("ok") or (denied.get("error") or {}).get("code") != "output_exists":
        return [f"colisao sem overwrite: {denied}"]
    if dest.read_bytes() != b"old":
        return ["destino foi alterado sem autorizacao"]
    allowed = call(cli, "publish", "-", stdin=json.dumps({
        "staging": str(staging), "destination": str(dest), "overwrite": True,
    }))
    if not allowed.get("ok") or dest.read_bytes() != b"new":
        return [f"replace autorizado falhou: {allowed}"]
    return []


def check_extract_synced(cli: Path, tmp: Path) -> list[str]:
    wav = tmp / "sync.wav"
    extracted = extract_wav(cli, FIXTURES / "foreign_offset.mkv", wav)
    if not extracted.get("ok"):
        return [f"extract-audio falhou: {extracted}"]
    out = tmp / "muxed.mkv"
    result = mux(cli, {
        "reference": str(FIXTURES / "ref.mkv"), "output": str(out), "overwrite": True,
        "audio": [{"path": str(wav), "language": "por"}],
    })
    if not result.get("ok"):
        return [f"mux para extract falhou: {result}"]
    extracted = call(cli, "extract-synced", "-", stdin=json.dumps({
        "output": str(out), "reference": str(FIXTURES / "ref.mkv"), "audioCount": 1,
    }))
    if not extracted.get("ok") or not extracted.get("files"):
        return [f"extract-synced falhou: {extracted}"]
    sidecar = Path(extracted["files"][0]["path"])
    if not sidecar.is_file():
        return [f"sidecar ausente: {sidecar}"]
    return []


def main() -> int:
    only = None
    if "--cases" in sys.argv:
        only = {item.strip() for item in sys.argv[sys.argv.index("--cases") + 1].split(",") if item.strip()}
    cli = cli_path()
    problems: list[str] = []
    with tempfile.TemporaryDirectory(prefix="as_mux_") as tmp:
        tmp_path = Path(tmp)
        checks = [
            ("matroska", check_matroska),
            ("codecs", check_codecs_and_copy),
            ("mp4", check_mp4_rejects_subs),
            ("retry", check_fail_then_mux),
            ("collision", check_collision),
            ("extract", check_extract_synced),
        ]
        for name, fn in checks:
            if only and name not in only:
                continue
            found = fn(cli, tmp_path)
            if found:
                problems.extend(f"{name}: {item}" for item in found)
            else:
                print(f"{name}: ok")
    if problems:
        print("FALHOU")
        for item in problems:
            print(" ", item)
        return 1
    print("mux: paridade ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
