# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Branch `bsp-and-storage` is the one to build. `main` is the older kick and SID snapshot.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume. The user confirmed all the 2026-12-06 features below on the hardware too, including the drum map, demo set and projects.

## Last session (2026-12-06)

- **Projects** (latest commit): PROJ SAVE / PROJ LOAD at the end of the menu (it scrolls now). One file, `proj_NN.bin` (8 slots), holds the current sound with master volume and drum map, all 16 sets and all 64 kits. Loading replaces the card's sets and kits with the project's.
- **DEMO set** in set slot 16, built in like the factory kits: SID lead on 1, 303 on 2, 808 drums on 3-15, drum map channel 10 onto 3. Works with a BeatStep Pro at its factory channels (1, 2, drums 10).
- **Sets now carry the drum map** (changed from the previous commit, where set loads skipped it): a song's drum layout belongs to the song. Master volume still stays out of sets.
- **Drum map** (`c72f9e9`): DRUM and PAD1 on the MASTER page spread the BeatStep Pro drum pads (notes 36-51) over channels. Also fixed K2/K3 and E3 on effect pages.
- **User manual** (`docs/manual.html`, published as a private artifact). Sources and scripts in `docs/manual-src/`.
- Earlier the same day, all tested on the hardware: CHORD level, set-load queue fix, delay SYNC, program change, kernel stack, timed MIDI, pan, autosave hold, meters, tests. On 2026-12-05: master volume and limiter.

## Test on the norns

Everything listed under the last session is confirmed working on the hardware. Items worth rechecking after future changes: project load time on the card, CPU with a full kit and dense patterns, and BeatStep Pro timing over a long song.

## Open issues and next steps

- Nothing from the improvement review is left. If anything above misbehaves on the hardware, each item is its own commit.
- The Octatrack menu names for program change send are from memory; check them on the unit.

## Build, run, test

```sh
cmake -S . -B build && cmake --build build && ./build/drumbox
scripts/setup-pi.sh   # once
scripts/build-pi.sh   # writes dist/sdcard/
ctest --test-dir build   # tests/core_tests.cpp
```

## Gotchas

- `docs/manual.html` is generated: edit `docs/manual-src/template.html` (or the diagrams in `build.py`), then `python3 docs/manual-src/build.py docs/manual-src docs/manual.html`. Screens come from `screens.cpp`, drawn by the firmware's own code: `docs/manual-src/render-screens.sh` rebuilds `screens.json`. Rerun it when the screen drawing or a shown parameter changes. When a control or parameter changes, update the manual too.

- Firmware from before save version 2 rejects version 2 files. Going back to an older image starts that image from defaults, and its saved sets don't show.
- Sets are recognised by their size: strip of 4, 5 or 6 bytes and 16 or 17 FX bytes. Append new bytes at the end of the strip or the FX block and add the old size to `decodeSet`/`decodeKit`. Never reuse a stored byte.
- CKernel lives on the stack. New large buffers go in static storage (`static` members, or file scope as in `fx.cpp` and `gPresets`).
- MIDI waits behind a program change until `Console::servicePrograms` posts `ProgramDone`. Call `servicePrograms` on every main-loop pass.
- The drive effect has a small DC offset by design and a DC blocker after it. For about a second after power-up the blocker settles in both channels. Tests that check for silence must run the synth for a couple of seconds first.
- Keep edits on the audio side (`Synth::post` / controller), like everything else.
