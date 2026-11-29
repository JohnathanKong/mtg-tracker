// Off-line Commander game session + deck selector for the Waveshare S3 knob.
// Clockwise GPIO8 and counterclockwise GPIO7 are *direction pulses*, not
// quadrature. This board's measured pinout is in the README references.
// Touch CST816D uses I2C (SDA11/SCL12, 0x15). Coordinates match the LCD.
//
// Session counters are persisted per deck in NVS (not wiped by deck sync).
// Each input callback updates state; display rendering happens on another task.

#include "mtg_game.h"
#include "mtg_ui_geometry.h"
#include "mtg_scroll.h"
#include "mtg_display.h"
#include "mtg_rotary.h"
#include "mtg_delta.h"
#include "mtg_battery.h"
#include "mtg_tracker_order.h"
#include "mtg_protocol.h"
#include "mtg_emblems.h"
#include "mtg_damage_life.h"
#include "mtg_session.h"

#include <algorithm>
#include <cmath>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "cJSON.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace {
constexpr char kTag[] = "mtg_game";
constexpr gpio_num_t kClockwise = GPIO_NUM_8;
constexpr gpio_num_t kCounterclockwise = GPIO_NUM_7;
constexpr char kDeckJson[] = "/mtg/decks.json";

struct CounterDef { std::string id, label; uint32_t icon=0; };
struct DeckMeta {
    std::string id, name, commander;
    std::vector<CounterDef> defaults, custom, emblems;
    std::vector<std::pair<std::string,int>> startingValues;
};
struct ActiveCounter {
    std::string id, label;
    int value = 0;
    bool temporary = false;
};
constexpr size_t kMaxActiveCounters = 24;
struct StoredCounter {
    uint32_t idHash = 0;
    int32_t value = 0;
    uint8_t temporary = 0;
    uint8_t padding[3]{};
};
struct StoredCounters {
    uint32_t magic = 0x4D543245; // MT2E: exact visible/hidden tracker selections
    uint32_t count = 0;
    StoredCounter items[kMaxActiveCounters]{};
};
const CounterDef kCatalog[] = {
    {"commander_damage", "Commander Damage"},
    {"commander_casts", "Commander Casts"}, {"commander_deaths", "Commander Deaths"},
    {"poison", "Poison"}, {"rad", "Radiation"}, {"experience", "Experience"},
    {"energy", "Energy"}, {"treasures", "Treasures"}, {"storm", "Storm"},
    {"speed", "Speed"}, {"ring", "Ring Temptation"},
    {"day_night", "Day Night"},
    {"mana_blue", "Blue Mana"},
    {"mana_red", "Red Mana"},
    {"mana_green", "Green Mana"},
    {"mana_black", "Black Mana"},
    {"mana_white", "White Mana"},
    {"turn", "Turn"}
};
// Retired built-in IDs must not reappear from old synced decks or NVS.
constexpr bool isRetiredTracker(std::string_view id) {
    return id == "tickets" ||
           id == "dungeon" || id == "initiative" ||
           id == "monarch" || id == "citys_blessing" ||
           id == "emblems" || id == "mana_pool";
}
static_assert(!isRetiredTracker("commander_deaths") && !isRetiredTracker("commander_casts"));
static_assert(isRetiredTracker("tickets") &&
              isRetiredTracker("dungeon") && isRetiredTracker("initiative"));
static_assert(isRetiredTracker("monarch") && isRetiredTracker("citys_blessing") &&
              isRetiredTracker("emblems") && isRetiredTracker("mana_pool"));
static_assert(!isRetiredTracker("commander_damage") && !isRetiredTracker("custom-1"));
static_assert(!isRetiredTracker("mana_blue") && !isRetiredTracker("mana_red") && !isRetiredTracker("mana_green") && !isRetiredTracker("mana_black") && !isRetiredTracker("mana_white"));
bool isPermanent(const std::string &id) {
    return id == "life" || id == "commander_damage";
}
std::string labelFor(const std::string &id) {
    for (const auto &item : kCatalog)
        if (item.id == id) return item.label;
    return id;
}
struct Saved {
    uint32_t magic = 0x4D544731; // MTG1
    int32_t life = 40, poison = 0, rad = 0, damage = 0, casts = 0, deaths = 0;
};

std::vector<DeckMeta> gDecks;
std::vector<ActiveCounter> gTrackers;
std::vector<ActiveCounter> gHiddenTrackers; // Preserve values while unchecked.
std::vector<CounterDef> gAvailable;
bool gAvailableDirty = true;
int gActiveTracker = -1;
constexpr int kMaxOpponents = 12;
int gOpponentCount = 3;
int gOpponentPage = 0;
int gOpponentSelected = -1;
int gOpponentDamage[kMaxOpponents]{};
struct SavedOpponentDamage {
    uint32_t magic = 0x4D54444D; // MTDM
    uint32_t count = 3;
    int32_t values[kMaxOpponents]{};
};
MtgGameView gView;
mtg_emblems::Saved gActiveEmblems;
mtg_delta::Burst gDelta;
QueueHandle_t gRotaryEvents = nullptr;
// Read GPIO7/8 at 2 ms cadence. Dispatch only AFTER a stable pulse release,
// close to the mechanical click, rather than as the contact first closes.
MtgRotaryPulse gPulses[2];
esp_timer_handle_t gEncoderTimer = nullptr;
std::atomic<bool> gReloadPending{false};
uint32_t gArtworkRevision = 0;
bool gDirty = false;
int gActiveDeckIndex = -1; // Separate from picker preview index.
int64_t gLastChange = 0;
int64_t gLastInputUs=0,gGameStartedUs=0;
uint32_t gElapsedBase=0,gElapsedSaved=0;
uint32_t gameSeconds(int64_t now) {
    return mtg_session::elapsedSeconds(gElapsedBase,gGameStartedUs,now);
}
i2c_master_bus_handle_t gI2c = nullptr;
i2c_master_dev_handle_t gTouch = nullptr;

uint32_t crcId(const std::string &id) {
    return mtg_protocol::textCrc(id.c_str());
}
void nvsKey(char key[16], const std::string &id) {
    std::snprintf(key, 16, "d%08lx",
                  static_cast<unsigned long>(crcId(id)));
}


int legacyValue(const std::string &id) {
    if (id == "poison") return gView.poison;
    if (id == "rad") return gView.rad;
    if (id == "commander_damage") return gView.damage;
    if (id == "commander_casts") return gView.casts;
    if (id == "commander_deaths") return gView.deaths;
    return 0;
}
void setLegacyValue(const std::string &id, int value) {
    if (id == "poison") gView.poison = value;
    if (id == "rad") gView.rad = value;
    if (id == "commander_damage") gView.damage = value;
    if (id == "commander_casts") gView.casts = value;
    if (id == "commander_deaths") gView.deaths = value;
}
bool alreadyActive(const std::string &id) {
    for (const auto &counter : gTrackers)
        if (counter.id == id) return true;
    return false;
}
void refreshAvailable() {
    gAvailable.clear();
    // Keep the list in a stable order when checking and unchecking entries.
    // Moving options after each tap would make the touchscreen frustrating.
    auto append = [&](const std::string &id, const std::string &label) {
        if (isPermanent(id) || isRetiredTracker(id)) return;
        for (const CounterDef &existing : gAvailable)
            if (existing.id == id) return;
        gAvailable.push_back({id, label});
    };
    for (const auto &entry : kCatalog) append(entry.id, entry.label);
    if (gActiveDeckIndex >= 0 && gActiveDeckIndex < int(gDecks.size()))
        for (const auto &entry : gDecks[size_t(gActiveDeckIndex)].custom)
            append(entry.id, entry.label);
    // Preserve older synced custom trackers, even after unchecking them.
    for (const auto &active : gTrackers) append(active.id, active.label);
    for (const auto &hidden : gHiddenTrackers) append(hidden.id, hidden.label);
}

uint32_t customIconFor(const std::string &id) {
    if(gActiveDeckIndex>=0 && gActiveDeckIndex<int(gDecks.size()))
        for(const auto &def:gDecks[size_t(gActiveDeckIndex)].custom)
            if(def.id==id) return def.icon;
    return 0;
}
void refreshEffectView() {
    gView.effectRowCount=0;
    gView.customActiveCount=0;
    gView.activeBadgeCount=0;
    for(auto &row:gView.effectRows) row=MtgEffectRow{};
    for(auto &badge:gView.activeBadges) badge=MtgEffectBadge{};
    if(gActiveDeckIndex<0 || gActiveDeckIndex>=int(gDecks.size())) return;
    const auto &emblems=gDecks[size_t(gActiveDeckIndex)].emblems;
    gView.effectTotalRows=mtg_emblems::kBuiltins+int(emblems.size());
    gView.effectScrollPx=mtg_emblems::clampScroll(gView.effectScrollPx,gView.effectTotalRows);
    auto badge=[&](uint32_t icon,int builtin) {
        if(gView.activeBadgeCount<3)
            gView.activeBadges[gView.activeBadgeCount]={icon,builtin};
        ++gView.activeBadgeCount;
    };
    // Custom icons have priority when the narrow plaque has overflow.
    for(const auto &e:emblems) if(gActiveEmblems.contains(crcId(e.id))) {
        ++gView.customActiveCount;
        badge(e.icon,-1);
    }
    for(int i:{1,2,0}) if(gView.activeEffects&(1u<<i)) badge(0,i);
    if(gView.screen!=MtgScreen::StatusPanel) return;
    static const char *labels[]={"Monarch","City's Blessing","Unlimited Hand Size"};
    const int first=gView.effectScrollPx/mtg_emblems::kRowStride;
    for(int slot=0;slot<mtg_emblems::kVisibleRows;++slot) {
        const int i=first+slot;
        if(i>=gView.effectTotalRows) break;
        auto &row=gView.effectRows[gView.effectRowCount++];
        const auto entry=mtg_emblems::entryAt(i,int(emblems.size()));
        if(entry.builtin>=0) {
            row.builtin=entry.builtin;
            row.active=(gView.activeEffects&(1u<<entry.builtin))!=0;
            std::snprintf(row.label,sizeof(row.label),"%s",labels[entry.builtin]);
        } else {
            const auto &e=emblems[size_t(entry.custom)];
            row.customIcon=e.icon;row.active=gActiveEmblems.contains(crcId(e.id));
            std::snprintf(row.label,sizeof(row.label),"%s",e.label.c_str());
        }
    }
}
void refreshCounterView() {
    gView.pageCount = std::max(1, int((gTrackers.size() + 1) / 2));
    gView.page = std::clamp(gView.page, 0, gView.pageCount - 1);
    gView.tileCount = 0;
    for (auto &tile : gView.tiles) tile = MtgTile{};
    for (int pos = gView.page * 2;
         pos < int(gTrackers.size()) && pos < (gView.page + 1) * 2; ++pos) {
        const ActiveCounter &entry = gTrackers[size_t(pos)];
        MtgTile &tile = gView.tiles[gView.tileCount++];
        std::snprintf(tile.label, sizeof(tile.label), "%s", entry.label.c_str());
        tile.value = entry.value;
        tile.icon = mtg_icons::fromId(entry.id);
        tile.customIcon=customIconFor(entry.id);
        tile.selected = gView.selected == MtgCounter::Dynamic && gActiveTracker == pos;
        if (entry.id == "commander_deaths") tile.accent = 0;
        else if (entry.id == "commander_damage") tile.accent = 1;
        else if (entry.id == "experience" || entry.id == "poison") tile.accent = 2;
        else if (entry.id == "treasures" || entry.id == "rad") tile.accent = 3;
        else tile.accent = 4;
    }
    gView.damagePlayers = gOpponentCount;
    gView.damagePageCount = std::max(1, (gOpponentCount + 2) / 3);
    gOpponentPage = std::clamp(gOpponentPage, 0, gView.damagePageCount - 1);
    gView.damagePage = gOpponentPage;
    gView.selectedDamage = gView.selected == MtgCounter::CommanderDamage ?
                           gOpponentSelected : -1;
    for (int n = 0; n < 3; ++n) {
        const int idx = gOpponentPage * 3 + n;
        gView.damageIndices[n] = idx < gOpponentCount ? idx + 1 : 0;
        gView.damageValues[n] = idx < gOpponentCount ? gOpponentDamage[idx] : 0;
    }
    gView.damageDragTargetPage = -1;
    for (int n=0;n<3;++n) {
        gView.damageDragIndices[n]=0;
        gView.damageDragValues[n]=0;
    }
    if (gView.damageDragActive && gView.damageDragOffsetPx!=0) {
        const int neighbor=gOpponentPage+(gView.damageDragOffsetPx<0?1:-1);
        if (neighbor>=0 && neighbor<gView.damagePageCount) {
            gView.damageDragTargetPage=neighbor;
            for (int n=0;n<3;++n) {
                const int idx=neighbor*3+n;
                if (idx<gOpponentCount) {
                    gView.damageDragIndices[n]=idx+1;
                    gView.damageDragValues[n]=gOpponentDamage[idx];
                }
            }
        }
    }
    // Supply the adjacent page's actual live counters during a finger drag.
    // This avoids waiting for a page-change event before rendering both pages.
    gView.dragTileCount = 0;
    gView.dragTargetPage = -1;
    for (auto &tile : gView.dragTiles) tile = MtgTile{};
    if (gView.dragActive && gView.dragOffsetPx != 0) {
        const int neighbor = gView.page + (gView.dragOffsetPx < 0 ? 1 : -1);
        if (neighbor >= 0 && neighbor < gView.pageCount) {
            gView.dragTargetPage = neighbor;
            for (int pos = neighbor * 2;
                 pos < int(gTrackers.size()) && pos < neighbor * 2 + 2; ++pos) {
                const ActiveCounter &entry = gTrackers[size_t(pos)];
                MtgTile &tile = gView.dragTiles[gView.dragTileCount++];
                std::snprintf(tile.label, sizeof(tile.label), "%s", entry.label.c_str());
                tile.value = entry.value;
                tile.icon = mtg_icons::fromId(entry.id);
        tile.customIcon=customIconFor(entry.id);
                tile.selected = false;
                if (entry.id == "commander_deaths") tile.accent = 0;
                else if (entry.id == "commander_damage") tile.accent = 1;
                else if (entry.id == "experience" || entry.id == "poison") tile.accent = 2;
                else if (entry.id == "treasures" || entry.id == "rad") tile.accent = 3;
                else tile.accent = 4;
            }
        }
    }
    gView.selectedTrackerCount = int(gTrackers.size());
    // Avoid building a new full editor catalog for every physical dial tick.
    if (gView.screen != MtgScreen::EditCounters) return;
    if (gAvailableDirty) {
        refreshAvailable();
        gAvailableDirty = false;
    }
    // Native pixel scroll; five rows fit, with a sixth during a drag.
    gView.editTotalRows = int(gAvailable.size());
    gView.editMaxScrollPx = mtg_scroll::maxScroll(gView.editTotalRows);
    gView.editScrollPx = mtg_scroll::clampScroll(
        gView.editScrollPx, gView.editTotalRows);
    gView.editFirstRow = mtg_scroll::firstRow(gView.editScrollPx);
    gView.editRowOffsetPx = mtg_scroll::rowOffset(gView.editScrollPx);
    gView.choiceCount = 0;
    for (auto &choice : gView.choices) choice = MtgMenuChoice{};
    for (int pos = gView.editFirstRow;
         pos < int(gAvailable.size()) &&
         pos < gView.editFirstRow + mtg_scroll::kVisibleRows; ++pos) {
        MtgMenuChoice &choice = gView.choices[gView.choiceCount++];
        const CounterDef &definition = gAvailable[size_t(pos)];
        std::snprintf(choice.label,sizeof(choice.label),"%s",
                      definition.label.c_str());
        choice.icon = mtg_icons::fromId(definition.id);
        choice.customIcon=customIconFor(definition.id);
        choice.checked = alreadyActive(definition.id);
    }
}
void applyTrackerOrder() {
    if(gActiveDeckIndex<0 || gActiveDeckIndex>=int(gDecks.size())) return;
    // Preserve the selected tracker by identity, never by its old slot.
    std::string selected;
    if(gView.selected==MtgCounter::Dynamic && gActiveTracker>=0 &&
        gActiveTracker<int(gTrackers.size())) selected=gTrackers[size_t(gActiveTracker)].id;
    mtg_tracker_order::apply(gTrackers,gDecks[size_t(gActiveDeckIndex)].defaults);
    if(!selected.empty()) {
        for(size_t i=0;i<gTrackers.size();++i) if(gTrackers[i].id==selected) {
            gActiveTracker=int(i);
            gView.page=gActiveTracker/2;
            break;
        }
    }
}
void rebuildDefaults() {
    gTrackers.clear();
    gHiddenTrackers.clear();
    if (gActiveDeckIndex < 0 || gActiveDeckIndex >= int(gDecks.size())) return;
    for (const auto &definition : gDecks[size_t(gActiveDeckIndex)].defaults) {
        if (gTrackers.size() >= kMaxActiveCounters) break;
        if (!isPermanent(definition.id) && !isRetiredTracker(definition.id) &&
            !alreadyActive(definition.id))
            gTrackers.push_back({definition.id, definition.label,
                                 legacyValue(definition.id), false});
    }
}

int startingValue(const DeckMeta &deck,const std::string &id) {
    for(const auto &entry:deck.startingValues)
        if(entry.first==id) return entry.second;
    return id=="life"?40:0;
}
bool hasSavedGame(const std::string &id) {
    nvs_handle_t handle;
    if(nvs_open("mtg_game",NVS_READONLY,&handle)!=ESP_OK) return false;
    char key[16]; nvsKey(key,id);
    Saved save;size_t length=sizeof(save);
    const bool valid=nvs_get_blob(handle,key,&save,&length)==ESP_OK &&
        length==sizeof(save) && save.magic==0x4D544731;
    nvs_close(handle);
    return valid;
}

void writeState() {
    if (gDecks.empty() || gActiveDeckIndex < 0 ||
        gActiveDeckIndex >= int(gDecks.size())) return;
    nvs_handle_t handle;
    const auto opened=nvs_open("mtg_game",NVS_READWRITE,&handle);
    if(opened!=ESP_OK) {
        ESP_LOGW(kTag,"Cannot open game save: %s",esp_err_to_name(opened));
        gLastChange=esp_timer_get_time();
        return;
    }
    char key[16];
    nvsKey(key, gDecks[size_t(gActiveDeckIndex)].id);
    const Saved save{0x4D544731, gView.life, gView.poison, gView.rad,
                     gView.damage, gView.casts, gView.deaths};
    esp_err_t err = nvs_set_blob(handle, key, &save, sizeof(save));
    StoredCounters extras;
    // Write the exact dashboard selection, including hidden trackers' values.
    // temporary bit 0 = game-added; bit 1 = currently hidden.
    for (const auto &counter : gTrackers) {
        if (extras.count >= kMaxActiveCounters) break;
        StoredCounter &entry = extras.items[extras.count++];
        entry.idHash = crcId(counter.id);
        entry.value = counter.value;
        entry.temporary = counter.temporary ? 1 : 0;
    }
    for (const auto &counter : gHiddenTrackers) {
        if (extras.count >= kMaxActiveCounters) break;
        StoredCounter &entry = extras.items[extras.count++];
        entry.idHash = crcId(counter.id);
        entry.value = counter.value;
        entry.temporary = uint8_t((counter.temporary ? 1 : 0) | 2);
    }
    key[0] = 't';
    if (err == ESP_OK)
        err = nvs_set_blob(handle, key, &extras, sizeof(extras));
    SavedOpponentDamage opponents;
    opponents.count = uint32_t(gOpponentCount);
    for (int i = 0; i < kMaxOpponents; ++i)
        opponents.values[i] = gOpponentDamage[i];
    key[0] = 'p';
    if (err == ESP_OK)
        err = nvs_set_blob(handle, key, &opponents, sizeof(opponents));
    key[0]='b';
    if (err == ESP_OK) err=nvs_set_u8(handle,key,gView.activeEffects);
    key[0]='e';
    if(err==ESP_OK) {
        if(gActiveEmblems.count)
            err=nvs_set_blob(handle,key,&gActiveEmblems,sizeof(gActiveEmblems));
        else {
            // Do not consume NVS capacity on decks without active emblems.
            const auto erase=nvs_erase_key(handle,key);
            if(erase!=ESP_OK && erase!=ESP_ERR_NVS_NOT_FOUND) err=erase;
        }
    }
    const uint32_t elapsed=gameSeconds(esp_timer_get_time());
    key[0]='m';
    if(err==ESP_OK) err=nvs_set_u32(handle,key,elapsed);
    if (err == ESP_OK)
        err = nvs_set_str(handle, "active", gDecks[size_t(gActiveDeckIndex)].id.c_str());
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if (err == ESP_OK) {gDirty=false;gElapsedSaved=elapsed;}
    else {
        ESP_LOGW(kTag, "Save state failed: %s", esp_err_to_name(err));
        // Preserve dirty data but avoid retrying a full/broken NVS every
        // 10ms and stalling touch input with repeated flash operations.
        gLastChange=esp_timer_get_time();
    }
}

void loadState(const std::string &id) {
    gElapsedBase=0;
    gElapsedSaved=0;
    gView.activeEffects=0;
    gActiveEmblems=mtg_emblems::Saved{};
    Saved save;
    StoredCounters extras;
    bool hasExtras = false;
    SavedOpponentDamage opponents;
    bool hasOpponents = false;
    nvs_handle_t handle;
    if (nvs_open("mtg_game", NVS_READONLY, &handle) == ESP_OK) {
        char key[16]; nvsKey(key, id);
        size_t length = sizeof(save);
        if (nvs_get_blob(handle, key, &save, &length) != ESP_OK ||
            length != sizeof(save) || save.magic != 0x4D544731)
            save = Saved{};
        key[0] = 't';
        length = sizeof(extras);
        hasExtras = nvs_get_blob(handle, key, &extras, &length) == ESP_OK &&
                    length == sizeof(extras) && (extras.magic == 0x4D543245 || extras.magic == 0x4D543244) &&
                    extras.count <= kMaxActiveCounters;
        key[0] = 'p';
        length = sizeof(opponents);
        hasOpponents = nvs_get_blob(handle, key, &opponents, &length) == ESP_OK &&
                       length == sizeof(opponents) && opponents.magic == 0x4D54444D &&
                       opponents.count >= 1 && opponents.count <= kMaxOpponents;
        key[0]='b';
        uint8_t effects=0;
        if (nvs_get_u8(handle,key,&effects)==ESP_OK) gView.activeEffects=effects&7u;
        key[0]='e';
        mtg_emblems::Saved emblems;
        length=sizeof(emblems);
        if(nvs_get_blob(handle,key,&emblems,&length)==ESP_OK &&
            length==sizeof(emblems) && emblems.valid())
            gActiveEmblems=emblems;
        key[0]='m';
        if(nvs_get_u32(handle,key,&gElapsedBase)!=ESP_OK) gElapsedBase=0;
        gElapsedSaved=gElapsedBase;
        nvs_close(handle);
    }
    if(gActiveDeckIndex>=0 && gActiveDeckIndex<int(gDecks.size())) {
        const auto &defs=gDecks[size_t(gActiveDeckIndex)].emblems;
        gActiveEmblems.retain([&](uint32_t hash) {
            return std::any_of(defs.begin(),defs.end(),[&](const CounterDef &e){
                return crcId(e.id)==hash;});
        });
    }
    gView.life = save.life; gView.poison = save.poison; gView.rad = save.rad;
    gView.damage = save.damage; gView.casts = save.casts; gView.deaths = save.deaths;
    gOpponentCount = hasOpponents ? int(opponents.count) : 3;
    for (int i = 0; i < kMaxOpponents; ++i)
        gOpponentDamage[i] = hasOpponents ? opponents.values[i] : 0;
    gOpponentPage = 0;
    gOpponentSelected = -1;
    rebuildDefaults();
    if (hasExtras && extras.magic == 0x4D543245) {
        // New format stores the actual checked/unchecked state. Never
        // resurrect an unchecked Windows default during a power cycle.
        gTrackers.clear();
        gHiddenTrackers.clear();
        for (size_t i = 0; i < extras.count; ++i) {
            const StoredCounter &stored = extras.items[i];
            const CounterDef *known = nullptr;
            for (const auto &definition : kCatalog)
                if (crcId(definition.id) == stored.idHash) { known = &definition; break; }
            if (!known && gActiveDeckIndex >= 0 && gActiveDeckIndex < int(gDecks.size()))
                for (const auto &definition : gDecks[size_t(gActiveDeckIndex)].custom)
                    if (crcId(definition.id) == stored.idHash) {
                        known = &definition;
                        break;
                    }
            if (!known || isPermanent(known->id) || isRetiredTracker(known->id)) continue;
            ActiveCounter counter{known->id, known->label, stored.value,
                                  (stored.temporary & 1u) != 0};
            setLegacyValue(counter.id, counter.value);
            if (stored.temporary & 2u) gHiddenTrackers.push_back(counter);
            else gTrackers.push_back(counter);
        }
    } else if (hasExtras) {
        // Migrate the existing MT2D save without losing counters/values.
        for (size_t i = 0; i < extras.count; ++i) {
            const StoredCounter &stored = extras.items[i];
            bool found = false;
            for (auto &entry : gTrackers) {
                if (crcId(entry.id) == stored.idHash) {
                    entry.value = stored.value;
                    setLegacyValue(entry.id, entry.value);
                    found = true;
                    break;
                }
            }
            if (found || !stored.temporary || gTrackers.size() >= kMaxActiveCounters) continue;
            for (const auto &definition : kCatalog) {
                if (!isPermanent(definition.id) &&
                    crcId(definition.id) == stored.idHash &&
                    !alreadyActive(definition.id)) {
                    gTrackers.push_back({definition.id, definition.label,
                                         stored.value, true});
                    found = true;
                    break;
                }
            }
            if (found || gActiveDeckIndex < 0 ||
                gActiveDeckIndex >= int(gDecks.size())) continue;
            for (const auto &definition : gDecks[size_t(gActiveDeckIndex)].custom) {
                if (!isRetiredTracker(definition.id) &&
                    crcId(definition.id) == stored.idHash &&
                    !alreadyActive(definition.id)) {
                    gTrackers.push_back({definition.id, definition.label,
                                         stored.value, true});
                    break;
                }
            }
        }
    }
    gActiveTracker = -1;
    applyTrackerOrder();
    gAvailableDirty=true;
    gView.page = 0;
    gView.editScrollPx = 0;
}
mtg_delta::Key selectedDeltaKey() {
    const auto selected=gView.selected;
    const int index=selected==MtgCounter::CommanderDamage ? gOpponentSelected :
                    selected==MtgCounter::Dynamic ? gActiveTracker : -1;
    return {static_cast<int>(selected),index};
}

void publish() {
    // Every selection change passes here, including individual players and
    // optional counters. Leave a re-tap of the SAME counter alone.
    if (gView.screen!=MtgScreen::Dashboard || gDecks.empty()) gDelta.clear();
    else {
        gDelta.select(selectedDeltaKey());
        gDelta.expire(esp_timer_get_time());
    }
    const int64_t now=esp_timer_get_time();
    gView.dimmed=mtg_session::dimmed(now,gLastInputUs);
    const bool active=gActiveDeckIndex>=0 && gActiveDeckIndex<int(gDecks.size());
    gView.elapsedMinutes=active?gameSeconds(now)/60u:0;
    gView.lost=active && mtg_session::lost(gView.life,gView.poison,gOpponentDamage,gOpponentCount);
    gView.batteryPercent=mtg_battery_status();
    gView.deltaVisible=gDelta.active();
    gView.deltaValue=gDelta.net;
    refreshCounterView();
    refreshEffectView();
    // gView belongs exclusively to the game task. The display API
    // performs its own locked snapshot copy; no second lock or stack copy.
    mtg_display_showGame(gView);
}

// Previewing is read-only: deck ID/name/artwork may change without touching
// the active game's counters or creating a saved game.
void previewDeck(int index,int direction=0) {
    if(index<0 || index>=int(gDecks.size())) return;
    const DeckMeta &deck=gDecks[size_t(index)];
    gView.deckIndex=index;
    gView.deckCount=int(gDecks.size());
    std::snprintf(gView.deckId,sizeof(gView.deckId),"%s",deck.id.c_str());
    std::snprintf(gView.deckName,sizeof(gView.deckName),"%s",deck.name.c_str());
    std::snprintf(gView.commander,sizeof(gView.commander),"%s",deck.commander.c_str());
    gView.artworkRevision=gArtworkRevision;
    gView.menuSaved=hasSavedGame(deck.id);
    for(int slot=0;slot<2;++slot) {
        auto &hint=gView.menuNeighbors[slot];
        hint=MtgDeckPreview{};
        if(gDecks.size()>1) {
            const int count=int(gDecks.size());
            const auto &neighbor=gDecks[size_t((index+count+(slot?1:-1))%count)];
            std::snprintf(hint.id,sizeof(hint.id),"%s",neighbor.id.c_str());
            std::snprintf(hint.name,sizeof(hint.name),"%s",neighbor.name.c_str());
        }
    }
    gView.menuDirection=direction;
    gView.screen=MtgScreen::ChooseDeck;
    publish();
}
void openMainMenu() {
    if(gActiveDeckIndex>=0 && gameSeconds(esp_timer_get_time())!=gElapsedSaved)
        gDirty=true;
    if(gDirty) writeState();
    if(gDirty) {
        ESP_LOGW(kTag,"Cannot open main menu: current game save failed");
        publish();
        return; // Don't risk discarding a game after a failed save.
    }
    const int index=std::max(0,gActiveDeckIndex);
    gGameStartedUs=0;
    gActiveDeckIndex=-1;
    gView.dragActive=false;
    gView.damageDragActive=false;
    previewDeck(index);
}
void selectDeck(int index,bool newGame) {
    if(index<0 || index>=int(gDecks.size())) return;
    if(gDirty) writeState();
    if(gDirty) return;
    const DeckMeta &deck=gDecks[size_t(index)];
    if(!newGame && !hasSavedGame(deck.id)) return;
    gActiveDeckIndex=index;
    // Any remaining menu detents belong to browsing, not the new life total.
    if(gRotaryEvents) xQueueReset(gRotaryEvents);
    gDelta.clear();
    gView.selected=MtgCounter::Life;
    gView.screen=MtgScreen::Dashboard;
    gView.menuDirection=0;
    if(newGame) {
        // Construct a clean view rather than retaining transient tiles,
        // selection, scroll positions, or drag state from the old game.
        MtgGameView fresh{};
        fresh.screen=MtgScreen::Dashboard;
        fresh.selected=MtgCounter::Life;
        fresh.deckIndex=index;
        fresh.deckCount=int(gDecks.size());
        fresh.artworkRevision=gArtworkRevision;
        std::snprintf(fresh.deckId,sizeof(fresh.deckId),"%s",deck.id.c_str());
        std::snprintf(fresh.deckName,sizeof(fresh.deckName),"%s",deck.name.c_str());
        std::snprintf(fresh.commander,sizeof(fresh.commander),"%s",deck.commander.c_str());
        fresh.life=startingValue(deck,"life");
        gView=fresh;
        gElapsedBase=gElapsedSaved=0;
        gActiveEmblems=mtg_emblems::Saved{};
        gOpponentCount=3;
        gOpponentPage=0;
        gOpponentSelected=-1;
        for(int &damage:gOpponentDamage) damage=0;
        for(int i=0;i<gOpponentCount;++i)
            gOpponentDamage[i]=startingValue(deck,"commander_damage");
        // Discard all previous visible AND hidden tracker values, including
        // legacy counters, game-added trackers and custom counter values.
        mtg_tracker_order::reset(gTrackers,gHiddenTrackers,deck.defaults,kMaxActiveCounters,
            [&](const std::string &id){return startingValue(deck,id);});
        for(const auto &entry:gTrackers) setLegacyValue(entry.id,entry.value);
        gActiveTracker=-1;
        gAvailable.clear();
        gAvailableDirty=true;
    } else loadState(deck.id);
    gGameStartedUs=esp_timer_get_time();
    gView.menuSaved=true;
    gDirty=true;
    gLastChange=esp_timer_get_time();
    writeState(); // Persist explicit start/resume immediately, never on browse.
    publish();
}

bool loadDecksFromFlash() {
    FILE *file = std::fopen(kDeckJson, "rb");
    if (!file) return false;
    std::fseek(file, 0, SEEK_END);
    const long length = std::ftell(file);
    if (length <= 0 || length > long(mtg_protocol::kMaxLibraryBytes)) { std::fclose(file); return false; }
    std::rewind(file);
    std::string bytes(size_t(length), '\0');
    const size_t read = std::fread(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
    if (read != bytes.size()) return false;
    cJSON *root = cJSON_ParseWithLength(bytes.data(), bytes.size());
    if (!root) return false;
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "decks");
    if (!cJSON_IsArray(arr)) { cJSON_Delete(root); return false; }
    const std::string previousId = gView.deckId;
    ++gArtworkRevision;
    gView.artworkRevision = gArtworkRevision;
    if(gActiveDeckIndex>=0 && gameSeconds(esp_timer_get_time())!=gElapsedSaved)
        gDirty=true;
    if (gDirty) writeState();
    if (gDirty) { cJSON_Delete(root); return false; }
    gGameStartedUs=0;
    gDecks.clear();
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, arr) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(item, "name");
        const cJSON *commander = cJSON_GetObjectItemCaseSensitive(item, "commander");
        if (!cJSON_IsString(id) || !cJSON_IsString(name)) continue;
        DeckMeta d;
        d.id = id->valuestring;
        d.name = name->valuestring;
        d.commander = cJSON_IsString(commander) ? commander->valuestring : "";
        const cJSON *custom = cJSON_GetObjectItemCaseSensitive(item, "customTrackers");
        const cJSON *entry = nullptr;
        auto definitions=[&](const cJSON *list,std::vector<CounterDef> &out,bool required) {
            const cJSON *def=nullptr;
            if(cJSON_IsArray(list)) cJSON_ArrayForEach(def,list) {
                const cJSON *cid=cJSON_GetObjectItemCaseSensitive(def,"id");
                const cJSON *label=cJSON_GetObjectItemCaseSensitive(def,"label");
                const cJSON *icon=cJSON_GetObjectItemCaseSensitive(def,"iconRef");
                const uint32_t ref=cJSON_IsString(icon)?mtg_protocol::iconReference(icon->valuestring):0;
                if(!cJSON_IsString(cid) || !cJSON_IsString(label) ||
                    isRetiredTracker(cid->valuestring) || (required && !ref)) continue;
                if(std::any_of(out.begin(),out.end(),[&](const CounterDef &e){
                    return e.id==cid->valuestring;})) continue;
                if(out.size()>=100) break;
                out.push_back({cid->valuestring,label->valuestring,ref});
            }
        };
        definitions(custom,d.custom,false);
        definitions(cJSON_GetObjectItemCaseSensitive(item,"customEmblems"),d.emblems,true);
        const cJSON *trackers = cJSON_GetObjectItemCaseSensitive(item, "trackers");
        cJSON_ArrayForEach(entry, trackers) {
            if (!cJSON_IsString(entry)) continue;
            const std::string trackerId = entry->valuestring;
            if (isPermanent(trackerId) || isRetiredTracker(trackerId)) continue;
            std::string label = labelFor(trackerId);
            for (const auto &definition : d.custom)
                if (definition.id == trackerId) { label = definition.label; break; }
            bool duplicate = false;
            for (const auto &definition : d.defaults)
                if (definition.id == trackerId) { duplicate = true; break; }
            if (!duplicate) d.defaults.push_back({trackerId, label});
        }
        const cJSON *values=cJSON_GetObjectItemCaseSensitive(item,"startingValues");
        const cJSON *value=nullptr;
        if(cJSON_IsObject(values)) cJSON_ArrayForEach(value,values) {
            if(!value->string || !cJSON_IsNumber(value)) continue;
            const std::string key=value->string;
            const bool selected=std::any_of(d.defaults.begin(),d.defaults.end(),
                [&](const CounterDef &def){return def.id==key;});
            if(key!="life" && key!="commander_damage" && !selected) continue;
            const int minimum=key=="life"?-999:0;
            const int maximum=key=="commander_damage"?999:9999;
            d.startingValues.emplace_back(key,std::clamp(value->valueint,minimum,maximum));
        }
        ESP_LOGI(kTag,"Deck '%s': %u custom counters, %u custom effects loaded",
            d.name.c_str(),static_cast<unsigned>(d.custom.size()),
            static_cast<unsigned>(d.emblems.size()));
        gDecks.push_back(std::move(d));
    }
    cJSON_Delete(root);

    if (gDecks.empty()) {
        gView = MtgGameView{};
        gView.deckCount = 0;
        gActiveDeckIndex = -1;
        gView.screen = MtgScreen::ChooseDeck;
        publish();
        return true;
    }
    // Preserve the current deck by its stable ID when the desktop reorders
    // profiles; otherwise restore last chosen deck from NVS.
    std::string target = previousId;
    if (target.empty()) {
        nvs_handle_t handle;
        if (nvs_open("mtg_game", NVS_READONLY, &handle) == ESP_OK) {
            char buffer[mtg_protocol::kMaxTextBytes+1]{};
            size_t size = sizeof(buffer);
            if (nvs_get_str(handle, "active", buffer, &size) == ESP_OK) target = buffer;
            nvs_close(handle);
        }
    }
    int index = 0;
    for (size_t i = 0; i < gDecks.size(); ++i)
        if (gDecks[i].id == target) { index = int(i); break; }
    gDirty = false;
    gActiveDeckIndex=-1;
    previewDeck(index);
    ESP_LOGI(kTag, "Loaded %d decks, active: %s",
             int(gDecks.size()), gView.deckName);
    return true;
}

void pollEncoder(void *) {
    if (!gRotaryEvents) return;
    const gpio_num_t pins[2] = {kClockwise, kCounterclockwise};
    const int directions[2] = {+1, -1};
    for (int i = 0; i < 2; ++i) {
        MtgRotaryPulse &pulse = gPulses[i];
        if (pulse.sample(gpio_get_level(pins[i]) == 0)) {
            const int direction = directions[i];
            xQueueSend(gRotaryEvents, &direction, 0);
        }
    }
}

void initRotary() {
    gRotaryEvents = xQueueCreate(64, sizeof(int));
    if (!gRotaryEvents) { ESP_LOGE(kTag, "Encoder queue unavailable"); return; }
    gpio_config_t config = {};
    config.pin_bit_mask = (1ULL << kClockwise) | (1ULL << kCounterclockwise);
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    config.intr_type = GPIO_INTR_DISABLE;
    ESP_ERROR_CHECK(gpio_config(&config));
    for (auto &pulse : gPulses) pulse = MtgRotaryPulse{};
    esp_timer_create_args_t timerConfig = {};
    timerConfig.callback = pollEncoder;
    timerConfig.name = "mtg_encoder";
    const esp_err_t err = esp_timer_create(&timerConfig, &gEncoderTimer);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Encoder poll timer: %s", esp_err_to_name(err));
        return;
    }
    ESP_ERROR_CHECK(esp_timer_start_periodic(gEncoderTimer, 2000));
    ESP_LOGI(kTag, "Encoder sends one step on debounced release (2 ms sampling)");
}

void initTouch() {
    i2c_master_bus_config_t config = {};
    config.i2c_port = I2C_NUM_0;
    config.sda_io_num = GPIO_NUM_11;
    config.scl_io_num = GPIO_NUM_12;
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = true;
    esp_err_t err = i2c_new_master_bus(&config, &gI2c);
    if (err != ESP_OK) { ESP_LOGW(kTag, "I2C: %s", esp_err_to_name(err)); return; }
    i2c_device_config_t dev = {};
    dev.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev.device_address = 0x15;
    dev.scl_speed_hz = 100000;
    err = i2c_master_bus_add_device(gI2c, &dev, &gTouch);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Touch controller: %s", esp_err_to_name(err));
        gTouch = nullptr;
    }
}

bool touchPoint(int &x, int &y) {
    if (!gTouch) return false;
    uint8_t startReg = 0x01, result[6]{};
    if (i2c_master_transmit_receive(gTouch, &startReg, 1,
                                    result, sizeof(result), 40) != ESP_OK) return false;
    if ((result[1] & 0x0F) == 0) return false;
    const int rawX = ((result[2] & 0x0F) << 8) | result[3];
    const int rawY = ((result[4] & 0x0F) << 8) | result[5];
    // Keep native touch coordinates. The previous 180-degree inversion
    // mapped the bottom-right Add Counter control into the top deck picker.
    x = rawX;
    y = rawY;
    return x >= 0 && x < 360 && y >= 0 && y < 360;
}

void changeCounter(int direction) {
    int *number = nullptr;
    if (gView.selected == MtgCounter::CommanderDamage &&
        gOpponentSelected >= 0 && gOpponentSelected < gOpponentCount)
        number = &gOpponentDamage[gOpponentSelected];
    else if (gView.selected == MtgCounter::Life) number = &gView.life;
    else if (gView.selected == MtgCounter::Dynamic &&
             gActiveTracker >= 0 && gActiveTracker < int(gTrackers.size()))
        number = &gTrackers[size_t(gActiveTracker)].value;
    if (!number) return;
    const bool commanderDamage=gView.selected==MtgCounter::CommanderDamage;
    const int before=*number;
    int updated=before;
    if(commanderDamage) {
        const auto adjustment=mtg_damage_life::adjust(before,gView.life,direction);
        updated=adjustment.damage;
        gView.life=adjustment.life;
    } else {
        updated=std::clamp(before+direction,gView.selected==MtgCounter::Life?-999:0,9999);
    }
    if(before==updated) return;
    const int64_t now=esp_timer_get_time();
    gDelta.record(selectedDeltaKey(),updated-before,now);
    *number=updated;
    if (gView.selected == MtgCounter::Dynamic)
        setLegacyValue(gTrackers[size_t(gActiveTracker)].id, updated);
    gDirty = true;
    gLastChange = esp_timer_get_time();
    publish();
}

void knobStep(int direction) {
    if(gDecks.empty()) return;
    if(gView.screen==MtgScreen::ChooseDeck) {
        const int count=int(gDecks.size());
        if(count>1 && direction!=0)
            previewDeck(mtg_ui::nextMenuDeck(gView.deckIndex,direction,count),direction);
        return;
    }
    if(gView.screen==MtgScreen::Dashboard) changeCounter(direction);
}

void swipe(int direction, int originY, bool vertical) {
    if (gView.screen == MtgScreen::Dashboard) {
        if (mtg_ui::isDamageSwipeRegion(originY)) {
            const int maxPage = std::max(0, (gOpponentCount - 1) / 3);
            const int target = std::clamp(gOpponentPage + direction, 0, maxPage);
            if (target != gOpponentPage) {
                gOpponentPage = target;
                publish();
            }
        } else {
            const int target = std::clamp(gView.page + direction, 0, gView.pageCount - 1);
            if (target != gView.page) { gView.page = target; publish(); }
        }
    } else if (gView.screen == MtgScreen::EditCounters) {
        // This screen is not paginated: its scroll position is controlled by
        // the live touch position in the game task.
        (void)vertical;
        return;
    }
}

void changeOpponentCount(int delta) {
    if (delta > 0 && gOpponentCount < kMaxOpponents) {
        gOpponentDamage[gOpponentCount] = 0;
        ++gOpponentCount;
        gOpponentPage = (gOpponentCount - 1) / 3;
        // A new slot is an independent damage source, including a second
        // commander controlled by the same opponent. Select it for the dial.
        gOpponentSelected = gOpponentCount - 1;
        gActiveTracker = -1;
        gView.selected = MtgCounter::CommanderDamage;
    } else if (delta < 0 && gOpponentCount > 1) {
        --gOpponentCount;
        gOpponentDamage[gOpponentCount] = 0;
        gOpponentPage = std::min(gOpponentPage, (gOpponentCount - 1) / 3);
        if (gOpponentSelected >= gOpponentCount) {
            gOpponentSelected = -1;
            gView.selected = MtgCounter::Life;
        }
    } else {
        return;
    }
    gDirty = true;
    gLastChange = esp_timer_get_time();
    publish();
}

void tap(int x, int y) {
    if (gDecks.empty()) return;
    if (gView.screen==MtgScreen::StatusPanel) {
        if (mtg_ui::contains(mtg_ui::kEffectDone,x,y)) {
            gView.screen=MtgScreen::Dashboard;
            publish();
            return;
        }
        if(mtg_ui::contains(mtg_ui::kEffectList,x,y) &&
           gActiveDeckIndex>=0 && gActiveDeckIndex<int(gDecks.size())) {
            const auto &emblems=gDecks[size_t(gActiveDeckIndex)].emblems;
            // The thin scrollbar is informational; tapping its gutter
            // must not accidentally toggle the adjacent effect.
            if(mtg_emblems::maxScroll(gView.effectTotalRows)>0 &&
               x>=mtg_ui::kEffectList.x+mtg_ui::kEffectList.w-10) return;
            const int index=mtg_emblems::tappedIndex(y-mtg_ui::kEffectList.y,
                gView.effectScrollPx,gView.effectTotalRows);
            const auto entry=mtg_emblems::entryAt(index,int(emblems.size()));
            if(entry.builtin>=0) gView.activeEffects^=uint8_t(1u<<entry.builtin);
            else if(entry.custom>=0)
                gActiveEmblems.toggle(crcId(emblems[size_t(entry.custom)].id));
            else return;
            gDirty=true;
            gLastChange=esp_timer_get_time();
            publish();
        }
        return;
    }
    if(gView.screen==MtgScreen::ChooseDeck) {
        if(mtg_ui::contains(gView.menuSaved?mtg_ui::kMenuStartSaved:mtg_ui::kMenuStart,x,y))
            selectDeck(gView.deckIndex,true);
        else if(gView.menuSaved && mtg_ui::contains(mtg_ui::kMenuCancel,x,y))
            selectDeck(gView.deckIndex,false);
        return;
    }
    if (gView.screen == MtgScreen::EditCounters) {
        // This is a dedicated page; only its fixed DONE button exits.
        // Checkboxes change visibility, never counter values.
        if (mtg_scroll::isDone(x,y)) {
            gView.screen = MtgScreen::Dashboard;
            publish();
            return;
        }
        if (mtg_scroll::isScrollbar(x,y)) {
            if (gView.editMaxScrollPx > 0) {
                int target = gView.editScrollPx;
                if (y < mtg_scroll::kTrackTop) target -= mtg_scroll::kRowHeight;
                else if (y >= mtg_scroll::kTrackBottom) target += mtg_scroll::kRowHeight;
                else target = (y-mtg_scroll::kTrackTop)*gView.editMaxScrollPx /
                              (mtg_scroll::kTrackBottom-mtg_scroll::kTrackTop-1);
                gView.editScrollPx = mtg_scroll::clampScroll(target,int(gAvailable.size()));
                publish();
            }
            return;
        }
        if (mtg_scroll::isList(x,y)) {
            const int index = mtg_scroll::tappedIndex(
                y,gView.editScrollPx,int(gAvailable.size()));
            if (index >= 0 && index < int(gAvailable.size())) {
                const CounterDef item = gAvailable[size_t(index)];
                int active = -1;
                for (size_t n = 0; n < gTrackers.size(); ++n)
                    if (gTrackers[n].id == item.id) {
                        active = int(n);
                        break;
                    }
                if (active >= 0) {
                    // Save the value so unchecking never silently zeroes it.
                    gHiddenTrackers.push_back(gTrackers[size_t(active)]);
                    gTrackers.erase(gTrackers.begin() + active);
                    if (gActiveTracker == active) {
                        gActiveTracker = -1;
                        gView.selected = MtgCounter::Life;
                    } else if (gActiveTracker > active) {
                        --gActiveTracker;
                    }
                } else if (gTrackers.size() + gHiddenTrackers.size() < kMaxActiveCounters ||
                           std::any_of(gHiddenTrackers.begin(),gHiddenTrackers.end(),
                               [&](const ActiveCounter &entry){return entry.id == item.id;})) {
                    ActiveCounter entry{item.id, item.label, legacyValue(item.id), true};
                    for (auto it = gHiddenTrackers.begin(); it != gHiddenTrackers.end(); ++it) {
                        if (it->id == item.id) {
                            entry = *it;
                            gHiddenTrackers.erase(it);
                            break;
                        }
                    }
                    gTrackers.push_back(std::move(entry));
                    applyTrackerOrder();
                } else {
                    return; // Selection capacity reached.
                }
                gView.page = std::clamp(gView.page, 0,
                                        std::max(0, int((gTrackers.size() + 1) / 2) - 1));
                gDirty = true;
                gLastChange = esp_timer_get_time();
                gAvailableDirty = true;
                publish();
            }
        }
        return;
    }

    if (mtg_ui::contains(mtg_ui::kEffectsPlaque,x,y)) {
        gView.screen=MtgScreen::StatusPanel;
        gView.effectScrollPx=0;
        publish();
        return;
    }
    if (mtg_ui::contains(mtg_ui::kBatteryPlaque,x,y)) return;
    if (y < 94) {
        openMainMenu();
        return;
    } else if (const int control = mtg_ui::damageControlAt(x,y); control!=0) {
        changeOpponentCount(control);
        return;
    } else if (y >= 204 && y <= 247 && x >= 48 && x < 311) {
        int segment = x < 136 ? 0 : x < 224 ? 1 : 2;
        const int opponent = gOpponentPage * 3 + segment;
        if (opponent < gOpponentCount) {
            gOpponentSelected = opponent;
            gActiveTracker = -1;
            gView.selected = MtgCounter::CommanderDamage;
        }
    } else if (y >= 94 && y <= 153 && x >= 124 && x <= 235) {
        gView.selected = MtgCounter::Life;
        gActiveTracker = -1;
        gOpponentSelected = -1;
    } else if (mtg_ui::contains(mtg_ui::kEditButton,x,y)) {
        // The only way to edit the set of optional counters.
        gView.screen = MtgScreen::EditCounters;
        gView.editScrollPx = 0;
        gAvailableDirty = true;
    } else if (y >= mtg_ui::kCarouselTop && y <= mtg_ui::kCarouselBottom) {
        int tile = -1;
        if (mtg_ui::contains(mtg_ui::kOptionalLeft,x,y)) tile=0;
        else if (mtg_ui::contains(mtg_ui::kOptionalRight,x,y)) tile=1;
        if (tile >= 0) {
            const int index = gView.page * 2 + tile;
            if (index < int(gTrackers.size())) {
                gActiveTracker = index;
                gOpponentSelected = -1;
                gView.selected = MtgCounter::Dynamic;
            }
        }
    }
    publish();
}

void task(void *) {
    gLastInputUs=esp_timer_get_time();
    if (nvs_flash_init() == ESP_ERR_NVS_NO_FREE_PAGES) {
        ESP_LOGE(kTag, "NVS full; do not erase automatically (saved games)");
    }
    // Avoid modifying the user's stored deck library on boot.
    if(!loadDecksFromFlash()) {
        gView.screen=MtgScreen::ChooseDeck;
        publish();
    }
    initRotary();
    initTouch();
    bool down = false;
    bool holdTriggered = false;
    int64_t touchStarted = 0;
    int touchX = 0, touchY = 0;
    int startX = 0, startY = 0;
    MtgScreen touchStartScreen=MtgScreen::Dashboard;
    int touchMaxX=0,touchMaxY=0;
    bool draggingCounterPages = false;
    bool draggingDamagePages = false;
    int64_t lastDamageDragUs = 0;
    int64_t lastDragDrawUs = 0;
    bool draggingEdit = false;
    bool draggingEffects=false;
    int effectsStartScroll=0;
    int64_t effectsLastDrawUs=0;
    int editStartScroll = 0;
    int editPrevY = 0;
    int64_t editPrevUs = 0;
    int64_t editLastDrawUs = 0;
    float editFingerVelocity = 0.0f; // Positive is scroll down the list
    float editMomentumVelocity = 0.0f;
    float editMomentumPosition = 0.0f;
    int64_t editMomentumLastUs = 0;
    int64_t lastBatteryCheckUs=0;
    while (true) {
        if (gReloadPending.exchange(false)) {
            gLastInputUs=esp_timer_get_time();
            gView.damageDragActive=false;
            gView.damageDragOffsetPx=0;
            draggingDamagePages=false;
            loadDecksFromFlash();
        }
        int direction = 0;
        // Exactly the same completed-detent queue for deck selection and
        // gameplay counters. No menu-specific settling timer or backlog.
        while(gRotaryEvents && xQueueReceive(gRotaryEvents,&direction,0)==pdTRUE) {
            gLastInputUs=esp_timer_get_time();
            if(gView.dimmed) publish();
            knobStep(direction);
        }

        int x = 0, y = 0;
        const bool currentlyDown = touchPoint(x, y);
        if(currentlyDown) {
            gLastInputUs=esp_timer_get_time();
            if(gView.dimmed) publish();
        }
        if (currentlyDown && !down) {
            touchStarted = esp_timer_get_time();
            startX = x; startY = y;
            touchStartScreen=gView.screen;
            touchMaxX=touchMaxY=0;
            holdTriggered = false;
            draggingCounterPages = false;
            draggingDamagePages = false;
            lastDamageDragUs = 0;
            draggingEdit = false;
            draggingEffects=false;
            effectsStartScroll=gView.effectScrollPx;
            effectsLastDrawUs=0;
            editMomentumVelocity = 0.0f;
            editMomentumPosition = float(gView.editScrollPx);
            editStartScroll = gView.editScrollPx;
            editPrevY = y;
            editPrevUs = touchStarted;
            editFingerVelocity = 0.0f;
        }
        if (currentlyDown) {
            touchX = x; touchY = y;
            touchMaxX=std::max(touchMaxX,std::abs(x-startX));
            touchMaxY=std::max(touchMaxY,std::abs(y-startY));
            // Active Effects follows the finger vertically. A completed
            // drag is consumed here, never interpreted as a toggle tap.
            if(touchStartScreen==MtgScreen::StatusPanel &&
               gView.screen==MtgScreen::StatusPanel &&
               mtg_ui::contains(mtg_ui::kEffectList,startX,startY)) {
                const int dx=x-startX,dy=y-startY;
                if(!draggingEffects && std::abs(dy)>=7 && std::abs(dy)>std::abs(dx))
                    draggingEffects=true;
                if(draggingEffects) {
                    const int offset=mtg_emblems::clampScroll(effectsStartScroll-dy,
                        gView.effectTotalRows);
                    const int64_t now=esp_timer_get_time();
                    if(offset!=gView.effectScrollPx && now-effectsLastDrawUs>=18000) {
                        gView.effectScrollPx=offset;
                        effectsLastDrawUs=now;
                        publish();
                    }
                }
            }
            // Edit Counters behaves like a web scroll container. The list
            // follows the finger pixel-for-pixel, rather than selecting a
            // different four-row page when the touch ends.
            if (gView.screen == MtgScreen::EditCounters &&
                mtg_scroll::isScrollGesture(startX,startY)) {
                const int dx = x - startX;
                const int dy = y - startY;
                if (!draggingEdit && std::abs(dy) >= 7 &&
                    std::abs(dy) > std::abs(dx)) {
                    draggingEdit = true;
                }
                if (draggingEdit) {
                    const int64_t now = esp_timer_get_time();
                    const int deltaY = y - editPrevY;
                    const int64_t dt = now - editPrevUs;
                    if (dt >= 8000) {
                        // Bound flick speed and smooth touch-sampling jitter.
                        const float speed = std::clamp(
                            -float(deltaY) * 1000000.0f / float(dt),
                            -1400.0f, 1400.0f);
                        editFingerVelocity = editFingerVelocity * 0.55f + speed * 0.45f;
                        editPrevY = y;
                        editPrevUs = now;
                    }
                    const int offset = mtg_scroll::clampScroll(
                        editStartScroll - dy, int(gAvailable.size()));
                    if (offset != gView.editScrollPx &&
                        now - editLastDrawUs >= 18000) {
                        gView.editScrollPx = offset;
                        editLastDrawUs = now;
                        publish();
                    }
                }
            }
            // Horizontal swipes move the bottom counter carousel from most
            // of the dashboard, just like the prior gesture handler. Player
            // damage has its own swipe region; EDIT remains a tap target.
            const bool damageSwipe = mtg_ui::isDamageSwipeRegion(startY);
            const bool damageControl = mtg_ui::damageControlAt(startX,startY)!=0;
            if (!holdTriggered && gView.screen==MtgScreen::Dashboard &&
                damageSwipe && !damageControl) {
                const int dx=x-startX, dy=y-startY;
                if (!draggingDamagePages && std::abs(dx)>=10 &&
                    std::abs(dx)>std::abs(dy)) {
                    draggingDamagePages=true;
                }
                if (draggingDamagePages) {
                    const int offset=mtg_ui::damageDragOffset(
                        dx,gOpponentPage,gView.damagePageCount);
                    const int64_t now=esp_timer_get_time();
                    // Keep active even at offset zero: reversing the finger
                    // must not be mistaken for releasing the gesture.
                    if (!gView.damageDragActive ||
                        (offset!=gView.damageDragOffsetPx &&
                         (offset==0 || now-lastDamageDragUs>=16000))) {
                        gView.damageDragActive=true;
                        gView.damageDragOffsetPx=offset;
                        lastDamageDragUs=now;
                        publish();
                    }
                }
            }
            const bool editTarget = mtg_ui::contains(mtg_ui::kEditButton,startX,startY);
            if (gView.screen == MtgScreen::Dashboard && !damageSwipe &&
                !editTarget && !mtg_ui::contains(mtg_ui::kEffectsPlaque,startX,startY) &&
                !mtg_ui::contains(mtg_ui::kBatteryPlaque,startX,startY) &&
                startY >= 42 && startY <= 335 &&
                startX >= 25 && startX <= 335 && gView.pageCount > 1) {
                const int dx = x - startX, dy = y - startY;
                if (!draggingCounterPages && std::abs(dx) >= 10 &&
                    std::abs(dx) > std::abs(dy)) {
                    draggingCounterPages = true;
                }
                if (draggingCounterPages) {
                    int offset = std::clamp(dx,-mtg_ui::kCarouselTravel,mtg_ui::kCarouselTravel);
                    if ((offset < 0 && gView.page >= gView.pageCount - 1) ||
                        (offset > 0 && gView.page == 0))
                        offset = 0;
                    const int64_t now = esp_timer_get_time();
                    if ((std::abs(offset - gView.dragOffsetPx) >= 2 &&
                         now - lastDragDrawUs >= 18000) ||
                        (!gView.dragActive && offset != 0)) {
                        gView.dragActive = offset != 0;
                        gView.dragOffsetPx = offset;
                        lastDragDrawUs = now;
                        publish();
                    }
                }
            }
            // Long hold over LIFE starts a *confirmation*, never an instant reset.
            if (!holdTriggered && !draggingCounterPages && !draggingDamagePages &&
                gView.screen == MtgScreen::Dashboard &&
                startX >= 124 && startX <= 235 &&
                startY >= 94 && startY <= 153 &&
                std::abs(x - startX) < 25 && std::abs(y - startY) < 25 &&
                esp_timer_get_time() - touchStarted >= 1800000) {
                holdTriggered = true;
                openMainMenu();
            }
        }
        if (!currentlyDown && down && !holdTriggered) {
            const int dx = touchX - startX;
            const int dy = touchY - startY;
            // Resolve bottom-to-top navigation before any carousel release
            // or tap. A diagonal gesture with a clearly vertical endpoint
            // must not accidentally change pages or open Edit Counters.
            if (touchStartScreen==MtgScreen::ChooseDeck ||
                gView.screen==MtgScreen::ChooseDeck) {
                // Consume every menu touch here; a drag must never fall
                // through into a Start New Game or Cancel button tap.
                if(touchStartScreen==MtgScreen::ChooseDeck &&
                    gView.screen==MtgScreen::ChooseDeck) {
                    const int deckDirection=mtg_ui::menuSwipeDirection(dx,dy);
                    if(deckDirection) knobStep(deckDirection);
                    else if(mtg_ui::menuTapGesture(dx,dy,touchMaxX,touchMaxY))
                        tap(startX,startY);
                }
            } else if(touchStartScreen==MtgScreen::StatusPanel ||
                      gView.screen==MtgScreen::StatusPanel) {
                if(touchStartScreen==MtgScreen::StatusPanel &&
                   gView.screen==MtgScreen::StatusPanel) {
                    if(draggingEffects) {
                        gView.effectScrollPx=mtg_emblems::clampScroll(effectsStartScroll-dy,
                            gView.effectTotalRows);
                        draggingEffects=false;
                        publish();
                    } else if(mtg_ui::menuTapGesture(dx,dy,touchMaxX,touchMaxY))
                        tap(startX,startY);
                }
            } else if (gView.screen==MtgScreen::Dashboard &&
                mtg_ui::isMainMenuSwipe(startY,dx,dy)) {
                draggingCounterPages=false;
                draggingDamagePages=false;
                gView.dragActive=false;
                gView.dragOffsetPx=0;
                gView.damageDragActive=false;
                gView.damageDragOffsetPx=0;
                openMainMenu();
            } else if (gView.screen==MtgScreen::Dashboard &&
                mtg_ui::contains(mtg_ui::kEffectsPlaque,startX,startY)) {
                if (std::abs(dx)<18 && std::abs(dy)<18) tap(startX,startY);
            } else if (gView.screen==MtgScreen::Dashboard &&
                mtg_ui::contains(mtg_ui::kBatteryPlaque,startX,startY)) {
                // Informational only. Never change selection or deck.
            } else if (gView.screen==MtgScreen::Dashboard &&
                mtg_ui::damageControlAt(startX,startY)!=0) {
                // A little touch jitter must not turn a button press into
                // a carousel drag. A deliberate larger movement is ignored.
                if(std::abs(dx)<24 && std::abs(dy)<24)
                    tap(startX,startY);
            } else if (draggingDamagePages) {
                gOpponentPage=mtg_ui::damageReleasePage(dx,gOpponentPage,
                                                       gView.damagePageCount);
                gView.damageDragActive=false;
                gView.damageDragOffsetPx=0;
                draggingDamagePages=false;
                publish();
            } else if (draggingCounterPages) {
                // A short drag springs back; a committed drag snaps to the
                // neighbouring page from the finger's actual release offset.
                const int offset = std::clamp(dx,-mtg_ui::kCarouselTravel,mtg_ui::kCarouselTravel);
                const int direction = offset < 0 ? 1 : -1;
                const int candidate = gView.page + direction;
                if (std::abs(offset) >= 68 && candidate >= 0 &&
                    candidate < gView.pageCount)
                    gView.page = candidate;
                gView.dragActive = false;
                gView.dragOffsetPx = 0;
                draggingCounterPages = false;
                publish();
            } else if (gView.screen == MtgScreen::EditCounters) {
                if (draggingEdit) {
                    // Keep the final finger position, then gently decelerate.
                    gView.editScrollPx = mtg_scroll::clampScroll(
                        editStartScroll - dy, int(gAvailable.size()));
                    publish();
                    const int64_t now = esp_timer_get_time();
                    editMomentumVelocity = now - editPrevUs > 95000 ?
                        0.0f : std::clamp(editFingerVelocity, -1000.0f, 1000.0f);
                    if (std::abs(editMomentumVelocity) < 90.0f)
                        editMomentumVelocity = 0.0f;
                    editMomentumLastUs = now;
                    editMomentumPosition = float(gView.editScrollPx);
                    draggingEdit = false;
                } else if (std::abs(dx) < 18 && std::abs(dy) < 18) {
                    tap(touchX,touchY);
                }
            } else if (std::abs(dx) > 42 &&
                       std::abs(dx) > std::abs(dy) * 13 / 10) {
                swipe(dx < 0 ? +1 : -1, startY, false);
            } else if (std::abs(dx) < 28 && std::abs(dy) < 28) {
                tap(touchX, touchY);
            }
        }
        down = currentlyDown;

        // Inertial vertical scrolling. No row-snapping, no pagination, and
        // no blocking animation that would delay the rotary input handler.
        if (!currentlyDown && editMomentumVelocity != 0.0f &&
            gView.screen == MtgScreen::EditCounters) {
            const int64_t now = esp_timer_get_time();
            const float dt = std::clamp(float(now - editMomentumLastUs) *
                                        0.000001f, 0.0f, 0.05f);
            editMomentumLastUs = now;
            const int limit = mtg_scroll::maxScroll(int(gAvailable.size()));
            editMomentumPosition = std::clamp(
                editMomentumPosition + editMomentumVelocity * dt,
                0.0f, float(limit));
            const int next = int(editMomentumPosition + 0.5f);
            // Accumulate every physics step, even while coalescing LCD
            // frames. Never discard movement because a frame was throttled.
            if (next != gView.editScrollPx &&
                now - editLastDrawUs >= 20000) {
                gView.editScrollPx = next;
                editLastDrawUs = now;
                publish();
            }
            if (editMomentumPosition <= 0.0f ||
                editMomentumPosition >= float(limit))
                editMomentumVelocity = 0.0f;
            // Exponential friction, independent of the game task tick rate.
            editMomentumVelocity *= std::exp(-6.0f * dt);
            if (std::abs(editMomentumVelocity) < 30.0f)
                editMomentumVelocity = 0.0f;
        }
        // Expire without requiring another knob turn or touchscreen event.
        if (gDelta.expire(esp_timer_get_time())) publish();
        const int64_t batteryNow=esp_timer_get_time();
        if(batteryNow-lastBatteryCheckUs>=1000000) {
            lastBatteryCheckUs=batteryNow;
            const bool active=gActiveDeckIndex>=0 && gActiveDeckIndex<int(gDecks.size());
            if(gView.dimmed!=mtg_session::dimmed(batteryNow,gLastInputUs) ||
               (active && gView.elapsedMinutes!=gameSeconds(batteryNow)/60u) ||
               (!gDecks.empty() && gView.batteryPercent!=mtg_battery_status()))
                publish();
        }
        if (gDirty && esp_timer_get_time() - gLastChange >= 1500000)
            writeState();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
} // namespace

void mtg_game_start() {
    if (xTaskCreate(task, "mtg_game", 9216, nullptr,
                    tskIDLE_PRIORITY + 2, nullptr) != pdPASS)
        ESP_LOGE(kTag, "Could not start game input task");
}

void mtg_game_reload_decks() { gReloadPending.store(true); }

