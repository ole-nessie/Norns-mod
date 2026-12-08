# Drumbox handover

This is the map of the repository: what the instrument is, how the code is split, and the rules a later change has to keep. Controller button assignments live in [beatstep-pro-setup.md](beatstep-pro-setup.md). [plan-bsp-and-storage.md](plan-bsp-and-storage.md) is the original build plan; the code has moved past it.

GitHub: https://github.com/ole-nessie/Norns-mod

`bsp-and-storage` is the branch to build. `main` (commit "Snapshot the working kick and SID synth") is the last known-good image from before the BeatStep Pro, the extra machines, and storage. Its card image, if you still have it, is `backups/kernel8-sid-kick.img`.

## What it is

Fifteen machines, one per MIDI channel. Channel 16 is the BeatStep Pro control surface and cannot hold a machine. The Pi renders audio on the norns shield codec. The Octatrack is the sequencer. The BeatStep Pro is the hands-on editor, and its own sequencers can play spare channels. The norns copies MIDI clock and transport from whichever device is sending them to the other USB MIDI devices, so the BeatStep Pro can follow the Octatrack with no cable between the two boxes.

The synth is a sound module. It follows notes and control-change messages. It does not run a sequencer from MIDI clock, but it measures the clock's tempo so the delay can follow it (SYNC on the delay page).

## Repository map

| Path | Role |
|---|---|
| `src/core/` | Engine, machines, MIDI, presets, screen model. No C++ standard library. |
| `src/pi/` | Circle kernel: USB, DIN in, codec, OLED, keys, SD card. |
| `src/desktop/` | macOS/Linux simulator: miniaudio, RtMidi, terminal OLED. |
| `src/pi/Makefile` | Bare-metal build. Objects are compiled next to the sources. |
| `CMakeLists.txt` | Desktop build. |
| `scripts/setup-pi.sh` | Downloads Circle Step51.1.1 (plus its hostap submodule), the Arm GNU toolchain 15.2.rel1, the Pi boot files and the WLAN chip firmware into `pi-deps/`, and builds Circle with `USE_USB_FIQ` and `NO_BUSY_WAIT`. |
| `scripts/build-pi.sh` | Builds `kernel8.img` and collects `dist/sdcard/`. |
| `third_party/glcdfont.h` | 5x7 font for the OLED. |
| `tests/core_tests.cpp`, `tests/record_tests.cpp` | Offline checks of the core, run by `ctest`. |
| `src/core/recorder.*` | WAV recording: ring, writer, loop detector, REC logic. |
| `src/core/web_server.*` | The drumbox.local page: HTTP, recordings (list, download, delete, player), firmware upload. |
| `src/core/web_api.cpp`, `src/core/web_page.*` | The page's editor and library: JSON API (`/api/meta`, `/api/state`, `/api/op`, `/api/proj/N`) and its script. |
| `src/core/web_bridge.*`, `src/core/ui/web_ops.cpp` | Edits from the page: a queue of ops into the console's loop, and a snapshot (and the OLED picture) back to the page. |
| `src/pi/net_service.*` | Pi network (WiFi or cable), mDNS, web task, recorder task, firmware swap. |
| `docs/beatstep-pro-setup.md` | Arturia MIDI Control Center template, and how the Octatrack sits next to it. |

`pi-deps/`, `build/`, and `dist/` are gitignored. Run `scripts/setup-pi.sh` on a fresh checkout before the Pi build.

## Build and run

Desktop, from the repo root:

```sh
cmake -S . -B build && cmake --build build
./build/drumbox
./build/drumbox --list
./build/drumbox --monitor
./build/drumbox --midi "BeatStep"
./build/drumbox --no-display
./build/drumbox --web 8080   # the drumbox.local page on 127.0.0.1 (default; 0 turns it off)
```

In the simulator `r` is the REC press (like SAVE + bottom pad 8), and takes go to `~/.drumbox/rec/`. An uploaded firmware lands in `~/.drumbox/card/kernel8.new` and is only reported.

Offline checks of the core (controller mapping, presets, master and limiter, clock state, autosave timing):

```sh
ctest --test-dir build      # or ./build/core_tests
```

They live in `tests/core_tests.cpp` and run in milliseconds. Add a check there when you change the mapping or the file format.

`--monitor` prints notes and controllers, plus start, stop, continue, and song position. Clock bytes are forwarded and not printed.

Pi:

```sh
scripts/setup-pi.sh    # once
scripts/build-pi.sh
```

Copy the contents of `dist/sdcard/` to a card erased as one FAT32 partition (MBR); the Pi boots from the first FAT partition. The norns card's 45 MB `boot` partition also works but leaves almost no room for recordings. `config.txt` forces 64-bit mode and `kernel8.img`. Files the synth writes (`SD:/drumbox/`) live on that same partition. A failed SD mount still boots; saves then fail and the screen says the card is missing.

Circle is configured with `USE_USB_FIQ` so USB can pre-empt the audio IRQ, and `NO_BUSY_WAIT` so a task waiting on the card or USB lets the other tasks run (see Recording). Leave both in place. `setup-pi.sh` reconfigures and rebuilds Circle when the flags change (it remembers them in `pi-deps/circle/.drumbox-flags`); after pulling this change, run it once. The audio path is a 128-frame DMA chunk, about 2.7 ms at 48 kHz.

MIDI timing: each USB and DIN message is stamped with the microsecond timer when it arrives (`MidiMessage::timeUs`), and `DrumboxSound::GetChunk` passes the time of the call to `Synth::process`. A message then plays exactly one chunk after it arrived, at its own sample: the timing between notes is kept, at the cost of one chunk (2.7 ms) of fixed latency, instead of every note snapping to the start of the next chunk (0-2.7 ms of jitter). `Synth::process` sorts the block's messages by frame and renders the voices in segments between them. Untimed messages (the panel, the desktop simulator) still play at the start of the block. The desktop simulator does not time its MIDI.

CKernel lives on main()'s 128 KB stack, and the audio IRQ runs on top of it. The machine pool and the MIDI queues are static members so the object stays small (about 48 KB). Put new large buffers in static storage too, as `src/core/fx.cpp` and `PresetCache` do.

## Hardware

Raspberry Pi 3 and the norns shield.

- Codec CS4270, I2C address `0x48`, reset on GPIO17 active low. Its 12.288 MHz crystal is the I2S master. The Pi I2S peripheral runs as a slave at 48 kHz. See `src/pi/cs4270.h`.
- OLED NHD-2.7-12864WDW3, SSD1322, SPI0 chip-select 0, D/C on GPIO5, reset on GPIO6. The frame is 128×64 with 16 grey levels. See `src/pi/ssd1322.h` and `src/core/ui/canvas.h`.
- Encoders: E1 GPIO 4/27, E2 GPIO 24/23, E3 GPIO 12/25. Keys, active low: K1 GPIO 22, K2 GPIO 26, K3 GPIO 13. See `src/pi/panel.h`.
- DIN MIDI in is the UART on GPIO15 at 31250 baud. There is no DIN MIDI out.
- USB is the host. Up to four class-compliant MIDI devices (`umidi1` … `umidi4`). The Octatrack arrives through a USB MIDI interface. The BeatStep Pro plugs in on its own cable.

Startup blinks the green LED if a stage fails. The blink count is the stage number in `CKernel::Stage`: system, display, I2C, USB, codec, audio.

## Threads and the core language

`src/core/` is compiled into the bare-metal kernel. It may use C headers, libm, and `__atomic` builtins. It must not use the C++ standard library, exceptions, or RTTI.

`Synth::process` runs in the audio IRQ on the Pi (and in the audio callback on the desktop). It is the only place that changes voices, parameters, the focused channel, and the mix. The main loop, the file loader, and the panel post `SynthCommand` values through `Synth::post`. Before audio starts, `Synth::perform` applies the same commands directly.

Each MIDI source has its own `MidiQueue` (`src/core/midi.h`). The queue is single-producer, single-consumer. The USB handler for one device is that queue's producer. The audio callback is the consumer. Do not push into a queue from two places.

The screen reads `VoiceView` atomics. It does not call `Voice::setParam`.

On the Pi there is a cooperative scheduler (`CScheduler`). The main loop is the main task and calls `Yield()` once a pass. Other tasks: `RecordTask` (drains the recording ring to the card), and with the network on, Circle's network tasks, the WPA supplicant, the mDNS responder and `WebTask` (port 80, one connection at a time). Tasks switch only where one waits or yields, so nothing in the main loop is interrupted by them; the audio IRQ is not affected either way. FatFs is built re-entrant, so the main loop's saves, the writer and the web task can use the card at once, each with its own files.

USB MIDI sends wait for the host controller to finish. The receive handler already is that completion, so a send from inside it never returns. Clock forwarding therefore queues the bytes and `CKernel::forwardSync` sends them from the main loop. Keep it that way.

## Machines

One `MachinePool` builds every machine for every channel before audio starts. A channel swap is a pointer change, not an allocation. Kinds and file codes are in `src/core/machines.h`.

| Screen name | File code | Kind | Pages | Notes |
|---|---|---|---|---|
| EFM DR | `EFMD` | `kMachineEfmDrum` | 1 | Pitched around MIDI note 60. Note-off is ignored. |
| SID | `SID` | `kMachineSid` | 3 (SYN, AMP, FILT) | Monophonic. Note length is the gate. |
| METAL | `METL` | `kMachineMetal` | 1 | Pitched around note 60. Note-off is ignored. |
| 808 | `A808` | `kMachine808` | 1 | Pitched around note 60. Note-off is ignored. |
| FM | `FM2` | `kMachineFm` | 2 (SYN, ENV) | Six voices. |
| FM4 | `FM4` | `kMachineFm4` | 2 (SYN, ENV) | Four operators, six voices. |
| 303 | `A303` | `kMachine303` | 1 | Monophonic. Overlapping notes slide when SLID is above zero. |
| CHORD | `CHRD` | `kMachineChord` | 1 | The note is the root. Four held chords. |
| DRUMS | `DRUM` | `kMachineDrums` | 2 (engine, PAD) | A whole kit: notes 36-51 are pads 1-16. See below. |
| EMPTY | | `kMachineNone` | | The channel is silent. |

`EFM BD` (`EFMBD`, `src/core/efm_kick.*`) is still in the pool. The machine menu and BeatStep Pro encoder 5 do not list it. They offer EFM DR, SID, METAL, 808, FM, FM4, 303, CHORD, DRUMS, then empty. The order is `kMachineChoices` in `src/core/machines.h`; encoder 5 skips DRUMS (on a DRUMS channel it changes the pad engine, so it could not walk back out).

### DRUMS

`DrumKitVoice` (`src/core/drum_kit.*`) owns sixteen pads, each with one of each drum engine (`AnalogDrum`, `EfmDrum`, `MetalVoice`; about 400 bytes a pad, 6.5 KB a channel, in the static pool for all 15 channels) and a `DrumPad`: engine 0-2, the engine's 8 values, and the pad page LEV PAN VEL CHOK DLY REV CHO DRV. The voice's 16 parameters are the *selected* pad's (page 1 engine, page 2 pad), so encoders, CCs, the norns and the view all edit the selected pad; `Synth::refreshDrumView` copies the selected pad into the view after a select, a pad load or an engine change. `name()` is the header label "P4 HAT".

The synth renders a DRUMS channel with `renderMix`, not `render`: each pad adds its dry signal with its own level and pan into the dry bus and its own sends into the send buses, multiplied by the channel strip (kit VOL, kit PAN; the strip's sends are added on top of each pad's). Choke: a hit sets the other pads of its group to fade to 0 over 5 ms (`chokeGain_`). VEL scales how much velocity counts. A fresh DRUMS channel gets `defaultDrumPads` (twelve 808 factory drums, four EFM, hats in choke group 1).

Pads travel to the audio side in one piece, not as 272 commands (the queue holds 1024): the console calls `Synth::stagePads` (a seqlock per channel: odd generation while writing) and posts `LoadPads`; the audio side copies when the generation is even and unchanged, else retries next block (`padsWanted_`). Single pad edits go as `SetPad` (a = channel + 16 × pad, b = parameter or `kPadEngineParam`). FOLW also selects the hit pad on a DRUMS channel. KIT LOAD on a DRUMS channel lists single 808/EFM/METAL kits as well and loads them onto the selected pad (`Console::applyPadKit`).

Parameters are pages of eight, matching an Elektron page (`kParamsPerPage` in `src/core/voice.h`). SID has 24 parameters, FM and FM4 have 16, and the others have 8. A later edit of an existing machine appends parameters. Reordering or inserting changes the meaning of saved kits.

On a fresh boot, before the autosave loads, channel 1 is EFM DR and channel 2 is SID. A valid autosave replaces that.

Velocity scales every machine. EFM BD ignores the note number. EFM DR, 808, and METAL add the note as semitones around 60, on top of their tune parameter. Drums finish the hit when the note ends. SID, FM, FM4, 303, and CHORD use note-off as the release. CC 120 and CC 123, on channel 16 or on any machine channel, release every held note. Delay, reverb, chorus, and drive tails keep going.

## MIDI

Channel messages on 1–15 go to that channel's machine. Channel 16 is parsed in `src/core/controller.cpp` and never reaches a voice.

Voice parameters start at CC 16 (`kFirstParamCc` in `src/core/synth.h`):

| Page | CC numbers |
|---|---|
| 1 | 16–23 |
| 2 | 24–31 |
| 3 | 32–39 |

The index is `CC - 16`. A CC outside that machine's parameter count is ignored. CC 16 on channel 16 is a different thing: encoder 16, master volume. The channel strip (delay, reverb, chorus, drive, volume, pan) and the master effects have no CC number. They move from the BeatStep Pro MIX page, the effect pads, or the norns encoders.

Pitch bend is ignored. The Octatrack's bank select must stay off: bank LSB is CC 32, which is the SID filter base.

### Program change

| Message | Loads |
|---|---|
| Program change on channel 16 | Set: program 0 is set 1 … program 15 is set 16 |
| Program change on channels 1–15 | Kit onto that channel: program 0 is kit 1 … program 63 is kit 64 |

A kit loaded this way brings its own machine, whatever the channel held (the KIT LOAD menu only lists kits for the machine already there). Its name shows in the header, as with encoder 6. A set loaded this way leaves the screen on the channel it was showing. An empty slot changes nothing. Programs past the last slot are ignored.

Timing: when a program change arrives, MIDI from every source waits until the console has posted the new sound to the synth (`Synth::requestSet` / `requestKit`, then `Console::servicePrograms` and `SynthOp::ProgramDone`), or until 50 ms pass. So the notes right behind the program change, such as the first step of the new pattern, play the new sound a few milliseconds late rather than the old sound on time. The main loop calls `servicePrograms` on every pass, and every set and kit is read into a `PresetCache` at boot (about 16 KB, static) and kept in step with saves, so nothing waits on the card. In the desktop simulator the main loop sleeps a frame between passes, so there the wait can reach 33 ms.

On the Octatrack, program change on a pattern change is set in the project's MIDI settings (program change send and its channel; set the channel to 16). Check the exact menu on your OS version.

A CC on a machine channel also focuses that channel and opens the page that holds the parameter. Notes do not change focus.

BeatStep Pro Control Mode, all of it on channel 16, Relative #1:

| Control | Message | Effect |
|---|---|---|
| Encoders 1–4 | CC 1–4 | Slots 1–4 of the OLED page |
| Encoder 5 | CC 5 | Machine on the focused channel |
| Encoder 6 | CC 6 | Kit on the focused channel; on DRUMS, the selected pad |
| Encoders 7, 8 | CC 7, 8 | Volume, pan of the shown channel |
| Encoders 9–12 | CC 9–12 | Slots 5–8 |
| Encoders 13, 14 | CC 13, 14 | Delay, reverb send of the shown channel |
| Encoder 15 | CC 15 | Tone of the shown machine (cutoff, decay, ...) |
| Encoder 16 | CC 16 | Master volume, from any view. Opens the master page. |
| Number buttons 1–15 | notes 52–66 | Focus that channel; with MUTE / SOLO / COPY held, mute, solo or copy the shown channel there |
| Number button 16 | note 67 | Panic |
| Top pads 1–4 | notes 36–39 | Master delay, reverb, chorus, drive |
| Top pads 5, 6 | notes 40, 41 | Hold: MUTE, SOLO |
| Top pad 7 | note 42 | Hold 1 s: save over the current set |
| Top pad 8 | note 43 | Master volume page |
| Bottom pads 1–3 | notes 44–46 | Machine pages |
| Bottom pad 4 | note 47 | MIX on every machine |
| Bottom pad 5 | note 48 | Hold: COPY |
| Bottom pads 6, 7 | notes 49, 50 | Previous, next set |
| Bottom pad 8 | note 51 | Audition the focused machine |

Relative #1 means 64 is no change, 65 is +1, 63 is −1. The constant is `kRelativeEncoding`. The full Arturia template, including the note names Arturia shows an octave away from the Octatrack, is in the setup doc.

The Octatrack has ten CC slots per MIDI track and does not read values back. Its stored value is sent on every trig and again when a p-lock ends, so it overwrites a BeatStep Pro edit of the same CC. Assign the ten CCs you want to lock. Leave the rest unassigned so the BeatStep Pro keeps them. Set the ten knobs to the values already on the OLED before pressing play.

A practical split, with the Octatrack on channels 1–8:

| Source | Channel | Role |
|---|---|---|
| Octatrack tracks 1–8 | 1–8 | The kit |
| BeatStep Pro sequencer 1 | 9 | 303, SID, or FM |
| BeatStep Pro sequencer 2 | 10 | Chord or FM4 |
| BeatStep Pro drums | 11 | One drum machine |
| Control Mode | 16 | Knobs and pads |

The BeatStep Pro drum sequencer is one channel and one note per pad. Note 60 is the center for EFM DR, 808, and METAL. The Octatrack shows that note as C4. Arturia shows it as C3.

### Clock

`src/core/midi_sync.h` decides which device is the clock master. The forwarded messages are clock (`F8`), start (`FA`), continue (`FB`), stop (`FC`), and song position (`F2`). Active sensing is dropped.

The bridge also measures the master's tempo: each clock tick carries its arrival time in microseconds (stamped in the USB handler, or at the DIN poll), and `MidiClockBridge::tempoTenths()` averages the last 24 intervals. It needs six ticks to start, follows a change within a beat, and drops to 0 after half a second without ticks. The main loop hands it to `Synth::setTempoTenths`.

The delay page has a fifth slot, SYNC (`kFxDelaySync`, FX index 16; BeatStep Pro encoder 9 on that page). OFF uses TIME in milliseconds. The other values are note lengths: 1/32, 16T, 1/16, 8T, 16D, 1/8, 4T, 8D, 1/4, 2T, 4D, 1/2. While a tempo is coming in, the delay page header shows it, for example `120.5BPM`, and a synced delay follows it; with no clock the delay falls back to TIME. The delay line is two seconds long, enough for a half note down to 60 BPM. Longer settings stop at two seconds. A tempo change glides the delay time, so echoes bend in pitch for a moment, as on a tape delay.

The first device to send one of those becomes the master. Another device is ignored until the master has been silent for 500 ms, so a BeatStep Pro that echoes clock cannot take over while the Octatrack is playing. On the Pi the USB handler only enqueues the bytes; the main loop calls `SendPlainMIDI` on cable 0 of every other USB device. DIN input is forwarded the same way. On the desktop, RtMidi outputs that match the open inputs get the same bytes, plus a virtual port named `drumbox`.

Set the Octatrack clock send and transport send on, and set the BeatStep Pro sync source to USB. Press play on the Octatrack. The BeatStep Pro sequencers keep running in Control Mode.

### Pan

Each channel strip has PAN, the sixth slot of the MIX page (BeatStep Pro encoder 10, the second bottom encoder). It shows C in the centre, then L1-L64 or R1-R63. The law is constant power, scaled so the centre is unity on both sides, which is the level from before pan existed; hard left or right is +3 dB on that side. A pan change ramps over one audio block (up to 5 ms) so it does not click. Pan moves the dry signal only. The delay, reverb, chorus and drive sends stay mono into their effects.

Pan is stored with the channel, in kits and sets, as stored byte 5 (`kMixPan`).

### Output level and master volume

The machines leave a lot of headroom: alone, at their defaults, they peak between about 0.1 (CHORD, 303, FM4) and 0.4 (EFM DR, SID) of full scale. The master volume (`kFxMaster`, FX index 15, page `MASTER`) is the make-up gain. It moves in 0.5 dB steps: 0 is off, 91 (`kMasterUnity`) is 0 dB and the default, and 127 is +18 dB. The OLED shows the value in dB.

The master page has two more cells, the drum map: DRUM (`kFxDrumIn`, FX index 17; 0 is off, 1-15 a channel) and PAD1 (`kFxDrumStart`, index 18; 0-based channel). Notes 36-51 on the DRUM channel play channel PAD1 + (note - 36) at note 60, in `Synth::handle`; other notes on that channel are dropped, and CCs and program changes on it act on that channel as usual. `fxMax` clamps both to the channel range. Sets carry them, since which channels hold drums belongs to the song; only the master volume is skipped by set loads (`Console::applySet`). Sets with 17 or 16 FX bytes still load, drum map off. BeatStep Pro encoders 2 and 3 edit them on the master page. FOLW (`kFxDrumFollow`, index 19, encoder 4) makes a mapped pad's note-on focus its channel in `Synth::handle`: OFF, STOP (only while `Synth::setPlaying(false)`, fed from the clock bridge each main-loop pass), ON. It skips empty channels and open effect pages. Like the master volume it is a player preference: `applySet` skips it unless `withMaster`, so projects and the autosave bring it back. Sets with 19 FX bytes load with FOLW at STOP.

The master page also shows two meters on its lower row: CPU, the audio render time as a percentage of the time each callback covers (100% means dropouts), and LIMIT, the limiter's gain reduction. Both hold their peak and fall back over about a second.

After the master gain, a stereo-linked peak limiter in `MixFx::process` holds the output at 0.97 of full scale (instant attack, 150 ms release). At 0 dB it does nothing until the mix would have clipped, so the old sound is unchanged. Pushed hard, it pumps; back the master off if a mix starts breathing.

The master volume is saved in the autosave. A named set stores it, but loading a set leaves the current master volume alone.

## Panel and the simulator keyboard

On the play screen:

| Control | Action |
|---|---|
| K1 | Open the menu. Press again to leave. |
| K2 / K3 | Previous / next parameter slot |
| E1 | Focused channel |
| E2 | Page |
| E3 | Value of the highlighted slot |

The menu is SET SAVE, SET LOAD, KIT SAVE, KIT LOAD, MACHINE, FX. E2 moves the highlight. K3 confirms. K2 goes back. FX jumps to the master delay page; E2 then walks DLY, REV, CHO, DRV, MASTER. Save screens use E1 for the slot, E2 for the name cursor, and E3 for the character.

Simulator keys, same events:

| Key | Control |
|---|---|
| m, 9, 0 | K1, K2, K3 |
| `[` `]` | E1 |
| `;` `'` | E2 |
| `,` `.` | E3 |
| q | Quit |

The extra piano keys in `KeyboardController` (`src/desktop/main.cpp`) inject notes and CCs on the focused channel so the engine can be tried with no hardware. Space plays note 36. `a`–`k` play a keyboard from note 48. `1`–`8` pick a slot, `-` and `=` change it, `p` changes page, `c` swaps between the first two channels.

### Mutes, holds and the other BeatStep Pro controls

`Synth` keeps `muteMask_` and `soloMask_` (bit per channel). `audible()` is false when muted, or when any solo is on and this channel isn't soloed. A silent channel is still rendered and discarded, so it comes back mid-note and its effect tails ring out. Mutes are not saved; `Console::applySet` posts `ClearMutes`.

Top pads 5-7 (notes 40-42) and bottom pad 5 (48) set hold bits (`setHold`, released by note-off). Number buttons check MUTE, then SOLO, then COPY before focusing. COPY is `Synth::copyChannel` on the audio side (machine, values or all pads, strip). SAVE is timed by the console (`serviceSaveHold`, 1 s) and saves over `setSlot_`, the set loaded or saved last. Bottom pads 6/7 (49, 50) add to `setStep_`; `Console::servicePrograms` takes it and loads the next set that `recallSet` finds (the DEMO counts). Notices raised from the play screen return to it (`back_`).

Encoders 7, 8, 13, 14 (`nudgeStrip`) edit the shown channel's volume, pan, delay and reverb send and show its MIX page; encoder 15 (`nudgeTone`) edits a per-machine tone parameter (table in `Synth::nudgeTone`) and shows its page.

The screen draws a strip of 15 cells at the bottom of every parameter page (`drawStrip`): filled has a machine, outline is silent, bright for 80 ms after a hit; a muted channel's number is in reverse video.

## Storage

`Storage` (`src/core/storage.h`) is a file name in and out. `SdStorage` puts files in `SD:/drumbox/`. `FileStorage` puts them in `~/.drumbox/`.

| File | Contents |
|---|---|
| `state_a.bin`, `state_b.bin` | Autosave of all 15 channels and the master effects. The newer file whose CRC matches is loaded at boot. |
| `set_01.bin` … `set_16.bin` | Named sets. Also loaded by program change on channel 16. |
| `kit_01.bin` … `kit_64.bin` | One channel: machine, parameters, and the channel strip. Also loaded by program change on that channel. |
| `proj_01.bin` … `proj_08.bin` | A project: name, the state (with master volume and drum map), all 16 sets and all 64 kits, each stored as its own set or kit file image behind a 16-bit length (0 = empty slot). About 19 KB without DRUMS; `kProjectBytes` is 128 KB. Kind 3. |

A project load writes every set and kit slot that differs from the cache onto the card, and empties the slots the project has empty with a zero-length file (it reads as empty). Then it applies the state including the master volume. `gProject` and `gProjectFile` in `console.cpp` are static: together about 230 KB, far too big for the kernel stack. `SetData` is about 4.9 KB since `KitData` carries 16 `DrumPad`s; a few on a console function's stack are fine, but don't add arrays of them there. File names stay 8.3 (`proj_01`) for the presets. Circle's FatFs has long names on (`FF_USE_LFN 3`), which the recordings use.

Autosave waits until values have been still for 3 seconds, and writes at least every 30 seconds while they keep moving, so an Octatrack p-lock stream does not thrash the card. While the clock master's transport is running (start or continue, until stop, or until it has been silent for a second), autosave waits: an SD write stalls the main loop, and the main loop forwards the clock. It writes on stop, or every 5 minutes as a safety net during a long song. A power cut mid-song can lose up to those 5 minutes of edits. Writes happen on the main loop, then `f_sync`. A torn write loses that copy; the other autosave file remains.

The on-disk image is magic `DRBX`, version, kind, sequence, payload length, payload, CRC32. The version is 2. Version 1 files (before the master volume) still load, and their master byte, which they wrote as 0, becomes the 0 dB default. Firmware older than version 2 rejects version 2 files, so going back to an older image means its autosave starts from defaults. It is little-endian and packed by `src/core/preset.cpp`. Do not `fwrite` the structs. Old saves with 8 channels, without the channel strip, and with four or five mix bytes (before drive, before pan) still load; the missing strip bytes take their defaults, so pan comes up centred. Sets with 16 FX bytes (before SYNC) load with SYNC off. Missing trailing parameters take the machine defaults.

DRUMS pads ride behind the fixed part: a set is name, 15 kits, FX, then for each DRUMS channel one channel byte and 16 × 17 pad bytes; a DRUMS kit file is the kit plus the 272 pad bytes. Older firmware sees the wrong size and rejects such a file instead of misreading it. The header's payload length is 32 bits now: the old reserved word at offset 14 is the high half (always 0 below 64 KB, so every older file reads the same). `kPresetBytes` is 8 KB.

Factory kits fill empty slots until you save over them: METAL in 1–16, 808 in 17–28, EFM DR in 29–40. A saved file in that slot wins. Set slot 16 holds the built-in DEMO set (`factorySet`): SID on 1, 303 on 2, a DRUMS kit on 10 (no drum map), so a BeatStep Pro at its factory channels plays it. `Console::recallSet` falls back to it; a project save does not include it. Kit load on a channel lists kits for the machine already there. An empty channel lists every kit, and loading one installs that kit's machine. Encoder 6 walks the same list.

## Recording and the network

**Recording.** `Recorder` (audio side, inside `Synth`) counts the MIDI clock and packs the master, the stems and the effect returns into a `RecordRing` (64 MB on the Pi, about 13 s of all 17 tracks at 24-bit). `RecordWriter` drains it into `rec/takeNNN-*.wav`, 64 KB a track per write, patching the WAV sizes every 10 s and at the end. `RecordControl` (main thread, static: the loop detector is about 160 KB) holds the REC page settings and turns a REC press into a `RecSpec` + `SynthOp::Record`.

- The clock master's clock and transport (0xF8, 0xFA-0xFC, 0xF2) reach the synth through their own `MidiQueue`, pushed in `CKernel::offerSync` (desktop: `MidiInput::forwardSync`) with the arrival time. So `Synth::handle` sees ticks at the right sample, and the recorder starts and stops between render segments, sample-exact against the clock.
- Stems are what a channel adds to the dry bus (copy the bus, render the channel, subtract), so DRUMS needs no special case. The FX track is `MixFx::process`'s new `returnL/R`. Stems and FX sum to the master before master volume and limiter.
- A full ring drops blocks but counts them (`kRecGap`); the writer writes that much silence, so all files stay the same length and in sync. The end block waits in `pendingEnd_` if even that does not fit.
- LOOP: `RecordControl::toggle` picks the start tick (the next multiple of the loop after at least one whole loop) and the length. AUTO is `LoopDetector`: note-ons placed on the clock (`NoteMark`, rounded to the nearest tick), checked at each bar line for the shortest period P (in sixteenths, up to 256) where every note has a partner P ticks later and earlier (±1 tick), then rounded up to whole 4/4 bars (lcm with 16 steps), at most 64 bars. Needs two whole periods.
- TAKE: Start or REC starts; Stop leaves a 2 s tail (`kTakeTailSeconds`).
- Controls: menu RECORD (`src/core/ui/record_page.cpp`), SAVE + bottom pad 8 on the BeatStep Pro (`Synth::addRecPress`, which also cancels the SAVE hold), `r` in the simulator. The play page draws a ring around the MIDI light (`PageState::recording`).

**Network.** `NetService` reads `net.cfg` (one byte: 0 off, 1 WiFi, 2 cable) at boot and only then starts anything. WiFi needs `SD:/wpa_supplicant.conf` and `SD:/firmware/brcmfmac434*` (both from `dist/sdcard/`; the conf as `.example` to copy). Circle's WLAN driver uses the EMMC controller, which is free because the SD card runs on SDHOST (Circle's default on a Pi 3). Once DHCP is up, `service()` starts the mDNS responder (hostname `drumbox`) and `WebTask`. The page itself is `WebServer` in the core; the desktop serves the same code on 127.0.0.1.

**Firmware update.** `PUT /firmware` streams the body to `SD:/kernel8.new`, refusing it without `kFirmwareMagic` ("DRUMBOX-FIRMWARE-1", in every build's rodata) or outside 64 KB–32 MB. Then the console shows NEW FIRMWARE: K3 renames `kernel8.img` to `kernel8.old`, `kernel8.new` to `kernel8.img`, and reboots; K2 deletes the upload. Recovery is by hand on a computer (the Pi 3 has no try-boot).

## Changing the code

- Add a machine by implementing `Voice`, giving it a stable kind and an 8-character file code, putting one instance per channel in `MachinePool`, and adding it to `kMachineChoices` in `src/core/machines.h` (the one list the menu and encoder 5 both use). Append its parameters; do not reuse an old code.
- Keep UI edits on the `Synth::post` path once audio is running.
- Give each new MIDI source its own queue.
- Leave channel 16 as `kControllerChannel`.
- Forward clock from the main loop, or from the desktop MIDI callback. Do not call `SendPlainMIDI` from `usbMidiPacket`.
- Pad LEDs can flash with the SysEx in the setup doc (`F0 00 20 6B 7F 42 02 00 10 <pad> <value> F7`). Refreshing it only repeats the flash. Steady lights are out of scope, and the synth does not send that SysEx.

## Limits worth knowing

The clock path adds the main-loop delay, including the OLED transfer every 33 ms, on top of USB. It is tight enough for the sequencers and it is not sample-accurate. The norns does not generate clock of its own.

CHORD is quieter than the other machines at default settings (about 0.11 peak against SID's 0.38): a 0.28 gain constant, the sum divided by the note count, and VOL starting at 96. Not changed yet.

Recording, WiFi and the firmware update were built on the desktop (2026-12-06) and confirmed on the norns (2026-12-07). The web editor and library (2026-12-07) are tested on the desktop only: card write speed, WiFi stability and the audio load with the network on are unmeasured on the norns. The web page has no password.

Master effects and the channel strip cannot be p-locked from the Octatrack. There is no DIN MIDI output. `EFM BD` is compiled and unused by the menu. The BSP, storage, clock path and master volume were tried on the norns on 2026-12-06 and work.
