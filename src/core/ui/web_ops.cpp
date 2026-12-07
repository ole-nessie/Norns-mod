// The web editor's half of the console: edits from the page, applied on the
// main loop like panel edits, and the snapshot the page reads.

#include <string.h>

#include "machines.h"
#include "preset.h"
#include "storage.h"
#include "synth.h"
#include "ui/console.h"
#include "ui/console_files.h"
#include "web_bridge.h"

using namespace console_files;

namespace {

constexpr uint32_t kPublishMs = 100;
constexpr int kOpsPerPass = 32;

// The snapshot being built and the last one published: about 8 KB each.
WebSnapshot gNext;
WebSnapshot gPublished;
uint32_t gVersion = 0;
uint32_t gLibraryVersion = 0;

bool validMachine(uint8_t kind) {
    for (int i = 0; i < kMachineChoiceCount; ++i) {
        if (kMachineChoices[i] == kind) return true;
    }
    return false;
}

// The web name, or "SET 03" when it is empty.
void nameOrSlot(const char* name, const char* prefix, int slot, char* out, int cap) {
    memset(out, 0, cap);
    if (name && name[0]) {
        copyText(out, cap, name);
        return;
    }
    char digits[3];
    twoDigits(slot, digits);
    int n = 0;
    for (; prefix[n] && n < cap - 3; ++n) out[n] = prefix[n];
    out[n++] = digits[0];
    out[n++] = digits[1];
}

void slotText(const char* prefix, int slot, char* out16) {
    char digits[3];
    twoDigits(slot, digits);
    int n = 0;
    for (; prefix[n]; ++n) out16[n] = prefix[n];
    out16[n++] = digits[0];
    out16[n++] = digits[1];
    out16[n] = '\0';
}

}  // namespace

void Console::webNotice(const char* text, uint32_t nowMs) {
    // The norns shows it too, from the play screen or the menu; other pages
    // (RECORD, a save screen) are not interrupted.
    if (mode_ == Mode::Play || mode_ == Mode::Menu) {
        notify(text, nowMs);
    } else {
        copyText(lastNotice_, sizeof lastNotice_, text);
        ++noticeCount_;
    }
}

void Console::serviceWeb(uint32_t nowMs) {
    if (!web_) return;
    WebOp op;
    for (int i = 0; i < kOpsPerPass && web_->pop(op); ++i) applyWebOp(op, nowMs);
    if (static_cast<uint32_t>(nowMs - webPublishedMs_) >= kPublishMs) {
        webPublishedMs_ = nowMs;
        publishWeb(nowMs);
    }
}

bool Console::renameProject(int slot, const char* name) {
    char file[20];
    fileName(file, "proj", slot);
    int len = 0;
    uint32_t seq = 0;
    ProjectData& p = gProject;
    if (!storage_ || !storage_->read(file, gProjectFile, kProjectBytes, &len) ||
        !decodeProject(gProjectFile, len, p, seq)) {
        return false;
    }
    memset(p.name, 0, sizeof p.name);
    copyText(p.name, sizeof p.name, name);
    const int n = encodeProject(p, seq, gProjectFile, kProjectBytes);
    projectsDirty_ = true;
    return n > 0 && storage_->write(file, gProjectFile, n);
}

bool Console::importProject(int slot) {
    int len = 0;
    uint32_t seq = 0;
    if (!storage_ || !storage_->read(kWebImportFile, gProjectFile, kProjectBytes, &len)) return false;
    const bool ok = decodeProject(gProjectFile, len, gProject, seq);
    char file[20];
    fileName(file, "proj", slot);
    const bool written = ok && storage_->write(file, gProjectFile, len);
    storage_->write(kWebImportFile, gProjectFile, 0);
    projectsDirty_ = true;
    return written;
}

void Console::applyWebOp(const WebOp& op, uint32_t nowMs) {
    const int ch = op.a;
    const bool channelOk = ch < kChannels;
    const int slot = op.a;
    char text[16];
    const bool cardOk = storage_ && storage_->ready();
    switch (op.op) {
        case WebOpCode::Param:
            if (channelOk && op.b < kMaxParams) {
                send({SynthOp::SetParam, op.a, static_cast<int8_t>(op.b), op.c > 127 ? uint8_t{127} : op.c});
            }
            break;
        case WebOpCode::Machine:
            if (channelOk && validMachine(op.b)) {
                send({SynthOp::SetMachine, op.a, static_cast<int8_t>(op.b), 0});
                synth_.setKitLabel(ch, "");
                kitSlot_[ch] = 0;
                kitKind_[ch] = op.b;
            }
            break;
        case WebOpCode::Mix:
            if (channelOk && op.b < kMixSlots) {
                send({SynthOp::SetMix, op.a, static_cast<int8_t>(op.b), op.c > 127 ? uint8_t{127} : op.c});
            }
            break;
        case WebOpCode::Fx:
            if (op.a < kFxParams) send({SynthOp::SetFx, op.a, 0, op.c});
            break;
        case WebOpCode::Mute:
        case WebOpCode::Solo:
            if (channelOk) {
                send({SynthOp::SetMute, op.a, static_cast<int8_t>(op.op == WebOpCode::Solo ? 1 : 0),
                      static_cast<uint8_t>(op.c ? 1 : 0)});
            }
            break;
        case WebOpCode::PadSelect:
            if (channelOk && op.b < kDrumPads) send({SynthOp::SelectPad, op.a, static_cast<int8_t>(op.b), 0});
            break;
        case WebOpCode::PadParam:
            if (channelOk && op.b < kDrumPads && op.d < kParamsPerPage + kPadParams) {
                send({SynthOp::SetPad, static_cast<uint8_t>(ch + 16 * op.b), static_cast<int8_t>(op.d),
                      op.c > 127 ? uint8_t{127} : op.c});
            }
            break;
        case WebOpCode::PadEngine:
            if (channelOk && op.b < kDrumPads && op.c < kDrumEngines) {
                send({SynthOp::SetPad, static_cast<uint8_t>(ch + 16 * op.b), kPadEngineParam, op.c});
            }
            break;

        case WebOpCode::SetLoad: {
            SetData set;
            if (slot < 1 || slot > kSetSlots || !recallSet(slot, set)) {
                webNotice("EMPTY", nowMs);
                break;
            }
            applySet(set);
            setSlot_ = slot;
            webNotice("LOADED SET", nowMs);
            break;
        }
        case WebOpCode::SetSave: {
            if (slot < 1 || slot > kSetSlots) break;
            SetData set;
            captureSet(set);
            nameOrSlot(op.name, "SET ", slot, set.name, sizeof set.name);
            if (!cardOk || !writeSet(slot, set, 1)) {
                webNotice(cardOk ? "FAILED" : "NO SD", nowMs);
                break;
            }
            setSlot_ = slot;
            slotText("SAVED SET ", slot, text);
            webNotice(text, nowMs);
            break;
        }
        case WebOpCode::SetRename: {
            SetData set;
            if (slot < 1 || slot > kSetSlots || !recallSet(slot, set)) break;
            nameOrSlot(op.name, "SET ", slot, set.name, sizeof set.name);
            webNotice(cardOk && writeSet(slot, set, 1) ? "RENAMED" : "FAILED", nowMs);
            break;
        }
        case WebOpCode::SetClear:
            if (slot >= 1 && slot <= kSetSlots && cardOk) {
                clearSet(slot);
                webNotice("CLEARED", nowMs);
            }
            break;

        case WebOpCode::KitLoad: {
            const int target = op.b;
            KitData kit;
            if (target >= kChannels || slot < 1 || slot > kKitSlots || !recallKit(slot, kit) || !kit.machine[0]) {
                webNotice("EMPTY", nowMs);
                break;
            }
            const uint8_t kind = machineKind(kit.machine);
            if (synth_.machineOnChannel(target) == kMachineDrums && kind != kMachineDrums &&
                drumEngineOf(kind) >= 0) {
                if (const DrumKitVoice* drums = synth_.drumsOn(target)) {
                    applyPadKit(target, drums->selected(), kit);
                    webNotice("LOADED PAD", nowMs);
                }
                break;
            }
            applyKit(target, kit);
            synth_.setKitLabel(target, kit.name);
            kitSlot_[target] = slot;
            kitKind_[target] = kind;
            webNotice("LOADED KIT", nowMs);
            break;
        }
        case WebOpCode::KitSave: {
            if (slot < 1 || slot > kKitSlots || op.b >= kChannels) break;
            if (synth_.machineOnChannel(op.b) == kMachineNone) {
                webNotice("EMPTY CHAN", nowMs);
                break;
            }
            KitData kit;
            synth_.capture(op.b, kit);
            nameOrSlot(op.name, "KIT ", slot, kit.name, sizeof kit.name);
            if (!cardOk || !writeKit(slot, kit, 1)) {
                webNotice(cardOk ? "FAILED" : "NO SD", nowMs);
                break;
            }
            slotText("SAVED KIT ", slot, text);
            webNotice(text, nowMs);
            break;
        }
        case WebOpCode::KitRename: {
            KitData kit;
            if (slot < 1 || slot > kKitSlots || !recallKit(slot, kit)) break;
            nameOrSlot(op.name, "KIT ", slot, kit.name, sizeof kit.name);
            webNotice(cardOk && writeKit(slot, kit, 1) ? "RENAMED" : "FAILED", nowMs);
            break;
        }
        case WebOpCode::KitClear:
            if (slot >= 1 && slot <= kKitSlots && cardOk) {
                clearKit(slot);
                webNotice("CLEARED", nowMs);
            }
            break;

        case WebOpCode::ProjLoad:
            if (slot >= 1 && slot <= kProjectSlots) {
                webNotice(cardOk && loadProject(slot) ? "LOADED PROJ" : "EMPTY", nowMs);
            }
            break;
        case WebOpCode::ProjSave: {
            if (slot < 1 || slot > kProjectSlots) break;
            char name[12];
            nameOrSlot(op.name, "PROJ ", slot, name, sizeof name);
            if (!cardOk || !saveProject(slot, name)) {
                webNotice(cardOk ? "FAILED" : "NO SD", nowMs);
                break;
            }
            slotText("SAVED PROJ ", slot, text);
            webNotice(text, nowMs);
            break;
        }
        case WebOpCode::ProjRename: {
            if (slot < 1 || slot > kProjectSlots) break;
            char name[12];
            nameOrSlot(op.name, "PROJ ", slot, name, sizeof name);
            webNotice(cardOk && renameProject(slot, name) ? "RENAMED" : "FAILED", nowMs);
            break;
        }
        case WebOpCode::ProjClear:
            if (slot >= 1 && slot <= kProjectSlots && cardOk) {
                char file[20];
                fileName(file, "proj", slot);
                storage_->write(file, gProjectFile, 0);
                projectsDirty_ = true;
                webNotice("CLEARED", nowMs);
            }
            break;
        case WebOpCode::ProjImport:
            if (slot >= 1 && slot <= kProjectSlots) {
                webNotice(cardOk && importProject(slot) ? "IMPORTED" : "BAD FILE", nowMs);
            }
            break;
        case WebOpCode::None:
            break;
    }
}

void Console::publishWeb(uint32_t) {
    WebSnapshot& s = gNext;
    captureSet(s.now);
    s.muteMask = 0;
    s.soloMask = 0;
    for (int ch = 0; ch < kChannels; ++ch) {
        if (synth_.muted(ch)) s.muteMask |= 1u << ch;
        if (synth_.soloed(ch)) s.soloMask |= 1u << ch;
        const DrumKitVoice* drums = synth_.drumsOn(ch);
        s.selectedPad[ch] = static_cast<uint8_t>(drums ? drums->selected() : 0);
        memset(s.kitLabel[ch], 0, sizeof s.kitLabel[ch]);
        copyText(s.kitLabel[ch], sizeof s.kitLabel[ch], synth_.kitLabel(ch));
    }
    s.focus = static_cast<uint8_t>(synth_.focusedChannel());
    s.tempoTenths = synth_.tempoTenths();
    s.loadPercent = static_cast<uint8_t>(synth_.loadPercent() > 255 ? 255 : synth_.loadPercent());
    copyText(s.notice, sizeof s.notice, lastNotice_);
    s.noticeId = noticeCount_;

    if (libraryDirty_ || projectsDirty_) {
        if (libraryDirty_) {
            for (int i = 0; i < kSetSlots; ++i) {
                SetData set;
                memset(s.setNames[i], 0, sizeof s.setNames[i]);
                s.setState[i] = kSlotEmpty;
                if (readSet(i + 1, set)) s.setState[i] = kSlotSaved;
                else if (factorySet(i + 1, set)) s.setState[i] = kSlotFactory;
                if (s.setState[i] != kSlotEmpty) memcpy(s.setNames[i], set.name, sizeof s.setNames[i]);
            }
            for (int i = 0; i < kKitSlots; ++i) {
                KitData kit;
                memset(s.kitNames[i], 0, sizeof s.kitNames[i]);
                memset(s.kitMachines[i], 0, sizeof s.kitMachines[i]);
                s.kitState[i] = kSlotEmpty;
                if (readKit(i + 1, kit)) s.kitState[i] = kSlotSaved;
                else if (factoryKit(i + 1, kit)) s.kitState[i] = kSlotFactory;
                if (s.kitState[i] == kSlotEmpty) continue;
                memcpy(s.kitNames[i], kit.name, sizeof s.kitNames[i]);
                memcpy(s.kitMachines[i], kit.machine, sizeof s.kitMachines[i]);
            }
        }
        if (projectsDirty_) {
            for (int i = 0; i < kProjectSlots; ++i) {
                char file[20];
                fileName(file, "proj", i + 1);
                int len = 0;
                char found[13] = {};
                memset(s.projNames[i], 0, sizeof s.projNames[i]);
                const bool ok = storage_ && storage_->ready() &&
                                storage_->read(file, gProjectFile, kProjectBytes, &len) &&
                                projectName(gProjectFile, len, found);
                s.projState[i] = ok ? kSlotSaved : kSlotEmpty;
                if (ok) copyText(s.projNames[i], sizeof s.projNames[i], found[0] ? found : "PROJECT");
            }
        }
        libraryDirty_ = false;
        projectsDirty_ = false;
        s.libraryVersion = ++gLibraryVersion;
    }

    s.version = gPublished.version;
    if (memcmp(&s, &gPublished, sizeof s) == 0 && gVersion != 0) return;
    s.version = ++gVersion;
    gPublished = s;
    web_->publish(s);
}
