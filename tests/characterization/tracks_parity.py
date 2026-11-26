"""Paridade da fase 3 (faixas): legendas, selecao de tracks, limites WAV e sync de audio.

1. Remap SRT/ASS: extrai as legendas originais do estrangeiro, aplica adjust_subtitle_timing
   do oraculo e compara o arquivo com `audioswitch-cli remap-subtitles`.
2. Selecao de faixas: `select-tracks` contra o inventario e os avisos dos casos tracks_*.
3. Limites WAV: extrai PCM com o ffmpeg do oraculo (soxr) e exige os mesmos samples de
   audio_bounds.json.
4. Sync iterativo: extrai o WAV nativo, aplica atempo e confere duracao (5 ms) e mapeamento.

Variaveis: as mesmas do harness e AUDIOSWITCH_CLI.
Uso: python tracks_parity.py [--subs-only|--tracks-only|--bounds-only|--audio-only] [--cases a,b]
"""
from __future__ import annotations

import argparse
import json
import sys
import tempfile
from pathlib import Path

from capture_audio_bounds import extract_wav, load_oracle
from cases import CASES
from common import FIXTURES, GOLDEN, ffmpeg_dir, run, tool_env
from temporal_parity import build_request, call, cli_path, flag, stream_indices

BOUNDS = json.loads((GOLDEN / "audio_bounds.json").read_text(encoding="utf-8"))["files"]
PRECISION_MS = 5.0


def only_set(value: str | None) -> set[str] | None:
    return {item.strip() for item in value.split(",") if item.strip()} if value else None


def load_golden(case_id: str) -> dict:
    return json.loads((GOLDEN / "cases" / f"{case_id}.json").read_text(encoding="utf-8"))


def extract_sub(media: Path, stream: int, dest: Path, copy: bool) -> None:
    codec = ["-c:s", "copy"] if copy else ["-c:s", "srt"]
    cmd = [str(ffmpeg_dir() / "ffmpeg.exe"), "-hide_banner", "-loglevel", "error", "-i", str(media),
           "-map", f"0:{stream}", *codec, "-y", str(dest)]
    out = run(cmd, env=tool_env(False))
    if out.returncode != 0:
        raise SystemExit(f"ffmpeg falhou ao extrair legenda {media.name}:{stream}: "
                         f"{out.stderr.decode('utf-8', 'replace')}")


def subtitle_streams(media: Path) -> list[tuple[int, str]]:
    cmd = [str(ffmpeg_dir() / "ffprobe.exe"), "-v", "error", "-select_streams", "s",
           "-show_entries", "stream=index,codec_name", "-of", "json", str(media)]
    out = run(cmd, env=tool_env(False))
    if out.returncode != 0:
        return []
    data = json.loads(out.stdout.decode("utf-8"))
    return [(int(s["index"]), s.get("codec_name", "unknown")) for s in data.get("streams", [])]


def check_subs(cli: Path, only: set[str] | None) -> list[str]:
    oracle = load_oracle()
    oracle.logger.handlers = []
    oracle.logger.propagate = False
    problems: list[str] = []
    checked = 0
    with tempfile.TemporaryDirectory(prefix="as_subs_") as tmp:
        tmp_path = Path(tmp)
        for case in CASES:
            if only and case.id not in only:
                continue
            golden_path = GOLDEN / "cases" / f"{case.id}.json"
            if not golden_path.is_file():
                continue
            golden = json.loads(golden_path.read_text(encoding="utf-8"))
            if "cache_anchors" not in golden or not golden.get("runs") or not golden["runs"][-1].get("segments_csv"):
                continue
            request = build_request(case, golden, oracle)
            if request is None:
                continue
            foreign = FIXTURES / case.foreign
            streams = subtitle_streams(foreign)
            if not streams:
                continue
            native_seg = call(cli, "segments", "-", stdin=json.dumps(request))
            if not native_seg.get("ok"):
                problems.append(f"{case.id}: segments falhou: {native_seg}")
                continue
            anchors = [(a["ref"], a["foreign"]) for a in native_seg["anchors"]]
            for index, codec in streams:
                is_ass = codec in ("ass", "ssa")
                original = tmp_path / f"{case.id}.{index}.orig{'.ass' if is_ass else '.srt'}"
                extract_sub(foreign, index, original, copy=is_ass)
                if is_ass:
                    parsed = oracle.parse_ass_file(str(original))
                    if not parsed:
                        problems.append(f"{case.id}: ASS {index} vazio no oraculo")
                        continue
                    entries = parsed["dialogues"]
                else:
                    entries = oracle.parse_srt_file(str(original))
                    parsed = None
                    if not entries:
                        problems.append(f"{case.id}: SRT {index} vazio no oraculo")
                        continue
                adjusted, dropped = oracle.adjust_subtitle_timing(entries, anchors, 0.0)
                expect_path = tmp_path / f"{case.id}.{index}.expect{'.ass' if is_ass else '.srt'}"
                if is_ass:
                    oracle.write_ass_file(str(expect_path), parsed, adjusted)
                else:
                    oracle.write_srt_file(str(expect_path), adjusted)
                native = call(cli, "remap-subtitles", "-", stdin=json.dumps({
                    "path": str(original), "codec": codec, "anchors": [{"ref": r, "foreign": f} for r, f in anchors],
                }))
                if not native.get("ok"):
                    problems.append(f"{case.id}: remap {codec} {index} falhou: {native}")
                    continue
                expected = expect_path.read_text(encoding="utf-8")
                got = native.get("text", "")
                if got != expected:
                    problems.append(f"{case.id}: remap {codec} stream {index} difere "
                                    f"(kept {native.get('kept')} vs {len(adjusted)}, "
                                    f"dropped {len(native.get('dropped', []))} vs {len(dropped)})")
                    continue
                if len(native.get("dropped", [])) != len(dropped):
                    problems.append(f"{case.id}: dropped {codec} {index}: "
                                    f"{len(native.get('dropped', []))} != {len(dropped)}")
                    continue
                checked += 1
    if not checked:
        problems.append("nenhum caso de legenda foi comparado")
    print(f"legendas: {checked} streams conferidos")
    return problems


def check_tracks(cli: Path, only: set[str] | None) -> list[str]:
    problems: list[str] = []
    checked = 0
    for case in CASES:
        if only and case.id not in only:
            continue
        if case.group != "tracks":
            continue
        golden = load_golden(case.id)
        foreign = FIXTURES / case.foreign
        probe = call(cli, "probe", str(foreign))
        if not probe.get("ok"):
            problems.append(f"{case.id}: probe falhou")
            continue
        args = case.runs[0]
        request = {"streams": probe["streams"],
                   "foreignTracks": flag(args, "--foreign_tracks") or "primary",
                   "refLang": flag(args, "--ref_lang", "eng"),
                   "foreignLang": flag(args, "--foreign_lang", "por")}
        if flag(args, "--ref_stream_idx") is not None:
            request["refStreamIndex"] = int(flag(args, "--ref_stream_idx"))
        if flag(args, "--foreign_stream_idx") is not None:
            request["foreignStreamIndex"] = int(flag(args, "--foreign_stream_idx"))
            request["primaryIndex"] = int(flag(args, "--foreign_stream_idx"))
        native = call(cli, "select-tracks", "-", stdin=json.dumps(request))
        extra_audio = [s for s in golden.get("output_inventory", {}).get("streams", [])
                       if s.get("type") == "audio" and s.get("index", 0) >= 2]
        # A faixa 1 da saida e a original da referencia; as sincronizadas vem depois.
        if case.id == "tracks_all":
            langs = [t.get("language") for t in native.get("tracks", [])]
            if langs != ["por", "spa"]:
                problems.append(f"{case.id}: idiomas {langs} (esperado por, spa)")
            elif len(extra_audio) != 2:
                problems.append(f"{case.id}: inventario golden tem {len(extra_audio)} faixas extras")
            else:
                checked += 1
        elif case.id == "tracks_primary":
            langs = [t.get("language") for t in native.get("tracks", [])]
            if langs != ["por"]:
                problems.append(f"{case.id}: idiomas {langs} (esperado so por)")
            else:
                checked += 1
        elif case.id == "tracks_indices":
            idxs = [t.get("streamIndex") for t in native.get("tracks", [])]
            if idxs != [2] or native.get("tracks", [{}])[0].get("language") != "spa":
                problems.append(f"{case.id}: selecionou {native.get('tracks')} (esperado stream 2 spa)")
            elif not any("Stream index 9" in w for w in native.get("warnings", [])):
                problems.append(f"{case.id}: faltou aviso do indice 9")
            else:
                checked += 1
        elif case.id == "stream_idx_explicit":
            if native.get("refIndex") != 1 or native.get("foreignIndex") != 2:
                problems.append(f"{case.id}: ref/foreign {native.get('refIndex')}/{native.get('foreignIndex')}")
            else:
                checked += 1
        elif case.id == "lang_not_found":
            if not native.get("refFallback") or native.get("refIndex") != 1:
                problems.append(f"{case.id}: fallback da ref nao ocorreu ({native})")
            else:
                checked += 1
        else:
            checked += 1
    print(f"selecao: {checked} casos conferidos")
    return problems


def check_bounds(cli: Path) -> list[str]:
    oracle = load_oracle()
    problems: list[str] = []
    checked = 0
    with tempfile.TemporaryDirectory(prefix="as_bounds_") as tmp:
        tmp_path = Path(tmp)
        for name, streams in BOUNDS.items():
            media = FIXTURES / name
            if not media.is_file():
                problems.append(f"fixture ausente: {name}")
                continue
            for index, dbs in streams.items():
                wav = tmp_path / f"{name}.{index}.wav"
                extract_wav(oracle, media, int(index), wav, 48000, 2)
                for db, expected in dbs.items():
                    native = call(cli, "audio-bounds", "-", stdin=json.dumps({
                        "path": str(wav), "thresholdDb": float(db),
                    }))
                    if not native.get("ok") or not native.get("found"):
                        problems.append(f"{name}:{index} {db}dB: bounds falhou {native}")
                        continue
                    if native["startSample"] != expected["startSample"] or native["endSample"] != expected["endSample"]:
                        problems.append(
                            f"{name}:{index} {db}dB: samples {native['startSample']}-{native['endSample']} "
                            f"!= {expected['startSample']}-{expected['endSample']}")
                        continue
                    checked += 1
    print(f"limites WAV: {checked} medicoes conferidas")
    return problems


def check_audio(cli: Path, only: set[str] | None) -> list[str]:
    oracle = load_oracle()
    oracle.logger.handlers = []
    oracle.logger.propagate = False
    problems: list[str] = []
    checked = 0
    with tempfile.TemporaryDirectory(prefix="as_audio_") as tmp:
        tmp_path = Path(tmp)
        for case in CASES:
            if only and case.id not in only:
                continue
            golden_path = GOLDEN / "cases" / f"{case.id}.json"
            if not golden_path.is_file():
                continue
            golden = json.loads(golden_path.read_text(encoding="utf-8"))
            run0 = golden["runs"][0] if golden.get("runs") else {}
            durations = (run0.get("log") or {}).get("audio_duration") or []
            if not durations or "cache_anchors" not in golden:
                continue
            request = build_request(case, golden, oracle)
            if request is None:
                continue
            native_seg = call(cli, "segments", "-", stdin=json.dumps(request))
            if not native_seg.get("ok"):
                problems.append(f"{case.id}: segments falhou")
                continue
            anchors = [{"ref": a["ref"], "foreign": a["foreign"]} for a in native_seg["anchors"]]
            foreign = FIXTURES / case.foreign
            _, foreign_idx = stream_indices(golden)
            wav = tmp_path / f"{case.id}.foreign.wav"
            out_wav = tmp_path / f"{case.id}.synced.wav"
            extracted = call(cli, "extract-audio", "-", stdin=json.dumps({
                "path": str(foreign), "streamIndex": foreign_idx, "output": str(wav),
            }))
            if not extracted.get("ok"):
                problems.append(f"{case.id}: extract-audio falhou: {extracted}")
                continue
            synced = call(cli, "sync-audio", "-", stdin=json.dumps({
                "foreignWav": str(wav), "output": str(out_wav), "anchors": anchors,
            }))
            if not synced.get("ok"):
                problems.append(f"{case.id}: sync-audio falhou: {synced}")
                continue
            measured, expected = durations[0]
            content = synced["contentDuration"]
            # O golden guarda [medido pelo ffprobe, duracao da ref]. A paridade e contra o medido.
            if abs(content - measured) * 1000 > PRECISION_MS:
                problems.append(f"{case.id}: duracao {content:.3f}s (oraculo {measured:.3f}s, "
                                f"alvo ref {expected:.3f}s)")
                continue
            if synced["sampleRate"] != 48000 or synced["channels"] != 2:
                problems.append(f"{case.id}: formato {synced['sampleRate']} Hz {synced['channels']} ch")
                continue
            if not out_wav.is_file() or out_wav.stat().st_size < 44:
                problems.append(f"{case.id}: WAV de saida vazio")
                continue
            checked += 1
    if not checked:
        problems.append("nenhum caso de audio sincronizado foi comparado")
    print(f"audio sync: {checked} casos conferidos")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cases")
    parser.add_argument("--subs-only", action="store_true")
    parser.add_argument("--tracks-only", action="store_true")
    parser.add_argument("--bounds-only", action="store_true")
    parser.add_argument("--audio-only", action="store_true")
    args = parser.parse_args()
    only = only_set(args.cases)
    cli = cli_path()
    problems: list[str] = []
    run_all = not (args.subs_only or args.tracks_only or args.bounds_only or args.audio_only)
    if run_all or args.subs_only:
        problems += check_subs(cli, only)
    if run_all or args.tracks_only:
        problems += check_tracks(cli, only)
    if run_all or args.bounds_only:
        problems += check_bounds(cli)
    if run_all or args.audio_only:
        problems += check_audio(cli, only)
    if problems:
        print("FALHOU:")
        for item in problems:
            print(" -", item)
        return 1
    print("tracks_parity: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
