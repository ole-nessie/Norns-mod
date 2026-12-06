#include "preset.h"

#include <string.h>

namespace {

// Version 2 adds master volume in the last FX byte. Version 1 wrote 0 there,
// which would mean silence, so a version 1 set loads the default instead.
constexpr uint16_t kVersion = 2;
constexpr uint16_t kVersionNoMaster = 1;
constexpr uint16_t kKindSet = 1;
constexpr uint16_t kKindKit = 2;
constexpr uint16_t kKindProject = 3;
constexpr int kKitVoiceBytes = 8 + 12 + 1 + kMaxParams;
constexpr int kMixBytes = kMixSlots;
constexpr int kKitBytes = kKitVoiceBytes + kMixBytes;
constexpr int kKitBytesV4 = kKitVoiceBytes + 4;
constexpr int kKitBytesV5 = kKitVoiceBytes + 5;  // before pan

uint32_t crc32(const uint8_t* data, int len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

void write16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

void write32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

uint16_t read16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

uint32_t read32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
}

bool isDrums(const KitData& kit) { return machineKind(kit.machine) == kMachineDrums; }

constexpr int kPadsBytes = kDrumPads * kDrumPadBytes;

void writePads(uint8_t* p, const DrumPad* pads) {
    for (int i = 0; i < kDrumPads; ++i, p += kDrumPadBytes) {
        p[0] = pads[i].engine;
        memcpy(p + 1, pads[i].values, kParamsPerPage);
        memcpy(p + 1 + kParamsPerPage, pads[i].pad, kPadParams);
    }
}

void readPads(const uint8_t* p, DrumPad* pads) {
    for (int i = 0; i < kDrumPads; ++i, p += kDrumPadBytes) {
        pads[i].engine = p[0] < kDrumEngines ? p[0] : 0;
        memcpy(pads[i].values, p + 1, kParamsPerPage);
        memcpy(pads[i].pad, p + 1 + kParamsPerPage, kPadParams);
    }
}

int writeKit(uint8_t* p, const KitData& kit) {
    memcpy(p, kit.machine, 8);
    memcpy(p + 8, kit.name, 12);
    p[20] = kit.count;
    memcpy(p + 21, kit.values, kMaxParams);
    memcpy(p + kKitVoiceBytes, kit.mix, kMixBytes);
    return kKitBytes;
}

void readKit(const uint8_t* p, KitData& kit, int mixBytes) {
    memset(&kit, 0, sizeof kit);
    memcpy(kit.machine, p, 8);
    memcpy(kit.name, p + 8, 12);
    kit.count = p[20];
    if (kit.count > kMaxParams) kit.count = kMaxParams;
    memcpy(kit.values, p + 21, kMaxParams);
    // Older files stop before the later strip bytes; those keep their defaults.
    memcpy(kit.mix, kMixInit, kMixSlots);
    if (mixBytes > kMixSlots) mixBytes = kMixSlots;
    if (mixBytes > 0) memcpy(kit.mix, p + kKitVoiceBytes, mixBytes);
}

// Header and CRC around a payload already at dst + 16.
int seal(uint16_t kind, int payloadLen, uint32_t sequence, uint8_t* dst) {
    memcpy(dst, "DRBX", 4);
    write16(dst + 4, kVersion);
    write16(dst + 6, kind);
    write32(dst + 8, sequence);
    // Payload length: low 16 bits, then the high 16 bits (0 below 64 KB, as
    // every file was before DRUMS kits).
    write16(dst + 12, static_cast<uint16_t>(payloadLen));
    write16(dst + 14, static_cast<uint16_t>(payloadLen >> 16));
    write32(dst + 16 + payloadLen, crc32(dst, 16 + payloadLen));
    return 16 + payloadLen + 4;
}

int encode(uint16_t kind, const uint8_t* payload, int payloadLen, uint32_t sequence, uint8_t* dst,
           int cap) {
    if (16 + payloadLen + 4 > cap) return 0;
    memcpy(dst + 16, payload, payloadLen);
    return seal(kind, payloadLen, sequence, dst);
}

bool decode(const uint8_t* src, int len, uint16_t expectKind, const uint8_t** payload, int* payloadLen,
            uint32_t* sequence, uint16_t* version) {
    if (len < 20 || memcmp(src, "DRBX", 4) != 0) return false;
    *version = read16(src + 4);
    if (*version != kVersion && *version != kVersionNoMaster) return false;
    if (read16(src + 6) != expectKind) return false;
    const int n = read16(src + 12) | (read16(src + 14) << 16);
    if (n < 0 || 16 + n + 4 != len) return false;
    if (read32(src + 16 + n) != crc32(src, 16 + n)) return false;
    *payload = src + 16;
    *payloadLen = n;
    *sequence = read32(src + 8);
    return true;
}

}  // namespace

// A set is the fixed part (name, 15 kits, FX), then for each DRUMS channel
// its channel number and its pads. Firmware from before DRUMS sees the extra
// bytes as a wrong size and rejects the set rather than misreading it.
int encodeSet(const SetData& set, uint32_t sequence, uint8_t* dst, int cap) {
    constexpr int kFixed = 12 + kChannels * kKitBytes + kFxParams;
    int n = kFixed;
    for (int i = 0; i < kChannels; ++i) {
        if (isDrums(set.channels[i])) n += 1 + kPadsBytes;
    }
    if (16 + n + 4 > cap) return 0;
    uint8_t* payload = dst + 16;
    memcpy(payload, set.name, 12);
    for (int i = 0; i < kChannels; ++i) writeKit(payload + 12 + i * kKitBytes, set.channels[i]);
    memcpy(payload + 12 + kChannels * kKitBytes, set.fx, kFxParams);
    uint8_t* p = payload + kFixed;
    for (int i = 0; i < kChannels; ++i) {
        if (!isDrums(set.channels[i])) continue;
        *p++ = static_cast<uint8_t>(i);
        writePads(p, set.channels[i].pads);
        p += kPadsBytes;
    }
    return seal(kKindSet, n, sequence, dst);
}

int encodeKit(const KitData& kit, uint32_t sequence, uint8_t* dst, int cap) {
    uint8_t payload[kKitBytes + kPadsBytes];
    writeKit(payload, kit);
    int n = kKitBytes;
    if (isDrums(kit)) {
        writePads(payload + kKitBytes, kit.pads);
        n += kPadsBytes;
    }
    return encode(kKindKit, payload, n, sequence, dst, cap);
}

bool decodeSet(const uint8_t* src, int len, SetData& set, uint32_t& sequence) {
    const uint8_t* payload = nullptr;
    int n = 0;
    uint16_t version = 0;
    if (!decode(src, len, kKindSet, &payload, &n, &sequence, &version)) return false;
    // 8- and 15-channel saves from before the channel strip still load, as do
    // sets with a shorter strip (before drive, before pan) or fewer FX bytes
    // (before master volume, delay sync and the drum map). Missing bytes keep their defaults.
    int channels = 0;
    int kitBytes = 0;
    int mixBytes = 0;
    int fxBytes = 0;
    // DRUMS pads after the current fixed part.
    constexpr int kFixed = 12 + kChannels * kKitBytes + kFxParams;
    int drumBlocks = 0;
    if (n > kFixed && (n - kFixed) % (1 + kPadsBytes) == 0) {
        drumBlocks = (n - kFixed) / (1 + kPadsBytes);
        n = kFixed;
    }
    if (n == 12 + 8 * kKitVoiceBytes) {
        channels = 8;
        kitBytes = kKitVoiceBytes;
    } else if (n == 12 + kChannels * kKitVoiceBytes) {
        channels = kChannels;
        kitBytes = kKitVoiceBytes;
    } else {
        const int stripSizes[] = {kMixBytes, 5, 4};
        const int fxSizes[] = {kFxParams, 19, 17, 16};
        for (int strip : stripSizes) {
            for (int fx : fxSizes) {
                if (channels == 0 && n == 12 + kChannels * (kKitVoiceBytes + strip) + fx) {
                    channels = kChannels;
                    kitBytes = kKitVoiceBytes + strip;
                    mixBytes = strip;
                    fxBytes = fx;
                }
            }
        }
    }
    if (channels == 0) return false;
    memset(&set, 0, sizeof set);
    for (int i = 0; i < kChannels; ++i) memcpy(set.channels[i].mix, kMixInit, kMixSlots);
    for (int i = 0; i < kFxParams; ++i) set.fx[i] = fxDefault(i);
    memcpy(set.name, payload, 12);
    for (int i = 0; i < channels; ++i) readKit(payload + 12 + i * kitBytes, set.channels[i], mixBytes);
    if (fxBytes > 0) memcpy(set.fx, payload + 12 + channels * kitBytes, fxBytes);
    if (version == kVersionNoMaster) set.fx[kFxMaster] = fxDefault(kFxMaster);
    const uint8_t* p = payload + kFixed;
    for (int b = 0; b < drumBlocks; ++b, p += 1 + kPadsBytes) {
        if (p[0] < kChannels) readPads(p + 1, set.channels[p[0]].pads);
    }
    return true;
}

bool decodeKit(const uint8_t* src, int len, KitData& kit, uint32_t& sequence) {
    const uint8_t* payload = nullptr;
    int n = 0;
    uint16_t version = 0;
    if (!decode(src, len, kKindKit, &payload, &n, &sequence, &version)) return false;
    int mixBytes = -1;
    if (n == kKitVoiceBytes) mixBytes = 0;
    else if (n == kKitBytesV4) mixBytes = 4;
    else if (n == kKitBytesV5) mixBytes = 5;
    else if (n == kKitBytes || n == kKitBytes + kPadsBytes) mixBytes = kMixBytes;
    if (mixBytes < 0) return false;
    readKit(payload, kit, mixBytes);
    if (n == kKitBytes + kPadsBytes) readPads(payload + kKitBytes, kit.pads);
    return true;
}

namespace {

struct FactoryDrum {
    const char* name;
    uint8_t values[8];
};

// Sophie factory pads, mapped onto METAL's eight parameters:
// MODL TUNE COLR METL FDBK SWEP DEC CRSH.
// Drive stays at the machine default; these knobs are the whole kit.
const FactoryDrum kFactory[16] = {
    {"KICK", {11, 51, 30, 10, 8, 99, 58, 0}},
    {"RIM", {75, 64, 97, 91, 43, 74, 29, 61}},
    {"SNARE", {75, 64, 66, 97, 23, 82, 54, 38}},
    {"CLAP", {53, 64, 107, 112, 53, 59, 48, 71}},
    {"SNARE 2", {32, 64, 80, 104, 36, 79, 47, 48}},
    {"LOW TOM", {11, 64, 30, 56, 20, 101, 68, 10}},
    {"CL HAT", {75, 64, 119, 124, 74, 64, 16, 66}},
    {"FL TOM", {11, 64, 39, 61, 25, 99, 71, 13}},
    {"PD HAT", {75, 64, 112, 119, 63, 65, 31, 58}},
    {"MID TOM", {11, 64, 48, 66, 28, 95, 64, 15}},
    {"OP HAT", {75, 64, 116, 122, 79, 61, 72, 53}},
    {"LM TOM", {11, 64, 57, 71, 32, 92, 61, 18}},
    {"HM TOM", {11, 64, 65, 76, 36, 90, 57, 20}},
    {"CRASH", {32, 64, 99, 117, 91, 56, 104, 36}},
    {"HI TOM", {11, 64, 74, 81, 38, 87, 53, 23}},
    {"RIDE", {53, 64, 88, 109, 84, 60, 95, 28}},
};

// 808 kits. MODL TUNE DEC TONE SNAP ATTK ACC VOL.
const FactoryDrum kAnalog[12] = {
    {"808 BD", {8, 64, 80, 48, 100, 80, 110, 108}},
    {"808 SD", {27, 64, 74, 78, 92, 70, 105, 100}},
    {"808 CH", {45, 68, 16, 88, 22, 55, 110, 110}},
    {"808 OH", {45, 62, 88, 80, 30, 45, 105, 100}},
    {"808 CP", {82, 64, 76, 80, 85, 95, 105, 100}},
    {"808 RS", {100, 70, 24, 72, 70, 110, 100, 96}},
    {"808 CB", {118, 64, 42, 90, 18, 55, 100, 100}},
    {"808 LT", {64, 42, 82, 52, 48, 55, 100, 104}},
    {"808 MT", {64, 64, 74, 60, 40, 48, 100, 104}},
    {"808 HT", {64, 92, 64, 70, 34, 42, 100, 104}},
    {"808 CY", {45, 48, 112, 64, 40, 35, 95, 96}},
    {"808 PH", {45, 66, 46, 84, 26, 50, 105, 104}},
};

// EFM drums. MODL TUNE DEC RAMP TONE NOIS MOD VOL.
const FactoryDrum kEfm[12] = {
    {"EFM BD", {0, 64, 84, 108, 28, 14, 42, 112}},
    {"EFM SD", {20, 68, 62, 70, 88, 110, 58, 108}},
    {"EFM LT", {40, 46, 80, 78, 36, 8, 28, 108}},
    {"EFM HT", {56, 84, 64, 60, 48, 8, 34, 108}},
    {"EFM CH", {72, 74, 22, 18, 108, 118, 96, 102}},
    {"EFM OH", {88, 66, 74, 16, 96, 116, 84, 100}},
    {"EFM CP", {104, 64, 58, 8, 72, 124, 18, 104}},
    {"EFM RS", {120, 76, 20, 24, 84, 36, 78, 104}},
    {"EFM BD2", {0, 36, 104, 118, 22, 8, 30, 114}},
    {"EFM SD2", {20, 88, 42, 90, 100, 96, 70, 106}},
    {"EFM MT", {40, 72, 70, 66, 44, 10, 32, 108}},
    {"EFM CY", {88, 58, 110, 12, 110, 120, 70, 98}},
};

}  // namespace

bool factoryKit(int slot, KitData& kit) {
    const FactoryDrum* drum = nullptr;
    const char* machine = nullptr;
    if (slot >= 1 && slot <= 16) {
        drum = &kFactory[slot - 1];
        machine = "METL";
    } else if (slot >= 17 && slot <= 28) {
        drum = &kAnalog[slot - 17];
        machine = "A808";
    } else if (slot >= 29 && slot <= 40) {
        drum = &kEfm[slot - 29];
        machine = "EFMD";
    } else {
        return false;
    }
    memset(&kit, 0, sizeof kit);
    memcpy(kit.mix, kMixInit, kMixSlots);
    for (int i = 0; machine[i] && i < 7; ++i) kit.machine[i] = machine[i];
    for (int i = 0; drum->name[i] && i < 11; ++i) kit.name[i] = drum->name[i];
    kit.count = 8;
    memcpy(kit.values, drum->values, 8);
    return true;
}

namespace {

// Demo sounds. SID: PW PWAD PWRS WAVE MOD MSRC MFRQ TUNE / ATK HOLD DEC REL DIST VOL - PORT /
// BASE WDTH HPQ LPQ ATK DEC BOFS WOFS. A saw lead with a slow pulse sweep and a little glide.
const uint8_t kDemoSid[24] = {64, 30, 0, 38, 0, 64, 64, 64, 0, 127, 70, 50, 64, 100, 64, 12,
                              0, 96, 0, 48, 0, 70, 64, 84};
// 303: WAVE CUT RESO ENV DEC ACC SLID VOL. Slides on overlapping notes.
const uint8_t kDemoAcid[8] = {18, 40, 92, 90, 54, 96, 30, 100};

// Pad page for the demo kit: LEV PAN VEL CHOK DLY REV CHO DRV, pads 1-16 in
// BeatStep Pro order (bottom-left first). The engines are the default kit.
const uint8_t kDemoPads[kDrumPads][kPadParams] = {
    {127, 64, 127, 0, 0, 0, 0, 10},   // 808 BD
    {120, 64, 127, 0, 0, 20, 0, 0},   // 808 SD
    {110, 74, 127, 1, 0, 0, 0, 0},    // 808 CH
    {105, 78, 127, 1, 0, 10, 0, 0},   // 808 OH
    {115, 58, 127, 0, 0, 30, 0, 0},   // 808 CP
    {110, 52, 127, 0, 15, 0, 0, 0},   // 808 RS
    {100, 76, 127, 0, 20, 0, 0, 0},   // 808 CB
    {120, 40, 127, 0, 0, 10, 0, 0},   // 808 LT
    {120, 64, 127, 0, 0, 10, 0, 0},   // 808 MT
    {120, 88, 127, 0, 0, 10, 0, 0},   // 808 HT
    {100, 48, 127, 0, 0, 20, 0, 0},   // 808 CY
    {110, 70, 127, 1, 0, 0, 0, 0},    // 808 PH
    {120, 64, 127, 0, 0, 0, 0, 10},   // EFM BD
    {115, 60, 127, 0, 0, 15, 0, 0},   // EFM SD
    {105, 70, 127, 0, 0, 0, 0, 0},    // EFM CH
    {110, 56, 127, 0, 10, 20, 0, 0},  // EFM CP
};

void name(char* dst, const char* src) {
    for (int i = 0; src[i] && i < 11; ++i) dst[i] = src[i];
}

}  // namespace

bool factorySet(int slot, SetData& set) {
    if (slot != kDemoSetSlot) return false;
    set = SetData();
    name(set.name, "DEMO");
    for (int ch = 0; ch < kChannels; ++ch) memcpy(set.channels[ch].mix, kMixInit, kMixSlots);

    KitData& lead = set.channels[0];
    name(lead.machine, machineCode(kMachineSid));
    name(lead.name, "DEMO LEAD");
    lead.count = 24;
    memcpy(lead.values, kDemoSid, 24);
    const uint8_t leadMix[kMixSlots] = {110, 40, 30, 20, 0, kPanCenter};
    memcpy(lead.mix, leadMix, kMixSlots);

    KitData& bass = set.channels[1];
    name(bass.machine, machineCode(kMachine303));
    name(bass.name, "DEMO BASS");
    bass.count = 8;
    memcpy(bass.values, kDemoAcid, 8);
    const uint8_t bassMix[kMixSlots] = {120, 0, 0, 0, 30, kPanCenter};
    memcpy(bass.mix, bassMix, kMixSlots);

    // Channel 10: the BeatStep Pro drum sequencer's default channel.
    KitData& drums = set.channels[9];
    name(drums.machine, machineCode(kMachineDrums));
    name(drums.name, "DEMO KIT");
    drums.count = DrumKitVoice::kParamCount;
    defaultDrumPads(drums.pads);
    for (int p = 0; p < kDrumPads; ++p) memcpy(drums.pads[p].pad, kDemoPads[p], kPadParams);
    for (int i = 0; i < kParamsPerPage; ++i) drums.values[i] = drums.pads[0].values[i];
    for (int i = 0; i < kPadParams; ++i) drums.values[kParamsPerPage + i] = drums.pads[0].pad[i];
    const uint8_t drumMix[kMixSlots] = {120, 0, 0, 0, 0, kPanCenter};
    memcpy(drums.mix, drumMix, kMixSlots);

    for (int i = 0; i < kFxParams; ++i) set.fx[i] = fxDefault(i);
    set.fx[kFxDelaySync] = 79;  // dotted eighth at the clock's tempo
    return true;
}

int encodeProject(const ProjectData& project, uint32_t sequence, uint8_t* dst, int cap) {
    // Payload: name, then the state, 16 sets and 64 kits, each a 16-bit
    // length and a set or kit file image. Length 0 is an empty slot.
    if (cap < 16 + 12 + 4) return 0;
    uint8_t* p = dst + 16;
    uint8_t* end = dst + cap - 4;
    memcpy(p, project.name, 12);
    p += 12;
    auto put = [&](bool ok, bool isSet, const SetData* set, const KitData* kit) {
        if (!p || end - p < 2) {
            p = nullptr;
            return;
        }
        int n = 0;
        if (ok) {
            n = isSet ? encodeSet(*set, 1, p + 2, static_cast<int>(end - p - 2))
                      : encodeKit(*kit, 1, p + 2, static_cast<int>(end - p - 2));
            if (n <= 0) {
                p = nullptr;
                return;
            }
        }
        write16(p, static_cast<uint16_t>(n));
        p += 2 + n;
    };
    put(true, true, &project.state, nullptr);
    for (int i = 0; i < kSetSlots; ++i) put(project.setOk[i], true, &project.sets[i], nullptr);
    for (int i = 0; i < kKitSlots; ++i) put(project.kitOk[i], false, nullptr, &project.kits[i]);
    if (!p) return 0;
    const int payloadLen = static_cast<int>(p - (dst + 16));
    if (payloadLen > 0xFFFF) return 0;
    return seal(kKindProject, payloadLen, sequence, dst);
}

bool decodeProject(const uint8_t* src, int len, ProjectData& project, uint32_t& sequence) {
    const uint8_t* payload = nullptr;
    int n = 0;
    uint16_t version = 0;
    if (!decode(src, len, kKindProject, &payload, &n, &sequence, &version)) return false;
    if (n < 12) return false;
    const uint8_t* p = payload + 12;
    const uint8_t* end = payload + n;
    memcpy(project.name, payload, 12);
    uint32_t seq = 0;
    // One blob: false when it runs past the end or does not decode.
    auto take = [&](bool isSet, bool* ok, SetData* set, KitData* kit) {
        if (end - p < 2) return false;
        const int size = read16(p);
        p += 2;
        if (end - p < size) return false;
        *ok = size > 0;
        if (size > 0) {
            const bool good = isSet ? decodeSet(p, size, *set, seq) : decodeKit(p, size, *kit, seq);
            if (!good) return false;
        }
        p += size;
        return true;
    };
    bool stateOk = false;
    if (!take(true, &stateOk, &project.state, nullptr) || !stateOk) return false;
    for (int i = 0; i < kSetSlots; ++i) {
        if (!take(true, &project.setOk[i], &project.sets[i], nullptr)) return false;
    }
    for (int i = 0; i < kKitSlots; ++i) {
        if (!take(false, &project.kitOk[i], nullptr, &project.kits[i])) return false;
    }
    return p == end;
}

bool projectName(const uint8_t* src, int len, char* name12) {
    const uint8_t* payload = nullptr;
    int n = 0;
    uint16_t version = 0;
    uint32_t seq = 0;
    if (!decode(src, len, kKindProject, &payload, &n, &seq, &version) || n < 12) return false;
    memcpy(name12, payload, 12);
    return true;
}
