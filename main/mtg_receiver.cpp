// MTG Tracker USB deck-profile receiver — native ESP-IDF 6.1.
// Boot, sync progress and errors are shown on the round LCD.
// Touch, encoder and audio are later milestones.
// Wire-compatible with mtg-tracker-desktop/src/DeviceSync.cpp (MTG1 protocol).

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cinttypes>
#include <cstring>
#include <string>
#include <sys/time.h>

#include "mtg_display.h"
#include "mtg_game.h"
#include "mtg_battery.h"
#include "mtg_protocol.h"
#include "cJSON.h"
#include "driver/usb_serial_jtag.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
// The knob exposes its ESP32-S3 on the built-in USB Serial/JTAG interface.
// Its USB-C reverse orientation connects a separate classic ESP32 UART bridge.
// Do NOT use UART0 for MTG1 sync: that is not the S3 COM port.
constexpr size_t kMaxPayload = mtg_protocol::kMaxLibraryBytes;
constexpr size_t kMaxChunk = 1024;
constexpr size_t kMaxLine = 95;
constexpr int64_t kIdleTimeoutUs = 15000000;
constexpr char kFolder[] = "/mtg";
constexpr char kLive[] = "/mtg/decks.json";
constexpr char kTemp[] = "/mtg/decks.tmp";
constexpr char kBackup[] = "/mtg/decks.bak";
constexpr size_t kArtworkBytes = mtg_protocol::kArtworkBytes;
enum class TransferKind { None, Library, Artwork, Icon };
TransferKind transferKind = TransferKind::None;
char artId[9] = {};
char artStaging[40] = {};
char artTarget[40] = {};
char artBackup[40] = {};


bool storageReady = false;
bool receiving = false;
FILE *staging = nullptr;
size_t expectedBytes = 0;
size_t receivedBytes = 0;
size_t chunkRemaining = 0;
uint32_t expectedCrc = 0;
uint32_t rollingCrc = 0xFFFFFFFFu;
int64_t lastByteAt = 0;
char line[kMaxLine + 1] = {};
size_t lineLength = 0;
int lastProgressStep = -1;
int shownDeckCount = 0;

void reply(const char *message) {
    // On native USB the Win32 COM endpoint maps to the S3 USB Serial/JTAG
    // hardware, not ESP-IDF UART0. TX buffering prevents dropped ACKs.
    usb_serial_jtag_write_bytes(message, std::strlen(message),
                                pdMS_TO_TICKS(1000));
    usb_serial_jtag_write_bytes("\n", 1, pdMS_TO_TICKS(1000));
}

void replyError(const char *reason) {
    mtg_display_show(MthStatus::Error, shownDeckCount, 0, reason);
    char output[100];
    std::snprintf(output, sizeof(output), "MTG1 ERROR %s", reason);
    reply(output);
}

bool exists(const char *path) {
    FILE *file = std::fopen(path, "rb");
    if (!file) return false;
    std::fclose(file);
    return true;
}

void abortTransfer() {
    if (staging) {
        std::fclose(staging);
        staging = nullptr;
    }
    if (storageReady) {
        if ((transferKind == TransferKind::Artwork || transferKind == TransferKind::Icon) && artStaging[0])
            std::remove(artStaging);
        else
            std::remove(kTemp);
    }
    transferKind = TransferKind::None;
    artId[0] = artStaging[0] = artTarget[0] = artBackup[0] = '\0';
    receiving = false;
    expectedBytes = 0;
    receivedBytes = 0;
    chunkRemaining = 0;
    expectedCrc = 0;
    rollingCrc = 0xFFFFFFFFu;
}

bool validText(const cJSON *value, bool allowEmpty = false) {
    if (!cJSON_IsString(value) || !value->valuestring) return false;
    size_t length = std::strlen(value->valuestring);
    return length <= mtg_protocol::kMaxTextBytes && (allowEmpty || length > 0);
}

bool validIcon(const cJSON *entry,bool required,bool verifyFile) {
    const cJSON *icon=cJSON_GetObjectItemCaseSensitive(entry,"iconRef");
    if(!icon) return !required;
    if(!cJSON_IsString(icon)) return false;
    const auto ref=mtg_protocol::iconReference(icon->valuestring);
    if(!ref) return false;
    // Existing metadata remains readable if an icon is lost or damaged.
    // Only a new commit must prove that every referenced file is intact.
    if(!verifyFile) return true;
    char path[40];mtg_protocol::iconPath(path,ref);
    FILE *file=std::fopen(path,"rb");
    if(!file) return false;
    const bool valid=mtg_protocol::fileMatches(file,mtg_protocol::kIconBytes,ref);
    std::fclose(file);
    return valid;
}

bool validateDocument(const char *content,size_t size,int &deckCount,bool verifyIcons=false) {
    // The payload is not guaranteed to be NUL-terminated.
    cJSON *root = cJSON_ParseWithLength(content, size);
    if (!root) return false;

    bool valid = cJSON_IsObject(root);
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    const cJSON *decks = cJSON_GetObjectItemCaseSensitive(root, "decks");
    valid = valid && cJSON_IsNumber(version) && version->valuedouble == 1 &&
            cJSON_IsArray(decks) && cJSON_GetArraySize(decks) <= 100;

    if (valid) {
        const cJSON *deck = nullptr;
        cJSON_ArrayForEach(deck, decks) {
            if (!cJSON_IsObject(deck) ||
                !validText(cJSON_GetObjectItemCaseSensitive(deck, "id")) ||
                !validText(cJSON_GetObjectItemCaseSensitive(deck, "name")) ||
                !validText(cJSON_GetObjectItemCaseSensitive(deck, "commander"), true)) {
                valid = false; break;
            }
            const cJSON *colors = cJSON_GetObjectItemCaseSensitive(deck, "colors");
            const cJSON *trackers = cJSON_GetObjectItemCaseSensitive(deck, "trackers");
            const cJSON *custom = cJSON_GetObjectItemCaseSensitive(deck, "customTrackers");
            if (!cJSON_IsArray(colors) || !cJSON_IsArray(trackers) ||
                !cJSON_IsArray(custom) || cJSON_GetArraySize(colors) > 5 ||
                cJSON_GetArraySize(trackers) > 150 || cJSON_GetArraySize(custom) > 100) {
                valid = false; break;
            }

            const cJSON *values=cJSON_GetObjectItemCaseSensitive(deck,"startingValues");
            if(values && !cJSON_IsObject(values)) { valid=false; break; }
            const cJSON *v=nullptr;
            if(values) cJSON_ArrayForEach(v,values) {
                if(!v->string || std::strlen(v->string)>128 || !cJSON_IsNumber(v) ||
                   v->valuedouble < -999 || v->valuedouble > 9999 ||
                   v->valuedouble != v->valueint) { valid=false; break; }
            }
            if(!valid) break;
            const cJSON *entry = nullptr;
            cJSON_ArrayForEach(entry, colors) {
                if (!validText(entry) ||
                    std::strlen(entry->valuestring) != 1 ||
                    !std::strchr("WUBRG", entry->valuestring[0])) {
                    valid = false; break;
                }
            }
            if (!valid) break;

            cJSON_ArrayForEach(entry, trackers) {
                if (!validText(entry)) { valid = false; break; }
            }
            if (!valid) break;

            cJSON_ArrayForEach(entry, custom) {
                if (!cJSON_IsObject(entry) ||
                    !validText(cJSON_GetObjectItemCaseSensitive(entry, "id")) ||
                    !validText(cJSON_GetObjectItemCaseSensitive(entry, "label")) ||
                    !validIcon(entry,false,verifyIcons)) {
                    valid = false; break;
                }
            }
            if (!valid) break;
            const cJSON *emblems=cJSON_GetObjectItemCaseSensitive(deck,"customEmblems");
            if(emblems && (!cJSON_IsArray(emblems) || cJSON_GetArraySize(emblems)>100)) {
                valid=false;break;
            }
            if(emblems) cJSON_ArrayForEach(entry,emblems) {
                if(!cJSON_IsObject(entry) ||
                   !validText(cJSON_GetObjectItemCaseSensitive(entry,"id")) ||
                   !validText(cJSON_GetObjectItemCaseSensitive(entry,"label")) ||
                   !validIcon(entry,true,verifyIcons)) {valid=false;break;}
            }
            if(!valid) break;
        }
    }

    if (valid) deckCount = cJSON_GetArraySize(decks);
    cJSON_Delete(root);
    return valid;
}

bool loadDocument(const char *path, std::string &data) {
    FILE *file = std::fopen(path, "rb");
    if (!file) return false;
    if (std::fseek(file, 0, SEEK_END) != 0) {
        std::fclose(file); return false;
    }
    const long length = std::ftell(file);
    if (length <= 0 || length > long(kMaxPayload) ||
        std::fseek(file, 0, SEEK_SET) != 0) {
        std::fclose(file); return false;
    }
    data.resize(size_t(length));
    const size_t n = std::fread(data.data(), 1, data.size(), file);
    std::fclose(file);
    return n == data.size();
}

bool validSavedDocument(const char *path,int &count,bool verifyIcons=false) {
    std::string data;
    return loadDocument(path, data) &&
           validateDocument(data.data(),data.size(),count,verifyIcons);
}

int storedDeckCount() {
    if (!storageReady) return 0;
    int count = 0;
    return validSavedDocument(kLive, count) ? count : 0;
}

void commitTransfer() {
    if (!receiving || chunkRemaining != 0 || receivedBytes != expectedBytes) {
        replyError("INCOMPLETE");
        return;
    }
    if (std::fflush(staging) != 0) {
        replyError("WRITE");
        abortTransfer(); return;
    }
    const int closed=std::fclose(staging);
    staging=nullptr;
    if(closed!=0) {
        replyError("WRITE");
        abortTransfer();return;
    }

    const uint32_t checksum = rollingCrc ^ 0xFFFFFFFFu;
    if (checksum != expectedCrc) {
        replyError("CRC");
        abortTransfer(); return;
    }

    if (transferKind == TransferKind::Artwork || transferKind == TransferKind::Icon) {
        const bool icon=transferKind==TransferKind::Icon;
        if (expectedBytes != (icon?mtg_protocol::kIconBytes:kArtworkBytes)) {
            replyError("ART_SIZE");
            abortTransfer();
            return;
        }
        const bool previous = exists(artTarget);
        if(icon && previous) {
            // The filename is content-addressed. Never overwrite a valid
            // icon referenced by another deck with different pixel bytes.
            FILE *old=std::fopen(artTarget,"rb");
            FILE *incoming=std::fopen(artStaging,"rb");
            uint8_t a[128],b[128];
            bool identical=old && incoming;
            uint32_t oldCrc=0xFFFFFFFFu;
            size_t oldSize=0;
            if(old && incoming) {
                size_t n=0;
                while((n=std::fread(a,1,sizeof(a),old))>0) {
                    oldSize+=n;oldCrc=mtg_protocol::updateCrc(oldCrc,a,n);
                    const size_t m=std::fread(b,1,n,incoming);
                    if(m!=n || std::memcmp(a,b,n)!=0) identical=false;
                }
                if(std::fgetc(incoming)!=EOF) identical=false;
            }
            if(old) std::fclose(old);
            if(incoming) std::fclose(incoming);
            const bool oldValid=oldSize==mtg_protocol::kIconBytes &&
                (oldCrc^0xFFFFFFFFu)==checksum;
            if(oldValid) {
                if(!identical) {replyError("ICON_COLLISION");abortTransfer();return;}
                std::remove(artStaging);
                char result[100];
                std::snprintf(result,sizeof(result),"MTG1 ICON STORED %s %08lX",
                    artId,static_cast<unsigned long>(checksum));
                reply(result);
                transferKind=TransferKind::None;
                receiving=false;
                expectedBytes=receivedBytes=chunkRemaining=0;
                return;
            }
        }
        std::remove(artBackup);
        if (previous && std::rename(artTarget, artBackup) != 0) {
            replyError("ART_BACKUP");
            abortTransfer(); return;
        }
        if (std::rename(artStaging, artTarget) != 0) {
            if (previous) std::rename(artBackup, artTarget);
            replyError("ART_SAVE");
            abortTransfer(); return;
        }
        if(icon) std::remove(artBackup);
        char result[100];
        std::snprintf(result, sizeof(result), "MTG1 %s STORED %s %08lX",
                      icon?"ICON":"ART",artId, static_cast<unsigned long>(checksum));
        reply(result);
        transferKind = TransferKind::None;
        receiving = false;
        expectedBytes = receivedBytes = chunkRemaining = 0;
        // Icons are staged before metadata; do not reload a deck for each.
        if(!icon) mtg_game_reload_decks();
        return;
    }

    int count = 0;
    if (!validSavedDocument(kTemp,count,true)) {
        replyError("SCHEMA");
        abortTransfer(); return;
    }

    // Only a complete, checksum-verified document can replace the old one.
    // A backup is retained to allow recovery if power fails during promotion.
    const bool previous = exists(kLive);
    std::remove(kBackup);
    if (previous && std::rename(kLive, kBackup) != 0) {
        replyError("BACKUP");
        abortTransfer(); return;
    }
    if (std::rename(kTemp, kLive) != 0) {
        if (previous) std::rename(kBackup, kLive);
        replyError("SAVE");
        abortTransfer(); return;
    }

    receiving = false;
    expectedBytes = receivedBytes = chunkRemaining = 0;
    shownDeckCount = count;
    lastProgressStep = -1;
    char output[100];
    std::snprintf(output, sizeof(output), "MTG1 STORED %d %08lX",
                  count, static_cast<unsigned long>(checksum));
    reply(output);
    mtg_display_show(MthStatus::Complete, shownDeckCount);
    mtg_game_reload_decks();
}

// One USB write per diagnostic line avoids splitting a reply from its
// newline. The host requests each indexed row independently and retries.
void batteryReply(const char *message) {
    char frame[160];
    const int n=std::snprintf(frame,sizeof(frame),"%s\n",message);
    if(n>0 && n<int(sizeof(frame)))
        usb_serial_jtag_write_bytes(frame,size_t(n),pdMS_TO_TICKS(1000));
}
void processLine(const char *command) {
    static mtg_battery::Sample batterySamples[mtg_battery::kCapacity];
    static size_t batteryCount=0;
    if (std::strcmp(command,"MTG1 BATTERY SNAP")==0) {
        if (receiving) { batteryReply("MTG1 ERROR BUSY"); return; }
        batteryCount=mtg_battery_snapshot(batterySamples,mtg_battery::kCapacity);
        char output[96];
        std::snprintf(output,sizeof(output),"MTG1 BATTERY COUNT %u",static_cast<unsigned>(batteryCount));
        batteryReply(output);
        return;
    }
    if (std::strncmp(command,"MTG1 BATTERY GET ",17)==0) {
        if (receiving) { batteryReply("MTG1 ERROR BUSY"); return; }
        unsigned index=0;
        char extra=0;
        if(std::sscanf(command+17,"%u %c",&index,&extra)!=1 || index>=batteryCount) {
            batteryReply("MTG1 ERROR BATTERY_INDEX"); return;
        }
        const auto &sample=batterySamples[index];
        char output[128];
        std::snprintf(output,sizeof(output),"MTG1 BATTERY ROW %u %lu %d %d %d",
            index,static_cast<unsigned long>(sample.uptimeSec),
            sample.raw,sample.pinMv,sample.senseMv);
        batteryReply(output);
        return;
    }
    if (std::strcmp(command, "MTG1 HELLO") == 0) {
        if (receiving) abortTransfer();
        reply("MTG1 READY 1");
        // A handshake alone must not replace the main menu or a live game.
        return;
    }
    if (std::strcmp(command, "MTG1 CAPS") == 0) {
        if (receiving) { replyError("BUSY"); return; }
        // Keep the legacy capability reply byte-for-byte so older
        // desktop applications can still synchronize decks and artwork.
        reply("MTG1 CAPS ART RGB565 360 360 1024");
        return;
    }
    if(std::strcmp(command,"MTG1 CAPS CHECK")==0) {
        if(receiving) {reply("MTG1 ERROR BUSY");return;}
        reply("MTG1 CAPS CHECK CRC32");
        return;
    }
    if(std::strncmp(command,"MTG1 CHECK ",11)==0) {
        // A read-only check never changes the current screen or deck state.
        if(receiving) {reply("MTG1 ERROR BUSY");return;}
        if(!storageReady) {reply("MTG1 ERROR STORAGE");return;}
        mtg_protocol::ArtworkHeader header;
        bool icon=false;
        if(mtg_protocol::parseCheckHeader(command,header,icon)!=mtg_protocol::ArtworkHeaderResult::Ok) {
            reply("MTG1 ERROR CHECK_HEADER");return;
        }
        char path[40];
        std::snprintf(path,sizeof(path),"/mtg/%c%s.%s",icon?'i':'a',
            header.id,icon?"rgba":"rgb");
        FILE *file=std::fopen(path,"rb");
        const bool same=mtg_protocol::fileMatches(file,header.bytes,header.crc);
        if(file) std::fclose(file);
        char output[100];
        std::snprintf(output,sizeof(output),"MTG1 CHECK %s %s %s %08lX",
            same?"SAME":"SEND",icon?"ICON":"ART",header.id,
            static_cast<unsigned long>(header.crc));
        reply(output);
        return;
    }
    if (std::strcmp(command,"MTG1 CAPS ICON")==0) {
        if(receiving) {replyError("BUSY");return;}
        reply("MTG1 CAPS ICON RGBA8888 24 24 1024");
        return;
    }
    if (std::strcmp(command,"MTG1 CAPS TIME")==0) {
        if (receiving) { replyError("BUSY"); return; }
        reply("MTG1 CAPS TIME");
        return;
    }
    if (std::strncmp(command,"MTG1 TIME ",10)==0) {
        if (receiving) { replyError("BUSY"); return; }
        // Desktop sends local civil time as seconds on the UTC scale.
        // No fabricated time after a cold start; sync again after loss of power.
        char *end=nullptr;
        const long long seconds=std::strtoll(command+10,&end,10);
        if (!end || end==command+10 || *end || seconds<1700000000LL ||
            seconds>4102444800LL) { reply("MTG1 ERROR TIME"); return; }
        timeval tv{};
        tv.tv_sec=static_cast<time_t>(seconds);
        if (settimeofday(&tv,nullptr)!=0) { reply("MTG1 ERROR TIME"); return; }
        reply("MTG1 TIME OK");
        return;
    }
    if (std::strcmp(command, "MTG1 STATUS") == 0) {
        if (receiving) { replyError("BUSY"); return; }
        char output[100];
        std::snprintf(output, sizeof(output), "MTG1 STATUS %d", storedDeckCount());
        reply(output);
        return;
    }

    if (std::strncmp(command, "MTG1 ART ", 9) == 0 ||
        std::strncmp(command, "MTG1 ICON ", 10) == 0) {
        const bool icon=std::strncmp(command,"MTG1 ICON ",10)==0;
        if (!storageReady) { replyError("STORAGE"); return; }
        if (receiving) { replyError("BUSY"); return; }
        mtg_protocol::ArtworkHeader header;
        const auto parsed = icon?mtg_protocol::parseIconHeader(command,header):
            mtg_protocol::parseArtworkHeader(command, header);
        if (parsed == mtg_protocol::ArtworkHeaderResult::Invalid) {
            replyError("ART_HEADER"); return;
        }
        if (parsed == mtg_protocol::ArtworkHeaderResult::WrongSize) {
            ESP_LOGW("mtg", "Artwork byte count mismatch: received %u, expected %u",
                     static_cast<unsigned>(header.bytes),
                     static_cast<unsigned>(kArtworkBytes));
            replyError("ART_SIZE"); return;
        }
        std::snprintf(artId, sizeof(artId), "%s", header.id);
        std::snprintf(artStaging, sizeof(artStaging), "/mtg/%c%s.tmp",icon?'i':'a',artId);
        std::snprintf(artTarget, sizeof(artTarget), "/mtg/%c%s.%s",icon?'i':'a',artId,icon?"rgba":"rgb");
        std::snprintf(artBackup, sizeof(artBackup), "/mtg/%c%s.bak",icon?'i':'a',artId);
        transferKind = icon?TransferKind::Icon:TransferKind::Artwork;
        expectedBytes = header.bytes;
        receivedBytes = chunkRemaining = 0;
        expectedCrc = header.crc;
        rollingCrc = 0xFFFFFFFFu;
        std::remove(artStaging);
        staging = std::fopen(artStaging, "wb");
        if (!staging) { replyError("ART_STORAGE"); abortTransfer(); return; }
        receiving = true;
        lastByteAt = esp_timer_get_time();
        lastProgressStep = 0;
        reply("MTG1 OK");
        mtg_display_show(MthStatus::Receiving, shownDeckCount, 0);
        return;
    }
    if (std::strncmp(command, "MTG1 BEGIN ", 11) == 0) {
        if (!storageReady) { replyError("STORAGE"); return; }
        if (receiving) { replyError("BUSY"); return; }
        unsigned long total = 0;
        char crcHex[9] = {};
        char extra = '\0';
        if (std::sscanf(command, "MTG1 BEGIN %lu %8[0-9A-F] %c",
                        &total, crcHex, &extra) != 2 ||
            std::strlen(crcHex) != 8 || total == 0 || total > kMaxPayload) {
            replyError("BEGIN"); return;
        }
        transferKind = TransferKind::Library;
        expectedBytes = size_t(total);
        receivedBytes = chunkRemaining = 0;
        expectedCrc = static_cast<uint32_t>(std::strtoul(crcHex, nullptr, 16));
        rollingCrc = 0xFFFFFFFFu;

        std::remove(kTemp);
        staging = std::fopen(kTemp, "wb");
        if (!staging) {
            replyError("STORAGE");
            abortTransfer();
            return;
        }
        receiving = true;
        lastByteAt = esp_timer_get_time();
        lastProgressStep = 0;
        reply("MTG1 OK");
        mtg_display_show(MthStatus::Receiving, shownDeckCount, 0);
        return;
    }

    if (std::strncmp(command, "MTG1 CHUNK ", 11) == 0) {
        unsigned long requested = 0;
        char extra = '\0';
        if (!receiving || chunkRemaining != 0 ||
            std::sscanf(command, "MTG1 CHUNK %lu %c", &requested, &extra) != 1 ||
            requested == 0 || requested > kMaxChunk ||
            receivedBytes + requested > expectedBytes) {
            replyError("CHUNK");
            abortTransfer(); return;
        }
        chunkRemaining = size_t(requested);
        lastByteAt = esp_timer_get_time();
        return;
    }

    if (std::strcmp(command, "MTG1 COMMIT") == 0) {
        commitTransfer();
        return;
    }
    replyError("COMMAND");
}

void receiveByte(uint8_t byte) {
    if (chunkRemaining > 0) {
        if (!staging || std::fwrite(&byte, 1, 1, staging) != 1) {
            replyError("WRITE");
            abortTransfer();
            return;
        }
        rollingCrc = mtg_protocol::updateCrc(rollingCrc, &byte, 1);
        ++receivedBytes;
        --chunkRemaining;
        lastByteAt = esp_timer_get_time();
        if (chunkRemaining == 0) {
            char output[100];
            std::snprintf(output, sizeof(output), "MTG1 NEXT %u",
                          static_cast<unsigned>(receivedBytes));
            reply(output);
            const int step = expectedBytes ? int((receivedBytes * 10) / expectedBytes) : 0;
            if (step > lastProgressStep) {
                lastProgressStep = step;
                mtg_display_show(MthStatus::Receiving, shownDeckCount, step * 10);
            }
        }
        return;
    }

    if (byte == '\r') return;
    if (byte == '\n') {
        line[lineLength] = '\0';
        if (lineLength) processLine(line);
        lineLength = 0;
        return;
    }
    if (byte < 32 || byte > 126 || lineLength >= kMaxLine) {
        lineLength = 0;
        if (receiving) abortTransfer();
        replyError("LINE");
        return;
    }
    line[lineLength++] = char(byte);
}

void setupStorage() {
    esp_vfs_spiffs_conf_t conf = {};
    conf.base_path = kFolder;
    conf.partition_label = "storage";
    conf.max_files = 12;
    // New units need an initial SPIFFS format. A previous Arduino/LittleFS
    // image, if ever flashed, is NOT storage-compatible with this firmware.
    conf.format_if_mount_failed = true;

    const esp_err_t result = esp_vfs_spiffs_register(&conf);
    storageReady = result == ESP_OK;
    if (!storageReady) {
        ESP_LOGE("mtg", "SPIFFS mount failed: %s", esp_err_to_name(result));
        return;
    }

    int count = 0;
    if (!validSavedDocument(kLive, count) && validSavedDocument(kBackup, count)) {
        // Restore the last verified profile if the newest file was lost.
        std::remove(kLive);
        std::rename(kBackup, kLive);
    }
    std::remove(kTemp); // An incomplete transfer from a previous boot.
}

void setupSerial() {
    usb_serial_jtag_driver_config_t config = {};
    config.tx_buffer_size = 4096;
    config.rx_buffer_size = 4096;
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    ESP_LOGI("mtg", "USB Serial/JTAG receiver installed on S3 native USB");
}
} // namespace

extern "C" void app_main(void) {
    // Native USB comes up FIRST. LCD bring-up runs on its own FreeRTOS task,
    // so a stalled QSPI panel cannot prevent a MTG1 HELLO response.
    setupSerial();
    mtg_battery_start();
    const bool lcdTaskStarted = mtg_display_init();
    setupStorage();
    shownDeckCount = storedDeckCount();
    mtg_display_show(storageReady ? MthStatus::Ready : MthStatus::StorageError,
                     shownDeckCount);
    if (storageReady) mtg_game_start();
    ESP_LOGI("mtg", "MTG1 USB receiver ready, storage=%d, lcd_task=%d, decks=%d",
             int(storageReady), int(lcdTaskStarted), shownDeckCount);

    while (true) {
        // A single driver call per available block, with the same streaming
        // byte parser and chunk ACK boundaries as before.
        uint8_t bytes[256];
        const int count=usb_serial_jtag_read_bytes(bytes,sizeof(bytes),pdMS_TO_TICKS(20));
        for(int i=0;i<count;++i) receiveByte(bytes[i]);
        if (receiving &&
            esp_timer_get_time() - lastByteAt > kIdleTimeoutUs) {
            abortTransfer();
            replyError("TIMEOUT");
        }
    }
}
