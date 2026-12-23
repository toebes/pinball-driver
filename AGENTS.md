# Project Instructions

- Development environment: Windows 11, Visual Studio Code, and PowerShell
- Build system: CMake 3.30 or newer and Ninja for PY32, Arduino CLI for ESP32
- Compiler: arm-none-eabi-gcc for PY32
- Programmer: ST-LINK/V2
- Target MCU: PY32F002B (PY32F002Bx5 SDK template), with an ESP32-S3 coordinator

## Rules

- Build firmware after every code change.
- Preserve existing hardware pin assignments.
- Increment firmware versions when requested.
- Generate versioned binary firmware files.
- Do not flash hardware without explicit permission.
- Do not push Git commits without permission.
- Report modified files and build results.

## Architecture and layout

Four PY32F002B nodes and an ESP32-8048S070C V1.4 touchscreen coordinator form a unidirectional UART ring. The coordinator assigns addresses, sends port commands, displays Hall readings, and can distribute a PY32 application image. The PY32 nodes handle six ports, each with an output and a Hall input.

| Path | Contents |
| --- | --- |
| firmware/py32/src/ | Bare-metal C11 application, Cortex-M0+ Thumb assembly for SK6812 timing, and shared PY32 flash support. Uses the external Puya SDK, CMSIS, LL peripherals, and HAL flash. |
| firmware/py32/bootloader/ | Resident C bootloader that activates a staged application and hands off via its vector table. |
| firmware/esp32/src/ring_ping.cpp | Arduino C++ coordinator screen and ring logic using Arduino ESP32 core 2.0.17 and the Guition demo's LVGL, panel, and touch libraries. |
| shared/protocol/ | C/C++-compatible wire definitions and inline helpers, plus the protocol reference. |
| CMakeLists.txt, cmake/ | PY32 targets, Arm GNU toolchain, and generation of the relocated linker scripts and application vector setup from the SDK template. |
| tools/ | PowerShell sketch preparation and a CMake script for the ESP32 short-path build workflow. |
| debug/ | Puya OpenOCD configuration for ST-LINK/V2. |
| docs/ | Architecture, wiring, builds, and historical bench procedures. |
| hardware/, firmware/*/include/ | Tracked placeholders. Current pin tables live in firmware and wiring notes. |
| .vscode/ | Shared extension recommendations. |
| build/, .local/ | Ignored build outputs, local vendor tools, and bench artifacts. |

Both SDKs are external. Use the official PY32F002B startup, memory map, and peripheral headers for the fitted MCU. Consult [PY32 build](docs/py32-build.md), [ESP32 build](docs/esp32-build.md), [wiring](docs/architecture.md), and [ring protocol](shared/protocol/README.md). Some notes describe earlier firmware. Follow the current source and build targets for current behavior.

## Build and development

From the repository root in PowerShell, with CMake and Ninja on PATH and the official Puya SDK and Arm toolchain installed at the paths shown (adjust for the machine):

~~~powershell
cmake -S . -B build/py32 -G Ninja '-DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake' '-DARM_GNU_BIN=C:/Tools/ArmGNU/bin' '-DPUYA_SDK_ROOT=C:/Tools/Puya/PY32F002B_Firmware'
cmake --build build/py32
ctest --test-dir build/py32 -N
~~~

- CMake builds py32_smoke (standalone, linked at flash base), py32_bootloader (resident), and py32_app (relocated and update-enabled). Each emits .elf, .hex, .bin, and .map in the build directory. Use the relocated py32_app.bin for ring updates. Programming the standalone image at flash base replaces the resident bootloader.
- Automatic Hall sampling defaults to ON. For the ring bench variant, configure a separate build directory with -DPINBALL_ENABLE_HALL_ADC=OFF. On-demand monitoring is still available.
- The relocated application version comes from the cached PINBALL_VERSION_MAJOR and PINBALL_VERSION_MINOR settings, currently defaulting to 0.10. Each component is a byte on the wire. For a requested version, pass both settings explicitly when configuring. CMake emits fixed filenames, so generate the versioned deliverable by copying py32_app.bin to a name that includes the configured version. Keep py32_app.bin and CMakeCache.txt available for ESP32 embedding.
- CTest currently lists zero registered tests. The checked-in repository has no standalone test or lint command. The PY32 build enables -Wall and -Wextra. See the build docs for hardware checks such as the PY32 heartbeat_count debugger symbol and the ESP32 USB serial ring log at 115200 baud.
- For SWD debugging, use debug/py32-stlink.cfg with Puya's SDK-bundled OpenOCD scripts. The verified setup uses 100 kHz without NRST. Load symbols from py32_app.elf for a relocated application.

Set the Guition demo path below to the local 1-Demo/Demo_Arduino directory and install Arduino CLI and core 2.0.17 as described in the ESP32 build guide:

~~~powershell
$demoArduino = 'C:/Tools/Guition/7.0inch_ESP32-8048S070/1-Demo/Demo_Arduino'
$sketch = .\tools\prepare-esp32-demo.ps1 -DemoArduinoRoot $demoArduino
$board = 'esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=huge_app'
arduino-cli compile --fqbn $board --libraries "$demoArduino/Libraries" --build-path build/esp32 $sketch
~~~

The preparation script edits the local vendor sketch in place, installs the LVGL config, and copies the tracked coordinator and protocol sources into the sketch. Pass -Py32Build build/py32 to embed the relocated image and cached version in py32_update_image.h. Omitting it builds without an update image. With the local CLI, Arduino data, and Guition package laid out under .local/esp32 as expected by the wrapper, run cmake -P tools/esp32.cmake for a short-path compile or cmake -DPY32_BUILD=build/py32 -P tools/esp32.cmake to embed the image. Supplying -DPORT enables upload and requires explicit permission to flash.

## State and implementation patterns

- PY32 uses a main loop and interrupts. SysTick maintains the millisecond clock, USART1 assembles frames into a fixed-size single-producer/single-consumer queue, and TIM14 schedules one servo pulse at a time. The main loop validates CRCs, dispatches and forwards frames, advances the idle cycle, and refreshes outputs and Hall readings. Preserve the queue publication barriers and interrupt ownership when changing this path.
- Node addresses start unassigned after reset. The node owns live port types, output settings, and monitor state. The relocated app persists port types and Hall calibration in separate dual-page journals. A port-type request with RING_PORT_UNDEFINED queries the current type. The node replies with its current value and applies a changed type in RAM after a successful save.
- The ESP32 keeps widget handles, selection, monitor history, UART parser state, and the Enumeration and UpdateStep state machines in the anonymous namespace in ring_ping.cpp. The vendor sketch calls led_control_screen_begin() during setup and led_control_screen_poll() in its loop alongside LVGL. LVGL callbacks send commands and polling handles replies and deadlines. The port type display accepts replies matching the selected node and port. Monitoring keeps its original target and locks the node and port selectors.
- Follow the existing procedural style. There are no project-defined base classes. Use file-local functions and state (static in C and the anonymous namespace in C++), fixed-width integers for wire and flash fields, fixed-size buffers, and named enum constants for protocol values. Match the existing four-space indentation, function braces on a separate line, and braces on the same line for control statements. Follow .gitattributes for tracked text line endings.

## Utilities to reuse

The ESP32 game interpreter is in `game_program.cpp`; `game_runtime.cpp` bridges
main-loop rules, ring inputs/outputs and the touchscreen. `game_storage.cpp`
keeps two checked LittleFS records. HTTP handlers exchange protected upload/status
messages; never call the interpreter, LVGL or UART from the web task. See
`docs/game-runtime.md` for the API, build profiles and host regression commands.

| Location | Existing code |
| --- | --- |
| shared/protocol/ring_frame.h | RING_* constants, ring_crc16(), ring_write_crc(), ring_build_*() helpers, and ring_advance_enumeration(). |
| shared/protocol/firmware_update.h | Update opcodes and sizes, firmware_crc32(), firmware_read_be32(), and firmware_write_be32(). |
| firmware/py32/src/update_flash.c and .h | Shared app/bootloader flash layout, update_erase_page(), update_write_page() with padding and readback verification, and update_vectors_valid(). In the app use write_update_page() when writing flash to coordinate with active servo pulses. |
| firmware/py32/src/main.c and sk6812.S | sample_hall_input() for ADC channel switching and sampling, port_is_servo() for mode checks, and show_led_color() for timing and interrupt coordination around sk6812_send_frame(). |
| firmware/esp32/src/ring_ping.cpp | send_ring_frame() for UART send gating and idle timing, log_ring_tx() for diagnostics, request_port_type() for type queries and writes, and make_button() for LVGL buttons. |
| tools/prepare-esp32-demo.ps1 and tools/esp32.cmake | Prepare the vendor sketch, embed optional firmware, and work around Windows command-line length limits. |

## Wire and flash compatibility

- Preserve the UART frame contract shared by both boards. UART is 115200 8N1. The first byte counts subsequent bytes (4-134), followed by source/destination nibbles, TTL/command nibbles, payload, and big-endian CRC-16/IBM-3740 over all preceding bytes. Keep command IDs, sizes, byte order, and port type values aligned with the shared headers. Ports are zero-based on the wire and one-based on the display. The coordinator sends RGB and the node converts to SK6812 GRB. Servo position is a signed byte.
- Forwarding decrements TTL and recomputes the CRC. Preserve idle-gap recovery for malformed input (RING_IDLE_GAP_MS is 20 ms). Address 0 is the coordinator, 14 is multicast, and 15 means unassigned. Current enumeration checks for a full four-hop lap before assigning physical addresses. The PY32 still handles legacy command 1 for unassigned nodes. Nodes lacking command 7 cannot pass the capability check.
- Ring updates embed the raw relocated application, require a strictly newer version, and stage contiguous 128-byte pages with a short final page allowed. DATA offsets and image CRC-32 fields are big-endian. The coordinator waits for the returned DATA frame before the next page, requires matching CRC and validation replies from all four nodes before commit, then uses checked physical enumeration and verifies versions after reboot. V0.8 uses the legacy unicast update flow. See the ESP32 guide for the V0.8 and V0.9 upgrade paths.
- The PY32 has 24 KiB flash and 3 KiB SRAM. Preserve the resident bootloader (4 KiB at 0x08000000), the application (8 KiB at 0x08001000), the staging slot (8 KiB at 0x08003000), update metadata (one 128-byte page at 0x08005000), and port settings (two 128-byte pages starting at 0x08005100). Keep linker addresses, vector relocation, and update constants consistent. The relocated application uses LTO to fit its slot.
- Keep the bootloader and application compatible with update_record_t (pending magic, size, image CRC, record CRC). The bootloader verifies the staged image and vectors, copies and verifies the image, and clears the pending record after successful activation. Keeping the record until then lets a reset during copying retry the installation.
- Preserve the 20-byte V1 port settings format (magic 0x50545331, sequence number, six type bytes, two reserved bytes, CRC-32). The app alternates pages and selects the newest valid record on boot, including across sequence wrap. Ring updates preserve both pages. A full chip erase clears them.
- Preserve Hall calibration pages at 0x08005200 and 0x08005280 and their 28-byte V1 record. Command 8 saves calibration; command 9 (application 1.7+) enables all-port presence/ready masks. It scans at 5 ms while streaming, reporting changes and 250 ms snapshots. Keep command 5 scaled monitoring compatible. The LED transmitter uses a counted 24-bit loop; preserve both high-pulse instruction sequences and verify actual LEDs after timing changes.

## Hardware and timing constraints

- The touchscreen is permanently mounted with its USB connector on the right. The preparation script sets LVGL software rotation to 180 degrees before display registration. LVGL rotates pointer coordinates too; do not also mirror the touch callback. Keep every game/configuration/Wi-Fi screen in this fixed orientation.
- Keep the PY32 ring on USART1 (PB4 TX, PB5 RX) and the ESP32 ring on UART1 (GPIO17 TX, GPIO18 RX). Keep I2S audio and the GPIO18 touch interrupt disabled on the coordinator. Preserve the leds and hall_inputs tables in the PY32 application.
- SK6812 timing assumes a 24 MHz core. LED output masks interrupts for the timed frame and defers while a servo pulse is high. The flash wrapper pauses servo scheduling and waits for a high pulse to finish before flash writes.
- On the PY32, disable the ADC before changing its channel and keep input voltage within its ADC range. After one second without valid traffic the node enters the idle color cycle and stops generating servo pulses. The coordinator sends periodic idle frames during normal inactivity.
