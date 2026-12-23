# Uploading and running a game

The ESP32 now runs the saved game definition itself. The browser does not need
to remain open. Counters and in-progress play are RAM-only; the definition and
high score are persistent.

## First hardware test

1. Flash the new ESP32 build, then use configuration **Update 1.7** to update the
   four PY32 nodes. Application 1.7 adds the sensor reports needed by the game.
2. Verify LED colors after updating: the node LED transmitter now uses a counted
   24-bit loop to fit the event code in its existing application slot. Both high
   pulse instruction sequences are unchanged; physical timing remains to be
   checked. No bootloader or flash-slot addresses changed.
3. Connect and calibrate the sensors referenced by the game's hardware map.
   For a bench with just one sensor, import
   [the single-sensor test game](examples/single-sensor.game.json) in the editor.
   It uses global port 0 (node 1, physical Port 1), scores 100 per arrival,
   and ends after ten arrivals. Move the ball away between arrivals.
4. Open the editor from the ESP32's Wi-Fi address. Choose **Machine → Send to
   machine**. Apply any pending editor text edits before sending.
5. The machine validates, saves and initializes the definition. It configures
   ports and enables sensor streams. **WAIT** remains in the Start window until
   the ring, ports and required sensor streams are ready. The Machine menu's
   status explains an unavailable node, including the 1.7 requirement.
6. Press **START** on the touchscreen. The configured Start behavior runs.
   Arrival events execute the mapped rollover handlers, change LEDs and update
   score, credits, ball, 2x and Shoot Again. GameActive Off returns to START and
   the last-score/high-score cycle.
7. Power-cycle: the ESP32 reloads the definition, runs `on-PowerOn`, assigns
   addresses and configures the playfield automatically. It waits for START;
   it does not restore a game that was in progress.

**Machine → Open machine game** loads the saved JSON back into the editor after
the existing workspace replacement confirmation. Export JSON still downloads
a file to the browser normally. The machine refuses replacement during active
play; invalid uploads leave its previous definition intact.

The full Red Baron sample remains available in PinballEditor. Use hardware
bindings that match the attached sensors; unconnected analog inputs can float.

## Interpreter and hardware behavior

`game_program.cpp` is a platform-independent interpreter, tested against the
editor's actual Simulator using the same event sequences. It supports the
documented case-insensitive identifiers/methods, nested if/else, strings,
Random, Run, indicator On/Off/Show, counter Set/Add/LimitTo/Get/GetDigits, replay
configuration and stepped replay awards, and timed AddBonus payouts. An arrival
during payout awards the remainder before processing the new event. GameActive
gates rollover handlers centrally.

Limits are 32 KiB UTF-8 JSON, 96 logical objects, 96 handlers, 2048 syntax nodes,
16 levels of source/JSON nesting, and 10,000 execution steps per event/tick.
Numbers use the language's safe integer range. GameActive must be an indicator,
and the configured Start behavior must exist. Unknown methods/references and
unsupported appearances are rejected; the original saved JSON retains extra
fields. Static colors accept CSS names, #RGB, #RRGGBB and integer rgb(r,g,b).
During active play, a `sensorLed` rollover can call `ARollover.Show("Detected");`
to flash CSS Green (`#008000`) for 100 ms without changing its logical On/Off
state. Override the color with the binding's optional `modes.Detected` entry.
Repeat the call to restart the timer. The previous appearance returns at expiry
unless a later On, Off or other Show replaces it. Put the call last in the
rollover handler to flash over its updated appearance. Existing games opt in
by adding the call. Ring delivery can affect visible timing.

General animations and servo game bindings are not implemented in this format.

Ports 0-23 translate internally to node `port / 6 + 1`, local port `port % 6`.
Every installed port is configured: sensor/sensorLed bindings use LED+Hall,
other ports use LED output. Unmapped outputs are cleared. LED-only and shared
logical mappings work without allocating ports to internal objects. Each
physical sensor rearms independently after departure; the initial snapshot
establishes occupancy without inventing an arrival.

Node 1.7 scans every 5 ms while event streaming is enabled. It reports changes
and periodic snapshots with command 9. Required sensor streams older than 1.5 s
pause readiness; START is disabled. Manual address assignment is permitted
while play is paused for a lost stream, allowing configuration to recover
without discarding the RAM counters. Firmware updates are blocked during play.
Actual spinner pulse widths, LED timing and traffic under load need bench tests.

## Saved files and HTTP API

The existing `spiffs` partition is mounted as LittleFS. A completely erased
partition is initialized automatically. Nonempty unrecognized storage is
reported and **never automatically formatted**. Wi-Fi and high-score NVS
settings are separate and preserved.

Two application-owned files, `/pinball-game-0.bin` and `/pinball-game-1.bin`, hold
records with magic, sequence, length, body CRC-32 and header CRC-32. A validated
upload replaces only the inactive slot through a temporary file, then verifies
readback before activation. Startup tries the newest valid definition and falls
back to the other slot if the checksum or program is invalid. No game progress
is written to these files.

| Endpoint | Purpose |
| --- | --- |
| GET /api/game/status | Device/API identity, loaded game, readiness, active flag, messages and upload job status |
| POST /api/game | application/json upload; 202 returns requestId for asynchronous validation/save |
| GET /api/game | Original active saved JSON, or 404 if none is loaded |

The editor waits for a matching upload job to report `saved`, rather than treating
202 as proof of persistence. Errors, pending uploads and active-game conflicts
are shown in the menu. POST requires JSON and the same origin as the served
editor (or no Origin header for local API tools). The HTTP task exchanges
protected messages; rules, storage commits, UART and LVGL run on the main loop.

## Build and verification

Both builds succeeded. ESP32: **1,599,065 application bytes** (50% of 3 MiB),
**98,316 static RAM bytes** (30%). PY32 1.7 application: **6,880 / 8,192 bytes**.
The embedded PY32 bytes were compared against the final binary and matched.
Existing SDK warnings remain. Runtime free heap still requires measurement.

Generated artifacts (Git-ignored):

- `.local/esp32/pinball-esp32-game-runtime-20261218.bin` (ESP32 application only;
  use the npm upload command to include its matching bootloader/partition files).
- `build/py32-hall-v1.7/pinball-py32-v1.7.bin` (node application for ring updates).

```powershell
node tools/prepare-editor-assets.mjs
cmake -S . -B build/py32-hall-v1.7 -G Ninja '-DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake' '-DARM_GNU_BIN=C:/Tools/ArmGNU/bin' '-DPUYA_SDK_ROOT=C:/Tools/Puya/PY32F002B_Firmware' -DPINBALL_VERSION_MAJOR=1 -DPINBALL_VERSION_MINOR=7
cmake --build build/py32-hall-v1.7
node tools/esp32.mjs build --py32-build build/py32-hall-v1.7
```

Native tests require GCC/G++ on Windows and a sibling PinballEditor checkout.
The interpreter uses cJSON already supplied by ESP32 core 2.0.17. For host tests
only, place the matching upstream cJSON 1.7.17 source and header in
`.local/game-tests` (no SDK files are added to the repository):

```powershell
New-Item -ItemType Directory -Force .local/game-tests | Out-Null
Invoke-WebRequest https://raw.githubusercontent.com/DaveGamble/cJSON/v1.7.17/cJSON.c -OutFile .local/game-tests/cJSON.c
Invoke-WebRequest https://raw.githubusercontent.com/DaveGamble/cJSON/v1.7.17/cJSON.h -OutFile .local/game-tests/cJSON.h
./tools/test-game-program.ps1
python tools/test-game-runtime.py
python tools/test-node-sensor-events.py
```

The differential tests cover Red Baron startup, ACE, extra ball, game over,
timed/interrupted bonus and all replay thresholds. Integration tests cover
save/load, invalid program and write rollback, corruption fallback, initial
occupancy, independent rearming and lost streams. Browser preview verified the
Machine menu and the non-device-host message. These are host/preview checks,
not physical-machine acceptance. No hardware was flashed for this change.

## Per-ball entry guard and sensor rate limit

The Red Baron sample stores BallStartScore at game start and after the drain bonus finishes, including extra balls. EntryRampRollover clears ShootAgain only after the current ball has scored. Counter.Get() returns the complete current value with no arguments.

The ESP32 and simulator discard repeat arrivals on the same physical port less than 100 ms after its last accepted arrival. Different ports remain independent, and valid point awards are unchanged. Discarded arrivals do not finish a pending bonus payout or become delayed events. A fresh departure/rearrival is required. New games clear the cooldowns.

After installing the updated ESP32 firmware, send the updated Red Baron JSON from the editor to the machine. Existing browser drafts and saved machine definitions are preserved and must be updated explicitly. PY32 application 1.7 already supplies the required sensor reports; no node update is needed for this change.
