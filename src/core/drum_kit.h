#pragma once

#include <stdint.h>

#include "analog_drum.h"
#include "fx.h"
#include "efm_drum.h"
#include "metal_voice.h"
#include "voice.h"

// DRUMS: a whole kit on one channel. Notes 36-51 (the BeatStep Pro's drum
// pads, bottom-left first) each play their own drum. A pad is one of three
// drum engines with its eight parameters, plus a pad page of its own.
// kDrumPads (16) and kDrumFirstNote (36) come from fx.h, shared with the drum map.
constexpr int kDrumEngines = 3;  // 808, EFM drum, METAL
constexpr int kPadParams = 8;
// Pad page, stored order: level, pan, velocity, choke group, then the sends.
enum PadParam { kPadLev, kPadPan, kPadVel, kPadChoke, kPadDly, kPadRev, kPadCho, kPadDrv };
constexpr int kChokeGroups = 3;
// The pads play their engines at the pitch the drum machines are tuned to.
constexpr uint8_t kDrumNote = 60;

// One pad as stored in a kit or set: engine 0 = 808, 1 = EFM drum, 2 = METAL.
struct DrumPad {
    uint8_t engine = 0;
    uint8_t values[kParamsPerPage] = {};
    uint8_t pad[kPadParams] = {};
};
constexpr int kDrumPadBytes = 1 + kParamsPerPage + kPadParams;

const char* drumEngineName(int engine);
// Machine kind of an engine (kMachine808, ...), and back; -1 when not a drum engine.
uint8_t drumEngineMachine(int engine);
int drumEngineOf(uint8_t machine);
// Pad page defaults: full level, centre, full velocity, no choke, no sends.
void defaultPadParams(uint8_t* pad);
// The kit a fresh DRUMS channel starts with: the twelve 808 factory drums,
// then four EFM drums, with the hats in one choke group.
void defaultDrumPads(DrumPad* pads);

// Where a DRUMS channel's sound goes: the synth's mix buses for one block.
struct DrumBus {
    float* dryL;
    float* dryR;
    float* send[4];  // delay, reverb, chorus, drive
    float* scratch;  // at least `frames` floats
};

class DrumKitVoice : public Voice {
public:
    // Page 1 is the selected pad's engine, page 2 its pad page.
    static constexpr int kParamCount = kParamsPerPage + kPadParams;

    const char* name() const override { return label_; }
    int paramCount() const override { return kParamCount; }
    const ParamInfo* params() const override;
    const char* pageName(int page) const override;
    const char* formatValue(int index, uint8_t value, char* buf) const override;

    void prepare(float sampleRate) override;
    // Edits the selected pad.
    void setParam(int index, uint8_t value) override;
    void noteOn(uint8_t note, float velocity) override;
    void noteOff(uint8_t note) override;
    void releaseAll() override;
    // Mono sum, for anything that treats this like a plain voice.
    void render(float* out, int frames) override;
    // Each pad with its own level, pan and sends. `gain` and the kit's pan
    // gains and sends come from the channel strip.
    void renderMix(const DrumBus& bus, int frames, float gain, float panL, float panR, const float* kitSends);

    int selected() const { return __atomic_load_n(&selected_, __ATOMIC_RELAXED); }
    void select(int pad);
    // Current value of parameter `index` (0-15) of the selected pad.
    uint8_t value(int index) const;
    // Engine change resets that pad's engine parameters to the engine's defaults.
    void setEngine(int pad, int engine);
    void setPadValue(int pad, int index, uint8_t value);  // 0-7 engine, 8-15 pad page
    void setPad(int pad, const DrumPad& data);
    void getPad(int pad, DrumPad& out) const;
    // A kit of 808s, the default on a fresh DRUMS channel.
    void reset();
    // Index of the selected engine's main tone parameter, for encoder 15.
    int toneParam() const;
    // Whether a pad made sound since the last call; for tests.
    bool padActive(int pad) const { return pad >= 0 && pad < kDrumPads && hits_[pad] > 0; }

private:
    Voice* engine(int pad);
    const Voice* engine(int pad) const;
    void applyPad(int pad);
    void updateLabel();

    AnalogDrum analog_[kDrumPads];
    EfmDrum efm_[kDrumPads];
    MetalVoice metal_[kDrumPads];
    DrumPad pads_[kDrumPads];
    // Derived per pad: dry gains and sends. Choke fades through chokeGain_.
    float level_[kDrumPads] = {};
    float padL_[kDrumPads] = {};
    float padR_[kDrumPads] = {};
    float send_[kDrumPads][4] = {};
    float chokeGain_[kDrumPads] = {};
    float chokeTarget_[kDrumPads] = {};
    uint32_t hits_[kDrumPads] = {};
    float chokeStep_ = 0.01f;
    int selected_ = 0;
    char label_[9] = "DRUMS";
};
