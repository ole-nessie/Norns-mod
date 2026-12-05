# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Branch `bsp-and-storage` is the one to build. `main` is the older kick and SID snapshot.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- The BeatStep Pro control, storage, clock forwarding, and now the master volume have been built and checked offline. None of it has been tried on the norns itself yet.

## Last session (2026-12-05): master volume and limiter

Why: the whole device was quiet on an external sound card. The machines peak at roughly 0.1 to 0.4 of full scale at default settings, and there was no master gain.

- Master volume in FX slot 15 (`kFxMaster`), page `MASTER`. Steps of 0.5 dB: 0 off, 91 = 0 dB (default, sounds the same as before), 127 = +18 dB. The OLED shows dB.
- Stereo-linked peak limiter at the end of `MixFx::process` (ceiling 0.97, instant attack, 150 ms release), so turning up does not hard-clip.
- BeatStep Pro: encoder 16 (CC 16, ch 16) changes it from any view and opens the master page. Top pad 8 (note 43, G1 in Arturia) opens the page. Both need setting in MIDI Control Center; see [docs/beatstep-pro-setup.md](docs/beatstep-pro-setup.md).
- Save format version 2. Version 1 saves load with the master at 0 dB. A named set load leaves the master alone; the autosave restores it.

## Open issues and next steps

1. Try the image on the norns: master knob, limiter, autosave restoring the master.
2. CHORD is about 10 dB under SID and the drums at default settings (gain constant 0.28, divided by note count, VOL default 96). A fix was proposed, not done.
3. Optional: a gain-reduction readout on the master page, so you can see when the limiter is working.
4. The scratch checks in `build/` (gitignored) are stale: `controller_check.cpp` still expects pads to select channels and fails 6 checks, with or without this change. Move the checks into the repo and update them.

## Build, run, test

```sh
cmake -S . -B build && cmake --build build && ./build/drumbox
scripts/setup-pi.sh   # once
scripts/build-pi.sh   # writes dist/sdcard/
```

There is no test suite in git. `build/preset_check.cpp` passes; build it with `c++ -std=c++17 -Isrc/core build/preset_check.cpp build/libdrumbox_core.a`.

## Gotchas

- Firmware from before save version 2 rejects version 2 files. Going back to an older image starts that image from defaults, and its saved sets don't show.
- FX index 15 was unused before but saved as 0, which is why the version bump is needed. Don't reuse a stored byte without one.
- Keep FX and master edits on the audio side (`Synth::post` / controller), like everything else.
