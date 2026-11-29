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

Menu performance: dedicated PSRAM caches hold both artwork strips and pre-rasterized title coverage. The stationary shell and aperture runs are prepared only when needed. Deck transitions use a 180ms elapsed-time clock after the first transfer, skip stale frames, and transfer only the moving band. New selections interrupt the old slide; battery-only updates do not redraw the menu. A low-memory device falls back to a static menu. The menu-only detent settling interval is unchanged.

Deck selection now consumes the same completed-detent events immediately as gameplay counters (no extra 40ms delay). The first presented horizontal frame already contains motion. The two cached deck contents can be reused when reversing direction. Dashboard-to-menu navigation uses cached RGB565 screens sliding upward; the menu enters from below, with elapsed-time frame skipping. Full-screen transfers are still required during this transition. If PSRAM allocation fails, the menu opens without animation.

Upward navigation uses bottom-first LCD bands for all composed transition frames; no separate static-menu transfer precedes it. Both immutable menu layouts are cached at initialization. Four bounded menu artwork/title slots allow the two adjacent decks to be prefetched during idle time. The active animation and pending input take priority over prefetch. Menu artwork reads are limited to 205 visible rows and do not disturb the gameplay artwork cache. Optional allocations degrade gracefully.
