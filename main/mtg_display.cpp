#include "mtg_battery.h"
// Status-first firmware UI for Waveshare ESP32-S3-Knob-Touch-LCD-1.8.
// Round 360x360 SH8601 over QSPI, GPIO47 PWM backlight. No LVGL needed
// for this bring-up: the drawing code uses a small local bitmap font,
// RGB565 frame buffer, and DMA-friendly 32-row transfers.
//
// Panel pins/init values reference Apache-2.0 BlueKnob board configuration.
// See THIRD_PARTY_NOTICES.md. Screen is optional to the serial receiver.

#include "mtg_display.h"
#include "mtg_ui_geometry.h"
#include "mtg_icon_assets.h"
#include "mtg_editor_font.h"
#include "mtg_scroll.h"
#include "mtg_menu_slide.h"
#include "mtg_sprite_cache.h"
#include "mtg_protocol.h"
#include "mtg_session.h"
#include "panel_init_commands.h"
#include "fonts/FreeSans9pt7b.h"
#include "fonts/FreeSans18pt7b.h"
#include "fonts/FreeSerif24pt7b.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>

#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_sh8601.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {
constexpr char kTag[] = "mtg_display";
constexpr int kWidth = 360, kHeight = 360, kRowsPerTransfer = 32;
constexpr int kClk = 13, kCs = 14, kD0 = 15, kD1 = 16, kD2 = 17,
              kD3 = 18, kReset = 21, kBacklight = 47;

esp_lcd_panel_io_handle_t gIo = nullptr;
esp_lcd_panel_handle_t gPanel = nullptr;
SemaphoreHandle_t gTransferDone = nullptr;
TaskHandle_t gDisplayTask = nullptr;
uint16_t *gFrame = nullptr;     // 360x360 RGB565 in PSRAM
uint16_t *gBackdrop = nullptr;  // cached art + ornate chrome (speeds up dial updates)
uint16_t *gEditBase = nullptr;  // cached full-screen editor, excluding scrolling rows
bool gEditBaseValid = false;
char gBackdropDeck[mtg_protocol::kMaxTextBytes+1]{};
uint32_t gBackdropRevision = 0;
bool gBackdropValid = false;
bool gBackdropLost=false;
uint16_t *gDmaStrip = nullptr;  // 360x32 RGB565 in DMA-capable internal RAM
uint16_t *gArt = nullptr;       // native 360x360 RGB565 user-supplied commander art
uint8_t *gFontRaw = nullptr;    // unpacked 4-bit AA glyph atlas, PSRAM
bool gAaReady = false;
char gLoadedArtId[mtg_protocol::kMaxTextBytes+1] = {};
uint32_t gLoadedArtRevision = 0;
bool gHasArt = false;
// All transparent assets are generated once at native display dimensions.
extern "C" const uint8_t hudAsset[] asm("_binary_hud_chrome_rgba_start");
extern "C" const uint8_t menuAsset[] asm("_binary_main_menu_bin_start");
// Menu-only caches. Never borrow or invalidate the gameplay backdrop.
constexpr int kMenuSlots=4;
uint16_t *gMenuBase=nullptr;
uint16_t *gMenuShells[2]{};
uint16_t *gMenuArt[kMenuSlots]{};
uint8_t *gMenuNames[kMenuSlots]{};
uint16_t *gMenuScratch=nullptr;
bool gMenuSliding=false;
bool gMenuCacheValid=false;
bool gMenuShellSaved=false;
int64_t gMenuStartedUs=0;
int gMenuDirection=1;
int gMenuFrames=0;
int gMenuLastShift=0;
// Immutable dashboard underlay and moving menu overlay.
uint16_t *gNavOutgoing=nullptr,*gNavIncoming=nullptr;
bool gNavSliding=false;
int64_t gNavStartedUs=0;
int gNavLastMoved=0;
struct MenuContentKey {
    char id[mtg_protocol::kMaxTextBytes+1]{},name[64]{};
    uint32_t revision=0;
    int deckCount=0;
    bool valid=false;
};
MenuContentKey gMenuKeys[kMenuSlots]{};
bool menuContentMatches(int slot,const MtgGameView &view) {
    const auto &key=gMenuKeys[slot];
    return key.valid && key.revision==view.artworkRevision &&
        (key.deckCount==0)==(view.deckCount==0) &&
        std::strcmp(key.id,view.deckId)==0 && std::strcmp(key.name,view.deckName)==0;
}
constexpr int kMenuArtRows=205,kMenuNameTop=177,kMenuNameRows=25;
struct MenuRun { uint16_t y,x,length; bool blend; };
struct MenuShell {
    std::vector<MenuRun> runs;
    int top=59,bottom=202;
    bool ready=false;
};
MenuShell gMenuMasks[2];
int gMenuTop=59,gMenuBottom=202;
extern "C" const uint8_t statusPlaqueAsset[] asm("_binary_status_plaques_rgba_start");
extern "C" const uint8_t playerAsset[] asm("_binary_player_normal_rgba_start");
extern "C" const uint8_t playerSelectedAsset[] asm("_binary_player_selected_rgba_start");
extern "C" const uint8_t tealAsset[] asm("_binary_counter_teal_rgba_start");
extern "C" const uint8_t brassAsset[] asm("_binary_counter_brass_rgba_start");
extern "C" const uint8_t tealSelectedAsset[] asm("_binary_counter_teal_selected_rgba_start");
extern "C" const uint8_t brassSelectedAsset[] asm("_binary_counter_brass_selected_rgba_start");
extern "C" const uint8_t pencilAsset[] asm("_binary_pencil_rgba_start");
extern "C" const uint8_t checkboxChecked[] asm("_binary_checkbox_checked_rgba_start");
extern "C" const uint8_t checkboxUnchecked[] asm("_binary_checkbox_unchecked_rgba_start");
// Dedicated editor artwork, independent of the locked dashboard asset pack.
extern "C" const uint8_t fullEditorAsset[] asm("_binary_full_editor_rgba_start");
extern "C" const uint8_t fullEditorRow[] asm("_binary_full_editor_row_rgba_start");
extern "C" const uint8_t fullEditorCheckOn[] asm("_binary_full_editor_check_on_rgba_start");
extern "C" const uint8_t fullEditorCheckOff[] asm("_binary_full_editor_check_off_rgba_start");
extern "C" const uint8_t fullEditorThumb[] asm("_binary_full_editor_thumb_rgba_start");
extern "C" const uint8_t fullEditorFontStart[] asm("_binary_full_editor_font_bin_start");
extern "C" const uint8_t fullEditorFontEnd[] asm("_binary_full_editor_font_bin_end");
extern "C" const uint8_t font_start[] asm("_binary_ui_font_atlas_lz4_start");
extern "C" const uint8_t font_end[] asm("_binary_ui_font_atlas_lz4_end");


// All USB callbacks update only this small pending status, never the LCD
// itself. The LCD has its own task, so failed SPI initialization or a stalled
// frame transfer cannot prevent USB handshakes / flash sync.
struct PendingStatus {
    MthStatus state = MthStatus::Booting;
    int decks = 0;
    int percent = 0;
    char detail[32] = {};
    uint32_t generation = 1;
    bool gameMode = false;
    MtgGameView game{};
};
portMUX_TYPE gStatusLock = portMUX_INITIALIZER_UNLOCKED;
PendingStatus gPending;
MtgGameView gSlideFromGame{};
MtgGameView gSlideToGame{};
bool gCounterClip = false;
int gClipLeft = 0, gClipRight = 359, gClipTop = 0, gClipBottom = 359;


constexpr uint16_t color(unsigned red, unsigned green, unsigned blue) {
    // SH8601 reads RGB565 pixels MSB first. The framebuffer holds the values
    // byte-swapped so the host's little-endian memory is transmitted as RGB565.
    const uint16_t rgb = uint16_t(((red & 0xF8) << 8) |
                                  ((green & 0xFC) << 3) | (blue >> 3));
    return uint16_t((rgb >> 8) | (rgb << 8));
}
constexpr uint16_t kBg       = color(9, 14, 23);
constexpr uint16_t kSurface  = color(20, 31, 44);
constexpr uint16_t kGold     = color(247, 211, 140);
constexpr uint16_t kGoldDim  = color(83, 66, 47);
constexpr uint16_t kIvory    = color(247, 231, 189);
constexpr uint16_t kMuted    = color(143, 160, 181);
constexpr uint16_t kTeal     = color(149, 247, 215);
constexpr uint16_t kGreen    = color(140, 221, 166);
constexpr uint16_t kRed      = color(238, 140, 131);
constexpr uint16_t kTrack    = color(53, 69, 81);

inline void pixel(int x, int y, uint16_t ink);
void assetBlit(const uint8_t *rgba,int x,int y,int w,int h);



// Small bounds-checked LZ4 block decoder, no host/image runtime dependencies.
// The generated skin is native 360x360 indexed pixels without lossy upscaling.
// Strict LZ4 block decoder. The chrome and antialiased fonts have separate,
// checked buffers so corrupt assets can never overrun our pixel framebuffer.
bool decodeLz4(const uint8_t *src, const uint8_t *end,
               uint8_t *out, size_t outLen) {
    if (!src || !end || !out || src > end) return false;
    uint8_t *const base = out;
    uint8_t *const outEnd = out + outLen;
    while (src < end) {
        const uint8_t token = *src++;
        size_t literal = token >> 4;
        if (literal == 15) {
            uint8_t extra;
            do {
                if (src == end) return false;
                extra = *src++;
                literal += extra;
            } while (extra == 255);
        }
        if (size_t(end - src) < literal || size_t(outEnd - out) < literal)
            return false;
        std::memcpy(out, src, literal);
        out += literal;
        src += literal;
        if (src == end) break;
        if (end - src < 2) return false;
        const size_t distance = size_t(src[0]) | (size_t(src[1]) << 8);
        src += 2;
        if (distance == 0 || size_t(out - base) < distance) return false;
        size_t match = token & 15u;
        if (match == 15) {
            uint8_t extra;
            do {
                if (src == end) return false;
                extra = *src++;
                match += extra;
            } while (extra == 255);
        }
        match += 4;
        if (size_t(outEnd - out) < match) return false;
        for (size_t i = 0; i < match; ++i)
            *(out + i) = *(out + i - distance);
        out += match;
    }
    return out == outEnd;
}

// Noto Serif Display labels and lower-contrast Noto Serif ExtraBold numerals
// are supersampled offline and stored as 4-bit alpha. Unlike the old GFX fonts,
// these stay smooth at 360px and need no on-device TrueType renderer.
struct AaGlyph {
    unsigned char character = 0, width = 0, height = 0;
    int8_t xBearing = 0, yBearing = 0;
    unsigned char advance = 0;
    const uint8_t *bitmap = nullptr;
};
struct AaFace {
    unsigned char nominalSize = 0, count = 0;
    AaGlyph glyph[48]{};
};
AaFace gAaFaces[3];
bool initAaFonts() {
    if (size_t(font_end - font_start) < 8) return false;
    const size_t length = size_t(font_start[0]) | (size_t(font_start[1]) << 8) |
                          (size_t(font_start[2]) << 16) | (size_t(font_start[3]) << 24);
    if (length < 20 || length > 65536) return false;
    gFontRaw = static_cast<uint8_t *>(heap_caps_malloc(
        length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!gFontRaw || !decodeLz4(font_start + 4, font_end, gFontRaw, length))
        return false;
    const uint8_t *cursor = gFontRaw;
    const uint8_t *const end = gFontRaw + length;
    if (end - cursor < 5 || std::memcmp(cursor, "MFA1", 4) != 0) return false;
    cursor += 4;
    if (*cursor++ != 3) return false;
    for (AaFace &face : gAaFaces) {
        if (end - cursor < 2) return false;
        face.nominalSize = *cursor++;
        face.count = *cursor++;
        if (face.count > 48) return false;
        for (unsigned n = 0; n < face.count; ++n) {
            if (end - cursor < 6) return false;
            AaGlyph &glyph = face.glyph[n];
            glyph.character = *cursor++;
            glyph.width = *cursor++;
            glyph.height = *cursor++;
            glyph.xBearing = static_cast<int8_t>(*cursor++);
            glyph.yBearing = static_cast<int8_t>(*cursor++);
            glyph.advance = *cursor++;
            const size_t size = (size_t(glyph.width) * glyph.height + 1) / 2;
            if (size_t(end - cursor) < size) return false;
            glyph.bitmap = cursor;
            cursor += size;
        }
    }
    gAaReady = cursor == end;
    return gAaReady;
}

void loadArtFor(const MtgGameView &view) {
    if (std::strcmp(gLoadedArtId, view.deckId) == 0 &&
        gLoadedArtRevision == view.artworkRevision) return;
    gLoadedArtRevision = view.artworkRevision;
    std::snprintf(gLoadedArtId, sizeof(gLoadedArtId), "%s", view.deckId);
    gHasArt = false;
    if (!gArt || !view.deckId[0]) return;
    char path[48];
    std::snprintf(path, sizeof(path), "/mtg/a%08lX.rgb",
                  static_cast<unsigned long>(mtg_protocol::textCrc(view.deckId)));
    FILE *file = std::fopen(path, "rb");
    if (!file) {
        ESP_LOGW(kTag, "Commander artwork missing for deck '%s': %s (sync art from desktop)",
                 view.deckName, path);
        return;
    }
    const size_t len = std::fread(gArt, sizeof(uint16_t), 360 * 360, file);
    const int trailing = std::fgetc(file);
    std::fclose(file);
    gHasArt = len == 360 * 360 && trailing == EOF;
    ESP_LOGI(kTag, "Deck art %s: %s", path, gHasArt ? "loaded" : "invalid");
}



// The artwork and all numbers remain live. This indexed decorative layer
// contains ONLY antialiased gold curves, ornamental crests and blank counter
// capsules. The 32-entry palette is RGBA; index zero is fully transparent.
// Capture only the moving component, not the stationary background.
// All existing text and artwork routines can rasterize into this target.
mtg_sprite_cache::Pixel *gCapture=nullptr;
int gCaptureX=0,gCaptureY=0,gCaptureW=0,gCaptureH=0;

void blendInk(int x, int y, uint8_t red, uint8_t green, uint8_t blue, int alpha) {
    if(gCapture) {
        const int sx=x-gCaptureX,sy=y-gCaptureY;
        if(sx>=0 && sx<gCaptureW && sy>=0 && sy<gCaptureH)
            mtg_sprite_cache::over(gCapture[sy*gCaptureW+sx],red,green,blue,alpha);
        return;
    }
    if (x < 0 || y < 0 || x >= kWidth || y >= kHeight || alpha <= 0) return;
    if (gCounterClip && (x < gClipLeft || x > gClipRight ||
                          y < gClipTop || y > gClipBottom)) return;
    if (alpha >= 255) {
        pixel(x, y, color(red, green, blue));
        return;
    }
    const uint16_t stored = gFrame[y * kWidth + x];
    const uint16_t current = uint16_t((stored >> 8) | (stored << 8));
    const int r = ((current >> 11) & 31) * 255 / 31;
    const int g = ((current >> 5) & 63) * 255 / 63;
    const int b = (current & 31) * 255 / 31;
    pixel(x, y, color(unsigned((red * alpha + r * (255 - alpha) + 127) / 255),
                      unsigned((green * alpha + g * (255 - alpha) + 127) / 255),
                      unsigned((blue * alpha + b * (255 - alpha) + 127) / 255)));
}
// Bounded, lazily allocated PSRAM caches: two pages of counters, two
// pages of commander damage and a viewport plus two editor rows.
// Keys include every visual input; changes rerasterize only that sprite.
struct SpriteKey {
    int kind=0,value=0,variant=0;
    bool selected=false;
    const char *label="";
    uint32_t customIcon=0;
};
struct CachedSprite {
    mtg_sprite_cache::Pixel *pixels=nullptr;
    uint16_t *opaque=nullptr;
    int kind=0,value=0,variant=0,w=0,h=0;
    bool selected=false,valid=false;
    char label[36]{};
    uint32_t used=0,customIcon=0;
};
CachedSprite gCounterSprites[4],gDamageSprites[6],gEditorSprites[8];
uint32_t gSpriteUse=0;
template<size_t N,class Paint>
bool drawCachedSprite(CachedSprite (&pool)[N],SpriteKey key,int baseX,int baseY,
                      int w,int h,int x,int y,Paint paint) {
    CachedSprite *entry=&pool[0];
    bool hit=false;
    for(auto &s:pool) {
        if(s.valid && s.kind==key.kind && s.value==key.value &&
            s.variant==key.variant && s.selected==key.selected &&
            s.customIcon==key.customIcon &&
            s.w==w && s.h==h && std::strcmp(s.label,key.label)==0) {
            entry=&s;hit=true;break;
        }
        if(!s.valid || (entry->valid && s.used<entry->used)) entry=&s;
    }
    if(!hit) {
        entry->valid=false;
        const size_t n=size_t(w)*h;
        if(!entry->pixels || entry->w!=w || entry->h!=h) {
            heap_caps_free(entry->pixels);heap_caps_free(entry->opaque);
            entry->pixels=static_cast<mtg_sprite_cache::Pixel *>(
                heap_caps_malloc(n*sizeof(mtg_sprite_cache::Pixel),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
            entry->opaque=static_cast<uint16_t *>(
                heap_caps_malloc(n*sizeof(uint16_t),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
            if(!entry->pixels || !entry->opaque) {
                heap_caps_free(entry->pixels);heap_caps_free(entry->opaque);
                entry->pixels=nullptr;entry->opaque=nullptr;
                return false;
            }
        }
        std::memset(entry->pixels,0,n*sizeof(mtg_sprite_cache::Pixel));
        const bool clip=gCounterClip;
        gCounterClip=false;
        gCapture=entry->pixels;gCaptureX=baseX;gCaptureY=baseY;
        gCaptureW=w;gCaptureH=h;
        paint(baseX,baseY);
        gCapture=nullptr;gCounterClip=clip;
        for(size_t i=0;i<n;++i) {
            const auto &px=entry->pixels[i];
            entry->opaque[i]=color(px.r,px.g,px.b);
        }
        entry->kind=key.kind;entry->value=key.value;entry->variant=key.variant;
        entry->customIcon=key.customIcon;
        entry->selected=key.selected;entry->w=w;entry->h=h;
        std::snprintf(entry->label,sizeof(entry->label),"%s",key.label);
        entry->valid=true;
    }
    entry->used=++gSpriteUse;
    const mtg_sprite_cache::Clip limit=gCounterClip?
        mtg_sprite_cache::Clip{std::max(0,gClipLeft),std::max(0,gClipTop),
            std::min(kWidth,gClipRight+1),std::min(kHeight,gClipBottom+1)}:
        mtg_sprite_cache::Clip{0,0,kWidth,kHeight};
    const auto v=mtg_sprite_cache::visible(x,y,w,h,limit);
    for(int yy=v.top;yy<v.bottom;++yy) {
        const size_t row=size_t(yy-y)*w;
        for(int xx=v.left;xx<v.right;) {
            const size_t pos=row+size_t(xx-x);
            const auto &px=entry->pixels[pos];
            if(px.a==255) {
                const int first=xx++;
                while(xx<v.right && entry->pixels[row+size_t(xx-x)].a==255) ++xx;
                std::memcpy(gFrame+size_t(yy)*kWidth+first,entry->opaque+pos,
                            size_t(xx-first)*sizeof(uint16_t));
            } else {
                if(px.a) blendInk(xx,yy,px.r,px.g,px.b,px.a);
                ++xx;
            }
        }
    }
    return true;
}

// Restore the *original painted gold and dark-glass chrome*. Earlier versions
// blanked whole rectangular areas to erase sample text, accidentally removing
// the Life crest, player-box edges and outer ring. Preserve intact ornament
// while re-rendering only the damaged shapes and the editable tile row.
// The dragon is NEVER baked in: user-synced commander artwork remains behind
// the chrome, and the upper artwork area is transparent.
struct Glyph { char c; uint8_t rows[7]; };
// Original minimal 5x7 status font. Uppercase letters, digits and punctuation.
constexpr Glyph kFont[] = {
    {'A',{14,17,17,31,17,17,17}}, {'B',{30,17,17,30,17,17,30}},
    {'C',{14,17,16,16,16,17,14}}, {'D',{30,17,17,17,17,17,30}},
    {'E',{31,16,16,30,16,16,31}}, {'F',{31,16,16,30,16,16,16}},
    {'G',{14,17,16,23,17,17,15}}, {'H',{17,17,17,31,17,17,17}},
    {'I',{31,4,4,4,4,4,31}}, {'J',{7,2,2,2,18,18,12}},
    {'K',{17,18,20,24,20,18,17}}, {'L',{16,16,16,16,16,16,31}},
    {'M',{17,27,21,21,17,17,17}}, {'N',{17,25,21,19,17,17,17}},
    {'O',{14,17,17,17,17,17,14}}, {'P',{30,17,17,30,16,16,16}},
    {'Q',{14,17,17,17,21,18,13}}, {'R',{30,17,17,30,20,18,17}},
    {'S',{15,16,16,14,1,1,30}}, {'T',{31,4,4,4,4,4,4}},
    {'U',{17,17,17,17,17,17,14}}, {'V',{17,17,17,17,17,10,4}},
    {'W',{17,17,17,21,21,21,10}}, {'X',{17,17,10,4,10,17,17}},
    {'Y',{17,17,10,4,4,4,4}}, {'Z',{31,1,2,4,8,16,31}},
    {'0',{14,17,19,21,25,17,14}}, {'1',{4,12,4,4,4,4,14}},
    {'2',{14,17,1,2,4,8,31}}, {'3',{30,1,1,14,1,1,30}},
    {'4',{2,6,10,18,31,2,2}}, {'5',{31,16,16,30,1,1,30}},
    {'6',{14,16,16,30,17,17,14}}, {'7',{31,1,2,4,8,8,8}},
    {'8',{14,17,17,14,17,17,14}}, {'9',{14,17,17,15,1,1,14}},
    {':',{0,4,4,0,4,4,0}}, {'-',{0,0,0,31,0,0,0}},
    {'.',{0,0,0,0,0,12,12}}, {'/',{1,1,2,4,8,16,16}},
    {'%',{25,25,2,4,8,19,19}}, {'!',{4,4,4,4,4,0,4}},
    {' ',{0,0,0,0,0,0,0}}
};

const uint8_t *glyphFor(char character) {
    character = char(std::toupper(static_cast<unsigned char>(character)));
    for (const auto &glyph : kFont)
        if (glyph.c == character) return glyph.rows;
    return kFont[sizeof(kFont) / sizeof(kFont[0]) - 1].rows;
}

// Only the effects list uses this solid-primitive clip. The existing
// dashboard and carousel paths retain their original drawing semantics.
bool gEffectListClip=false;
inline void pixel(int x, int y, uint16_t ink) {
    if(gEffectListClip && !mtg_ui::contains(mtg_ui::kEffectList,x,y)) return;
    if (x >= 0 && x < kWidth && y >= 0 && y < kHeight)
        gFrame[y * kWidth + x] = ink;
}
void fillRect(int x, int y, int width, int height, uint16_t ink) {
    constexpr auto list=mtg_ui::kEffectList;
    const int left = std::max(gEffectListClip?list.x:0, x);
    const int top = std::max(gEffectListClip?list.y:0, y);
    const int right = std::min(gEffectListClip?list.x+list.w:kWidth, x + width);
    const int bottom = std::min(gEffectListClip?list.y+list.h:kHeight, y + height);
    if (right <= left || bottom <= top) return;
    for (int row = top; row < bottom; ++row)
        std::fill(gFrame + row * kWidth + left,
                  gFrame + row * kWidth + right, ink);
}
void line(int y, int left, int right, uint16_t ink) {
    fillRect(left, y, right - left, 1, ink);
}
void borderBox(int x, int y, int w, int h, uint16_t border, uint16_t inside) {
    fillRect(x, y, w, h, border);
    fillRect(x + 1, y + 1, w - 2, h - 2, inside);
}

void printAt(int centerX, int y, const char *value, int scale, uint16_t ink) {
    const int len = int(std::strlen(value));
    const int textWidth = len * 6 * scale - scale;
    const int start = centerX - textWidth / 2;
    for (int c = 0; c < len; ++c) {
        const uint8_t *rows = glyphFor(value[c]);
        const int baseX = start + c * 6 * scale;
        for (int r = 0; r < 7; ++r) {
            for (int bit = 0; bit < 5; ++bit) {
                if (rows[r] & (1 << (4 - bit)))
                    fillRect(baseX + bit * scale, y + r * scale,
                             scale, scale, ink);
            }
        }
    }
}

void printCentered(int y, const char *value, int scale, uint16_t ink) {
    printAt(180, y, value, scale, ink);
}

// All text is measured by the actual GFX glyph bounds, then centered in
// the on-screen panel's safe rectangle. This avoids the previous overlapping
// "baseline by eye" layout. Static icons/borders live in ui_portrait_hud_360.
struct TextRect { int x, y, w, h; };
struct FontExtents {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool visible = false;
    int width() const { return visible ? x1 - x0 : 0; }
    int height() const { return visible ? y1 - y0 : 0; }
};

FontExtents getFontExtents(const GFXfont &font, const char *text) {
    FontExtents ext;
    int advance = 0;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text);
         *p; ++p) {
        if (*p < font.first || *p > font.last) continue;
        const GFXglyph &g = font.glyph[*p - font.first];
        if (g.width && g.height) {
            const int gx0 = advance + g.xOffset;
            const int gy0 = g.yOffset;
            const int gx1 = gx0 + g.width;
            const int gy1 = gy0 + g.height;
            if (!ext.visible) {
                ext.x0 = gx0; ext.y0 = gy0;
                ext.x1 = gx1; ext.y1 = gy1;
                ext.visible = true;
            } else {
                ext.x0 = std::min(ext.x0, gx0);
                ext.y0 = std::min(ext.y0, gy0);
                ext.x1 = std::max(ext.x1, gx1);
                ext.y1 = std::max(ext.y1, gy1);
            }
        }
        advance += g.xAdvance;
    }
    return ext;
}

// New artwork-first round HUD. The uploaded deck image is RGB565 pixel data,
// not part of the chrome. All numbers, counter names and selection highlights
// are rendered live, so none of the example dragon/numbers are baked in.
void fillRound(int x, int y, int w, int h, int radius, uint16_t ink) {
    if (w <= 0 || h <= 0) return;
    radius = std::clamp(radius, 1, std::max(1, (std::min(w, h) - 1) / 2));
    for (int py = 0; py < h; ++py) {
        for (int px = 0; px < w; ++px) {
            const int ox = px - std::clamp(px, radius, w - radius - 1);
            const int oy = py - std::clamp(py, radius, h - radius - 1);
            if (ox * ox + oy * oy <= radius * radius)
                pixel(x + px, y + py, ink);
        }
    }
}
void chromePanel(int x, int y, int w, int h, int radius,
                 uint16_t border, uint16_t surface) {
    fillRound(x, y, w, h, radius, border);
    fillRound(x + 1, y + 1, w - 2, h - 2, radius - 1, surface);
    if (w > 12) fillRect(x + radius, y + 2, w - 2 * radius, 1, kGoldDim);
}
void drawHeroArt() {
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const int dx = x - 180, dy = y - 180;
            const int d2 = dx * dx + dy * dy;
            // One circular edge is drawn separately. Do not compose the
            // old double rings into the user artwork.
            if (d2 > 173 * 173) { pixel(x, y, kBg); continue; }

            int red = 7, green = y < 220 ? 20 : 13, blue = y < 220 ? 26 : 18;
            if (gHasArt && y < 150) {
                const uint16_t swapped = gArt[y * 360 + x];
                const uint16_t rgb = uint16_t((swapped >> 8) | (swapped << 8));
                const int ar = ((rgb >> 11) & 31) * 255 / 31;
                const int ag = ((rgb >> 5) & 63) * 255 / 63;
                const int ab = (rgb & 31) * 255 / 31;
                const int opacity = 255; // aperture and edge alpha come from the approved master asset
                red = (ar * opacity + red * (255 - opacity)) / 255;
                green = (ag * opacity + green * (255 - opacity)) / 255;
                blue = (ab * opacity + blue * (255 - opacity)) / 255;
            }
            pixel(x, y, color(unsigned(red), unsigned(green), unsigned(blue)));
        }
    }

}
// Antialias by integrating sixteen subpixel samples from the larger bundled
// GFX glyphs. Labels are downsampled from 18pt shapes rather than rendering
// jagged 5x7 uppercase blocks or stretching small text.
void aaText(TextRect rect, const char *text, const GFXfont &font,
            int desiredHeight, uint16_t ink) {
    const FontExtents ext = getFontExtents(font, text);
    if (!ext.visible || rect.w <= 0 || rect.h <= 0) return;
    const float scale = std::min({0.90f, float(desiredHeight) / float(ext.height()),
                                   float(rect.h) / float(ext.height()),
                                   float(rect.w) / float(ext.width())});
    if (scale <= 0.0f) return;
    const int outW = std::max(1, int(ext.width() * scale + 0.5f));
    const int outH = std::max(1, int(ext.height() * scale + 0.5f));
    const int offsetX = rect.x + (rect.w - outW) / 2;
    const int offsetY = rect.y + (rect.h - outH) / 2;
    const uint16_t actual = uint16_t((ink >> 8) | (ink << 8));
    const uint8_t red = uint8_t(((actual >> 11) & 31) * 255 / 31);
    const uint8_t green = uint8_t(((actual >> 5) & 63) * 255 / 63);
    const uint8_t blue = uint8_t((actual & 31) * 255 / 31);
    int pen = 0;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text);
         *p; ++p) {
        if (*p < font.first || *p > font.last) continue;
        const GFXglyph &glyph = font.glyph[*p - font.first];
        const uint8_t *bits = font.bitmap + glyph.bitmapOffset;
        const float posX = (pen + glyph.xOffset - ext.x0) * scale;
        const float posY = (glyph.yOffset - ext.y0) * scale;
        const int left = std::max(0, int(posX));
        const int top = std::max(0, int(posY));
        const int right = std::min(outW, int(posX + glyph.width * scale + 1.0f));
        const int bottom = std::min(outH, int(posY + glyph.height * scale + 1.0f));
        for (int dy = top; dy < bottom; ++dy) {
            for (int dx = left; dx < right; ++dx) {
                int coverage = 0;
                for (int sy = 0; sy < 4; ++sy) {
                    const int sourceY = int((dy + (sy + 0.5f) * 0.25f - posY) / scale);
                    if (sourceY < 0 || sourceY >= glyph.height) continue;
                    for (int sx = 0; sx < 4; ++sx) {
                        const int sourceX = int((dx + (sx + 0.5f) * 0.25f - posX) / scale);
                        if (sourceX < 0 || sourceX >= glyph.width) continue;
                        const int bit = sourceY * glyph.width + sourceX;
                        if ((bits[bit >> 3] & (0x80u >> (bit & 7))) != 0)
                            ++coverage;
                    }
                }
                if (coverage) {
                    const int screenX = offsetX + dx, screenY = offsetY + dy;
                    if (screenX >= rect.x && screenX < rect.x + rect.w &&
                        screenY >= rect.y && screenY < rect.y + rect.h)
                        blendInk(screenX, screenY, red, green, blue,
                                 coverage * 255 / 16);
                }
            }
        }
        pen += glyph.xAdvance;
    }
}

const AaGlyph *glyphForAa(const AaFace &font, unsigned char c) {
    for (unsigned i = 0; i < font.count; ++i)
        if (font.glyph[i].character == c) return &font.glyph[i];
    return nullptr;
}
void atlasText(TextRect rect, const char *text, int fontSize,
               uint16_t ink) {
    if (!gAaReady) {
        aaText(rect, text, fontSize == 2 ? FreeSerif24pt7b : FreeSans18pt7b,
               fontSize == 2 ? 44 : fontSize == 1 ? 20 : 11, ink);
        return;
    }
    const AaFace &face = gAaFaces[std::clamp(fontSize, 0, 2)];
    int pen = 0, minX = 0, maxX = 0, minY = 0, maxY = 0;
    bool hasGlyphs = false;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text);
         *p; ++p) {
        const unsigned char ch = static_cast<unsigned char>(
            std::toupper(static_cast<unsigned char>(*p)));
        const AaGlyph *g = glyphForAa(face, ch);
        if (!g) continue;
        if (g->width && g->height) {
            minX = hasGlyphs ? std::min(minX, pen + int(g->xBearing)) : pen + int(g->xBearing);
            maxX = std::max(maxX, pen + int(g->xBearing) + int(g->width));
            minY = hasGlyphs ? std::min(minY, int(g->yBearing)) : int(g->yBearing);
            maxY = std::max(maxY, int(g->yBearing) + int(g->height));
            hasGlyphs = true;
        }
        pen += g->advance;
    }
    if (!hasGlyphs) return;
    if ((maxX - minX > rect.w || maxY - minY > rect.h) && fontSize > 0) {
        atlasText(rect, text, fontSize - 1, ink);
        return;
    }
    const int x0 = rect.x + (rect.w - (maxX - minX)) / 2 - minX;
    const int baseline = rect.y + (rect.h - (maxY - minY)) / 2 - minY;
    const uint16_t rgb = uint16_t((ink >> 8) | (ink << 8));
    const uint8_t red = uint8_t(((rgb >> 11) & 31u) * 255u / 31u);
    const uint8_t green = uint8_t(((rgb >> 5) & 63u) * 255u / 63u);
    const uint8_t blue = uint8_t((rgb & 31u) * 255u / 31u);
    pen = 0;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text);
         *p; ++p) {
        const unsigned char ch = static_cast<unsigned char>(
            std::toupper(static_cast<unsigned char>(*p)));
        const AaGlyph *g = glyphForAa(face, ch);
        if (!g) continue;
        for (int gy = 0; gy < g->height; ++gy) {
            for (int gx = 0; gx < g->width; ++gx) {
                const size_t off = size_t(gy) * size_t(g->width) + size_t(gx);
                const uint8_t packed = g->bitmap[off >> 1];
                const int coverage = int((off & 1) ? (packed & 15u) : (packed >> 4));
                // A calibrated alpha ramp preserves sub-pixel edge coverage
                // without treating low-coverage samples as black/white. The
                // previous hard cutoff made diagonal serif edges look jagged.
                constexpr uint8_t kCoverageAlpha[16] = {
                    0, 8, 22, 39, 58, 78, 99, 121,
                    143, 164, 184, 203, 221, 235, 247, 255
                };
                const int opacity = kCoverageAlpha[coverage];
                if (opacity) {
                    const int px = x0 + pen + g->xBearing + gx;
                    const int py = baseline + g->yBearing + gy;
                    if (px >= rect.x && px < rect.x + rect.w &&
                        py >= rect.y && py < rect.y + rect.h)
                        blendInk(px, py, red, green, blue, opacity);
                }
            }
        }
        pen += g->advance;
    }
}

enum class BottomAnimation : uint8_t { None, Slide, Pulse, SnapBack };
BottomAnimation gBottomAnimation = BottomAnimation::None;
int64_t gAnimationStartedUs = 0;
int gAnimatedTile = -1;
int gSlideDirection = 1;
float gAnimationProgress = 1.0f;
float gSlideStartFraction = 0.0f;
int gSnapFromOffset = 0;

// Antialiased icon strokes at native resolution (only ~20px per icon).
// No text labels are rendered on the bottom dashboard row.
void softStroke(float ax, float ay, float bx, float by, float thickness,
                uint8_t r, uint8_t g, uint8_t b) {
    const float dx = bx - ax, dy = by - ay;
    const float length2 = dx * dx + dy * dy;
    const int left = std::max(0, int(std::floor(std::min(ax, bx) - thickness - 2)));
    const int right = std::min(359, int(std::ceil(std::max(ax, bx) + thickness + 2)));
    const int top = std::max(0, int(std::floor(std::min(ay, by) - thickness - 2)));
    const int bottom = std::min(359, int(std::ceil(std::max(ay, by) + thickness + 2)));
    for (int y = top; y <= bottom; ++y) for (int x = left; x <= right; ++x) {
        const float t = length2 > 0.001f ?
            std::clamp(((x + .5f - ax) * dx + (y + .5f - ay) * dy) / length2,
                       0.0f, 1.0f) : 0.0f;
        const float px = ax + t * dx, py = ay + t * dy;
        const float dist = std::sqrt((x + .5f - px) * (x + .5f - px) +
                                     (y + .5f - py) * (y + .5f - py));
        const float alpha = std::clamp(thickness * .5f + .7f - dist, 0.0f, 1.0f);
        if (alpha > 0) blendInk(x, y, r, g, b, int(alpha * 240));
    }
}
void softDisc(float cx, float cy, float radius,
              uint8_t r, uint8_t g, uint8_t b, bool hollow = false) {
    for (int y = std::max(0,int(cy-radius-2)); y <= std::min(359,int(cy+radius+2)); ++y)
        for (int x = std::max(0,int(cx-radius-2)); x <= std::min(359,int(cx+radius+2)); ++x) {
            const float dist = std::sqrt((x+.5f-cx)*(x+.5f-cx) +
                                         (y+.5f-cy)*(y+.5f-cy));
            const float delta = hollow ? std::fabs(dist-radius) : dist-radius;
            const float alpha = std::clamp(.9f-delta,0.0f,1.0f);
            if(alpha>0) blendInk(x,y,r,g,b,int(alpha*235));
        }
}
// Exact-size antialiased icon, with the approved color unchanged on selection.
// Uploaded icons are immutable, content-addressed RGBA files. A bounded
// display-task cache keeps SPIFFS reads out of normal carousel frames.
struct UploadedIcon {
    uint32_t ref=0,used=0;
    uint8_t *pixels=nullptr;
    bool valid=false;
};
UploadedIcon gUploadedIcons[8]{};
uint32_t gUploadedUse=0;
const uint8_t *uploadedPixels(uint32_t ref) {
    if(!ref) return nullptr;
    UploadedIcon *slot=&gUploadedIcons[0];
    for(auto &e:gUploadedIcons) {
        if(e.ref==ref) {e.used=++gUploadedUse;return e.valid?e.pixels:nullptr;}
        if(!e.ref || (slot->ref && e.used<slot->used)) slot=&e;
    }
    slot->ref=ref;slot->used=++gUploadedUse;slot->valid=false;
    if(!slot->pixels) slot->pixels=static_cast<uint8_t *>(
        heap_caps_malloc(mtg_protocol::kIconBytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!slot->pixels) return nullptr;
    char path[40];mtg_protocol::iconPath(path,ref);
    FILE *file=std::fopen(path,"rb");
    if(!file) return nullptr;
    const bool complete=std::fread(slot->pixels,1,mtg_protocol::kIconBytes,file)==mtg_protocol::kIconBytes &&
        std::fgetc(file)==EOF;
    std::fclose(file);
    if(!complete) return nullptr;
    slot->valid=mtg_protocol::crc32(slot->pixels,mtg_protocol::kIconBytes)==ref;
    return slot->valid?slot->pixels:nullptr;
}
bool drawUploadedIcon(int x,int y,uint32_t ref,int size=24) {
    const uint8_t *rgba=uploadedPixels(ref);
    if(!rgba) return false;
    if(size==24) {assetBlit(rgba,x,y,24,24);return true;}
    // The smaller plaque icon uses coverage-weighted box filtering so
    // transparent edges retain their original color.
    for(int py=0;py<size;++py) for(int px=0;px<size;++px) {
        int r=0,g=0,b=0,a=0,n=0;
        for(int sy=py*24/size;sy<(py+1)*24/size;++sy)
            for(int sx=px*24/size;sx<(px+1)*24/size;++sx) {
                const auto *p=rgba+(sy*24+sx)*4;
                r+=p[0]*p[3];g+=p[1]*p[3];b+=p[2]*p[3];a+=p[3];++n;
            }
        if(a && n) blendInk(x+px,y+py,r/a,g/a,b/a,a/n);
    }
    return true;
}
void drawTrackerIcon(int x,int y,mtg_icons::Icon icon,uint32_t custom=0) {
    if(custom && drawUploadedIcon(x,y,custom)) return;
    const auto &s=mtg_icons::sprite(icon);
    for(int py=0;py<mtg_icons::kSize;++py)
        for(int px=0;px<mtg_icons::kSize;++px) {
            const int alpha=s.alpha[py*mtg_icons::kSize+px];
            if(alpha)blendInk(x+px,y+py,s.red,s.green,s.blue,alpha);
        }
}
// The reference has beautiful jewel-enamel teal and antique-brass counter
// frames. Reuse those actual pixels (compressed into 106x25) instead of
// replacing them with blank software rectangles. The animation still moves
// these independently, and they are omitted when the slot is empty.
// Prefilter two original metallic counter plaques ONCE into PSRAM. Their
// smaller size is resampled with bilinear premultiplied-alpha filtering.
// During finger movement we composite only the cached 106x25 pixels, avoiding
// per-frame palette lookups and preserving the web-like carousel response.
// This blit is the only renderer for decorative pieces. The assets contain
// no values or fonts and were generated at their final sizes (zero scaling).
// gCounterClip remains active during touch-following carousel transitions.
void assetBlit(const uint8_t *rgba,int x,int y,int w,int h) {
    for (int py=0;py<h;++py) {
        const int sy=y+py;
        if (sy<0||sy>=kHeight) continue;
        for(int px=0;px<w;++px) {
            const int sx=x+px;
            if(sx<0||sx>=kWidth)continue;
            const size_t pos=(size_t(py)*size_t(w)+size_t(px))*4u;
            const uint8_t alpha=rgba[pos+3];
            if(alpha)
                blendInk(sx,sy,rgba[pos],rgba[pos+1],rgba[pos+2],alpha);
        }
    }
}
void drawPaintedCounterFrame(int x,int y,int slot,bool selected) {
    const uint8_t *const bitmap=slot==0 ?
       (selected?tealSelectedAsset:tealAsset):
       (selected?brassSelectedAsset:brassAsset);
    assetBlit(bitmap,x,y,mtg_ui::kOptionalLeft.w,mtg_ui::kOptionalLeft.h);
}

void drawSmallCounter(int x,int y,const MtgTile &tile,int index) {
    // Single exact-size sprite, never a second outline over the frame.
    const bool pulse=gBottomAnimation==BottomAnimation::Pulse &&
                     gAnimatedTile==index && gAnimationProgress<0.5f;
    drawPaintedCounterFrame(x,y,index,tile.selected||pulse);
    drawTrackerIcon(x+11,y+4,tile.icon,tile.customIcon);
    char value[20];
    std::snprintf(value,sizeof(value),"%d",tile.value);
    // The master has a built-in separator; only the dynamic value is drawn.
    atlasText({x+43,y+5,38,22},value,1,tile.selected?kTeal:kIvory);
}

void drawCachedCounter(int x,int y,const MtgTile &tile,int slot) {
    const bool pulse=gBottomAnimation==BottomAnimation::Pulse &&
        gAnimatedTile==slot && gAnimationProgress<0.5f;
    const auto &r=slot==0?mtg_ui::kOptionalLeft:mtg_ui::kOptionalRight;
    const SpriteKey key{slot,tile.value,static_cast<int>(tile.icon),
                        tile.selected,"",tile.customIcon};
    // Pulse affects the frame but not the number color, so distinguish it.
    SpriteKey visual=key;
    if(pulse) visual.kind+=2;
    auto paint=[&](int px,int py){drawSmallCounter(px,py,tile,slot);};
    if(!drawCachedSprite(gCounterSprites,visual,r.x,r.y,r.w,r.h,x,y,paint))
        paint(x,y);
}
void drawEditCounterButton() {
    assetBlit(pencilAsset,mtg_ui::kEditButton.x,mtg_ui::kEditButton.y,
              mtg_ui::kEditButton.w,mtg_ui::kEditButton.h);
}


// Native-resolution HUD components. The previous UI extracted shapes from a
// photograph and erased numbers with rectangular patches, cutting Life,
// opponent and circular borders. These components have complete geometry and
// are independently composited over the deck artwork.

// The editor has its own native title-case glyphs. The main-page font atlas,
// glyph metrics, colours and every existing dashboard text call remain unchanged.
mtg_editor_font::Font gEditorFont;
bool gEditorFontAttempted = false;
bool gEditorFontReady = false;
void drawEditorLabel(TextRect rect,const char *label) {
    if (!gEditorFontAttempted) {
        gEditorFontAttempted=true;
        gEditorFontReady=gEditorFont.load(fullEditorFontStart,
            size_t(fullEditorFontEnd-fullEditorFontStart));
        if (!gEditorFontReady) ESP_LOGE(kTag,"Invalid editor font asset");
    }
    if (!gEditorFontReady) return; // build-time validation also checks every glyph
    char text[36]{};
    mtg_editor_font::asciiLabel(label,text,sizeof(text));
    int left=0;
    const mtg_editor_font::Face *face=&gEditorFont.faces[0];
    for (int i=0;i<mtg_editor_font::kFaceCount;++i) {
        face=&gEditorFont.faces[i];
        if (mtg_editor_font::width(*face,text,left)<=rect.w) break;
    }
    if (mtg_editor_font::width(*face,text,left)>rect.w) {
        int n=std::min(int(std::strlen(text)),int(sizeof(text))-4);
        do {
            text[n]='.';text[n+1]='.';text[n+2]='.';text[n+3]=0;
            if (mtg_editor_font::width(*face,text,left)<=rect.w || n==0) break;
            --n;
        } while (true);
    }
    // Position the actual leftmost ink, not the typographic advance box,
    // at rect.x. Every label starts exactly 5 physical pixels after its icon.
    int pen=rect.x-left;
    const int baseline=rect.y+(rect.h+int(face->size)*7/10)/2;
    for (const unsigned char *p=reinterpret_cast<const unsigned char *>(text);*p;++p) {
        const auto &glyph=face->glyphs[*p-32];
        for (int gy=0;gy<glyph.height;++gy)
            for (int gx=0;gx<glyph.width;++gx) {
                const int x=pen+glyph.left+gx,y=baseline+glyph.top+gy;
                if(x>=rect.x && x<rect.x+rect.w && y>=rect.y && y<rect.y+rect.h)
                    blendInk(x,y,247,231,189,glyph.alpha[gy*glyph.width+gx]);
            }
        pen+=glyph.advance;
    }
}

// Only the count, rows and proportional scroll thumb are live. The fixed
// title, bezel, divider, arrows and DONE lettering are the approved pixels.
void drawEditDynamic(const MtgGameView &view) {
    using namespace mtg_scroll;
    char count[24];
    std::snprintf(count,sizeof(count),"%d SELECTED",view.selectedTrackerCount);
    atlasText({137,kCountTop,86,kCountBottom-kCountTop},count,0,kIvory);
    gCounterClip=true;
    gClipLeft=kListLeft;gClipRight=kListRight-1;
    gClipTop=kViewportTop;gClipBottom=kViewportBottom-1;
    for (int i=0;i<view.choiceCount && i<kVisibleRows;++i) {
        const int y=kViewportTop+kRowInsetY+i*kRowHeight-view.editRowOffsetPx;
        const auto &choice=view.choices[i];
        auto paint=[&](int x,int rowY) {
            assetBlit(fullEditorRow,x,rowY,kListRight-kListLeft,kRowArtHeight);
            assetBlit(choice.checked?fullEditorCheckOn:fullEditorCheckOff,
                      x+kCheckX-kListLeft,rowY+4,20,20);
            drawTrackerIcon(x+kIconX-kListLeft,rowY+2,choice.icon,choice.customIcon);
            drawEditorLabel({x+kLabelX-kListLeft,rowY,kLabelRight-kLabelX,kRowArtHeight},choice.label);
        };
        const SpriteKey key{0,0,static_cast<int>(choice.icon),choice.checked,choice.label,choice.customIcon};
        if(!drawCachedSprite(gEditorSprites,key,kListLeft,kViewportTop+kRowInsetY,
            kListRight-kListLeft,kRowArtHeight,kListLeft,y,paint))
            paint(kListLeft,y);
    }
    gCounterClip=false;

    constexpr int trackHeight=kTrackBottom-kTrackTop;
    const int contentPx=std::max(kViewportHeight,view.editTotalRows*kRowHeight);
    const int thumbH=std::clamp(trackHeight*kViewportHeight/contentPx,16,trackHeight);
    const int thumbY=kTrackTop+(view.editMaxScrollPx>0?
        view.editScrollPx*(trackHeight-thumbH)/view.editMaxScrollPx:0);
    // Retain the actual painted gold thumb caps; scale only its middle.
    constexpr int cap=4;
    for(int row=0;row<thumbH;++row) {
        int src;
        if(row<cap) src=row;
        else if(row>=thumbH-cap) src=kThumbSourceHeight-(thumbH-row);
        else src=cap+(row-cap)*(kThumbSourceHeight-2*cap)/(thumbH-2*cap);
        assetBlit(fullEditorThumb+size_t(src)*kThumbWidth*4u,kThumbX,thumbY+row,kThumbWidth,1);
    }
}

// Full-page renderer: no dashboard chrome behind this screen. The real deck
// RGB565 artwork is composited under the transparent header aperture.
void drawFullEditor(const MtgGameView &view) {
    std::fill_n(gFrame,size_t(kWidth)*kHeight,color(7,18,17));
    if (gHasArt) {
        // Existing synced artwork occupies the upper 205px. Centre-crop it
        // to the shallow editor banner, preserving aspect ratio.
        for(int y=0;y<72;++y) {
            const int sy=std::clamp(102+(y-40)*360/256,0,204);
            for(int x=0;x<kWidth;++x) {
                const int sx=std::clamp((x-52)*360/256,0,359);
                pixel(x,y,gArt[sy*360+sx]);
            }
        }
    }
    assetBlit(fullEditorAsset,0,0,360,360);
    if (!gHasArt) atlasText({115,27,130,16},"SYNC ART",0,kMuted);
    gEditBaseValid=false;
    if (gEditBase) {
        std::memcpy(gEditBase,gFrame,360u*360u*2u);
        gEditBaseValid=true;
    }
    drawEditDynamic(view);
}

// Scroll changes only this band, preserving the title, artwork, and footer.
void drawEditScrollOnly(const MtgGameView &view) {
    if (!gEditBase) return;
    for(int y=mtg_scroll::kCountTop;y<mtg_scroll::kViewportBottom;++y)
        std::memcpy(gFrame+size_t(y)*360u,gEditBase+size_t(y)*360u,360u*2u);
    drawEditDynamic(view);
}

// Damage plaques, labels and totals travel together as one component.
// The gilded container, title, side controls and rest of the HUD stay put.
// These are functional icons, not typeface glyphs. The old thin plus/minus
// disappeared against the jewel highlights. Preserve the painted gold
// surroundings; use a single dark, high-contrast center for each symbol.
void drawDamageControls() {
    constexpr int y=mtg_ui::kDamageControlY;
    for (const int x : {mtg_ui::kDamageRemoveX,mtg_ui::kDamageAddX}) {
        softDisc(float(x),float(y),9.5f,5,24,27);
        softStroke(float(x-5),float(y),float(x+5),float(y),3.0f,255,238,187);
        if(x==mtg_ui::kDamageAddX)
            softStroke(float(x),float(y-5),float(x),float(y+5),3.0f,255,238,187);
    }
}
void drawDamagePage(const int *indices,const int *values,int selected,int shift,
                    bool cached=false) {
    for(int slot=0;slot<3;++slot) {
        const int opponent=indices[slot];
        if(!opponent)continue;
        const auto &r=mtg_ui::kPlayers[slot];
        const int x=r.x+shift;
        if (x+r.w<=mtg_ui::kDamageLeft || x>mtg_ui::kDamageRight) continue;
        const bool active=selected==opponent-1;
        auto paint=[&](int px,int py) {
            assetBlit(active?playerSelectedAsset:playerAsset,px,py,r.w,r.h);
            char player[16],number[24];
            std::snprintf(player,sizeof(player),"P%d",opponent);
            atlasText({px+17,py+5,53,10},player,0,kGold);
            std::snprintf(number,sizeof(number),"%d",values[slot]);
            atlasText({px+13,py+16,61,19},number,1,active?kTeal:kIvory);
        };
        const SpriteKey key{opponent,values[slot],0,active,""};
        if(!cached || !drawCachedSprite(gDamageSprites,key,r.x,r.y,r.w,r.h,x,r.y,paint))
            paint(x,r.y);
    }
}

struct DamageMotion {
    bool active=false, commit=false;
    int fromOffset=0, toOffset=0;
    int64_t startedUs=0;
    int oldIndices[3]{}, oldValues[3]{};
    int neighborIndices[3]{}, neighborValues[3]{};
};
DamageMotion gDamageMotion{};

void beginDamageMotion(const MtgGameView &old,const MtgGameView &now) {
    if (!gBackdrop || !gBackdropValid || now.damageDragActive) {
        gDamageMotion.active=false;
        return;
    }
    const bool commit=old.damagePage!=now.damagePage;
    if (!commit && old.damagePlayers!=now.damagePlayers) {
        gDamageMotion.active=false;
        return;
    }
    if (!commit && !(old.damageDragActive && old.damageDragOffsetPx!=0)) return;
    gDamageMotion=DamageMotion{};
    gDamageMotion.active=true;
    gDamageMotion.commit=commit;
    // Arm the clock after the first LCD transfer, not during cache setup.
    gDamageMotion.startedUs=0;
    for(int i=0;i<3;++i) {
        gDamageMotion.oldIndices[i]=old.damageIndices[i];
        gDamageMotion.oldValues[i]=old.damageValues[i];
        gDamageMotion.neighborIndices[i]=old.damageDragIndices[i];
        gDamageMotion.neighborValues[i]=old.damageDragValues[i];
    }
    if (commit) {
        const int direction=now.damagePage>old.damagePage?-1:1;
        gDamageMotion.toOffset=direction*mtg_ui::kDamageTravel;
        if (old.damageDragActive && old.damageDragOffsetPx*direction>0)
            gDamageMotion.fromOffset=old.damageDragOffsetPx;
    } else {
        gDamageMotion.fromOffset=old.damageDragOffsetPx;
    }
}

void drawDamageStrip(const MtgGameView &view) {
    if (!gBackdrop || !gBackdropValid) return;
    constexpr int width=mtg_ui::kDamageRight-mtg_ui::kDamageLeft+1;
    for(int y=mtg_ui::kDamageTop;y<=mtg_ui::kDamageBottom;++y) {
        const size_t pos=size_t(y)*kWidth+mtg_ui::kDamageLeft;
        std::memcpy(gFrame+pos,gBackdrop+pos,size_t(width)*2);
    }
    gCounterClip=true;
    gClipLeft=mtg_ui::kDamageLeft;gClipRight=mtg_ui::kDamageRight;
    gClipTop=mtg_ui::kDamageTop;gClipBottom=mtg_ui::kDamageBottom;
    if (view.damageDragActive) {
        const int offset=view.damageDragOffsetPx;
        drawDamagePage(view.damageIndices,view.damageValues,view.selectedDamage,offset,true);
        if (offset && view.damageDragTargetPage>=0)
            drawDamagePage(view.damageDragIndices,view.damageDragValues,
                           view.selectedDamage,offset+(offset<0?mtg_ui::kDamageTravel:-mtg_ui::kDamageTravel),true);
    } else if (gDamageMotion.active) {
        const float p=gDamageMotion.startedUs?
            mtg_menu_slide::progress(esp_timer_get_time()-gDamageMotion.startedUs):0.0f;
        const float ease=mtg_menu_slide::ease(p);
        const int offset=int(std::lround(gDamageMotion.fromOffset+
                            (gDamageMotion.toOffset-gDamageMotion.fromOffset)*ease));
        if(p>=1.0f) {
            gDamageMotion.active=false;
            drawDamagePage(view.damageIndices,view.damageValues,view.selectedDamage,0);
        } else if(gDamageMotion.commit) {
            drawDamagePage(gDamageMotion.oldIndices,gDamageMotion.oldValues,
                           view.selectedDamage,offset,true);
            drawDamagePage(view.damageIndices,view.damageValues,view.selectedDamage,
                           offset-gDamageMotion.toOffset,true);
        } else {
            drawDamagePage(view.damageIndices,view.damageValues,view.selectedDamage,offset,true);
            drawDamagePage(gDamageMotion.neighborIndices,gDamageMotion.neighborValues,
                           view.selectedDamage,offset+(gDamageMotion.fromOffset<0?
                           mtg_ui::kDamageTravel:-mtg_ui::kDamageTravel),true);
        }
    } else {
        drawDamagePage(view.damageIndices,view.damageValues,view.selectedDamage,0);
    }
    gCounterClip=false;
}

// Independent 360px menu shells extracted from the approved pair.
// RGB565 + alpha keeps flash usage lower than two full RGBA8888 layers.
// Static fallback for a low-memory configuration. The normal menu uses
// the dedicated fast path below; never block the dashboard on allocations.
void drawMainMenu(const MtgGameView &view) {
    constexpr size_t pixels=360u*360u;
    const uint8_t *shell=menuAsset+(view.menuSaved?pixels*3u:0);
    const uint8_t *alpha=shell+pixels*2u;
    loadArtFor(view);
    const uint16_t dark=color(5,20,15);
    for(int y=0;y<360;++y) for(int x=0;x<360;++x) {
        const size_t pos=size_t(y)*360u+x;
        const uint16_t rgb=uint16_t(shell[pos*2u])|uint16_t(shell[pos*2u+1])<<8;
        if(alpha[pos]==255) { gFrame[pos]=uint16_t((rgb>>8)|(rgb<<8)); continue; }
        const int sy=std::clamp(y-21,0,204);
        gFrame[pos]=gHasArt?gArt[sy*360+x]:dark;
        if(alpha[pos]) blendInk(x,y,((rgb>>11)&31)*255/31,
            ((rgb>>5)&63)*255/63,(rgb&31)*255/31,alpha[pos]);
    }
    aaText({38,177,284,24},view.deckCount?view.deckName:"NO DECKS",FreeSerif24pt7b,20,kIvory);
    char position[24];
    std::snprintf(position,sizeof(position),"%d / %d",view.deckCount?view.deckIndex+1:0,view.deckCount);
    aaText({150,204,60,16},position,FreeSerif24pt7b,13,kIvory);
    if(!view.deckCount) {
        fillRect(78,260,204,26,dark);
        aaText({80,260,200,26},"SYNC FROM DESKTOP",FreeSerif24pt7b,14,kIvory);
    } else if(!gHasArt) aaText({72,100,216,30},"SYNC ART",FreeSerif24pt7b,18,kIvory);
}
bool menuCacheAvailable() {
    return gMenuShells[0] && gMenuScratch && gMenuArt[0] && gMenuArt[1] &&
        gMenuNames[0] && gMenuNames[1];
}
// Decode fixed shell pixels once, and cache contiguous aperture spans.
// Opaque rim/header/button pixels never enter the animation compositor.
void prepareMenuShell(bool saved) {
    const int slot=saved?1:0;
    auto &mask=gMenuMasks[slot];
    gMenuBase=gMenuShells[slot]?gMenuShells[slot]:gMenuShells[0];
    if(gMenuShells[slot] && mask.ready) {
        gMenuTop=mask.top;gMenuBottom=mask.bottom;gMenuShellSaved=saved;
        return;
    }
    constexpr size_t pixels=360u*360u;
    const uint8_t *shell=menuAsset+(saved?pixels*3u:0);
    const uint8_t *alpha=shell+pixels*2u;
    mask.runs.clear();
    gMenuTop=kMenuNameTop;
    gMenuBottom=kMenuNameTop+kMenuNameRows;
    for(int y=0;y<360;++y) {
        const size_t row=size_t(y)*360u;
        for(int x=0;x<360;++x) {
            const size_t n=row+x;
            gMenuBase[n]=uint16_t(shell[n*2u])<<8|shell[n*2u+1];
        }
        for(int x=0;x<360;) {
            if(alpha[row+x]==255) { ++x; continue; }
            const int first=x;
            const bool blend=alpha[row+x]!=0;
            while(x<360 && alpha[row+x]!=255 &&
                  (alpha[row+x]!=0)==blend) ++x;
            mask.runs.push_back({uint16_t(y),uint16_t(first),uint16_t(x-first),blend});
            gMenuTop=std::min(gMenuTop,y);
            gMenuBottom=std::max(gMenuBottom,y+1);
        }
    }
    mask.top=gMenuTop;mask.bottom=gMenuBottom;
    mask.ready=gMenuShells[slot]!=nullptr && gMenuShells[1]!=nullptr;
    gMenuShellSaved=saved;
}
bool menuSlotAvailable(int slot) {
    return gMenuArt[slot] && gMenuNames[slot];
}
void swapMenuSlots(int a,int b) {
    if(a==b) return;
    std::swap(gMenuArt[a],gMenuArt[b]);
    std::swap(gMenuNames[a],gMenuNames[b]);
    std::swap(gMenuKeys[a],gMenuKeys[b]);
}
// Read only the visible 205-row artwork strip, not the unused 155 rows.
// Use the already loaded dashboard art when available. Never alter gArt
// during prefetch: the gameplay renderer owns its independent cache.
bool readMenuArt(const MtgGameView &view,uint16_t *dst) {
    constexpr size_t count=360u*kMenuArtRows;
    if(gHasArt && gArt && gLoadedArtRevision==view.artworkRevision &&
        std::strcmp(gLoadedArtId,view.deckId)==0) {
        std::memcpy(dst,gArt,count*sizeof(uint16_t));
        return true;
    }
    if(!view.deckId[0]) return false;
    char path[48];
    std::snprintf(path,sizeof(path),"/mtg/a%08lX.rgb",
        static_cast<unsigned long>(mtg_protocol::textCrc(view.deckId)));
    FILE *file=std::fopen(path,"rb");
    if(!file) return false;
    bool valid=std::fseek(file,0,SEEK_END)==0 &&
        std::ftell(file)==360L*360L*2L &&
        std::fseek(file,0,SEEK_SET)==0 &&
        std::fread(dst,sizeof(uint16_t),count,file)==count;
    std::fclose(file);
    return valid;
}
void prepareMenuContent(const MtgGameView &view,int slot=0) {
    if(menuContentMatches(slot,view)) return;
    auto *art=gMenuArt[slot];
    auto *names=gMenuNames[slot];
    // Scratch rasterization is offscreen and always restores gFrame.
    // Prefetch must never leave the currently visible frame corrupted.
    if(!readMenuArt(view,art)) {
        const auto dark=color(5,20,15);
        std::fill_n(art,360u*kMenuArtRows,dark);
        if(view.deckCount) {
            std::memcpy(gMenuScratch,gFrame+100*360,360u*30*2u);
            fillRect(0,100,360,30,dark);
            aaText({72,100,216,30},"SYNC ART",FreeSerif24pt7b,18,kIvory);
            std::memcpy(art+79*360,gFrame+100*360,360u*30*2u);
            std::memcpy(gFrame+100*360,gMenuScratch,360u*30*2u);
        }
    }
    std::memcpy(gMenuScratch,gFrame+kMenuNameTop*360,360u*kMenuNameRows*2u);
    fillRect(0,kMenuNameTop,360,kMenuNameRows,0);
    aaText({38,177,284,24},view.deckCount?view.deckName:"NO DECKS",
           FreeSerif24pt7b,20,color(255,255,255));
    for(int i=0;i<360*kMenuNameRows;++i) {
        const uint16_t p=gFrame[kMenuNameTop*360+i];
        const uint16_t rgb=uint16_t((p>>8)|(p<<8));
        names[i]=uint8_t((((rgb>>5)&63)*255+31)/63);
    }
    std::memcpy(gFrame+kMenuNameTop*360,gMenuScratch,360u*kMenuNameRows*2u);
    auto &key=gMenuKeys[slot];
    std::snprintf(key.id,sizeof(key.id),"%s",view.deckId);
    std::snprintf(key.name,sizeof(key.name),"%s",view.deckName);
    key.revision=view.artworkRevision;
    key.deckCount=view.deckCount;
    key.valid=true;
}
void selectMenuContent(const MtgGameView &view,bool animate) {
    if(animate) swapMenuSlots(0,1);
    if(!menuContentMatches(0,view)) {
        // Never evict the outgoing page during an active slide.
        for(int slot=animate?2:1;slot<kMenuSlots;++slot)
            if(menuSlotAvailable(slot) && menuContentMatches(slot,view)) {
                swapMenuSlots(0,slot);break;
            }
    }
    prepareMenuContent(view);
}
bool prefetchMenuNeighbor(const MtgGameView &view) {
    // Two spare slots retain both adjacent decks; on a two-deck library
    // the outgoing slot is sufficient. Prefer the direction of travel.
    for(int i=0;i<2;++i) {
        const int side=view.menuDirection<0?i:1-i;
        const auto &hint=view.menuNeighbors[side];
        if(!hint.id[0]) continue;
        MtgGameView neighbor{};
        neighbor.deckCount=view.deckCount;
        neighbor.artworkRevision=view.artworkRevision;
        std::snprintf(neighbor.deckId,sizeof(neighbor.deckId),"%s",hint.id);
        std::snprintf(neighbor.deckName,sizeof(neighbor.deckName),"%s",hint.name);
        bool found=false;
        for(int slot=0;slot<kMenuSlots;++slot)
            found |= menuSlotAvailable(slot) && menuContentMatches(slot,neighbor);
        if(found) continue;
        // Protect a cached neighbor of the current deck when filling the
        // other spare slot. Each idle pass does at most one flash read.
        for(int slot=2;slot<kMenuSlots;++slot) {
            if(!menuSlotAvailable(slot)) continue;
            const auto &key=gMenuKeys[slot];
            const bool protectedKey=key.valid && key.revision==view.artworkRevision &&
                (std::strcmp(key.id,view.menuNeighbors[0].id)==0 ||
                 std::strcmp(key.id,view.menuNeighbors[1].id)==0);
            if(protectedKey) continue;
            prepareMenuContent(neighbor,slot);
            return true;
        }
    }
    return false;
}
// Two memcpy operations at most for each transparent span. Partial-alpha
// trim is blended only where needed. The artwork never moves the mask.
void drawCachedMenuFrame(int shift) {
    constexpr size_t pixels=360u*360u;
    const uint8_t *shell=menuAsset+(gMenuShellSaved?pixels*3u:0);
    const uint8_t *alpha=shell+pixels*2u;
    // Clear only the title band: old glyphs must not leave trails.
    std::memcpy(gFrame+kMenuNameTop*360,gMenuBase+kMenuNameTop*360,
                360u*kMenuNameRows*2u);
    for(const auto &r:gMenuMasks[gMenuShellSaved?1:0].runs) {
        const int y=r.y;
        const int sy=std::clamp(y-21,0,kMenuArtRows-1);
        const size_t row=size_t(y)*360u;
        mtg_menu_slide::copySpan(gFrame+row,gMenuArt[0]+sy*360,
            gMenuArt[1]+sy*360,r.x,r.length,shift);
        if(r.blend) for(int x=r.x;x<r.x+r.length;++x) {
            const size_t n=row+x;
            const uint16_t rgb=uint16_t(shell[n*2u])|uint16_t(shell[n*2u+1])<<8;
            blendInk(x,y,((rgb>>11)&31)*255/31,((rgb>>5)&63)*255/63,
                (rgb&31)*255/31,alpha[n]);
        }
    }
    // Draw only nonzero cached glyph coverage, clipped to the title plaque.
    for(int y=0;y<kMenuNameRows;++y) for(int x=38;x<=321;++x) {
        const auto src=mtg_menu_slide::sourceAt(x,shift);
        const uint8_t coverage=gMenuNames[src.outgoing?1:0][y*360+src.x];
        if(coverage) blendInk(x,kMenuNameTop+y,247,231,189,coverage);
    }
}
void drawMenuPosition(const MtgGameView &view) {
    std::memcpy(gFrame+204*360,gMenuBase+204*360,360u*16*2u);
    char position[24];
    std::snprintf(position,sizeof(position),"%d / %d",view.deckCount?view.deckIndex+1:0,view.deckCount);
    aaText({150,204,60,16},position,FreeSerif24pt7b,13,kIvory);
    if(!view.deckCount) {
        fillRect(78,260,204,26,color(5,20,15));
        aaText({80,260,200,26},"SYNC FROM DESKTOP",FreeSerif24pt7b,14,kIvory);
    }
}
void drawBottomDots(const MtgGameView &view) {
    const int dots = std::min(5,std::max(1,view.pageCount));
    const int dotStart=179-(dots-1)*12/2;
    if(view.pageCount>1) for(int i=0;i<dots;++i) {
        fillRound(dotStart+i*12-3,255,6,6,3,
                  i==view.page?kGold:color(103,112,103));
    }
}
void drawHudChrome(bool lost) {
    if(!lost) {assetBlit(hudAsset,0,0,360,360);return;}
    // Change only the color of the original gold rim, preserving the
    // original antialiasing, shading and geometry.
    for(int y=0;y<360;++y) for(int x=0;x<360;++x) {
        const auto *rgba=hudAsset+(size_t(y)*360+x)*4u;
        if(!rgba[3]) continue;
        if(mtg_session::rimGold(x,y,rgba[0],rgba[1],rgba[2])) {
            const auto tint=mtg_session::redGold(rgba[0],rgba[1],rgba[2]);
            blendInk(x,y,tint.r,tint.g,tint.b,rgba[3]);
        } else blendInk(x,y,rgba[0],rgba[1],rgba[2],rgba[3]);
    }
}
void drawGameTimer(const MtgGameView &view) {
    constexpr auto r=mtg_ui::kGameTimer;
    char time[24];
    std::snprintf(time,sizeof(time),"%02lu:%02lu",
        static_cast<unsigned long>(view.elapsedMinutes/60u),
        static_cast<unsigned long>(view.elapsedMinutes%60u));
    // A narrow shadow maintains contrast over light artwork.
    aaText({r.x,r.y+1,r.w,r.h-1},time,FreeSans18pt7b,8,color(12,20,18));
    aaText({r.x,r.y,r.w,r.h-1},time,FreeSans18pt7b,8,kIvory);
}
void drawDashboard(const MtgGameView &view) {
    if(view.screen==MtgScreen::ChooseDeck) {
        drawMainMenu(view);
        return;
    }
    loadArtFor(view);
    if (view.screen==MtgScreen::EditCounters && view.deckCount>0) {
        drawFullEditor(view);
        return;
    }
    bool reuse = gBackdrop && gBackdropValid &&
                 std::strcmp(gBackdropDeck, view.deckId) == 0 &&
                 gBackdropRevision == view.artworkRevision && gBackdropLost==view.lost;
    if (reuse) {
        std::memcpy(gFrame, gBackdrop, 360u * 360u * 2u);
    } else {
        gEditBaseValid = false;
        drawHeroArt();
        drawHudChrome(view.lost);
        // Retain original borders and replace only baked lettering.
        constexpr auto left=mtg_ui::kEffectsInterior;
        constexpr auto right=mtg_ui::kBatteryInterior;
        assetBlit(statusPlaqueAsset,left.x,left.y,left.w,left.h);
        assetBlit(statusPlaqueAsset+size_t(left.w)*left.h*4u,right.x,right.y,right.w,right.h);
        // Player plaques are rendered as independent live components below.
        // Do NOT bake a normal plaque into the cached background, or a
        // selected plaque will produce a doubled border.
        if (gBackdrop) {
            std::memcpy(gBackdrop, gFrame, 360u * 360u * 2u);
            std::snprintf(gBackdropDeck, sizeof(gBackdropDeck), "%s", view.deckId);
            gBackdropRevision = view.artworkRevision;
            gBackdropLost=view.lost;
            gBackdropValid = true;
        }
    }

    if (view.deckCount == 0) {
        chromePanel(58, 132, 244, 103, 16, kGold, kSurface);
        aaText({72, 147, 216, 32}, "NO DECKS", FreeSans18pt7b, 24, kIvory);
        aaText({68, 188, 224, 24}, "SYNC FROM DESKTOP", FreeSans18pt7b, 13, kTeal);
        return;
    }

    drawGameTimer(view);
    if (!gHasArt)
        atlasText({88, 55, 184, 21}, "SYNC ART", 0, kMuted);

    // LIFE and COMMANDER DAMAGE retain their original fixed artwork.
    // Only Life uses the original large Noto Serif Display Bold face.
    // The smaller changing values retain Noto Serif ExtraBold.
    char number[24];
    std::snprintf(number,sizeof(number),"%d",view.life);
    atlasText({mtg_ui::kLife.x,mtg_ui::kLife.y,mtg_ui::kLife.w,mtg_ui::kLife.h},
              number,2,kIvory);

    drawDamageControls();
    drawDamagePage(view.damageIndices,view.damageValues,view.selectedDamage,0);
    // No oversized shared tray: its corners escaped the round safe area.
    // Individual capsules and Edit all remain inside the native circle.
    if (view.tileCount > 0) drawSmallCounter(mtg_ui::kOptionalLeft.x,
        mtg_ui::kOptionalLeft.y, view.tiles[0], 0);
    if (view.tileCount > 1) drawSmallCounter(mtg_ui::kOptionalRight.x,
        mtg_ui::kOptionalRight.y, view.tiles[1], 1);
    drawEditCounterButton();

    drawBottomDots(view);
    // Optional counter selection is handled by EDIT, not a plus icon.
}

// Small status symbols sit at their measured positions on the approved arc.
// Alpha-downsample the existing antialiased symbols without changing their
// original sprites or any dashboard tracker icon.
void drawArcIcon(int cx,int cy,mtg_icons::Icon id,int size) {
    const auto &s=mtg_icons::sprite(id);
    for(int y=0;y<size;++y) for(int x=0;x<size;++x) {
        int total=0,count=0;
        const int x0=x*24/size,x1=(x+1)*24/size;
        const int y0=y*24/size,y1=(y+1)*24/size;
        for(int sy=y0;sy<y1;++sy) for(int sx=x0;sx<x1;++sx) {
            total+=s.alpha[sy*24+sx];++count;
        }
        if(count) blendInk(cx-size/2+x,cy-size/2+y,247,218,142,total/count);
    }
}
void drawArcCrown(int x,int y,int size) {
    const float scale=float(size)/14.0f;
    auto line=[&](float a,float b,float c,float d) {
        softStroke(x+a*scale,y+b*scale,x+c*scale,y+d*scale,1.3f*scale,247,218,142);
    };
    line(-6,-4,-4,4);line(-4,4,4,4);line(4,4,6,-4);
    line(6,-4,2,0);line(2,0,0,-5);line(0,-5,-2,0);
    line(-2,0,-6,-4);line(-4,6,4,6);
}
void drawStatusInfinity(int x,int y,int size);
void drawArcEffect(int index,int x,int y,int size) {
    if(index==0) drawArcCrown(x,y,size);
    else if(index==1) drawArcIcon(x,y,mtg_icons::Icon::CitysBlessing,size);
    else drawStatusInfinity(x,y,size);
}
void drawStatusInfinity(int x,int y,int size) {
    // A horizontal infinity symbol, not a stack of cards. The native
    // AA stroke matches the approved blue status icon.
    constexpr int steps=32;
    const float scale=float(size)/16.0f;
    float px=x,py=y;
    for(int i=0;i<=steps;++i) {
        const float t=6.2831853f*float(i)/steps;
        const float nx=x+7.0f*scale*std::sin(t);
        const float ny=y+3.5f*scale*std::sin(2*t);
        if(i) softStroke(px,py,nx,ny,1.5f*scale,105,204,245);
        px=nx;py=ny;
    }
}
void drawBatteryPlaque(int percent) {
    constexpr int cx=252,cy=164;
    const uint8_t r=247,g=231,b=189;
    softStroke(cx-9,cy-5,cx+9,cy-5,1.1f,r,g,b);
    softStroke(cx+9,cy-5,cx+9,cy+5,1.1f,r,g,b);
    softStroke(cx+9,cy+5,cx-9,cy+5,1.1f,r,g,b);
    softStroke(cx-9,cy+5,cx-9,cy-5,1.1f,r,g,b);
    softStroke(cx+11,cy-1,cx+11,cy+1,1.8f,r,g,b);
    if(percent>=0) {
        const int fill=16*std::clamp(percent,0,100)/100;
        if(fill>0) fillRect(cx-8,cy-3,fill,6,color(111,229,143));
    }
    char label[12];
    if(percent==mtg_battery::kUsb) std::snprintf(label,sizeof(label),"USB");
    else if(percent<0) std::snprintf(label,sizeof(label),"--%%");
    else std::snprintf(label,sizeof(label),"%d%%",std::clamp(percent,0,100));
    aaText({270,154,52,20},label,FreeSerif24pt7b,15,kIvory);
}
void drawStatusPlaques(const MtgGameView &view) {
    constexpr int cy=164;
    if(!view.customActiveCount) {
        // Existing fixed placements are untouched for built-in-only games.
        if(view.activeEffects&2u) drawArcIcon(51,cy,mtg_icons::Icon::CitysBlessing,18);
        if(view.activeEffects&4u) drawStatusInfinity(82,cy,19);
        if(view.activeEffects&1u) drawArcCrown(113,cy,18);
    } else {
        constexpr int centers[]={51,82,113};
        const int shown=std::min(view.activeBadgeCount,view.activeBadgeCount>3?2:3);
        for(int i=0;i<shown;++i) {
            const auto &badge=view.activeBadges[i];
            if(badge.customIcon) {
                if(!drawUploadedIcon(centers[i]-9,cy-9,badge.customIcon,18))
                    drawArcIcon(centers[i],cy,mtg_icons::Icon::Custom,18);
            } else if(badge.builtin>=0) drawArcEffect(badge.builtin,centers[i],cy,18);
        }
        if(view.activeBadgeCount>3) {
            char extra[12];std::snprintf(extra,sizeof(extra),"+%d",view.activeBadgeCount-2);
            aaText({99,154,29,20},extra,FreeSerif24pt7b,13,kIvory);
        }
    }
    drawBatteryPlaque(view.batteryPercent);
}
void drawEffectList(const MtgGameView &view) {
    constexpr auto list=mtg_ui::kEffectList;
    static_assert(list.h==mtg_emblems::kViewportHeight);
    const int maxScroll=mtg_emblems::maxScroll(view.effectTotalRows);
    fillRect(list.x,list.y,list.w,list.h,color(5,30,23));
    gEffectListClip=true;
    gCounterClip=true;
    gClipLeft=list.x;gClipRight=list.x+list.w-1;
    gClipTop=list.y;gClipBottom=list.y+list.h-1;
    for(int i=0;i<view.effectRowCount && i<mtg_emblems::kVisibleRows;++i) {
        const mtg_ui::Rect r{list.x,list.y+mtg_emblems::rowOffset(view.effectScrollPx,i),
            list.w-(maxScroll?10:0),mtg_emblems::kRowHeight};
        if(r.y+r.h<=list.y || r.y>=list.y+list.h) continue;
        const auto &row=view.effectRows[i];
        const bool active=row.active;
        chromePanel(r.x,r.y,r.w,r.h,12,active?kGold:kGoldDim,
                    active?color(14,66,40):color(6,29,22));
        if(row.builtin>=0) drawArcEffect(row.builtin,r.x+23,r.y+17,20);
        else if(!drawUploadedIcon(r.x+11,r.y+5,row.customIcon))
            drawTrackerIcon(r.x+11,r.y+5,mtg_icons::Icon::Custom);
        aaText({r.x+43,r.y+3,r.w-80,r.h-6},row.label,FreeSerif24pt7b,15,kIvory);
        assetBlit(active?checkboxChecked:checkboxUnchecked,r.x+r.w-29,r.y+8,20,20);
    }
    gCounterClip=false;
    gEffectListClip=false;
    if(maxScroll) {
        const int thumb=std::max(14,list.h*list.h/(list.h+maxScroll));
        const int y=list.y+(list.h-thumb)*view.effectScrollPx/maxScroll;
        fillRound(list.x+list.w-6,list.y,5,list.h,2,kGoldDim);
        fillRound(list.x+list.w-6,y,5,thumb,2,kGold);
    }
}
void drawQuickEffects(const MtgGameView &view) {
    // Existing popup artwork and button stay in place.
    chromePanel(42,77,276,211,18,kGold,color(5,30,23));
    aaText({65,83,230,23},"ACTIVE EFFECTS",FreeSerif24pt7b,17,kIvory);
    drawEffectList(view);
    const auto done=mtg_ui::kEffectDone;
    chromePanel(done.x,done.y,done.w,done.h,10,kGold,color(14,66,40));
    aaText({done.x+5,done.y+3,done.w-10,done.h-6},"DONE",FreeSerif24pt7b,17,kIvory);
}

// Only the transient overlay uses these colors and geometry. The existing
// approved art, fonts, counter locations and animation bands are unchanged.
void drawChangeBadge(const MtgGameView &view) {
    if (!view.deltaVisible) return;
    constexpr auto r=mtg_ui::kDelta;
    const uint8_t red=view.deltaValue<0 ? 255 : view.deltaValue>0 ? 112 : 247;
    const uint8_t green=view.deltaValue<0 ? 103 : view.deltaValue>0 ? 240 : 231;
    const uint8_t blue=view.deltaValue<0 ? 103 : view.deltaValue>0 ? 145 : 189;
    // Smooth one-pixel rounded outline and an opaque dark surface for
    // legibility against even the brightest uploaded commander artwork.
    constexpr float radius=10.0f;
    for (int y=0;y<r.h;++y) for (int x=0;x<r.w;++x) {
        const float qx=std::fabs(x+0.5f-r.w*0.5f)-(r.w*0.5f-radius);
        const float qy=std::fabs(y+0.5f-r.h*0.5f)-(r.h*0.5f-radius);
        const float dx=std::max(0.0f,qx),dy=std::max(0.0f,qy);
        const float d=std::sqrt(dx*dx+dy*dy)+std::min(std::max(qx,qy),0.0f)-radius;
        const float coverage=std::clamp(0.5f-d,0.0f,1.0f);
        if (coverage<=0) continue;
        blendInk(r.x+x,r.y+y,6,19,17,int(coverage*255));
        const float edge=std::clamp(1.5f-std::fabs(d+0.5f),0.0f,1.0f);
        if(edge>0) blendInk(r.x+x,r.y+y,red,green,blue,int(edge*coverage*230));
    }
    char value[16];
    if (view.deltaValue>0) std::snprintf(value,sizeof(value),"+%d",view.deltaValue);
    else std::snprintf(value,sizeof(value),"%d",view.deltaValue);
    // Prefer the existing antialiased atlas; ensure the minus sign exists
    // before using it. The fallback supports both signs and fits long values.
    const auto ink=color(red,green,blue);
    const TextRect text{r.x+7,r.y+3,r.w-14,r.h-6};
    if (view.deltaValue<0) {
        // A font's hyphen can sit near its baseline and look like a decimal.
        // Keep the digits in their original font, but draw a real, centered
        // mathematical minus independently. Center the sign and digits as
        // a single group, not in two fixed columns.
        constexpr int signWidth=10, signGap=4;
        constexpr int prefix=signWidth+signGap;
        const char *digits=value+1;
        int width=0,faceSize=-1;
        if (gAaReady && glyphForAa(gAaFaces[1],'+') && glyphForAa(gAaFaces[1],'-') &&
            glyphForAa(gAaFaces[0],'+') && glyphForAa(gAaFaces[0],'-')) {
            for (int size=1;size>=0;--size) {
                const auto &face=gAaFaces[size];
                int pen=0,left=0,right=0,top=0,bottom=0;
                bool visible=false;
                for(const char *p=digits;*p;++p) {
                    const auto *g=glyphForAa(face,static_cast<unsigned char>(*p));
                    if(!g) continue;
                    if(g->width && g->height) {
                        const int x=pen+g->xBearing,y=g->yBearing;
                        left=visible?std::min(left,x):x;
                        right=visible?std::max(right,x+g->width):x+g->width;
                        top=visible?std::min(top,y):y;
                        bottom=visible?std::max(bottom,y+g->height):y+g->height;
                        visible=true;
                    }
                    pen+=g->advance;
                }
                if(visible && right-left<=text.w-prefix && bottom-top<=text.h) {
                    faceSize=size;
                    width=right-left;
                    break;
                }
            }
        }
        if(faceSize<0) {
            const auto ext=getFontExtents(FreeSerif24pt7b,digits);
            if(!ext.visible) return;
            const float scale=std::min({0.90f,20.0f/float(ext.height()),
                float(text.h)/float(ext.height()),float(text.w-prefix)/float(ext.width())});
            width=std::max(1,int(ext.width()*scale+0.5f));
        }
        const int left=text.x+(text.w-prefix-width)/2;
        const TextRect digitRect{left+prefix,text.y,width,text.h};
        if(faceSize>=0) atlasText(digitRect,digits,faceSize,ink);
        else aaText(digitRect,digits,FreeSerif24pt7b,20,ink);
        const float midY=text.y+text.h*0.5f;
        softStroke(left+1.5f,midY,left+signWidth-1.5f,midY,2.5f,red,green,blue);
    } else if (gAaReady && glyphForAa(gAaFaces[1],'+') && glyphForAa(gAaFaces[1],'-') &&
        glyphForAa(gAaFaces[0],'+') && glyphForAa(gAaFaces[0],'-'))
        atlasText(text,value,1,ink);
    else
        aaText(text,value,FreeSerif24pt7b,20,ink);
}

// Real page transition: both outgoing and incoming counter pairs move
// completely across a clipped viewport, rather than nudging the new pair
// ten pixels. The rest of the HUD, particularly Edit, never moves.
void bottomFromBackdrop() {
    if (!gBackdrop) return;
    constexpr int width=mtg_ui::kCarouselRight-mtg_ui::kCarouselLeft+1;
    for(int y=mtg_ui::kCarouselTop;y<=mtg_ui::kCarouselBottom;++y) {
        const size_t pos=size_t(y)*360u+mtg_ui::kCarouselLeft;
        std::memcpy(gFrame+pos,gBackdrop+pos,size_t(width)*2u);
    }
}
void drawBottomPair(const MtgTile *tiles,int count,int shift) {
    if(count>0)
        drawCachedCounter(mtg_ui::kOptionalLeft.x+shift,
                         mtg_ui::kOptionalLeft.y,tiles[0],0);
    if(count>1)
        drawCachedCounter(mtg_ui::kOptionalRight.x+shift,
                         mtg_ui::kOptionalRight.y,tiles[1],1);
}
// Keep the carousel's exact motion and clipping. Pass the two visible
// tiles directly rather than constructing full game snapshots on the stack.
void drawBottomFingerDrag(const MtgGameView &view,int offset,
                          const MtgGameView *neighbor=nullptr) {
    if (!gBackdrop) return;
    const auto &adjacent=neighbor?*neighbor:view;
    bottomFromBackdrop();
    gCounterClip=true;
    gClipLeft=mtg_ui::kCarouselLeft;gClipRight=mtg_ui::kCarouselRight;
    gClipTop=mtg_ui::kCarouselTop;gClipBottom=mtg_ui::kCarouselBottom;
    drawBottomPair(view.tiles,view.tileCount,offset);
    if(adjacent.dragTargetPage>=0 && adjacent.dragTileCount>0 && offset!=0)
        drawBottomPair(adjacent.dragTiles,adjacent.dragTileCount,
            offset+(offset<0?mtg_ui::kCarouselTravel:-mtg_ui::kCarouselTravel));
    gCounterClip=false;
}
void drawBottomTransition(const MtgGameView &before,
                          const MtgGameView &after,float progress) {
    if (!gBackdrop) return;
    bottomFromBackdrop();
    const float p=std::clamp(progress,0.0f,1.0f);
    const float eased=mtg_menu_slide::ease(p);
    // A completed finger drag starts its snap animation where it was
    // released, instead of jumping back to the beginning of the page.
    const float smooth=gSlideStartFraction +
                       (1.0f-gSlideStartFraction)*eased;
    constexpr int travel=mtg_ui::kCarouselTravel;
    const int moved=int(float(travel)*smooth+0.5f);
    const int dir=gSlideDirection;
    gCounterClip=true;
    gClipLeft=mtg_ui::kCarouselLeft;gClipRight=mtg_ui::kCarouselRight;
    gClipTop=mtg_ui::kCarouselTop;gClipBottom=mtg_ui::kCarouselBottom;
    drawBottomPair(before.tiles,before.tileCount,-dir*moved);
    drawBottomPair(after.tiles,after.tileCount,dir*(travel-moved));
    gCounterClip=false;
}
void drawBottomSettled(const MtgGameView &view) {
    if(!gBackdrop) return;
    bottomFromBackdrop();
    gCounterClip=true;
    gClipLeft=mtg_ui::kCarouselLeft;gClipRight=mtg_ui::kCarouselRight;
    gClipTop=mtg_ui::kCarouselTop;gClipBottom=mtg_ui::kCarouselBottom;
    if(view.tileCount>0) drawSmallCounter(mtg_ui::kOptionalLeft.x,
        mtg_ui::kOptionalLeft.y,view.tiles[0],0);
    if(view.tileCount>1) drawSmallCounter(mtg_ui::kOptionalRight.x,
        mtg_ui::kOptionalRight.y,view.tiles[1],1);
    gCounterClip=false;
}
void redrawBottomPulse(const MtgGameView &view) {
    if (!gBackdrop) return;
    bottomFromBackdrop();
    gCounterClip=true;
    gClipLeft=mtg_ui::kCarouselLeft;gClipRight=mtg_ui::kCarouselRight;
    gClipTop=mtg_ui::kCarouselTop;gClipBottom=mtg_ui::kCarouselBottom;
    drawBottomPair(view.tiles,view.tileCount,0);
    gCounterClip=false;
}

void drawShell() {
    std::fill(gFrame, gFrame + kWidth * kHeight, kBg);
    // Rings live at the edge of the round screen, not in the corners.
    for (int y = 0; y < kHeight; ++y) {
        const int dy = y - 180;
        for (int x = 0; x < kWidth; ++x) {
            const int dx = x - 180;
            const int radius2 = dx * dx + dy * dy;
            if (radius2 >= 169 * 169 && radius2 <= 171 * 171)
                pixel(x, y, kGoldDim);
            else if (radius2 >= 162 * 162 && radius2 <= 163 * 163 &&
                     (x + y) % 23 < 13)
                pixel(x, y, kGoldDim);
        }
    }
    // Small golden diamond crown.
    for (int y = 45; y <= 61; ++y) {
        const int radius = 8 - std::abs(y - 53);
        fillRect(180 - radius, y, radius * 2 + 1, 1, kGold);
    }

    printCentered(80, "MTG TRACKER", 2, kIvory);
    printCentered(110, "COMMANDER COMPANION", 1, kGold);
    line(141, 66, 294, kGoldDim);
    line(142, 114, 246, kGold);
}

void drawState(MthStatus state, int storedDecks, int progress, const char *detail) {
    drawShell();
    const char *label = "STARTING";
    uint16_t accent = kGold;
    switch (state) {
    case MthStatus::Booting:      label = "STARTING";       break;
    case MthStatus::Ready:        label = "READY TO SYNC";  accent = kTeal; break;
    case MthStatus::Receiving:    label = "RECEIVING";      break;
    case MthStatus::Complete:     label = "SYNC COMPLETE";  accent = kGreen; break;
    case MthStatus::Error:        label = "SYNC FAILED";    accent = kRed; break;
    case MthStatus::StorageError: label = "STORAGE ERROR";  accent = kRed; break;
    }

    borderBox(52, 158, 256, 48, accent, kSurface);
    printCentered(175, label, 2, accent);
    printCentered(221, "DECKS STORED", 1, kMuted);

    char number[24] = {};
    std::snprintf(number, sizeof(number), "%d", storedDecks);
    printCentered(240, number, 3, kIvory);

    if (state == MthStatus::Receiving) {
        const int clamped = std::clamp(progress, 0, 100);
        borderBox(78, 285, 204, 12, kGoldDim, kTrack);
        fillRect(80, 287, clamped * 2, 8, kGold);
        std::snprintf(number, sizeof(number), "%d%%", clamped);
        printCentered(308, number, 1, kGold);
    } else if (state == MthStatus::Error && detail && detail[0]) {
        // The ASCII status labels are intentionally short enough for 360px.
        char reason[30]{};
        for (int i = 0; i < 26 && detail[i]; ++i)
            reason[i] = char(std::toupper(static_cast<unsigned char>(detail[i])));
        printCentered(291, reason, 1, kRed);
    } else if (state == MthStatus::Complete) {
        printCentered(291, "SAVED TO DEVICE", 1, kGreen);
    } else if (state == MthStatus::StorageError) {
        printCentered(291, "CHECK FLASH LOGS", 1, kRed);
    } else {
        printCentered(291, "CONNECT TO DESKTOP", 1, kMuted);
    }
    line(327, 115, 245, kGoldDim);
}

bool onColorDone(esp_lcd_panel_io_handle_t /*io*/, esp_lcd_panel_io_event_data_t* /*event*/,
                 void *context) {
    BaseType_t awoken = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(context), &awoken);
    return awoken == pdTRUE;
}

bool check(esp_err_t error, const char *step) {
    if (error == ESP_OK) return true;
    ESP_LOGE(kTag, "%s: %s", step, esp_err_to_name(error));
    return false;
}

void setBacklight(unsigned brightness) {
    if (check(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, brightness),
              "LED backlight duty"))
        check(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0), "LED backlight update");
}

bool initBacklight() {
    ledc_timer_config_t timer = {};
    timer.speed_mode = LEDC_LOW_SPEED_MODE;
    timer.timer_num = LEDC_TIMER_0;
    timer.duty_resolution = LEDC_TIMER_8_BIT;
    timer.freq_hz = 20000;
    timer.clk_cfg = LEDC_AUTO_CLK;
    if (!check(ledc_timer_config(&timer), "Backlight PWM timer")) return false;

    ledc_channel_config_t channel = {};
    channel.gpio_num = kBacklight;
    channel.speed_mode = LEDC_LOW_SPEED_MODE;
    channel.channel = LEDC_CHANNEL_0;
    channel.timer_sel = LEDC_TIMER_0;
    channel.duty = 0;
    channel.hpoint = 0;
    return check(ledc_channel_config(&channel), "Backlight PWM channel");
}

// On a dial tick, only one narrow horizontal band usually changes.
// Sending the full 360x360 framebuffer for each click caused perceptible
// latency. Keep the proven full-width SH8601 transfer format and crop rows.
bool presentRows(int startRow, int endRow) {
    startRow = std::clamp(startRow, 0, kHeight);
    endRow = std::clamp(endRow, startRow, kHeight);
    for (int y = startRow; y < endRow; y += kRowsPerTransfer) {
        const int rows = std::min(kRowsPerTransfer, endRow - y);
        std::memcpy(gDmaStrip, gFrame + y * kWidth, size_t(rows * kWidth) * 2);
        if (!check(esp_lcd_panel_draw_bitmap(gPanel, 0, y, kWidth, y + rows,
                                             gDmaStrip), "LCD draw"))
            return false;
        if (xSemaphoreTake(gTransferDone, pdMS_TO_TICKS(1500)) != pdTRUE) {
            ESP_LOGE(kTag, "LCD DMA transfer timeout");
            return false;
        }
    }
    return true;
}
// Present the rising overlay as ONE logical LCD window, not a series
// of independently addressed 32-row rectangles. ESP-IDF's SPI LCD IO
// queues the bounded DMA chunks under the same RAM-write command and
// invokes onColorDone only when the last chunk completes.
// gNavIncoming stays immutable until this synchronous wait returns.
bool presentUpwardFrame(int top) {
    top=std::clamp(top,0,kHeight);
    if(top==kHeight) return true;
    if(!check(esp_lcd_panel_draw_bitmap(gPanel,0,top,kWidth,kHeight,
                                      gNavIncoming),"LCD overlay draw"))
        return false;
    if(xSemaphoreTake(gTransferDone,pdMS_TO_TICKS(1500))!=pdTRUE) {
        ESP_LOGE(kTag,"LCD overlay DMA transfer timeout");
        return false;
    }
    return true;
}

struct DirtyRows {
    struct Range { int start, end; };
    Range ranges[8]{};
    int count = 0;
    void add(int start, int end) {
        if (count < 8) ranges[count++] = {start,end};
    }
    static DirtyRows full() { DirtyRows d; d.add(0,kHeight); return d; }
};
DirtyRows calculateDamage(const PendingStatus &before,
                          const PendingStatus &after,
                          bool hadFrame) {
    if (!hadFrame || !before.gameMode || !after.gameMode)
        return DirtyRows::full();
    const MtgGameView &a = before.game, &b = after.game;
    if (a.deckCount != b.deckCount ||
        a.artworkRevision != b.artworkRevision ||
        std::strcmp(a.deckId, b.deckId) != 0)
        return DirtyRows::full();
    // Entering or leaving a dedicated screen must replace all LCD rows,
    // including the editor's independent artwork header and footer.
    if (a.screen != b.screen) return DirtyRows::full();

    DirtyRows dirty;
    if (b.screen == MtgScreen::EditCounters) {
        using namespace mtg_scroll;
        if(a.selectedTrackerCount!=b.selectedTrackerCount)
            dirty.add(kCountTop,kCountBottom);
        bool listChanged=a.editScrollPx!=b.editScrollPx ||
            a.editFirstRow!=b.editFirstRow ||
            a.editRowOffsetPx!=b.editRowOffsetPx ||
            a.editTotalRows!=b.editTotalRows ||
            a.editMaxScrollPx!=b.editMaxScrollPx ||
            a.choiceCount!=b.choiceCount;
        for(int i=0;i<b.choiceCount && i<kVisibleRows;++i)
            listChanged|=a.choices[i].checked!=b.choices[i].checked ||
                a.choices[i].icon!=b.choices[i].icon ||
                a.choices[i].customIcon!=b.choices[i].customIcon ||
                std::strcmp(a.choices[i].label,b.choices[i].label)!=0;
        if(listChanged) dirty.add(kViewportTop,kViewportBottom);
        return dirty;
    }
    if (b.screen != MtgScreen::Dashboard)
        return DirtyRows::full();
    // Changing the ring color must refresh the entire circumference.
    if(a.lost!=b.lost) return DirtyRows::full();
    if(a.elapsedMinutes!=b.elapsedMinutes) {
        constexpr auto r=mtg_ui::kGameTimer;
        dirty.add(r.y,r.y+r.h);
    }

    bool badgesChanged=a.activeEffects!=b.activeEffects ||
        a.customActiveCount!=b.customActiveCount || a.activeBadgeCount!=b.activeBadgeCount;
    for(int i=0;i<3;++i)
        badgesChanged|=a.activeBadges[i].customIcon!=b.activeBadges[i].customIcon ||
            a.activeBadges[i].builtin!=b.activeBadges[i].builtin;
    if(badgesChanged || a.batteryPercent!=b.batteryPercent) dirty.add(150,178);
    if (a.deltaVisible!=b.deltaVisible ||
        (b.deltaVisible && a.deltaValue!=b.deltaValue))
        dirty.add(mtg_ui::kDelta.y,mtg_ui::kDelta.y+mtg_ui::kDelta.h);
    if (a.life != b.life ||
        (a.selected == MtgCounter::Life) != (b.selected == MtgCounter::Life))
        dirty.add(110, 154);
    bool damageChanged = a.damagePage != b.damagePage ||
                         a.damagePlayers != b.damagePlayers ||
                         a.selectedDamage != b.selectedDamage ||
                         a.damageDragActive != b.damageDragActive ||
                         a.damageDragOffsetPx != b.damageDragOffsetPx;
    for (int i = 0; i < 3; ++i)
        damageChanged |= a.damageIndices[i] != b.damageIndices[i] ||
                         a.damageValues[i] != b.damageValues[i] ||
                         a.damageDragIndices[i] != b.damageDragIndices[i] ||
                         a.damageDragValues[i] != b.damageDragValues[i];
    if (damageChanged) dirty.add(mtg_ui::kDamageTop,mtg_ui::kDamageBottom+1);
    if (a.dragActive != b.dragActive ||
        a.dragOffsetPx != b.dragOffsetPx)
        dirty.add(252, 297);
    bool tilesChanged = a.page != b.page || a.pageCount != b.pageCount ||
                        a.tileCount != b.tileCount;
    for (int i = 0; i < 4; ++i)
        tilesChanged |= a.tiles[i].value != b.tiles[i].value ||
                        a.tiles[i].selected != b.tiles[i].selected ||
                        a.tiles[i].accent != b.tiles[i].accent ||
                        a.tiles[i].icon != b.tiles[i].icon ||
                        a.tiles[i].customIcon != b.tiles[i].customIcon ||
                        std::strcmp(a.tiles[i].label,b.tiles[i].label) != 0;
    if (tilesChanged) dirty.add(252, 297);
    return dirty;
}
bool presentDirty(const DirtyRows &dirty) {
    // Coalesce overlapping invalidation bands before touching the LCD.
    // An input tick and a slide often invalidate the same scanlines.
    bool rows[kHeight]{};
    for(int i=0;i<dirty.count;++i)
        for(int y=std::max(0,dirty.ranges[i].start);
            y<std::min(kHeight,dirty.ranges[i].end);++y) rows[y]=true;
    for(int y=0;y<kHeight;) {
        if(!rows[y]) { ++y;continue; }
        const int start=y++;
        while(y<kHeight && rows[y]) ++y;
        if(!presentRows(start,y)) return false;
    }
    return true;
}

bool initDisplayHardware() {
    ESP_LOGI(kTag, "Initialize 360x360 SH8601 status display");

    gTransferDone = xSemaphoreCreateBinary();
    gDmaStrip = static_cast<uint16_t *>(heap_caps_malloc(
        kWidth * kRowsPerTransfer * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    gFrame = static_cast<uint16_t *>(heap_caps_malloc(
        kWidth * kHeight * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    gBackdrop = static_cast<uint16_t *>(heap_caps_malloc(
        kWidth * kHeight * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    gEditBase = static_cast<uint16_t *>(heap_caps_malloc(
        kWidth * kHeight * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    gArt = static_cast<uint16_t *>(heap_caps_malloc(
        360 * 360 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    for(int i=0;i<2;++i)
        gMenuShells[i]=static_cast<uint16_t *>(heap_caps_malloc(
            360u*360u*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    gMenuBase=gMenuShells[0];
    gMenuScratch=static_cast<uint16_t *>(heap_caps_malloc(
        360u*30u*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    for(int i=0;i<kMenuSlots;++i) {
        gMenuArt[i]=static_cast<uint16_t *>(heap_caps_malloc(
            360u*kMenuArtRows*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        gMenuNames[i]=static_cast<uint8_t *>(heap_caps_malloc(
            360u*kMenuNameRows,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        if(!menuSlotAvailable(i)) {
            heap_caps_free(gMenuArt[i]);gMenuArt[i]=nullptr;
            heap_caps_free(gMenuNames[i]);gMenuNames[i]=nullptr;
        }
    }
    if(!menuCacheAvailable()) {
        ESP_LOGW(kTag,"Menu animation cache unavailable; using static menu");
        for(auto &shell:gMenuShells) { heap_caps_free(shell);shell=nullptr; }
        gMenuBase=nullptr;
        heap_caps_free(gMenuScratch);gMenuScratch=nullptr;
        for(int i=0;i<kMenuSlots;++i) {
            heap_caps_free(gMenuArt[i]);gMenuArt[i]=nullptr;
            heap_caps_free(gMenuNames[i]);gMenuNames[i]=nullptr;
        }
    } else {
        // Decode both immutable button layouts before interactive browsing.
        if(gMenuShells[1]) prepareMenuShell(true);
        prepareMenuShell(false);
    }
    gNavOutgoing=static_cast<uint16_t *>(heap_caps_malloc(
        360u*360u*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    gNavIncoming=static_cast<uint16_t *>(heap_caps_malloc(
        360u*360u*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!gNavOutgoing || !gNavIncoming) {
        heap_caps_free(gNavOutgoing);gNavOutgoing=nullptr;
        heap_caps_free(gNavIncoming);gNavIncoming=nullptr;
        ESP_LOGW(kTag,"Vertical navigation cache unavailable; static fallback");
    }
    if (!initAaFonts())
        ESP_LOGW(kTag, "Antialiased serif font atlas unavailable; using GFX fallback");
    if (!gTransferDone || !gDmaStrip || !gFrame) {
        ESP_LOGE(kTag, "No RAM for display (PSRAM must be enabled)");
        return false;
    }
    if (!initBacklight()) return false;

    spi_bus_config_t bus = {};
    bus.sclk_io_num = kClk;
    bus.data0_io_num = kD0;
    bus.data1_io_num = kD1;
    bus.data2_io_num = kD2;
    bus.data3_io_num = kD3;
    bus.max_transfer_sz = kWidth * kRowsPerTransfer * 2;
    if (!check(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO), "QSPI bus"))
        return false;

    // Use zero-initialized fields instead of the upstream QSPI aggregate macro:
    // ESP-IDF 6.1 builds C++ with -Werror=missing-field-initializers.
    esp_lcd_panel_io_spi_config_t ioConfig = {};
    ioConfig.cs_gpio_num = static_cast<gpio_num_t>(kCs);
    ioConfig.dc_gpio_num = static_cast<gpio_num_t>(-1);
    ioConfig.spi_mode = 0;
    ioConfig.pclk_hz = 40 * 1000 * 1000;
    // A PSRAM-backed logical window is automatically bounced through
    // internal DMA buffers. Limit the in-flight queue to two chunks so
    // a large overlay does not require ten simultaneous SRAM copies.
    ioConfig.trans_queue_depth = 2;
    ioConfig.on_color_trans_done = onColorDone;
    ioConfig.user_ctx = gTransferDone;
    ioConfig.lcd_cmd_bits = 32;
    ioConfig.lcd_param_bits = 8;
    ioConfig.flags.quad_mode = true;
    if (!check(esp_lcd_new_panel_io_spi(
        static_cast<esp_lcd_spi_bus_handle_t>(SPI2_HOST), &ioConfig, &gIo),
        "SH8601 QSPI panel IO"))
        return false;

    sh8601_vendor_config_t vendor = {};
    vendor.init_cmds = mtg_panel::init_commands;
    vendor.init_cmds_size = sizeof(mtg_panel::init_commands) /
                            sizeof(mtg_panel::init_commands[0]);
    vendor.flags.use_qspi_interface = 1;

    esp_lcd_panel_dev_config_t panelConfig = {};
    panelConfig.reset_gpio_num = static_cast<gpio_num_t>(kReset);
    panelConfig.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panelConfig.bits_per_pixel = 16;
    panelConfig.vendor_config = &vendor;

    if (!check(esp_lcd_new_panel_sh8601(gIo, &panelConfig, &gPanel),
               "SH8601 panel driver"))
        return false;
    if (!check(esp_lcd_panel_reset(gPanel), "Panel reset") ||
        !check(esp_lcd_panel_init(gPanel), "Panel power-up") ||
        !check(esp_lcd_panel_disp_on_off(gPanel, true), "Panel display on"))
        return false;

    // Light the panel before attempting a frame transfer so the backlight
    // is visible even when the SPI transfer path isn't functioning.
    setBacklight(mtg_session::kBrightDuty);
    ESP_LOGI(kTag, "MTG status LCD hardware initialized");
    return true;
}

void displayTask(void *) {
    if (!initDisplayHardware()) {
        ESP_LOGE(kTag, "LCD initialization failed; USB receiver remains active");
        gDisplayTask = nullptr;
        vTaskDelete(nullptr);
        return;
    }

    uint32_t drawnGeneration = 0;
    PendingStatus previous{};
    bool hadFrame = false;
    bool backlightDimmed=false;
    while (true) {
        PendingStatus snapshot;
        taskENTER_CRITICAL(&gStatusLock);
        snapshot = gPending;
        taskEXIT_CRITICAL(&gStatusLock);

        const bool shouldDim=snapshot.gameMode && snapshot.game.dimmed;
        if(shouldDim!=backlightDimmed) {
            setBacklight(shouldDim?mtg_session::kDimDuty:mtg_session::kBrightDuty);
            backlightDimmed=shouldDim;
        }
        const bool changed = !hadFrame || snapshot.generation != drawnGeneration;
        if(snapshot.gameMode && (!hadFrame ||
            snapshot.game.artworkRevision!=previous.game.artworkRevision)) {
            // A failed icon read may have been repaired by synchronization.
            // Keep good content-addressed pixels but invalidate fallback
            // sprites so they cannot conceal the newly restored image.
            for(auto &icon:gUploadedIcons) if(!icon.valid) icon.ref=0;
            for(auto &sprite:gCounterSprites) if(sprite.customIcon) sprite.valid=false;
            for(auto &sprite:gEditorSprites) if(sprite.customIcon) sprite.valid=false;
        }
        // Independent menu path: battery-only updates do not redraw it.
        // A new detent replaces an in-flight animation instead of queueing
        // ten complete frame transfers for each intermediate deck.
        const bool menu=snapshot.gameMode && snapshot.game.screen==MtgScreen::ChooseDeck;
        if(menu) {
            const bool oldMenu=hadFrame && previous.gameMode &&
                previous.game.screen==MtgScreen::ChooseDeck;
            const bool identityChanged=!oldMenu ||
                previous.game.artworkRevision!=snapshot.game.artworkRevision ||
                std::strcmp(previous.game.deckId,snapshot.game.deckId)!=0 ||
                std::strcmp(previous.game.deckName,snapshot.game.deckName)!=0 ||
                previous.game.deckCount!=snapshot.game.deckCount ||
                previous.game.deckIndex!=snapshot.game.deckIndex;
            const bool shellChanged=!oldMenu || previous.game.menuSaved!=snapshot.game.menuSaved;
            const bool enteringUp=!oldMenu && hadFrame && previous.gameMode &&
                previous.game.screen==MtgScreen::Dashboard &&
                gNavOutgoing && gNavIncoming;
            if(enteringUp) {
                std::memcpy(gNavOutgoing,gFrame,360u*360u*2u);
                gNavSliding=true;
                gNavStartedUs=0;
                gNavLastMoved=-1;
                gMenuSliding=false;
            }
            // Build the overlay offscreen. The frozen dashboard stays at
            // its original coordinates and only the covered rows change.
            // Navigation owns LCD presentation until it finishes.
            const bool rebuild=identityChanged || shellChanged ||
                (menuCacheAvailable() && !gMenuCacheValid);
            if(rebuild) {
                const int64_t prepStart=esp_timer_get_time();
                if(!menuCacheAvailable()) {
                    drawMainMenu(snapshot.game);
                    gMenuSliding=false;
                    if(!gNavSliding && !presentRows(0,360)) break;
                } else {
                    const bool animate=!gNavSliding && gMenuCacheValid && oldMenu &&
                        identityChanged &&
                        previous.game.artworkRevision==snapshot.game.artworkRevision &&
                        std::strcmp(previous.game.deckId,snapshot.game.deckId)!=0 &&
                        snapshot.game.menuDirection!=0 && snapshot.game.deckCount>1;
                    const bool full=gNavSliding || !gMenuCacheValid || shellChanged ||
                        previous.game.deckCount==0 || snapshot.game.deckCount==0;
                    if(!gMenuBase || gMenuShellSaved!=snapshot.game.menuSaved)
                        prepareMenuShell(snapshot.game.menuSaved);
                    selectMenuContent(snapshot.game,animate);
                    if(full) std::memcpy(gFrame,gMenuBase,360u*360u*2u);
                    drawMenuPosition(snapshot.game);
                    gMenuCacheValid=true;
                    gMenuDirection=snapshot.game.menuDirection<0?-1:1;
                    gMenuSliding=animate;
                    gMenuFrames=0;
                    gMenuLastShift=animate?
                        mtg_menu_slide::offset(mtg_menu_slide::kFirstMotionUs,gMenuDirection):0;
                    drawCachedMenuFrame(gMenuLastShift);
                    gMenuStartedUs=esp_timer_get_time()-(animate?mtg_menu_slide::kFirstMotionUs:0);
                    if(!gNavSliding &&
                        !presentRows(full?0:gMenuTop,full?360:std::max(gMenuBottom,220))) break;
                }
                if(gNavSliding)
                    std::memcpy(gNavIncoming,gFrame,360u*360u*2u);
                ESP_LOGI(kTag,"Menu setup %ld ms",
                    static_cast<long>((esp_timer_get_time()-prepStart)/1000));
            }
            if(gNavSliding) {
                if(!gNavStartedUs)
                    gNavStartedUs=esp_timer_get_time()-mtg_menu_slide::kFirstMotionUs;
                const int64_t frameStart=esp_timer_get_time();
                const int moved=360-mtg_menu_slide::offset(frameStart-gNavStartedUs,1);
                if(rebuild || moved!=gNavLastMoved) {
                    const int top=mtg_menu_slide::upwardOverlay(
                        gFrame,gNavOutgoing,gNavIncoming,kWidth,kHeight,moved);
                    // Source is the cached menu itself. Its first 'moved'
                    // rows are exactly the entering overlay rectangle.
                    // No further composition or unrelated LCD calls occur
                    // before the entire logical window is transferred.
                    if(!presentUpwardFrame(top)) break;
                    gNavLastMoved=moved;
                    ESP_LOGD(kTag,"Overlay y=%d transfer=%ld ms",top,
                        static_cast<long>((esp_timer_get_time()-frameStart)/1000));
                }
                if(moved==360) gNavSliding=false;
            } else if(gMenuSliding && !rebuild) {
                const int shift=mtg_menu_slide::offset(esp_timer_get_time()-gMenuStartedUs,gMenuDirection);
                if(shift!=gMenuLastShift) {
                    drawCachedMenuFrame(shift);
                    if(!presentRows(gMenuTop,gMenuBottom)) break;
                    gMenuLastShift=shift;
                    ++gMenuFrames;
                }
                if(shift==0) {
                    gMenuSliding=false;
                    ESP_LOGI(kTag,"Menu slide: %d frames in %ld ms",gMenuFrames,
                        static_cast<long>((esp_timer_get_time()-gMenuStartedUs)/1000));
                }
            }
            gDamageMotion.active=false;
            gBottomAnimation=BottomAnimation::None;
            drawnGeneration=snapshot.generation;
            previous=snapshot;
            hadFrame=true;
            // Opportunistic adjacent-deck prefetch. Never do it while
            // animating or when a newer input snapshot is already pending.
            bool pending=false;
            taskENTER_CRITICAL(&gStatusLock);
            pending=gPending.generation!=snapshot.generation;
            taskEXIT_CRITICAL(&gStatusLock);
            if(!pending && !gMenuSliding && !gNavSliding && menuCacheAvailable() &&
                prefetchMenuNeighbor(snapshot.game)) continue;
            ulTaskNotifyTake(pdTRUE,(gMenuSliding || gNavSliding)?
                std::max<TickType_t>(1,pdMS_TO_TICKS(5)):portMAX_DELAY);
            continue;
        }
        gMenuSliding=false;
        gNavSliding=false;
        gMenuCacheValid=false;
        // Scrolling the popup must not rerender the underlying dashboard.
        // Transfer only its list band when no other visible state changed.
        if(changed && hadFrame && previous.gameMode && snapshot.gameMode &&
           previous.game.screen==MtgScreen::StatusPanel &&
           snapshot.game.screen==MtgScreen::StatusPanel &&
           previous.game.artworkRevision==snapshot.game.artworkRevision &&
           std::strcmp(previous.game.deckId,snapshot.game.deckId)==0 &&
           previous.game.effectScrollPx!=snapshot.game.effectScrollPx &&
           previous.game.effectTotalRows==snapshot.game.effectTotalRows &&
           previous.game.activeEffects==snapshot.game.activeEffects &&
           previous.game.customActiveCount==snapshot.game.customActiveCount &&
           previous.game.activeBadgeCount==snapshot.game.activeBadgeCount &&
           previous.game.batteryPercent==snapshot.game.batteryPercent) {
            drawEffectList(snapshot.game);
            constexpr auto list=mtg_ui::kEffectList;
            if(!presentRows(list.y,list.y+list.h)) break;
            drawnGeneration=snapshot.generation;
            previous=snapshot;
            hadFrame=true;
            continue;
        }
        if (changed) {
            DirtyRows dirty = calculateDamage(previous, snapshot, hadFrame);
            const bool sameDashboard=hadFrame && previous.gameMode && snapshot.gameMode &&
                previous.game.screen==MtgScreen::Dashboard &&
                snapshot.game.screen==MtgScreen::Dashboard &&
                previous.game.deckCount==snapshot.game.deckCount &&
                snapshot.game.deckCount>0 &&
                previous.game.artworkRevision==snapshot.game.artworkRevision &&
                std::strcmp(previous.game.deckId,snapshot.game.deckId)==0;
            if(sameDashboard) beginDamageMotion(previous.game,snapshot.game);
            else gDamageMotion.active=false;
            const bool damageMoving=sameDashboard && gBackdrop && gBackdropValid &&
                (snapshot.game.damageDragActive || gDamageMotion.active);
            bool damageBandDirty=false;
            for(int i=0;i<dirty.count;++i)
                if(dirty.ranges[i].start<=mtg_ui::kDamageTop &&
                   dirty.ranges[i].end>mtg_ui::kDamageBottom) damageBandDirty=true;
            if(damageMoving && !damageBandDirty) {
                dirty.add(mtg_ui::kDamageTop,mtg_ui::kDamageBottom+1);
                damageBandDirty=true;
            }
            if (hadFrame && previous.gameMode && snapshot.gameMode &&
                previous.game.screen == MtgScreen::Dashboard &&
                snapshot.game.screen == MtgScreen::Dashboard &&
                std::strcmp(previous.game.deckId,snapshot.game.deckId) == 0) {
                const MtgGameView &old = previous.game;
                const MtgGameView &now = snapshot.game;
                if (old.page != now.page &&
                    (old.tileCount > 0 || now.tileCount > 0) && gBackdrop) {
                    gSlideFromGame = old;
                    gSlideToGame = now;
                    gBottomAnimation = BottomAnimation::Slide;
                    gSlideDirection = now.page > old.page ? 1 : -1;
                    gSlideStartFraction = old.dragActive ?
                        std::clamp(float(std::abs(old.dragOffsetPx))/float(mtg_ui::kCarouselTravel),0.0f,1.0f) : 0.0f;
                    gAnimatedTile = -1;
                    gAnimationStartedUs = 0;
                } else if (old.dragActive && !now.dragActive &&
                           old.page == now.page && gBackdrop) {
                    // An insufficient swipe glides back to the starting page.
                    gSlideFromGame=old;
                    gSnapFromOffset=old.dragOffsetPx;
                    gBottomAnimation=BottomAnimation::SnapBack;
                    gAnimationStartedUs=0;
                    gSlideToGame=now;
                } else if (now.dragActive) {
                    // Finger position is the animation clock while touching.
                    gBottomAnimation=BottomAnimation::None;
                } else if (gBottomAnimation==BottomAnimation::Slide ||
                           gBottomAnimation==BottomAnimation::SnapBack) {
                    // Unrelated updates must not restart an in-flight slide.
                    gSlideToGame=now;
                } else {
                    int pulse = -1;
                    for (int i = 0; i < 2; ++i)
                        if (now.tileCount > i && old.tileCount > i &&
                            (now.tiles[i].value != old.tiles[i].value ||
                             now.tiles[i].selected != old.tiles[i].selected)) {
                            pulse = i;
                            break;
                        }
                    if (pulse >= 0) {
                        gBottomAnimation = BottomAnimation::Pulse;
                        gAnimatedTile = pulse;
                        gAnimationStartedUs = esp_timer_get_time();
                    }
                }
            } else {
                gBottomAnimation = BottomAnimation::None;
            }
            const bool bottomSliding=gBottomAnimation==BottomAnimation::Slide ||
                gBottomAnimation==BottomAnimation::SnapBack;
            gAnimationProgress = gBottomAnimation==BottomAnimation::None?1.0f:
                !gAnimationStartedUs?0.0f:bottomSliding?
                mtg_menu_slide::progress(esp_timer_get_time()-gAnimationStartedUs):
                std::clamp(float(esp_timer_get_time()-gAnimationStartedUs)/220000.0f,0.0f,1.0f);
            if(gBottomAnimation!=BottomAnimation::None)
                dirty.add(mtg_ui::kCarouselTop,mtg_ui::kCarouselBottom+1);
            bool bottomOnly=sameDashboard && gBackdrop && gBackdropValid &&
                dirty.count>0 && !damageMoving;
            for(int i=0;i<dirty.count;++i)
                bottomOnly &= dirty.ranges[i].start>=252 && dirty.ranges[i].end<=297;
            const bool damageOnly=sameDashboard && gBackdrop && gBackdropValid &&
                dirty.count==1 && dirty.ranges[0].start==mtg_ui::kDamageTop &&
                dirty.ranges[0].end==mtg_ui::kDamageBottom+1 &&
                gBottomAnimation==BottomAnimation::None && !snapshot.game.dragActive;
            constexpr auto timer=mtg_ui::kGameTimer;
            const bool timerOnly=sameDashboard && gBackdrop && gBackdropValid &&
                dirty.count==1 && dirty.ranges[0].start==timer.y &&
                dirty.ranges[0].end==timer.y+timer.h &&
                gBottomAnimation==BottomAnimation::None && !damageMoving;
            if(timerOnly) {
                for(int y=timer.y;y<timer.y+timer.h;++y)
                    std::memcpy(gFrame+size_t(y)*360u+timer.x,
                        gBackdrop+size_t(y)*360u+timer.x,size_t(timer.w)*2u);
                drawGameTimer(snapshot.game);
            } else if (damageOnly) {
                drawDamageStrip(snapshot.game);
            } else if (snapshot.gameMode &&
                snapshot.game.screen==MtgScreen::EditCounters &&
                gEditBaseValid && gEditBase && hadFrame &&
                previous.gameMode &&
                previous.game.screen==MtgScreen::EditCounters &&
                std::strcmp(previous.game.deckId,snapshot.game.deckId)==0 &&
                previous.game.artworkRevision==snapshot.game.artworkRevision) {
                drawEditScrollOnly(snapshot.game);
            } else if (bottomOnly) {
                // Only dots and moving tiles change. Keep the surrounding
                // chrome and pencil exactly as they were drawn.
                for(int y=252;y<mtg_ui::kCarouselTop;++y)
                    std::memcpy(gFrame+size_t(y)*360u,gBackdrop+size_t(y)*360u,360u*2u);
                drawBottomDots(snapshot.game);
                if(!snapshot.game.dragActive && !bottomSliding &&
                   gBottomAnimation!=BottomAnimation::Pulse)
                    drawBottomSettled(snapshot.game);
            } else if (snapshot.gameMode) {
                drawDashboard(snapshot.game);
            } else {
                drawState(snapshot.state,snapshot.decks,snapshot.percent,
                          snapshot.detail);
            }
            if (snapshot.gameMode && snapshot.game.screen==MtgScreen::Dashboard &&
                snapshot.game.dragActive && gBackdrop && gBackdropValid)
                drawBottomFingerDrag(snapshot.game,snapshot.game.dragOffsetPx);
            else if(bottomSliding && gAnimationProgress>=1.0f) {
                gBottomAnimation=BottomAnimation::None;
                drawBottomSettled(snapshot.game);
            } else if (gBottomAnimation == BottomAnimation::Slide)
                drawBottomTransition(gSlideFromGame,gSlideToGame,gAnimationProgress);
            else if (gBottomAnimation == BottomAnimation::SnapBack) {
                // Live values remain current even if the dial is turned
                // during a rejected swipe; retain the old neighbor only.
                drawBottomFingerDrag(snapshot.game,int(float(gSnapFromOffset)*
                    (1.0f-mtg_menu_slide::ease(gAnimationProgress))),&gSlideFromGame);
            } else if(bottomOnly && gBottomAnimation==BottomAnimation::Pulse)
                redrawBottomPulse(snapshot.game);
            if (damageMoving && !damageOnly) drawDamageStrip(snapshot.game);
            if (snapshot.gameMode && snapshot.game.deckCount>0 &&
                (snapshot.game.screen==MtgScreen::Dashboard ||
                 snapshot.game.screen==MtgScreen::StatusPanel)) {
                // Restore only independent overlay areas on fast paths.
                if (sameDashboard && gBackdrop && gBackdropValid) {
                    constexpr mtg_ui::Rect regions[]={mtg_ui::kEffectsInterior,
                        mtg_ui::kBatteryInterior,mtg_ui::kDelta};
                    for(const auto &r:regions)
                        for(int y=r.y;y<r.y+r.h;++y)
                            std::memcpy(gFrame+size_t(y)*360u+r.x,
                                gBackdrop+size_t(y)*360u+r.x,size_t(r.w)*2u);
                }
                drawStatusPlaques(snapshot.game);
                if (snapshot.game.screen==MtgScreen::Dashboard) drawChangeBadge(snapshot.game);
                else drawQuickEffects(snapshot.game);
            }
            if (!presentDirty(dirty)) {
                ESP_LOGE(kTag, "LCD transfer failed; USB sync remains active");
                break;
            }
            const int64_t presentedUs=esp_timer_get_time();
            if(gDamageMotion.active && !gDamageMotion.startedUs)
                gDamageMotion.startedUs=presentedUs;
            if(gBottomAnimation!=BottomAnimation::None && !gAnimationStartedUs)
                gAnimationStartedUs=presentedUs;
            drawnGeneration = snapshot.generation;
            previous = snapshot;
            hadFrame = true;
        } else if (gBottomAnimation != BottomAnimation::None || gDamageMotion.active) {
            if (gDamageMotion.active) {
                drawDamageStrip(snapshot.game);
                if (!presentRows(mtg_ui::kDamageTop,mtg_ui::kDamageBottom+1)) {
                    ESP_LOGE(kTag,"LCD damage animation transfer failed");
                    break;
                }
            }
            if (gBottomAnimation != BottomAnimation::None) {
            // Same 180ms easing as the main menu for slides; keep the
            // existing 220ms selection pulse. Slow frames are skipped.
            const int64_t kAnimationDurationUs=gBottomAnimation==BottomAnimation::Pulse?
                220000:mtg_menu_slide::kDurationUs;
            const int64_t elapsed = esp_timer_get_time() - gAnimationStartedUs;
            gAnimationProgress = std::clamp(
                float(elapsed) / float(kAnimationDurationUs),0.0f,1.0f);
            if (gAnimationProgress>=1.0f) {
                // Final frame uses the original static renderer, preserving
                // exact settled artwork and the latest counter values.
                gBottomAnimation=BottomAnimation::None;
                drawBottomSettled(snapshot.game);
            } else if (gBottomAnimation == BottomAnimation::Slide)
                drawBottomTransition(gSlideFromGame,gSlideToGame,gAnimationProgress);
            else if (gBottomAnimation == BottomAnimation::SnapBack) {
                drawBottomFingerDrag(snapshot.game,int(float(gSnapFromOffset)*
                    (1.0f-mtg_menu_slide::ease(gAnimationProgress))),&gSlideFromGame);
            } else
                redrawBottomPulse(snapshot.game);
            if (!presentRows(mtg_ui::kCarouselTop,mtg_ui::kCarouselBottom+1)) {
                ESP_LOGE(kTag,"LCD bottom animation transfer failed");
                break;
            }
            if (elapsed >= kAnimationDurationUs)
                gBottomAnimation = BottomAnimation::None;
            }
        }
        // Wake during either carousel's brief release animation.
        ulTaskNotifyTake(pdTRUE, gBottomAnimation==BottomAnimation::None &&
                         !gDamageMotion.active ? portMAX_DELAY :
                         std::max<TickType_t>(1,pdMS_TO_TICKS(5)));
    }
    gDisplayTask = nullptr;
    vTaskDelete(nullptr);
}

} // namespace

bool mtg_display_init() {
    // Never initialize the LCD synchronously from app_main. Full LCD
    // initialization and DMA flushes can block. The USB sync receiver
    // must be serviced independently, even if the screen is broken.
    return xTaskCreate(displayTask, "mtg_lcd", 10240, nullptr,
                       tskIDLE_PRIORITY + 1, &gDisplayTask)
           == pdPASS;
}

void mtg_display_show(MthStatus state, int storedDecks, int percent,
                      const char *detail) {
    // This function is deliberately nonblocking so even progress updates
    // can't hold up the USB receive loop.
    taskENTER_CRITICAL(&gStatusLock);
    gPending.gameMode = false;
    gPending.state = state;
    gPending.decks = storedDecks;
    gPending.percent = percent;
    if (detail) {
        std::strncpy(gPending.detail, detail, sizeof(gPending.detail) - 1);
        gPending.detail[sizeof(gPending.detail) - 1] = '\0';
    } else {
        gPending.detail[0] = '\0';
    }
    ++gPending.generation;
    taskEXIT_CRITICAL(&gStatusLock);
    if (gDisplayTask) xTaskNotifyGive(gDisplayTask);
}


void mtg_display_showGame(const MtgGameView &view) {
    taskENTER_CRITICAL(&gStatusLock);
    gPending.gameMode = true;
    gPending.game = view;
    ++gPending.generation;
    taskEXIT_CRITICAL(&gStatusLock);
    if (gDisplayTask) xTaskNotifyGive(gDisplayTask);
}
