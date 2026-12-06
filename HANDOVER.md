# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- `main` and `bsp-and-storage` hold the same code (merged 2026-12-06). Build from `main`.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume. The user confirmed all the 2026-12-06 features below on the hardware too, including the drum map, demo set and projects.

## Last session (2026-12-06)

- **FOLW** (latest): a fourth cell on the MASTER page, encoder 4. A drum-mapped pad hit shows that drum's channel. STOP (default) only while the clock is stopped, ON always, OFF never. A player preference like the master volume: sets don't change it. FX block is now 20 bytes; 19-byte sets still load.
- **Plan for what's next:** [docs/plan-drums-machine.md](docs/plan-drums-machine.md) covers mutes with a strip on the screen, jobs for the idle encoders and pads, the BeatStep Pro set up automatically over USB SysEx, and a DRUMS machine that holds a whole kit on one channel. It's a proposal; nothing in it is built.
- Earlier the same day, all confirmed on the hardware: projects, DEMO set (slot 16), sets carrying the drum map, the drum map itself, user manual, CHORD level, set-load queue fix, delay SYNC, program change, kernel stack, timed MIDI, pan, autosave hold, meters, tests. On 2026-12-05: master volume and limiter.
- `main` and `bsp-and-storage` were merged; work on `main`.

## Test on the norns

1. FOLW: load the DEMO set, stop the BeatStep Pro, hit drum pads: the screen follows each pad's channel. Start the sequencer: the screen stays put. Set FOLW ON: it follows while playing. An effect page stays open when pads are hit.
2. After a power cycle FOLW keeps its value; loading a set doesn't change it.

Everything before FOLW is confirmed working. Worth rechecking after bigger changes: project load time on the card, CPU with a full kit and dense patterns, and BeatStep Pro timing over a long song.

## Open issues and next steps

- Next work is in [docs/plan-drums-machine.md](docs/plan-drums-machine.md), in the order given there. The BeatStep Pro SysEx facts in it come from community reverse engineering, not Arturia: check them on the unit before writing settings to it.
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
- Sets are recognised by their size: strip of 4, 5 or 6 bytes and 16, 17, 19 or 20 FX bytes. Append new bytes at the end of the strip or the FX block and add the old size to `decodeSet`/`decodeKit`. Never reuse a stored byte.
- CKernel lives on the stack. New large buffers go in static storage (`static` members, or file scope as in `fx.cpp` and `gPresets`).
- MIDI waits behind a program change until `Console::servicePrograms` posts `ProgramDone`. Call `servicePrograms` on every main-loop pass.
- The drive effect has a small DC offset by design and a DC blocker after it. For about a second after power-up the blocker settles in both channels. Tests that check for silence must run the synth for a couple of seconds first.
- Keep edits on the audio side (`Synth::post` / controller), like everything else.
