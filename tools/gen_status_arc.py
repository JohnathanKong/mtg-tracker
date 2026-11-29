#!/usr/bin/env python3
"""Extract native clean interiors from the original approved dashboard art."""
from pathlib import Path
import hashlib
import sys
import zlib
root = Path(__file__).resolve().parents[1]
raw = zlib.decompress((root / "assets/status_arc.rgba.zlib").read_bytes())
assert len(raw) == (93+99)*22*4
assert hashlib.sha256(raw).hexdigest() == "d53e59c66d07ce30112bee0f386cfbaf6a90b0937ad63451b2ddbd66060c18fc"
output = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "main"
output.mkdir(parents=True, exist_ok=True)
(output / "status_plaques.rgba").write_bytes(raw)
