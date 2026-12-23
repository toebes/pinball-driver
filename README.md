# PinballDriver

Firmware project for four Puya PY32F002B nodes and an ESP32 coordinator in a pinball driver system. A shared ring protocol defines communication between the devices.

## Project status

The ESP32 boots into a cardstock-aligned game screen, assigns ring addresses automatically, and provides configuration for LEDs, Hall monitoring, servos, firmware updates and Wi-Fi. It serves the full Pinball Editor over the local network. The Wi-Fi connection and styled editor have been verified on a display. Saved game upload and standalone execution are now implemented and built, pending physical-machine verification. PY32 1.7 adds the all-port sensor reports required by gameplay; the previously installed first set is at 1.6.

See the [PY32 build](docs/py32-build.md), [ESP32 build](docs/esp32-build.md), and [ring protocol](shared/protocol/README.md).

Track remaining mechanical, wiring, software, and game-design work in the [completion punch list](docs/completion-punchlist.md).

The new [cardstock game screen and saved Hall calibration](docs/game-screen.md)
are ready for hardware verification. The ESP32 starts in the landscape Star Wars
game view; hold SETUP for three seconds to open configuration. PY32 application
1.6 adds persistent Hall calibration through command 8.

[Wi-Fi setup and the hosted editor](docs/wifi-editor.md) add saved network
selection, startup reconnection, and a local web server serving Pinball Studio.

[Game upload and execution](docs/game-runtime.md) connect **Machine → Send to
machine** to persistent game storage, startup initialization, sensors, LEDs and
the touchscreen. Install PY32 1.7 before testing playfield events.

No Puya or Espressif SDK files are included. Obtain and verify the official device support files and their redistribution terms before adding them. Do not substitute startup code, memory maps, or peripheral headers from a different chip.

## Layout

```text
firmware/
  py32/       PY32F002B node application source and headers
  esp32/      ESP32 coordinator application source and headers
shared/
  protocol/   Ring protocol specification and shared definitions
cmake/        CMake toolchain and build support
debug/        Verified OpenOCD and debugger configuration
docs/         Architecture, hardware, and bring-up notes
hardware/     Schematics, pin assignments, and board documentation
tools/        Project-specific development utilities
.vscode/      Shared VS Code extension recommendations
```

## Development environment

The Windows 11 / VS Code environment uses:

- Arm GNU Toolchain 15.3.1 (`arm-none-eabi`)
- CMake 3.30.1
- Ninja 1.12.1
- OpenOCD
- VS Code C/C++, CMake Tools, and Cortex-Debug extensions

See the [architecture notes](docs/architecture.md) for UART wiring and open decisions.

With the local ESP32 toolchain set up, use `npm run esp32:flash` to build and flash the connected display, or `npm run esp32:build` to build only. See [ESP32 npm commands](docs/esp32-build.md#npm-commands) for port selection and serial monitoring.
