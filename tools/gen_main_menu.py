#!/usr/bin/env python3
"""Install exact native RGB565+alpha menu shells from approved reference."""
from pathlib import Path
import hashlib
import sys
import zlib
root=Path(__file__).resolve().parents[1]
raw=zlib.decompress((root/"assets/main_menu.bin.zlib").read_bytes())
assert len(raw)==2*360*360*3
assert hashlib.sha256(raw).hexdigest()=="81e7ce9f62ac8e1a53c500b0b85ff92ce1d7cbbdefa589f4b2238b9063804e90"
output=Path(sys.argv[1]) if len(sys.argv)>1 else root/"main"
output.mkdir(parents=True,exist_ok=True)
(output/"main_menu.bin").write_bytes(raw)
