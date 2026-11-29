from pathlib import Path
import hashlib
import unittest
import zlib
ROOT=Path(__file__).resolve().parents[1]
class MainMenuTests(unittest.TestCase):
    def test_native_art(self):
        raw=zlib.decompress((ROOT/"assets/main_menu.bin.zlib").read_bytes())
        n=360*360
        self.assertEqual(len(raw),6*n)
        self.assertEqual(hashlib.sha256(raw).hexdigest(),"81e7ce9f62ac8e1a53c500b0b85ff92ce1d7cbbdefa589f4b2238b9063804e90")
        for i in range(2):
            a=raw[(i*3+2)*n:(i*3+3)*n]
            self.assertEqual(a[120*360+180],0)
            self.assertEqual(a[40*360+180],255)
            self.assertEqual(a[275*360+180],255)
    def test_menu_isolation(self):
        g=(ROOT/"main/mtg_game.cpp").read_text()
        preview=g.split("void previewDeck(",1)[1].split("void openMainMenu(",1)[0]
        self.assertNotIn("writeState()",preview)
        self.assertNotIn("loadState(",preview)
        self.assertIn("hasSavedGame(deck.id)",preview)
        self.assertIn("startingValue(deck,\"life\")",g)
        self.assertIn("mtg_tracker_order::reset(gTrackers,gHiddenTrackers",g)
        self.assertIn("MtgGameView fresh{}",g)
        self.assertIn("selectDeck(gView.deckIndex,true)",g)
        self.assertIn("selectDeck(gView.deckIndex,false)",g)
if __name__=="__main__":
    unittest.main()
