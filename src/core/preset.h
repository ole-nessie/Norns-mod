#pragma once

#include <stdint.h>

#include "fx.h"
#include "machines.h"
#include "voice.h"

constexpr int kSetSlots = 16;
constexpr int kKitSlots = 64;

// Packed by preset.cpp. Do not fwrite the struct itself.
struct KitData {
    char machine[8] = {};
    char name[12] = {};
    uint8_t count = 0;
    uint8_t values[kMaxParams] = {};
    // Stored order: mix volume, delay, reverb, chorus, drive, pan. The screen shows the sends first.
    uint8_t mix[kMixSlots] = {127, 0, 0, 0, 0, kPanCenter};
    // Only for machine DRUM: the sixteen pads. `values` then holds the
    // selected pad's page and is not used on load.
    DrumPad pads[kDrumPads];
};

struct SetData {
    char name[12] = {};
    KitData channels[kChannels] = {};
    uint8_t fx[kFxParams] = {};
};

// File image is at most this many bytes. A set is the name, one kit per channel,
// the master effect settings, then the pads of each DRUMS channel (about 4.9 KB
// with all 15 channels on DRUMS).
constexpr int kPresetBytes = 8 * 1024;

// Returns the number of bytes written, or 0 if `cap` is too small.
int encodeSet(const SetData& set, uint32_t sequence, uint8_t* dst, int cap);
int encodeKit(const KitData& kit, uint32_t sequence, uint8_t* dst, int cap);

// False when the magic, version, kind, length or CRC does not match.
bool decodeSet(const uint8_t* src, int len, SetData& set, uint32_t& sequence);
bool decodeKit(const uint8_t* src, int len, KitData& kit, uint32_t& sequence);

// Built-in METAL drums for kit slots 1-16, 808 drums for 17-28, and EFM drums
// for 29-40. A saved kit in that slot wins.
bool factoryKit(int slot, KitData& kit);

// Built-in DEMO set in set slot 16: SID on channel 1, 303 on channel 2 and a
// DRUMS kit on channel 10, the BeatStep Pro's default drum channel. A saved
// set in that slot wins.
constexpr int kDemoSetSlot = 16;
bool factorySet(int slot, SetData& set);

// A project is everything in one file: the current sound with its master
// volume and drum map, every saved set and every saved kit. The file holds
// each of them as its own set or kit file image, so it reads back with the
// same decoders. About 19 KB without DRUMS kits, more with them; ProjectData is
// about 100 KB, so keep both static.
constexpr int kProjectSlots = 8;
constexpr int kProjectBytes = 128 * 1024;

struct ProjectData {
    char name[12] = {};
    SetData state;
    SetData sets[kSetSlots];
    bool setOk[kSetSlots] = {};
    KitData kits[kKitSlots];
    bool kitOk[kKitSlots] = {};
};

int encodeProject(const ProjectData& project, uint32_t sequence, uint8_t* dst, int cap);
bool decodeProject(const uint8_t* src, int len, ProjectData& project, uint32_t& sequence);
// The name alone, after the same checks, for the load screen.
bool projectName(const uint8_t* src, int len, char* name12);
