# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Branch `bsp-and-storage` is the one to build. `main` is the older kick and SID snapshot.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume. The user confirmed the 2026-12-06 features below on the hardware too, except the drum map, which is new.

## Last session (2026-12-06)

- **Drum map** (latest commit): the BeatStep Pro drum sequencer plays a whole kit. On the MASTER page, DRUM is the drum sequencer's channel (OFF by default) and PAD1 the channel pad 1 plays; notes 36-51 on DRUM play channels PAD1, PAD1+1, ... at note 60. Kept like master volume: autosaved, skipped by set loads. Also fixed in passing: on effect pages K2/K3 could not land on the delay's SYNC cell, and the norns E3 edited the wrong cell there (`fxSlotOf`, `Synth::focusedSlot`).
- **User manual** (`docs/manual.html`, published as a private artifact): BeatStep Pro and drum-pad drawings, norns panel, real screen images, all machines, mix, sets, BeatStep Pro drums, Octatrack, MIDI reference. Sources in `docs/manual-src/`.
- Earlier the same day, all tested on the hardware: CHORD level, set loads no longer drop commands (queue 1024), delay SYNC to the clock, program change for sets and kits, kernel stack (static pool and queues), timed MIDI, pan, autosave held while playing, CPU and limiter meters, `tests/core_tests.cpp`. On 2026-12-05: master volume and limiter.

## Test on the norns

Drum map (not yet on the hardware):

1. In MIDI Control Center put the drum sequencer on channel 11 (pads 36-51), sequencers 1 and 2 on 9 and 10.
2. MASTER page: DRUM CH11, PAD1 CH1. Each drum pad should play its own channel; channel 12 and up on pads 12-15.
3. PAD1 CH5: pad 1 plays channel 5. Load a set: DRUM and PAD1 stay. Power-cycle: they come back.
4. On the delay page, K3 now walks TIME FDBK DTNE DLEV SYNC and wraps to TIME; E3 turns the highlighted cell.

Earlier list, all confirmed working:

1. Program change: on the Octatrack, turn on program change send for pattern changes, channel 16. Save two sets, switch patterns, and listen to the first beat of the new pattern.
2. Kit by program change on one machine channel.
3. Delay SYNC with the Octatrack's clock: the header shows the BPM, and echoes stay on the beat when the tempo changes.
4. Timing: a fast hi-hat pattern should sound steadier; overall latency is 2.7 ms more than before.
5. CPU on the MASTER page with a full kit, several channels on FM or FM4, and dense patterns. A desktop benchmark of 15 busy channels took about 8% of the budget on a Mac; a Pi 3 is several times slower.
6. Pan, CHORD level, and BeatStep Pro timing over a long song.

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
