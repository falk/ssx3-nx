"""Write a translation-only configuration with SSX3NX's observed indirect calls."""
import json
from pathlib import Path

root = Path(__file__).resolve().parents[2]
seeds = json.loads((root / "analysis/icall_seeds.json").read_text())
print("""[xbe]
title = 0x4541003C
entry = 0x181AD2
partitions = 77
code_sections = [".text", "D3D", "D3DX", "XGRPH", "DSOUND", "XPP"]

[functions]""")
for address in sorted({int(item["start"], 16) for item in seeds}):
    print(f'0x{address:08X} = "indirect_{address:08X}"')
