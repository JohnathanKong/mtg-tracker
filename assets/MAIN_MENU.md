# Approved main menu
Two native 360×360 RGB565 + alpha shells retain the approved header, gold rim,
deck plaque and conditional button artwork. Uploaded art is cropped to fill
the aperture; the deck name and library index are rendered live.

## Navigation
Swipe upward from the dashboard's lower area to open the menu as a rising
overlay. The dashboard remains stationary underneath, pixel-for-pixel; the
menu covers it progressively from the bottom. Only covered LCD rows are
transferred, bottom first. A single navigation renderer owns the transition.
No static menu is presented ahead of it. Boot opens the menu directly.
The 180 ms animation uses elapsed time and frame skipping. If the optional
PSRAM navigation buffers cannot be allocated, the menu opens statically.

## Deck selection
The knob uses the same completed-detent events as gameplay counters, with no
extra menu delay. Horizontal deck slides use 180 ms elapsed-time easing,
cached art and title coverage, fixed menu chrome, and clipped transfers.
Both button layouts are cached at startup. Four bounded PSRAM content slots
support adjacent-deck prefetch during idle time; visible artwork reads do
not disturb the gameplay art cache. Browsing never creates or writes games.

## Game state
Existing valid legacy saves count as saved games. Start New Game restores
per-deck configured defaults. Cancel resumes a saved game. No dashboard or
Edit Counters art assets are changed.
