#!/usr/bin/env python3
"""Install image-generated, independently layered MTG HUD art at native size.

Run: python3 tools/gen_ui_assets.py main

This deliberately contains *no shape drawing*. The transparent gilded art
comes from source image-generation PNGs, cropped/masked/downsampled during
art-pack preparation, then shipped as exact 360px RGBA8888 sprites.
Firmware builds extract those sprites with no scaling. A localized
background-only repair removes residual outlines from empty tracker slots;
all independent counter sprites and other chrome pixels stay unchanged.
"""
from __future__ import annotations
import hashlib
import json
import pathlib
import struct
import sys
import zipfile
import zlib

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
PACK = ROOT / 'assets' / 'mtg_ornate_firmware_assets.zip'
SIZES = {
    'hud_chrome': (360, 360),
    'player_normal': (87, 44),
    'player_selected': (87, 44),
    'counter_teal': (88, 32),
    'counter_brass': (88, 32),
    'counter_teal_selected': (88, 32),
    'counter_brass_selected': (88, 32),
    'pencil': (47, 32),
    'editor': (288, 244),
    'editor_row_checked': (250, 39),
    'editor_row_unchecked': (250, 39),
    'checkbox_checked': (20, 20),
    'checkbox_unchecked': (20, 20),
    'icon_poison': (18, 21),
    'icon_experience': (24, 21),
}


def png_bytes(rgba: bytes, w: int, h: int) -> bytes:
    """Produce a QA-only PNG using Python stdlib (not embedded in firmware)."""
    def chunk(kind: bytes, payload: bytes) -> bytes:
        body = kind + payload
        return struct.pack('!I', len(payload)) + body + struct.pack('!I', zlib.crc32(body) & 0xffffffff)
    raw = b''.join(b'\0' + rgba[y*w*4:(y+1)*w*4] for y in range(h))
    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('!2I5B', w, h, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


# The original source art contained two gold pill buttons. Earlier
# extraction removed their main shapes but retained faint edge pixels.
# Mask their complete antialiased envelopes, not the Edit pencil or trim.
def optional_pill_mask(x: int, y: int) -> bool:
    if not (262 <= y <= 298 and 57 <= x <= 247):
        return False
    # Twice-pixel coordinates avoid floating point boundary differences.
    radius = 37
    for left, right in ((57, 150), (150, 247)):
        cx = min(max(2*x, 2*left+radius), 2*right-radius)
        if (2*x-cx)**2 + (2*y-560)**2 <= radius**2:
            return True
    return False


def clean_optional_pill_background(raw: bytes) -> bytes:
    """Reconstruct only the two ghosted slots from adjacent base pixels.

    Discrete harmonic inpainting extends the actual surrounding RGBA
    background smoothly through each slot. No gold silhouette, rectangular
    fill, external dependency, or modification of the approved source ZIP.
    """
    if len(raw) != 360*360*4:
        raise ValueError("Invalid HUD background size")
    # Work on a small crop, with untouched pixels as boundary conditions.
    left, top, width, height = 56, 261, 193, 39
    stride = width*4
    buf = [float(v) for y in range(top, top+height)
           for v in raw[(y*360+left)*4:(y*360+left+width)*4]]
    offsets = [((y-top)*width+x-left)*4
               for y in range(top+1, top+height-1)
               for x in range(left+1, left+width-1)
               if optional_pill_mask(x,y)]
    # Successive over-relaxation converges rapidly on this small capsule
    # region. The fixed surrounding pixels retain the painted gradients.
    # Initialize from nearest unmasked vertical boundary samples rather
    # than starting the solver with the old gold outlines in its interior.
    selected = set(offsets)
    for i in offsets:
        above, below = i-stride, i+stride
        while above in selected:
            above -= stride
        while below in selected:
            below += stride
        weight = (i-above)/(below-above)
        for c in range(4):
            buf[i+c] = buf[above+c]*(1-weight)+buf[below+c]*weight
    for _ in range(240):
        for i in offsets:
            for c in range(4):
                k = i+c
                average = (buf[k-4]+buf[k+4]+buf[k-stride]+buf[k+stride])*0.25
                buf[k] += 1.65*(average-buf[k])
    result = bytearray(raw)
    for i in offsets:
        y, x = divmod(i//4, width)
        dst = ((top+y)*360+left+x)*4
        result[dst:dst+4] = bytes(max(0,min(255,round(buf[i+c]))) for c in range(4))
    return bytes(result)


def main() -> None:
    output = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'main'
    output.mkdir(parents=True, exist_ok=True)
    if not PACK.is_file():
        raise FileNotFoundError(f'Artwork pack missing: {PACK}. Use the published repository asset pack.')
    with zipfile.ZipFile(PACK) as archive:
        meta = json.loads(archive.read('manifest.json'))
        dimensions = meta['dimensions']
        if set(dimensions) != set(SIZES):
            raise ValueError('Artwork manifest does not match the firmware sprite set')
        for name, (w, h) in SIZES.items():
            if tuple(dimensions[name]) != (w, h):
                raise ValueError(f'Incorrect dimensions for {name}: {dimensions[name]}')
            raw = archive.read(name + '.rgba')
            if len(raw) != w * h * 4:
                raise ValueError(f'Invalid {name} sprite size: {len(raw)} bytes')
            if name == 'hud_chrome':
                raw = clean_optional_pill_background(raw)
                (output / 'hud_chrome_preview.png').write_bytes(png_bytes(raw, w, h))
            (output / (name + '.rgba')).write_bytes(raw)
    print('Loaded 15 independent high-fidelity UI assets:',
          hashlib.sha256(PACK.read_bytes()).hexdigest()[:12])


if __name__ == '__main__':
    main()