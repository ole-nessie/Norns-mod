# BeatStep Pro setup

The BeatStep Pro (BSP) is used in its **Control Mode** as the hands-on
controller. Everything it sends is on **MIDI channel 16**, which the synth
treats as the controller channel. The machines are on MIDI channels 1-15.
Channel 16 cannot also hold a machine, because the knobs and buttons share it.

Set it up once in Arturia **MIDI Control Center** (MCC), then run the two
checks at the end. Menu names below may differ slightly between MCC versions.

## 1. Back up the current Control Mode setup

1. Connect the BSP to the Mac over USB, open MCC, select the BeatStep Pro.
2. In the template area, use **Recall from BeatStep Pro** (or similar), then
   **Save As** e.g. `BSP original`. You can always send this back.

## 2. Create the template

Start from the recalled template, **Save As** `Drumbox`, then edit each
control by clicking it in the BSP picture and setting the fields on the right.

### Encoders (all 16)

Every encoder: **Mode: Control (CC)**, **Channel: 16**, **Option: Relative #1**.
The synth reads that as 64 = no change, 65 = +1, 63 = -1. If a turn goes the
wrong way or jumps, it is Relative #2 instead (1 = +1, 127 = -1); say so and
the one constant `kRelativeEncoding` gets switched.

| Encoder | CC | Use |
|---|---|---|
| Top row 1-4 | 1, 2, 3, 4 | upper row of the OLED page (slots 1-4) |
| Top row 5 | 5 | machine on the selected channel |
| Top row 6 | 6 | kit on the selected channel |
| Top row 7-8 | 7, 8 | volume and pan of the shown channel (any page; shows MIX) |
| Bottom row 9-12 (left four) | 9, 10, 11, 12 | lower row of the OLED page (slots 5-8) |
| Bottom row 13-14 | 13, 14 | delay and reverb send of the shown channel |
| Bottom row 15 | 15 | TONE: the machine's main sound knob (SID BASE, 303 CUT, 808/EFM TONE, METAL COLR, FM IDX, FM4 FDBK, CHORD WAVE) |
| Bottom row 16 | 16 | master volume (0.5 dB a click; opens the master page) |

Encoder 5 walks the same machine list as the MACHINE menu: EFM DR, SID, METAL, 808, FM, FM4, 303, CHORD, then empty, and wraps. The channel's parameters reset when the machine actually changes. It skips DRUMS, which comes from the MACHINE menu; on a DRUMS channel encoder 5 changes the selected pad's engine (808, EFM, METAL) and encoder 6 selects the pad.

Encoder 6 walks the kits that belong to the machine already on the channel, the same list KIT LOAD shows. An empty channel sees every kit, and loading one puts that kit's machine on the channel. The header shows the kit name until a parameter or the machine encoder is turned. A machine with no saved kits of its own (SID, FM, FM4, 303, CHORD, unless you have saved some) does not change. Metal starts at the first Metal kit, 808 at the first 808 kit, and EFM drums at slot 29.

If the device settings have **Knob acceleration**, start with *Slow* or
*Medium*; it only changes how fast values move.

### Number buttons (the row labelled 1-16)

Buttons 1-15 select the machine. Button 16 releases every held note. Each of
1-16: **Mode: Note**, **Channel: 16**, **Play mode: Gate**.

MCC shows note names with middle C (60) = C3. If a name lands an octave
higher than the table, enter every name one octave lower.

| Button | Note name | Number | Selects |
|---|---|---|---|
| 1-8 | E2 F2 F#2 G2 G#2 A2 A#2 B2 | 52-59 | machines 1-8 |
| 9-15 | C3 C#3 D3 D#3 E3 F3 F#3 | 60-66 | machines 9-15 |
| 16 | G3 | 67 | panic: note-off on every held note, all channels |

CC 120 and CC 123 do the same, on channel 16 or on any machine channel. Drums finish their hit, and delay, reverb, chorus, and drive keep their tails.

An empty machine can be selected, then given a machine from the menu.

### Pads

The numbered buttons select the machine. The pads are not channel buttons.
Page and audition stay on the bottom row: **Mode: Note**, **Channel: 16**,
**Play mode: Gate**.

| Pad | Note name | Number | Use |
|---|---|---|---|
| Top row 1 | C1 | 36 | master delay |
| Top row 2 | C#1 | 37 | master reverb |
| Top row 3 | D1 | 38 | master chorus |
| Top row 4 | D#1 | 39 | master drive |
| Top row 5 | E1 | 40 | MUTE: hold, then number buttons mute/unmute |
| Top row 6 | F1 | 41 | SOLO: hold, then number buttons solo |
| Top row 7 | F#1 | 42 | SAVE: hold 1 s to save over the set loaded last |
| Top row 8 | G1 | 43 | master volume page |
| Bottom row 1 | G#1 | 44 | machine page 1 |
| Bottom row 2 | A1 | 45 | machine page 2 |
| Bottom row 3 | A#1 | 46 | machine page 3 |
| Bottom row 4 | B1 | 47 | MIX on every machine |
| Bottom row 5 | C2 | 48 | COPY: hold, then a number button copies the shown channel there |
| Bottom row 6 | C#2 | 49 | previous saved set |
| Bottom row 7 | D2 | 50 | next saved set |
| Bottom row 8 | D#2 | 51 | audition (plays the selected machine while held); with top pad 7 (SAVE) held: REC start/stop |

Click the physical pad position in the MCC picture rather than going by pad
numbers, since the BSP numbers its pads from the bottom row. All 16 pads are
**Mode: Note**, **Channel: 16**, **Play mode: Gate** (Toggle would keep MUTE,
SOLO or COPY held).

Top-row pads 1-4 open the master effect pages: delay (TIME, FDBK, DTNE,
DLEV, and SYNC on encoder 9, which locks the delay to the clock's tempo), reverb (SIZE, DECA, RTNE, RLEV), chorus (MODE, DPTH, CLEV) and drive
(DRV, SAG, TONE, LEV). Top-row pad 8 opens the master volume page (VOL, in dB,
0.0 is the default; a limiter keeps it from clipping). Encoder 16 turns the
master volume from any page and shows the master page while you turn it. The same encoders edit the page. A bottom-row page pad
or a number button leaves the effect and shows the machine again. Bottom-row
pad 4 is MIX on every machine. Its top encoders are the delay, reverb, chorus
and drive sends. The first bottom encoder is the channel volume and the
second is pan (C in the centre, L or R either side). Pads 1-3
are that machine's sound pages, and a pad past the last sound page does
nothing. The FX menu item
still opens the delay page.

A CC on MIDI channels 1-15 switches the channel shown on the display,
including the channel number while an effect page is up, and opens the page
that holds the parameter. Notes do not switch the channel. Number buttons
1-15 still select a channel directly.

### Store it

**Send to BeatStep Pro** (stores it as the Control Mode setup). On the BSP,
press **CNTRL/SEQ** to switch into Control Mode.

## 3. Checks on the Mac

These need the free command-line tools SendMIDI and ReceiveMIDI:

```sh
brew install gbevin/tools/sendmidi gbevin/tools/receivemidi
sendmidi list     # note the BSP's port name, e.g. "Arturia BeatStep Pro"
```

Close MCC and any DAW first so they don't hold the port.

### Check A: what the BSP sends

```sh
receivemidi dev "Arturia BeatStep Pro"
```

- Turn top encoder 1 slowly right a few clicks, then left. Write down the
  values: `65`/`63` around 64 means *offset binary*; `1`/`127` means *two's
  complement*. Other patterns: copy a few lines.
- Press number buttons 1, 15 and 16, top pads 1-4, and bottom pads 1-4 and 8:
  channel 16, notes 52, 66, 67, 36, 37, 38, 39, 44, 45, 46, 47 and 51, each with
  a note-off on release.

### Check B: can the BSP light its pads from MIDI?

Run the test script from the repo root, with the BSP in Control Mode:

```sh
scripts/bsp-led-test.sh "Arturia BeatStep Pro"
```

It sends one candidate message at a time, prints it, and waits for Enter.
Watch the pads and note which steps light anything (and which pad/colour).
Then run it once more with the BSP in sequencer mode (press CNTRL/SEQ).

The last part sends SysEx in the format the original (non-Pro) BeatStep uses
for its LEDs. That format works on the BSP, but so far only as a brief flash.
After the first run, map the pads and then try a refresh hold:

```sh
scripts/bsp-led-test.sh "Arturia BeatStep Pro" map
scripts/bsp-led-test.sh "Arturia BeatStep Pro" hold
```

`hold` re-sends the same SysEx every 50 ms for 3 seconds per pad. Tested in
Control Mode: pads 0x70-0x77 = bottom 1-8, 0x78-0x7F = top 1-8, but refreshing
only repeats blinks; no steady light and no useful colour/brightness from the
value byte. Steady pad feedback is not usable. The synth may still blink the
focused voice pad on triggers; the OLED is the main feedback.

## 4. Report back

- Check A: encoder values for right and left turns; pad notes if different.
- Check B: which step numbers lit a pad, in which mode.

The synth's mapping constants are then set to match.

## Working with the Octatrack

The norns keeps the Octatrack and the BeatStep Pro in time. It copies MIDI
clock, start, continue, stop, and song position from the device that is
sending them out to the other USB MIDI devices. Plug the Octatrack's MIDI out
into the USB interface, and the BeatStep Pro in over USB. Press play on the
Octatrack.

On the Octatrack, turn clock send and transport send on (**PROJECT > MIDI >
SYNC**). In Arturia MIDI Control Center, under the BeatStep Pro device
settings, set the sync source to **USB**. The sequencers keep running when
you switch the BeatStep Pro to Control Mode, so the knobs on channel 16 still
edit the screen while a sequence plays.

Give the BeatStep Pro sequencers channels the Octatrack is not using.
Sequencer 1 on channel 9, sequencer 2 on channel 10, and the drums on channel
11 leaves 1-8 for the Octatrack. The drum sequencer is one channel with a
note per pad. MIDI note 60 is the center pitch for the pitched drums (C3 in
MIDI Control Center, C4 on the Octatrack). An EFM kick ignores the note.

The simplest way to play a whole kit from the drum sequencer is a DRUMS
channel: put the DRUMS machine (MACHINE menu) on the drum sequencer's channel,
10 out of the box, and each pad plays its own drum. The DEMO set (slot 16)
does this.

To give each pad its own channel instead (so the Octatrack can play the same
drums), turn on the drum map on the
MASTER page (top pad 8): DRUM (encoder 2) is the drum sequencer's channel, 11
here, and PAD1 (encoder 3) is the channel pad 1 plays. Pad 2 plays the next
channel, and so on. The pads must send notes 36-51 (C1-D#2 in MIDI Control
Center, pad 1 bottom left), which is the default. Each pad plays its channel at
note 60. PAD1 at channel 1 shares the Octatrack's kit; PAD1 at channel 5 with
the Octatrack on 1-4 gives the pads their own drums. Never put the drum
sequencer on channel 16: the Control Mode pads use the same notes there.
FOLW (encoder 4) makes a pad hit show that drum's channel: STOP (default) only
while the clock is stopped, ON always, OFF never.

If both devices send clock, the norns stays with whichever started, until
that one has been silent for about half a second. Leave the BeatStep Pro on
USB sync so it follows the Octatrack instead of sending its own clock.

The Octatrack does not receive CC values back into its MIDI track CTRL pages.
It keeps its own value for each of its 10 assigned CCs and sends it when it
plays (and when a p-locked step ends), overriding what you set on the BSP for
that parameter. Use the OT's 10 CC slots for the parameters you want to
p-lock and watch the norns OLED for names and values while locking. Use the
BSP for everything else.
