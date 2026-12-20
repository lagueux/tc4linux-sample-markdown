#!/usr/bin/env bash
# Generates docs/oversize.md (> 4 MiB) on demand for truncation UAT without
# bloating the committed fixture archive.
set -euo pipefail

dir="$(cd "$(dirname "$0")" && pwd)"
out="$dir/docs/oversize.md"

python3 - "$out" <<'PY'
import sys
from pathlib import Path

target = Path(sys.argv[1])
target.parent.mkdir(parents=True, exist_ok=True)
chunk = (
    "## Oversize Section\n\n"
    "This line exercises the 4 MiB preview cap and UTF-8 boundary truncation: "
    "café € 日本語.\n\n"
)
target_bytes = (4 * 1024 * 1024) + (512 * 1024)
repeats = (target_bytes // len(chunk.encode("utf-8"))) + 1
with target.open("wb") as fh:
    fh.write(b"# Oversize Markdown Document\n\n")
    encoded = chunk.encode("utf-8")
    for _ in range(repeats):
        fh.write(encoded)
print(f"Generated {target} ({target.stat().st_size} bytes)")
PY
