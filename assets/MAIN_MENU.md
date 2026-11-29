# Approved main menu
Two native 360×360 RGB565 + alpha shells retain the approved header, gold rim,
deck plaque and conditional button artwork. Uploaded art is cropped to fill
the aperture; the deck name and library index are rendered live.

## Navigation
Swipe upward from the dashboard's lower area to open the menu as a rising
overlay. The dashboard remains stationary underneath, pixel-for-pixel; the
menu covers it progressively from the bottom. Each animation frame sends
the covered region as one logical LCD window, using the immutable cached
menu as the color source. The SPI driver splits that transfer into bounded
DMA chunks and signals completion at the end. No independent strip redraws
or static-menu transfer occur during navigation. Queue depth is limited
to two chunks to bound internal DMA bounce-buffer usage. Boot opens the
menu directly. The LCD has no established atomic frame-swap guarantee.
The 180 ms animation uses elapsed time and frame skipping. If the optional
PSRAM navigation buffers cannot be allocated, the menu opens statically.

## Deck selection
The knob uses the same completed-detent events as gameplay counters, with no
extra menu delay. Swiping left or right selects the next or previous deck
on finger release through the same dial-selection path, including wraparound.
A clear horizontal movement of more than 42 pixels is required; a drag
cannot become a Start New Game or Cancel tap. Horizontal deck slides use
180 ms elapsed-time easing,
cached art and title coverage, fixed menu chrome, and clipped transfers.
Both button layouts are cached at startup. Four bounded PSRAM content slots
support adjacent-deck prefetch during idle time; visible artwork reads do
not disturb the gameplay art cache. Browsing never creates or writes games.

## Game state
Existing valid legacy saves count as saved games. Start New Game restores
per-deck configured defaults. Cancel resumes a saved game. No dashboard or
Edit Counters art assets are changed.
