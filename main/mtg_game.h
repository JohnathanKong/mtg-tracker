#pragma once
#include <cstdint>
#include "mtg_icon_ids.h"
#include "mtg_scroll.h"
#include "mtg_protocol.h"
#include "mtg_emblems.h"

// Life and commander damage are permanent. Casts and Deaths are optional
// bottom trackers, paginated two at a time.
enum class MtgScreen : uint8_t { Dashboard, ChooseDeck, EditCounters, StatusPanel };
enum class MtgCounter : uint8_t { Life, Poison, Rad, Damage, Casts, Deaths, Dynamic, CommanderDamage };

struct MtgTile {
    char label[36]{};
    int value = 0;
    uint8_t accent = 0;
    mtg_icons::Icon icon = mtg_icons::Icon::Custom;
    bool selected = false;
    uint32_t customIcon = 0;
};
struct MtgMenuChoice {
    char label[36]{};
    mtg_icons::Icon icon = mtg_icons::Icon::Custom;
    bool checked = false;
    uint32_t customIcon = 0;
};
struct MtgEffectRow {
    char label[36]{};
    uint32_t customIcon=0;
    int builtin=-1;
    bool active=false;
};
struct MtgEffectBadge {
    uint32_t customIcon=0;
    int builtin=-1;
};

struct MtgDeckPreview {
    char id[mtg_protocol::kMaxTextBytes+1]{},name[64]{};
};

struct MtgGameView {
    MtgScreen screen = MtgScreen::Dashboard;
    MtgCounter selected = MtgCounter::Life;
    int life = 40, poison = 0, rad = 0, damage = 0, casts = 0, deaths = 0;
    // Temporary signed net change for the selected counter, not saved to NVS.
    bool deltaVisible = false;
    int deltaValue = 0;
    uint8_t activeEffects = 0; // Monarch, City's Blessing, unlimited hand size.
    int effectScrollPx=0,effectTotalRows=3,effectRowCount=0;
    int customActiveCount=0,activeBadgeCount=0;
    MtgEffectRow effectRows[mtg_emblems::kVisibleRows]{};
    MtgEffectBadge activeBadges[3]{};
    bool lost=false,dimmed=false;
    uint32_t elapsedMinutes=0;
    int batteryPercent = -1;   // Estimated percent, -1 unknown, -2 USB supply.
    int deckIndex = 0, deckCount = 0;
    bool menuSaved=false;
    int menuDirection=0; // Knob direction, including wraparound.
    MtgDeckPreview menuNeighbors[2]{}; // Previous and next, read-only prefetch hints.
    char deckName[64]{};
    char commander[64]{};
    char deckId[mtg_protocol::kMaxTextBytes+1]{};
    bool hasArtwork = false;
    uint32_t artworkRevision = 0;

    int page = 0, pageCount = 1;
    int tileCount = 0;
    MtgTile tiles[4]{};
    // Touch-controlled horizontal carousel. The offset is in physical pixels
    // and updates while the finger moves, not just when it is released.
    bool dragActive = false;
    int dragOffsetPx = 0;
    int dragTargetPage = -1;
    int dragTileCount = 0;
    MtgTile dragTiles[2]{};
    int damagePlayers = 3;
    int damagePage = 0;
    int damagePageCount = 1;
    int damageValues[3]{};
    int damageIndices[3]{};
    int selectedDamage = -1;
    // Live horizontal swipe of the independent commander-damage carousel.
    bool damageDragActive = false;
    int damageDragOffsetPx = 0;
    int damageDragTargetPage = -1;
    int damageDragIndices[3]{};
    int damageDragValues[3]{};
    // Edit Counters is a pixel-scrolled list, not paginated rows.
    // Scroll position is updated continuously during touch and inertia.
    int editScrollPx = 0;
    int editMaxScrollPx = 0;
    int editTotalRows = 0;
    int editFirstRow = 0;
    int editRowOffsetPx = 0;
    int selectedTrackerCount = 0;
    int choiceCount = 0;
    MtgMenuChoice choices[mtg_scroll::kVisibleRows]{};
};

void mtg_game_start();
void mtg_game_reload_decks(); // Notify after verified profile and artwork sync
