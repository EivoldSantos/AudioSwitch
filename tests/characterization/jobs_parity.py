"""Paridade da fase 5 (jobs): lote SxxExx, skip/overwrite, mux real e recuperacao SQLite.

Variaveis: as mesmas do harness e AUDIOSWITCH_CLI.
Uso: python jobs_parity.py [--cases pairing,skip,engine,job,recover,pause]
"""
from __future__ import annotations

import json
import shutil
import sqlite3
import sys
import tempfile
from pathlib import Path

from common import FIXTURES, ROOT
from temporal_parity import call, cli_path

SCANS = [
    ("pair_basic", ["Show.S01E01.mkv", "Show.S01E02.mkv"], ["dub_s01e01_x.mkv", "Dub.S01E02.1080p.mp4"],
     {"pairs": [("S01E01", "Show.S01E01.mkv", "dub_s01e01_x.mkv", "Show.S01E01.mkv"),
                ("S01E02", "Show.S01E02.mkv", "Dub.S01E02.1080p.mp4", "Show.S01E02.mkv")]}),
    ("code_formats", ["A.S1E1.mkv", "A.s01e02.mkv", "A.S01E03.S01E04.mkv"],
     ["B.S1E1.mkv", "B.S01E02.mkv", "B.S01E03.mkv", "B.S01E04.mkv"],
     {"pairs": [("S01E02", "A.s01e02.mkv", "B.S01E02.mkv", "A.s01e02.mkv"),
                ("S01E03", "A.S01E03.S01E04.mkv", "B.S01E03.mkv", "A.S01E03.S01E04.mkv")],
      "ignoredRef": ["A.S1E1.mkv"], "unmatchedForeign": ["S01E04"]}),
    ("unmatched_both", ["A.S01E01.mkv", "A.S01E02.mkv", "A.S01E03.mkv"], ["B.S01E02.mkv", "B.S01E04.mkv"],
     {"pairs": [("S01E02", "A.S01E02.mkv", "B.S01E02.mkv", "A.S01E02.mkv")],
      "unmatchedRef": ["S01E01", "S01E03"], "unmatchedForeign": ["S01E04"]}),
    ("files_without_code", ["filme.mkv", "A.S01E01.mkv"], ["extra.mkv", "B.S01E01.mkv"],
     {"pairs": [("S01E01", "A.S01E01.mkv", "B.S01E01.mkv", "A.S01E01.mkv")],
      "ignoredRef": ["filme.mkv"], "ignoredForeign": ["extra.mkv"]}),
]


def write_dummy(folder: Path, names: list[str]) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    for name in names:
        (folder / name).write_bytes(b"x")


def scan(cli: Path, ref_dir: Path, foreign_dir: Path) -> dict:
    return call(cli, "batch-scan", "-", stdin=json.dumps({"refDir": str(ref_dir), "foreignDir": str(foreign_dir)}))


def pair_tuple(item: dict) -> tuple[str, str, str, str]:
    return item["id"], item["ref"], item["foreign"], item["output"]


def check_pairing(cli: Path, tmp: Path) -> list[str]:
    problems = []
    for case_id, ref, foreign, expected in SCANS:
        root = tmp / case_id
        write_dummy(root / "ref", ref)
        write_dummy(root / "foreign", foreign)
        result = scan(cli, root / "ref", root / "foreign")
        if not result.get("ok"):
            problems.append(f"{case_id}: scan falhou {result}")
            continue
        got = [pair_tuple(item) for item in result.get("pairs") or []]
        if got != expected["pairs"]:
            problems.append(f"{case_id}: pares {got} != {expected['pairs']}")
        for key, field in (("ignoredRef", "ignoredRef"), ("unmatchedRef", "unmatchedRef"),
                           ("unmatchedForeign", "unmatchedForeign"), ("ignoredForeign", "ignoredForeign")):
            if field in expected and (result.get(key) or []) != expected[field]:
                problems.append(f"{case_id}: {key} {result.get(key)} != {expected[field]}")

    dup = tmp / "duplicate_ref"
    write_dummy(dup / "ref", ["A.S01E01.mkv", "B.S01E01.avi"])
    write_dummy(dup / "foreign", ["C.S01E01.mkv"])
    result = scan(cli, dup / "ref", dup / "foreign")
    if result.get("ok") or (result.get("error") or {}).get("code") != "duplicate_reference":
        problems.append(f"duplicate_ref: {result}")

    dup_f = tmp / "duplicate_foreign"
    write_dummy(dup_f / "ref", ["A.S01E01.mkv"])
    write_dummy(dup_f / "foreign", ["C.S01E01.mkv", "D.S01E01.mp4"])
    result = scan(cli, dup_f / "ref", dup_f / "foreign")
    if result.get("ok") or (result.get("error") or {}).get("code") != "duplicate_foreign":
        problems.append(f"duplicate_foreign: {result}")

    ext = tmp / "extension_filter"
    write_dummy(ext / "ref", ["A.S01E01.MKV", "A.S01E02.txt", "A.S01E03.srt"])
    write_dummy(ext / "foreign", ["B.S01E01.mkv", "B.S01E02.mkv"])
    result = scan(cli, ext / "ref", ext / "foreign")
    if not result.get("ok") or [item["id"] for item in result.get("pairs") or []] != ["S01E01"]:
        problems.append(f"extension_filter: {result}")
    elif (result.get("unmatchedForeign") or []) != ["S01E02"]:
        problems.append(f"extension_filter unmatched {result.get('unmatchedForeign')}")

    missing = scan(cli, tmp / "nao_existe", tmp / "extension_filter" / "foreign")
    if missing.get("ok") or (missing.get("error") or {}).get("code") != "missing_ref_dir":
        problems.append(f"missing_ref_dir: {missing}")
    return problems


def check_skip(cli: Path, tmp: Path) -> list[str]:
    out = tmp / "skip" / "A.S01E01.mkv"
    out.parent.mkdir(parents=True)
    out.write_bytes(b"saida anterior")
    result = call(cli, "job", "-", stdin=json.dumps({
        "ref": str(tmp / "missing-ref.mkv"),
        "foreign": str(tmp / "missing-foreign.mkv"),
        "output": str(out),
        "jobId": "skip-one",
    }))
    if result.get("status") != "skipped" or not result.get("ok"):
        return [f"skip: {result}"]
    if out.read_bytes() != b"saida anterior":
        return ["skip alterou a saida existente"]
    return []


def check_engine_flag(cli: Path, tmp: Path) -> list[str]:
    import subprocess
    write_dummy(tmp / "eng" / "ref", ["A.S01E01.mkv"])
    write_dummy(tmp / "eng" / "foreign", ["B.S01E01.mkv"])
    out_dir = tmp / "eng" / "out"
    out_dir.mkdir(parents=True)
    proc = subprocess.run(
        [str(cli), "batch", str(tmp / "eng" / "ref"), str(tmp / "eng" / "foreign"), str(out_dir),
         "--engine", str(tmp / "nao_existe.py"), "--auto_detect"],
        capture_output=True, text=True, encoding="utf-8",
    )
    stderr = proc.stderr or ""
    if "Python engine" not in stderr and "--engine is ignored" not in stderr:
        return [f"--engine nao avisou migracao: {stderr!r}"]
    try:
        payload = json.loads(proc.stdout)
    except json.JSONDecodeError:
        return [f"batch --engine saida invalida: {proc.stdout!r} {stderr!r}"]
    if not payload.get("jobs"):
        return [f"batch --engine nao processou pares: {payload}"]
    return []


def check_real_job(cli: Path, tmp: Path) -> list[str]:
    ref = FIXTURES / "ref_plain.mkv"
    foreign = FIXTURES / "foreign_offset.mkv"
    if not ref.is_file() or not foreign.is_file():
        return ["fixtures ausentes (rode make_fixtures.py)"]
    out = tmp / "job" / "Show.S01E01.mkv"
    out.parent.mkdir(parents=True)
    db = tmp / "job" / "jobs.db"
    result = call(cli, "sync", str(ref), str(foreign), str(out),
                  "--foreign_lang", "por", "--no_subtitles", "--overwrite",
                  "--db-path", str(db), "--job-id", "real-one")
    if not result.get("ok") or result.get("status") != "completed":
        return [f"job real falhou: {result}"]
    if not out.is_file():
        return ["job real nao publicou a saida"]
    streams = (result.get("inventory") or {}).get("streams") or []
    languages = [s.get("language") for s in streams if s.get("type") == "audio"]
    if "por" not in languages:
        return [f"faixa por ausente: {streams}"]
    status = call(cli, "job-status", "-", stdin=json.dumps({"id": "real-one", "path": str(db)}))
    if status.get("status") != "completed":
        return [f"status apos job: {status}"]
    cached = call(cli, "sync", str(ref), str(foreign), str(out),
                  "--foreign_lang", "por", "--no_subtitles", "--overwrite",
                  "--db-path", str(db), "--job-id", "real-two")
    if cached.get("cache") != "hit":
        return [f"segunda execucao deveria reusar cache: {cached}"]
    return []


def check_recover(cli: Path, tmp: Path) -> list[str]:
    db = tmp / "recover" / "jobs.db"
    db.parent.mkdir(parents=True)
    published = tmp / "recover" / "kept.mkv"
    published.write_bytes(b"saida publicada")
    conn = sqlite3.connect(db)
    conn.execute(
        "CREATE TABLE jobs (id TEXT PRIMARY KEY, status TEXT NOT NULL, stage TEXT, attempt INTEGER DEFAULT 1, "
        "config TEXT NOT NULL, checkpoint TEXT, output TEXT, error TEXT, created_at INTEGER, updated_at INTEGER)"
    )
    conn.execute(
        "INSERT INTO jobs(id,status,stage,attempt,config,checkpoint,output,error,created_at,updated_at) "
        "VALUES(?,?,?,?,?,?,?,?,1,1)",
        ("lost", "rendering", "audio", 1, "{}", "{}", str(tmp / "recover" / "missing.mkv"), ""),
    )
    conn.execute(
        "INSERT INTO jobs(id,status,stage,attempt,config,checkpoint,output,error,created_at,updated_at) "
        "VALUES(?,?,?,?,?,?,?,?,1,1)",
        ("kept", "publishing", "mux", 1, "{}", "{}", str(published), ""),
    )
    conn.commit()
    conn.close()
    opened = call(cli, "store-open", "-", stdin=json.dumps({"path": str(db)}))
    if not opened.get("ok"):
        return [f"store-open falhou: {opened}"]
    recovered = set(opened.get("recovered") or [])
    if recovered != {"lost", "kept"}:
        return [f"recovered {recovered}"]
    lost = call(cli, "job-status", "-", stdin=json.dumps({"id": "lost", "path": str(db)}))
    kept = call(cli, "job-status", "-", stdin=json.dumps({"id": "kept", "path": str(db)}))
    problems = []
    if lost.get("status") != "interrupted":
        problems.append(f"lost deveria ser interrupted: {lost}")
    if kept.get("status") != "completed":
        problems.append(f"kept deveria ser completed: {kept}")
    if not published.is_file() or published.read_bytes() != b"saida publicada":
        problems.append("recuperacao perdeu a saida publicada")
    return problems


def check_pause_resume(cli: Path, tmp: Path) -> list[str]:
    ref = FIXTURES / "ref_plain.mkv"
    foreign = FIXTURES / "foreign_offset.mkv"
    if not ref.is_file() or not foreign.is_file():
        return ["fixtures ausentes (rode make_fixtures.py)"]
    out = tmp / "pause" / "Show.S01E01.mkv"
    out.parent.mkdir(parents=True)
    db = tmp / "pause" / "jobs.db"
    preview_out = tmp / "pause" / "preview.mp4"
    queued = call(cli, "job-enqueue", "-", stdin=json.dumps({
        "ref": str(ref),
        "foreign": str(foreign),
        "output": str(out),
        "foreignLang": "por",
        "noSubtitles": True,
        "overwrite": True,
        "reviewBeforeRender": True,
        "dbPath": str(db),
        "jobId": "pause-one",
    }))
    if queued.get("status") != "queued":
        return [f"enqueue: {queued}"]
    listed = call(cli, "job-list", "-", stdin=json.dumps({"path": str(db)}))
    ids = [item.get("id") for item in listed.get("jobs") or []]
    if "pause-one" not in ids:
        return [f"job-list sem o enfileirado: {listed}"]
    paused = call(cli, "job", "-", stdin=json.dumps({
        "ref": str(ref),
        "foreign": str(foreign),
        "output": str(out),
        "foreignLang": "por",
        "noSubtitles": True,
        "overwrite": True,
        "reviewBeforeRender": True,
        "dbPath": str(db),
        "jobId": "pause-one",
    }))
    if paused.get("status") != "paused":
        return [f"pause apos matching: {paused}"]
    anchors = ((paused.get("checkpoint") or {}).get("anchors")) or []
    if not anchors:
        return [f"checkpoint sem ancoras: {paused}"]
    preview = call(cli, "preview", "-", stdin=json.dumps({"path": str(ref), "output": str(preview_out)}))
    if not preview.get("ok") or not preview_out.is_file():
        return [f"preview: {preview}"]
    resumed = call(cli, "job-resume", "-", stdin=json.dumps({"id": "pause-one", "path": str(db)}))
    if resumed.get("status") != "completed":
        return [f"resume: {resumed}"]
    if resumed.get("cache") != "resume":
        return [f"resume deveria pular matching: {resumed}"]
    if not out.is_file():
        return ["resume nao publicou a saida"]
    return []


def main() -> int:
    only = None
    if "--cases" in sys.argv:
        only = {item.strip() for item in sys.argv[sys.argv.index("--cases") + 1].split(",") if item.strip()}
    cli = cli_path()
    problems: list[str] = []
    with tempfile.TemporaryDirectory(prefix="as_jobs_") as tmp:
        tmp_path = Path(tmp)
        checks = [
            ("pairing", check_pairing),
            ("skip", check_skip),
            ("engine", check_engine_flag),
            ("job", check_real_job),
            ("recover", check_recover),
            ("pause", check_pause_resume),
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
    print("jobs: paridade ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
