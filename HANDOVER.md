# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Work is on `main` (`bsp-and-storage` is behind it). Build from `main`.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume. The user confirmed all the 2026-12-06 features below on the hardware too, including the drum map, demo set and projects.

## Last session (2026-12-06, later)

Built sections 1, 3 and 4 of [docs/plan-drums-machine.md](docs/plan-drums-machine.md) (section 2, BeatStep Pro setup over SysEx, is not built). **Not yet tested on the hardware.**

- **DRUMS machine** (`src/core/drum_kit.*`): 16 pads on one channel, notes 36-51. Each pad is an 808, EFM DR or METAL drum with its own page 2 (LEV PAN VEL CHOK DLY REV CHO DRV). Encoder 6 selects the pad, encoder 5 its engine, a pad hit selects it when FOLW allows. The DEMO set now puts a DRUMS kit on channel 10 instead of the drum map. Sets and kits carry the pads in a trailer, so old files load unchanged; the file header's length is 32-bit now.
- **Mutes and solo**: hold top pad 5 (MUTE) or 6 (SOLO) and press number buttons. Not saved; a set load clears them.
- **Channel strip** at the bottom of every page: which channels hold a machine, which play right now, which are silent; a muted shown channel has its "CH n" reversed.
- **Idle controls**: encoders 7/8/13/14 vol, pan, delay, reverb of the shown channel; 15 tone. Top pad 7 held 1 s saves over the current set; bottom pad 5 + number button copies a channel; bottom pads 6/7 step sets.
- The separate drum machines and the drum map stay, for the Octatrack.
- Manual, setup doc and docs/handover.md updated.

## Test on the norns

The BeatStep Pro template needs new entries first (MCC, channel 16): pads 40, 41, 42 and 48, 49, 50 as notes in **Gate** mode, encoders 7, 8, 13, 14, 15 as CCs, Relative #1. See [docs/beatstep-pro-setup.md](docs/beatstep-pro-setup.md).

1. Load DEMO, play the drum sequencer on channel 10: all 16 pads sound. Encoder 6 walks pads, encoder 5 changes a pad's engine, page 2 edits LEV/PAN/sends; CHOK 1 hats cut each other.
2. Mute and solo during playback; the strip shows them; loading a set clears them.
3. Encoders 7/8/13/14/15 while playing; COPY a channel; hold SAVE, reload the set; step sets with bottom pads 6/7.
4. Save a set with DRUMS, power-cycle, load it; save and load a project. Watch CPU with two or three busy DRUMS channels (about 3% on the Mac).
5. Earlier FOLW checks: stopped, a drum-mapped hit shows its channel; ON follows while playing too.

## Open issues and next steps

- Next: section 2 of the plan, the BeatStep Pro set up over USB SysEx. Its SysEx facts are community reverse engineering, not Arturia: check them on the unit before writing settings to it.
- No per-pad mutes: the drum sequencer sends the same notes as live hits. Use LEV for now.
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
- DRUMS pad data goes to the audio side through `Synth::stagePads` + `LoadPads`, never as one `SetPad` per value (the queue would overflow).
- `SetData` is about 4.9 KB now; keep arrays of it off the kernel stack.
- Sets are recognised by their size: strip of 4, 5 or 6 bytes and 16, 17, 19 or 20 FX bytes, plus 273-byte DRUMS blocks. Append new bytes at the end of the strip or the FX block and add the old size to `decodeSet`/`decodeKit`. Never reuse a stored byte.
- CKernel lives on the stack. New large buffers go in static storage (`static` members, or file scope as in `fx.cpp` and `gPresets`).
- MIDI waits behind a program change until `Console::servicePrograms` posts `ProgramDone`. Call `servicePrograms` on every main-loop pass.
- The drive effect has a small DC offset by design and a DC blocker after it. For about a second after power-up the blocker settles in both channels. Tests that check for silence must run the synth for a couple of seconds first.
- Keep edits on the audio side (`Synth::post` / controller), like everything else.
