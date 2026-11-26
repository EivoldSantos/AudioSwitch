"""Paridade do matching visual nativo contra o AVSync Python (fase 2, camada visual).

1. Quadros: para cada video das fixtures, extrai as cenas com a funcao do oraculo
   (`extract_frames_ffmpeg`, PNG em disco) e compara com `audioswitch-cli scene-frames`:
   quantidade, tempos, CRC-32 do cinza 640x360 (o que entra no matchTemplate), pHash
   (`imagehash.phash`) e tamanho do PNG.
2. Ancoras: para cada caso do baseline com `cache_anchors`, roda `audioswitch-cli find-anchors`
   com os mesmos argumentos e exige as mesmas ancoras (nomes de quadro e tempos).

Referencia: o oraculo roda com `-cpuflags 0`. O swscale com SIMD (build gyan, usado nos goldens) arredonda
RGB de forma diferente do caminho em C; o nativo e deterministico e reproduz o caminho em C bit a bit.
As ancoras gravadas nos goldens (com SIMD) podem divergir em detalhe, mas a decisao final (CSV) deve coincidir.

Variaveis: as mesmas do harness (AVSYNC_PY, FFMPEG_BIN_DIR) e AUDIOSWITCH_CLI (executavel nativo).
Uso: python visual_parity.py [--frames-only|--anchors-only|--uniform-only|--grabs-only] [--cases a,b] [--extra-video ARQUIVO]
"""
from __future__ import annotations

import json
import logging
import os
import shutil
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

import cv2
import imagehash
from PIL import Image

from capture_audio_bounds import load_oracle
from cases import CASES
from common import FIXTURES, GOLDEN, ffmpeg_dir
from temporal_parity import build_request, call, cli_path, flag, stream_indices

# O tamanho do PNG so desempata quadros parecidos. O oraculo usa zlib-ng de uma revisao posterior a 2.3.3 (a unica
# publicada), entao os bytes podem diferir um pouco; o desvio relativo precisa ficar pequeno.
MAX_PNG_SIZE_DRIFT = 0.10
FRAME_VIDEOS = ("ref.mkv", "foreign_offset.mkv", "foreign_drift.mkv", "foreign_cut.mkv")
GRAB_TIMES = (1.0, 6.0, 12.0, 24.0, 36.0)


def phash_bits(value: imagehash.ImageHash) -> int:
    return sum(1 << i for i, bit in enumerate(value.hash.flatten()) if bit)


def same_uniform(left: list, right: list) -> bool:
    """Nomes iguais; tempos com 1 ns de folga (aritmetica IEEE de Python vs C++)."""
    if len(left) != len(right):
        return False
    for a, b in zip(left, right):
        if a[0] != b[0] or a[1] != b[1]:
            return False
        if abs(a[2] - b[2]) > 1e-9 or abs(a[3] - b[3]) > 1e-9:
            return False
    return True


def patch_extract_cpuflags(oracle) -> None:
    """O oraculo nao passa -cpuflags; o nativo e o caminho C do swscale."""
    def extract_single_frame(video_path, timestamp_s, output_path, ar_tuple=None):
        vf_str = (
            f"scale={oracle.UNIFORM_TARGET_WIDTH}:{oracle.UNIFORM_TARGET_HEIGHT}:force_original_aspect_ratio=decrease,"
            f"pad={oracle.UNIFORM_TARGET_WIDTH}:{oracle.UNIFORM_TARGET_HEIGHT}:(ow-iw)/2:(oh-ih)/2:black"
        )
        cmd = [
            oracle.FFMPEG_EXEC, "-hide_banner", "-loglevel", "error",
            "-cpuflags", "0",
            "-ss", f"{timestamp_s:.6f}",
            "-i", video_path,
            "-vframes", "1",
            "-vf", vf_str,
            "-q:v", "2",
            "-y", output_path,
        ]
        try:
            result = subprocess.run(cmd, capture_output=True, timeout=30)
            return result.returncode == 0 and os.path.exists(output_path)
        except Exception:
            return False
    oracle.extract_single_frame = extract_single_frame


def quick_audio(case, golden: dict) -> dict | None:
    data = json.loads((GOLDEN / "audio_bounds.json").read_text(encoding="utf-8"))
    files = (data.get("quick") or {}).get("files")
    if not files:
        return None
    ref_idx, foreign_idx = stream_indices(golden)
    if ref_idx is None or foreign_idx is None:
        return None
    db = str(int(float(flag(case.runs[0], "--db_threshold", -40.0))))
    ref = files[case.ref][str(ref_idx)][db]
    foreign = files[case.foreign][str(foreign_idx)][db]
    return {"refStart": ref["start"], "refEnd": ref["end"],
            "foreignStart": foreign["start"], "foreignEnd": foreign["end"]}


def check_frames(cli: Path, oracle, videos: list[Path], keep_aspect: bool) -> list[str]:
    problems: list[str] = []
    oracle.MATCH_KEEP_ASPECT = keep_aspect
    for video in videos:
        for threshold in (0.25, 0.1):
            folder = Path(tempfile.mkdtemp(prefix="avsync_frames_"))
            try:
                ok, names, times = oracle.extract_frames_ffmpeg(str(video), str(folder), threshold)
                native = call(cli, "scene-frames", "-", stdin=json.dumps(
                    {"path": str(video), "threshold": threshold, "keepAspect": keep_aspect, "withDetail": True}))
                label = f"{video.name} t={threshold}{' keep_aspect' if keep_aspect else ''}"
                if not ok or not native.get("ok"):
                    problems.append(f"{label}: falha (oraculo ok={ok}, nativo={native.get('error')})")
                    continue
                frames = native["frames"]
                if len(frames) != len(names):
                    problems.append(f"{label}: quantidade de quadros {len(names)} (legado) != {len(frames)} (nativo)")
                    continue
                bad = {"time": 0, "gray": 0, "hash": 0}
                size_drift: list[float] = []
                for name, time_s, frame in zip(names, times, frames):
                    path = folder / name
                    gray = oracle.resize_for_match(cv2.imread(str(path), cv2.IMREAD_GRAYSCALE))
                    if frame["time"] != time_s:
                        bad["time"] += 1
                    if frame["width"] != gray.shape[1] or frame["height"] != gray.shape[0] or \
                            frame["matchCrc32"] != f"{zlib.crc32(gray.tobytes()):08x}":
                        bad["gray"] += 1
                    with Image.open(path) as image:
                        expected_hash = phash_bits(imagehash.phash(image))
                    if frame["hash"] != f"{expected_hash:016x}":
                        bad["hash"] += 1
                    size_drift.append(abs(frame["pngSize"] - path.stat().st_size) / path.stat().st_size)
                bad = {k: v for k, v in bad.items() if v}
                exact = sum(1 for d in size_drift if d == 0)
                print(f"quadros {label}: {len(frames)} cena(s)" + (f", DIFERENCAS {bad}" if bad else ", tempos/cinza/pHash identicos")
                      + f"; PNG igual em {exact}/{len(frames)}, desvio maximo {max(size_drift):.1%}")
                if bad:
                    problems.append(f"{label}: diferencas por campo {bad}")
                if max(size_drift) > MAX_PNG_SIZE_DRIFT:
                    problems.append(f"{label}: tamanho de PNG desvia {max(size_drift):.1%} (limite {MAX_PNG_SIZE_DRIFT:.0%})")
            finally:
                shutil.rmtree(folder, ignore_errors=True)
    return problems


def anchor_request(case, args: list[str]) -> dict:
    return {
        "ref": str(FIXTURES / case.ref), "foreign": str(FIXTURES / case.foreign),
        "sceneThreshold": float(flag(args, "--scene_threshold", 0.25)),
        "matchThreshold": float(flag(args, "--match_threshold", 0.7)),
        "similarityThreshold": int(flag(args, "--similarity_threshold", 4)),
        "precise": "--use_precise_sync" in args,
        "keepAspect": "--match_keep_aspect" in args,
    }


def legacy_anchors(oracle, request: dict) -> list[list]:
    """Executa o estagio visual do oraculo (com `-cpuflags 0`, ver o cabecalho) para a mesma configuracao."""
    oracle.MATCH_KEEP_ASPECT = request["keepAspect"]
    stage = oracle.run_precise_image_pairing_stage if request["precise"] else oracle.run_image_pairing_stage
    folder = tempfile.mkdtemp(prefix="avsync_stage_")
    try:
        result = stage(request["ref"], request["foreign"], folder, request["sceneThreshold"],
                       request["matchThreshold"], request["similarityThreshold"])
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    return [list(item) for item in (result or [])]


def check_anchors(cli: Path, oracle, only: set[str] | None) -> list[str]:
    problems: list[str] = []
    live: dict[str, list[list]] = {}
    checked = csv_checked = 0
    simd_drift: list[str] = []
    for case in CASES:
        if only and case.id not in only:
            continue
        path = GOLDEN / "cases" / f"{case.id}.json"
        if not path.is_file():
            continue
        golden = json.loads(path.read_text(encoding="utf-8"))
        if "cache_anchors" not in golden or case.group == "uniform":
            continue
        args = case.runs[0]
        if "--force_sync_only" in args:
            continue
        request = anchor_request(case, args)
        native = call(cli, "find-anchors", "-", stdin=json.dumps(request))
        if not native.get("ok"):
            problems.append(f"{case.id}: nativo falhou: {native.get('error')}")
            continue
        actual = [[a["refFrame"], a["foreignFrame"], a["ref"], a["foreign"]] for a in native["anchors"]]

        # 1) Ancoras identicas as do oraculo com swscale deterministico (mesma configuracao, uma vez).
        key = json.dumps(request, sort_keys=True)
        if key not in live:
            live[key] = legacy_anchors(oracle, request)
        checked += 1
        if actual != live[key]:
            problems.append(f"{case.id}: ancoras diferem do oraculo deterministico "
                            f"(legado {len(live[key])}, nativo {len(actual)})")
            for left, right in zip(live[key], actual):
                if left != right:
                    problems.append(f"    legado {left}\n    nativo {right}")
                    break

        # 2) Decisao final: o CSV de segmentos do baseline (gerado com SIMD) precisa sair igual.
        run = golden["runs"][-1]
        if run.get("segments_csv"):
            patched = json.loads(json.dumps(golden))
            patched["cache_anchors"]["visual_anchors_details"] = actual
            body = build_request(case, patched, oracle)
            if body is not None:
                segments = call(cli, "segments", "-", stdin=json.dumps(body))
                csv_checked += 1
                if segments.get("csv") != run["segments_csv"]:
                    problems.append(f"{case.id}: CSV de segmentos difere do baseline apos o matching nativo")
        if actual != [list(item) for item in golden["cache_anchors"]["visual_anchors_details"]]:
            simd_drift.append(f"{case.id} ({len(golden['cache_anchors']['visual_anchors_details'])} -> {len(actual)})")
    print(f"ancoras: {checked} caso(s) identicos ao oraculo deterministico, {csv_checked} CSV(s) iguais ao baseline")
    if simd_drift:
        print(f"ancoras do baseline (swscale com SIMD) que diferem em detalhe: {len(simd_drift)} caso(s), ex. {simd_drift[0]}")
    return problems


def check_grabs(cli: Path, oracle, videos: list[Path]) -> list[str]:
    problems: list[str] = []
    patch_extract_cpuflags(oracle)
    checked = 0
    for video in videos:
        for time_s in GRAB_TIMES:
            folder = Path(tempfile.mkdtemp(prefix="avsync_grab_"))
            try:
                path = folder / "frame.png"
                ok = oracle.extract_single_frame(str(video), time_s, str(path), None)
                native = call(cli, "grab-frame", "-", stdin=json.dumps({"path": str(video), "time": time_s}))
                label = f"grab {video.name} t={time_s}"
                if not ok or not native.get("ok"):
                    problems.append(f"{label}: falha (oraculo ok={ok}, nativo={native.get('error')})")
                    continue
                gray = cv2.imread(str(path), cv2.IMREAD_GRAYSCALE)
                if gray is None:
                    problems.append(f"{label}: oraculo nao leu o PNG")
                    continue
                crc = f"{zlib.crc32(gray.tobytes()):08x}"
                checked += 1
                if native["width"] != gray.shape[1] or native["height"] != gray.shape[0] or native["matchCrc32"] != crc:
                    problems.append(f"{label}: cinza {native['width']}x{native['height']} {native['matchCrc32']} != "
                                    f"{gray.shape[1]}x{gray.shape[0]} {crc}")
            finally:
                shutil.rmtree(folder, ignore_errors=True)
    print(f"grabs: {checked} quadro(s) scale+pad identicos ao oraculo com -cpuflags 0")
    return problems


def check_uniform(cli: Path, oracle, only: set[str] | None) -> list[str]:
    problems: list[str] = []
    patch_extract_cpuflags(oracle)
    live: dict[str, list[list]] = {}
    checked = csv_checked = 0
    simd_drift: list[str] = []
    for case in CASES:
        if case.group != "uniform":
            continue
        if only and case.id not in only:
            continue
        path = GOLDEN / "cases" / f"{case.id}.json"
        if not path.is_file():
            continue
        golden = json.loads(path.read_text(encoding="utf-8"))
        args = case.runs[0]
        audio = quick_audio(case, golden)
        if audio is None:
            problems.append(f"{case.id}: sem limites de audio 8 kHz (rode capture_audio_bounds.py)")
            continue
        scene = anchor_request(case, args)
        key = json.dumps(scene, sort_keys=True)
        if key not in live:
            live[key] = legacy_anchors(oracle, scene)
        visual = live[key]
        interval = float(flag(args, "--uniform_sample_interval", 0))
        body = {
            "ref": scene["ref"], "foreign": scene["foreign"], "interval": interval, "audio": audio,
            "anchors": [{"ref": item[2], "foreign": item[3]} for item in visual],
            "matchThreshold": float(flag(args, "--uniform_match_threshold", 0.7)),
            "cropCenter": float(flag(args, "--uniform_crop_center", 0.7)),
            "minVariance": float(flag(args, "--uniform_min_variance", 150.0)),
            "minLaplacian": float(flag(args, "--uniform_min_blur", 40.0)),
            "minEdgePixels": float(flag(args, "--uniform_min_edges", 300)),
        }
        folder = tempfile.mkdtemp(prefix="avsync_uniform_")
        try:
            legacy = oracle.run_uniform_sampling_stage(
                scene["ref"], scene["foreign"], visual, folder,
                audio["refStart"], audio["refEnd"], audio["foreignStart"], audio["foreignEnd"],
                interval, body["matchThreshold"], body["cropCenter"], None, None,
                body["minVariance"], body["minLaplacian"], int(body["minEdgePixels"]))
        finally:
            shutil.rmtree(folder, ignore_errors=True)
        native = call(cli, "uniform-samples", "-", stdin=json.dumps(body))
        if not native.get("ok"):
            problems.append(f"{case.id}: nativo falhou: {native.get('error')}")
            continue
        actual = [[a["refFrame"], a["foreignFrame"], a["ref"], a["foreign"]] for a in native["anchors"]]
        expected = [list(item) for item in (legacy or [])]
        checked += 1
        if not same_uniform(expected, actual):
            problems.append(f"{case.id}: ancoras uniformes diferem (legado {len(expected)}, nativo {len(actual)})")
            for left, right in zip(expected, actual):
                if left[:2] != right[:2] or abs(left[2] - right[2]) > 1e-9 or abs(left[3] - right[3]) > 1e-9:
                    problems.append(f"    legado {left}\n    nativo {right}")
                    break
            if len(expected) != len(actual):
                problems.append(f"    nomes legado {[x[0] for x in expected]}\n    nomes nativo {[x[0] for x in actual]}")

        merged = sorted(visual + actual, key=lambda item: item[2])
        run = golden["runs"][-1]
        if run.get("segments_csv"):
            patched = json.loads(json.dumps(golden))
            patched["cache_anchors"]["visual_anchors_details"] = merged
            request = build_request(case, patched, oracle)
            if request is not None:
                segments = call(cli, "segments", "-", stdin=json.dumps(request))
                csv_checked += 1
                if segments.get("csv") != run["segments_csv"]:
                    problems.append(f"{case.id}: CSV de segmentos difere do baseline apos a amostragem nativa")
                    simd_drift.append(case.id)
        print(f"uniforme {case.id}: {len(actual)} ancora(s) nativa(s), {len(expected)} do oraculo")
    print(f"uniforme: {checked} caso(s) identicos ao oraculo deterministico, {csv_checked} CSV(s) iguais ao baseline")
    if simd_drift:
        print(f"CSV do baseline diverge em: {', '.join(simd_drift)}")
    return problems


def main() -> int:
    args = sys.argv[1:]
    only = set(args[args.index("--cases") + 1].split(",")) if "--cases" in args else None
    cli = cli_path()
    oracle = load_oracle()
    oracle.logger.handlers = []
    oracle.logger.propagate = False
    logging.disable(logging.CRITICAL)
    oracle.FFMPEG_EXEC = str(ffmpeg_dir() / "ffmpeg.exe")
    oracle.FFPROBE_EXEC = str(ffmpeg_dir() / "ffprobe.exe")
    # swscale com SIMD arredonda de forma diferente por CPU; `-cpuflags 0` fixa o caminho em C, que o nativo reproduz.
    oracle.vfr_output_args = lambda: ["-cpuflags", "0", "-fps_mode", "vfr"]
    problems: list[str] = []
    grabs_only = "--grabs-only" in args
    uniform_only = "--uniform-only" in args
    skip_frames = "--anchors-only" in args or grabs_only or uniform_only
    skip_anchors = "--frames-only" in args or grabs_only or uniform_only
    skip_grabs = "--frames-only" in args or "--anchors-only" in args or uniform_only
    skip_uniform = "--frames-only" in args or "--anchors-only" in args or grabs_only
    videos = [FIXTURES / name for name in FRAME_VIDEOS]
    if "--extra-video" in args:
        videos = [Path(args[args.index("--extra-video") + 1])]
    if not skip_frames:
        problems += check_frames(cli, oracle, videos, keep_aspect=False)
        problems += check_frames(cli, oracle, videos[:1], keep_aspect=True)
        if "--extra-video" not in args:
            with tempfile.TemporaryDirectory(prefix="avsync_10bit_") as tmp:
                deep = Path(tmp) / "ref_10bit.mkv"
                made = subprocess.run([str(ffmpeg_dir() / "ffmpeg.exe"), "-y", "-loglevel", "error", "-i", str(FIXTURES / "ref.mkv"),
                                       "-an", "-sn", "-c:v", "libx265", "-pix_fmt", "yuv420p10le", "-crf", "18",
                                       "-x265-params", "log-level=error", str(deep)], capture_output=True, text=True)
                if made.returncode != 0:
                    problems.append(f"10 bits: nao foi possivel gerar o video ({made.stderr.strip()[:200]})")
                else:
                    problems += check_frames(cli, oracle, [deep], keep_aspect=False)
    if not skip_anchors:
        problems += check_anchors(cli, oracle, only)
    if not skip_grabs:
        problems += check_grabs(cli, oracle, videos[:2] if "--extra-video" not in args else videos)
    if not skip_uniform:
        problems += check_uniform(cli, oracle, only)
    if problems:
        print("\nPROBLEMAS:")
        print("\n".join(problems))
        return 1
    print("\nparidade visual: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
