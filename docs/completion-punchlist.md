# Pinball completion punch list

Check items off as they are completed or verified on the assembled machine. Some software features already work on the bench; their entries below track final integration and acceptance checks. This list covers mechanical work, electronics, software, and game design.

## 3D design/print

- [X] Design and 3D-print the spinner, including a bearing and a magnet or suitable metal target that triggers the Hall effect sensor as it passes. Balance and weight it so it does not remain parked over the sensor; verify one detection per pass.
- [ ] 3D-print the ramps, mount them, and check ball clearance, alignment, and reliable travel.
- [ ] 3D-print the connector for two-machine play and verify its fit and alignment between the machines.
- [X] Design and make the display backboard to hold the touch display and allow an interchangeable, hand-colored card to be inserted.
- [ ] Define the PY32 board mounting location and attachment points in the base; make and fit the required mount.
- [X] 3D-print **30 sensor board cases**, checking board fit, cable clearance, and sensor position.
- [X] 3D-print the rubber-band bumpers, find suitable rubber bands, and test their fit and rebound.
- [ ] 3D-print the custom ball catcher that drops into the output and verify reliable ball capture.
- [ ] Complete mechanical assembly and test ball paths for jams, unintended drains, and balls becoming trapped.
- [X] Add entry ramp sensor placement and print with PLA Tough+ Silver

## Wiring

- [X] Solder the Hall effect sensors to their boards and check the completed connections.
- [ ] Make the cable connecting the touch display board to the PY32 board; verify connector orientation and pin assignments before use.
- [X] Put labels on **all sensor cables**, matching the final global port assignments.
- [ ] Finish installing sensors, LEDs, cables, and connectors on the playfield; secure wiring and provide strain relief.
- [ ] Verify continuity, power connections, and signal connections throughout the assembled machine.
- [ ] Confirm the installed physical ports match the game hardware map, including shared logical mappings and unused ports.
- [ ] Create assembly instructions covering printed parts, bearings, magnets/targets, rubber bands, board mounting, cable labels, wiring, and final checks.

## General Software

- [ ] Verify START changes to DONE after one second on the installed screen. Check Shoot Again visibility, final bonus, match, high score and return to START, including DONE during a drain.
- [x] Add [ESP32 OTA uploads](esp32-build.md#esp32-over-the-air-updates) with a touchscreen code, inactive slot, image verification and boot confirmation.
- [x] Verify home Wi-Fi OTA from 1.0.8 to 1.0.9 on COM10, including saved Wi-Fi reconnection, /health, editor assets and game status.
- [ ] Check interrupted uploads, boot recovery, high scores and game storage. Direct Wi-Fi client access remains unverified.

- [ ] Verify Wi-Fi setup, remembered credentials, startup reconnection, and the ESP32-hosted editor on the installed display. Check ring/touch responsiveness while browsing and measure runtime free heap. See [Wi-Fi and editor hosting](wifi-editor.md).
- [ ] Update the remaining ESP32/PY32 set to application 1.6. The first set was reported updated by the user; saving and power-cycle testing its Hall calibration remains a separate check.
- [ ] **Current priority: cardstock game screen and saved Hall calibration.** Boot into the landscape `starwars_1_proof` game screen; align score, games and ball windows with the printed cutouts; add 2x Bonus and Shoot Again windows. Hold SETUP for three seconds to enter configuration, and use Exit to return. Save each node's six Hall baselines to flash with command 8; verify restart with a ball resting on a sensor. Implementation/build checks do not replace display, cardstock-fit and power-cycle acceptance checks. See [screen layout and calibration](game-screen.md).
- [ ] - [ ] Finish and tune Hall sensor baseline calibration, sensitivity, hysteresis, debounce, and rearming using actual balls and the spinner.
- [ ] Verify every required LED, sensor, and servo port type on the installed hardware. Calibrate servo travel and position feedback where used.
- [ ] Verify ring enumeration, sensor event reporting, packet forwarding, and idle keepalives with the complete machine connected.
- [ ] Verify recovery after power loss, a node restart, or a disconnected ring connection, including the expected idle LED behavior and return to normal operation.
- [ ] Verify ESP32-driven firmware updates on every installed PY32 node, version reporting, and recovery from an interrupted update.
- [ ] Prepare and verify versioned factory-programming images containing the correct resident bootloader and relocated application; document the correct programming address and distinguish these from application-only update images.
- [ ] Verify the implemented saved-game loader/runtime on hardware: upload from the editor, reboot restoration, mapped sensor arrivals, LEDs, scores, replay awards and bonus payouts. Update nodes to 1.7 and verify LED timing. Servo game bindings remain outside the current JSON format. See [game runtime](game-runtime.md).
- [ ] Provide the touchscreen game UI for score, credits, ball number, bonus, bonus multiplier, end-of-game match, and Start Game, with useful diagnostics.
- [ ] - [ ] Verify automatic startup address assignment, START/Shoot Again switching, and the two-second last-score/high-score display cycle on hardware; connect START and game-over hooks to the game engine.
- [ ] Run repeated complete games and extended operation tests to find missed inputs, false triggers, communication failures, and unexpected resets.
- [ ] Keep wiring notes, protocol commands, build instructions, programming instructions, and firmware version information current.
- [ ] Publish a known-good release with matching software, firmware binaries, game JSON, and setup instructions after final verification.

## Game design software

The visual editor and simulator are maintained in [PinballEditor](https://github.com/toebes/PinballEditor). The [game specification](https://github.com/toebes/PinballEditor/blob/main/docs/game-definition.md) describes the language and saved format. Explicit behavior calls use `.Run()`.

- [x] Add [`Show("Detected")`](game-runtime.md) for a 100 ms green sensor flash during active gameplay. Restore the previous appearance unless a later appearance change overrides it.
- [ ] Confirm where the ramp's 500 / 5000 / Special stage state should live, then remove the separate `RampSpecialWhenLit` and `Ramp5000WhenLit` indicators and update the handlers and documentation consistently.
- [ ] Verify the final Red Baron rules and hardware assignments against the assembled playfield, including the single fitted extra-ball lane and the available physical ports.
- [ ] Finish missing editor controls, language operations, and validation needed by the final game definition, including references, method arguments, and appearance mappings.
- [ ] Check that the simulator and ESP32 execution engine agree with the documented language and game behavior.
- [ ] Verify ordinary scoring, spinner scoring, and ramp stage progression and awards.
- [ ] Verify A/C/E completion, extra-ball collection, ShootAgain behavior, and per-ball reset of the relevant lights and ramp stage.
- [ ] Verify bonus limits, multipliers, timed payout, and immediate completion of the remaining bonus when another gameplay event arrives.
- [ ] Verify replay awards at **101,000**, **135,000**, and **163,000** points, including stepped score additions and prevention of unintended duplicate awards.
- [ ] Verify the end-of-game random match against the score's tens digit and the resulting free-game award.
- [ ] Verify Start Game initialization, game-over processing, and central `GameActive` input gating. Internal-only objects must not consume physical ports.
- [ ] Save and export the final game JSON and keep its Word and Markdown documentation consistent with it.

### Deferred features to track

These are not currently required for the first finished single-player version.

- [ ] Define and implement multiplayer enrollment, player state, ball-by-ball turn order, and extra-ball turn handling.
- [ ] Define and implement Tree-style tweening and animated appearances such as `Cycle`, including their saved JSON representation.
