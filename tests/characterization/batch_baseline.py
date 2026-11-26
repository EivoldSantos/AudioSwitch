"""Caracteriza o AVSync_batch.py: pareamento SxxExx, skip, overwrite, repasse de argumentos e saida.

  python batch_baseline.py --record | --check | --list [--cases a,b]
Cenarios com engine falso rodam em segundos; `real_two_episodes` usa o AVSync.py de verdade.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

from common import FIXTURES, GOLDEN, WORK, avsync_py, tool_env, write_json
from run_baseline import diff, media_inventory, normalize

HERE = Path(__file__).resolve().parent
BATCH_GOLDEN = GOLDEN / "batch"


@dataclass
class Scenario:
    id: str
    why: str
    ref: list[str] = field(default_factory=list)
    foreign: list[str] = field(default_factory=list)
    existing_out: list[str] = field(default_factory=list)
    args: list[str] = field(default_factory=list)
    engine: str = "stub"  # stub | real | missing
    make_ref_dir: bool = True
    make_foreign_dir: bool = True
    real_map: dict[str, str] = field(default_factory=dict)  # nome no diretorio -> fixture


SCENARIOS = [
    Scenario("pair_basic", "Pareia por SxxExx ignorando o restante do nome e a caixa",
             ref=["Show.S01E01.mkv", "Show.S01E02.mkv"], foreign=["dub_s01e01_x.mkv", "Dub.S01E02.1080p.mp4"]),
    Scenario("unmatched_both", "Episodios sem par nos dois lados",
             ref=["A.S01E01.mkv", "A.S01E02.mkv", "A.S01E03.mkv"], foreign=["B.S01E02.mkv", "B.S01E04.mkv"]),
    Scenario("files_without_code", "Arquivos sem SxxExx sao ignorados silenciosamente e contados",
             ref=["filme.mkv", "A.S01E01.mkv"], foreign=["extra.mkv", "B.S01E01.mkv"]),
    Scenario("extension_filter", "Filtro de extensao: .MKV maiusculo entra, .txt e .srt saem",
             ref=["A.S01E01.MKV", "A.S01E02.txt", "A.S01E03.srt"], foreign=["B.S01E01.mkv", "B.S01E02.mkv"]),
    Scenario("code_formats", "S1E1 nao casa; s01e01 casa; so o primeiro codigo conta",
             ref=["A.S1E1.mkv", "A.s01e02.mkv", "A.S01E03.S01E04.mkv"],
             foreign=["B.S1E1.mkv", "B.S01E02.mkv", "B.S01E03.mkv", "B.S01E04.mkv"]),
    Scenario("duplicate_ref", "Id duplicado na referencia: erro fatal", ref=["A.S01E01.mkv", "B.S01E01.avi"],
             foreign=["C.S01E01.mkv"]),
    Scenario("duplicate_foreign", "Id duplicado no estrangeiro: erro fatal", ref=["A.S01E01.mkv"],
             foreign=["C.S01E01.mkv", "D.S01E01.mp4"]),
    Scenario("skip_existing", "Saida existente e pulada por padrao", ref=["A.S01E01.mkv", "A.S01E02.mkv"],
             foreign=["B.S01E01.mkv", "B.S01E02.mkv"], existing_out=["A.S01E01.mkv"]),
    Scenario("overwrite_existing", "--overwrite reprocessa saida existente", ref=["A.S01E01.mkv", "A.S01E02.mkv"],
             foreign=["B.S01E01.mkv", "B.S01E02.mkv"], existing_out=["A.S01E01.mkv"], args=["--overwrite"]),
    Scenario("passthrough_args", "Argumentos extras repassados e --auto_detect injetado",
             ref=["A.S01E01.mkv"], foreign=["B.S01E01.mkv"],
             args=["--ref_lang", "eng", "--foreign_lang", "jpn", "--foreign_tracks", "all", "--qc_output_dir", "qc"]),
    Scenario("failure_continues", "Falha de um par nao interrompe os demais; saida 1",
             ref=["A.S01E01.mkv", "A.S01E02.mkv", "A.S01E03.mkv"],
             foreign=["B.S01E01.mkv", "FAIL.S01E02.mkv", "B.S01E03.mkv"]),
    Scenario("empty_ref_dir", "Sem videos na referencia: saida 0", ref=["leiame.txt"], foreign=["B.S01E01.mkv"]),
    Scenario("empty_foreign_dir", "Sem videos no estrangeiro: saida 0", ref=["A.S01E01.mkv"], foreign=[]),
    Scenario("missing_ref_dir", "Diretorio de referencia inexistente", make_ref_dir=False,
             foreign=["B.S01E01.mkv"]),
    Scenario("missing_foreign_dir", "Diretorio estrangeiro inexistente", ref=["A.S01E01.mkv"],
             make_foreign_dir=False),
    Scenario("engine_missing", "--engine apontando para arquivo inexistente", ref=["A.S01E01.mkv"],
             foreign=["B.S01E01.mkv"], engine="missing"),
    Scenario("real_two_episodes", "Dois episodios com o AVSync.py real; um pula por saida existente",
             ref=["Show.S01E01.mkv", "Show.S01E02.mkv"], foreign=["Dub.S01E01.mkv", "Dub.S01E02.mkv"],
             existing_out=["Show.S01E02.mkv"], args=["--foreign_lang", "por", "--no_subtitles"], engine="real",
             real_map={"Show.S01E01.mkv": "ref_plain.mkv", "Show.S01E02.mkv": "ref_plain.mkv",
                       "Dub.S01E01.mkv": "foreign_offset.mkv", "Dub.S01E02.mkv": "foreign_offset.mkv"}),
]
BY_ID = {s.id: s for s in SCENARIOS}


def run_scenario(s: Scenario) -> dict:
    base = WORK / "batch" / s.id
    if base.exists():
        shutil.rmtree(base)
    ref_dir, foreign_dir, out_dir = base / "ref", base / "foreign", base / "out"
    base.mkdir(parents=True)
    out_dir.mkdir()
    for make, folder, names in ((s.make_ref_dir, ref_dir, s.ref), (s.make_foreign_dir, foreign_dir, s.foreign)):
        if make:
            folder.mkdir()
            for name in names:
                source = FIXTURES / s.real_map[name] if name in s.real_map else None
                if source:
                    shutil.copyfile(source, folder / name)
                else:
                    (folder / name).write_bytes(b"x")
    for name in s.existing_out:
        (out_dir / name).write_bytes(b"saida anterior")

    stub_log = base / "stub_calls.jsonl"
    if s.engine == "stub":
        engine = ["--engine", str(HERE / "stub_engine.py")]
    elif s.engine == "missing":
        engine = ["--engine", str(base / "nao_existe.py")]
    else:
        engine = ["--engine", str(avsync_py())]
    batch = avsync_py().with_name("AVSync_batch.py")
    env = tool_env(True)
    env["STUB_LOG"] = str(stub_log)
    command = [sys.executable, str(batch), str(ref_dir), str(foreign_dir), str(out_dir), *engine, *s.args]
    proc = subprocess.run(command, env=env, cwd=base, capture_output=True, stdin=subprocess.DEVNULL, timeout=1800)
    text = (proc.stdout + proc.stderr).decode("utf-8", "replace")
    lines = []
    for line in text.splitlines():
        if not line.strip() or "it/s" in line or "frame/s" in line or re.search(r"\d+/\d+ \[", line):
            continue  # barras de progresso do tqdm: tempos variam
        lines.append(normalize(line, base).rstrip())
    # Linhas do engine real sao ruido para o contrato do batch; o inventario cobre o resultado.
    batch_lines = [l for l in lines if not l.startswith(("  ", "=", "[INFO", "[WARN", "-> ", "---", "Searching", "Using"))
                   or l.startswith("  -> ") or l.startswith("  Unmatched") or l.startswith("     (Found")]
    snapshot = {"id": s.id, "why": s.why, "exit_code": proc.returncode, "console": batch_lines}
    if stub_log.is_file():
        snapshot["engine_calls"] = [[normalize(a, base) for a in json.loads(l)]
                                    for l in stub_log.read_text(encoding="utf-8").splitlines()]
    snapshot["output_dir"] = sorted(p.name for p in out_dir.iterdir()) if out_dir.exists() else None
    if s.engine == "real":
        snapshot["output_inventory"] = {p.name: media_inventory(p) for p in sorted(out_dir.glob("*.mkv"))
                                        if p.name not in s.existing_out}
    return snapshot


def main() -> int:
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--list", action="store_true")
    mode.add_argument("--record", action="store_true")
    mode.add_argument("--check", action="store_true")
    parser.add_argument("--cases")
    args = parser.parse_args()
    if args.list:
        for s in SCENARIOS:
            print(f"{s.id:24} {s.engine:8} {s.why}")
        return 0
    chosen = [BY_ID[n] for n in args.cases.split(",")] if args.cases else SCENARIOS
    failures = 0
    for s in chosen:
        snapshot = run_scenario(s)
        print(f"[{s.id}] exit={snapshot['exit_code']}", flush=True)
        path = BATCH_GOLDEN / f"{s.id}.json"
        if args.record:
            write_json(path, snapshot)
        else:
            if not path.is_file():
                print("    sem golden"); failures += 1; continue
            differences = diff(json.loads(path.read_text(encoding="utf-8")), json.loads(json.dumps(snapshot)))
            if differences:
                failures += 1
                print(f"    DIFERE ({len(differences)}):")
                for line in differences[:10]:
                    print("      " + line)
    print("OK" if not failures else f"{failures} cenario(s) com problema")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
