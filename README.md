# MTG Tracker — ESP32-S3 firmware

Firmware for the [Waveshare ESP32-S3-Knob-Touch-LCD-1.8](https://www.waveshare.com/wiki/ESP32-S3-Knob-Touch-LCD-1.8).
The desktop deck manager is a [separate repository](https://github.com/JohnathanKong/mtg-tracker-desktop).

**This repository is a native ESP-IDF v6.1 / C++ project, using the exact same VS Code development workflow as the GC8 gauge.** No PlatformIO, Arduino IDE, Docker, browser flasher, or manually invoked Python/esptool commands are needed for everyday firmware development.

> **Current milestone:** The round **360×360 screen** runs the **portrait-left Always Track dashboard** with the deck's uploaded commander art, editable life/poison/rad/commander-damage/deaths/casts values, calculated commander tax, deck selection, and per-deck saved game state. The receiver retains the existing USB deck/artwork synchronization. See [Device UI v0.2](docs/device-ui-v2.md). Flashing **replaces the existing Waveshare factory firmware** on the S3. Save the vendor's [factory firmware/recovery instructions](https://www.waveshare.com/wiki/ESP32-S3-Knob-Touch-LCD-1.8) before flashing.

**First build after the display update:** Run `git pull` then `build.bat` normally from the ESP-IDF terminal. `build.bat` detects an old `sdkconfig` without PSRAM, saves it as `sdkconfig.pre-display-backup`, and regenerates the ESP32-S3 configuration with display support. It does not remove deck profiles. If ESP-IDF still reports a stale build directory, remove only generated `build/` and retry.

## Windows 11 / VS Code — everyday build

Prerequisites: VS Code with the **Espressif IDF** extension already configured for **ESP-IDF v6.1**, and this repo cloned. You can reuse the very same ESP-IDF installation you use for your GC8 gauge. The MTG knob is a **different board/project**; nothing in the GC8 repository needs to be changed.

1. Open this folder in VS Code: `C:\Users\User\Projects\mtg-tracker` (adjust if you cloned elsewhere).
2. Press **Ctrl+Shift+P** and choose **ESP-IDF: Set Espressif Device Target** → **esp32s3** (NOT plain `esp32`). The VS Code ESP-IDF status bar should display **esp32s3**.
3. Open a **new** terminal via **Ctrl+Shift+P → ESP-IDF: Open ESP-IDF Terminal**. **Do not use ordinary PowerShell or Git Bash**: they will not have the ESP-IDF environment configured.
4. In that new ESP-IDF terminal, run **`build.bat`** (or `.\build.bat` if it is a PowerShell terminal).
5. Wait for the build to finish. **Do not flash if the build fails.** Copy the **first actual error** and last 20–30 output lines if troubleshooting is needed.

After a successful build, connect the MTG Waveshare by USB-C, select the correct **ESP32-S3** COM port and **UART** flashing method in the ESP-IDF extension, then run **ESP-IDF: Flash Your Project**. After flashing, run **ESP-IDF: Monitor Device** to inspect boot logs. Exit the monitor with **Ctrl+]**.

**That's the entire workflow: select `esp32s3` → open ESP-IDF terminal → `build.bat` → Flash Your Project → Monitor Device.**

**You do not need the physical device connected to build firmware.** Device detection and the COM-port choice are only needed for **flashing and monitoring after a successful build**.

You do not need to build a separate `.bin` with Docker or run Espressif's browser-based flashing tool. The ESP-IDF extension uses the app, partition table and bootloader from **this project's own ESP-IDF build**.

### First build after switching from the old PlatformIO prototype

Do this **once**, before building the converted project:

1. Stop running builds and serial monitors.
2. Run `git pull` in the MTG project folder.
3. If the project root contains `sdkconfig` from an unrelated ESP-IDF setup, rename it to `sdkconfig.backup`. (The previous PlatformIO version normally did not create one.)
4. **Delete only the generated root `build` directory from the old firmware build**, if present. ESP-IDF will refuse to clean an existing PlatformIO build directory because it is **not an ESP-IDF/CMake build directory**. From PowerShell **in the MTG repository root**, run:

   ```powershell
   Remove-Item -Recurse -Force .\build
   ```

   This deletes **only old generated compilation output**, not source code or desktop deck profiles. If the folder is already gone, skip this command.
5. In VS Code, run **ESP-IDF: Set Espressif Device Target → esp32s3**. Close old terminals and open a **fresh ESP-IDF terminal**.
6. Run `build.bat` (or `.\build.bat`). If `sdkconfig` does not exist, the script selects **esp32s3**, loads `sdkconfig.defaults`, and generates a new configuration. **The target in the VS Code environment must also match.**

This is comparable to the first-build cleanup you already did for the GC8 gauge. After this, you only need `git pull` and `build.bat` for normal development.

## Fix: `esp32s3` target conflicts with `esp32` in the environment

The first ESP-IDF build can stop with:

```text
Target 'esp32s3' specified on command line is not consistent with target 'esp32' in the environment.
```

This means the **VS Code/ESP-IDF environment is targeting the wrong chip**. It does **not** mean the USB device wasn't detected: the build has not reached flashing yet.

1. In VS Code press **Ctrl+Shift+P** → **ESP-IDF: Set Espressif Device Target** → choose **esp32s3**. Check that the ESP-IDF status bar says `esp32s3`, not `esp32`.
2. **Close the old ESP-IDF terminal**, and open a fresh one using **ESP-IDF: Open ESP-IDF Terminal**.
3. Run `.\build.bat` again.

If the same mismatch persists, in the **new ESP-IDF PowerShell terminal**, inspect the target and set it for that terminal session before rebuilding:

```powershell
$env:IDF_TARGET
$env:IDF_TARGET = "esp32s3"
.\build.bat
```

This environment variable change is **temporary and only affects that terminal**. Use the VS Code device-target selector for the persistent project choice. Do not change your GC8 files or globally change the target.

**The device does not need to be connected for this step.** After the build succeeds, connect the MTG knob and select its COM port for flashing.

## Connect the correct processor before flashing

This Waveshare knob has **two processors**: **ESP32-S3R8** (our MTG firmware target) and **ESP32-U4WDH** (a separate ESP32). Waveshare routes its reversible USB-C connector to different download channels depending on insertion orientation.

1. Use a **data-capable USB-C cable**.
2. Find the COM port under Windows **Device Manager → Ports (COM & LPT)**.
3. In the ESP-IDF VS Code extension choose the MTG COM port and target **esp32s3**, **UART** flashing mode.
4. If you reach the wrong processor or flashing fails, disconnect USB, rotate the USB-C plug **180°**, reconnect, and confirm **ESP32-S3**. If required, use the **ESP32-S3 BOOT** button while connecting power to enter download mode.

**Never flash unless the connected chip is ESP32-S3.** Disconnect your GC8 gauge or other ESP32 boards while setting up the port to avoid accidentally selecting the wrong device. Flashing replaces the S3's existing program.

## On-device Commander dashboard (first playable milestone)

The new firmware replaces the old diagnostic-only screen with a **round
Always Track dashboard** in a portrait-left/list-right layout. The
native 360×360 fantasy frame is embedded in
\`main/ui_portrait_hud_360.lz4\`; your uploaded commander art is placed
on the left and the counter values remain editable text on the right.

The six visible counters are Life (starts at 40), Poison, Rad, Commander
Damage, Commander Casts / Next-Cast Tax, and Commander Deaths. Next-cast
commander tax is calculated as **2 × previous casts**, not manually stored.

- **Tap** the counter you want to change. Its number becomes gold.
- **Rotate the knob** clockwise/counterclockwise to increment/decrement it.
- **Tap the commander portrait (upper-left)** to open deck selection.
- **Rotate** to choose a different deck; **tap** to enter it.
- Each deck has independent **persistent values saved in NVS**. Synchronizing
  the deck library does **not** reset the game's current values.
- **Hold LIFE for 2 seconds**, then explicitly tap **RESET** to start a new game
  at 40 life, or **CANCEL** to keep the saved game.

Touch uses the board's CST816D on I2C (GPIO11/12); the two knob rotation
pulses use GPIO8 (clockwise) and GPIO7 (counterclockwise). They are not a
quadrature pair. Physical knob/touch behavior and the graphical appearance
still require first-on-device verification.

**Current limits:** This first dashboard exposes one aggregate commander
damage value (not per opposing commander); does not yet reset a game through
the UI; and does not include deck-specific or per-turn mechanics.

See [docs/device-ui-v1.md](docs/device-ui-v1.md) for the full UI specification.

## After flashing: synchronize from the desktop application

Firmware flashing and deck synchronization are separate operations.

1. Close the ESP-IDF **Monitor Device** terminal, which holds the COM port open.
2. Open **MTG Tracker Desktop → Device Sync**.
3. Click **Refresh** and select the ESP32-S3 COM port.
4. Click **Sync Deck Library**.
5. A successful transfer requires the device to acknowledge the checksum and saved profile count. The device stores deck data in flash and can be disconnected afterward.

**Transferred now:** deck and commander names, mana-color identity, selected counters, named custom trackers, and **the deck's uploaded commander image** (center-cropped to 360×360 RGB565). Photos are CRC-verified and saved to device flash. **Not transferred:** deck-list URLs, live life totals/counters, or firmware updates. Gameplay values are saved locally on the ESP32-S3.

The receiver uses the ESP32-S3 **native USB Serial/JTAG** driver, which matches the S3's COM port on this Waveshare. **It starts before LCD initialization**, and the SH8601 screen now renders on a separate lower-priority task: a failed panel should no longer block `MTG1 HELLO` or deck transfers. Successful flashing only confirms USB bootloader access; app-to-desktop communications and screen output still require hardware testing.

## Troubleshooting

| Symptom | Action |
| --- | --- |
| `ERROR: ESP-IDF environment is not active` | Open **ESP-IDF: Open ESP-IDF Terminal** in VS Code, not a normal shell. |
| `build` directory doesn't seem to be a CMake build directory | Run `Remove-Item -Recurse -Force .\build` **from the MTG repo root** once, then rebuild. This is stale PlatformIO output, not a device-detection error. |
| `Target 'esp32s3' ... not consistent with target 'esp32' in the environment` | Select **ESP-IDF: Set Espressif Device Target → esp32s3** and open a fresh ESP-IDF terminal. If necessary set `$env:IDF_TARGET = "esp32s3"` in that terminal before rebuilding. |
| Build shows stale files or old PlatformIO output | Delete the generated root `build` folder once and rebuild. |
| The wrong chip or COM port is selected | Disconnect other ESP32 boards; flip the knob's USB-C plug 180°; select **ESP32-S3**. |
| Flash/download mode cannot be entered | Hold the **ESP32-S3 BOOT** button while reconnecting USB as documented by Waveshare. |
| Screen is blank after flashing | **Not expected with the new status UI.** Confirm the new firmware compiled and was flashed to the S3, check Monitor Device for `mtg_display` errors, and confirm the ESP-IDF target is `esp32s3`. |
| Device Sync cannot open the COM port | Exit **Monitor Device**, any serial terminal, and anything else using that port. |
| Sync reports no reply or times out | Check that MTG firmware, not Waveshare factory software, was flashed to the **ESP32-S3**; confirm USB orientation and COM port. Hardware testing is still pending. |
| Want the factory interface back | Use Waveshare's factory firmware for **this exact knob** and its recovery instructions. |

### Storage compatibility warning

The original untested **Arduino/PlatformIO prototype used LittleFS**. This ESP-IDF conversion uses built-in **SPIFFS** in the storage partition. On first boot, a non-SPIFFS partition may be formatted, so **any deck data previously saved on the device may be lost**. Desktop deck profiles are stored separately and are not affected. Treat the first ESP-IDF flash as a migration; it is **not a guaranteed in-place upgrade**.

## Project structure

| Path | Purpose |
| --- | --- |
| `build.bat` | One-command build from an ESP-IDF terminal. |
| `CMakeLists.txt`, `main/CMakeLists.txt` | ESP-IDF application configuration. |
| `sdkconfig.defaults` | ESP32-S3, 16 MB flash, UART and partition defaults. |
| `partitions.csv` | NVS, OTA application slots and SPIFFS storage. |
| `main/mtg_receiver.cpp` | Native ESP-IDF USB Serial/JTAG receiver, JSON validation and flash persistence. |
| `main/mtg_display.cpp`, `.h` | Round 360×360 SH8601 QSPI display, PWM backlight, graphical dashboard rendering. |
| `main/mtg_game.cpp`, `.h` | Touch/knob input, deck selection and per-deck saved game-long counters. |
| `main/ui_portrait_hud_360.lz4` | Original generated dark-fantasy panel artwork, compressed and embedded into the firmware. |
| `main/panel_init_commands.h` | SH8601 panel power-up sequence adapted from an Apache-2.0 hardware reference; see `THIRD_PARTY_NOTICES.md`. |
| `main/idf_component.yml` | ESP-IDF-managed cJSON dependency. |
| `docs/sync-protocol-v1.md` | Desktop/device USB handshake and deck JSON format. |
| `.github/workflows/build.yml` | ESP-IDF v6.1 compilation in GitHub Actions. |

**What appears on the display:** The Always Track dashboard for the active deck, including the commander art if synced. The firmware temporarily shows `RECEIVING` with progress and returns to gameplay after a successful profile/art sync. Deck selection and all six always-visible counters are now implemented; later gameplay mechanics are outside the first milestone.

**USB routing:** On this dual-MCU Waveshare, the ESP32-S3 USB-C orientation exposes **native USB Serial/JTAG**, not UART0. The opposite orientation connects the secondary ESP32 through a USB-to-UART chip. Select the S3 port, and close ESP-IDF Monitor before using the desktop Sync page. If COM5 changes after reflashing or reconnecting, refresh the port list.

**Display hardware:** 360×360 round SH8601 panel over QSPI using GPIO 13–18 and 21, with GPIO47 PWM brightness. The firmware uses PSRAM and Espressif's managed `esp_lcd_sh8601` driver, not a web browser or an additional host toolchain. The physical LCD is working; the native-resolution HUD, artwork-transfer repair, and sampled encoder input need device verification.

The firmware uses the same **MTG1** deck-sync protocol as the desktop app. It validates each block, CRC-32, and JSON before replacing previously saved profiles. No Wi-Fi, NFC or additional external hardware is required for this stage.

**GC8 remains separate and untouched.** This repository's `build.bat`, firmware and flash settings apply only to your MTG knob.

## Layered ornate UI artwork

The HUD uses a professionally generated gold-and-emerald sprite pack in `assets/mtg_ornate_firmware_assets.zip` (13 independent RGBA layers). The firmware's build-time `tools/gen_ui_assets.py` validates and extracts exact-size sprites into `main/*.rgba` without resampling. No dragon art, counter values or sample text are baked into these assets; uploaded commander art and live counters remain separate. To change the skin, replace the ZIP with a matching asset pack. See `main/mtg_ui_geometry.h` for the fixed 360×360 safety bounds. The original code-generated line-art has been replaced by the image-generated artwork.


### Battery diagnostic (GPIO1)

The 1.8-inch knob's BATT_ADC is sampled every five seconds using calibrated
ESP32-S3 ADC1 readings. The 10k/10k divider input voltage is an estimate, not
confirmed cell voltage. The dashboard now estimates the percentage only in
the plausible single-cell voltage range (3.0–4.25 V), displays USB for readings
of 4.35–5.5 V, and otherwise displays --%. These are provisional thresholds
based on reported behavior of the same board, not a measured fuel gauge.
No charging percentage is inferred from the USB supply. The artwork and
plaque layout remain unchanged.

After flashing, close Monitor Device and desktop sync. Use the S3 native USB
COM port (replace COM5 with your actual port):

```powershell
.\tools\read-battery.ps1 -Port COM5
```

Collect a USB-connected baseline, unplug USB while keeping the device powered
on its battery, wait at least a minute, then reconnect and run the command
again. Repeat after normal battery use. The previous 30 minutes of samples
are kept in RAM across USB disconnects, not across a full power loss or reset.
The command prints and exports uptime, raw ADC, calibrated pin mV, and
estimated divider input mV. A negative value means unavailable. The diagnostic
also logs to UART0 with tag `mtg_battery`. Do not intentionally deep-discharge
the battery. If the input stays near 5V when disconnected, the measured rail
may be regulated and unsuitable for estimating state of charge.

The updated diagnostic requests a fixed snapshot and then retrieves individual
indexed samples with retries. Rebuild and flash the updated firmware before
running the updated script.

#### Battery display stabilization

The 32 ADC conversions are spread across about 620 ms, once every five
seconds. Raw calibrated samples are still retained for diagnosis. The
display waits for three valid battery samples after unplugging (roughly
10–16 seconds), then uses a rolling median of up to five readings. During
discharge the shown percentage cannot rise due to voltage recovery and
normally falls at most one point per 15 seconds with a two-point deadband.
A sustained estimate of 10% or less bypasses that rate limit. A USB-like
voltage must be confirmed on two successive samples during discharge;
three consecutive invalid measurements restore the unknown indication.
A new battery session after USB is estimated afresh. This is a stable
voltage estimate, not a calibrated fuel gauge: the 4.2 V full-charge
endpoint is unchanged pending actual measurements from the user's device.

### Custom counter icons and binary emblems
The desktop imports straight 24×24 RGBA8888 icon bytes via
`MTG1 CAPS ICON` and `MTG1 ICON <CRC32> 2304 <CRC32>` (existing
CHUNK/COMMIT acknowledgments). Files are content-addressed, verified and
stored before deck metadata references them by `iconRef`. Legacy ART
and library handshakes remain unchanged; old custom counters without
an icon retain their built-in generic symbol. A bounded PSRAM cache
supports the existing counter and editor sprite renderers.

Tap the left status plaque to open Active Effects. Custom emblems appear
first in the same scrollable list as the three original built-in effects.
Swipe vertically to reach the remaining rows, tap any row to toggle it,
and tap Done to return. No hidden secondary pages. The narrow plaque shows up to three active symbols; with more
than three, it shows two symbols and +N for the remaining active effects.
Custom emblems take priority in this compact display. All active states
are available in the panel. State is stored by stable emblem ID hash in a
separate NVS record, restored on resume and cleared on Start New Game.
Removing an emblem from a synced deck drops its saved active state.
No changes to approved menu/dashboard assets, counter geometry or
existing carousel/navigation animation. Icon files share the existing
SPIFFS storage budget and unused content-addressed files are retained.

### Maintenance audit
Removed the unreachable reset dialog and obsolete editor/standalone icon embeddings (original source artwork is retained). The game task exclusively owns live state and publishes directly through the display's snapshot lock. Deck IDs now retain all 128 protocol bytes. Shared CRC helpers keep streamed transfer, artwork, and save-key calculations identical. New library commits verify referenced icon bytes; existing libraries still open if an icon file is damaged. Failed NVS writes retain dirty state and retry on the normal save interval rather than every input tick. USB reads are batched without changing MTG1 acknowledgments.

### Incremental synchronization and commander damage
The desktop checks the actual size and CRC32 of stored commander art and
custom icons before transferring them. Unchanged files are reused; missing,
modified or damaged files are uploaded. Deck metadata still syncs normally.
Commander damage increments reduce life by the accepted damage change;
decrements restore the same amount, within the existing life bounds. Damage
at its limits does not affect life. Loading saved games, configuring starting
values and adding/removing opponents never apply damage again. Custom numeric
counters remain ordinary Edit Counters choices; custom binary emblems remain
ordinary Active Effects rows.

### Game session indicators
The dashboard's original gilded outer rim is tinted red while life is zero
or less, poison is at least ten, or any individual tracked commander has
at least 21 damage. Correcting the values restores the gold rim; this is
an indicator, not a game lock. The top timer displays elapsed active-game
hours/minutes and refreshes once per minute. It resets on Start New Game,
pauses outside the game, and resumes from the elapsed seconds stored with
normal game saves and menu/sync exits. No extra minute-by-minute flash
writes; abruptly powering off may lose elapsed time since the last save.
After three minutes without touch or dial activity, the existing PWM
backlight dims from duty 210 to 53 (approximately 25% of normal duty).
Input immediately restores brightness and keeps its normal gameplay
meaning. Background timer/battery updates do not reset inactivity. USB
sync screens use full brightness. No CPU deep sleep or display-off mode.
