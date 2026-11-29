from pathlib import Path
import hashlib
import unittest
import zlib
import tempfile
import subprocess
import sys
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
    def test_corrected_aperture(self):
        with tempfile.TemporaryDirectory() as output:
            subprocess.check_call([sys.executable,str(ROOT/"tools/gen_main_menu.py"),output])
            clean=(Path(output)/"main_menu.bin").read_bytes()
        self.assertEqual(hashlib.sha256(clean).hexdigest(),"dcda8b16d7a1c0a4cddd596b1ec848d5c7da99c3a707d6545ba0334a1770327e")
        n=360*360
        original=zlib.decompress((ROOT/"assets/main_menu.bin.zlib").read_bytes())
        for i in range(2):
            self.assertEqual(clean[i*3*n:(i*3+2)*n],original[i*3*n:(i*3+2)*n])
            a=clean[(i*3+2)*n:(i*3+3)*n]
            self.assertEqual(a[100*360+39],0)
            self.assertEqual(a[100*360+180],0)
            self.assertEqual(a[40*360+180],255)
            self.assertEqual(a[275*360+180],255)
    def test_cached_slide(self):
        code=(ROOT/"main/mtg_display.cpp").read_text()
        frame=code.split("void drawCachedMenuFrame(",1)[1].split("void drawMenuPosition(",1)[0]
        self.assertIn("mtg_menu_slide::copySpan",frame)
        self.assertNotIn("aaText(",frame)
        self.assertNotIn("loadArtFor(",frame)
        self.assertNotIn("kMenuSlideFrames",code)
        self.assertIn("presentRows(gMenuTop,gMenuBottom)",code)
    def test_vertical_transfer_order(self):
        code=(ROOT/"main/mtg_display.cpp").read_text()
        vertical=code.split("bool presentUpwardFrame(int top)",1)[1].split("struct DirtyRows",1)[0]
        self.assertEqual(vertical.count("esp_lcd_panel_draw_bitmap("),1)
        self.assertIn("gNavIncoming",vertical)
        self.assertEqual(vertical.count("xSemaphoreTake("),1)
        self.assertNotIn("presentRows(",vertical)
        self.assertNotIn("for(",vertical)
        self.assertIn("ioConfig.trans_queue_depth = 2",code)
        self.assertEqual(code.count("if(!presentUpwardFrame(top)) break;"),1)
        self.assertIn("mtg_menu_slide::upwardOverlay(",code)
        self.assertNotIn("mtg_menu_slide::upward(",code)
        self.assertIn("if(!gNavSliding &&",code)
        self.assertIn("const bool animate=!gNavSliding",code)
        self.assertIn("const bool full=gNavSliding",code)
        self.assertIn("prefetchMenuNeighbor(snapshot.game)",code)
    def test_menu_touch_routes_through_dial(self):
        g=(ROOT/"main/mtg_game.cpp").read_text()
        release=g.split("if (!currentlyDown && down && !holdTriggered)",1)[1]
        menu=release.split("} else if (gView.screen==MtgScreen::Dashboard",1)[0]
        self.assertIn("mtg_ui::menuSwipeDirection(dx,dy)",menu)
        self.assertIn("if(deckDirection) knobStep(deckDirection)",menu)
        self.assertIn("else if(mtg_ui::menuTapGesture",menu)
        self.assertNotIn("selectDeck(",menu)
        self.assertIn("touchStartScreen==MtgScreen::ChooseDeck",menu)
        knob=g.split("void knobStep(",1)[1].split("void swipe(",1)[0]
        self.assertIn("previewDeck(mtg_ui::nextMenuDeck",knob)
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
