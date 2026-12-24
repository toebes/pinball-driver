# Game screen and Hall calibration

The ESP32 boots into the **800 x 480 landscape game screen**, using the supplied
`starwars_1_proof.pdf` artwork. The generated grayscale LVGL image lives in flash;
it does not require an SD card or an image decoder dependency.

The physical mounting is fixed with the **USB connector on the right**. The
firmware permanently rotates the entire LVGL display by 180 degrees, including
game, configuration and Wi-Fi screens. LVGL also rotates touch coordinates.
Artwork and cutout coordinates below remain in logical 800 x 480 orientation;
there is no user orientation setting. Physical orientation/touch alignment must
be checked after installing this build.

The USB-right build succeeded (1,599,081 program bytes; 98,316 static RAM bytes).
Its local application image is
`.local/esp32/pinball-esp32-usb-right-20261218.bin`. Use
`npm run esp32:upload -- COM8` from the project folder to flash the verified
build with its matching ESP32 bootloader and partitions. PY32 1.7 is unchanged.

Hold **SETUP** in the lower-right corner continuously for **three seconds** to
open the existing configuration screen. Releasing early or moving off the button
cancels the hold. **Exit** returns to the game screen. Configuration widgets and
ring polling remain active across screen changes.

On every ESP32 startup, the coordinator waits one second for the nodes to boot,
then runs the same checked ring enumeration and address assignment as the
configuration button. The configuration status reports the result; the manual
Assign Addresses button remains available if the ring was disconnected at boot.

The upper-right window is a **START** button while no game is active. A tap
invokes the game-start handler. START is disabled for the first second of
active play, then changes to **DONE**. Shoot Again appears above DONE when lit.
DONE clears Shoot Again, runs BallDrain once and settles the bonus immediately.
If a payout is in progress, DONE finishes it without starting another drain.
It runs GameOver if the game is still active. Games without either handler
can still end. The game rules control the ball counter. At game over the button
returns to START. The display then shows the last
game's score for two seconds, the high score for two seconds, and repeats.
The bonus window is blank during the last-score phase and says **HIGH** during
the high-score phase. During gameplay it resumes showing the 2x indicator.

High scores are saved in the ESP32's Preferences storage at game end when a new
record is reached. Erasing ESP32 settings clears the record. Current game state
and the last game's score are not saved across restarts. If Preferences cannot
be opened, the high score remains available in RAM for that session.

The Setup header shows the running ESP32 firmware version. The Update button
shows the embedded PY32 version. Choose **Reset High Score** and confirm
**Reset** to clear the saved record on this board. The current score stays
unchanged and a game in progress can set a new record when it ends.

## Cardstock layout

Coordinates are pixels from the upper-left corner; dimensions include the full
display window. The source proof is 600 x 360 PDF points, scaled uniformly by
4/3 to 800 x 480. Its three existing yellow rectangles locate the score, games
and current-ball windows. The two additional indicator positions below are
proposed new cutouts; the supplied proof does not include them.

| Window | X | Y | Width | Height |
| --- | ---: | ---: | ---: | ---: |
| Score | 144 | 176 | 250 | 76 |
| Games / credits | 127 | 426 | 35 | 37 |
| Current ball | 244 | 427 | 35 | 37 |
| 2x Bonus | 320 | 266 | 74 | 38 |
| Shoot Again | 704 | 12 | 84 | 52 |
| SETUP touch area | 694 | 428 | 94 | 42 |

![Layout preview, with both award windows illuminated](images/game-screen-layout.png)

This is a layout preview, not a photograph or captured hardware screen. Leave
SETUP accessible through the cardstock. Scale the print to the **measured active
display area**, rather than printing the original PDF at its native page size.
Verify alignment on the physical display before cutting the final card.

The game view initially shows zero score, games and ball, with both indicators
off, with START available. `game_screen_set_values(score, games, ball,
bonusDoubler, shootAgain)` updates the displayed game values.
`game_screen_set_start_handler(handler)` registers the game-start callback;
`game_screen_set_active(false)` signals game over, records a new high score if
appropriate, and starts the two-second display cycle. START resets the display
score to zero and ball to one, preserving the displayed credits; credit handling
belongs to the game-start handler. The [saved-game runtime](game-runtime.md)
now supplies that handler, scores and GameActive transitions from uploaded JSON.
It keeps START disabled until the game and required playfield inputs are ready.
The setup screen's LED, sensor, servo and update controls
continue to operate.

## Save Hall Levels

1. On a node with no saved calibration, power up with **no balls or magnets near
   the sensors**. Let its initial eight samples per port establish the no-ball
   baseline. Check the monitored readings before saving.
2. Assign addresses and select the node in configuration.
3. On PY32 1.8, clear all six sensors on the selected node of balls before
   tapping **Save Hall Levels**. It averages 32 fresh readings per port.
   Wait for the node's success message before removing
   power. Repeat for each installed node.
4. Restart with a ball on a sensor and verify detection against its saved
   baseline. Do not save again while a ball is present.

Application **1.6** adds command **8**, a unicast request with one payload byte
`0`. Its reply contains status `1` (saved), `2` (not calibrated yet), or `3`
(flash write failed). The ESP32 reports missing replies after 1.5 seconds;
older applications do not implement this command.

The record stores six 12-bit ADC baselines and the current detection/release
levels (24 / 12 raw ADC counts in 1.8). There are no sensitivity sliders yet. Two alternating
128-byte flash pages at `0x08005200` and `0x08005280` hold versioned records with
a sequence number and CRC-32. A failed write leaves the preceding valid record
available. Firmware updates preserve these pages. Erasing the entire chip clears
calibration. Without a valid compatible record, startup calibration is used.
Changing the detection/release constants invalidates older calibration records.

After upgrading from 1.7, recalibrate each node with an empty playfield.
The old 32 / 16 records are incompatible. Two consecutive samples at least
24 counts below baseline indicate a ball. Two consecutive readings at or above
baseline minus 12 clear it. The monitor shows rounded 0–255 values.

## Build and checks

The implementation was built successfully with Arm GNU 15.3.1 and Arduino ESP32
core 2.0.17. The relocated PY32 1.6 image occupies **8,160 of 8,192 flash bytes**;
the game-screen-only ESP32 build used **808,965 bytes** of program storage and **70,824 bytes** of
static RAM. The subsequent [Wi-Fi/editor build](wifi-editor.md) has its own
current memory figures. Existing SDK/linker warnings remain. Both host suites and the three
ESP32 build-tool tests passed. The ESP32 game/Wi-Fi images were subsequently
flashed and the user reported the first PY32 set updated to 1.6. Cardstock fit,
Hall save/power-cycle tests and the other board set remain to be verified.

Generated local artifacts (ignored by Git):

- `build/py32-hall-v1.6/pinball-py32-v1.6.bin`: application-only ring update image.
- `.local/esp32/pinball-esp32-start-score-20261217.bin`: ESP32 application image,
  with PY32 1.6 embedded. For USB upload, use the build workflow so it also sends
  the matching ESP32 bootloader and partition binaries from `build-manual`.

```powershell
python tools/test-hall-settings.py
python tools/test-game-screen.py
node --test tools/esp32.test.mjs
node tools/esp32.mjs build --py32-build build/py32-hall-v1.6
```

The Hall host test compiles the actual persistence and sampling functions from
the application with simulated flash. It covers reboot with a ball present,
readiness, all six ports, interrupted writes, CRC fallback and sequence wrap.
It requires native GCC on Windows. The firmware must still be checked on the
display and nodes; host tests do not verify touch, ADC or flash hardware timing.
The screen host test uses the actual screen code with mock LVGL objects to check
startup, values, short/cancelled holds, a full three-second hold, Exit and timer
wrap. It requires native G++ and does not verify rendered fonts or touch input.

To regenerate the checked-in artwork with Pillow installed:

```powershell
python tools/generate-game-artwork.py firmware/esp32/assets/starwars_1_screen.png
```
