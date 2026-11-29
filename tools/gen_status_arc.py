#!/usr/bin/env python3
"""Install the approved native 222x25 horizontal status bar."""
from pathlib import Path
import hashlib
import sys
import zlib

root = Path(__file__).resolve().parents[1]
raw = zlib.decompress((root / "assets/status_arc.rgba.zlib").read_bytes())
assert len(raw) == 222 * 25 * 4
assert hashlib.sha256(raw).hexdigest() == "548ad5703e3e0c8f6ed7c033d6cc533377f6b59a6512e315e01644a7dfa04090"
output = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "main"
output.mkdir(parents=True, exist_ok=True)
(output / "status_arc.rgba").write_bytes(raw)
