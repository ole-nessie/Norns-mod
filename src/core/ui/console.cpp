#include "ui/console.h"

#include <string.h>

#include "machines.h"
#include "preset.h"
#include "storage.h"
#include "synth.h"
#include "ui/canvas.h"
#include "ui/console_files.h"

namespace {

constexpr int kMenuCount = 10;
const char* const kMenu[kMenuCount] = {"SET SAVE", "SET LOAD",  "KIT SAVE",  "KIT LOAD", "MACHINE",
                                       "FX",       "PROJ SAVE", "PROJ LOAD", "RECORD",   "NETWORK"};
constexpr int kMenuRows = 6;  // the rest scrolls
constexpr uint32_t kQuietMs = 3000;
constexpr uint32_t kForceMs = 30000;
// While the transport runs, a save waits for stop, or this long as a safety net.
constexpr uint32_t kPlayingForceMs = 300000;
constexpr uint32_t kNoticeMs = 900;
constexpr uint32_t kSaveHoldMs = 1000;
constexpr int kNameLen = 8;
const char kGlyphs[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";

}  // namespace

namespace console_files {

void twoDigits(int n, char* out) {
    if (n < 0) n = 0;
    if (n > 99) n = 99;
    out[0] = static_cast<char>('0' + n / 10);
    out[1] = static_cast<char>('0' + n % 10);
    out[2] = '\0';
}

void copyText(char* dst, int cap, const char* src) {
    int i = 0;
    while (src[i] && i < cap - 1) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

void fileName(char* out, const char* prefix, int slot) {
    char digits[3];
    twoDigits(slot, digits);
    int n = 0;
    for (int i = 0; prefix[i]; ++i) out[n++] = prefix[i];
    out[n++] = '_';
    out[n++] = digits[0];
    out[n++] = digits[1];
    const char* ext = ".bin";
    for (int i = 0; ext[i]; ++i) out[n++] = ext[i];
    out[n] = '\0';
}

// A project is about 19 KB, and ProjectData about 17 KB: both live here, not
// on the kernel stack. Only the main loop touches them.
ProjectData gProject;
uint8_t gProjectFile[kProjectBytes];

}  // namespace console_files

using namespace console_files;

void Console::send(const SynthCommand& command) { synth_.post(command); }

void Console::loadLibrary() {
    if (!cache_) return;
    for (int slot = 1; slot <= kSetSlots; ++slot) {
        cache_->setOk[slot - 1] = false;
        SetData& set = cache_->sets[slot - 1];
        char name[20];
        fileName(name, "set", slot);
        uint8_t buf[kPresetBytes];
        int len = 0;
        uint32_t seq = 0;
        cache_->setOk[slot - 1] = storage_->read(name, buf, kPresetBytes, &len) && decodeSet(buf, len, set, seq);
    }
    for (int slot = 1; slot <= kKitSlots; ++slot) {
        cache_->kitOk[slot - 1] = false;
        KitData& kit = cache_->kits[slot - 1];
        char name[20];
        fileName(name, "kit", slot);
        uint8_t buf[kPresetBytes];
        int len = 0;
        uint32_t seq = 0;
        cache_->kitOk[slot - 1] = storage_->read(name, buf, kPresetBytes, &len) && decodeKit(buf, len, kit, seq);
    }
    cache_->loaded = true;
}

void Console::loadStartup() {
    if (!storage_ || !storage_->ready()) return;
    loadLibrary();
    uint8_t buf[kPresetBytes];
    SetData best;
    uint32_t bestSeq = 0;
    bool found = false;
    const char* names[] = {"state_a.bin", "state_b.bin"};
    for (const char* name : names) {
        int len = 0;
        SetData set;
        uint32_t seq = 0;
        if (!storage_->read(name, buf, kPresetBytes, &len)) continue;
        if (!decodeSet(buf, len, set, seq)) continue;
        if (!found || seq >= bestSeq) {
            best = set;
            bestSeq = seq;
            found = true;
        }
    }
    if (!found) return;
    for (int ch = 0; ch < kChannels; ++ch) {
        kitCommands(ch, best.channels[ch], [this](const SynthCommand& c) { synth_.perform(c); });
    }
    for (int i = 0; i < kFxParams; ++i) {
        synth_.perform({SynthOp::SetFx, static_cast<uint8_t>(i), 0, best.fx[i]});
    }
    stateSequence_ = bestSeq;
}

void Console::arm(uint32_t nowMs) {
    seenSerial_ = synth_.editSerial();
    lastChangeMs_ = nowMs;
    lastWriteMs_ = nowMs;
    pending_ = false;
}

void Console::applySet(const SetData& set, bool focusFirst, bool withMaster) {
    for (int ch = 0; ch < kChannels; ++ch) applyKit(ch, set.channels[ch]);
    // Master volume and FOLW belong to the player, not the set: loading a set leaves them alone.
    // The autosave (loadStartup) still restores it.
    for (int i = 0; i < kFxParams; ++i) {
        if ((i == kFxMaster || i == kFxDrumFollow) && !withMaster) continue;
        send({SynthOp::SetFx, static_cast<uint8_t>(i), 0, set.fx[i]});
    }
    // Mutes are for the song playing now; a new set starts with every channel on.
    send({SynthOp::ClearMutes, 0, 0, 0});
    if (focusFirst) send({SynthOp::FocusChannel, 0, 0, 0});
}

template <class Sink>
void Console::kitCommands(int channel, const KitData& kit, Sink sink) {
    const uint8_t kind = machineKind(kit.machine);
    sink({SynthOp::SetMachine, static_cast<uint8_t>(channel), static_cast<int8_t>(kind), 0});
    if (kind == kMachineDrums) {
        // 16 pads are too many commands for the queue: they go in one piece.
        synth_.stagePads(channel, kit.pads);
        sink({SynthOp::LoadPads, static_cast<uint8_t>(channel), 0, 0});
    } else {
        for (int i = 0; i < kit.count && i < kMaxParams; ++i) {
            sink({SynthOp::SetParam, static_cast<uint8_t>(channel), static_cast<int8_t>(i), kit.values[i]});
        }
    }
    for (int s = 0; s < kMixSlots; ++s) {
        sink({SynthOp::SetMix, static_cast<uint8_t>(channel), static_cast<int8_t>(s), kit.mix[s]});
    }
}

void Console::applyKit(int channel, const KitData& kit) {
    kitCommands(channel, kit, [this](const SynthCommand& c) { send(c); });
}

void Console::applyPadKit(int channel, int pad, const KitData& kit) {
    // One drum kit onto one pad of a DRUMS channel: engine and its page.
    const int engine = drumEngineOf(machineKind(kit.machine));
    if (engine < 0 || pad < 0 || pad >= kDrumPads) return;
    const uint8_t at = static_cast<uint8_t>(channel + 16 * pad);
    send({SynthOp::SetPad, at, kPadEngineParam, static_cast<uint8_t>(engine)});
    for (int i = 0; i < kParamsPerPage; ++i) send({SynthOp::SetPad, at, static_cast<int8_t>(i), kit.values[i]});
}

void Console::captureSet(SetData& set) const {
    memset(&set, 0, sizeof set);
    memcpy(set.name, "STATE", 5);
    for (int ch = 0; ch < kChannels; ++ch) synth_.capture(ch, set.channels[ch]);
    synth_.captureFx(set.fx);
}

bool Console::readSet(int slot, SetData& set) {
    if (slot < 1 || slot > kSetSlots) return false;
    if (cache_ && cache_->loaded) {
        if (!cache_->setOk[slot - 1]) return false;
        set = cache_->sets[slot - 1];
        return true;
    }
    if (!storage_ || !storage_->ready()) return false;
    char name[20];
    fileName(name, "set", slot);
    uint8_t buf[kPresetBytes];
    int len = 0;
    uint32_t seq = 0;
    return storage_->read(name, buf, kPresetBytes, &len) && decodeSet(buf, len, set, seq);
}

bool Console::recallSet(int slot, SetData& set) { return readSet(slot, set) || factorySet(slot, set); }

void Console::clearSet(int slot) {
    if (!storage_ || slot < 1 || slot > kSetSlots) return;
    char name[20];
    fileName(name, "set", slot);
    storage_->write(name, gProjectFile, 0);
    if (cache_) cache_->setOk[slot - 1] = false;
    libraryDirty_ = true;
}

void Console::clearKit(int slot) {
    if (!storage_ || slot < 1 || slot > kKitSlots) return;
    char name[20];
    fileName(name, "kit", slot);
    storage_->write(name, gProjectFile, 0);
    if (cache_) cache_->kitOk[slot - 1] = false;
    libraryDirty_ = true;
}

bool Console::saveProject(int slot, const char* name) {
    ProjectData& p = gProject;
    captureSet(p.state);
    if (name) {
        memset(p.name, 0, sizeof p.name);
        copyText(p.name, sizeof p.name, name);
    } else {
        copyEditedName(p.name, sizeof p.name);
    }
    memcpy(p.state.name, p.name, sizeof p.name);
    for (int i = 0; i < kSetSlots; ++i) p.setOk[i] = readSet(i + 1, p.sets[i]);
    for (int i = 0; i < kKitSlots; ++i) p.kitOk[i] = readKit(i + 1, p.kits[i]);
    const int n = encodeProject(p, 1, gProjectFile, kProjectBytes);
    char file[20];
    fileName(file, "proj", slot);
    projectsDirty_ = true;
    return n > 0 && storage_->write(file, gProjectFile, n);
}

bool Console::loadProject(int slot) {
    char name[20];
    fileName(name, "proj", slot);
    int len = 0;
    uint32_t seq = 0;
    ProjectData& p = gProject;
    if (!storage_->read(name, gProjectFile, kProjectBytes, &len) || !decodeProject(gProjectFile, len, p, seq)) {
        return false;
    }
    // Sets and kits go onto the card, replacing what is there. A slot whose
    // contents already match is not rewritten.
    const bool cached = cache_ && cache_->loaded;
    for (int i = 0; i < kSetSlots; ++i) {
        if (cached && cache_->setOk[i] == p.setOk[i] &&
            (!p.setOk[i] || memcmp(&cache_->sets[i], &p.sets[i], sizeof(SetData)) == 0)) {
            continue;
        }
        if (p.setOk[i]) writeSet(i + 1, p.sets[i], 1);
        else clearSet(i + 1);
    }
    for (int i = 0; i < kKitSlots; ++i) {
        if (cached && cache_->kitOk[i] == p.kitOk[i] &&
            (!p.kitOk[i] || memcmp(&cache_->kits[i], &p.kits[i], sizeof(KitData)) == 0)) {
            continue;
        }
        if (p.kitOk[i]) writeKit(i + 1, p.kits[i], 1);
        else clearKit(i + 1);
    }
    applySet(p.state, true, true);
    libraryDirty_ = true;
    setSlot_ = 0;
    for (int ch = 0; ch < kChannels; ++ch) {
        synth_.setKitLabel(ch, "");
        kitSlot_[ch] = 0;
        kitKind_[ch] = machineKind(p.state.channels[ch].machine);
    }
    return true;
}

bool Console::readKit(int slot, KitData& kit) {
    if (slot < 1 || slot > kKitSlots) return false;
    if (cache_ && cache_->loaded) {
        if (!cache_->kitOk[slot - 1]) return false;
        kit = cache_->kits[slot - 1];
        return true;
    }
    if (!storage_ || !storage_->ready()) return false;
    char name[20];
    fileName(name, "kit", slot);
    uint8_t buf[kPresetBytes];
    int len = 0;
    uint32_t seq = 0;
    return storage_->read(name, buf, kPresetBytes, &len) && decodeKit(buf, len, kit, seq);
}

bool Console::recallKit(int slot, KitData& kit) {
    return readKit(slot, kit) || factoryKit(slot, kit);
}

bool Console::kitVisible(int channel, int slot, KitData* out) {
    KitData kit;
    if (channel < 0 || channel >= kChannels) return false;
    if (!recallKit(slot, kit) || !kit.machine[0]) return false;
    const uint8_t kind = synth_.machineOnChannel(channel);
    const uint8_t kitKind = machineKind(kit.machine);
    // A DRUMS channel also takes single drums, onto its selected pad.
    const bool fits = kind == kMachineNone || kitKind == kind || (kind == kMachineDrums && drumEngineOf(kitKind) >= 0);
    if (!fits) return false;
    if (out) *out = kit;
    return true;
}

int Console::firstKit() {
    const int channel = synth_.focusedChannel();
    for (int slot = 1; slot <= kKitSlots; ++slot) {
        if (kitVisible(channel, slot, nullptr)) return slot;
    }
    return 0;
}

int Console::nextKit(int channel, int slot, int direction) {
    const int step = direction > 0 ? 1 : -1;
    for (int i = 0; i < kKitSlots; ++i) {
        slot += step;
        if (slot > kKitSlots) slot = 1;
        if (slot < 1) slot = kKitSlots;
        if (kitVisible(channel, slot, nullptr)) return slot;
    }
    return 0;
}

bool Console::writeSet(int slot, const SetData& set, uint32_t sequence) {
    if (!storage_ || !storage_->ready()) return false;
    char name[20];
    fileName(name, "set", slot);
    uint8_t buf[kPresetBytes];
    const int n = encodeSet(set, sequence, buf, kPresetBytes);
    if (n <= 0 || !storage_->write(name, buf, n)) return false;
    if (cache_ && slot >= 1 && slot <= kSetSlots) {
        cache_->sets[slot - 1] = set;
        cache_->setOk[slot - 1] = true;
    }
    libraryDirty_ = true;
    return true;
}

bool Console::writeKit(int slot, const KitData& kit, uint32_t sequence) {
    if (!storage_ || !storage_->ready()) return false;
    char name[20];
    fileName(name, "kit", slot);
    uint8_t buf[kPresetBytes];
    const int n = encodeKit(kit, sequence, buf, kPresetBytes);
    if (n <= 0 || !storage_->write(name, buf, n)) return false;
    if (cache_ && slot >= 1 && slot <= kKitSlots) {
        cache_->kits[slot - 1] = kit;
        cache_->kitOk[slot - 1] = true;
    }
    libraryDirty_ = true;
    return true;
}

void Console::saveState() {
    if (!storage_ || !storage_->ready()) return;
    SetData set;
    captureSet(set);
    uint8_t buf[kPresetBytes];
    const uint32_t seq = stateSequence_ + 1;
    const int n = encodeSet(set, seq, buf, kPresetBytes);
    if (n <= 0) return;
    const char* name = (seq & 1u) ? "state_a.bin" : "state_b.bin";
    if (!storage_->write(name, buf, n)) return;
    stateSequence_ = seq;
}

void Console::refreshPreview() {
    preview_[0] = '\0';
    if (mode_ == Mode::SetLoad) {
        SetData set;
        copyText(preview_, sizeof preview_, recallSet(slot_, set) ? set.name : "EMPTY");
    } else if (mode_ == Mode::ProjLoad) {
        char name[20];
        fileName(name, "proj", slot_);
        int len = 0;
        char found[13] = {};
        const bool ok = storage_ && storage_->read(name, gProjectFile, kProjectBytes, &len) &&
                        projectName(gProjectFile, len, found);
        copyText(preview_, sizeof preview_, ok ? (found[0] ? found : "PROJECT") : "EMPTY");
    } else if (mode_ == Mode::KitLoad) {
        KitData kit;
        if (kitVisible(synth_.focusedChannel(), slot_, &kit)) {
            const char* label = (kit.name[0] && kit.name[0] != ' ') ? kit.name : machineName(machineKind(kit.machine));
            copyText(preview_, sizeof preview_, label);
        } else {
            copyText(preview_, sizeof preview_, "EMPTY");
        }
    }
}

void Console::loadSlotName() {
    namePos_ = 0;
    for (int i = 0; i < kNameLen; ++i) name_[i] = ' ';
    name_[kNameLen] = '\0';
    const char* found = nullptr;
    if (mode_ == Mode::SetSave) {
        SetData set;
        if (readSet(slot_, set) && set.name[0]) found = set.name;
    } else if (mode_ == Mode::KitSave) {
        KitData kit;
        if (readKit(slot_, kit) && kit.name[0] && kit.name[0] != ' ') found = kit.name;
    } else if (mode_ != Mode::ProjSave) {
        return;
    }
    char fallback[9];
    if (!found) {
        char digits[3];
        twoDigits(slot_, digits);
        const char* prefix = mode_ == Mode::KitSave ? "KIT " : mode_ == Mode::ProjSave ? "PROJ " : "SET ";
        int n = 0;
        for (; prefix[n]; ++n) fallback[n] = prefix[n];
        fallback[n++] = digits[0];
        fallback[n++] = digits[1];
        fallback[n] = '\0';
        found = fallback;
    }
    for (int i = 0; i < kNameLen && found[i]; ++i) name_[i] = found[i];
}

void Console::copyEditedName(char* dst, int cap) const {
    memset(dst, 0, cap);
    int end = kNameLen;
    while (end > 0 && name_[end - 1] == ' ') --end;
    if (end == 0) return;
    for (int i = 0; i < end && i < cap - 1; ++i) dst[i] = name_[i];
}

void Console::notify(const char* text, uint32_t nowMs) {
    int i = 0;
    for (; text[i] && i < 15; ++i) notice_[i] = text[i];
    notice_[i] = '\0';
    noticeUntilMs_ = nowMs + kNoticeMs;
    copyText(lastNotice_, sizeof lastNotice_, notice_);
    ++noticeCount_;
    back_ = mode_;
    mode_ = Mode::Notice;
    drawn_ = false;
}

void Console::enterSlot(Mode mode) {
    mode_ = mode;
    slot_ = 1;
    if (mode == Mode::KitLoad) {
        const int first = firstKit();
        if (first > 0) slot_ = first;
    }
    refreshPreview();
    loadSlotName();
    drawn_ = false;
}

void Console::confirm(uint32_t nowMs) {
    if (mode_ == Mode::Machine) {
        const int ch = synth_.focusedChannel();
        send({SynthOp::SetMachine, static_cast<uint8_t>(ch),
              static_cast<int8_t>(kMachineChoices[machineIndex_]), 0});
        synth_.setKitLabel(ch, "");
        kitSlot_[ch] = 0;
        kitKind_[ch] = kMachineChoices[machineIndex_];
        notify("MACHINE", nowMs);
        return;
    }
    if (mode_ == Mode::KitLoad) {
        KitData kit;
        memset(&kit, 0, sizeof kit);
        const int ch = synth_.focusedChannel();
        const uint8_t kind = synth_.machineOnChannel(ch);
        const bool found = kitVisible(ch, slot_, &kit);
        if (!found) {
            notify(!storage_ || !storage_->ready() ? "NO SD" : "EMPTY", nowMs);
            return;
        }
        if (kind == kMachineDrums && machineKind(kit.machine) != kMachineDrums) {
            applyPadKit(ch, synth_.drumsOn(ch)->selected(), kit);
            notify("LOADED PAD", nowMs);
            return;
        }
        applyKit(ch, kit);
        synth_.setKitLabel(ch, kit.name);
        kitSlot_[ch] = slot_;
        kitKind_[ch] = machineKind(kit.machine);
        notify("LOADED KIT", nowMs);
        return;
    }
    SetData builtIn;
    const bool demo = mode_ == Mode::SetLoad && factorySet(slot_, builtIn);
    if ((!storage_ || !storage_->ready()) && !demo) {
        notify("NO SD", nowMs);
        return;
    }
    char digits[3];
    twoDigits(slot_, digits);
    if (mode_ == Mode::SetSave || mode_ == Mode::SetLoad) {
        SetData set;
        if (mode_ == Mode::SetSave) {
            captureSet(set);
            copyEditedName(set.name, sizeof set.name);
            if (!set.name[0]) {
                char digits[3];
                twoDigits(slot_, digits);
                memcpy(set.name, "SET ", 4);
                set.name[4] = digits[0];
                set.name[5] = digits[1];
            }
            if (!writeSet(slot_, set, 1)) {
                notify("FAILED", nowMs);
                return;
            }
            char saved[] = "SAVED SET 00";
            saved[10] = digits[0];
            saved[11] = digits[1];
            setSlot_ = slot_;
            notify(saved, nowMs);
            return;
        }
        if (!recallSet(slot_, set)) {
            notify("EMPTY", nowMs);
            return;
        }
        applySet(set);
        setSlot_ = slot_;
        notify("LOADED SET", nowMs);
        return;
    }
    if (mode_ == Mode::ProjSave) {
        if (!saveProject(slot_)) {
            notify("FAILED", nowMs);
            return;
        }
        char saved[] = "SAVED PROJ 00";
        saved[11] = digits[0];
        saved[12] = digits[1];
        notify(saved, nowMs);
        return;
    }
    if (mode_ == Mode::ProjLoad) {
        notify(loadProject(slot_) ? "LOADED PROJ" : "EMPTY", nowMs);
        return;
    }
    if (mode_ == Mode::KitSave) {
        KitData kit;
        const int ch = synth_.focusedChannel();
        synth_.capture(ch, kit);
        copyEditedName(kit.name, sizeof kit.name);
        if (!kit.name[0]) {
            char digits[3];
            twoDigits(slot_, digits);
            memcpy(kit.name, "KIT ", 4);
            kit.name[4] = digits[0];
            kit.name[5] = digits[1];
        }
        if (!writeKit(slot_, kit, 1)) {
            notify("FAILED", nowMs);
            return;
        }
        notify("SAVED KIT", nowMs);
    }
}

void Console::handle(const PanelEvent& event, uint32_t nowMs) {
    if (mode_ == Mode::Notice) return;
    if (handlePages(event, nowMs)) return;
    const bool key = event.control == PanelControl::Key && event.delta > 0;
    const bool encoder = event.control == PanelControl::Encoder && event.delta != 0;
    if (!key && !encoder) return;

    if (mode_ == Mode::Play) {
        if (key && event.index == 0) {
            mode_ = Mode::Menu;
            drawn_ = false;
        } else if (key && event.index == 1) {
            send({SynthOp::MoveSlot, 0, -1, 0});
        } else if (key && event.index == 2) {
            send({SynthOp::MoveSlot, 0, 1, 0});
        } else if (encoder && event.index == 0) {
            int ch = synth_.focusedChannel() + (event.delta > 0 ? 1 : -1);
            if (ch < 0) ch = kChannels - 1;
            if (ch >= kChannels) ch = 0;
            send({SynthOp::FocusChannel, static_cast<uint8_t>(ch), 0, 0});
        } else if (encoder && event.index == 1) {
            send({SynthOp::PageDelta, 0, event.delta, 0});
        } else if (encoder && event.index == 2) {
            send({SynthOp::Nudge, static_cast<uint8_t>(synth_.focusedSlot()), event.delta, 0});
        }
        return;
    }

    if (key && event.index == 0) {
        mode_ = Mode::Play;
        drawn_ = false;
        return;
    }
    if (mode_ == Mode::Menu) {
        if (encoder && event.index == 1) {
            menuIndex_ = (menuIndex_ + (event.delta > 0 ? 1 : kMenuCount - 1)) % kMenuCount;
            drawn_ = false;
        } else if (key && event.index == 1) {
            mode_ = Mode::Play;
            drawn_ = false;
        } else if (key && event.index == 2) {
            if (menuIndex_ == 0) enterSlot(Mode::SetSave);
            else if (menuIndex_ == 1) enterSlot(Mode::SetLoad);
            else if (menuIndex_ == 2) enterSlot(Mode::KitSave);
            else if (menuIndex_ == 3) enterSlot(Mode::KitLoad);
            else if (menuIndex_ == 6) enterSlot(Mode::ProjSave);
            else if (menuIndex_ == 7) enterSlot(Mode::ProjLoad);
            else if (menuIndex_ == 8 || menuIndex_ == 9) {
                mode_ = menuIndex_ == 8 ? Mode::Record : Mode::Network;
                drawn_ = false;
            }
            else if (menuIndex_ == 5) {
                send({SynthOp::FocusFx, 1, 0, 0});
                mode_ = Mode::Play;
                drawn_ = false;
            } else {
                mode_ = Mode::Machine;
                const uint8_t kind = synth_.machineOnChannel(synth_.focusedChannel());
                machineIndex_ = 0;
                for (int i = 0; i < kMachineChoiceCount; ++i) {
                    if (kMachineChoices[i] == kind) machineIndex_ = i;
                }
                drawn_ = false;
            }
        }
        return;
    }

    if (key && event.index == 1) {
        mode_ = Mode::Menu;
        drawn_ = false;
        return;
    }

    const bool naming = mode_ == Mode::SetSave || mode_ == Mode::KitSave || mode_ == Mode::ProjSave;
    int limit = kSetSlots;
    if (mode_ == Mode::KitSave || mode_ == Mode::KitLoad) limit = kKitSlots;
    if (mode_ == Mode::ProjSave || mode_ == Mode::ProjLoad) limit = kProjectSlots;
    if (encoder && event.index == 0 && mode_ != Mode::Machine) {
        if (mode_ == Mode::KitLoad) {
            const int steps = event.delta > 0 ? event.delta : -event.delta;
            const int direction = event.delta > 0 ? 1 : -1;
            for (int i = 0; i < steps; ++i) {
                const int next = nextKit(synth_.focusedChannel(), slot_, direction);
                if (next <= 0) break;
                slot_ = next;
            }
        } else {
            slot_ += event.delta;
            while (slot_ < 1) slot_ += limit;
            while (slot_ > limit) slot_ -= limit;
        }
        refreshPreview();
        loadSlotName();
        drawn_ = false;
        return;
    }
    if (naming && encoder && event.index == 1) {
        namePos_ = (namePos_ + (event.delta > 0 ? 1 : kNameLen - 1)) % kNameLen;
        drawn_ = false;
        return;
    }
    if (naming && encoder && event.index == 2) {
        int count = 0;
        while (kGlyphs[count]) ++count;
        int index = 0;
        while (kGlyphs[index] && kGlyphs[index] != name_[namePos_]) ++index;
        if (index == count) index = 0;
        index = (index + event.delta) % count;
        if (index < 0) index += count;
        name_[namePos_] = kGlyphs[index];
        drawn_ = false;
        return;
    }
    if (encoder && event.index == 2 && mode_ == Mode::Machine) {
        const int count = kMachineChoiceCount;
        machineIndex_ = (machineIndex_ + (event.delta > 0 ? 1 : count - 1)) % count;
        drawn_ = false;
        return;
    }
    if (key && event.index == 2) confirm(nowMs);
}

void Console::applyEncoderKits() {
    for (int ch = 0; ch < kChannels; ++ch) {
        const int delta = synth_.takeKitDelta(ch);
        if (delta == 0) continue;
        const uint8_t kind = synth_.machineOnChannel(ch);
        if (kind != kitKind_[ch]) {
            kitKind_[ch] = kind;
            kitSlot_[ch] = 0;
        }
        int slot = kitSlot_[ch];
        int steps = delta > 0 ? delta : -delta;
        if (steps > 8) steps = 8;
        const int direction = delta > 0 ? 1 : -1;
        for (int i = 0; i < steps; ++i) {
            const int next = nextKit(ch, slot, direction);
            if (next <= 0) break;
            slot = next;
        }
        if (slot <= 0) continue;
        KitData kit;
        if (!recallKit(slot, kit)) continue;
        applyKit(ch, kit);
        send({SynthOp::FocusChannel, static_cast<uint8_t>(ch), 0, 0});
        synth_.setKitLabel(ch, kit.name);
        kitSlot_[ch] = slot;
        kitKind_[ch] = machineKind(kit.machine);
    }
}

void Console::servicePrograms() {
    bool served = false;
    const int setSlot = synth_.takeSetRequest();
    if (setSlot > 0) {
        served = true;
        SetData set;
        // Mid-song: keep the channel on screen where it is.
        if (recallSet(setSlot, set)) {
            applySet(set, false);
            setSlot_ = setSlot;
        }
    }
    stepSet(synth_.takeSetStep());
    for (int ch = 0; ch < kChannels; ++ch) {
        const int slot = synth_.takeKitRequest(ch);
        if (slot <= 0) continue;
        served = true;
        KitData kit;
        // Any kit, whatever machine the channel holds: the kit brings its machine.
        if (!recallKit(slot, kit) || !kit.machine[0]) continue;
        applyKit(ch, kit);
        synth_.setKitLabel(ch, kit.name);
        kitSlot_[ch] = slot;
        kitKind_[ch] = machineKind(kit.machine);
    }
    if (served) send({SynthOp::ProgramDone, 0, 0, 0});
}

void Console::stepSet(int steps) {
    if (steps == 0) return;
    const int direction = steps > 0 ? 1 : -1;
    // Before any set: forward starts at slot 1, back at slot 16.
    int slot = setSlot_ ? setSlot_ : (direction > 0 ? 0 : kSetSlots + 1);
    SetData set;
    for (int s = 0; s < (steps > 0 ? steps : -steps); ++s) {
        int found = 0;
        for (int i = 1; i <= kSetSlots && !found; ++i) {
            const int next = ((slot - 1 + direction * i) % kSetSlots + kSetSlots) % kSetSlots + 1;
            if (recallSet(next, set)) found = next;
        }
        if (!found) return;
        slot = found;
    }
    if (!recallSet(slot, set)) return;
    applySet(set, false);
    setSlot_ = slot;
    // "SET 03 DEMO" once the main loop next ticks.
    char text[16] = "SET 00 ";
    char digits[3];
    twoDigits(slot, digits);
    text[4] = digits[0];
    text[5] = digits[1];
    for (int i = 0; i < 8 && set.name[i]; ++i) text[7 + i] = set.name[i];
    copyText(pendingNotice_, sizeof pendingNotice_, text);
}

void Console::serviceSaveHold(uint32_t nowMs) {
    // Top pad 7 held for a second saves over the set loaded last.
    if (!synth_.held(kHoldSave)) {
        saveHeldSince_ = 0;
        saveHoldDone_ = false;
        return;
    }
    if (saveHeldSince_ == 0) saveHeldSince_ = nowMs ? nowMs : 1;
    if (saveHoldDone_ || nowMs - saveHeldSince_ < kSaveHoldMs) return;
    saveHoldDone_ = true;
    if (setSlot_ < 1) {
        notify("NO SET LOADED", nowMs);
        return;
    }
    SetData set;
    SetData old;
    captureSet(set);
    memset(set.name, 0, sizeof set.name);
    if (readSet(setSlot_, old) || factorySet(setSlot_, old)) memcpy(set.name, old.name, sizeof set.name);
    char digits[3];
    twoDigits(setSlot_, digits);
    if (!set.name[0]) {
        memcpy(set.name, "SET ", 4);
        set.name[4] = digits[0];
        set.name[5] = digits[1];
    }
    if (!writeSet(setSlot_, set, 1)) {
        notify(!storage_ || !storage_->ready() ? "NO SD" : "FAILED", nowMs);
        return;
    }
    char saved[] = "SAVED SET 00";
    saved[10] = digits[0];
    saved[11] = digits[1];
    notify(saved, nowMs);
}

void Console::tick(uint32_t nowMs, bool playing) {
    applyEncoderKits();
    if (mode_ == Mode::Notice && static_cast<int32_t>(noticeUntilMs_ - nowMs) <= 0) {
        mode_ = back_ == Mode::Play ? Mode::Play : Mode::Menu;
        drawn_ = false;
    }
    if (pendingNotice_[0] && mode_ != Mode::Notice) {
        notify(pendingNotice_, nowMs);
        pendingNotice_[0] = '\0';
    }
    serviceRecord(nowMs);
    serviceSaveHold(nowMs);
    serviceWeb(nowMs);
    const uint32_t serial = synth_.editSerial();
    if (serial != seenSerial_) {
        seenSerial_ = serial;
        lastChangeMs_ = nowMs;
        pending_ = true;
    }
    if (!pending_ || !storage_ || !storage_->ready()) return;
    const bool quiet = nowMs - lastChangeMs_ >= kQuietMs;
    const bool due = nowMs - lastWriteMs_ >= (playing ? kPlayingForceMs : kForceMs);
    if (playing ? !due : (!quiet && !due)) return;
    saveState();
    lastWriteMs_ = nowMs;
    if (quiet) pending_ = false;
}

bool Console::update(Canvas& canvas, uint32_t nowMs) {
    if (mode_ == Mode::Play) {
        drawn_ = false;
        return false;
    }
    if (mode_ == Mode::Notice && static_cast<int32_t>(noticeUntilMs_ - nowMs) <= 0) {
        mode_ = back_ == Mode::Play ? Mode::Play : Mode::Menu;
        drawn_ = false;
        if (mode_ == Mode::Play) return false;
    }
    if (mode_ == Mode::Record || mode_ == Mode::Network || mode_ == Mode::Firmware) {
        // Live pages: the take's time, the network coming up.
        drawPages(canvas, nowMs);
        return true;
    }
    if (drawn_) return false;
    draw(canvas);
    drawn_ = true;
    return true;
}

void Console::draw(Canvas& canvas) {
    canvas.clear();
    if (mode_ == Mode::Notice) {
        canvas.text(0, 28, notice_, 15);
        return;
    }
    if (mode_ == Mode::Menu) {
        canvas.text(0, 0, "MENU", 15);
        canvas.fillRect(0, 9, Canvas::kWidth, 1, 3);
        int first = menuIndex_ - (kMenuRows - 1);
        if (first < 0) first = 0;
        for (int i = first; i < kMenuCount && i < first + kMenuRows; ++i) {
            const int y = 11 + (i - first) * 8;
            if (i == menuIndex_) canvas.fillRect(0, y - 1, Canvas::kWidth, 8, 15);
            canvas.text(2, y, kMenu[i], i == menuIndex_ ? 0 : 12);
        }
        return;
    }

    const char* title = "MACHINE";
    if (mode_ == Mode::SetSave) title = "SET SAVE";
    else if (mode_ == Mode::SetLoad) title = "SET LOAD";
    else if (mode_ == Mode::KitSave) title = "KIT SAVE";
    else if (mode_ == Mode::KitLoad) title = "KIT LOAD";
    else if (mode_ == Mode::ProjSave) title = "PROJ SAVE";
    else if (mode_ == Mode::ProjLoad) title = "PROJ LOAD";
    canvas.text(0, 0, title, 15);
    canvas.fillRect(0, 9, Canvas::kWidth, 1, 3);

    if (mode_ == Mode::Machine) {
        char line[16];
        const int ch = synth_.focusedChannel() + 1;
        line[0] = 'C';
        line[1] = 'H';
        if (ch >= 10) {
            line[2] = static_cast<char>('0' + ch / 10);
            line[3] = static_cast<char>('0' + ch % 10);
            line[4] = '\0';
        } else {
            line[2] = static_cast<char>('0' + ch);
            line[3] = '\0';
        }
        canvas.text(0, 16, line, 15);
        canvas.text(0, 32, machineName(kMachineChoices[machineIndex_]), 15);
        drawKeys(canvas);
        return;
    }

    char slotText[12];
    char digits[3];
    twoDigits(slot_, digits);
    memcpy(slotText, "SLOT ", 5);
    slotText[5] = digits[0];
    slotText[6] = digits[1];
    slotText[7] = '\0';
    canvas.text(0, 16, slotText, 15);
    const bool naming = mode_ == Mode::SetSave || mode_ == Mode::KitSave || mode_ == Mode::ProjSave;
    if (naming) {
        for (int i = 0; i < kNameLen; ++i) {
            const int x = i * Canvas::kCharAdvance;
            char glyph[2] = {name_[i] == ' ' ? '_' : name_[i], '\0'};
            if (i == namePos_) canvas.fillRect(x, 31, Canvas::kCharAdvance, 9, 15);
            canvas.text(x, 32, glyph, i == namePos_ ? 0 : 15);
        }
    } else if (preview_[0]) {
        canvas.text(0, 32, preview_, 10);
    }
    drawKeys(canvas);
}

void Console::drawKeys(Canvas& canvas) {
    canvas.text(0, 52, "K2 BACK", 8);
    const char* ok = "K3 OK";
    canvas.text(Canvas::kWidth - Canvas::textWidth(ok), 52, ok, 8);
}
