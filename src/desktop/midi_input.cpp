#include "midi_input.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>

#include "RtMidi.h"

namespace {

constexpr const char* kClientName = "drumbox";

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

uint32_t nowMs() {
    using namespace std::chrono;
    return static_cast<uint32_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

uint32_t nowUs() {
    using namespace std::chrono;
    return static_cast<uint32_t>(
        duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

const char* syncName(uint8_t status) {
    if (status == 0xF8) return "clock";
    if (status == 0xFA) return "start";
    if (status == 0xFB) return "continue";
    if (status == 0xFC) return "stop";
    if (status == 0xF2) return "song position";
    return "sync";
}

void onMessage(double, std::vector<unsigned char>* bytes, void* userData) {
    if (bytes->empty()) return;
    auto* sink = static_cast<MidiSink*>(userData);
    const uint8_t status = (*bytes)[0];
    const int syncLen = syncMessageLength(status);
    if (syncLen > 0 && static_cast<int>(bytes->size()) >= syncLen) {
        if (sink->monitor && *sink->monitor && status != 0xF8) {
            std::fprintf(stderr, "midi %s\n", syncName(status));
        }
        if (sink->owner) sink->owner->forwardSync(sink->portId, bytes->data(), syncLen);
        return;
    }
    MidiMessage msg;
    msg.status = status;
    if (bytes->size() > 1) msg.data1 = (*bytes)[1];
    if (bytes->size() > 2) msg.data2 = (*bytes)[2];
    if (sink->monitor && *sink->monitor && msg.status < 0xF0) {
        std::fprintf(stderr, "midi ch %u %s %u %u\n", msg.channel() + 1,
                     msg.type() == 0x90 ? "note-on" : msg.type() == 0x80 ? "note-off" : "cc",
                     msg.data1, msg.data2);
    }
    sink->queue->push(msg);
}

}  // namespace

MidiInput::MidiInput() = default;
MidiInput::~MidiInput() = default;

void MidiInput::listPorts() {
    try {
        RtMidiIn probe(RtMidi::UNSPECIFIED, kClientName);
        std::printf("MIDI inputs:\n");
        for (unsigned i = 0; i < probe.getPortCount(); ++i) {
            std::printf("  %s\n", probe.getPortName(i).c_str());
        }
    } catch (const RtMidiError& e) {
        std::fprintf(stderr, "midi: %s\n", e.getMessage().c_str());
    }
}

bool MidiInput::addPort(int index, const std::string& name) {
    try {
        Port port;
        port.in = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, kClientName);
        port.queue = std::make_unique<MidiQueue>();
        port.id = nextId_++;
        port.index = index;
        port.name = name;
        port.sink = std::make_unique<MidiSink>();
        port.sink->queue = port.queue.get();
        port.sink->monitor = &monitor_;
        port.sink->owner = this;
        port.sink->portId = port.id;
        // Timing messages are the clock and transport. Sysex and active
        // sensing stay ignored.
        port.in->ignoreTypes(true, false, true);
        port.in->setCallback(onMessage, port.sink.get());
        {
            std::lock_guard<std::mutex> lock(syncMu_);
            if (index < 0) virtualId_ = port.id;
            ports_.push_back(std::move(port));
        }
        Port& stored = ports_.back();
        if (index < 0) stored.in->openVirtualPort(name);
        else stored.in->openPort(index, name);
        std::fprintf(stderr, "midi: listening on \"%s\"%s\n", name.c_str(),
                     index < 0 ? " (virtual)" : "");
        return true;
    } catch (const RtMidiError& e) {
        std::fprintf(stderr, "midi: could not open \"%s\": %s\n", name.c_str(),
                     e.getMessage().c_str());
        return false;
    }
}

void MidiInput::openOutputs() {
    std::vector<std::string> names;
    try {
        RtMidiOut probe(RtMidi::UNSPECIFIED, kClientName);
        for (unsigned i = 0; i < probe.getPortCount(); ++i) names.push_back(probe.getPortName(i));
    } catch (const RtMidiError& e) {
        std::fprintf(stderr, "midi: %s\n", e.getMessage().c_str());
        return;
    }

    for (Port& port : ports_) {
        if (port.index < 0) continue;
        for (size_t i = 0; i < names.size(); ++i) {
            if (names[i] != port.name) continue;
            try {
                auto out = std::make_unique<RtMidiOut>(RtMidi::UNSPECIFIED, kClientName);
                out->openPort(static_cast<unsigned>(i), port.name);
                std::lock_guard<std::mutex> lock(syncMu_);
                port.out = std::move(out);
                std::fprintf(stderr, "midi: clock out on \"%s\"\n", port.name.c_str());
            } catch (const RtMidiError& e) {
                std::fprintf(stderr, "midi: no output on \"%s\": %s\n", port.name.c_str(),
                             e.getMessage().c_str());
            }
            break;
        }
    }

    try {
        auto out = std::make_unique<RtMidiOut>(RtMidi::UNSPECIFIED, kClientName);
        out->openVirtualPort(kClientName);
        std::lock_guard<std::mutex> lock(syncMu_);
        virtualOut_ = std::move(out);
    } catch (const RtMidiError& e) {
        std::fprintf(stderr, "midi: no virtual clock out: %s\n", e.getMessage().c_str());
    }
}

void MidiInput::open(const std::string& portFilter) {
    std::vector<std::string> names;
    try {
        RtMidiIn probe(RtMidi::UNSPECIFIED, kClientName);
        for (unsigned i = 0; i < probe.getPortCount(); ++i) names.push_back(probe.getPortName(i));
    } catch (const RtMidiError& e) {
        std::fprintf(stderr, "midi: %s\n", e.getMessage().c_str());
        return;
    }

    const std::string wanted = lower(portFilter);
    for (size_t i = 0; i < names.size(); ++i) {
        // Skip our own virtual port and ALSA's "Midi Through" loopback.
        const std::string name = lower(names[i]);
        if (name.find(kClientName) != std::string::npos) continue;
        if (name.find("midi through") != std::string::npos) continue;
        if (!wanted.empty() && name.find(wanted) == std::string::npos) continue;
        addPort(static_cast<int>(i), names[i]);
    }
    addPort(-1, kClientName);
    openOutputs();
}

std::vector<MidiQueue*> MidiInput::queues() const {
    std::vector<MidiQueue*> out;
    for (const Port& p : ports_) out.push_back(p.queue.get());
    out.push_back(clockQueue_.get());
    return out;
}

void MidiInput::forwardSync(int sourceId, const uint8_t* data, int length) {
    if (length <= 0) return;
    std::vector<RtMidiOut*> outs;
    {
        std::lock_guard<std::mutex> lock(syncMu_);
        const SyncDecision decision = clockBridge_.accept(sourceId, data[0], nowMs(), nowUs());
        if (decision == SyncDecision::Ignore) return;
        MidiMessage clock;
        clock.status = data[0];
        clock.data1 = length > 1 ? data[1] : 0;
        clock.data2 = length > 2 ? data[2] : 0;
        clockQueue_->push(clock);
        if (decision == SyncDecision::NewMaster) {
            const char* name = "midi";
            for (const Port& port : ports_) {
                if (port.id == sourceId) name = port.name.c_str();
            }
            std::fprintf(stderr, "midi sync: following \"%s\"\n", name);
        }
        for (Port& port : ports_) {
            if (port.id != sourceId && port.out) outs.push_back(port.out.get());
        }
        if (virtualOut_ && sourceId != virtualId_) outs.push_back(virtualOut_.get());
    }

    std::vector<unsigned char> message(data, data + length);
    for (RtMidiOut* out : outs) {
        try {
            out->sendMessage(&message);
        } catch (const RtMidiError& e) {
            std::fprintf(stderr, "midi sync: %s\n", e.getMessage().c_str());
        }
    }
}

uint32_t MidiInput::tempoTenths() const { return clockBridge_.tempoTenths(nowUs()); }
