"""Native art and independent rendering checks."""
from pathlib import Path
import unittest
import zlib
import hashlib

ROOT=Path(__file__).resolve().parents[1]
class StatusArcTests(unittest.TestCase):
    def test_approved_strip(self):
        data=zlib.decompress((ROOT/"assets/status_arc.rgba.zlib").read_bytes())
        self.assertEqual(len(data),360*72*4)
        self.assertEqual(hashlib.sha256(data).hexdigest(),"d684d69fec37d9c9a97cf73b8ad72cab08b6e913ce8ea58757fb58cead54c7cd")
        self.assertEqual(data[3],0)
        self.assertGreater(data[(20*360+180)*4+3],200)
    def test_separate_overlay(self):
        code=(ROOT/"main/mtg_display.cpp").read_text()
        self.assertIn("drawStatusArc(snapshot.game);",code)
        self.assertIn("assetBlit(statusArcAsset,0,0,360,mtg_ui::kStatusArcHeight)",code)
        self.assertIn('if(percent<0) std::snprintf(label,sizeof(label),"--%%")',code)

if __name__=="__main__":
    unittest.main()
