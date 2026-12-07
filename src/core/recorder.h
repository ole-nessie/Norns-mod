#pragma once

#include <stdint.h>

#include "machines.h"
#include "midi.h"
#include "storage.h"

// WAV recording: the master and, if asked, one stereo stem per channel plus
// the effect returns. The audio side packs samples into a byte ring
// (Recorder); a writer drains it to files (RecordWriter), on the Pi in a task
// of its own so a slow card never stalls the main loop. RecordControl is the
// main-thread side: settings, loop length, start and stop.

constexpr int kRecTracks = kChannels + 2;  // 0 master, 1-15 the channels, 16 effects
constexpr int kRecFxTrack = kChannels + 1;
constexpr int32_t kTicksPerStep = 6;       // MIDI clock: 24 a quarter note
constexpr int32_t kTicksPerBar = 96;       // 4/4
constexpr int32_t kMaxLoopTicks = 64 * kTicksPerBar;
constexpr float kTakeTailSeconds = 2.0f;   // TAKE keeps recording after Stop

enum class RecMode : uint8_t { Loop = 0, Take = 1 };
enum class RecState : uint8_t { Idle = 0, Armed, Recording, Tail };
enum class RecAction : uint8_t { Arm = 1, StartNow, Stop, Cancel };

// What RecordControl asks the audio side for. Written before posting the
// Record command, read by the audio side when it performs it.
struct RecSpec {
    RecMode mode = RecMode::Loop;
    uint8_t bits = 24;
    uint32_t mask = 1;          // bit = track
    int32_t startTick = 0;      // Loop: clock position where it starts
    int32_t lengthTicks = 0;    // Loop: how long
};

// Single producer (audio), single consumer (writer). All or nothing writes.
class RecordRing {
public:
    // `bytes` is rounded down to a power of two. Call before audio starts.
    bool allocate(uint32_t bytes);
    void attach(uint8_t* buffer, uint32_t bytes);  // tests
    bool ready() const { return buf_ != nullptr; }
    uint32_t capacity() const { return size_; }
    uint32_t used() const;
    uint32_t space() const { return size_ - used(); }
    bool write(const void* data, uint32_t len);
    // Start of a write the producer fills in pieces, then commits.
    bool reserve(uint32_t len) const { return space() >= len; }
    void put(uint32_t offset, const void* data, uint32_t len);  // offset from the write position
    void commit(uint32_t len);
    bool peek(void* out, uint32_t len) const;
    bool read(void* out, uint32_t len);

private:
    uint8_t* buf_ = nullptr;
    uint32_t size_ = 0;
    uint32_t head_ = 0;  // producer
    uint32_t tail_ = 0;  // consumer
};

// Block header in the ring. A data block is followed by, for each track in
// the take's mask, frames x 2 samples of bits/8 bytes, little endian.
struct RecBlock {
    uint16_t kind;    // RecBlockKind
    uint16_t bits;
    uint32_t frames;  // data/gap: frames; end: flags
    uint32_t mask;
    uint32_t rate;
};
enum RecBlockKind : uint16_t { kRecStart = 1, kRecData, kRecGap, kRecEnd };
enum RecEndFlag : uint32_t { kRecEndShort = 1, kRecEndDiscard = 2 };
// A start block carries the machine code of each channel for the stem names.
struct RecStartInfo {
    char codes[kChannels][5];
};

// A note-on, placed on the clock: what the loop detector reads.
struct NoteMark {
    int32_t tick = 0;   // -1: transport started, forget the history
    uint8_t channel = 0;
    uint8_t note = 0;
};
using NoteMarkQueue = SpscQueue<NoteMark, 512>;  // drained every main-loop pass

// Audio side. Owned by the synth: it counts the clock, places notes on it and
// packs the recorded tracks into the ring.
class Recorder {
public:
    void setRing(RecordRing* ring) { ring_ = ring; }
    void setSampleRate(float rate) { rate_ = rate; }
    NoteMarkQueue& marks() { return marks_; }

    // Audio side.
    void perform(RecAction action, const RecSpec& spec, const char (*codes)[5]);
    void clock(uint8_t status, uint8_t data1, uint8_t data2);
    void note(int channel, int note);
    // Stems and the effect returns are worth computing.
    bool wantsTracks() const { return state_ == RecState::Recording || state_ == RecState::Tail; }
    uint32_t trackMask() const { return spec_.mask; }
    // After each rendered chunk. `tracks[t]` is a left/right pair or null.
    void capture(const float* const* left, const float* const* right, int frames);

    // Any thread.
    RecState state() const { return static_cast<RecState>(__atomic_load_n(&shownState_, __ATOMIC_RELAXED)); }
    uint32_t recordedFrames() const { return __atomic_load_n(&recorded_, __ATOMIC_RELAXED); }
    uint32_t droppedFrames() const { return __atomic_load_n(&dropped_, __ATOMIC_RELAXED); }
    int32_t tick() const { return __atomic_load_n(&shownTick_, __ATOMIC_RELAXED); }
    bool running() const { return __atomic_load_n(&shownRunning_, __ATOMIC_RELAXED) != 0; }
    int32_t loopStart() const { return __atomic_load_n(&shownStart_, __ATOMIC_RELAXED); }
    int32_t loopLength() const { return __atomic_load_n(&shownLength_, __ATOMIC_RELAXED); }

private:
    void setState(RecState state);
    void begin();
    void finish(uint32_t flags);
    void flushEnd();
    void writeHeader(uint16_t kind, uint32_t frames);

    RecordRing* ring_ = nullptr;
    float rate_ = 48000.0f;
    RecSpec spec_;
    RecState state_ = RecState::Idle;
    bool startOnClock_ = false;  // Take armed: the first clock after Start
    uint32_t tailLeft_ = 0;
    // Clock: position since Start, frames since the last tick.
    bool running_ = false;
    bool firstTick_ = false;
    int32_t tick_ = 0;
    uint32_t sinceTick_ = 0;
    uint32_t tickFrames_ = 0;
    uint32_t pendingGap_ = 0;
    uint32_t pendingEnd_ = 0;  // an end block that did not fit yet: flags | kEndWaiting
    static constexpr uint32_t kEndWaiting = 0x80000000u;
    NoteMarkQueue marks_;
    // Mirrors for other threads.
    uint8_t shownState_ = 0;
    uint8_t shownRunning_ = 0;
    int32_t shownTick_ = 0;
    int32_t shownStart_ = 0;
    int32_t shownLength_ = 0;
    uint32_t recorded_ = 0;
    uint32_t dropped_ = 0;
};

// Drains the ring to WAV files under rec/: takeNNN-master.wav,
// takeNNN-chCC-code.wav, takeNNN-fx.wav. 24- or 16-bit PCM.
class RecordWriter {
public:
    RecordWriter(FileStore* store, RecordRing* ring);
    ~RecordWriter();

    // Writes up to about 256 KB of what the ring holds. May block on the
    // card: on the Pi it runs in its own task. True when more is waiting, so
    // the caller can let the other tasks run and call again at once.
    bool service();

    bool ready() const { return store_ && store_->ready() && buffers_; }
    bool active() const { return __atomic_load_n(&active_, __ATOMIC_RELAXED) != 0; }
    int lastTake() const { return __atomic_load_n(&take_, __ATOMIC_RELAXED); }
    bool failed() const { return __atomic_load_n(&failed_, __ATOMIC_RELAXED) != 0; }
    bool lastKept() const { return __atomic_load_n(&kept_, __ATOMIC_RELAXED) != 0; }
    // Bumped when a take is finished (kept or discarded).
    uint32_t finishedCount() const { return __atomic_load_n(&finished_, __ATOMIC_RELAXED); }

    static constexpr uint32_t kBufferBytes = 64 * 1024;

private:
    void open(const RecBlock& block, const RecStartInfo& info);
    void close(uint32_t flags);
    void flush(int track);
    void patchHeaders();
    int nextTake();

    FileStore* store_;
    RecordRing* ring_;
    uint8_t* buffers_ = nullptr;  // kRecTracks x kBufferBytes
    uint32_t filled_[kRecTracks] = {};
    int handles_[kRecTracks];
    char names_[kRecTracks][40];
    uint32_t mask_ = 0;
    int bytesPerSample_ = 3;
    uint32_t rate_ = 48000;
    uint32_t dataBytes_ = 0;      // per track
    uint32_t sincePatch_ = 0;
    uint8_t active_ = 0;
    uint8_t failed_ = 0;
    uint8_t kept_ = 0;
    int take_ = 0;
    uint32_t finished_ = 0;
};

// Finds how long the pattern is from the notes since Start: the shortest
// period that repeats everything played, rounded up to whole bars.
class LoopDetector {
public:
    void reset();
    void add(const NoteMark& mark);
    // Loop length in ticks, or 0 when the notes don't repeat (yet). `now` is
    // the clock position; it needs two whole periods to say anything.
    int32_t detect(int32_t now);

    static constexpr int kCapacity = 8192;
    static constexpr int kMaxSteps = 256;

private:
    bool hasNear(int32_t tick, uint16_t key) const;
    void buildIndex();

    struct Event {
        int32_t tick;
        uint16_t key;
    };
    Event events_[kCapacity];
    int count_ = 0;
    // Full, it forgets the older half; it only checks back as far as it remembers.
    int32_t windowStart_ = 0;
    // Hash of (tick, key) for the check, rebuilt when events were added.
    static constexpr int kSlots = 16384;
    int32_t slotTick_[kSlots];
    uint16_t slotKey_[kSlots];
    bool indexed_ = false;
};

class Synth;

// Main thread. The REC page edits the settings; toggle() starts and stops.
// About 160 KB (the detector): give it static storage.
class RecordControl {
public:
    enum Length : uint8_t { kLenAuto = 0 };  // else bars: 1 2 4 8 16 32
    static constexpr int kLengthChoices = 7;
    static int lengthBars(int choice);

    RecordControl(Synth& synth, RecordWriter* writer) : synth_(synth), writer_(writer) {}

    // Every main-loop pass: reads the note marks and updates the loop length.
    void service();

    RecMode mode = RecMode::Loop;
    int length = kLenAuto;
    bool stems = false;
    uint8_t bits = 24;

    // REC pressed. Returns a word for the screen: "ARMED", "REC", "STOPPED",
    // "NO LOOP" (AUTO found none), "NO SD", "BUSY".
    const char* toggle();
    RecState state() const;
    bool available() const;
    // AUTO's answer, in ticks; 0 = not found.
    int32_t detected() const { return detected_; }
    // Ticks for the chosen length, AUTO included; 0 if AUTO has nothing.
    int32_t loopTicks() const;
    uint32_t trackMaskNow() const;
    const RecordWriter* writer() const { return writer_; }

private:
    Synth& synth_;
    RecordWriter* writer_;
    LoopDetector detector_;
    int32_t detected_ = 0;
    int32_t checkedBar_ = -1;
};

// Fills `out` (44 bytes) with a PCM WAV header.
void wavHeader(uint8_t* out, uint32_t rate, int bits, uint32_t dataBytes);
