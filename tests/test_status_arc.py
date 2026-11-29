"""Native flat status bar asset and gesture-only rendering checks."""
from pathlib import Path
import unittest
import zlib
import hashlib

ROOT=Path(__file__).resolve().parents[1]
class StatusArcTests(unittest.TestCase):
    def test_approved_strip(self):
        data=zlib.decompress((ROOT/"assets/status_arc.rgba.zlib").read_bytes())
        self.assertEqual(len(data),222*25*4)
        self.assertEqual(hashlib.sha256(data).hexdigest(),"548ad5703e3e0c8f6ed7c033d6cc533377f6b59a6512e315e01644a7dfa04090")
        self.assertGreater(data[(12*222+111)*4+3],200)
    def test_separate_overlay(self):
        code=(ROOT/"main/mtg_display.cpp").read_text()
        self.assertIn("drawStatusArc(snapshot.game);",code)
        bar=code.split("void drawStatusArc(",1)[1].split("void drawQuickEffects(",1)[0]
        self.assertIn("assetBlit(statusArcAsset,r.x,r.y,r.w,r.h)",bar)
        self.assertNotIn("if(!view.activeEffects)",bar)
        self.assertIn('if(percent<0) std::snprintf(label,sizeof(label),"--%%")',code)
        game=(ROOT/"main/mtg_game.cpp").read_text()
        self.assertIn("if (mtg_ui::statusPullAt(x,y)) return;",game)

if __name__=="__main__":
    unittest.main()
