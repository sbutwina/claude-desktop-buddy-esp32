- Run `tools/prep_character.py` on a character folder before flashing it with `tools/flash_character.py`.
- On a previously-flashed device, run `pio run -e <env> -t erase` before uploading.
- Leave `main.cpp` and `buddies/` unchanged when adding support for another board.
- Draw UI on the 184×224 canvas and keep panel-shape handling out of UI code.
- Keep bufo GIFs under their bufo.zone terms, not the repository's MIT license.

## Build
- Only env: `waveshare-esp32s3-touch-amoled-2-16`. Flash: `pio run -e waveshare-esp32s3-touch-amoled-2-16 -t upload`; monitor: `pio device monitor` (115200).
- Host UI tests (no device): `test/native/run.sh` runs `main.cpp` against fake hw and dumps PNGs to `test/native/out/`. Run it before flashing UI/button changes; add a scenario in `test/native/test_ui.cpp` for new controls. Still verify on-device for panel, touch, BLE and timing.
- No device-side test suite; verify by flashing and watching the device. `tools/test_serial.py` and `tools/test_xfer.py` exercise the serial and transfer paths.
- Debug tracers `-DBRIDGE_DEBUG`, `-DBTN_DEBUG`, `-DIMU_DEBUG` are commented out in `platformio.ini`; enable one at a time (heartbeat output buries the button trace).

## Gotchas
- `main.cpp.m5stick.bak` and `ble_bridge_nimble.cpp` are excluded by `build_src_filter`; edits there have no effect.
- `xfer.h` is also listed in `build_src_filter`, but that line is cosmetic — it is a header `#include`d from `src/data.h`, so it compiles into `main.cpp`'s translation unit and edits there DO take effect.
- Board code lives in `src/hw/` and `src/boards/board_*.h`; `pins.h` pulls in the board header.
- Panel is mounted rotated 180°. Three buttons (PWR / +/KEY / BOOT-); PWR is active-HIGH via an inverter.
- No OTA partition (`no_ota_8mb.csv`); LittleFS character cap is 1.8 MB; character GIFs are 96 px wide.
- `data/`, `docs/superpowers/` and `.superpowers/` are gitignored (design specs and plans are not in the repo).
- `REFERENCE.md` is the BLE protocol contract.

## Workflow
- Rotation: button hints, labels and icons must follow rotation (0° flips PWR/KEY menu direction vs 180°/270°). No 90° option; buttons would land on the bottom. Check every allowed rotation.
- Investigate hardware or behaviour bugs and report before editing. If two guesses fail, add instrumentation instead of a third guess.
- New traces go behind a commented-out `-D` flag in `platformio.ini`, rate-limited (about 1/s for sensors), documented in the README. Turn the flag off and reflash when done.
- After flashing, say what you will trigger and what to watch, with the test count and any delay. Number the checks so they can be answered "1 yes, 2 no".
- Update `README.md` and the Manual tab of `docs/panel.html` (`docs/manual.html` is only a redirect) with any control, menu or flag change. Check hardware claims against the Waveshare product page.
- Git: feature branches; open PRs against the fork `sbutwina/claude-desktop-buddy-esp32` (`origin`), never `upstream`. Commit, push, open a PR and merge only when asked.
- Delegation: Opus orchestrates and reviews; Sonnet subagents do the implementation. Brief each worker with the files and what done looks like, and review its diff before flashing. Flashing and device testing stay with the orchestrator.
