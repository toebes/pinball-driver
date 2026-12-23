# ESP32 coordinator build

The ESP32-8048S070C V1.4 coordinator uses the Arduino ESP32 core 2.0.17 and the panel, touch, and LVGL libraries from Guition's 7-inch sample package. The coordinator screen and ring code live in the project repository.

## ESP32 over-the-air updates

**One-time USB installation.** Back up the machine game in the editor first.
From the repository root with just the coordinator attached, run
`node tools/esp32.mjs upload` for the verified USB build. To rebuild from source
and flash instead, use `node tools/esp32.mjs flash --py32-build build/py32-hall-v1.7`.
Append the serial port (for example `COM8`) if multiple boards are connected.
Leave full-chip erase disabled. The initial USB upload must include the bootloader,
partition table, OTA selection data and application. Copying just the application
onto a machine with the old partition table cannot enable OTA.

The Arduino board profile still uses the 3 MiB `huge_app` build limit. The sketch's
[partitions.csv](../firmware/esp32/src/partitions.csv) overrides the partition table.
On this 16 MiB board the original app stays at 0x10000 and the alternate app starts
at 0x400000. NVS, OTA data, LittleFS (label `spiffs`) and coredump retain their
addresses and sizes. The Node wrapper checks the generated table, application
identifier, size and SHA-256 digest.

**Wi-Fi test from 1.0.8 to 1.0.9**

Use a receiver running 1.0.8 or newer. The original 1.0.0 receiver triggered
the core 0 watchdog during a real upload. The corrected receiver reads only
the remaining body bytes in each block and yields to the scheduler. Install
the corrected receiver via USB first if running an older build.

1. Confirm **ESP32 1.0.8 OTA** in SETUP, connect to Wi-Fi and return to SETUP.
   Finish any game or ring update and stop monitoring.
2. Tap **ESP32 1.0.8 OTA**. Open the displayed `http://<address>/update` on the
   same trusted network. Enter the eight-digit code within two minutes.
   Back cancels the code before an upload starts.
3. Choose `.local/esp32/pinball-esp32-ota-1.0.9.bin` and press **Upload firmware**.
   Use only a trusted ESP32 application. The code authorizes the upload over
   plain HTTP. The image checks detect corruption and wrong targets, and do
   not authenticate the firmware publisher. Keep this service off the internet.
4. Keep power connected through verification and reboot. Reload the page if needed.
   Check **ESP32 1.0.9 OTA** in SETUP and `/update/version` in the browser.
   Check Wi-Fi reconnect, high score, saved game, ring and display after reboot.

An interrupted transfer leaves the running slot selected. Reopen the OTA panel
for a fresh code. On the first boot the application waits five seconds in the
main loop before confirming the new image. A reset before confirmation allows
the rollback-enabled bootloader to return to the previous image. This check
does not verify the physical peripherals. Keep USB recovery available.

For subsequent builds update the identity version in `coordinator_ota.cpp`,
run `node tools/esp32.mjs build --py32-build build/py32-hall-v1.7` and select
`.local/esp32/build-manual/LvglWidgets.ino.bin`. Reinstalling a compatible
older version is allowed. Partition or bootloader changes still require USB.
Updating the ESP32 leaves the PY32 nodes running their existing firmware.

Host checks use `py tools/test-wifi-setup.py`, `py tools/test-coordinator-ota.py`
and `node --test tools/esp32.test.mjs`.

## npm commands

The firmware includes a compressed static Pinball Editor snapshot. See
[Wi-Fi setup and editor hosting](wifi-editor.md) for touchscreen setup, browser
access, and `npm run esp32:editor` to refresh the snapshot from a sibling editor
checkout before building. The normal firmware build uses the checked-in snapshot.

With the local Arduino CLI, ESP32 core, Guition demo, CMake, and Node.js installed, run these commands from the PinballDriver repository folder. No npm dependencies need to be installed.

```powershell
npm run esp32:flash
```

This builds the current coordinator sources and uploads to the single detected USB serial board. If several USB serial devices are connected, select the ESP32 port explicitly:

```powershell
npm run esp32:flash -- COM8
```

Other commands:

```powershell
npm run esp32:build
npm run esp32:upload -- COM8
npm run esp32:ports
npm run esp32:monitor -- COM8
```

`esp32:build` builds without uploading. `esp32:upload` uploads the last verified build and rejects changed source files or binaries. `esp32:monitor` opens the serial log at 115200 baud; close it with Ctrl+C before flashing. Upload speed defaults to 460800 baud. Automatic detection requires exactly one USB serial board and does not select the built-in COM1 port.

The npm build preserves the existing embedded PY32 update image. To deliberately embed another relocated application, use the Node wrapper directly:

```powershell
node tools/esp32.mjs flash --port COM8 --py32-build build/py32-hall-v1.5
```

For a preview that does not build, upload, or alter the drive mappings:

```powershell
node tools/esp32.mjs flash --port COM8 --dry-run
```

Additional options include `--baud 115200` and `--drive Y:`. Use `node tools/esp32.mjs --help` for command help. The wrapper chooses an unused temporary drive, calls the existing CMake/Arduino workflow, and records source and binary hashes in `.local/esp32/build-manual/pinball-build.json`. The application image is `.local/esp32/build-manual/LvglWidgets.ino.bin`.

In VS Code, use **Terminal > Run Build Task** (Ctrl+Shift+B) with the local **ESP32: Build** task. **Terminal > Run Task > ESP32: Build and flash** uploads as well. The ESP-IDF extension build command is a different workflow; this project uses Arduino CLI. Local task definitions live in the ignored `.vscode/tasks.json` file.

## Tool installation and manual build

1. Obtain `7.0inch_ESP32-8048S070.zip` from the [Guition model list](https://www.guition.com/model-selection). Extract it into a local folder. Set `$demoArduino` to its `1-Demo/Demo_Arduino` folder.
2. Install Arduino CLI and Espressif's Arduino core `esp32:esp32@2.0.17` using the [Espressif package index](https://espressif.github.io/arduino-esp32/package_esp32_index.json).
3. From the repository root, prepare the sketch and build it.

```powershell
$sketch = .\tools\prepare-esp32-demo.ps1 -DemoArduinoRoot $demoArduino
$board = 'esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=huge_app'
arduino-cli compile --fqbn $board --libraries "$demoArduino/Libraries" --build-path build/esp32 $sketch
```

If Windows reports that the command line is too long, use short paths for the Arduino data directory, demo archive, and build directory. The local development setup used a temporary drive letter for these paths.

Back up the development board's factory flash before the first upload. Then run `arduino-cli upload --fqbn $board -p COM4 --input-dir build/esp32 $sketch` with the board's actual serial port. Open a serial monitor at 115200 baud to see transmitted frames and Node_Config replies.

After resetting the PY32s, tap **Assign Addresses** once. Select a node and use the Port button to cycle through ports 1–6. Set LED sends the three RGB slider values. Start Monitoring streams Hall readings for that node and port until Stop Monitoring is tapped. The full ring was verified by receiving Node_Config replies from nodes 1 through 4.

Choose a type from the port type dropdown and tap **Set Port Type** to send it
to the selected node and port. The dropdown selects what to send. A node
enters its RGB idle cycle after a second without incoming ring frames.
For a servo, set the port type first, choose a signed position with the
Servo slider, and tap **Set Servo**. Position 0 sends the neutral pulse.

For ring updates, build the relocated `py32_app` target and supply its build
directory to `prepare-esp32-demo.ps1 -Py32Build`. The script embeds the binary
and reads its major/minor version from the CMake cache. Omitting `-Py32Build`
builds the coordinator without an update image. Assign all four addresses
before updating and tap the **Update** button showing the embedded version.
The coordinator checks all four versions first. If every node has the available version or a newer one, the screen reports **All nodes were already up to date**. Mixed current/older versions report that a per-node upgrade is needed; the multicast transfer starts only when all four nodes accept the image. A genuinely declined upgrade and a newer-version conflict have separate messages.

All four nodes must accept the version and validate the staged image before
the coordinator sends the install command. It reassigns all four addresses
and checks each firmware version after reboot.

For the initial V0.9 rollout, provision every V0.8 node using SWD or build the
coordinator from tag `0.8` with the V0.9 PY32 image for a one-node-at-a-time
unicast update. Subsequent upgrades can use multicast once all nodes support it.

For nodes on V0.9, use the V0.9 coordinator to assign addresses if needed.
Then keep the nodes powered while switching to the newer coordinator. It can
use the V0.9 multicast update protocol to install the new image. Once the
nodes reboot, it uses checked physical enumeration to assign their addresses.

## Address assignment compatibility

The current Assign Addresses button checks that exactly four nodes process enumeration command 7 before it assigns addresses. Older nodes can forward the frame without advancing its discovery counter; a returning frame alone does not confirm compatibility.

For example, `Ring TX: 05 0E 57 81 35 05` returning as `Ring RX: 05 0E 17 81 38 C9` shows a four-hop round trip with an unchanged counter. A compatible four-node check returns payload `85`, not `81`.

The coordinator's existing USB serial diagnostics accept `a` for legacy RAM-only address assignment and `1` through `4` to query each node's firmware version. Legacy assignment can restore access to older nodes until reset, but does not upgrade their firmware or make the new Assign Addresses button compatible. Nodes on 0.6/0.8 need the appropriate legacy update/provisioning path before using the modern multicast updater. Do not try to resolve this by repeatedly flashing the ESP32 alone.
