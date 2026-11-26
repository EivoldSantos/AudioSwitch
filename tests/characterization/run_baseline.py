"""Executa o AVSync Python como oraculo e grava/compara snapshots normalizados.

  python run_baseline.py --list
  python run_baseline.py --record [--cases a,b]   grava tests/golden/cases/<id>.json
  python run_baseline.py --check  [--cases a,b]   reexecuta e compara com o golden
  python run_baseline.py --reproducible           executa duas vezes e lista campos instaveis
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import pickle
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from cases import BY_ID, CASES, Case
from common import FIXTURES, GOLDEN, ROOT, WORK, avsync_py, ffmpeg_dir, ffprobe_json, tool_env, write_json

CASE_GOLDEN = GOLDEN / "cases"
FLOAT_TOLERANCE = 1e-3
TEXT_SUFFIXES = {".csv", ".srt", ".ass", ".ssa", ".wav", ".sup"}

LOG_PATTERNS = {
    "anchor_established": re.compile(r"Anchor established: ref ([\d.]+)s -> foreign ([\d.]+)s \(offset ([+-][\d.]+)s, score ([\d.]+)\)"),
    "visual_anchor_count": re.compile(r"Generated (\d+) visual anchors"),
    "final_anchors": re.compile(r"Using (\d+) final anchors, defining (\d+) segments"),
    "ref_delay": re.compile(r"-> Calculated Reference Delay: ([\d.]+) seconds"),
    "audio_duration": re.compile(r"Final Concatenated Audio Duration: ([\d.]+)s \(Expected Reference Content Duration: ([\d.]+)s\)"),
    "stream_selection": re.compile(r"(Auto-detected (?:Reference|Foreign) Stream Index: \d+|Using Forced (?:Reference|Foreign) Stream Index: \d+)"),
    "cache_event": re.compile(r"(\[CACHE\][^\n]*)"),
    "mux_route": re.compile(r"(Using mkvmerge \([^)]*\)|[^\n]*falling back[^\n]*|[^\n]*[Ff]allback[^\n]*)"),
    "filtered": re.compile(r"(Filtered out \d+ anchors[^\n]*|Removed \d+ (?:potentially redundant|inconsistent) pairs)"),
    "uniform": re.compile(r"((?:Uniform|uniform)[^\n]*)"),
}


def normalize(text: str, case_dir: Path | None = None) -> str:
    """Remove o que varia entre execucoes sem esconder decisoes."""
    replacements = []
    if case_dir is not None:
        replacements.append((str(case_dir), "<DIR>"))
    # Do mais especifico para o mais geral, para o caminho do repositorio nao esconder os demais.
    replacements += [(str(FIXTURES), "<FX>"), (str(ffmpeg_dir()), "<FFMPEG>"), (sys.executable, "<PYTHON>"),
                     (str(avsync_py()), "<AVSYNC_PY>"), (str(ROOT), "<REPO>")]
    for old, new in replacements:
        text = (text.replace(old, new).replace(old.replace("\\", "/"), new)
                .replace(old.replace("\\", "\\\\"), new))  # forma escapada de repr()
    # Mensagens de erro do SO sao localizadas ("[WinError 3] O sistema nao pode ..."): mantem so o codigo.
    text = re.sub(r"\[WinError (\d+)\][^:\n]*:", r"[WinError \1] <OS_MSG>:", text)
    text = re.sub(r"\b\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\b", "<TS>", text)
    text = re.sub(r"C:\\Users\\[^\\]+\\AppData\\Local\\Temp\\[^\s\"']*", "<TMP>", text)
    text = re.sub(r"gsync_\w+", "gsync_<ID>", text)
    text = re.sub(r"tmp[a-z0-9_]{6,}\.wav", "tmp<ID>.wav", text)
    text = re.sub(r"\(Time: [\d.]+s\)", "(Time: <T>)", text)
    text = re.sub(r"\(\s*[\d.]+s\)\.", "(<T>).", text)
    # Tempos de conclusao de estagio ("Uniform Sampling Complete (3.2s)", "Finished (1.63s)").
    text = re.sub(r"((?:Complete|Finished|Completed)[^()\n]*)\(\s*[\d.]+s\)", r"\1(<T>)", text)
    text = re.sub(r"(Total time elapsed\s*:\s*)[\d.]+s", r"\1<T>", text)
    text = re.sub(r"(Total Elapsed Time:\s*)[\d.]+ seconds", r"\1<T>", text)
    # Enderecos de ponteiro nos prefixos do ffmpeg: "[out#0/matroska @ 000001cd...]".
    text = re.sub(r"@ (?:0x)?[0-9a-fA-F]{12,16}\b", "@ <ADDR>", text)
    text = re.sub(r"Age: [\d.]+ hours", "Age: <T> hours", text)
    text = re.sub(r"[A-Za-z]:\\as-build\\[^\s\"']*", "<ORACLE>", text)
    return text


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def round_floats(value, digits=3):
    if isinstance(value, float):
        return round(value, digits)
    if isinstance(value, (list, tuple)):
        return [round_floats(v, digits) for v in value]
    if isinstance(value, dict):
        return {k: round_floats(v, digits) for k, v in value.items()}
    return value


def jsonable(value):
    """Converte estruturas do cache (tuplas, tipos numpy) para JSON."""
    if isinstance(value, dict):
        return {str(k): jsonable(v) for k, v in value.items()}
    if isinstance(value, (list, tuple)):
        return [jsonable(v) for v in value]
    if hasattr(value, "item"):
        return jsonable(value.item())
    if isinstance(value, (str, int, float, bool)) or value is None:
        return value
    return repr(value)


def media_inventory(path: Path) -> dict:
    """Streams, capitulos e anexos (com hash do payload) de um arquivo de midia."""
    info = ffprobe_json(path)
    if "error" in info:
        return {"error": normalize(info["error"])}
    streams = []
    for stream in info.get("streams", []):
        tags = stream.get("tags", {})
        disposition = stream.get("disposition", {})
        entry = {
            "index": stream["index"], "type": stream["codec_type"], "codec": stream.get("codec_name"),
            "language": tags.get("language"), "title": tags.get("title"),
            "default": disposition.get("default"), "forced": disposition.get("forced"),
        }
        if stream["codec_type"] == "audio":
            entry.update(channels=stream.get("channels"), sample_rate=stream.get("sample_rate"))
        if stream["codec_type"] == "video":
            entry.update(width=stream.get("width"), height=stream.get("height"))
        if stream["codec_type"] == "attachment":
            entry.update(filename=tags.get("filename"), mimetype=tags.get("mimetype"))
        streams.append(entry)
    attachments = [s for s in streams if s["type"] == "attachment"]
    if attachments:
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([str(ffmpeg_dir() / "ffmpeg.exe"), "-hide_banner", "-loglevel", "quiet", "-y",
                            "-dump_attachment:t", "", "-i", str(path.resolve())],
                           cwd=tmp, capture_output=True, stdin=subprocess.DEVNULL, env=tool_env(False))
            for item in attachments:
                dumped = Path(tmp) / (item["filename"] or "")
                item["sha256"] = sha256_file(dumped) if item["filename"] and dumped.is_file() else None
    chapters = [{"start": round(float(c["start_time"]), 3), "end": round(float(c["end_time"]), 3),
                 "title": c.get("tags", {}).get("title")} for c in info.get("chapters", [])]
    fmt = info.get("format", {})
    return {
        "container": fmt.get("format_name"),
        "duration": round(float(fmt["duration"]), 2) if "duration" in fmt else None,
        "streams": streams, "chapters": chapters,
    }


def parse_log(log_path: Path, case_dir: Path) -> dict:
    if not log_path.is_file():
        return {"present": False}
    text = log_path.read_text(encoding="utf-8", errors="replace")
    result: dict = {"present": True, "version": None}
    version = re.search(r"AVSync v([\d.]+)", text)
    result["version"] = version.group(1) if version else None
    for key, pattern in LOG_PATTERNS.items():
        matches = pattern.findall(text)
        if key in ("anchor_established", "final_anchors", "audio_duration"):
            result[key] = [[float(x) for x in m] for m in matches]
        elif key in ("visual_anchor_count", "ref_delay"):
            result[key] = [float(m) for m in matches]
        else:
            result[key] = [normalize(m, case_dir) for m in matches]
    levels = {"warnings": "WARNING", "errors": "ERROR"}
    for key, level in levels.items():
        lines = re.findall(rf"\[{level}\] ([^\n]*)", text)
        result[key] = [normalize(line, case_dir).strip() for line in lines]
    return result


def read_cache_anchors(case_dir: Path):
    caches = sorted((case_dir / ".avsync_cache").glob("*.pkl")) if (case_dir / ".avsync_cache").is_dir() else []
    if not caches:
        return None
    with caches[0].open("rb") as handle:
        data = pickle.load(handle)  # arquivo gerado pelo proprio oraculo nesta execucao
    return {"version": data.get("version"),
            "visual_anchors_details": round_floats(jsonable(data.get("visual_anchors_details")))}


def read_csv_rows(path: Path):
    if not path.is_file():
        return None
    with path.open(encoding="utf-8", newline="") as handle:
        return list(csv.reader(handle))


def output_files(case_dir: Path, keep: set[str]) -> dict:
    """Arquivos de saida (sem o log e o cache); hash para formatos textuais e WAV."""
    files = {}
    for path in sorted(case_dir.rglob("*")):
        if not path.is_file() or path.name in keep or ".avsync_cache" in path.parts:
            continue
        rel = path.relative_to(case_dir).as_posix()
        entry = {"bytes": path.stat().st_size}
        if path.suffix.lower() in TEXT_SUFFIXES:
            entry["sha256"] = sha256_file(path)
        files[rel] = entry
    return files


def apply_pre(case: Case, case_dir: Path) -> None:
    if case.pre == "existing_output":
        (case_dir / case.out).write_bytes(b"conteudo anterior")
    elif case.pre == "qc_blocked":
        (case_dir / "blocker").write_bytes(b"arquivo, nao diretorio")


def build_command(case: Case, args: list[str], case_dir: Path) -> list[str]:
    mapping = {"ref": str(FIXTURES / case.ref), "foreign": str(FIXTURES / case.foreign),
               "out": str(case_dir / case.out), "dir": str(case_dir), "fx": str(FIXTURES)}
    rendered = [a.format(**mapping) for a in args]
    return [sys.executable, str(avsync_py()), *rendered]


def run_case(case: Case) -> dict:
    case_dir = WORK / case.id
    if case_dir.exists():
        shutil.rmtree(case_dir)
    case_dir.mkdir(parents=True)
    apply_pre(case, case_dir)
    runs = []
    for index, args in enumerate(case.runs):
        run_log = case_dir / "run.log"
        if run_log.exists():
            run_log.rename(case_dir / f"run.{index - 1}.log")
        env_mode = case.env
        if env_mode == "none":
            env = tool_env(False)
            env["PATH"] = str(Path(env["PATH"].split(";")[1]).parent)  # so System32/Windows
            env["PATH"] = ";".join(p for p in env["PATH"].split(";") if "ffmpeg" not in p.lower())
        else:
            env = tool_env(env_mode == "mkv")
        started = time.time()
        proc = subprocess.run(build_command(case, args, case_dir), env=env, cwd=case_dir,
                              capture_output=True, stdin=subprocess.DEVNULL, timeout=900)
        elapsed = time.time() - started
        out_text = (proc.stdout + proc.stderr).decode("utf-8", "replace")
        normalized = [normalize(line, case_dir).rstrip() for line in out_text.splitlines() if line.strip()]
        (case_dir / f"console.{index}.txt").write_text("\n".join(normalized), encoding="utf-8")
        run = {"exit_code": proc.returncode, "elapsed_s_info": round(elapsed, 1)}
        if proc.returncode != 0:
            # Linhas de progresso do ffmpeg (frame=/size=) variam com a corrida de threads.
            tail = [l for l in normalized if "it/s" not in l and "frame/s" not in l
                    and not re.match(r"^(frame|size)=", l)
                    and not re.search(r"\d+/\d+ \[\d{2}:\d{2}", l)][-6:]  # barras do tqdm
            run["failure_tail"] = tail
        log = parse_log(case_dir / "run.log", case_dir)
        if log.get("present"):
            run["log"] = log
        csv_rows = read_csv_rows(case_dir / "segments.csv")
        if csv_rows is not None:
            run["segments_csv"] = csv_rows
        runs.append(run)
    snapshot = {"id": case.id, "group": case.group, "why": case.why, "env": case.env,
                "runs": [{k: v for k, v in r.items() if k != "elapsed_s_info"} for r in runs]}
    cache = read_cache_anchors(case_dir)
    if cache is not None:
        snapshot["cache_anchors"] = cache
    out_path = case_dir / case.out
    # Saida parcial de uma execucao que falhou nao e contrato: so inventaria se a ultima rodada terminou com 0.
    if runs[-1]["exit_code"] == 0 and out_path.is_file() and out_path.stat().st_size > 20:
        snapshot["output_inventory"] = media_inventory(out_path)
    snapshot["files"] = output_files(case_dir, keep={"run.log", case.out} | {p.name for p in case_dir.glob("run.*.log")}
                                     | {p.name for p in case_dir.glob("console.*.txt")} | {"blocker"})
    snapshot["qc_dirs"] = {p.name: sorted(f.name for f in p.iterdir())
                           for p in sorted(case_dir.glob("qc*")) if p.is_dir()}
    snapshot["timings_info"] = [r["elapsed_s_info"] for r in runs]
    return snapshot


def diff(a, b, path="") -> list[str]:
    """Diferencas estruturais; floats comparados com tolerancia."""
    if isinstance(a, float) or isinstance(b, float):
        if isinstance(a, (int, float)) and isinstance(b, (int, float)) and abs(a - b) <= FLOAT_TOLERANCE:
            return []
        return [f"{path}: {a!r} != {b!r}"]
    if type(a) is not type(b):
        return [f"{path}: tipo {type(a).__name__} != {type(b).__name__} ({a!r} vs {b!r})"]
    if isinstance(a, dict):
        out = []
        for key in sorted(set(a) | set(b)):
            if key not in a:
                out.append(f"{path}/{key}: ausente no golden")
            elif key not in b:
                out.append(f"{path}/{key}: ausente na execucao")
            else:
                out += diff(a[key], b[key], f"{path}/{key}")
        return out
    if isinstance(a, list):
        if len(a) != len(b):
            return [f"{path}: {len(a)} itens != {len(b)} itens"]
        return [d for i, (x, y) in enumerate(zip(a, b)) for d in diff(x, y, f"{path}[{i}]")]
    return [] if a == b else [f"{path}: {a!r} != {b!r}"]


def strip_info(snapshot: dict) -> dict:
    return {k: v for k, v in snapshot.items() if k != "timings_info"}


def select(names: str | None) -> list[Case]:
    if not names:
        return CASES
    chosen = []
    for name in names.split(","):
        if name not in BY_ID:
            sys.exit(f"Caso desconhecido: {name}")
        chosen.append(BY_ID[name])
    return chosen


def main() -> int:
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--list", action="store_true")
    mode.add_argument("--record", action="store_true")
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--reproducible", action="store_true")
    parser.add_argument("--cases")
    args = parser.parse_args()

    if args.list:
        for case in CASES:
            print(f"{case.id:34} {case.group:8} {case.env:6} {case.why}")
        return 0

    cases = select(args.cases)
    failures = 0
    for case in cases:
        print(f"[{case.id}] ...", flush=True)
        snapshot = run_case(case)
        exits = [r["exit_code"] for r in snapshot["runs"]]
        note = ""
        if case.expect_exit is not None and exits[-1] != case.expect_exit:
            note = f"  (esperado exit {case.expect_exit})"
        print(f"    exit={exits} {snapshot['timings_info']}s{note}", flush=True)
        golden_path = CASE_GOLDEN / f"{case.id}.json"
        data = strip_info(snapshot)
        if args.record:
            write_json(golden_path, data)
        elif args.check:
            if not golden_path.is_file():
                print("    sem golden"); failures += 1; continue
            differences = diff(json.loads(golden_path.read_text(encoding="utf-8")), json.loads(json.dumps(data)))
            if differences:
                failures += 1
                print(f"    DIFERE ({len(differences)}):")
                for line in differences[:12]:
                    print("      " + line)
        else:  # --reproducible
            second = strip_info(run_case(case))
            differences = diff(json.loads(json.dumps(data)), json.loads(json.dumps(second)))
            if differences:
                failures += 1
                print(f"    INSTAVEL ({len(differences)}):")
                for line in differences[:12]:
                    print("      " + line)
    print("OK" if not failures else f"{failures} caso(s) com problema")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
