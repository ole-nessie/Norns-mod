# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Branch `bsp-and-storage` is the one to build. `main` is the older kick and SID snapshot.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume work. The autosave hold, meters and pan from the same day are not tried on the hardware yet.

## Last session (2026-12-06)

**Pan per channel.** PAN is the sixth slot of each MIX page (BeatStep Pro encoder 10). Constant power, scaled so the centre sounds exactly as before; hard left or right is +3 dB on that side. The dry signal is panned; effect sends stay mono. It ramps over one block so turning it doesn't click. Stored as channel-strip byte 5 in kits and sets. Saves from before pan load centred (`decodeSet`/`decodeKit` accept the 5-byte strip).

Earlier the same day: autosave waits while the clock master's transport runs (5 minute safety net), so SD writes no longer stall clock forwarding; CPU and limiter meters on the MASTER page; one machine list in `src/core/machines.h`; `tests/core_tests.cpp` under ctest.

Earlier (2026-12-05): master volume (FX slot 15, 0.5 dB steps up to +18 dB) and a peak limiter. Tested on the norns 2026-12-06.

## Open issues and next steps

1. Try this build on the norns: pan on the MIX page, steady BeatStep Pro time over a long song, and CPU with a full kit (several channels on FM or FM4 is the heaviest case).
2. CHORD is about 10 dB under SID and the drums at default settings. You decided to leave it for now.
3. Remaining ideas from the review: a delay time that follows the clock, program change to load sets and kits from the Octatrack, and timestamped notes if you ever hear flams.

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
- The drive effect has a small DC offset by design (its fold is biased) and a DC blocker after it. For about a second after power-up the blocker settles, a slow sub-audible drift in both channels. Tests that check for silence must run the synth for a couple of seconds first.
- The channel strip's stored order (volume, delay, reverb, chorus, drive, pan) is the file order. Append new strip bytes at the end, and add a decode case for the old size.
- Keep FX and master edits on the audio side (`Synth::post` / controller), like everything else.
