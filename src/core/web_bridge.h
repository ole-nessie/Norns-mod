#pragma once

#include <stdint.h>

#include "midi.h"
#include "preset.h"

class Canvas;
class MachinePool;

// Between the web page and the main loop. The web side (a task on the Pi, a
// thread on the desktop) never touches the synth or the card's presets: it
// queues edits, which the console applies on the main loop like panel edits,
// and it reads a snapshot the console publishes a few times a second.

enum class WebOpCode : uint8_t {
    None = 0,
    Param,      // a channel, b parameter, c value
    Machine,    // a channel, b machine kind
    Mix,        // a channel, b stored strip slot (0 volume, 1-4 sends, 5 pan), c value
    Fx,         // a parameter, c value
    Mute,       // a channel, c on
    Solo,       // a channel, c on
    PadSelect,  // a channel, b pad
    PadParam,   // a channel, b pad, d parameter 0-15 (0-7 engine, 8-15 pad page), c value
    PadEngine,  // a channel, b pad, c engine
    SetLoad,    // a slot
    SetSave,    // a slot, name
    SetRename,  // a slot, name
    SetClear,   // a slot
    KitLoad,    // a slot, b channel
    KitSave,    // a slot, b channel, name
    KitRename,  // a slot, name
    KitClear,   // a slot
    ProjLoad,   // a slot
    ProjSave,   // a slot, name
    ProjRename, // a slot, name
    ProjClear,  // a slot
    ProjImport, // a slot: the uploaded kWebImportFile goes into it if it is a project
};

struct WebOp {
    WebOpCode op = WebOpCode::None;
    uint8_t a = 0;
    uint8_t b = 0;
    uint8_t c = 0;
    uint8_t d = 0;
    char name[9] = {};  // upper case A-Z 0-9 space and '-', like the norns name editor
};

// Where an uploaded project waits for the main loop to check it.
constexpr const char* kWebImportFile = "proj_up.bin";

// Slot states in the library lists.
enum : uint8_t { kSlotEmpty = 0, kSlotSaved = 1, kSlotFactory = 2 };

struct WebSnapshot {
    uint32_t version = 0;  // changes when anything below changes
    SetData now;           // the sound playing now (captureSet)
    uint32_t muteMask = 0;
    uint32_t soloMask = 0;
    uint8_t selectedPad[kChannels] = {};
    char kitLabel[kChannels][9] = {};  // the kit name the norns shows, until an edit
    uint8_t focus = 0;
    uint32_t tempoTenths = 0;
    uint8_t loadPercent = 0;
    // Library.
    uint32_t libraryVersion = 0;
    char setNames[kSetSlots][12] = {};
    uint8_t setState[kSetSlots] = {};
    char kitNames[kKitSlots][12] = {};
    char kitMachines[kKitSlots][8] = {};
    uint8_t kitState[kKitSlots] = {};
    char projNames[kProjectSlots][12] = {};
    uint8_t projState[kProjectSlots] = {};
    // The last thing the console said ("SAVED SET 03"), and a counter so the
    // page shows each one once.
    char notice[16] = {};
    uint32_t noticeId = 0;
};

class WebBridge {
public:
    // Web side.
    bool push(const WebOp& op) { return ops_.push(op); }
    // A consistent copy of the latest snapshot. False before the first one.
    bool read(WebSnapshot& out) const;
    // Machine instances for names and value texts (const helpers only).
    void setPool(MachinePool* pool) { pool_ = pool; }
    MachinePool* pool() const { return pool_; }

    // The OLED picture: 128x64, two pixels per byte (high nibble first, 0-15).
    static constexpr int kScreenBytes = 128 * 64 / 2;
    // A consistent copy and its version (bumped when the picture changes).
    // False before the first picture.
    bool readScreen(uint8_t* out, uint32_t& version) const;

    // Main loop.
    bool pop(WebOp& op) { return ops_.pop(op); }
    void publish(const WebSnapshot& snapshot);
    // Call wherever the OLED is redrawn.
    void showScreen(const Canvas& canvas);

private:
    SpscQueue<WebOp, 128> ops_;
    WebSnapshot snapshot_;
    uint32_t generation_ = 0;  // odd while publish() writes
    MachinePool* pool_ = nullptr;
    uint8_t screen_[kScreenBytes] = {};
    uint32_t screenGeneration_ = 0;  // odd while showScreen() writes
    uint32_t screenVersion_ = 0;
};

// "my set!" -> "MY SET": upper case, the norns name glyphs, at most 8 characters.
void webCleanName(const char* in, char* out9);
