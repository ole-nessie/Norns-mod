#pragma once

#include <stdint.h>

// Clock and transport that the norns copies from one MIDI device to the others,
// so the Octatrack and the BeatStep Pro share a tempo. Channel messages stay
// on the synth; these bytes are not notes or controllers.

// 1 for clock, start, continue, and stop. 3 for song position. 0 otherwise.
inline int syncMessageLength(uint8_t status) {
    if (status == 0xF8 || status == 0xFA || status == 0xFB || status == 0xFC) return 1;
    if (status == 0xF2) return 3;
    return 0;
}

enum class SyncDecision : uint8_t { Ignore, Forward, NewMaster };

struct SyncEvent {
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
    uint8_t length = 0;
};

// One clock source at a time. A device that only echoes clock cannot take over
// while the master is still sending. Call from one thread only.
class MidiClockBridge {
public:
    static constexpr uint32_t kHoldMs = 500;
    static constexpr int kNoMaster = -1;

    SyncDecision accept(int source, uint8_t status, uint32_t nowMs);

private:
    int master_ = kNoMaster;
    uint32_t heardMs_ = 0;
};
