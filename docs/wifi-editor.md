# Wi-Fi setup and the hosted Pinball Editor

Hold SETUP for three seconds, then tap **Wi-Fi** on the configuration screen.

1. Tap **Scan** and select a nearby 2.4 GHz network from the dropdown.
2. Tap the password field to open the on-screen keyboard. Use its symbol page
   for punctuation, and **Show / Hide** to check the password if needed.
3. Tap **Connect**. The connection attempt takes up to 30 seconds. Settings are
   remembered only after a successful connection; a failed attempt preserves
   the previous saved network.
4. Open the **http://address/** shown on this page from a computer or phone on
   the same network. The ESP32 serves Pinball Studio, including its simulator,
   sample game, and Blockly media. Internet access is not required.
5. **Back** returns to configuration, where **Exit** returns to the game screen.

The ESP32 reconnects to its saved network on startup and retries every 30 seconds
when disconnected. **Forget** removes its saved Wi-Fi settings and stops those
retries. Game display, ring enumeration, keepalives, and other configuration
controls continue independently of whether Wi-Fi is available.

Scanning lists up to 20 distinct visible SSIDs. Hidden networks and enterprise
networks requiring a username/certificate are not supported by this setup UI.
Passwords may be 8-63 characters, a 64-digit hexadecimal key, or blank for an
open network. Credentials are stored as one Preferences/NVS record under the
`pinball-wifi` namespace, separately from high-score settings. They are never
included in web responses or printed to the serial log. This build uses ordinary
NVS storage, without configuring flash encryption.

## What the web server does

The server listens on port 80 on the connected Wi-Fi interface. Its only public
routes are the bundled editor files; other requests return 404, and methods
other than GET return 405. Files are served directly from flash with gzip,
correct content types, and ETag cache validation. Credentials are configured on
the touchscreen, not through the web server.

HTTP client handling runs in its own task on core 0. It does not call LVGL or run
inside ring polling, so a slow browser client does not put the touchscreen/ring
loop inside the HTTP library's blocking request waits. The web task reserves
an 8 KiB stack; actual runtime heap and ring timing still require hardware tests.

**The hosted editor currently imports/exports files through the browser, just
like the desktop-hosted editor.** Browser drafts stay in that browser. This
change does not add an ESP32 game-upload endpoint or the game execution engine.

## Updating the bundled editor

The checked-in `web_assets.cpp` is a compressed snapshot, so the normal firmware
build does not require Node dependencies or an editor checkout. To refresh it
after editing the sibling PinballEditor repository (with its existing npm
dependencies installed):

```powershell
npm run esp32:editor
node tools/esp32.mjs build --py32-build build/py32-hall-v1.6
```

For a different checkout location:

```powershell
node tools/prepare-editor-assets.mjs C:/Projects/PinballEditor
```

The preparation tool builds the editor, removes the Internet font import from
the firmware CSS (system fallback fonts are used), compresses every output file,
and writes `firmware/esp32/assets/editor-manifest.json` with per-file SHA-256
hashes and sizes. The current snapshot has 20 files totaling **217,106 compressed
bytes**. A 512 KiB compressed-asset limit prevents accidental oversized bundles;
the Arduino build also enforces the complete application partition limit.

PinballEditor's dev/build scripts now copy Blockly's installed media locally
and configure Blockly to use `/media/`. Its normal web build otherwise retains
the existing editor behavior.

## Checks and remaining hardware verification

The Arduino ESP32 core 2.0.17 build succeeded: **1,480,253 bytes** of application
storage (47% of the 3 MiB slot) and **97,908 bytes** of static RAM (29%). This
leaves 229,772 bytes of internal RAM before runtime allocations; Wi-Fi buffers,
task stacks and other heap allocations must still be measured on hardware.
The versioned application image is
`.local/esp32/pinball-esp32-wifi-editor-css-fix-20261217.bin`. The verified USB upload
workflow uses that build's application, bootloader and partition binaries:

```powershell
npm run esp32:upload -- COM8
```

Run this only when the intended display is connected and flashing is authorized.
PY32 firmware remains at 1.6; Wi-Fi and web hosting do not require a node update.

```powershell
python tools/test-wifi-setup.py
python tools/test-game-screen.py
node --test tools/esp32.test.mjs tools/editor-assets.test.mjs
```

The Wi-Fi host test compiles the actual callbacks and polling code with mock
radio, storage, LVGL and server objects. It checks scans/deduplication, settings
validation, save-after-connect, reconnect timing, bad-password fallback, Forget,
saved startup, storage failure and the real HTTP response callback. The asset
tests check gzip integrity, deterministic generation, entry-point dependencies,
local media and the checked-in bundle. Native G++ is required for host tests;
the asset integration test requires a built sibling editor checkout.

Before checking this feature off on the assembled machine:

- Connect using the touchscreen and verify the reported IP address.
- Load and use the editor from a separate browser with Internet access absent.
- Power-cycle and verify automatic reconnection and high-score preservation.
- Try a wrong password and Forget, then reconnect.
- Load the editor repeatedly while checking ring traffic, LEDs, sensors and touch
  responsiveness. Measure free heap while both Wi-Fi and the display are active.

The first display was flashed and the user reported a successful Wi-Fi connection.
A follow-up fixed CSS packaging: semicolons inside the online font URL must not
truncate removal of its import rule. Regression tests cover the actual URL and
require the bundled production CSS to start with its intact `:root` rule.
