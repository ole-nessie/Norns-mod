# Handover

The full map of the instrument (hardware, threads, machines, MIDI, storage, rules for changes) is [docs/handover.md](docs/handover.md). This file is the short "where are we" note.

## Current state

- Work is on `main` (`bsp-and-storage` is behind it). Build from `main`.
- Desktop simulator and Pi kernel both build. `dist/sdcard/kernel8.img` holds the latest Pi build.
- The web editor and library are on the norns (2026-12-08): the page, API and library answer in about 15 ms over WiFi and an edit round-trips; the user has not tried the page by hand yet. The norns' address is now 192.168.0.90.
- Tested on the norns (2026-12-07): recording (TAKE and LOOP AUTO), WiFi, drumbox.local, the web player and firmware upload. The card is one FAT32 partition.
- Tested on the norns (2026-12-06): BeatStep Pro control, storage, clock forwarding and the master volume. The user confirmed all the 2026-12-06 features below on the hardware too, including the drum map, demo set and projects.

## Last session (2026-12-06, evening)

Two pieces of work, **neither tested on the norns yet**:

1. **DRUMS machine, mutes/solo, channel strip, idle controls** (commit fbe1340): see [docs/plan-drums-machine.md](docs/plan-drums-machine.md) sections 1, 3, 4.
2. **Recording, network, firmware update** (this commit):
   - Menu > RECORD: LOOP (one loop, cut on the clock; length AUTO-detected from the notes, or 1-32 bars) or TAKE (Start to Stop + 2 s). Master WAV, plus per-channel stems and an effects track when STEMS is ON. 24 or 16 bit. Files in `SD:/drumbox/rec/`.
   - REC also from the BeatStep Pro: hold SAVE (top pad 7) and press bottom pad 8.
   - Menu > NETWORK: OFF / WIFI / CABLE, applied at power-up. Page at http://drumbox.local: download, delete, upload a new `kernel8.img` (the norns asks K3 before installing; the old one is kept as `kernel8.old`).
   - Circle now builds with `NO_BUSY_WAIT` and a scheduler; the recorder writes from its own task.

## 2026-12-07: drumbox.local fix

On the norns, WiFi came up and the page opened at its address (http://192.168.0.91), but **drumbox.local did not resolve** on the Mac. The Pi answered plain mDNS queries, but Circle's responder dropped what macOS sends: the unicast-response bit in the question class, and several questions (A and AAAA, compressed names) in one message. `scripts/patches/circle-mdns.patch` rewrites `CmDNSDaemon::ParseQuery` to accept both; `setup-pi.sh` applies every `scripts/patches/circle-*.patch` once. Installed over WiFi with the page's firmware upload and **confirmed on the norns**: `drumbox.local` resolves from the Mac and the page opens. (The firmware update itself works too.) The page's version line still showed the 2026-12-06 build date, because only Circle changed and the file holding the date was not recompiled.

**2026-12-08, AAAA follow-up:** a lookup that also asks for IPv6 (curl, `getaddrinfo` without a family) waited 5 s for an AAAA answer that never came; browsers cache the name, so the page was fine. `scripts/patches/circle-mdns2-aaaa.patch` (applied after the first) answers AAAA questions too, with the A record plus an NSEC record saying the name has only an A record (RFC 6762 6.1). **Confirmed on the norns (2026-12-09):** `dns-sd -G v4v6 drumbox.local` gets the A record and an immediate No Such Record for AAAA; curl's lookup takes about 8 ms. Right after the norns restarted, the Mac failed to resolve the name at all for a while (also with the old firmware); it came back after `dns-sd -G v4 drumbox.local` asked again. If that recurs, look at how the Mac's cache treats a host that went away.

## 2026-12-07: recording fixes, and a firmware that would not start

The first try on the norns: LOOP AUTO never started, and a TAKE froze the norns (its time showed 0:00, 0:07, 0:21..., then no button reacted).
- **Freeze**: Circle waits for every SD card transfer in a busy loop (`CMMCHost::RequestSync`), and the writer wrote 2 MB at a time, so the main loop (buttons, screen, clock forwarding) got a turn only every few seconds. Now `RecordWriter::service()` writes about 32 KB (32 KB track buffers), returns true when more is waiting, and `RecordTask` then only yields. The desktop and the tests call it until it returns false.
- **AUTO**: the detector demanded that every note since Start repeats. Now a period fits when the last two periods (at least the last two bars) hold the same notes; when full it forgets the oldest half.
- **Firmwares that would not start (fixed):** the image plus its static data had grown past Circle's 2 MB `KERNEL_MAX_SIZE` (`_end` 0x281c70 > 0x280000; the web player's page text tipped it over), so the start-up stack overwrote it and the Pi hung at power-up. After K3 the OLED keeps the last picture, so it looked like the firmware screen froze. Circle is now configured with `--kernel-max-size 4` (setup-pi.sh; Circle and its addons are rebuilt when the flags change), and build-pi.sh fails if `_end` passes the limit.
- An SD patch (yield while Circle waits for a card transfer) was blamed first and dropped; it was probably innocent, but the 32 KB writer slices do the job without touching Circle.
- **Recovery** when a firmware does not start: card into the Mac, rename `kernel8.old` (the previous one) to `kernel8.img`.
- **Card space (done)**: the norns card's FAT `boot` partition was only 42 MB. With the user's OK the card was erased as one 15.6 GB FAT32 partition `DRUMBOX` (the norns Linux system is gone from it) and the drumbox files, sets, recordings and WiFi settings were copied back.
- **Confirmed on the norns (2026-12-07):** the 7d2dd6f build starts; TAKE recording stays responsive, LOOP AUTO finds the loop, and the web player works. The card's `kernel8.old` is the 45becbd build.

## 2026-12-07: player on the web page

Each file on the drumbox.local page has a play button. The player (sticky at the top) loads the whole WAV with `fetch`, decodes 16/24-bit PCM itself in JS (no reliance on the browser's WAV support), draws a min/max waveform on a canvas, and plays with Web Audio: click to seek, space to pause, a loop switch. All in `kPlayer` in `src/core/web_server.cpp`. Confirmed on the norns by the user. Downloads run at about 200 KB/s over WiFi, so a long take takes a while to load: a later improvement could stream or load a lower-resolution waveform first. 

## 2026-12-07: web editor and library (not yet on the norns)

The drumbox.local page has tabs: **Edit**, **Library**, Recordings, Firmware.
- **Edit**: channel bar, machine select, mute/solo, every parameter page, MIX strip, master effects; DRUMS shows a pad grid with the pad's engine and pages. Knob moves on the norns show up within 250 ms.
- **Library**: sets (16), kits (64, saved from or loaded onto a chosen channel; a single-drum kit onto a DRUMS channel goes to its selected pad), projects (8): load, save with a name, rename, clear; project download and upload.
- How: the web task never touches the synth. `WebBridge` (src/core/web_bridge.*) carries `WebOp`s in an SPSC queue to `Console::serviceWeb` (src/core/ui/web_ops.cpp, called from `tick`), which applies them like panel edits and publishes a `WebSnapshot` (seqlock) every 100 ms; its version moves only when something changed, and the library part is rebuilt only after a save/rename/clear. The page polls `/api/state?v=&lib=` every 250 ms and gets 204 when nothing changed. All page requests are serialized in one JS queue (the norns serves one connection at a time), and repeated moves of one slider are merged.
- Uploaded projects go to `proj_up.bin` first and are checked before they replace a slot.
- Tested on the desktop: every op through curl, the page in a browser (desktop and phone width), `testWebEditor` in core_tests. Kernel ends at 0x298BC0 (limit 0x480000).

## 2026-12-08: the norns screen on the page (on the norns 2026-12-09)

The Edit tab shows a copy of the OLED above the editor. Wherever the OLED is redrawn (kernel.cpp, desktop main.cpp) the canvas also goes to `WebBridge::showScreen`, which packs it to 4 KB (two pixels a byte) and bumps a version only when the picture changed. `GET /api/screen?v=N` gives 204 or the version (4 bytes LE) plus the 4 KB; the page fetches it after each state poll (250 ms) while Edit is open. The desktop now draws the canvas even with `--no-display`, so the page has a picture. Tested on the desktop (follows edits; `testWebEditor` covers the packing); Kernel ends at 0x29B050. On the norns (2026-12-09) `/api/screen` answers in about 17 ms with the OLED picture; the user has not looked at the page by hand yet.

## Test on the norns

First run `scripts/setup-pi.sh` (rebuilds Circle with WiFi), `scripts/build-pi.sh`, and copy **all** of `dist/sdcard/` (now with a `firmware/` folder and `wpa_supplicant.conf.example`).

The BeatStep Pro template needs the DRUMS-session entries first (MCC, channel 16): pads 40, 41, 42 and 48, 49, 50 as notes in **Gate** mode, encoders 7, 8, 13, 14, 15 as CCs, Relative #1. See [docs/beatstep-pro-setup.md](docs/beatstep-pro-setup.md).

1. Boots, plays as before; CPU on the master page about as before (the scheduler should cost nothing).
2. DRUMS: load DEMO, play the drum sequencer on channel 10; encoder 6 walks pads, encoder 5 changes a pad's engine, page 2 edits LEV/PAN/sends; CHOK 1 hats cut each other.
3. Mute/solo while playing; the strip shows them; a set load clears them. Encoders 7/8/13/14/15; COPY; hold SAVE; step sets with bottom pads 6/7.
4. RECORD, TAKE, STEMS OFF: record 30 s with the sequencer; check the file on a computer. Then STEMS ON with a busy set: watch for CARD TOO SLOW and clicks; note the card model.
5. RECORD, LOOP, AUTO with the DEMO pattern: LENGTH shows the bars after two loops; the file loops cleanly in a DAW.
6. Clock forwarding to the BeatStep Pro stays steady while a take with stems is written.
7. NETWORK: put `wpa_supplicant.conf` on the card, set WIFI, restart: NETWORK shows UP and an address; drumbox.local opens from a Mac; download a take; delete one; audio stays clean while downloading. Also try CABLE.
8. Web editor: the screen copy on the Edit tab follows the norns (menus, notices, the record page); move sliders on the Edit tab while a pattern plays (listen for clicks, check CPU); turn a norns knob and watch the page follow; save, rename, load a set and a kit from Library; download a project and upload it into another slot.
9. Firmware: upload this same `kernel8.img` from the page, K3: it restarts into it and `kernel8.old` is on the card.

## Open issues and next steps

- Everything above is untested on hardware. Unknowns: SD write speed with stems (SDHOST is PIO: about 40 µs of IRQ time per 512-byte block), WiFi driver load on the audio IRQ. Network: WiFi, drumbox.local and firmware upload work on the user's network.
- BeatStep Pro setup over USB SysEx (section 2 of the plan) is not built. Its SysEx facts are community reverse engineering: check them on the unit first.
- No per-pad mutes on DRUMS. The web page has no password (network is off by default): anyone on the network can edit and overwrite saves.
- Web editor follows by polling (250 ms). A persistent connection (WebSocket/SSE) would be smoother but needs the web server to keep more than one connection.
- The Octatrack menu names for program change send are from memory; check them on the unit.

## Build, run, test

```sh
cmake -S . -B build && cmake --build build && ./build/drumbox   # page on http://127.0.0.1:8080, 'r' = REC
scripts/setup-pi.sh   # once, and again after this session (Circle flags and WiFi libs changed)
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
- The Pi main loop must call `scheduler_.Yield()` every pass, or the recorder's writer and the network never run. Anything that waits on the card or USB from a task now yields (NO_BUSY_WAIT).
- Clock and transport reach `Synth::handle` (statuses 0xF0 and up go to the recorder before anything else). Don't let them reach the controller.
- Watch the line `Kernel ends at ..., limit ...` from build-pi.sh: statics count, not only code.
- The SD card transfer runs in Circle's SDHOST interrupt (PIO) while the caller spins: any card write stops every task until it is done. Keep card writes small and out of the main loop during a take.
- Circle is downloaded, not in git: our changes to it live in `scripts/patches/circle-*.patch` (made with `diff -u`, applied by `setup-pi.sh`). After editing Circle, regenerate the patch.
- `RecordControl` and `LoopDetector` are big: static storage only. `Synth` is about 28 KB on the kernel stack.
