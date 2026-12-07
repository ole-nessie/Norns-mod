#include "recorder.h"

#include <stdlib.h>
#include <string.h>

#include "synth.h"

namespace {

void put16(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

void put32(uint8_t* p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}

int popcount(uint32_t v) {
    int n = 0;
    for (; v; v &= v - 1) ++n;
    return n;
}

// Small text helpers: the Pi build has no printf in the core.
char* append(char* dst, const char* text) {
    while (*text) *dst++ = *text++;
    *dst = '\0';
    return dst;
}

char* appendNumber(char* dst, int value, int digits) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value > 0 && n < 11);
    while (n < digits) tmp[n++] = '0';
    while (n > 0) *dst++ = tmp[--n];
    *dst = '\0';
    return dst;
}

int32_t gcd(int32_t a, int32_t b) {
    while (b) {
        const int32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

constexpr uint32_t kHeaderBytes = sizeof(RecBlock);
constexpr uint32_t kPatchEveryBytes = 10u * 48000u * 2u * 3u;  // about 10 s at 24-bit
constexpr uint32_t kMaxDataBytes = 0xFFFFFFFFu - 1024u * 1024u;  // WAV and FAT32 stop at 4 GB

}  // namespace

void wavHeader(uint8_t* out, uint32_t rate, int bits, uint32_t dataBytes) {
    const uint32_t block = 2u * static_cast<uint32_t>(bits / 8);
    memcpy(out, "RIFF", 4);
    put32(out + 4, 36 + dataBytes);
    memcpy(out + 8, "WAVEfmt ", 8);
    put32(out + 16, 16);
    put16(out + 20, 1);  // PCM
    put16(out + 22, 2);  // stereo
    put32(out + 24, rate);
    put32(out + 28, rate * block);
    put16(out + 32, block);
    put16(out + 34, static_cast<uint32_t>(bits));
    memcpy(out + 36, "data", 4);
    put32(out + 40, dataBytes);
}

// ---------------------------------------------------------------- ring

bool RecordRing::allocate(uint32_t bytes) {
    uint32_t size = 1;
    while (size * 2 <= bytes && size < 0x40000000u) size *= 2;
    uint8_t* buf = static_cast<uint8_t*>(malloc(size));
    if (!buf) return false;
    attach(buf, size);
    return true;
}

void RecordRing::attach(uint8_t* buffer, uint32_t bytes) {
    buf_ = buffer;
    size_ = bytes;
    head_ = 0;
    tail_ = 0;
}

uint32_t RecordRing::used() const {
    return __atomic_load_n(&head_, __ATOMIC_ACQUIRE) - __atomic_load_n(&tail_, __ATOMIC_ACQUIRE);
}

void RecordRing::put(uint32_t offset, const void* data, uint32_t len) {
    const uint8_t* src = static_cast<const uint8_t*>(data);
    uint32_t at = (__atomic_load_n(&head_, __ATOMIC_RELAXED) + offset) & (size_ - 1);
    const uint32_t first = len < size_ - at ? len : size_ - at;
    memcpy(buf_ + at, src, first);
    if (len > first) memcpy(buf_, src + first, len - first);
}

void RecordRing::commit(uint32_t len) {
    __atomic_store_n(&head_, __atomic_load_n(&head_, __ATOMIC_RELAXED) + len, __ATOMIC_RELEASE);
}

bool RecordRing::write(const void* data, uint32_t len) {
    if (!buf_ || space() < len) return false;
    put(0, data, len);
    commit(len);
    return true;
}

bool RecordRing::peek(void* out, uint32_t len) const {
    if (!buf_ || used() < len) return false;
    uint8_t* dst = static_cast<uint8_t*>(out);
    const uint32_t at = __atomic_load_n(&tail_, __ATOMIC_RELAXED) & (size_ - 1);
    const uint32_t first = len < size_ - at ? len : size_ - at;
    memcpy(dst, buf_ + at, first);
    if (len > first) memcpy(dst + first, buf_, len - first);
    return true;
}

bool RecordRing::read(void* out, uint32_t len) {
    if (!peek(out, len)) return false;
    __atomic_store_n(&tail_, __atomic_load_n(&tail_, __ATOMIC_RELAXED) + len, __ATOMIC_RELEASE);
    return true;
}

// ---------------------------------------------------------------- audio side

void Recorder::setState(RecState state) {
    state_ = state;
    __atomic_store_n(&shownState_, static_cast<uint8_t>(state), __ATOMIC_RELAXED);
}

void Recorder::writeHeader(uint16_t kind, uint32_t frames) {
    RecBlock block = {kind, spec_.bits, frames, spec_.mask, static_cast<uint32_t>(rate_ + 0.5f)};
    ring_->write(&block, sizeof block);
}

void Recorder::perform(RecAction action, const RecSpec& spec, const char (*codes)[5]) {
    if (action == RecAction::Arm) {
        if (state_ != RecState::Idle || !ring_ || !ring_->ready() || pendingEnd_) return;
        spec_ = spec;
        if (spec_.bits != 16) spec_.bits = 24;
        spec_.mask |= 1u;
        RecStartInfo info = {};
        for (int ch = 0; ch < kChannels; ++ch) memcpy(info.codes[ch], codes[ch], 5);
        if (ring_->space() < kHeaderBytes + sizeof info) return;
        writeHeader(kRecStart, 0);
        ring_->write(&info, sizeof info);
        __atomic_store_n(&recorded_, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&dropped_, 0u, __ATOMIC_RELAXED);
        pendingGap_ = 0;
        __atomic_store_n(&shownStart_, spec_.mode == RecMode::Loop ? spec_.startTick : 0, __ATOMIC_RELAXED);
        __atomic_store_n(&shownLength_, spec_.mode == RecMode::Loop ? spec_.lengthTicks : 0, __ATOMIC_RELAXED);
        startOnClock_ = false;
        if (spec_.mode == RecMode::Take && running_) {
            setState(RecState::Recording);
        } else {
            startOnClock_ = spec_.mode == RecMode::Take;
            setState(RecState::Armed);
        }
        return;
    }
    if (action == RecAction::StartNow) {
        if (state_ == RecState::Armed) setState(RecState::Recording);
        return;
    }
    // Stop and Cancel.
    if (state_ == RecState::Armed) finish(kRecEndDiscard);
    else if (state_ != RecState::Idle) finish(0);
}

void Recorder::finish(uint32_t flags) {
    // With the ring full, the end waits for the writer to make room; the
    // next chunks try again.
    pendingEnd_ = flags | kEndWaiting;
    flushEnd();
    setState(RecState::Idle);
}

void Recorder::flushEnd() {
    if (!pendingEnd_ || ring_->space() < 2 * kHeaderBytes) return;
    if (pendingGap_) {
        writeHeader(kRecGap, pendingGap_);
        pendingGap_ = 0;
    }
    writeHeader(kRecEnd, pendingEnd_ & ~kEndWaiting);
    pendingEnd_ = 0;
}

void Recorder::clock(uint8_t status, uint8_t data1, uint8_t data2) {
    switch (status) {
    case 0xFA:  // Start
        running_ = true;
        firstTick_ = true;
        tick_ = 0;
        marks_.push({-1, 0, 0});
        if (state_ == RecState::Tail) setState(RecState::Recording);
        break;
    case 0xFB:  // Continue
        running_ = true;
        break;
    case 0xFC:  // Stop
        running_ = false;
        if (spec_.mode == RecMode::Loop) {
            if (state_ == RecState::Armed) finish(kRecEndDiscard);
            else if (state_ == RecState::Recording) finish(kRecEndShort);
        } else if (state_ == RecState::Recording) {
            tailLeft_ = static_cast<uint32_t>(rate_ * kTakeTailSeconds);
            setState(RecState::Tail);
        }
        break;
    case 0xF2:  // Song position: the next clock is that sixteenth.
        tick_ = static_cast<int32_t>((data1 & 0x7F) | ((data2 & 0x7F) << 7)) * kTicksPerStep;
        firstTick_ = true;
        break;
    case 0xF8:
        if (!running_) break;
        if (firstTick_) firstTick_ = false;
        else ++tick_;
        if (sinceTick_ > 0 && sinceTick_ < 48000) tickFrames_ = sinceTick_;
        sinceTick_ = 0;
        if (state_ == RecState::Armed) {
            if (startOnClock_) {
                setState(RecState::Recording);
            } else if (spec_.mode == RecMode::Loop && spec_.lengthTicks > 0) {
                while (tick_ > spec_.startTick) spec_.startTick += spec_.lengthTicks;
                __atomic_store_n(&shownStart_, spec_.startTick, __ATOMIC_RELAXED);
                if (tick_ == spec_.startTick) setState(RecState::Recording);
            }
        } else if (state_ == RecState::Recording && spec_.mode == RecMode::Loop &&
                   tick_ >= spec_.startTick + spec_.lengthTicks) {
            finish(0);
        }
        break;
    default:
        break;
    }
    __atomic_store_n(&shownTick_, tick_, __ATOMIC_RELAXED);
    __atomic_store_n(&shownRunning_, static_cast<uint8_t>(running_ ? 1 : 0), __ATOMIC_RELAXED);
}

void Recorder::note(int channel, int note) {
    if (!running_) return;
    int32_t tick = tick_;
    if (!firstTick_ && tickFrames_ > 0 && sinceTick_ * 2 >= tickFrames_) ++tick;
    marks_.push({tick, static_cast<uint8_t>(channel), static_cast<uint8_t>(note)});
}

void Recorder::capture(const float* const* left, const float* const* right, int frames) {
    sinceTick_ += static_cast<uint32_t>(frames);
    if (pendingEnd_) flushEnd();
    if (!wantsTracks() || !ring_) return;

    const int bytes = spec_.bits / 8;
    const uint32_t section = static_cast<uint32_t>(frames) * 2u * static_cast<uint32_t>(bytes);
    const uint32_t payload = section * static_cast<uint32_t>(popcount(spec_.mask));
    const uint32_t need = (pendingGap_ ? kHeaderBytes : 0) + kHeaderBytes + payload;
    if (!ring_->reserve(need)) {
        // The card fell behind: count the hole, the writer fills it with silence.
        pendingGap_ += static_cast<uint32_t>(frames);
        __atomic_store_n(&dropped_, dropped_ + static_cast<uint32_t>(frames), __ATOMIC_RELAXED);
    } else {
        if (pendingGap_) {
            writeHeader(kRecGap, pendingGap_);
            pendingGap_ = 0;
        }
        RecBlock block = {kRecData, spec_.bits, static_cast<uint32_t>(frames), spec_.mask,
                          static_cast<uint32_t>(rate_ + 0.5f)};
        ring_->put(0, &block, kHeaderBytes);
        uint32_t offset = kHeaderBytes;
        static uint8_t pack[256 * 2 * 3];
        for (int t = 0; t < kRecTracks; ++t) {
            if (!(spec_.mask & (1u << t))) continue;
            const float* l = left[t];
            const float* r = right[t];
            uint8_t* p = pack;
            for (int done = 0; done < frames;) {
                const int n = frames - done < 256 ? frames - done : 256;
                p = pack;
                for (int i = 0; i < n; ++i) {
                    for (int c = 0; c < 2; ++c) {
                        const float* src = c == 0 ? l : r;
                        float s = src ? src[done + i] : 0.0f;
                        s = s > 1.0f ? 1.0f : (s < -1.0f ? -1.0f : s);
                        if (bytes == 3) {
                            const int32_t v = static_cast<int32_t>(s * 8388607.0f);
                            p[0] = static_cast<uint8_t>(v);
                            p[1] = static_cast<uint8_t>(v >> 8);
                            p[2] = static_cast<uint8_t>(v >> 16);
                            p += 3;
                        } else {
                            const int32_t v = static_cast<int32_t>(s * 32767.0f);
                            p[0] = static_cast<uint8_t>(v);
                            p[1] = static_cast<uint8_t>(v >> 8);
                            p += 2;
                        }
                    }
                }
                ring_->put(offset, pack, static_cast<uint32_t>(p - pack));
                offset += static_cast<uint32_t>(p - pack);
                done += n;
            }
        }
        ring_->commit(offset);
    }
    __atomic_store_n(&recorded_, recorded_ + static_cast<uint32_t>(frames), __ATOMIC_RELAXED);

    if (state_ == RecState::Tail) {
        if (tailLeft_ <= static_cast<uint32_t>(frames)) finish(0);
        else tailLeft_ -= static_cast<uint32_t>(frames);
    }
}

// ---------------------------------------------------------------- writer

RecordWriter::RecordWriter(FileStore* store, RecordRing* ring) : store_(store), ring_(ring) {
    buffers_ = static_cast<uint8_t*>(malloc(static_cast<size_t>(kRecTracks) * kBufferBytes));
    for (int& h : handles_) h = -1;
    memset(names_, 0, sizeof names_);
}

RecordWriter::~RecordWriter() { free(buffers_); }

int RecordWriter::nextTake() {
    static FileInfo files[512];
    int best = take_;
    const int n = store_->list("rec", files, 512);
    for (int i = 0; i < n; ++i) {
        const char* name = files[i].name;
        if (strncmp(name, "take", 4) != 0) continue;
        int value = 0;
        for (int k = 4; name[k] >= '0' && name[k] <= '9'; ++k) value = value * 10 + (name[k] - '0');
        if (value > best) best = value;
    }
    // A full listing could miss one: never open an existing take.
    for (int take = best + 1;; ++take) {
        char path[40];
        appendNumber(append(path, "rec/take"), take, 3);
        append(path + strlen(path), "-master.wav");
        const int h = store_->open(path, false);
        if (h < 0) return take;
        store_->close(h);
    }
}

void RecordWriter::open(const RecBlock& block, const RecStartInfo& info) {
    if (active_) close(0);
    mask_ = block.mask;
    bytesPerSample_ = block.bits / 8;
    rate_ = block.rate;
    dataBytes_ = 0;
    sincePatch_ = 0;
    __atomic_store_n(&failed_, static_cast<uint8_t>(0), __ATOMIC_RELAXED);
    if (!store_ || !store_->ready() || !buffers_) {
        __atomic_store_n(&failed_, static_cast<uint8_t>(1), __ATOMIC_RELAXED);
        __atomic_store_n(&active_, static_cast<uint8_t>(1), __ATOMIC_RELAXED);
        return;
    }
    store_->makeDir("rec");
    const int take = nextTake();
    __atomic_store_n(&take_, take, __ATOMIC_RELAXED);
    uint8_t header[44];
    wavHeader(header, rate_, block.bits, 0);
    for (int t = 0; t < kRecTracks; ++t) {
        filled_[t] = 0;
        handles_[t] = -1;
        names_[t][0] = '\0';
        if (!(mask_ & (1u << t))) continue;
        char* p = appendNumber(append(names_[t], "rec/take"), take, 3);
        if (t == 0) {
            p = append(p, "-master");
        } else if (t == kRecFxTrack) {
            p = append(p, "-fx");
        } else {
            p = appendNumber(append(p, "-ch"), t, 2);
            p = append(p, "-");
            for (const char* c = info.codes[t - 1]; *c && p < names_[t] + 30; ++c) {
                const char ch = *c;
                *p++ = ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
            }
            *p = '\0';
        }
        append(p, ".wav");
        handles_[t] = store_->open(names_[t], true);
        if (handles_[t] < 0 || !store_->append(handles_[t], header, sizeof header)) {
            __atomic_store_n(&failed_, static_cast<uint8_t>(1), __ATOMIC_RELAXED);
        }
    }
    __atomic_store_n(&active_, static_cast<uint8_t>(1), __ATOMIC_RELAXED);
}

void RecordWriter::flush(int track) {
    if (filled_[track] == 0) return;
    if (handles_[track] >= 0 &&
        !store_->append(handles_[track], buffers_ + static_cast<size_t>(track) * kBufferBytes, filled_[track])) {
        __atomic_store_n(&failed_, static_cast<uint8_t>(1), __ATOMIC_RELAXED);
    }
    filled_[track] = 0;
}

void RecordWriter::patchHeaders() {
    uint8_t header[44];
    wavHeader(header, rate_, bytesPerSample_ * 8, dataBytes_);
    for (int t = 0; t < kRecTracks; ++t) {
        if (handles_[t] >= 0) store_->writeAt(handles_[t], 0, header, sizeof header);
    }
    sincePatch_ = 0;
}

void RecordWriter::close(uint32_t flags) {
    for (int t = 0; t < kRecTracks; ++t) flush(t);
    if (!(flags & kRecEndDiscard)) patchHeaders();
    for (int t = 0; t < kRecTracks; ++t) {
        if (handles_[t] >= 0) store_->close(handles_[t]);
        if ((flags & kRecEndDiscard) && names_[t][0]) store_->remove(names_[t]);
        handles_[t] = -1;
        names_[t][0] = '\0';
    }
    mask_ = 0;
    __atomic_store_n(&kept_, static_cast<uint8_t>((flags & kRecEndDiscard) ? 0 : 1), __ATOMIC_RELAXED);
    __atomic_store_n(&active_, static_cast<uint8_t>(0), __ATOMIC_RELAXED);
    __atomic_store_n(&finished_, finished_ + 1, __ATOMIC_RELAXED);
}

bool RecordWriter::service() {
    if (!ring_ || !ring_->ready()) return false;
    // A card write keeps the CPU until it is done (Circle waits in a busy
    // loop), so write little at a time and let the main loop run in between.
    uint32_t budget = 32u * 1024u;
    RecBlock block;
    while (budget > 0 && ring_->peek(&block, sizeof block)) {
        if (block.kind == kRecStart) {
            RecStartInfo info;
            if (ring_->used() < sizeof block + sizeof info) return false;
            ring_->read(&block, sizeof block);
            ring_->read(&info, sizeof info);
            open(block, info);
            continue;
        }
        if (block.kind == kRecEnd) {
            ring_->read(&block, sizeof block);
            if (active_) close(block.frames);
            continue;
        }
        const uint32_t section = block.frames * 2u * static_cast<uint32_t>(block.bits / 8);
        const bool gap = block.kind == kRecGap;
        const uint32_t payload = gap ? 0 : section * static_cast<uint32_t>(popcount(block.mask));
        if (ring_->used() < sizeof block + payload) return false;
        ring_->read(&block, sizeof block);
        for (int t = 0; t < kRecTracks; ++t) {
            if (!(block.mask & (1u << t))) continue;
            const bool keep = active_ && (mask_ & (1u << t)) && dataBytes_ < kMaxDataBytes;
            uint8_t* buf = buffers_ + static_cast<size_t>(t) * kBufferBytes;
            for (uint32_t left = section; left > 0;) {
                uint32_t n = kBufferBytes - filled_[t];
                if (n > left) n = left;
                if (gap) {
                    if (keep) memset(buf + filled_[t], 0, n);
                } else if (keep) {
                    ring_->read(buf + filled_[t], n);
                } else {
                    static uint8_t sink[4096];
                    n = n > sizeof sink ? static_cast<uint32_t>(sizeof sink) : n;
                    ring_->read(sink, n);
                }
                if (keep) {
                    filled_[t] += n;
                    if (filled_[t] == kBufferBytes) flush(t);
                }
                left -= n;
            }
        }
        if (active_) {
            dataBytes_ += section;
            sincePatch_ += section;
            // Every few seconds the sizes in the headers catch up, so a power
            // cut leaves files that open.
            if (sincePatch_ >= kPatchEveryBytes) {
                for (int t = 0; t < kRecTracks; ++t) flush(t);
                patchHeaders();
            }
        }
        budget = budget > payload + 64 ? budget - payload - 64 : 0;
    }
    return budget == 0;
}

// ---------------------------------------------------------------- loop detector

void LoopDetector::reset() {
    count_ = 0;
    windowStart_ = 0;
    indexed_ = false;
}

void LoopDetector::add(const NoteMark& mark) {
    if (mark.tick < 0) {
        reset();
        return;
    }
    if (count_ >= kCapacity) {
        const int keep = kCapacity / 2;
        memmove(events_, events_ + (count_ - keep), sizeof(Event) * static_cast<size_t>(keep));
        count_ = keep;
        // The oldest tick may have lost some of its notes, and checks look 1 tick around.
        windowStart_ = events_[0].tick + 2;
        indexed_ = false;
    }
    // Marks arrive in order; keep them sorted anyway.
    int i = count_++;
    const Event e = {mark.tick, static_cast<uint16_t>((mark.channel & 0x0F) << 7 | (mark.note & 0x7F))};
    while (i > 0 && events_[i - 1].tick > e.tick) {
        events_[i] = events_[i - 1];
        --i;
    }
    events_[i] = e;
    indexed_ = false;
}

void LoopDetector::buildIndex() {
    for (int s = 0; s < kSlots; ++s) slotTick_[s] = -1;
    for (int i = 0; i < count_; ++i) {
        uint32_t s = (static_cast<uint32_t>(events_[i].tick) * 2654435761u ^ events_[i].key) & (kSlots - 1);
        while (slotTick_[s] >= 0 && !(slotTick_[s] == events_[i].tick && slotKey_[s] == events_[i].key)) {
            s = (s + 1) & (kSlots - 1);
        }
        slotTick_[s] = events_[i].tick;
        slotKey_[s] = events_[i].key;
    }
    indexed_ = true;
}

bool LoopDetector::hasNear(int32_t tick, uint16_t key) const {
    for (int32_t t = tick - 1; t <= tick + 1; ++t) {
        if (t < 0) continue;
        uint32_t s = (static_cast<uint32_t>(t) * 2654435761u ^ key) & (kSlots - 1);
        while (slotTick_[s] >= 0) {
            if (slotTick_[s] == t && slotKey_[s] == key) return true;
            s = (s + 1) & (kSlots - 1);
        }
    }
    return false;
}

int32_t LoopDetector::detect(int32_t now) {
    if (count_ == 0) return 0;
    if (!indexed_) buildIndex();
    // Only the recent past counts: a period fits when the last two of them
    // (and at least the last two bars) hold the same notes. What was played
    // before, another pattern or a fill, doesn't matter.
    for (int steps = 1; steps <= kMaxSteps; ++steps) {
        const int32_t period = steps * kTicksPerStep;
        const int32_t span = 2 * period > 2 * kTicksPerBar ? 2 * period : 2 * kTicksPerBar;
        const int32_t from = now - span;
        if (from < windowStart_) break;
        int lo = 0, hi = count_;  // first event at or after `from`
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (events_[mid].tick < from) lo = mid + 1;
            else hi = mid;
        }
        bool any = false;
        bool repeats = true;
        for (int i = lo; i < count_ && repeats; ++i) {
            const Event& e = events_[i];
            if (e.tick >= now) break;
            any = true;
            // A partner 1 tick late may not have arrived at the very end.
            if (e.tick + period < now - 1 && !hasNear(e.tick + period, e.key)) repeats = false;
            else if (e.tick - period >= from && !hasNear(e.tick - period, e.key)) repeats = false;
        }
        if (!any) return 0;
        if (!repeats) continue;
        // Whole bars: a 12-step pattern against 16 steps loops after 3 bars.
        const int32_t stepsPerBar = kTicksPerBar / kTicksPerStep;
        const int32_t loopSteps = steps / gcd(steps, stepsPerBar) * stepsPerBar;
        const int32_t ticks = loopSteps * kTicksPerStep;
        return ticks <= kMaxLoopTicks ? ticks : 0;
    }
    return 0;
}

// ---------------------------------------------------------------- control

int RecordControl::lengthBars(int choice) {
    static const int kBars[kLengthChoices] = {0, 1, 2, 4, 8, 16, 32};
    return choice > 0 && choice < kLengthChoices ? kBars[choice] : 0;
}

void RecordControl::service() {
    NoteMark mark;
    NoteMarkQueue& marks = synth_.noteMarks();
    while (marks.pop(mark)) {
        if (mark.tick < 0) {
            detected_ = 0;
            checkedBar_ = -1;
        }
        detector_.add(mark);
    }
    const Recorder& rec = synth_.recorder();
    if (!rec.running()) return;
    const int32_t bar = rec.tick() / kTicksPerBar;
    if (bar != checkedBar_) {
        checkedBar_ = bar;
        detected_ = detector_.detect(bar * kTicksPerBar);
    }
}

RecState RecordControl::state() const { return synth_.recorder().state(); }

bool RecordControl::available() const { return writer_ != nullptr && synth_.recordReady(); }

int32_t RecordControl::loopTicks() const {
    if (length == kLenAuto) return detected_;
    return lengthBars(length) * kTicksPerBar;
}

uint32_t RecordControl::trackMaskNow() const {
    uint32_t mask = 1u;
    if (stems) {
        for (int ch = 0; ch < kChannels; ++ch) {
            if (synth_.machineOnChannel(ch) != kMachineNone) mask |= 1u << (ch + 1);
        }
        mask |= 1u << kRecFxTrack;
    }
    return mask;
}

const char* RecordControl::toggle() {
    const RecState st = state();
    if (st == RecState::Armed) {
        if (mode == RecMode::Take) {
            synth_.record(RecAction::StartNow, RecSpec());
            return "REC";
        }
        synth_.record(RecAction::Cancel, RecSpec());
        return "STOPPED";
    }
    if (st == RecState::Recording || st == RecState::Tail) {
        synth_.record(RecAction::Stop, RecSpec());
        return "STOPPED";
    }
    if (!available() || !writer_->ready()) return "NO SD";
    if (writer_->active()) return "BUSY";
    RecSpec spec;
    spec.mode = mode;
    spec.bits = bits;
    spec.mask = trackMaskNow();
    const Recorder& rec = synth_.recorder();
    if (mode == RecMode::Loop) {
        const int32_t length = loopTicks();
        if (length <= 0) return "NO LOOP";
        spec.lengthTicks = length;
        // The next loop start, after at least one whole loop has played, so
        // the tails of the last loop are in the first bar and it loops cleanly.
        spec.startTick = rec.running() ? ((rec.tick() + 2) / length + 1) * length : length;
        synth_.record(RecAction::Arm, spec);
        return "ARMED";
    }
    synth_.record(RecAction::Arm, spec);
    return rec.running() ? "REC" : "ARMED";
}
