#!/usr/bin/env python3
"""Extract the approved full-screen editor artwork at native 360px.

All ornament is sampled from the approved editor reference. The header aperture
has alpha for the deck's uploaded image. The old dashboard artwork is untouched.
Build-time extraction uses Python's standard library only.
"""
from pathlib import Path
import hashlib
import json
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / "assets" / "mtg_full_editor_assets.zip"
SIZES = {
    "full_editor": (360, 360),
    "full_editor_row": (269, 28),
    "full_editor_check_on": (20, 20),
    "full_editor_check_off": (20, 20),
    "full_editor_thumb": (9, 49),
}

def validate_font(raw):
    if raw[:5] != b"ELF1\x03":
        raise ValueError("Invalid editor font signature")
    p = 5
    for expected_size in (15, 12, 10):
        if raw[p:p+2] != bytes((expected_size, 95)):
            raise ValueError("Invalid editor font face")
        p += 2
        for _ in range(95):
            if p + 5 > len(raw):
                raise ValueError("Truncated editor glyph")
            w, h, _, _, advance = raw[p:p+5]
            if w > 24 or h > 24 or not 1 <= advance <= 24 or bool(w) != bool(h):
                raise ValueError("Invalid editor glyph metrics")
            p += 5 + w*h
            if p > len(raw):
                raise ValueError("Truncated editor glyph alpha")
    if p != len(raw):
        raise ValueError("Trailing editor font data")

def extract(output):
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(PACK) as z:
        meta = json.loads(z.read("manifest.json"))
        if meta["dimensions"] != {k: list(v) for k, v in SIZES.items()}:
            raise ValueError("Editor asset dimensions differ from approved geometry")
        for name, (w,h) in SIZES.items():
            raw = z.read(name+".rgba")
            if len(raw) != w*h*4 or hashlib.sha256(raw).hexdigest() != meta["sha256"][name]:
                raise ValueError("Invalid editor sprite: "+name)
            (output / (name+".rgba")).write_bytes(raw)
        font = z.read("full_editor_font.bin")
        if len(font) != meta["font_bytes"] or hashlib.sha256(font).hexdigest() != meta["sha256"]["full_editor_font"]:
            raise ValueError("Invalid editor font checksum")
        validate_font(font)
        (output / "full_editor_font.bin").write_bytes(font)
    print("Loaded approved full-screen editor art:", hashlib.sha256(PACK.read_bytes()).hexdigest()[:12])

if __name__ == "__main__":
    extract(sys.argv[1] if len(sys.argv)>1 else ROOT/"main")
