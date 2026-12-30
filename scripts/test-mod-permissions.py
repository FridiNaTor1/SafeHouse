#!/usr/bin/env python3
"""The launcher's mod review names every permission the Sly 3 runtime knows, each in one line.

Compares launcher/editor/mod_review.h with the runtime's own checks. A permission that is added to the runtime only
would otherwise be shown to the player as a bare technical name.
"""
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
name = re.compile(r'"([a-z]+(?:\.[a-z]+)+\.?|[a-z]+\.)"')
files = {".json", ".glb", ".wav", ".png", ".wasm", ".h", ".txt", ".slyn"}

runtime = set()
for file in ("Sly3-Release/runtime/command_rights.h", "Sly3-Release/runtime/library_reader.h", "Sly3-Release/guest_package.h"):
    for line in (root / file).read_text(encoding="utf-8").splitlines():
        if line.lstrip().startswith("#include"):
            continue
        runtime |= {n for n in name.findall(line) if Path(n.rstrip(".")).suffix not in files}
runtime -= {"runtime.basic", "ui.canvas-only"}   # (every package; no permission)
prefixes = {n for n in runtime if n.endswith(".")}   # "behavior.", "services.call."
runtime -= prefixes

text = (root / "launcher/editor/mod_review.h").read_text(encoding="utf-8")
table = text[text.index("abilities = {"):text.index("return abilities;")]
shown = [n for n in name.findall(table)]

errors = [f"not in the review: {n}" for n in sorted(runtime - set(shown))]
errors += [f"twice in the review: {n}" for n in sorted({n for n in shown if shown.count(n) > 1})]
errors += [f"unknown to the runtime: {n}" for n in sorted(set(shown) - runtime) if not n.startswith(tuple(prefixes))]
if len(runtime) < 40 or prefixes != {"behavior.", "services.call."}:
    errors.append(f"the runtime's permissions were not found ({len(runtime)}, {sorted(prefixes)})")
print("\n".join(errors) if errors else f"mod permissions: {len(runtime)} known, all shown")
sys.exit(bool(errors))
