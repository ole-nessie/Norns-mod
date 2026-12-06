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
    __atomic_store_n(&heardMs_, nowMs, __ATOMIC_RELAXED);
    if (status == 0xFA || status == 0xFB) __atomic_store_n(&playing_, 1, __ATOMIC_RELAXED);
    else if (status == 0xFC) __atomic_store_n(&playing_, 0, __ATOMIC_RELAXED);
    return changed ? SyncDecision::NewMaster : SyncDecision::Forward;
}

bool MidiClockBridge::playing(uint32_t nowMs) const {
    if (!__atomic_load_n(&playing_, __ATOMIC_RELAXED)) return false;
    return nowMs - __atomic_load_n(&heardMs_, __ATOMIC_RELAXED) < kPlayTimeoutMs;
}
