#include "midi_sync.h"

SyncDecision MidiClockBridge::accept(int source, uint8_t status, uint32_t nowMs) {
    if (syncMessageLength(status) == 0) return SyncDecision::Ignore;
    // Another device's clock is an echo, or a second master, until this one
    // has been quiet for half a second.
    if (master_ != kNoMaster && source != master_ && nowMs - heardMs_ < kHoldMs) {
        return SyncDecision::Ignore;
    }
    const bool changed = master_ != source;
    master_ = source;
    heardMs_ = nowMs;
    return changed ? SyncDecision::NewMaster : SyncDecision::Forward;
}
