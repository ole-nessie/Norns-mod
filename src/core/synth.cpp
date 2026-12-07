#include "synth.h"

#include <math.h>
#include <string.h>

#include "controller.h"

namespace {
// Drum-mapped pads play their channel at the pitch the drum machines are tuned to.
constexpr uint8_t kDrumMapNote = 60;
}  // namespace

namespace {
// Recorded stems and effect returns for one render chunk. Static: the Pi
// keeps the synth on the kernel stack. One synth renders at a time.
float gStemL[kChannels][256];
float gStemR[kChannels][256];
float gReturnL[256];
float gReturnR[256];
}  // namespace

Synth::Synth(float sampleRate) : sampleRate_(sampleRate) {
    fxUnit_.prepare(sampleRate_);
    recorder_.setSampleRate(sampleRate_);
    for (int ch = 0; ch < kChannels; ++ch) {
        for (int s = 0; s < kMixSlots; ++s) mix_[ch][s] = kMixInit[s];
        panGains(kPanCenter, &panL_[ch], &panR_[ch]);
    }
    for (int i = 0; i < kFxParams; ++i) {
        fx_[i] = fxDefault(i);
        fxUnit_.setParam(i, fx_[i]);
    }
}

void Synth::addVoice(int midiChannel, Voice* voice) {
    voice->prepare(sampleRate_);
    VoiceView& view = views_[midiChannel];
    for (int i = 0; i < voice->paramCount(); ++i) view.values_[i] = voice->params()[i].initial;
    lastNote_[midiChannel] = 60;
    __atomic_store_n(&voices_[midiChannel], voice, __ATOMIC_RELAXED);
}

bool Synth::addQueue(MidiQueue* queue) {
    if (queueCount_ == kMaxQueues) return false;
    queues_[queueCount_++] = queue;
    return true;
}

bool Synth::post(const SynthCommand& command) { return commands_.push(command); }

void Synth::markEdited() {
    const uint32_t next = __atomic_load_n(&editSerial_, __ATOMIC_RELAXED) + 1;
    __atomic_store_n(&editSerial_, next, __ATOMIC_RELAXED);
}

int Synth::voicePages(int midiChannel) const {
    const Voice* voice = voiceOnChannel(midiChannel);
    if (!voice) return 0;
    return (voice->paramCount() + kParamsPerPage - 1) / kParamsPerPage;
}

int Synth::pageCount(int midiChannel) const {
    const Voice* voice = voices_[midiChannel];
    if (!voice) return 0;
    return (voice->paramCount() + kParamsPerPage - 1) / kParamsPerPage + 1;
}

void Synth::stepMachine(int delta) {
    if (delta == 0) return;
    constexpr int kCount = kMachineChoiceCount;
    const uint8_t* kChoices = kMachineChoices;
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    __atomic_store_n(&editingFx_, 0, __ATOMIC_RELAXED);
    const uint8_t kind = __atomic_load_n(&kind_[ch], __ATOMIC_RELAXED);
    if (kind == kMachineDrums) {
        // On a DRUMS channel encoder 5 picks the selected pad's engine.
        DrumKitVoice* kit = drums(ch);
        const int pad = kit->selected();
        DrumPad data;
        kit->getPad(pad, data);
        int engine = (data.engine + (delta > 0 ? 1 : kDrumEngines - 1)) % kDrumEngines;
        kit->setEngine(pad, engine);
        refreshDrumView(ch);
        bumpKitLabel(ch);
        markEdited();
        return;
    }
    int index = 0;
    for (int i = 0; i < kCount; ++i) {
        if (kChoices[i] == kind) index = i;
    }
    const int steps = delta > 0 ? delta : -delta;
    const int dir = delta > 0 ? 1 : -1;
    for (int n = 0; n < steps; ++n) {
        index += dir;
        if (index < 0) index = kCount - 1;
        if (index >= kCount) index = 0;
        if (kChoices[index] == kMachineDrums) --n;  // skipped: see kMachineChoices
    }
    installMachine(ch, kChoices[index]);
    bumpKitLabel(ch);
}

void Synth::addKitDelta(int midiChannel, int delta) {
    if (midiChannel < 0 || midiChannel >= kChannels || delta == 0) return;
    __atomic_fetch_add(&kitDelta_[midiChannel], delta, __ATOMIC_RELAXED);
}

int Synth::takeKitDelta(int midiChannel) {
    if (midiChannel < 0 || midiChannel >= kChannels) return 0;
    return __atomic_exchange_n(&kitDelta_[midiChannel], 0, __ATOMIC_RELAXED);
}

const char* Synth::kitLabel(int midiChannel) const {
    if (midiChannel < 0 || midiChannel >= kChannels) return "";
    if (kitShown_[midiChannel] != __atomic_load_n(&kitGen_[midiChannel], __ATOMIC_RELAXED)) return "";
    return kitLabel_[midiChannel];
}

void Synth::setKitLabel(int midiChannel, const char* name) {
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    char* dst = kitLabel_[midiChannel];
    int i = 0;
    if (name) {
        for (; i < 8 && name[i]; ++i) dst[i] = name[i];
    }
    while (i > 0 && dst[i - 1] == ' ') --i;
    dst[i] = '\0';
    kitShown_[midiChannel] = __atomic_load_n(&kitGen_[midiChannel], __ATOMIC_RELAXED);
}

void Synth::focusChannel(int midiChannel) {
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    __atomic_store_n(&editingFx_, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&focusedChannel_, midiChannel, __ATOMIC_RELAXED);
}

void Synth::focusPage(int page) {
    __atomic_store_n(&editingFx_, 0, __ATOMIC_RELAXED);
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    if (page < 0 || page >= pageCount(ch)) return;
    __atomic_store_n(&views_[ch].page_, page, __ATOMIC_RELAXED);
}

void Synth::focusFxPage(int page) {
    if (page < 0 || page >= kFxPages) return;
    __atomic_store_n(&fxPage_, page, __ATOMIC_RELAXED);
    __atomic_store_n(&editingFx_, 1, __ATOMIC_RELAXED);
}

void Synth::bumpKitLabel(int midiChannel) {
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    __atomic_fetch_add(&kitGen_[midiChannel], 1, __ATOMIC_RELAXED);
}

void Synth::touchParam(int midiChannel, int index, uint8_t value) {
    Voice* voice = voices_[midiChannel];
    if (!voice || index < 0 || index >= voice->paramCount()) return;
    voice->setParam(index, value);
    VoiceView& view = views_[midiChannel];
    __atomic_store_n(&view.values_[index], value, __ATOMIC_RELAXED);
    __atomic_store_n(&view.lastTouched_, index, __ATOMIC_RELAXED);
    __atomic_store_n(&view.page_, index / kParamsPerPage, __ATOMIC_RELAXED);
    __atomic_store_n(&focusedChannel_, midiChannel, __ATOMIC_RELAXED);
    bumpKitLabel(midiChannel);
    markEdited();
}

void Synth::writeParam(int midiChannel, int index, uint8_t value) {
    Voice* voice = voices_[midiChannel];
    if (!voice || index < 0 || index >= voice->paramCount()) return;
    voice->setParam(index, value);
    __atomic_store_n(&views_[midiChannel].values_[index], value, __ATOMIC_RELAXED);
    markEdited();
}

void Synth::installMachine(int midiChannel, uint8_t kind) {
    if (midiChannel < 0 || midiChannel >= kChannels || !pool_) return;
    if (__atomic_load_n(&kind_[midiChannel], __ATOMIC_RELAXED) == kind) return;
    Voice* voice = pool_->voice(midiChannel, kind);
    if (kind != kMachineNone && !voice) return;
    if (kind == kMachineDrums) {
        static_cast<DrumKitVoice*>(voice)->reset();
    } else if (voice) {
        const int count = voice->paramCount();
        for (int i = 0; i < count; ++i) {
            const uint8_t initial = voice->params()[i].initial;
            voice->setParam(i, initial);
            __atomic_store_n(&views_[midiChannel].values_[i], initial, __ATOMIC_RELAXED);
        }
    }
    __atomic_store_n(&voices_[midiChannel], voice, __ATOMIC_RELAXED);
    __atomic_store_n(&kind_[midiChannel], kind, __ATOMIC_RELAXED);
    __atomic_store_n(&views_[midiChannel].page_, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&views_[midiChannel].lastTouched_, -1, __ATOMIC_RELAXED);
    lastNote_[midiChannel] = 60;
    if (kind == kMachineDrums) refreshDrumView(midiChannel);
    markEdited();
}

DrumKitVoice* Synth::drums(int midiChannel) {
    if (midiChannel < 0 || midiChannel >= kChannels || kind_[midiChannel] != kMachineDrums) return nullptr;
    return static_cast<DrumKitVoice*>(voices_[midiChannel]);
}

const DrumKitVoice* Synth::drumsOn(int midiChannel) const {
    if (midiChannel < 0 || midiChannel >= kChannels) return nullptr;
    if (machineOnChannel(midiChannel) != kMachineDrums) return nullptr;
    return static_cast<const DrumKitVoice*>(voiceOnChannel(midiChannel));
}

void Synth::refreshDrumView(int midiChannel) {
    DrumKitVoice* kit = drums(midiChannel);
    if (!kit) return;
    for (int i = 0; i < DrumKitVoice::kParamCount; ++i) {
        __atomic_store_n(&views_[midiChannel].values_[i], kit->value(i), __ATOMIC_RELAXED);
    }
}

void Synth::stagePads(int midiChannel, const DrumPad* pads) {
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    uint32_t gen = __atomic_load_n(&stageGen_[midiChannel], __ATOMIC_RELAXED);
    __atomic_store_n(&stageGen_[midiChannel], gen + 1, __ATOMIC_RELEASE);  // odd: writing
    __atomic_thread_fence(__ATOMIC_RELEASE);
    memcpy(stagedPads_[midiChannel], pads, sizeof(DrumPad) * kDrumPads);
    __atomic_store_n(&stageGen_[midiChannel], gen + 2, __ATOMIC_RELEASE);
}

void Synth::loadStagedPads(int midiChannel) {
    DrumKitVoice* kit = drums(midiChannel);
    if (!kit) return;
    DrumPad copy[kDrumPads];
    const uint32_t before = __atomic_load_n(&stageGen_[midiChannel], __ATOMIC_ACQUIRE);
    if (before & 1u) {
        padsWanted_ |= 1u << midiChannel;
        return;
    }
    memcpy(copy, stagedPads_[midiChannel], sizeof copy);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&stageGen_[midiChannel], __ATOMIC_ACQUIRE) != before) {
        padsWanted_ |= 1u << midiChannel;  // written meanwhile: try again next block
        return;
    }
    padsWanted_ &= ~(1u << midiChannel);
    for (int pad = 0; pad < kDrumPads; ++pad) kit->setPad(pad, copy[pad]);
    refreshDrumView(midiChannel);
    markEdited();
}

void Synth::serviceStagedPads() {
    if (!padsWanted_) return;
    for (int ch = 0; ch < kChannels; ++ch) {
        if (padsWanted_ & (1u << ch)) loadStagedPads(ch);
    }
}

void Synth::selectPad(int midiChannel, int pad) {
    DrumKitVoice* kit = drums(midiChannel);
    if (!kit || pad < 0 || pad >= kDrumPads) return;
    kit->select(pad);
    refreshDrumView(midiChannel);
    bumpKitLabel(midiChannel);
}

void Synth::stepPad(int delta) {
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    DrumKitVoice* kit = drums(ch);
    if (!kit || delta == 0) return;
    __atomic_store_n(&editingFx_, 0, __ATOMIC_RELAXED);
    int pad = (kit->selected() + delta) % kDrumPads;
    if (pad < 0) pad += kDrumPads;
    selectPad(ch, pad);
}

bool Synth::audible(int midiChannel) const {
    if (midiChannel < 0 || midiChannel >= kChannels) return false;
    if (__atomic_load_n(&soloMask_, __ATOMIC_RELAXED)) return soloed(midiChannel);
    return !muted(midiChannel);
}

void Synth::toggleMute(int midiChannel) {
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    __atomic_fetch_xor(&muteMask_, 1u << midiChannel, __ATOMIC_RELAXED);
}

void Synth::toggleSolo(int midiChannel) {
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    __atomic_fetch_xor(&soloMask_, 1u << midiChannel, __ATOMIC_RELAXED);
}

void Synth::setMute(int midiChannel, bool solo, bool on) {
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    uint32_t& mask = solo ? soloMask_ : muteMask_;
    if (on) __atomic_fetch_or(&mask, 1u << midiChannel, __ATOMIC_RELAXED);
    else __atomic_fetch_and(&mask, ~(1u << midiChannel), __ATOMIC_RELAXED);
}

void Synth::clearMutes() {
    __atomic_store_n(&muteMask_, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&soloMask_, 0u, __ATOMIC_RELAXED);
}

void Synth::setHold(HoldBit hold, bool on) {
    if (on) __atomic_fetch_or(&held_, static_cast<uint8_t>(hold), __ATOMIC_RELAXED);
    else __atomic_fetch_and(&held_, static_cast<uint8_t>(~hold), __ATOMIC_RELAXED);
}

void Synth::copyChannel(int from, int to) {
    if (from < 0 || from >= kChannels || to < 0 || to >= kChannels || from == to) return;
    const uint8_t kind = kind_[from];
    installMachine(to, kind);
    if (kind == kMachineDrums) {
        DrumKitVoice* src = drums(from);
        DrumKitVoice* dst = drums(to);
        DrumPad pad;
        for (int p = 0; p < kDrumPads; ++p) {
            src->getPad(p, pad);
            dst->setPad(p, pad);
        }
        dst->select(src->selected());
        refreshDrumView(to);
    } else if (voices_[to]) {
        for (int i = 0; i < voices_[to]->paramCount(); ++i) writeParam(to, i, views_[from].values_[i]);
    }
    for (int s = 0; s < kMixSlots; ++s) __atomic_store_n(&mix_[to][s], mix_[from][s], __ATOMIC_RELAXED);
    bumpKitLabel(to);
    markEdited();
    focusChannel(to);
}

void Synth::nudgeStrip(int storeIndex, int delta) {
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    const Voice* voice = voices_[ch];
    if (!voice || delta == 0 || storeIndex < 0 || storeIndex >= kMixSlots) return;
    __atomic_store_n(&editingFx_, 0, __ATOMIC_RELAXED);
    int screenSlot = 0;
    for (int i = 0; i < kMixSlots; ++i) {
        if (mixStoreIndex(i) == storeIndex) screenSlot = i;
    }
    const int mixPage = (voice->paramCount() + kParamsPerPage - 1) / kParamsPerPage;
    __atomic_store_n(&views_[ch].page_, mixPage, __ATOMIC_RELAXED);
    nudgeFocusedParam(screenSlot, delta);
}

void Synth::nudgeTone(int delta) {
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    const uint8_t kind = kind_[ch];
    if (!voices_[ch] || delta == 0) return;
    __atomic_store_n(&editingFx_, 0, __ATOMIC_RELAXED);
    int index = 0;
    switch (kind) {
        case kMachineSid: index = 16; break;    // BASE, the filter
        case kMachineMetal: index = 2; break;   // COLR
        case kMachineFm: index = 2; break;      // IDX
        case kMachine808: index = 3; break;     // TONE
        case kMachineEfmDrum: index = 4; break; // TONE
        case kMachineFm4: index = 1; break;     // FDBK
        case kMachine303: index = 1; break;     // CUT
        case kMachineChord: index = 3; break;   // WAVE
        case kMachineDrums: index = drums(ch)->toneParam(); break;
        default: index = 0; break;              // EFM BD: PTCH
    }
    int value = views_[ch].values_[index] + delta;
    if (value < 0) value = 0;
    if (value > 127) value = 127;
    touchParam(ch, index, static_cast<uint8_t>(value));
}

bool Synth::followHits() const {
    const uint8_t follow = fx_[kFxDrumFollow];
    const bool playing = __atomic_load_n(&playing_, __ATOMIC_RELAXED);
    if (__atomic_load_n(&editingFx_, __ATOMIC_RELAXED)) return false;
    return follow == kFollowAlways || (follow == kFollowStopped && !playing);
}

void Synth::moveSlot(int delta) {
    if (delta == 0) return;
    if (__atomic_load_n(&editingFx_, __ATOMIC_RELAXED)) {
        const int page = __atomic_load_n(&fxPage_, __ATOMIC_RELAXED);
        const int count = fxSlots(page);
        int slot = fxSlotOf(page, __atomic_load_n(&fxTouched_, __ATOMIC_RELAXED));
        if (slot < 0) slot = 0;
        slot += delta > 0 ? 1 : -1;
        if (slot < 0) slot = count - 1;
        if (slot >= count) slot = 0;
        __atomic_store_n(&fxTouched_, fxParamIndex(page, slot), __ATOMIC_RELAXED);
        return;
    }
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    Voice* voice = voices_[ch];
    if (!voice) return;
    const int voiceCount = voice->paramCount();
    const int mixPage = (voiceCount + kParamsPerPage - 1) / kParamsPerPage;
    if (views_[ch].page_ >= mixPage) {
        int slot = views_[ch].lastTouched_ - mixPage * kParamsPerPage;
        if (slot < 0 || slot >= kMixSlots) slot = 0;
        slot += delta > 0 ? 1 : -1;
        if (slot < 0) slot = kMixSlots - 1;
        if (slot >= kMixSlots) slot = 0;
        __atomic_store_n(&views_[ch].lastTouched_, mixPage * kParamsPerPage + slot, __ATOMIC_RELAXED);
        return;
    }
    const int count = voiceCount;
    int index = views_[ch].lastTouched_;
    if (index < 0 || index >= count) index = views_[ch].page_ * kParamsPerPage;
    const int step = delta > 0 ? 1 : -1;
    for (int n = 0; n < count; ++n) {
        index += step;
        if (index < 0) index = count - 1;
        if (index >= count) index = 0;
        if (voice->params()[index].name) break;
    }
    __atomic_store_n(&views_[ch].lastTouched_, index, __ATOMIC_RELAXED);
    __atomic_store_n(&views_[ch].page_, index / kParamsPerPage, __ATOMIC_RELAXED);
}

void Synth::perform(const SynthCommand& command) {
    switch (command.op) {
        case SynthOp::FocusChannel: focusChannel(command.a); break;
        case SynthOp::PageDelta:
            if (__atomic_load_n(&editingFx_, __ATOMIC_RELAXED)) {
                int page = __atomic_load_n(&fxPage_, __ATOMIC_RELAXED) + command.b;
                if (page < 0) page = 0;
                if (page >= kFxPages) page = kFxPages - 1;
                focusFxPage(page);
            } else {
                focusPage(focusedPage() + command.b);
            }
            break;
        case SynthOp::Nudge: nudgeFocusedParam(command.a, command.b); break;
        case SynthOp::MoveSlot: moveSlot(command.b); break;
        case SynthOp::SetMachine: installMachine(command.a, static_cast<uint8_t>(command.b)); break;
        case SynthOp::SetParam: writeParam(command.a, command.b, command.c); break;
        case SynthOp::SetMix: {
            const int ch = command.a;
            const int slot = command.b;
            if (ch >= 0 && ch < kChannels && slot >= 0 && slot < kMixSlots) {
                __atomic_store_n(&mix_[ch][slot], command.c, __ATOMIC_RELAXED);
                markEdited();
            }
            break;
        }
        case SynthOp::SetFx:
            if (command.a < kFxParams) {
                const uint8_t value = command.c > fxMax(command.a) ? fxMax(command.a) : command.c;
                __atomic_store_n(&fx_[command.a], value, __ATOMIC_RELAXED);
                fxUnit_.setParam(command.a, value);
                markEdited();
            }
            break;
        case SynthOp::ProgramDone:
            __atomic_store_n(&programPending_, 0, __ATOMIC_RELAXED);
            break;
        case SynthOp::FocusFx:
            __atomic_store_n(&editingFx_, command.a ? 1 : 0, __ATOMIC_RELAXED);
            if (command.a) __atomic_store_n(&fxPage_, 0, __ATOMIC_RELAXED);
            break;
        case SynthOp::SetPad: {
            const int ch = command.a % 16;
            const int pad = command.a / 16;
            DrumKitVoice* kit = drums(ch);
            if (!kit) break;
            if (command.b == kPadEngineParam) kit->setEngine(pad, command.c);
            else kit->setPadValue(pad, command.b, command.c);
            if (pad == kit->selected()) refreshDrumView(ch);
            markEdited();
            break;
        }
        case SynthOp::LoadPads: loadStagedPads(command.a); break;
        case SynthOp::SelectPad: selectPad(command.a, command.b); break;
        case SynthOp::ClearMutes: clearMutes(); break;
        case SynthOp::SetMute: setMute(command.a, command.b != 0, command.c != 0); break;
        case SynthOp::Record: {
            char codes[kChannels][5] = {};
            for (int ch = 0; ch < kChannels; ++ch) {
                const char* code = machineCode(kind_[ch]);
                for (int i = 0; i < 4 && code && code[i]; ++i) codes[ch][i] = code[i];
            }
            recorder_.perform(static_cast<RecAction>(command.a), recSpec_, codes);
            break;
        }
    }
}

bool Synth::record(RecAction action, const RecSpec& spec) {
    if (action == RecAction::Arm) recSpec_ = spec;
    return post({SynthOp::Record, static_cast<uint8_t>(action), 0, 0});
}

void Synth::capture(int midiChannel, KitData& out) const {
    memset(&out, 0, sizeof out);
    if (midiChannel < 0 || midiChannel >= kChannels) return;
    const uint8_t kind = __atomic_load_n(&kind_[midiChannel], __ATOMIC_RELAXED);
    const char* code = machineCode(kind);
    for (int i = 0; code[i] && i < 7; ++i) out.machine[i] = code[i];
    out.count = static_cast<uint8_t>(machineParamCount(kind));
    for (int i = 0; i < out.count; ++i) out.values[i] = views_[midiChannel].value(i);
    for (int s = 0; s < kMixSlots; ++s) out.mix[s] = mixValue(midiChannel, s);
    if (const DrumKitVoice* kit = drumsOn(midiChannel)) {
        for (int p = 0; p < kDrumPads; ++p) kit->getPad(p, out.pads[p]);
    }
}

void Synth::captureFx(uint8_t* dst) const {
    for (int i = 0; i < kFxParams; ++i) dst[i] = fxValue(i);
}

void Synth::reportLoad(float usedSeconds, float budgetSeconds) {
    if (budgetSeconds <= 0.0f) return;
    const float load = usedSeconds / budgetSeconds * 100.0f;
    // Falls about 50 percent points a second, so a short spike stays readable.
    loadHold_ -= 50.0f * budgetSeconds;
    if (load > loadHold_) loadHold_ = load;
    if (loadHold_ < 0.0f) loadHold_ = 0.0f;
    int shown = static_cast<int>(loadHold_ + 0.5f);
    if (shown > 999) shown = 999;
    __atomic_store_n(&loadPercent_, shown, __ATOMIC_RELAXED);
}

void Synth::requestSet(int slot) {
    if (slot < 1 || slot > kSetSlots) return;
    __atomic_store_n(&setRequest_, slot, __ATOMIC_RELAXED);
    __atomic_store_n(&programPending_, 1, __ATOMIC_RELAXED);
    programWaitFrames_ = 0;
}

void Synth::requestKit(int midiChannel, int slot) {
    if (midiChannel < 0 || midiChannel >= kChannels || slot < 1 || slot > kKitSlots) return;
    __atomic_store_n(&kitRequest_[midiChannel], slot, __ATOMIC_RELAXED);
    __atomic_store_n(&programPending_, 1, __ATOMIC_RELAXED);
    programWaitFrames_ = 0;
}

void Synth::nudgeMaster(int delta) {
    if (delta == 0) return;
    focusFxPage(kFxMasterPage);
    nudgeFocusedParam(0, delta);
}

void Synth::nudgeFocusedParam(int slot, int delta) {
    if (slot < 0 || slot >= kParamsPerPage || delta == 0) return;
    if (__atomic_load_n(&editingFx_, __ATOMIC_RELAXED)) {
        const int page = __atomic_load_n(&fxPage_, __ATOMIC_RELAXED);
        if (slot >= fxSlots(page)) return;
        const int index = fxParamIndex(page, slot);
        int value = __atomic_load_n(&fx_[index], __ATOMIC_RELAXED) + delta;
        if (value < 0) value = 0;
        if (value > fxMax(index)) value = fxMax(index);
        __atomic_store_n(&fx_[index], static_cast<uint8_t>(value), __ATOMIC_RELAXED);
        fxUnit_.setParam(index, static_cast<uint8_t>(value));
        __atomic_store_n(&fxTouched_, index, __ATOMIC_RELAXED);
        markEdited();
        return;
    }
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    const Voice* voice = voices_[ch];
    if (!voice) return;
    const int mixPage = (voice->paramCount() + kParamsPerPage - 1) / kParamsPerPage;
    if (views_[ch].page_ >= mixPage) {
        if (slot >= kMixSlots) return;
        const int index = mixStoreIndex(slot);
        int value = __atomic_load_n(&mix_[ch][index], __ATOMIC_RELAXED) + delta;
        if (value < 0) value = 0;
        if (value > 127) value = 127;
        __atomic_store_n(&mix_[ch][index], static_cast<uint8_t>(value), __ATOMIC_RELAXED);
        __atomic_store_n(&views_[ch].lastTouched_, mixPage * kParamsPerPage + slot, __ATOMIC_RELAXED);
        bumpKitLabel(ch);
        markEdited();
        return;
    }
    const int index = views_[ch].page_ * kParamsPerPage + slot;
    if (index >= voice->paramCount() || !voice->params()[index].name) return;
    int value = views_[ch].values_[index] + delta;
    if (value < 0) value = 0;
    if (value > 127) value = 127;
    touchParam(ch, index, static_cast<uint8_t>(value));
}

void Synth::audition(bool noteOn) {
    const int ch = __atomic_load_n(&focusedChannel_, __ATOMIC_RELAXED);
    Voice* voice = voices_[ch];
    if (!voice) return;
    const DrumKitVoice* kit = drumsOn(ch);
    const uint8_t note = kit ? static_cast<uint8_t>(kDrumFirstNote + kit->selected()) : lastNote_[ch];
    if (noteOn) {
        voice->noteOn(note, 1.0f);
        __atomic_store_n(&views_[ch].triggerCount_, views_[ch].triggerCount_ + 1, __ATOMIC_RELAXED);
    } else {
        voice->noteOff(note);
    }
}

void Synth::panic() {
    for (int ch = 0; ch < kChannels; ++ch) {
        if (voices_[ch]) voices_[ch]->releaseAll();
    }
}

void Synth::handle(const MidiMessage& msg) {
    if (msg.status >= 0xF0) {
        recorder_.clock(msg.status, msg.data1, msg.data2);
        return;
    }
    const uint32_t midi = __atomic_load_n(&midiCount_, __ATOMIC_RELAXED) + 1;
    __atomic_store_n(&midiCount_, midi, __ATOMIC_RELAXED);
    if (applyController(*this, msg)) return;

    int ch = msg.channel();
    if (ch < 0 || ch >= kChannels) return;
    if (msg.type() == 0xC0) {
        // Program 0 is kit 1. An empty channel takes a kit too.
        requestKit(ch, msg.data1 + 1);
        return;
    }
    uint8_t note = msg.data1;
    const bool isNote = msg.type() == 0x90 || msg.type() == 0x80;
    if (isNote && ch + 1 == fx_[kFxDrumIn]) {
        // Drum map: pad N plays channel PAD1 + N at the machine's own pitch.
        const int pad = note - kDrumFirstNote;
        if (pad < 0 || pad >= kDrumPads) return;
        ch = fx_[kFxDrumStart] + pad;
        if (ch >= kChannels) return;
        note = kDrumMapNote;
        // FOLW: a hit shows the drum's channel, ready for the encoders. An
        // open effect page stays put.
        if (msg.type() == 0x90 && msg.data2 > 0 && voices_[ch] && followHits()) focusChannel(ch);
    }
    Voice* voice = voices_[ch];
    if (!voice) return;
    VoiceView& view = views_[ch];

    if (msg.type() == 0x90 && msg.data2 > 0) {
        recorder_.note(msg.channel(), msg.data1);
        // FOLW on a DRUMS channel: the hit pad becomes the selected one.
        if (kind_[ch] == kMachineDrums && note >= kDrumFirstNote && note < kDrumFirstNote + kDrumPads &&
            followHits()) {
            focusChannel(ch);
            selectPad(ch, note - kDrumFirstNote);
        }
        lastNote_[ch] = note;
        voice->noteOn(note, msg.data2 / 127.0f);
        __atomic_store_n(&view.triggerCount_, view.triggerCount_ + 1, __ATOMIC_RELAXED);
    } else if (isNote) {
        voice->noteOff(note);
    } else if (msg.type() == 0xB0) {
        // All Sound Off and All Notes Off release held notes on every channel.
        if (msg.data1 == 120 || msg.data1 == 123) {
            panic();
            return;
        }
        const int index = msg.data1 - kFirstParamCc;
        if (index < 0 || index >= voice->paramCount()) return;
        touchParam(ch, index, msg.data2);
    }
}

void Synth::process(float* out, int frames, int channels, uint32_t nowUs) {
    SynthCommand command;
    serviceStagedPads();
    while (commands_.pop(command)) perform(command);

    // After a program change the rest of the MIDI waits for the new sound,
    // but never longer than 50 ms.
    if (programPending_) {
        programWaitFrames_ += frames;
        if (programWaitFrames_ > static_cast<int>(sampleRate_ * 0.05f)) {
            __atomic_store_n(&programPending_, 0, __ATOMIC_RELAXED);
        }
    }
    fxUnit_.setTempo(__atomic_load_n(&tempoTenths_, __ATOMIC_RELAXED) / 10.0f);

    // Gather this block's MIDI, each at the frame where it belongs: one block
    // after it arrived. Messages that waited longer (behind a program change)
    // play at the start.
    const uint32_t latencyUs = static_cast<uint32_t>(frames * 1000000.0f / sampleRate_);
    const float framesPerUs = sampleRate_ / 1000000.0f;
    int count = 0;
    MidiMessage msg;
    for (int q = 0; q < queueCount_ && !programPending_; ++q) {
        while (!programPending_ && count < kMaxEvents && queues_[q]->pop(msg)) {
            if (msg.type() == 0xC0) {
                // Program change: it holds everything after it until the new sound is in.
                handle(msg);
                break;
            }
            int at = 0;
            if (nowUs != 0 && msg.timeUs != 0) {
                const int32_t ahead = static_cast<int32_t>(msg.timeUs + latencyUs - nowUs);
                at = ahead <= 0 ? 0 : static_cast<int>(ahead * framesPerUs);
                if (at > frames - 1) at = frames - 1;
            }
            // Sorted by frame; equal frames keep their arrival order.
            int i = count++;
            while (i > 0 && events_[i - 1].at > at) {
                events_[i] = events_[i - 1];
                --i;
            }
            events_[i] = {msg, at};
        }
    }

    int pos = 0;
    for (int e = 0; e < count; ++e) {
        if (events_[e].at > pos) {
            render(out + pos * channels, events_[e].at - pos, channels);
            pos = events_[e].at;
        }
        handle(events_[e].msg);
    }
    if (pos < frames) render(out + pos * channels, frames - pos, channels);
}

void Synth::render(float* out, int frames, int channels) {
    int done = 0;
    while (done < frames) {
        const int n = frames - done < kBlock ? frames - done : kBlock;
        memset(dryL_, 0, sizeof(float) * n);
        memset(dryR_, 0, sizeof(float) * n);
        memset(sendD_, 0, sizeof(float) * n);
        memset(sendR_, 0, sizeof(float) * n);
        memset(sendC_, 0, sizeof(float) * n);
        memset(sendX_, 0, sizeof(float) * n);
        const bool tracks = recorder_.wantsTracks();
        const uint32_t trackMask = tracks ? recorder_.trackMask() : 0;
        for (int ch = 0; ch < kChannels; ++ch) {
            Voice* voice = voices_[ch];
            const bool stem = (trackMask >> (ch + 1)) & 1u;
            if (stem) {
                // The stem is what this channel adds to the dry bus.
                memcpy(gStemL[ch], dryL_, sizeof(float) * n);
                memcpy(gStemR[ch], dryR_, sizeof(float) * n);
            }
            renderChannel(ch, voice, n);
            if (stem) {
                for (int i = 0; i < n; ++i) {
                    gStemL[ch][i] = dryL_[i] - gStemL[ch][i];
                    gStemR[ch][i] = dryR_[i] - gStemR[ch][i];
                }
            }
        }
        const bool returns = (trackMask >> kRecFxTrack) & 1u;
        fxUnit_.process(dryL_, dryR_, sendD_, sendR_, sendC_, sendX_, left_, right_, n,
                        returns ? gReturnL : nullptr, returns ? gReturnR : nullptr);
        finishChunk(out, done, n, channels);
        done += n;
    }
}

void Synth::renderChannel(int ch, Voice* voice, int n) {
    if (!voice) return;
    if (!audible(ch)) {
        // Muted: keep the sound running so it comes back mid-note,
        // but add nothing. The effects tails ring out.
        memset(tmp_, 0, sizeof(float) * n);
        voice->render(tmp_, n);
        return;
    }
    if (kind_[ch] == kMachineDrums) {
        const float vol = __atomic_load_n(&mix_[ch][0], __ATOMIC_RELAXED) / 127.0f;
        float kitSends[4];
        for (int k = 0; k < 4; ++k) kitSends[k] = __atomic_load_n(&mix_[ch][1 + k], __ATOMIC_RELAXED) / 127.0f;
        float toL = 0.0f;
        float toR = 0.0f;
        panGains(__atomic_load_n(&mix_[ch][kMixPan], __ATOMIC_RELAXED), &toL, &toR);
        const DrumBus bus = {dryL_, dryR_, {sendD_, sendR_, sendC_, sendX_}, scratch_};
        static_cast<DrumKitVoice*>(voice)->renderMix(bus, n, vol * vol, toL, toR, kitSends);
        panL_[ch] = toL;
        panR_[ch] = toR;
        return;
    }
    memset(tmp_, 0, sizeof(float) * n);
    voice->render(tmp_, n);
    const float vol = __atomic_load_n(&mix_[ch][0], __ATOMIC_RELAXED) / 127.0f;
    const float gain = vol * vol;
    const float dly = gain * (__atomic_load_n(&mix_[ch][1], __ATOMIC_RELAXED) / 127.0f);
    const float rev = gain * (__atomic_load_n(&mix_[ch][2], __ATOMIC_RELAXED) / 127.0f);
    const float cho = gain * (__atomic_load_n(&mix_[ch][3], __ATOMIC_RELAXED) / 127.0f);
    const float drv = gain * (__atomic_load_n(&mix_[ch][4], __ATOMIC_RELAXED) / 127.0f);
    float toL = 0.0f;
    float toR = 0.0f;
    panGains(__atomic_load_n(&mix_[ch][kMixPan], __ATOMIC_RELAXED), &toL, &toR);
    float panL = panL_[ch];
    float panR = panR_[ch];
    const float stepL = (toL - panL) / n;
    const float stepR = (toR - panR) / n;
    panL_[ch] = toL;
    panR_[ch] = toR;
    for (int i = 0; i < n; ++i) {
        const float s = tmp_[i];
        panL += stepL;
        panR += stepR;
        dryL_[i] += s * gain * panL;
        dryR_[i] += s * gain * panR;
        sendD_[i] += s * dly;
        sendR_[i] += s * rev;
        sendC_[i] += s * cho;
        sendX_[i] += s * drv;
    }
}

void Synth::finishChunk(float* out, int done, int n, int channels) {
    {
        // Peak hold, falling 20 dB a second.
        const float floor = fxUnit_.limitFloor();
        const float db = floor < 0.9999f ? -20.0f * log10f(floor) : 0.0f;
        limitHold_ -= 20.0f * n / sampleRate_;
        if (db > limitHold_) limitHold_ = db;
        if (limitHold_ < 0.0f) limitHold_ = 0.0f;
        __atomic_store_n(&limitTenths_, static_cast<int>(limitHold_ * 10.0f + 0.5f), __ATOMIC_RELAXED);
    }
    for (int i = 0; i < n; ++i) {
        float l = left_[i];
        float r = right_[i];
        l = l > 1.0f ? 1.0f : (l < -1.0f ? -1.0f : l);
        r = r > 1.0f ? 1.0f : (r < -1.0f ? -1.0f : r);
        left_[i] = l;
        right_[i] = r;
        float* frame = out + (done + i) * channels;
        if (channels <= 1) {
            frame[0] = 0.5f * (l + r);
        } else {
            frame[0] = l;
            frame[1] = r;
            for (int c = 2; c < channels; ++c) frame[c] = 0.5f * (l + r);
        }
    }
    // The recorder also counts the frames between clock ticks, so it runs
    // every chunk, recording or not.
    const float* lefts[kRecTracks] = {left_};
    const float* rights[kRecTracks] = {right_};
    if (recorder_.wantsTracks()) {
        const uint32_t mask = recorder_.trackMask();
        for (int ch = 0; ch < kChannels; ++ch) {
            if (!((mask >> (ch + 1)) & 1u)) continue;
            lefts[ch + 1] = gStemL[ch];
            rights[ch + 1] = gStemR[ch];
        }
        if ((mask >> kRecFxTrack) & 1u) {
            lefts[kRecFxTrack] = gReturnL;
            rights[kRecFxTrack] = gReturnR;
        }
    }
    recorder_.capture(lefts, rights, n);
}
