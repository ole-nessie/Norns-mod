// Recording: the ring, the loop detector, and whole takes through the synth
// into an in-memory card.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include <stdio.h>
#include <string.h>

#include "recorder.h"
#include "storage.h"
#include "synth.h"
#include "web_server.h"

namespace {

int* gFails = nullptr;

void expect(bool ok, const char* what) {
    if (!ok) {
        printf("FAIL %s\n", what);
        ++*gFails;
    }
}

// A card in memory. Paths are kept as given.
class MemoryFiles : public FileStore {
public:
    std::map<std::string, std::vector<uint8_t>> files;
    std::string open_[32];
    bool used_[32] = {};

    bool ready() const override { return true; }
    bool makeDir(const char*) override { return true; }
    int open(const char* path, bool create) override {
        if (!create && !files.count(path)) return -1;
        if (create) files[path].clear();
        for (int h = 0; h < 32; ++h) {
            if (!used_[h]) {
                used_[h] = true;
                open_[h] = path;
                return h;
            }
        }
        return -1;
    }
    bool append(int h, const void* data, uint32_t len) override {
        auto& f = files[open_[h]];
        const uint8_t* p = static_cast<const uint8_t*>(data);
        f.insert(f.end(), p, p + len);
        return true;
    }
    bool writeAt(int h, uint32_t offset, const void* data, uint32_t len) override {
        auto& f = files[open_[h]];
        if (offset + len > f.size()) f.resize(offset + len);
        memcpy(f.data() + offset, data, len);
        return true;
    }
    int readAt(int h, uint32_t offset, void* data, uint32_t len) override {
        auto& f = files[open_[h]];
        if (offset >= f.size()) return 0;
        const uint32_t n = offset + len > f.size() ? static_cast<uint32_t>(f.size()) - offset : len;
        memcpy(data, f.data() + offset, n);
        return static_cast<int>(n);
    }
    uint32_t size(int h) override { return static_cast<uint32_t>(files[open_[h]].size()); }
    void close(int h) override { used_[h] = false; }
    bool remove(const char* path) override { return files.erase(path) > 0; }
    bool rename(const char* from, const char* to) override {
        if (!files.count(from)) return false;
        files[to] = files[from];
        files.erase(from);
        return true;
    }
    int list(const char* dir, FileInfo* out, int cap) override {
        const std::string prefix = std::string(dir) + "/";
        int n = 0;
        for (auto& kv : files) {
            if (kv.first.compare(0, prefix.size(), prefix) != 0 || n >= cap) continue;
            const std::string name = kv.first.substr(prefix.size());
            snprintf(out[n].name, sizeof out[n].name, "%s", name.c_str());
            out[n].size = static_cast<uint32_t>(kv.second.size());
            ++n;
        }
        return n;
    }
    uint32_t sizeOf(const std::string& path) const {
        auto it = files.find(path);
        return it == files.end() ? 0 : static_cast<uint32_t>(it->second.size());
    }
};

uint32_t read32(const std::vector<uint8_t>& f, size_t at) {
    return f[at] | f[at + 1] << 8 | f[at + 2] << 16 | static_cast<uint32_t>(f[at + 3]) << 24;
}

// A synth with EFM DR on 1 and SID on 2, a ring, a writer and the control,
// played by a MIDI clock at 120 BPM: 960 frames a tick.
struct RecRig {
    static constexpr int kTickFrames = 960;
    MachinePool pool;
    Synth synth{48000.0f};
    MidiQueue queue;
    RecordRing ring;
    MemoryFiles card;
    RecordWriter writer{&card, &ring};
    RecordControl* control;
    std::vector<float> out = std::vector<float>(2 * kTickFrames);

    explicit RecRig(uint32_t ringBytes = 8u << 20) {
        static RecordControl* controls[4] = {};
        static int next = 0;
        pool.prepare(48000.0f);
        synth.setPool(&pool);
        synth.addQueue(&queue);
        synth.perform({SynthOp::SetMachine, 0, static_cast<int8_t>(kMachineEfmDrum), 0});
        synth.perform({SynthOp::SetMachine, 1, static_cast<int8_t>(kMachineSid), 0});
        ring.allocate(ringBytes);
        synth.setRecordRing(&ring);
        delete controls[next];
        controls[next] = new RecordControl(synth, &writer);
        control = controls[next];
        next = (next + 1) % 4;
    }
    void run(int frames) {
        while (frames > 0) {
            const int n = frames < kTickFrames ? frames : kTickFrames;
            synth.process(out.data(), n, 2);
            frames -= n;
        }
        control->service();
        while (writer.service()) {}
    }
    void msg(uint8_t status, uint8_t a = 0, uint8_t b = 0) { queue.push({status, a, b}); }
    // One clock tick, with a kick on every quarter note and the SID on the
    // second and fourth sixteenth of each beat when `pattern`.
    void tick(int index, bool pattern = true) {
        msg(0xF8);
        if (pattern && index % 24 == 0) msg(0x90, 36, 100);
        if (pattern && index % 24 == 12) msg(0x91, 60, 90);
        run(kTickFrames);
    }
};

void testRing() {
    static uint8_t mem[64];
    RecordRing ring;
    ring.attach(mem, sizeof mem);
    uint8_t data[40];
    for (int i = 0; i < 40; ++i) data[i] = static_cast<uint8_t>(i);
    expect(ring.write(data, 40), "ring: takes 40 bytes");
    expect(!ring.write(data, 40), "ring: refuses what does not fit");
    uint8_t got[40];
    expect(ring.read(got, 30) && got[29] == 29, "ring: reads back in order");
    expect(ring.write(data, 40), "ring: wraps around");
    expect(ring.read(got, 10) && got[9] == 39, "ring: rest of the first write");
    expect(ring.read(got, 40) && got[0] == 0 && got[39] == 39, "ring: wrapped write reads whole");
    expect(ring.used() == 0, "ring: empty again");
}

void feedPattern(LoopDetector& d, int bars, const int* steps, int count, int periodSteps) {
    d.reset();
    for (int base = 0; base < bars * 16; base += periodSteps) {
        for (int i = 0; i < count; ++i) {
            const int step = base + steps[i];
            if (step < bars * 16) d.add({step * kTicksPerStep, 9, 36});
        }
    }
}

void testLoopDetector() {
    static LoopDetector d;
    const int fourFloor[] = {0, 4, 8, 12};
    feedPattern(d, 3, fourFloor, 4, 16);
    expect(d.detect(3 * kTicksPerBar) == kTicksPerBar, "detect: four on the floor is one bar");

    const int twoBar[] = {0, 4, 8, 12, 16, 20, 24, 28, 30};
    feedPattern(d, 4, twoBar, 9, 32);
    expect(d.detect(4 * kTicksPerBar) == 2 * kTicksPerBar, "detect: a fill on bar 2 makes two bars");
    expect(d.detect(3 * kTicksPerBar) == 0, "detect: needs two whole loops");

    const int twelve[] = {0, 3, 7};
    feedPattern(d, 7, twelve, 3, 12);
    expect(d.detect(7 * kTicksPerBar) == 3 * kTicksPerBar, "detect: 12 steps against 4/4 loop after 3 bars");

    d.reset();
    unsigned seed = 1;
    for (int step = 0; step < 8 * 16; ++step) {
        seed = seed * 1103515245u + 12345u;
        if ((seed >> 16) & 1) d.add({step * kTicksPerStep, 0, static_cast<uint8_t>(40 + (seed >> 20) % 8)});
    }
    expect(d.detect(8 * kTicksPerBar) == 0, "detect: random notes have no loop");

    // A note a tick late (jitter) still counts.
    d.reset();
    for (int bar = 0; bar < 3; ++bar) {
        d.add({bar * kTicksPerBar, 0, 36});
        d.add({bar * kTicksPerBar + 48 + (bar == 1 ? 1 : 0), 1, 38});
    }
    expect(d.detect(3 * kTicksPerBar) == kTicksPerBar, "detect: one tick of jitter is fine");

    // A long jam: random notes for minutes, then a 2-bar pattern. Past the
    // detector's capacity it forgets the oldest notes and still finds it.
    d.reset();
    int bar = 0;
    for (; bar < 200; ++bar) {
        for (int step = 0; step < 16; ++step) {
            seed = seed * 1103515245u + 12345u;
            for (int k = 0; k < 4; ++k) {
                d.add({bar * kTicksPerBar + step * kTicksPerStep, static_cast<uint8_t>(k),
                       static_cast<uint8_t>(40 + (seed >> (16 + k)) % 8)});
            }
        }
    }
    expect(d.detect(bar * kTicksPerBar) == 0, "detect: a long random jam has no loop");
    for (int end = bar + 120; bar < end; ++bar) {
        for (int step = 0; step < 32; step += 2) {
            const int at = bar * kTicksPerBar + (step % 16) * kTicksPerStep;
            for (int k = 0; k < 4; ++k) d.add({at, static_cast<uint8_t>(k), static_cast<uint8_t>(36 + k + (bar & 1))});
        }
    }
    expect(d.detect(bar * kTicksPerBar) == 2 * kTicksPerBar, "detect: finds the loop after more notes than it holds");
}

void testLoopTake() {
    static RecRig* r = new RecRig();
    RecordControl& c = *r->control;
    c.mode = RecMode::Loop;
    c.length = 0;  // AUTO
    c.stems = true;
    c.bits = 24;
    r->msg(0xFA);
    for (int t = 0; t < 200; ++t) r->tick(t);
    expect(c.detected() == kTicksPerBar, "loop: AUTO finds one bar");
    expect(strcmp(c.toggle(), "ARMED") == 0, "loop: REC arms");
    r->tick(200);
    expect(r->synth.recorder().loopStart() == 288, "loop: starts at the next bar line");
    for (int t = 201; t < 288; ++t) r->tick(t);
    expect(c.state() == RecState::Armed, "loop: waits for the bar line");
    r->tick(288);
    expect(c.state() == RecState::Recording, "loop: recording from the bar line");
    for (int t = 289; t < 400; ++t) r->tick(t);
    expect(c.state() == RecState::Idle, "loop: stops after one loop");
    r->run(256);
    expect(!r->writer.active(), "loop: files closed");
    const uint32_t frames = kTicksPerBar * RecRig::kTickFrames;
    const uint32_t bytes = 44 + frames * 2 * 3;
    expect(r->card.sizeOf("rec/take001-master.wav") == bytes, "loop: master is exactly one bar");
    expect(r->card.sizeOf("rec/take001-ch01-efmd.wav") == bytes, "loop: EFM DR stem");
    expect(r->card.sizeOf("rec/take001-ch02-sid.wav") == bytes, "loop: SID stem");
    expect(r->card.sizeOf("rec/take001-fx.wav") == bytes, "loop: effects track");
    expect(r->card.files.size() == 4, "loop: no stems for empty channels");
    const auto& master = r->card.files["rec/take001-master.wav"];
    expect(memcmp(master.data(), "RIFF", 4) == 0 && read32(master, 40) == frames * 6, "loop: header has the size");
    // The kick lands on the first frame of the loop: not silence.
    bool loud = false;
    for (size_t i = 44; i < 44 + 6 * 2000; i += 3) {
        const int32_t v = static_cast<int32_t>(master[i] | master[i + 1] << 8 | master[i + 2] << 16) << 8 >> 8;
        if (v > 100000 || v < -100000) loud = true;
    }
    expect(loud, "loop: the downbeat is at the start");
}

void testTakeAndCancel() {
    static RecRig* r = new RecRig();
    RecordControl& c = *r->control;
    c.mode = RecMode::Take;
    c.stems = false;
    c.bits = 16;
    expect(strcmp(c.toggle(), "ARMED") == 0, "take: arms while stopped");
    r->run(48000);
    expect(c.state() == RecState::Armed, "take: waits for Start");
    r->msg(0xFA);
    for (int t = 0; t < 50; ++t) r->tick(t);
    expect(c.state() == RecState::Recording, "take: records from the first clock");
    r->msg(0xFC);
    r->run(RecRig::kTickFrames);
    expect(c.state() == RecState::Tail, "take: keeps the tail after Stop");
    r->run(48000 * 2 + 1024);
    expect(c.state() == RecState::Idle, "take: ends after the tail");
    r->run(256);
    const uint32_t size = r->card.sizeOf("rec/take001-master.wav");
    const uint32_t expected = 44 + (50 * RecRig::kTickFrames + 96000) * 4;
    expect(size >= expected && size <= expected + 256 * 4, "take: 50 ticks plus the tail, 16-bit");

    c.mode = RecMode::Loop;
    c.length = 1;  // one bar
    expect(strcmp(c.toggle(), "ARMED") == 0, "cancel: loop arms");
    r->msg(0xFA);
    for (int t = 0; t < 20; ++t) r->tick(t);
    r->msg(0xFC);
    r->run(1024);
    r->run(256);
    expect(c.state() == RecState::Idle, "cancel: Stop before the loop cancels");
    expect(r->card.sizeOf("rec/take002-master.wav") == 0 && r->card.files.size() == 1,
           "cancel: its empty files are gone");
}

void testGapKeepsTime() {
    // A ring far too small for 24-bit stems: blocks are dropped, the writer
    // fills them with silence, and the file is still as long as the take.
    static RecRig* r = new RecRig(16 * 1024);
    RecordControl& c = *r->control;
    c.mode = RecMode::Take;
    c.stems = true;
    r->msg(0xFA);
    r->tick(0);
    c.toggle();
    for (int t = 1; t < 40; ++t) {
        r->msg(0xF8);
        r->synth.process(r->out.data(), RecRig::kTickFrames, 2);  // no writer between ticks
        if (t % 8 == 0) while (r->writer.service()) {}
    }
    r->run(0);
    c.toggle();
    r->run(256);
    r->run(256);
    expect(r->synth.recorder().droppedFrames() > 0, "gap: blocks were dropped");
    const uint32_t frames = (r->card.sizeOf("rec/take001-master.wav") - 44) / 6;
    const uint32_t recorded = r->synth.recorder().recordedFrames();
    expect(frames == recorded, "gap: the file is as long as the take");
}

// A request in, the response out, handed over in small pieces like TCP.
class FakeConnection : public WebConnection {
public:
    explicit FakeConnection(std::string request) : in_(std::move(request)) {}
    int receive(void* buffer, int len) override {
        const int n = std::min<int>(len, std::min<int>(700, static_cast<int>(in_.size() - at_)));
        memcpy(buffer, in_.data() + at_, static_cast<size_t>(n));
        at_ += static_cast<size_t>(n);
        return n;
    }
    bool send(const void* data, int len) override {
        out.append(static_cast<const char*>(data), static_cast<size_t>(len));
        return true;
    }
    std::string out;

private:
    std::string in_;
    size_t at_ = 0;
};

struct FakeHost : WebHost {
    bool busy = false;
    int arrived = 0;
    bool recordingBusy() const override { return busy; }
    void firmwareArrived() override { ++arrived; }
    const char* version() const override { return "test"; }
};

std::string serve(WebServer& server, const std::string& request) {
    FakeConnection c(request);
    server.serve(c);
    return c.out;
}

void testWebServer() {
    MemoryFiles card;
    FakeHost host;
    WebServer server(&card, &host);
    card.files["rec/take001-master.wav"] = std::vector<uint8_t>(3000, 7);
    card.files["rec/take002-master.wav"] = std::vector<uint8_t>(10, 1);
    card.files["rec/take002-ch10-drum.wav"] = std::vector<uint8_t>(20, 2);
    card.files["rec/take002-fx.wav"] = std::vector<uint8_t>(30, 3);

    std::string page = serve(server, "GET / HTTP/1.1\r\nHost: drumbox.local\r\n\r\n");
    expect(page.compare(0, 15, "HTTP/1.1 200 OK") == 0, "web: page answers");
    const size_t t2 = page.find("Take 2");
    const size_t t1 = page.find("Take 1");
    expect(t2 != std::string::npos && t1 != std::string::npos && t2 < t1, "web: newest take first");
    const size_t master = page.find("take002-master.wav");
    const size_t drum = page.find("take002-ch10-drum.wav");
    const size_t fx = page.find("take002-fx.wav");
    expect(master < drum && drum < fx, "web: master, channels, effects");

    std::string file = serve(server, "GET /rec/take001-master.wav HTTP/1.1\r\n\r\n");
    expect(file.find("Content-Length: 3000\r\n") != std::string::npos, "web: download has its length");
    expect(file.size() > 3000 && file.substr(file.size() - 3000) == std::string(3000, 7), "web: download is the file");

    expect(serve(server, "GET /rec/..%2Fstate_a.bin HTTP/1.1\r\n\r\n").find("404") != std::string::npos,
           "web: other files are not served");
    expect(serve(server, "GET /rec/../x.wav HTTP/1.1\r\n\r\n").find("404") != std::string::npos,
           "web: no climbing out of rec/");

    host.busy = true;
    expect(serve(server, "DELETE /rec/take001-master.wav HTTP/1.1\r\n\r\n").find("409") != std::string::npos &&
               card.files.count("rec/take001-master.wav"),
           "web: no deleting while a take is written");
    host.busy = false;
    expect(serve(server, "DELETE /rec/take001-master.wav HTTP/1.1\r\n\r\n").find("deleted") != std::string::npos &&
               !card.files.count("rec/take001-master.wav"),
           "web: delete removes the file");

    // Firmware: the magic text somewhere inside, split across reads.
    std::string image(200000, 'x');
    image.replace(150000 - 5, strlen(kFirmwareMagic), kFirmwareMagic);
    std::string put = "PUT /firmware HTTP/1.1\r\nContent-length: " + std::to_string(image.size()) + "\r\n\r\n" + image;
    std::string answer = serve(server, put);
    expect(answer.find("200 OK") != std::string::npos && host.arrived == 1, "web: firmware accepted");
    expect(card.sizeOf("/kernel8.new") == image.size(), "web: firmware on the card");

    std::string junk(200000, 'y');
    answer = serve(server, "PUT /firmware HTTP/1.1\r\nContent-Length: 200000\r\n\r\n" + junk);
    expect(answer.find("400") != std::string::npos && host.arrived == 1 && !card.files.count("/kernel8.new"),
           "web: other files are refused and removed");
    answer = serve(server, "PUT /firmware HTTP/1.1\r\nContent-Length: 200000\r\n\r\n" + image.substr(0, 1000));
    expect(answer.find("400") != std::string::npos && !card.files.count("/kernel8.new"), "web: a broken upload is removed");
}

}  // namespace

void runRecordTests(int& fails) {
    gFails = &fails;
    testRing();
    testLoopDetector();
    testLoopTake();
    testTakeAndCancel();
    testGapKeepsTime();
    testWebServer();
}
