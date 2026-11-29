#!/usr/bin/env python3
"""Install the separately extracted, approved 360px curved status bar."""
from pathlib import Path
import hashlib
import sys
import zlib

root = Path(__file__).resolve().parents[1]
raw = zlib.decompress((root / "assets/status_arc.rgba.zlib").read_bytes())
assert len(raw) == 360 * 72 * 4
assert hashlib.sha256(raw).hexdigest() == "d684d69fec37d9c9a97cf73b8ad72cab08b6e913ce8ea58757fb58cead54c7cd"
output = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "main"
output.mkdir(parents=True, exist_ok=True)
(output / "status_arc.rgba").write_bytes(raw)
