#include "drum_kit.h"

#include <string.h>

#include "machines.h"
#include "preset.h"

namespace {

const ParamInfo kPadPage[kPadParams] = {
    {"LEV", 127}, {"PAN", 64}, {"VEL", 127}, {"CHOK", 0},
    {"DLY", 0},   {"REV", 0},  {"CHO", 0},   {"DRV", 0},
};

const char* const kEngineNames[kDrumEngines] = {"808", "EFMD", "METL"};
const char* const kChokeNames[] = {"OFF", "1", "2", "3"};

// Engine page plus pad page, one table per engine, built on first use.
ParamInfo gTables[kDrumEngines][DrumKitVoice::kParamCount];
bool gTablesBuilt = false;

void buildTables() {
    if (gTablesBuilt) return;
    AnalogDrum analog;
    EfmDrum efm;
    MetalVoice metal;
    const Voice* engines[kDrumEngines] = {&analog, &efm, &metal};
    for (int e = 0; e < kDrumEngines; ++e) {
        for (int i = 0; i < kParamsPerPage; ++i) gTables[e][i] = engines[e]->params()[i];
        for (int i = 0; i < kPadParams; ++i) gTables[e][kParamsPerPage + i] = kPadPage[i];
    }
    gTablesBuilt = true;
}

int clampEngine(int engine) { return engine < 0 || engine >= kDrumEngines ? 0 : engine; }

// Default kit: the twelve 808 factory drums, then four EFM drums.
const int kDefaultKits[kDrumPads] = {17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 33, 35};
// Closed, open and pedal hats cut each other off.
const int kDefaultChoke[kDrumPads] = {0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};

}  // namespace

const char* drumEngineName(int engine) { return kEngineNames[clampEngine(engine)]; }

uint8_t drumEngineMachine(int engine) {
    const uint8_t kinds[kDrumEngines] = {kMachine808, kMachineEfmDrum, kMachineMetal};
    return kinds[clampEngine(engine)];
}

int drumEngineOf(uint8_t machine) {
    if (machine == kMachine808) return 0;
    if (machine == kMachineEfmDrum) return 1;
    if (machine == kMachineMetal) return 2;
    return -1;
}

void defaultPadParams(uint8_t* pad) {
    for (int i = 0; i < kPadParams; ++i) pad[i] = kPadPage[i].initial;
}

void defaultDrumPads(DrumPad* pads) {
    for (int p = 0; p < kDrumPads; ++p) {
        DrumPad pad;
        KitData kit;
        if (factoryKit(kDefaultKits[p], kit)) {
            const int engine = drumEngineOf(machineKind(kit.machine));
            pad.engine = static_cast<uint8_t>(engine < 0 ? 0 : engine);
            memcpy(pad.values, kit.values, kParamsPerPage);
        }
        defaultPadParams(pad.pad);
        pad.pad[kPadChoke] = static_cast<uint8_t>(kDefaultChoke[p]);
        pads[p] = pad;
    }
}

const ParamInfo* DrumKitVoice::params() const {
    return gTables[clampEngine(pads_[selected()].engine)];
}

const char* DrumKitVoice::pageName(int page) const {
    return page == 0 ? kEngineNames[clampEngine(pads_[selected()].engine)] : "PAD";
}

const char* DrumKitVoice::formatValue(int index, uint8_t value, char* buf) const {
    const int pad = selected();
    if (index < kParamsPerPage) return engine(pad)->formatValue(index, value, buf);
    switch (index - kParamsPerPage) {
        case kPadPan: {
            if (value == kPanCenter) return "C";
            int amount = static_cast<int>(value) - kPanCenter;
            char* p = buf;
            *p++ = amount < 0 ? 'L' : 'R';
            if (amount < 0) amount = -amount;
            if (amount >= 10) *p++ = static_cast<char>('0' + amount / 10);
            *p++ = static_cast<char>('0' + amount % 10);
            *p = '\0';
            return buf;
        }
        case kPadChoke: return kChokeNames[value > kChokeGroups ? kChokeGroups : value];
        default: return nullptr;
    }
}

void DrumKitVoice::prepare(float sampleRate) {
    buildTables();
    for (int p = 0; p < kDrumPads; ++p) {
        analog_[p].prepare(sampleRate);
        efm_[p].prepare(sampleRate);
        metal_[p].prepare(sampleRate);
    }
    // A choke fades out over about 5 ms instead of clicking.
    chokeStep_ = 1.0f / (0.005f * sampleRate);
    reset();
}

void DrumKitVoice::reset() {
    DrumPad pads[kDrumPads];
    defaultDrumPads(pads);
    for (int p = 0; p < kDrumPads; ++p) {
        setPad(p, pads[p]);
        chokeGain_[p] = 1.0f;
        chokeTarget_[p] = 1.0f;
        hits_[p] = 0;
    }
    select(0);
}

Voice* DrumKitVoice::engine(int pad) {
    const int e = clampEngine(pads_[pad].engine);
    if (e == 1) return &efm_[pad];
    if (e == 2) return &metal_[pad];
    return &analog_[pad];
}

const Voice* DrumKitVoice::engine(int pad) const {
    return const_cast<DrumKitVoice*>(this)->engine(pad);
}

void DrumKitVoice::select(int pad) {
    if (pad < 0 || pad >= kDrumPads) return;
    __atomic_store_n(&selected_, pad, __ATOMIC_RELAXED);
    updateLabel();
}

void DrumKitVoice::updateLabel() {
    // "P2 SD": pad number and the engine's model.
    const int pad = selected();
    char buf[8];
    const char* model = engine(pad)->formatValue(0, pads_[pad].values[0], buf);
    if (!model) model = drumEngineName(pads_[pad].engine);
    char label[9] = {};
    int n = 0;
    label[n++] = 'P';
    if (pad + 1 >= 10) label[n++] = '1';
    label[n++] = static_cast<char>('0' + (pad + 1) % 10);
    label[n++] = ' ';
    for (int i = 0; model[i] && n < 8; ++i) label[n++] = model[i];
    memcpy(label_, label, sizeof label_);
}

uint8_t DrumKitVoice::value(int index) const {
    const DrumPad& pad = pads_[selected()];
    if (index < 0 || index >= kParamCount) return 0;
    return index < kParamsPerPage ? pad.values[index] : pad.pad[index - kParamsPerPage];
}

void DrumKitVoice::setParam(int index, uint8_t value) { setPadValue(selected(), index, value); }

void DrumKitVoice::setPadValue(int pad, int index, uint8_t value) {
    if (pad < 0 || pad >= kDrumPads || index < 0 || index >= kParamCount) return;
    if (value > 127) value = 127;
    if (index < kParamsPerPage) {
        pads_[pad].values[index] = value;
        engine(pad)->setParam(index, value);
        if (index == 0 && pad == selected()) updateLabel();
        return;
    }
    const int slot = index - kParamsPerPage;
    if (slot == kPadChoke && value > kChokeGroups) value = kChokeGroups;
    pads_[pad].pad[slot] = value;
    applyPad(pad);
}

void DrumKitVoice::setEngine(int pad, int engineIndex) {
    if (pad < 0 || pad >= kDrumPads) return;
    engine(pad)->releaseAll();
    pads_[pad].engine = static_cast<uint8_t>(clampEngine(engineIndex));
    const ParamInfo* info = gTables[pads_[pad].engine];
    for (int i = 0; i < kParamsPerPage; ++i) setPadValue(pad, i, info[i].initial);
    if (pad == selected()) updateLabel();
}

void DrumKitVoice::setPad(int pad, const DrumPad& data) {
    if (pad < 0 || pad >= kDrumPads) return;
    pads_[pad].engine = static_cast<uint8_t>(clampEngine(data.engine));
    for (int i = 0; i < kParamsPerPage; ++i) setPadValue(pad, i, data.values[i]);
    for (int i = 0; i < kPadParams; ++i) setPadValue(pad, kParamsPerPage + i, data.pad[i]);
    if (pad == selected()) updateLabel();
}

void DrumKitVoice::getPad(int pad, DrumPad& out) const {
    if (pad < 0 || pad >= kDrumPads) return;
    out = pads_[pad];
}

void DrumKitVoice::applyPad(int pad) {
    const uint8_t* p = pads_[pad].pad;
    const float lev = p[kPadLev] / 127.0f;
    level_[pad] = lev * lev;
    panGains(p[kPadPan], &padL_[pad], &padR_[pad]);
    for (int s = 0; s < 4; ++s) send_[pad][s] = p[kPadDly + s] / 127.0f;
}

int DrumKitVoice::toneParam() const {
    // 808 TONE, EFM TONE, METAL COLR.
    const int tone[kDrumEngines] = {3, 4, 2};
    return tone[clampEngine(pads_[selected()].engine)];
}

void DrumKitVoice::noteOn(uint8_t note, float velocity) {
    const int pad = static_cast<int>(note) - kDrumFirstNote;
    if (pad < 0 || pad >= kDrumPads) return;
    const int group = pads_[pad].pad[kPadChoke];
    if (group > 0) {
        for (int other = 0; other < kDrumPads; ++other) {
            if (other != pad && pads_[other].pad[kPadChoke] == group) chokeTarget_[other] = 0.0f;
        }
    }
    chokeGain_[pad] = 1.0f;
    chokeTarget_[pad] = 1.0f;
    // VEL 127 follows the velocity fully; 0 plays every hit at full strength.
    const float depth = pads_[pad].pad[kPadVel] / 127.0f;
    engine(pad)->noteOn(kDrumNote, 1.0f - depth * (1.0f - velocity));
    ++hits_[pad];
}

void DrumKitVoice::noteOff(uint8_t note) {
    const int pad = static_cast<int>(note) - kDrumFirstNote;
    if (pad < 0 || pad >= kDrumPads) return;
    engine(pad)->noteOff(kDrumNote);
}

void DrumKitVoice::releaseAll() {
    for (int pad = 0; pad < kDrumPads; ++pad) engine(pad)->releaseAll();
}

void DrumKitVoice::render(float* out, int frames) {
    for (int pad = 0; pad < kDrumPads; ++pad) engine(pad)->render(out, frames);
}

void DrumKitVoice::renderMix(const DrumBus& bus, int frames, float gain, float panL, float panR,
                             const float* kitSends) {
    for (int pad = 0; pad < kDrumPads; ++pad) {
        float* s = bus.scratch;
        memset(s, 0, sizeof(float) * frames);
        engine(pad)->render(s, frames);
        const float dry = gain * level_[pad];
        const float l = dry * padL_[pad] * panL;
        const float r = dry * padR_[pad] * panR;
        float sends[4];
        for (int k = 0; k < 4; ++k) sends[k] = dry * (send_[pad][k] + kitSends[k]);
        float choke = chokeGain_[pad];
        const float target = chokeTarget_[pad];
        for (int i = 0; i < frames; ++i) {
            if (choke > target) {
                choke -= chokeStep_;
                if (choke < target) choke = target;
            }
            const float x = s[i] * choke;
            bus.dryL[i] += x * l;
            bus.dryR[i] += x * r;
            bus.send[0][i] += x * sends[0];
            bus.send[1][i] += x * sends[1];
            bus.send[2][i] += x * sends[2];
            bus.send[3][i] += x * sends[3];
        }
        chokeGain_[pad] = choke;
    }
}
