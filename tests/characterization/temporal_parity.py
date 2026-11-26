"""Paridade da logica temporal nativa contra o AVSync Python (fase 2, camada pura).

1. Segmentacao: para cada caso do baseline com CSV, reconstroi a entrada a partir dos goldens
   (ancoras do cache, limites de audio exatos de audio_bounds.json, argumentos do caso), chama
   `audioswitch-cli segments` com a politica `legacy` e exige o CSV identico, linha a linha, alem
   da mesma contagem de ancoras e de descartes por duracao minima.
2. Gramatica de pontos forcados: compara `audioswitch-cli force-points` com
   `parse_force_sync_points` do oraculo (pontos e mensagens de aviso) em entradas fixas e aleatorias.

Variaveis: as mesmas do harness (AVSYNC_PY, FFMPEG_BIN_DIR) e AUDIOSWITCH_CLI (executavel nativo).
Uso: python temporal_parity.py [--cases a,b] [--no-grammar]
"""
from __future__ import annotations

import json
import logging
import os
import random
import re
import subprocess
import sys
from pathlib import Path

from capture_audio_bounds import load_oracle
from cases import CASES
from common import GOLDEN, ROOT

BOUNDS = json.loads((GOLDEN / "audio_bounds.json").read_text(encoding="utf-8"))["files"]


def cli_path() -> Path:
    value = os.environ.get("AUDIOSWITCH_CLI")
    path = Path(value) if value else ROOT / "target" / "release" / "audioswitch-cli.exe"
    if not path.is_file():
        sys.exit(f"Defina AUDIOSWITCH_CLI com o executavel nativo (nao encontrado: {path})")
    return path


def call(cli: Path, *args: str, stdin: str | None = None) -> dict:
    out = subprocess.run([str(cli), *args], input=stdin, capture_output=True, text=True, encoding="utf-8")
    try:
        return json.loads(out.stdout)
    except json.JSONDecodeError:
        raise SystemExit(f"Saida invalida de {args[0]}: {out.stdout!r} {out.stderr!r}")


def flag(args: list[str], name: str, default=None):
    return args[args.index(name) + 1] if name in args else default


def case_args(case) -> list[str]:
    return case.runs[0]


def stream_indices(golden: dict) -> tuple[int, int]:
    """Indices de audio de referencia e estrangeiro, como o legado os resolveu (do log)."""
    found = {"Reference": None, "Foreign": None}
    for line in golden["runs"][0]["log"].get("stream_selection", []):
        match = re.search(r"(Reference|Foreign) Stream Index: (\d+)", line)
        if match:
            found[match.group(1)] = int(match.group(2))
    return found["Reference"], found["Foreign"]


def build_request(case, golden: dict, oracle) -> dict | None:
    args = case_args(case)
    ref_idx, foreign_idx = stream_indices(golden)
    if ref_idx is None or foreign_idx is None:
        return None
    db = str(int(float(flag(args, "--db_threshold", -40.0))))
    ref = BOUNDS[case.ref][str(ref_idx)][db]
    foreign = BOUNDS[case.foreign][str(foreign_idx)][db]
    force_only = "--force_sync_only" in args
    visual = [] if force_only else golden["cache_anchors"]["visual_anchors_details"]
    anchors = [{"ref": r, "foreign": f, "origin": "visual", "refFrame": rn, "foreignFrame": fn}
               for rn, fn, r, f in visual]
    forced = oracle.parse_force_sync_points(flag(args, "--force_sync_points"))
    for index, (r, f) in enumerate(forced):
        anchors.append({"ref": r, "foreign": f, "origin": "manual",
                        "refFrame": f"FORCED_SYNC_{index + 1:03d}_ref",
                        "foreignFrame": f"FORCED_SYNC_{index + 1:03d}_foreign"})
    anchors.sort(key=lambda a: a["ref"])  # inject_forced_sync_points ordena de forma estavel
    return {"schemaVersion": 1, "policy": "legacy",
            "audio": {"refStart": ref["start"], "refEnd": ref["end"],
                      "foreignStart": foreign["start"], "foreignEnd": foreign["end"]},
            "minSegmentDuration": float(flag(args, "--min_segment_duration", 5.0)),
            "anchors": anchors}


def check_segments(cli: Path, only: set[str] | None) -> list[str]:
    oracle = load_oracle()
    oracle.logger.handlers = []  # o oraculo imprime "Parsed forced sync point" no console
    oracle.logger.propagate = False
    problems: list[str] = []
    checked = 0
    pending: list[str] = []
    for case in CASES:
        if only and case.id not in only:
            continue
        if case.group == "uniform":
            # As ancoras da amostragem uniforme nao ficam no checkpoint; visual_parity.py cobre esses casos.
            pending.append(case.id)
            continue
        path = GOLDEN / "cases" / f"{case.id}.json"
        if not path.is_file():
            continue
        golden = json.loads(path.read_text(encoding="utf-8"))
        run = golden["runs"][-1]
        if not run.get("segments_csv") or "cache_anchors" not in golden:
            continue
        request = build_request(case, golden, oracle)
        if request is None:
            continue
        result = call(cli, "segments", "-", stdin=json.dumps(request))
        checked += 1
        if not result.get("ok"):
            problems.append(f"{case.id}: falhou no nativo: {result.get('error')}")
            continue
        if result["csv"] != run["segments_csv"]:
            problems.append(f"{case.id}: CSV difere")
            for expected, actual in zip(run["segments_csv"], result["csv"]):
                if expected != actual:
                    problems.append(f"    legado  {expected}\n    nativo  {actual}")
            if len(run["segments_csv"]) != len(result["csv"]):
                problems.append(f"    linhas: legado {len(run['segments_csv'])} nativo {len(result['csv'])}")
            continue
        legacy_final = run["log"].get("final_anchors")
        if legacy_final and [len(result["anchors"]), len(result["segments"])] != [int(v) for v in legacy_final[-1]]:
            problems.append(f"{case.id}: contagem de ancoras/segmentos difere do log: {legacy_final[-1]}")
        for note in run["log"].get("filtered", []):
            match = re.match(r"Filtered out (\d+) anchors creating reference segments shorter", note)
            if match and int(match.group(1)) != result["stats"]["skippedShortRef"]:
                problems.append(f"{case.id}: descartes por duracao minima {match.group(1)} != "
                                f"{result['stats']['skippedShortRef']}")
    print(f"segmentacao: {checked} caso(s) comparados")
    if pending:
        print(f"pendente (ancoras uniformes, estagio visual): {', '.join(pending)}")
    return problems


def check_manual_edit(cli: Path) -> list[str]:
    """Correcao por edicao manual sobre o caso sync_cut do baseline.

    Verdade de terreno da fixture foreign_cut (make_fixtures.py): intro de 1 s e remocao de
    [18, 24) do conteudo. Logo ref t < 18 corresponde a foreign t + 1, e ref t >= 24 a foreign t - 5.
    O legado nao localiza o corte e estica o trecho 12 s .. fim com fator ~0,83. Com dois pontos
    manuais nas bordas do corte, tudo fora de [18, 30] volta ao fator 1.
    """
    golden = json.loads((GOLDEN / "cases" / "sync_cut.json").read_text(encoding="utf-8"))
    ref_idx, foreign_idx = stream_indices(golden)
    ref, foreign = BOUNDS["ref.mkv"][str(ref_idx)]["-40"], BOUNDS["foreign_cut.mkv"][str(foreign_idx)]["-40"]
    visual = [{"ref": r, "foreign": f, "origin": "visual"}
              for _, _, r, f in golden["cache_anchors"]["visual_anchors_details"]]
    base = {"schemaVersion": 1,
            "audio": {"refStart": ref["start"], "refEnd": ref["end"],
                      "foreignStart": foreign["start"], "foreignEnd": foreign["end"]}}
    problems = []

    before = call(cli, "segments", "-", stdin=json.dumps({**base, "policy": "legacy", "anchors": visual}))
    stretched = [s for s in before["segments"] if abs(s["speedFactor"] - 1.0) > 0.1]
    if not before["ok"] or not stretched:
        problems.append("manual: o legado deveria esticar o trecho do corte")

    manual = [{"ref": 18.0, "foreign": 19.0, "origin": "manual"},
              {"ref": 30.0, "foreign": 25.0, "origin": "manual"}]
    after = call(cli, "segments", "-", stdin=json.dumps({**base, "policy": "project", "anchors": visual + manual}))
    if not after["ok"]:
        return problems + [f"manual: falhou: {after.get('error')} {after.get('conflicts')}"]
    outside = [s for s in after["segments"] if not (s["refStart"] >= 18.0 and s["refEnd"] <= 30.0)]
    wrong = [s for s in outside if abs(s["speedFactor"] - 1.0) > 2e-3]
    # Cada trecho fora do corte precisa respeitar o mapeamento conhecido nas duas pontas.
    for s in outside:
        for t_ref, t_foreign in ((s["refStart"], s["foreignStart"]), (s["refEnd"], s["foreignEnd"])):
            expected = t_ref + 1.0 if t_ref <= 18.0 else t_ref - 5.0
            if abs(t_foreign - expected) > 5e-3 and not (18.0 < t_ref < 30.0):
                problems.append(f"manual: ref {t_ref:.3f} -> foreign {t_foreign:.3f}, esperado {expected:.3f}")
    if wrong:
        problems.append(f"manual: segmentos fora do corte ainda esticados: {wrong}")
    if len(outside) < 2:
        problems.append("manual: poucos segmentos fora do corte para provar a correcao")

    # Edicao invalida e bloqueada com os pontos conflitantes indicados.
    bad = call(cli, "segments", "-", stdin=json.dumps({
        **base, "policy": "project",
        "anchors": visual + manual + [{"ref": 18.0, "foreign": 20.0, "origin": "manual"}]}))
    if bad.get("ok") or bad["error"]["code"] != "invalid_anchors" or not bad.get("conflicts"):
        problems.append("manual: ponto manual conflitante deveria ser rejeitado com indices")
    print(f"edicao manual: legado esticou {len(stretched)} trecho(s); apos 2 pontos, "
          f"{len(outside)} trecho(s) fora do corte com fator 1")
    return problems


FIXED_GRAMMAR = [
    "", "   ", "00:00:10:500>00:00:10:800", "00:00:10:500>00:00:10:800,00:02:00:300>00:02:01:000",
    " 00:00:01:000 > 00:00:02:000 ", "00:00:01:000>00:00:02:000,", ",,00:00:01:000>00:00:02:000",
    "abc", "00:00:01:000", "00:00:01:000>", ">00:00:01:000", "00:00:01:000>00:00:02:000>00:00:03:000",
    "00:00:01>00:00:02", "00:60:00:000>00:00:00:000", "00:00:60:000>00:00:00:000", "00:00:00:1000>00:00:00:000",
    "-1:00:00:000>00:00:00:000", "00:-1:00:000>00:00:00:000", "+1:00:00:000>00:00:01:000",
    "1_0:00:00:000>00:00:01:000", "00:00:00:0_1>00:00:00:002", "00:00:xx:000>00:00:01:000",
    "00:00:01:000>00:00:yy:000", "0:0:0:0>0:0:1:0", "100:00:00:000>100:00:01:000", "00:00:01:5>00:00:02:25",
    "00:00:01:000>00:00:02:000,bad,00:00:03:000>00:00:04:000", "00 :00:01:000>00:00:02:000",
    "00:00:01:000>>00:00:02:000", "1__0:00:00:000>00:00:01:000", "_1:00:00:000>00:00:01:000",
]


def random_grammar(count: int, seed: int = 20260726) -> list[str]:
    rng = random.Random(seed)
    field = ["0", "00", "5", "05", "59", "60", "999", "1000", " 7", "7 ", "-3", "+4", "1_0", "x", "", "1.5"]
    out = []
    for _ in range(count):
        points = []
        for _ in range(rng.randint(1, 3)):
            sides = [":".join(rng.choice(field) for _ in range(rng.choice([4, 4, 4, 3, 5]))) for _ in range(2)]
            points.append(rng.choice([">", ">", ">", ""]).join(sides) if rng.random() < 0.95 else sides[0])
        out.append(rng.choice([",", ", "]).join(points))
    return out


class Capture(logging.Handler):
    def __init__(self):
        super().__init__(logging.WARNING)
        self.messages: list[str] = []

    def emit(self, record):
        self.messages.append(record.getMessage())


def check_grammar(cli: Path) -> list[str]:
    oracle = load_oracle()
    capture = Capture()
    oracle.logger.handlers = [capture]  # sem o StreamHandler do oraculo, que polui o console
    oracle.logger.propagate = False
    oracle.logger.setLevel(logging.DEBUG)
    problems = []
    samples = FIXED_GRAMMAR + random_grammar(300)
    for text in samples:
        capture.messages.clear()
        legacy_points = oracle.parse_force_sync_points(text)
        legacy_warnings = list(capture.messages)
        native = call(cli, "force-points", text)
        native_points = [(p["ref"], p["foreign"]) for p in native["points"]]
        if native_points != [tuple(p) for p in legacy_points] or native["warnings"] != legacy_warnings:
            problems.append(f"gramatica {text!r}:\n    legado  {legacy_points} {legacy_warnings}\n"
                            f"    nativo  {native_points} {native['warnings']}")
    print(f"gramatica: {len(samples)} entrada(s) comparadas")
    return problems


def main() -> int:
    cli = cli_path()
    only = None
    if "--cases" in sys.argv:
        only = set(sys.argv[sys.argv.index("--cases") + 1].split(","))
    problems = check_segments(cli, only)
    if not only:
        problems += check_manual_edit(cli)
    if "--no-grammar" not in sys.argv:
        problems += check_grammar(cli)
    for problem in problems:
        print(problem)
    print("OK" if not problems else f"{len(problems)} problema(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
