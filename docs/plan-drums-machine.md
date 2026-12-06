# Plan: one DRUMS machine, BeatStep Pro auto-setup, mutes and the idle controls

Status (2026-12-06, later): sections 1, 3 and 4 are built; section 2 (BeatStep Pro setup over SysEx) is not. Where the build differs from this plan:

- The pad page is **page 2** (bottom pad 2), not page 4: every drum engine has one page, so a pad is engine page + pad page, and MIX stays on bottom pad 4 like every machine.
- Pad **TUNE became VEL** (velocity depth): each engine page already has TUNE.
- The kit's MIX page keeps its sends; they are **added on top of** each pad's own send (one knob to send the whole kit).
- No limit of 2 DRUMS channels: the engines are small (about 6.5 KB a channel), so every channel can be DRUMS.
- No set format version 3: DRUMS pads ride behind the fixed set layout, so older sets load unchanged.
- **No pad mutes** (MUTE + drum pad): the drum sequencer sends the same notes while it plays, so a held MUTE would toggle mutes on every step. Use LEV, or a second DRUMS channel.
- SAVE saves over the set loaded or saved last.

Below is the original proposal.

## 1. DRUMS: a whole kit on one channel

**Today** a kit spreads over up to 15 channels: one drum machine per channel, and the drum map (DRUM, PAD1) sends each BeatStep Pro pad to its own channel. That uses most of the channels, makes a kit 13 separate kits, and needs the drum map to be set up.

**New:** a DRUMS machine on one channel. Notes 36-51 (the BeatStep Pro's pads, bottom-left first) each play their own drum voice. The other machines stay exactly as they are, so the Octatrack can still play one drum per channel, and the drum map stays for that use.

### What a pad is

- Each of the 16 pads holds one drum: an engine (808, EFM drum or METAL; nothing else) and that engine's parameters, plus its own pad page: LEV, PAN, TUNE, CHOKE (0 off, 1-3; the closed hat chokes the open hat) and its own DLY, REV, CHO and DRV sends. Eight cells, one full page.
- Pads are monophonic: a new hit restarts the pad.
- **Sends are per pad** (decided 2026-12-06): delay on the clap only, reverb on the snare only. Each pad adds its dry signal and its four sends into the channel's buses, which costs a few multiply-adds per pad and sample, nothing next to the drum engines.
- The channel strip of a DRUMS channel keeps VOL and PAN for the whole kit (encoders 7 and 8 from section 4 turn them on any page; pressing bottom pad 4 a second time flips from the pad page to the kit's MIX page, which shows only VOL and PAN). Kit VOL scales the pads' sends too, so turning the kit down turns its effects down with it.

### Voices and CPU

- `MachinePool` today keeps one of each machine per channel. DRUMS needs its own 16 drum voices: a `DrumKitVoice` holding `AnalogDrum[16]`-style storage would be large, so the pads share a static pool of drum engines per DRUMS channel, limited to **2 DRUMS channels** (a kit for the BeatStep Pro and one more), about 32 drum engines in static storage.
- Only pads that are sounding cost CPU (drums go idle at the end of their envelope; check that each engine skips work when idle, which `AnalogDrum` and `EfmDrum` need to do anyway).
- Measure first: a desktop benchmark of 16 pads hit at once, then the Pi's CPU meter on the MASTER page.

### On the norns screen and the BeatStep Pro

- The channel shows the **selected pad's** pages: its engine's pages 1-3 as now, and page 4 (bottom pad 4, where MIX is on other machines) is the pad page: LEV PAN TUNE CHOKE on top, DLY REV CHO DRV below. The header says `CH10 DRUMS P2 SD`.
- Selecting a pad: hit it (the FOLW rule from the drum map applies here too: STOP by default), or encoder 6, which walks the pads on a DRUMS channel instead of kits.
- Encoder 5 on a DRUMS channel changes the **selected pad's engine** (808, EFM, METAL). Choosing the machine for the whole channel stays in the MACHINE menu.
- A kit loaded onto one pad: KIT LOAD on a DRUMS channel puts an 808/EFM/METAL kit on the selected pad. So all the factory drum kits are reachable without any new factory data.

### Saving

- A DRUMS kit is about 16 × (engine code + 24 params + 8 pad bytes) ≈ 700 bytes, over the 2-3 hundred bytes of a kit slot today. Sets would hold up to 2 of them.
- **New set format version 3:** each channel block becomes a u16 length plus its bytes (like the project file already does), so a channel can hold a normal kit or a DRUMS kit. Version 2 sets keep loading through the existing decoder. `kPresetBytes` rises from 1 KB to 4 KB; the project size limit rises with it (16 sets × 4 KB worst case, but real sets stay small because the size is per channel).
- Kit slots store DRUMS kits too (KIT SAVE on a DRUMS channel). The factory kits stay single drums.

### Demo set

DEMO v2: SID on 1, 303 on 2, a DRUMS 808 kit on 10 (the BeatStep Pro's drum channel, so no drum map at all), and channels 3-9 and 11-15 free. The old drum-mapped demo can stay as a second factory set if it's useful with the Octatrack.

### Steps

1. `DrumKitVoice` with pads, choke, per-pad LEV/PAN/TUNE and sends; engines from a static pool; the mixer takes per-pad sends from a DRUMS channel; tests for routing, choke, sends and the idle cost.
2. Screen and controls: selected pad, pad pages, encoder 5/6 meaning on DRUMS, FOLW.
3. Set format version 3 with length-prefixed channels; KIT SAVE/LOAD on DRUMS; tests that version 2 files still load.
4. DEMO v2, manual, handover.
5. Hardware: CPU with 16 pads busy, latency, choke by ear.

## 2. The drumbox sets up the BeatStep Pro itself

The BeatStep Pro accepts its whole MIDI Control Center setup over **USB SysEx**, one value per message, and the drumbox already sends USB MIDI to it (clock forwarding). So instead of 50 controls set by hand in MIDI Control Center, a menu item **BSP SETUP** would send the template.

What's known (community reverse engineering, [beatstep-pro-handler](https://github.com/jamisonx-dev/beatstep-pro-handler), MIT, "verified against real hardware"; nothing official from Arturia):

- Write: `F0 00 20 6B 7F 42 02 00 <param> <item> <value> F7`. Read: same with `01` and no value.
- Items: encoders 32-47, number (step) buttons 48-63, pads 112-127.
- Params: 1 mode, 2 channel, 3 CC/note number, 4 min, 5 max, 6 option (pad Gate/Toggle), 7 acceleration.
- USB only (ignored over DIN). The device drops big bursts, so messages need pacing.

What's not known: the numeric values for "CC", "Note", "Relative #1", "Gate". The plan avoids guessing them:

1. **Read your working setup once** from the Mac: a small script with SendMIDI/ReceiveMIDI reads params 1-8 of every encoder, button and pad from your BeatStep Pro, which is already set up correctly. That gives the exact values from a known-good template.
2. Put that table in the firmware. **BSP SETUP** in the menu sends it, paced, to the BeatStep Pro on USB, then reads a few values back to check, and shows DONE or FAILED.
3. Optional later: offer it automatically when a BeatStep Pro is plugged in and doesn't answer like the template (read encoder 1's channel; if it isn't 16, show "SET UP BSP? K3").

Whether the values stay after power-off isn't stated; checking that is part of step 2's hardware test. If they don't, step 3 makes it automatic at each connection.

## 3. Mutes and how to see them

**BeatStep Pro lights:** with standard firmware the BeatStep Pro repaints its pad and step lights from its own state many times a second, so a light sent from the drumbox is overwritten almost at once. A steady or blinking "muted" light on the BeatStep Pro isn't reliable without Arturia-unofficial patched firmware, which this plan doesn't use.

So mutes show on the **norns screen**:

- A strip of 15 small cells along the bottom of every channel page: filled = has a machine, outlined = muted, bright for a moment when it plays (the trigger flash we already have per channel). The shown channel's cell has a frame.
- The header says MUTED when the shown channel is muted.

**Controls:** hold top pad 5 (MUTE) and press number buttons 1-15 to toggle mutes. Top pad 6 (SOLO) the same for solo. A drum pad of a DRUMS channel while holding MUTE mutes that pad only.

Mutes cut a channel's output before the effects sends, so delay and reverb tails ring out. They are a performance state: sets and projects don't save them, and loading a set clears them.

## 4. The idle controls

| Control | Proposal |
|---|---|
| Encoder 7 | VOL of the shown channel |
| Encoder 8 | PAN of the shown channel |
| Encoder 13 | DLY send of the shown channel |
| Encoder 14 | REV send of the shown channel |
| Encoder 15 | TONE: the machine's main tone parameter (303 and SID cutoff, 808 decay, FM index...), picked per machine in code |
| Top pad 5 | MUTE: hold + number buttons |
| Top pad 6 | SOLO: hold + number buttons |
| Top pad 7 | SAVE: hold 1 s to save over the set that was last loaded |
| Bottom pad 5 | COPY: hold, press the number button of the target channel, and the shown channel is copied there |
| Bottom pads 6, 7 | SET ◀ / SET ▶: load the previous / next saved set |

Each needs its CC or note added to the BeatStep Pro template, which section 2 would then set up automatically.

## Order

1. Mutes with the screen strip, and the idle controls (small, testable on the hardware right away).
2. BSP SETUP: first the read script on the Mac, then the firmware table and menu item.
3. DRUMS machine, then DEMO v2.
