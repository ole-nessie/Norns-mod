#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "midi.h"
#include "midi_sync.h"

class RtMidiIn;
class RtMidiOut;

struct MidiSink {
    MidiQueue* queue = nullptr;
    bool* monitor = nullptr;
    class MidiInput* owner = nullptr;
    int portId = -1;
};

// Opens hardware MIDI inputs plus a virtual "drumbox" input. Each port gets
// its own queue so every queue keeps exactly one producer thread.
// Clock and transport are copied to the other open outputs.
class MidiInput {
public:
    MidiInput();
    ~MidiInput();

    static void listPorts();

    // Opens every input whose name contains `portFilter` (case-insensitive);
    // empty opens all of them.
    void open(const std::string& portFilter);
    // Prints each incoming message. For checking the BeatStep Pro's encoding.
    void setMonitor(bool on) { monitor_ = on; }

    std::vector<MidiQueue*> queues() const;

    // Called from an input callback. Forwards clock and transport, not notes.
    void forwardSync(int sourceId, const uint8_t* data, int length);
    bool playing(uint32_t nowMs) const { return clockBridge_.playing(nowMs); }
    // Tempo of the clock master in tenths of a BPM, 0 when there is none.
    uint32_t tempoTenths() const;

private:
    struct Port {
        std::unique_ptr<RtMidiIn> in;
        std::unique_ptr<RtMidiOut> out;
        std::unique_ptr<MidiQueue> queue;
        std::unique_ptr<MidiSink> sink;
        std::string name;
        int id = -1;
        int index = -1;
    };
    bool addPort(int index, const std::string& name);
    void openOutputs();

    std::vector<Port> ports_;
    std::unique_ptr<RtMidiOut> virtualOut_;
    int virtualId_ = -1;
    int nextId_ = 0;
    MidiClockBridge clockBridge_;
    std::mutex syncMu_;
    // The master's clock and transport, for the recorder. Pushed under syncMu_.
    std::unique_ptr<MidiQueue> clockQueue_ = std::make_unique<MidiQueue>();
    bool monitor_ = false;
};
