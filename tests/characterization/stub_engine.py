"""Engine falso para caracterizar o pareamento do AVSync_batch.py sem processar midia.

Registra os argumentos recebidos em $STUB_LOG e cria o arquivo de saida.
Falha com codigo 3 se o nome do arquivo estrangeiro contem "FAIL".
"""
import json
import os
import sys
from pathlib import Path

args = sys.argv[1:]
with open(os.environ["STUB_LOG"], "a", encoding="utf-8") as handle:
    handle.write(json.dumps(args, ensure_ascii=False) + "\n")
if "FAIL" in Path(args[1]).name:
    sys.exit(3)
Path(args[2]).write_bytes(b"stub")
sys.exit(0)
