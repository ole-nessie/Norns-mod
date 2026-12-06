#include "controller.h"

#include "midi.h"
#include "synth.h"

namespace {

// Matches docs/beatstep-pro-setup.md. Number buttons 1-15 send these notes.
constexpr uint8_t kFirstChannelButton = 52;  // E2, machine 1; button 15 is F#3
constexpr uint8_t kPanicButton = 67;         // number button 16, G3
constexpr uint8_t kFirstFxPad = 36;          // top row pads 1-4: delay, reverb, chorus, drive
constexpr int kFxPads = 4;
constexpr uint8_t kMasterPad = 43;           // top row pad 8, G1
constexpr uint8_t kMasterEncoder = 16;       // encoder 16, bottom row right
constexpr uint8_t kFirstPagePad = 44;        // bottom row pads 1-4
constexpr uint8_t kAuditionPad = 51;         // bottom row pad 8
// Top row pads 5-7 and bottom row pads 5-7.
constexpr uint8_t kMutePad = 40;   // E1: hold, then number buttons mute
constexpr uint8_t kSoloPad = 41;   // F1: hold, then number buttons solo
constexpr uint8_t kSavePad = 42;   // F#1: hold for a second to save the set
constexpr uint8_t kCopyPad = 48;   // C2: hold, then a number button is the copy's target
constexpr uint8_t kSetBackPad = 49;  // C#2: previous saved set
constexpr uint8_t kSetNextPad = 50;  // D2: next saved set
// Encoders 7, 8, 13, 14: the shown channel's strip, stored order.
constexpr uint8_t kVolumeEncoder = 7;
constexpr uint8_t kPanEncoder = 8;
constexpr uint8_t kDelayEncoder = 13;
constexpr uint8_t kReverbEncoder = 14;
constexpr uint8_t kToneEncoder = 15;

int encoderSlot(uint8_t cc) {
    if (cc >= 1 && cc <= 4) return cc - 1;          // top row, display slots 0-3
    if (cc >= 9 && cc <= 12) return cc - 5;         // bottom row, display slots 4-7
    return -1;
}

}  // namespace

int decodeRelative(uint8_t value) {
    if (kRelativeEncoding == RelativeEncoding::Arturia1) return static_cast<int>(value) - 64;
    return value < 64 ? value : static_cast<int>(value) - 128;
}

bool applyController(Synth& synth, const MidiMessage& msg) {
    if (msg.channel() != kControllerChannel) return false;

    if (msg.type() == 0xC0) {
        // Program 0 is set 1. The Octatrack sends one on a pattern change.
        synth.requestSet(msg.data1 + 1);
        return true;
    }

    if (msg.type() == 0xB0) {
        if (msg.data1 == 120 || msg.data1 == 123) {
            synth.panic();
            return true;
        }
        const int delta = decodeRelative(msg.data2);
        if (msg.data1 == 5) {
            if (delta != 0) synth.stepMachine(delta);
            return true;
        }
        if (msg.data1 == 6) {
            // On a DRUMS channel encoder 6 picks the pad instead of a kit.
            if (delta == 0) return true;
            if (synth.machineOnChannel(synth.focusedChannel()) == kMachineDrums) synth.stepPad(delta);
            else synth.addKitDelta(synth.focusedChannel(), delta);
            return true;
        }
        if (msg.data1 == kVolumeEncoder || msg.data1 == kPanEncoder || msg.data1 == kDelayEncoder ||
            msg.data1 == kReverbEncoder) {
            const int store = msg.data1 == kVolumeEncoder ? 0
                            : msg.data1 == kPanEncoder    ? kMixPan
                            : msg.data1 == kDelayEncoder  ? 1
                                                          : 2;
            if (delta != 0) synth.nudgeStrip(store, delta);
            return true;
        }
        if (msg.data1 == kToneEncoder) {
            if (delta != 0) synth.nudgeTone(delta);
            return true;
        }
        if (msg.data1 == kMasterEncoder) {
            if (delta != 0) synth.nudgeMaster(delta);
            return true;
        }
        const int slot = encoderSlot(msg.data1);
        if (slot >= 0 && delta != 0) synth.nudgeFocusedParam(slot, delta);
        return true;
    }

    const bool noteOn = msg.type() == 0x90 && msg.data2 > 0;
    const bool noteOff = msg.type() == 0x80 || (msg.type() == 0x90 && msg.data2 == 0);
    if (!noteOn && !noteOff) return true;

    if (msg.data1 == kAuditionPad) {
        // With SAVE held it is the REC button instead.
        if (noteOn && synth.held(kHoldSave)) synth.addRecPress();
        else synth.audition(noteOn);
        return true;
    }
    const struct { uint8_t note; HoldBit hold; } holds[] = {
        {kMutePad, kHoldMute}, {kSoloPad, kHoldSolo}, {kCopyPad, kHoldCopy}, {kSavePad, kHoldSave}};
    for (const auto& h : holds) {
        if (msg.data1 == h.note) {
            synth.setHold(h.hold, noteOn);
            return true;
        }
    }
    if (!noteOn) return true;

    if (msg.data1 == kPanicButton) {
        synth.panic();
    } else if (msg.data1 >= kFirstChannelButton && msg.data1 < kFirstChannelButton + kChannels) {
        const int ch = msg.data1 - kFirstChannelButton;
        if (synth.held(kHoldMute)) synth.toggleMute(ch);
        else if (synth.held(kHoldSolo)) synth.toggleSolo(ch);
        else if (synth.held(kHoldCopy)) synth.copyChannel(synth.focusedChannel(), ch);
        else synth.focusChannel(ch);
    } else if (msg.data1 == kSetBackPad || msg.data1 == kSetNextPad) {
        synth.addSetStep(msg.data1 == kSetNextPad ? 1 : -1);
    } else if (msg.data1 >= kFirstFxPad && msg.data1 < kFirstFxPad + kFxPads) {
        synth.focusFxPage(msg.data1 - kFirstFxPad);
    } else if (msg.data1 == kMasterPad) {
        synth.focusFxPage(kFxMasterPage);
    } else if (msg.data1 >= kFirstPagePad && msg.data1 < kFirstPagePad + 4) {
        const int pad = msg.data1 - kFirstPagePad;
        const int ch = synth.focusedChannel();
        // Pad 4 is the channel mix on every machine. Pads 1-3 are its sound pages.
        if (pad == 3) synth.focusPage(synth.voicePages(ch));
        else if (pad < synth.voicePages(ch)) synth.focusPage(pad);
    }
    return true;
}
