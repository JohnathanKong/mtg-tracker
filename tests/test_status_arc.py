"""Verify isolated plaque interiors and tap-only effect picker."""
from pathlib import Path
import unittest
import zlib
import hashlib
ROOT=Path(__file__).resolve().parents[1]
class StatusPlaquesTests(unittest.TestCase):
    def test_plaque_interiors(self):
        data=zlib.decompress((ROOT/"assets/status_arc.rgba.zlib").read_bytes())
        self.assertEqual(len(data),(93+99)*22*4)
        self.assertEqual(hashlib.sha256(data).hexdigest(),"d53e59c66d07ce30112bee0f386cfbaf6a90b0937ad63451b2ddbd66060c18fc")
    def test_tap_only(self):
        code=(ROOT/"main/mtg_display.cpp").read_text()
        self.assertIn("drawStatusPlaques(snapshot.game);",code)
        self.assertNotIn("drawStatusArc(",code)
        self.assertNotIn("clockMinute",code)
        game=(ROOT/"main/mtg_game.cpp").read_text()
        self.assertIn("if (mtg_ui::contains(mtg_ui::kEffectsPlaque,x,y))",game)
        self.assertNotIn("statusPullGesture",game)
        self.assertIn("if (mtg_ui::contains(mtg_ui::kBatteryPlaque,x,y)) return;",game)
if __name__=="__main__":
    unittest.main()
