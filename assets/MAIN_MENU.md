# Approved main menu
Two native 360×360 RGB565 + alpha shells are extracted from the approved
side-by-side concept. Header, gold rim, deck plaque and button artwork are
retained. The sample dragon and name are removed; the actual synced deck art,
name and library index are rendered live. Rotate the knob to change the
preview, with a horizontal slide; the buttons and frame stay fixed.
Existing valid legacy saved games are treated as saved, since the old firmware
automatically wrote state when a deck was selected. Browsing no longer creates
state. Start New Game applies per-deck defaults; Cancel resumes the saved game.
No dashboard or Edit Counters art assets were changed.

The artwork aperture alpha is refined at generation time to remove the sample dragon fringe. Synced art is a single cover crop; deck slide advances through ten presented frames after loading the incoming image. Menu detents use the existing counter pulse decoder plus a 40ms menu-only settling interval.
