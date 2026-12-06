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
    uint32_t timeUs = 0;  // when it arrived, microseconds; 0 if unknown
};

// One clock source at a time. A device that only echoes clock cannot take over
// while the master is still sending. Call accept() from one thread only.
class MidiClockBridge {
public:
    static constexpr uint32_t kHoldMs = 500;
    // Playing ends at stop, or when the master has sent nothing for this long
    // (unplugged mid-song, or a master that never sends stop).
    static constexpr uint32_t kPlayTimeoutMs = 1000;
    static constexpr int kNoMaster = -1;

    // `nowUs`, if not 0, times the master's clock ticks for tempo().
    SyncDecision accept(int source, uint8_t status, uint32_t nowMs, uint32_t nowUs = 0);

    // True between start/continue and stop from the master. Safe from any thread.
    bool playing(uint32_t nowMs) const;

    // The master's tempo in tenths of a BPM, averaged over the last beat of
    // clock ticks. 0 until six ticks have arrived, and again once the clock
    // has been silent for half a second. Safe from any thread.
    uint32_t tempoTenths(uint32_t nowUs) const;

private:
    static constexpr int kTicks = 24;  // one beat of MIDI clock
    static constexpr uint32_t kTickGapUs = 500000;

    void timeTick(uint32_t nowUs);

    int master_ = kNoMaster;
    uint32_t heardMs_ = 0;
    uint8_t playing_ = 0;
    uint32_t tickUs_ = 0;
    uint32_t intervals_[kTicks] = {};
    int intervalCount_ = 0;
    int intervalNext_ = 0;
    uint32_t tempoTenths_ = 0;
};
