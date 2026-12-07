#pragma once

#include <stdint.h>

#include "panel_event.h"
#include "synth.h"

class Canvas;
class Host;
class RecordControl;
class Storage;
class WebBridge;
struct WebOp;

// Every saved set and kit, read once at startup and kept in step with saves,
// so a program change or a kit encoder turn needs no card access. About 16 KB:
// give it static storage, not the stack.
struct PresetCache {
    SetData sets[kSetSlots];
    KitData kits[kKitSlots];
    bool setOk[kSetSlots] = {};
    bool kitOk[kKitSlots] = {};
    bool loaded = false;
};

// Play screen controls plus the save/load menu. File I/O stays on the caller
// thread; sound changes are posted to the synth.
class Console {
public:
    Console(Synth& synth, Storage* storage, PresetCache* cache = nullptr)
        : synth_(synth), storage_(storage), cache_(cache) {}

    // Call after the startup machines (and any loaded state) are in place,
    // before audio starts. Loads the newest valid autosave.
    void loadStartup();
    // Remember the edit counter so startup itself is not written back.
    void arm(uint32_t nowMs);

    // Recording and the network page. Either may be null.
    void attach(RecordControl* record, Host* host) {
        record_ = record;
        host_ = host;
    }

    // The web editor: its edits arrive through the bridge and are applied in
    // tick(), which also publishes what the page shows.
    void attachWeb(WebBridge* bridge) { web_ = bridge; }

    bool open() const { return mode_ != Mode::Play; }
    void handle(const PanelEvent& event, uint32_t nowMs);
    // `playing` holds the autosave while the sequencer runs: an SD write
    // stalls the main loop, and with it the clock sent to the other devices.
    void tick(uint32_t nowMs, bool playing = false);
    // Loads what program changes asked for, then lets the synth play on.
    // Call every pass of the main loop: MIDI waits until this has run.
    void servicePrograms();

    // Draws the menu when it is open and returns true. The play page draws
    // itself when this returns false.
    bool update(Canvas& canvas, uint32_t nowMs);

private:
    enum class Mode : uint8_t {
        Play, Menu, SetSave, SetLoad, KitSave, KitLoad, Machine, ProjSave, ProjLoad, Notice,
        Record, Network, Firmware
    };

    void send(const SynthCommand& command);
    // A project load brings the master volume too; a set load leaves it alone.
    void applySet(const SetData& set, bool focusFirst = true, bool withMaster = false);
    void loadLibrary();
    void applyKit(int channel, const KitData& kit);
    // The commands that put a kit on a channel, to `send` or to `perform`.
    template <class Sink>
    void kitCommands(int channel, const KitData& kit, Sink sink);
    void applyPadKit(int channel, int pad, const KitData& kit);
    void stepSet(int steps);
    void serviceSaveHold(uint32_t nowMs);
    bool readSet(int slot, SetData& set);
    // A saved set, or the built-in one in that slot.
    bool recallSet(int slot, SetData& set);
    // `name` null: the name edited on the save screen.
    bool saveProject(int slot, const char* name = nullptr);
    bool loadProject(int slot);
    // Empties a slot on the card: a zero-length file reads as empty.
    void clearSet(int slot);
    void clearKit(int slot);
    bool readKit(int slot, KitData& kit);
    bool writeSet(int slot, const SetData& set, uint32_t sequence);
    bool writeKit(int slot, const KitData& kit, uint32_t sequence);
    bool recallKit(int slot, KitData& kit);
    // Kit load lists only kits for that channel's machine. An empty channel sees every kit.
    bool kitVisible(int channel, int slot, KitData* out);
    int firstKit();
    int nextKit(int channel, int slot, int direction);
    void applyEncoderKits();
    void saveState();
    void captureSet(SetData& set) const;
    void enterSlot(Mode mode);
    void confirm(uint32_t nowMs);
    void refreshPreview();
    void loadSlotName();
    void copyEditedName(char* dst, int cap) const;
    void notify(const char* text, uint32_t nowMs);
    void draw(Canvas& canvas);
    void drawKeys(Canvas& canvas);
    // record_page.cpp: the RECORD, NETWORK and new-firmware screens.
    bool handlePages(const PanelEvent& event, uint32_t nowMs);
    void drawPages(Canvas& canvas, uint32_t nowMs);
    void serviceRecord(uint32_t nowMs);
    void recordToggle(uint32_t nowMs);
    // web_ops.cpp: the web editor.
    void serviceWeb(uint32_t nowMs);
    void applyWebOp(const WebOp& op, uint32_t nowMs);
    void publishWeb(uint32_t nowMs);
    void webNotice(const char* text, uint32_t nowMs);
    bool renameProject(int slot, const char* name);
    bool importProject(int slot);

    Synth& synth_;
    Storage* storage_;
    PresetCache* cache_;
    Mode mode_ = Mode::Play;
    Mode back_ = Mode::Menu;
    int menuIndex_ = 0;
    int slot_ = 1;
    int machineIndex_ = 0;
    int namePos_ = 0;
    char name_[9] = {};
    char preview_[12] = {};
    char notice_[16] = {};
    uint32_t noticeUntilMs_ = 0;
    uint32_t seenSerial_ = 0;
    uint32_t lastChangeMs_ = 0;
    uint32_t lastWriteMs_ = 0;
    uint32_t stateSequence_ = 0;
    bool pending_ = false;
    bool drawn_ = false;
    int kitSlot_[kChannels] = {};
    int setSlot_ = 0;  // set loaded or saved last: the SAVE pad's target, SET prev/next's start
    uint32_t saveHeldSince_ = 0;
    bool saveHoldDone_ = false;
    char pendingNotice_[16] = {};
    uint8_t kitKind_[kChannels] = {};
    RecordControl* record_ = nullptr;
    Host* host_ = nullptr;
    int recordRow_ = 0;
    char recordWord_[12] = {};   // last REC answer, shown on the page
    uint32_t recordWordUntil_ = 0;
    uint32_t seenTakes_ = 0;
    Mode beforeFirmware_ = Mode::Play;
    uint8_t netChoice_ = 0;
    WebBridge* web_ = nullptr;
    uint32_t webPublishedMs_ = 0;
    bool libraryDirty_ = true;
    bool projectsDirty_ = true;
    char lastNotice_[16] = {};
    uint32_t noticeCount_ = 0;
};
