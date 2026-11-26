"""Inventario das flags do AVSync.py e do AVSync_batch.py, extraido dos parsers reais.

Grava tests/golden/flags.json e tests/golden/flags.md e compara com docs/spec/08-api-e-cli.md.
  python inventory_flags.py [--check]
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import re
import sys
from pathlib import Path

from common import GOLDEN, ROOT, avsync_py, write_json

SPEC_08 = ROOT / "docs" / "spec" / "08-api-e-cli.md"


def capture_parser(script: Path, name: str) -> argparse.ArgumentParser:
    spec = importlib.util.spec_from_file_location(name, script)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    captured: dict = {}
    original = {n: getattr(argparse.ArgumentParser, n) for n in ("parse_args", "parse_known_args")}

    def grab(self, *args, **kwargs):
        captured["parser"] = self
        raise SystemExit(0)

    argparse.ArgumentParser.parse_args = grab
    argparse.ArgumentParser.parse_known_args = grab
    old_argv = sys.argv
    sys.argv = [str(script)]
    try:
        try:
            module.main()
        except SystemExit:
            pass
    finally:
        sys.argv = old_argv
        for n, fn in original.items():
            setattr(argparse.ArgumentParser, n, fn)
    return captured["parser"]


def describe(parser: argparse.ArgumentParser) -> list[dict]:
    group_of = {}
    for group in parser._action_groups:
        for action in group._group_actions:
            group_of[id(action)] = group.title
    entries = []
    for action in parser._actions:
        if isinstance(action, argparse._HelpAction):
            continue
        kind = type(action).__name__.replace("_Store", "").replace("Action", "").lower() or "store"
        entries.append({
            "flags": list(action.option_strings) or [action.dest],
            "dest": action.dest,
            "positional": not action.option_strings,
            "kind": kind,
            "type": getattr(action.type, "__name__", None),
            "default": action.default if isinstance(action.default, (int, float, str, bool, type(None))) else repr(action.default),
            "metavar": action.metavar,
            "choices": list(action.choices) if action.choices else None,
            "group": group_of.get(id(action), "positional/optional"),
            "help": re.sub(r"\s+", " ", action.help or "").strip(),
        })
    return entries


def spec_flags() -> set[str]:
    text = SPEC_08.read_text(encoding="utf-8")
    found = set(re.findall(r"`(--?[A-Za-z][\w-]*)`", text))
    return {f for f in found if f not in ("--engine",) or True}


def markdown(inventory: dict) -> str:
    lines = ["# Inventario de flags do oraculo (gerado)", "",
             "Gerado por `tests/characterization/inventory_flags.py` a partir dos parsers reais. Nao edite a mao.", ""]
    for tool, entries in inventory.items():
        lines += [f"## {tool}", "", "| Flag | Tipo | Padrao | Grupo | Descricao |", "|---|---|---|---|---|"]
        for e in entries:
            flags = ", ".join(f"`{f}`" for f in e["flags"])
            kind = e["type"] or e["kind"]
            default = "" if e["default"] is None else f"`{e['default']}`"
            help_text = e["help"].replace("|", "\\|")
            lines.append(f"| {flags} | {kind} | {default} | {e['group']} | {help_text} |")
        lines.append("")
    return "\n".join(lines)


def main() -> int:
    cli = argparse.ArgumentParser()
    cli.add_argument("--check", action="store_true")
    args = cli.parse_args()

    engine = avsync_py()
    batch = engine.with_name("AVSync_batch.py")
    inventory = {
        "AVSync.py": describe(capture_parser(engine, "avsync_oracle")),
        "AVSync_batch.py": describe(capture_parser(batch, "avsync_batch_oracle")),
    }
    oracle_flags = {f for entries in inventory.values() for e in entries for f in e["flags"] if f.startswith("-")}
    documented = spec_flags()
    # `--use-cache` e `--no-cache` aparecem como `--use-cache`/`--no-cache` na spec.
    report = {
        "oracle_flag_count": len(oracle_flags),
        "in_oracle_not_in_spec": sorted(oracle_flags - documented),
        "in_spec_not_in_oracle": sorted(f for f in documented - oracle_flags if f.startswith("--")),
    }
    write_json(GOLDEN / "flags.json", {"inventory": inventory, "spec_08_diff": report})
    (GOLDEN / "flags.md").write_text(markdown(inventory) + "\n", encoding="utf-8")
    print(f"{oracle_flags and len(oracle_flags)} flags no oraculo")
    print("No oraculo e fora da spec 08:", report["in_oracle_not_in_spec"] or "nenhuma")
    print("Na spec 08 e fora do oraculo:", report["in_spec_not_in_oracle"] or "nenhuma")
    if args.check and (report["in_oracle_not_in_spec"] or report["in_spec_not_in_oracle"]):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
