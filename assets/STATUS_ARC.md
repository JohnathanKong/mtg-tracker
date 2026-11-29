# Approved top arc

The status arc is a separate native 360 x 72 RGBA asset extracted from the
approved image reference. The sample clock, battery and effect symbols are
removed; dynamic values and small status icons are composited by the firmware.
The main HUD and Edit Counters asset packs have not been modified.

Three built-in effects are persisted per deck, reset for a new game, and toggled
from a downward swipe beginning on the left arc. The panel is a functional
provisional UI, not the final artwork. Emblem definitions and icon synchronization
will be a separate implementation. The battery field intentionally shows an
unknown value until a battery-specific measurement is validated on hardware.
The local clock is synchronized through the optional MTG1 TIME capability; it
does not imply a battery-backed RTC or automatic timezone/DST tracking.
