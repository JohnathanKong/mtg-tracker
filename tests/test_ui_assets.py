"""Validate the two flash-embedded UI resources without third-party packages."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

MAIN = Path(__file__).resolve().parents[1] / "main"


def decode_block(src: bytes, output_bytes: int) -> bytes:
    out = bytearray()
    p = 0
    while p < len(src):
        token = src[p]
        p += 1
        literal = token >> 4
        if literal == 15:
            while True:
                if p == len(src):
                    raise AssertionError("LZ4 literal length truncated")
                n = src[p]
                p += 1
                literal += n
                if n != 255:
                    break
        assert p + literal <= len(src), "LZ4 overread"
        out.extend(src[p:p + literal])
        p += literal
        assert len(out) <= output_bytes, "LZ4 buffer overflow"
        if p == len(src):
            break
        assert p + 2 <= len(src), "LZ4 distance truncated"
        offset = src[p] + src[p + 1] * 256
        p += 2
        assert 0 < offset <= len(out), "LZ4 offset invalid"
        length = token & 15
        if length == 15:
            while True:
                assert p < len(src), "LZ4 match length truncated"
                n = src[p]
                p += 1
                length += n
                if n != 255:
                    break
        length += 4
        assert len(out) + length <= output_bytes, "LZ4 match overflow"
        for _ in range(length):
            out.append(out[-offset])
    assert len(out) == output_bytes, f"{len(out)} != {output_bytes}"
    return bytes(out)


class EmbeddedUiTests(unittest.TestCase):
    def test_native_layers_generated_independently(self):
        script = MAIN.parent / "tools" / "gen_ui_assets.py"
        expected = {
            "hud_chrome": (360, 360),
            "player_normal": (87, 44),
            "player_selected": (87, 44),
            "counter_teal": (88, 32),
            "counter_brass": (88, 32),
            "counter_teal_selected": (88, 32),
            "counter_brass_selected": (88, 32),
            "pencil": (47, 32),
            "editor": (288, 244),
            "editor_row_checked": (250, 39),
            "editor_row_unchecked": (250, 39),
            "checkbox_checked": (20, 20),
            "checkbox_unchecked": (20, 20),
            "icon_poison": (18, 21),
            "icon_experience": (24, 21),
        }
        with tempfile.TemporaryDirectory() as temp:
            subprocess.run([sys.executable, str(script), temp],
                           capture_output=True, check=True, timeout=120)
            assets = {}
            for name, (width, height) in expected.items():
                raw = (Path(temp) / (name + ".rgba")).read_bytes()
                self.assertEqual(len(raw), width * height * 4, name)
                assets[name] = raw
            # The cleanup changes only the two optional pill envelopes,
            # never the original rim, decorations, pencil or live sprites.
            import importlib.util
            import zipfile
            spec = importlib.util.spec_from_file_location("gen_ui_assets", script)
            generator = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(generator)
            with zipfile.ZipFile(generator.PACK) as pack:
                original = pack.read("hud_chrome.rgba")
                for name, raw in assets.items():
                    if name != "hud_chrome":
                        self.assertEqual(raw, pack.read(name+".rgba"), name)
            base = assets["hud_chrome"]
            for y in range(360):
                for x in range(360):
                    if not generator.optional_pill_mask(x,y):
                        i = (y*360+x)*4
                        self.assertEqual(base[i:i+4],original[i:i+4],(x,y))
            # No user art or baked sample numbers in the fixed chrome.
            self.assertEqual(base[(25*360+180)*4+3], 0)
            self.assertGreater(base[(275*360+180)*4+3], 190)
            self.assertGreater(base[(8*360+180)*4+3], 40)
            self.assertNotEqual(assets["counter_teal"], assets["counter_brass"])
            self.assertNotEqual(assets["counter_teal"], assets["counter_teal_selected"])
            self.assertNotEqual(assets["player_normal"], assets["player_selected"])
            self.assertNotEqual(assets["editor_row_checked"],
                                assets["editor_row_unchecked"])
            self.assertNotEqual(assets["checkbox_checked"],
                                assets["checkbox_unchecked"])
            self.assertTrue((Path(temp)/"hud_chrome_preview.png").read_bytes()
                            .startswith(b"\x89PNG\r\n\x1a\n"))

    def test_optional_pill_ghost_removal(self):
        import importlib.util
        script = MAIN.parent / "tools" / "gen_ui_assets.py"
        spec = importlib.util.spec_from_file_location("gen_ui_assets", script)
        generator = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(generator)
        # Synthetic golden ghosts over a constant green background.
        background = bytes((7,30,24,255))
        raw = bytearray(background * (360*360))
        for y in range(262,299):
            for x in range(57,248):
                if generator.optional_pill_mask(x,y):
                    i = (y*360+x)*4
                    raw[i:i+4] = bytes((220,175,60,255))
        clean = generator.clean_optional_pill_background(bytes(raw))
        self.assertEqual(clean,background*(360*360))
        self.assertFalse(generator.optional_pill_mask(250,280))
        self.assertFalse(generator.optional_pill_mask(180,255))
        self.assertFalse(generator.optional_pill_mask(180,310))

    def test_esp_idf_embedded_asset_symbols(self):
        # ESP-IDF strips generated/ from each object basename when producing
        # its embedded assembly. A previous linker failure used the directory
        # prefix in the external symbol names.
        source = (MAIN / "mtg_display.cpp").read_text()
        cmake = (MAIN / "CMakeLists.txt").read_text()
        names = (
            "hud_chrome", "player_normal", "player_selected",
            "counter_teal", "counter_brass", "counter_teal_selected",
            "counter_brass_selected", "pencil",
            "checkbox_checked", "checkbox_unchecked",
        )
        for name in names:
            self.assertIn(f'"{name}.rgba"', cmake)
            self.assertIn(f'_binary_{name}_rgba_start', source)
            self.assertNotIn(f'_binary_generated_{name}_rgba_start', source)
        for retired in ("editor","editor_row_checked","editor_row_unchecked",
                        "icon_poison","icon_experience"):
            self.assertNotIn(f'"{retired}.rgba"',cmake)
            self.assertNotIn(f'_binary_{retired}_rgba_start',source)

    def test_tracker_icons(self):
        import re
        from xml.etree import ElementTree as ET
        ids = ["poison","rad","commander_deaths","experience","energy","treasures","storm","tickets","speed","ring","dungeon","monarch","initiative","citys_blessing","day_night","emblems","mana_pool","turn","custom","mana_blue","mana_red","mana_green","mana_black","mana_white","commander_casts"]
        colors = ["#B6CE81","#E4CF58","#F5E3B5","#62DCD9","#F2CE65","#DAB35C","#A9C9F4","#E5A36B","#F0A76B","#E9C363","#C0B9B0","#E9C363","#D87F76","#F4DA90","#B7BCEB","#BD9BE8","#94C9ED","#DDC69A","#C2C6CE","#7CC6F5","#F48670","#87D495","#C5BDDD","#FFF0C7","#F5E3B5"]
        header = (MAIN / "mtg_icon_assets.h").read_text()
        catalog = (MAIN / "mtg_icon_ids.h").read_text()
        blocks = re.findall(r"// (\w+): [^\n]+\n    \{(\d+),(\d+),(\d+), \{([\s\S]*?)\n    \}\},", header)
        self.assertEqual([b[0] for b in blocks], ids)
        masks = set()
        for (name, r, g, b, raw), color in zip(blocks, colors):
            alpha = tuple(map(int, re.findall(r"\d+", raw)))
            self.assertEqual(len(alpha), 24 * 24)
            self.assertEqual(max(alpha), 255)
            self.assertGreater(sum(a > 0 for a in alpha), 60)
            self.assertTrue(any(0 < a < 255 for a in alpha))
            self.assertNotIn(alpha, masks)
            masks.add(alpha)
            self.assertEqual("#%02X%02X%02X" % (int(r),int(g),int(b)), color)
            source = MAIN.parent / "assets" / "tracker_icons" / (name + ".svg")
            self.assertEqual(ET.parse(source).getroot().attrib["stroke"], color)
            if name != "custom":
                self.assertIn('id == "' + name + '"', catalog)
        game = (MAIN / "mtg_game.cpp").read_text()
        active_catalog = game.split("const CounterDef kCatalog[] = {", 1)[1].split("};", 1)[0]
        for retired in ("tickets","dungeon","initiative","monarch","citys_blessing","emblems","mana_pool"):
            self.assertNotIn('"' + retired + '"', active_catalog)
        for commander in ("commander_casts","commander_deaths"):
            self.assertIn('"' + commander + '"', active_catalog)
        for mana in ("mana_blue","mana_red","mana_green","mana_black","mana_white"):
            self.assertIn('"' + mana + '"', active_catalog)
        self.assertEqual(game.count("tile.icon = mtg_icons::fromId(entry.id)"), 2)
        self.assertIn("choice.icon = mtg_icons::fromId(definition.id)", game)

    def test_antialiased_serif_glyphs(self):
        content = (MAIN / "ui_font_atlas.lz4").read_bytes()
        declared = struct.unpack_from("<I", content)[0]
        glyphs = decode_block(content[4:], declared)
        self.assertEqual(glyphs[:4], b"MFA1")
        self.assertEqual(glyphs[4], 3)
        offset = 5
        # Preserve the exact smaller ExtraBold faces, and restore only
        # the original large Noto Serif Display Bold Life face.
        expected_face_crc = (0xa68e8e70, 0x18bd6fb3, 0xec50485c)
        for face in range(3):
            face_start = offset
            size, count = glyphs[offset:offset + 2]
            offset += 2
            self.assertGreater(size, 0)
            self.assertGreaterEqual(count, 12)
            codes = []
            for _ in range(count):
                code, width, height, left, top, advance = struct.unpack_from("<BBBbbB", glyphs, offset)
                offset += 6
                codes.append(code)
                self.assertGreater(advance, 0)
                if code == ord("4"):
                    # Thin display-serif diagonals vanished on the OLED.
                    # Ensure the upper-left diagonal has useful opacity
                    # without enlarging the existing character cell.
                    self.assertEqual((width, height, advance),
                                     [(7, 9, 7), (11, 14, 11),
                                      (26, 34, 26)][face])
                    packed = glyphs[offset:offset + (width * height + 1) // 2]
                    coverage = [v for byte in packed for v in (byte >> 4, byte & 15)]
                    if face < 2:
                        for y in range(height // 4, height // 2):
                            self.assertGreaterEqual(
                                max(coverage[y * width:y * width + width // 2]), 9)
                offset += (width * height + 1) // 2
                self.assertLessEqual(offset, len(glyphs))
            self.assertIn(ord("0"), codes)
            self.assertIn(ord("+"), codes)
            self.assertEqual(zlib.crc32(glyphs[face_start:offset]),
                             expected_face_crc[face])
        self.assertEqual(offset, len(glyphs))


if __name__ == "__main__":
    unittest.main()
