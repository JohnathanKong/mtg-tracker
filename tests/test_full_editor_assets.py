"""Protect the approved dedicated editor artwork and its dynamic header."""
from pathlib import Path
import hashlib
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
class FullEditorTests(unittest.TestCase):
    def test_editor_native_art(self):
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([sys.executable, str(ROOT/"tools/gen_full_editor_assets.py"), tmp],
                           check=True, capture_output=True, timeout=120)
            p=Path(tmp)
            shell=(p/"full_editor.rgba").read_bytes()
            self.assertEqual(len(shell),360*360*4)
            def alpha(x,y): return shell[(y*360+x)*4+3]
            self.assertEqual(alpha(180,25),0) # artwork aperture
            self.assertEqual(shell[(25*360+180)*4:(25*360+180)*4+4],b"\0"*4)
            self.assertGreater(alpha(180,80),240) # fixed heading
            self.assertGreater(alpha(180,304),240) # fixed DONE
            self.assertGreater(alpha(180,8),240) # gilded outer rim
            self.assertEqual(len((p/"full_editor_row.rgba").read_bytes()),269*28*4)
            self.assertEqual(len((p/"full_editor_thumb.rgba").read_bytes()),9*49*4)
            self.assertNotEqual((p/"full_editor_check_on.rgba").read_bytes(),
                                (p/"full_editor_check_off.rgba").read_bytes())
            self.assertEqual(hashlib.sha256((p/"full_editor_font.bin").read_bytes()).hexdigest(),
                             "58bdfeaaed682d668857a85e27de974a15b313c6b3185b65f34859b5cb82742a")

    def test_editor_isolated_from_dashboard(self):
        display=(ROOT/"main/mtg_display.cpp").read_text()
        cmake=(ROOT/"main/CMakeLists.txt").read_text()
        for name in ("full_editor","full_editor_row","full_editor_check_on",
                     "full_editor_check_off","full_editor_thumb"):
            self.assertIn(f'"{name}.rgba"',cmake)
            self.assertIn(f'_binary_{name}_rgba_start',display)
        self.assertIn("drawFullEditor(view);",display)
        self.assertIn("if (a.screen != b.screen) return DirtyRows::full();",display)
        # The row is rasterized once at its native position, then clipped
        # and translated through the same cached-sprite path as the counters.
        rows=display.split("void drawEditDynamic(",1)[1].split("void drawFullEditor(",1)[0]
        self.assertIn("drawTrackerIcon(x+kIconX-kListLeft,rowY+2,choice.icon,choice.customIcon)",rows)
        self.assertIn("drawCachedSprite(gEditorSprites",rows)
        self.assertIn("gClipTop=kViewportTop;gClipBottom=kViewportBottom-1",rows)

if __name__=="__main__":
    unittest.main()
