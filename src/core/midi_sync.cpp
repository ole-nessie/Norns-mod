#include "midi_sync.h"

SyncDecision MidiClockBridge::accept(int source, uint8_t status, uint32_t nowMs, uint32_t nowUs) {
    if (syncMessageLength(status) == 0) return SyncDecision::Ignore;
    // Another device's clock is an echo, or a second master, until this one
    // has been quiet for half a second.
    if (master_ != kNoMaster && source != master_ && nowMs - heardMs_ < kHoldMs) {
        return SyncDecision::Ignore;
    }
    const bool changed = master_ != source;
    if (changed) intervalCount_ = 0;
    master_ = source;
    if (status == 0xF8 && nowUs != 0) timeTick(nowUs);
    __atomic_store_n(&heardMs_, nowMs, __ATOMIC_RELAXED);
    if (status == 0xFA || status == 0xFB) __atomic_store_n(&playing_, 1, __ATOMIC_RELAXED);
    else if (status == 0xFC) __atomic_store_n(&playing_, 0, __ATOMIC_RELAXED);
    return changed ? SyncDecision::NewMaster : SyncDecision::Forward;
}

void MidiClockBridge::timeTick(uint32_t nowUs) {
    const uint32_t gap = nowUs - tickUs_;
    const bool first = __atomic_load_n(&tickUs_, __ATOMIC_RELAXED) == 0;
    __atomic_store_n(&tickUs_, nowUs, __ATOMIC_RELAXED);
    if (first || gap >= kTickGapUs) {
        intervalCount_ = 0;
        intervalNext_ = 0;
        return;
    }
    intervals_[intervalNext_] = gap;
    intervalNext_ = (intervalNext_ + 1) % kTicks;
    if (intervalCount_ < kTicks) ++intervalCount_;
    if (intervalCount_ < 6) return;
    uint64_t sum = 0;
    for (int i = 0; i < intervalCount_; ++i) sum += intervals_[i];
    // BPM = 60 s / (24 ticks x mean interval). In tenths, rounded.
    const uint64_t tenths = (600000000ull * intervalCount_ * 10 / (24 * sum) + 5) / 10;
    __atomic_store_n(&tempoTenths_, static_cast<uint32_t>(tenths), __ATOMIC_RELAXED);
}

uint32_t MidiClockBridge::tempoTenths(uint32_t nowUs) const {
    const uint32_t last = __atomic_load_n(&tickUs_, __ATOMIC_RELAXED);
    if (last == 0 || nowUs - last >= kTickGapUs) return 0;
    return __atomic_load_n(&tempoTenths_, __ATOMIC_RELAXED);
}

bool MidiClockBridge::playing(uint32_t nowMs) const {
    if (!__atomic_load_n(&playing_, __ATOMIC_RELAXED)) return false;
    return nowMs - __atomic_load_n(&heardMs_, __ATOMIC_RELAXED) < kPlayTimeoutMs;
}
