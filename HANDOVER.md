# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Branch `bsp-and-storage` is the one to build. `main` is the older kick and SID snapshot.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume. The user confirmed the 2026-12-06 features below on the hardware too.

## Last session (2026-12-06)

One commit each, so any of them can be reverted alone:

- **CHORD level** (`b3bb76d`): divides by the square root of the note count, gain 0.45, VOL default 100. A default triad went from about -28 to -18 dB RMS. Saved CHORD kits come out louder too.
- **Set loads no longer drop commands** (`d7afd13`): the synth command queue held 256; a set of big machines posts up to about 480. Now 1024. This was a real bug: a set with many SID/FM channels lost parameters on load.
- **Delay follows the clock** (`bfdc913`): SYNC, the fifth delay slot (encoder 9 on that page), picks 1/32 to 1/2 at the clock master's tempo; OFF keeps TIME in ms. The delay page header shows the tempo. Delay line is 2 s.
- **Program change** (`86ec17a`): on channel 16 loads set N+1; on channels 1-15 loads kit N+1 onto that channel, machine included. MIDI waits (at most 50 ms) until the new sound is in, so a pattern's first notes play the new sound. All sets and kits are cached in RAM at boot (`PresetCache`), so the switch and encoder 6 never read the card.
- **Kernel stack** (`bce5bce`): the machine pool and MIDI queues are static members now. CKernel on main()'s 128 KB stack went from about 92 KB to 48 KB.
- **Timed MIDI** (`09765af`): USB and DIN messages carry their arrival time; each plays one audio chunk later at its own sample. Fixed 2.7 ms latency instead of 0-2.7 ms jitter.

- **User manual** (`docs/manual.html`): one self-contained page with a drawing of the BeatStep Pro, the norns panel, screens rendered by the firmware's own drawing code, every machine's parameters, mix, sets, Octatrack and MIDI reference. Sources and how to rebuild are in `docs/manual-src/`.

Earlier the same day: pan per channel, autosave waits while playing, CPU and limiter meters on the MASTER page, one machine list, `tests/core_tests.cpp`. On 2026-12-05: master volume and limiter.

## Test on the norns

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

- `docs/manual.html` is generated: edit `docs/manual-src/template.html` (or the diagrams in `build.py`), then `python3 docs/manual-src/build.py docs/manual-src docs/manual.html`. Screens come from `screens.cpp` (compiled against `src/core`, writes `.raw` files) turned into `screens.json`; rerun it only when the screen drawing changes. When a control or parameter changes, update the manual too.

- Firmware from before save version 2 rejects version 2 files. Going back to an older image starts that image from defaults, and its saved sets don't show.
- Sets are recognised by their size: strip of 4, 5 or 6 bytes and 16 or 17 FX bytes. Append new bytes at the end of the strip or the FX block and add the old size to `decodeSet`/`decodeKit`. Never reuse a stored byte.
- CKernel lives on the stack. New large buffers go in static storage (`static` members, or file scope as in `fx.cpp` and `gPresets`).
- MIDI waits behind a program change until `Console::servicePrograms` posts `ProgramDone`. Call `servicePrograms` on every main-loop pass.
- The drive effect has a small DC offset by design and a DC blocker after it. For about a second after power-up the blocker settles in both channels. Tests that check for silence must run the synth for a couple of seconds first.
- Keep edits on the audio side (`Synth::post` / controller), like everything else.
