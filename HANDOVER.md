# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Branch `bsp-and-storage` is the one to build. `main` is the older kick and SID snapshot.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume work. The autosave hold and meters from the same day are not tried on the hardware yet.

## Last session (2026-12-06): timing, meters, tests

- **Autosave waits while the sequencer plays.** An SD write blocks the main loop, which also forwards MIDI clock to the BeatStep Pro. `MidiClockBridge::playing()` follows start/continue/stop from the clock master (and times out after 1 s of silence). `Console::tick(now, playing)` holds the save until stop, with a 5 minute safety net.
- **Meters on the MASTER page:** CPU (audio render time against its budget, measured in `DrumboxSound::GetChunk` and the desktop audio callback) and LIMIT (limiter gain reduction in dB). Both hold their peak for about a second.
- **One machine list:** `kMachineChoices` moved to `src/core/machines.h`; `Synth::stepMachine` and the console both use it.
- **Tests in the repo:** `tests/core_tests.cpp`, run by `ctest --test-dir build`. They replace the old scratch checks in `build/`, which were out of date.

Earlier (2026-12-05): master volume (FX slot 15, 0.5 dB steps up to +18 dB) and a peak limiter. Tested on the norns 2026-12-06.

## Open issues and next steps

1. Try this build on the norns: does the BeatStep Pro keep steady time over a long song now, and how high does CPU go with a full kit? Watch CPU while switching several channels to FM or FM4.
2. CHORD is about 10 dB under SID and the drums at default settings. You decided to leave it for now.
3. Remaining ideas from the review: pan per channel (the MIX page has free slots), a delay time that follows the clock, program change to load sets and kits from the Octatrack, and timestamped notes if you ever hear flams.

## Build, run, test

```sh
cmake -S . -B build && cmake --build build && ./build/drumbox
scripts/setup-pi.sh   # once
scripts/build-pi.sh   # writes dist/sdcard/
```

```sh
ctest --test-dir build   # tests/core_tests.cpp
```

## Gotchas

- Firmware from before save version 2 rejects version 2 files. Going back to an older image starts that image from defaults, and its saved sets don't show.
- FX index 15 was unused before but saved as 0, which is why the version bump is needed. Don't reuse a stored byte without one.
- Keep FX and master edits on the audio side (`Synth::post` / controller), like everything else.
