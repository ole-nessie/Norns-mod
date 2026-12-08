// Offline checks for the portable core. Run with `ctest --test-dir build`
// or `./build/core_tests`. No hardware, no audio device, no MIDI ports.
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "controller.h"
#include "machines.h"
#include "midi_sync.h"
#include "preset.h"
#include "storage.h"
#include "synth.h"
#include "ui/canvas.h"
#include "ui/console.h"
#include "ui/param_page.h"
#include "web_bridge.h"

namespace {

int fails = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        printf("FAIL %s\n", what);
        ++fails;
    }
}

constexpr uint8_t kCtl = 0x0F;  // MIDI channel 16

// One synth with EFM DR on channel 1 and SID on channel 2, as on a fresh boot.
struct Rig {
    MachinePool pool;
    Synth synth{48000.0f};
    MidiQueue queue;
    float frames[2 * 256] = {};

    Rig() {
        pool.prepare(48000.0f);
        synth.setPool(&pool);
        synth.addQueue(&queue);
        synth.perform({SynthOp::SetMachine, 0, static_cast<int8_t>(kMachineEfmDrum), 0});
        synth.perform({SynthOp::SetMachine, 1, static_cast<int8_t>(kMachineSid), 0});
    }
    void pump(int n = 2) { synth.process(frames, n < 256 ? n : 256, 2); }  // at most 256 frames
    void send(uint8_t status, uint8_t a, uint8_t b) {
        queue.push({status, a, b});
        pump();
    }
};

void testRelative() {
    expect(decodeRelative(64) == 0, "relative: 64 is no change");
    expect(decodeRelative(65) == 1, "relative: 65 is +1");
    expect(decodeRelative(63) == -1, "relative: 63 is -1");
    expect(decodeRelative(70) == 6, "relative: 70 is +6");
}

void testController() {
    static Rig r;
    Synth& s = r.synth;

    r.send(0x90 | kCtl, 53, 100);  // number button 2
    expect(s.focusedChannel() == 1, "button 2 selects the SID");
    const uint8_t pw = s.view(1).value(SidVoice::PW);
    r.send(0xB0 | kCtl, 1, 65);
    expect(s.view(1).value(SidVoice::PW) == pw + 1, "encoder 1 raises PW");
    expect(s.focusedPage() == 0, "stays on SYN");

    r.send(0x90 | kCtl, 45, 100);  // bottom pad 2
    expect(s.focusedPage() == 1, "bottom pad 2 selects AMP");
    r.send(0xB0 | kCtl, 1, 63);
    expect(s.view(1).value(SidVoice::ATK) == 0, "ATK stays at 0 when turned down");
    r.send(0xB0 | kCtl, 1, 70);
    expect(s.view(1).value(SidVoice::ATK) == 6, "encoder 1 raises ATK on the AMP page");
    const uint8_t dist = s.view(1).value(SidVoice::DIST);
    r.send(0xB0 | kCtl, 9, 65);
    expect(s.view(1).value(SidVoice::DIST) == dist + 1, "encoder 9 raises DIST");

    r.send(0x90 | kCtl, 47, 100);  // bottom pad 4
    expect(s.focusedPage() == s.voicePages(1), "bottom pad 4 opens MIX");

    r.send(0x90 | kCtl, 52, 100);
    expect(s.focusedChannel() == 0, "button 1 selects EFM DR");
    r.send(0x90 | kCtl, 46, 100);
    expect(s.focusedPage() == 0, "page 3 pad is ignored on a one-page machine");

    r.send(0x90 | kCtl, 53, 100);
    const uint32_t before = s.view(1).triggerCount();
    r.send(0x90 | kCtl, 51, 110);
    expect(s.view(1).triggerCount() == before + 1, "audition counts as a trigger");
    r.send(0x80 | kCtl, 51, 0);

    r.send(0xB0 | 1, kFirstParamCc + SidVoice::WAVE, 10);
    expect(s.view(1).value(SidVoice::WAVE) == 10, "Octatrack CC sets a parameter");
    expect(s.focusedPage() == 0, "Octatrack CC shows that parameter's page");

    r.send(0x90 | kCtl, 37, 100);
    expect(s.editingFx() && s.fxPage() == 1, "top pad 2 opens reverb");
    r.send(0x90 | kCtl, 40, 100);
    expect(s.fxPage() == 1 && s.held(kHoldMute), "top pad 5 holds MUTE and leaves the page alone");
    r.send(0x80 | kCtl, 40, 0);
    expect(!s.held(kHoldMute), "releasing top pad 5 ends the hold");
    r.send(0x90 | kCtl, 43, 100);
    expect(s.editingFx() && s.fxPage() == kFxMasterPage, "top pad 8 opens master");

    r.send(0x90 | kCtl, 53, 100);
    expect(!s.editingFx(), "a number button leaves the effect pages");
    r.send(0xB0 | kCtl, 16, 66);
    expect(s.fxValue(kFxMaster) == kMasterUnity + 2, "encoder 16 turns the master volume");
    expect(s.editingFx() && s.fxPage() == kFxMasterPage, "encoder 16 shows the master page");
}

void testMaster() {
    char buf[8];
    expect(!strcmp(formatFxValue(kFxMaster, kMasterUnity, buf), "0.0"), "master: unity shows 0.0");
    expect(!strcmp(formatFxValue(kFxMaster, kMasterUnity + 1, buf), "+0.5"), "master: +0.5");
    expect(!strcmp(formatFxValue(kFxMaster, 127, buf), "+18"), "master: top is +18");
    expect(!strcmp(formatFxValue(kFxMaster, 72, buf), "-9.5"), "master: -9.5");
    expect(!strcmp(formatFxValue(kFxMaster, 1, buf), "-45"), "master: -45");
    expect(!strcmp(formatFxValue(kFxMaster, 0, buf), "OFF"), "master: 0 is off");
    expect(fabsf(masterGain(kMasterUnity + 12) - 1.9953f) < 1e-3f, "master: +6 dB gain");

    static Rig r;
    static float out[2 * 24000];
    auto peak = [&](int frames) {
        float p = 0.0f;
        for (int i = 0; i < 2 * frames; ++i) p = fmaxf(p, fabsf(out[i]));
        return p;
    };
    r.synth.perform({SynthOp::SetFx, kFxMaster, 0, 127});
    r.synth.process(out, 24000, 2);  // let the gain glide up
    r.queue.push({0x90, 60, 127});
    r.queue.push({0x91, 48, 127});
    r.synth.process(out, 24000, 2);
    expect(peak(24000) <= 0.9701f, "limiter holds the ceiling at +18 dB");
    expect(peak(24000) > 0.9f, "+18 dB reaches the ceiling");
    expect(r.synth.limitTenths() > 0, "limiter meter shows gain reduction");
    r.synth.reportLoad(0.001f, 0.002f);
    expect(r.synth.loadPercent() == 50, "load meter reads used over budget");
}

uint32_t crcOf(const uint8_t* p, int n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void testPresets() {
    SetData set;
    memcpy(set.name, "SET 01", 6);
    memcpy(set.channels[1].machine, "SID", 3);
    set.channels[1].count = 3;
    set.channels[1].values[2] = 40;
    set.fx[kFxMaster] = 110;
    uint8_t buf[kPresetBytes];
    int n = encodeSet(set, 7, buf, kPresetBytes);
    SetData out;
    uint32_t seq = 0;
    expect(n > 0 && decodeSet(buf, n, out, seq) && seq == 7, "set round trip");
    expect(out.channels[1].values[2] == 40, "set keeps parameters");
    expect(out.fx[kFxMaster] == 110, "set keeps the master volume");

    buf[n / 2] ^= 0xFF;
    expect(!decodeSet(buf, n, out, seq), "corrupt CRC is refused");

    // A version 1 file wrote 0 in the master byte. It must not load as silence.
    set.fx[kFxMaster] = 0;
    n = encodeSet(set, 8, buf, kPresetBytes);
    buf[4] = 1;
    buf[5] = 0;
    const uint32_t crc = crcOf(buf, n - 4);
    for (int i = 0; i < 4; ++i) buf[n - 4 + i] = static_cast<uint8_t>(crc >> (8 * i));
    expect(decodeSet(buf, n, out, seq) && out.fx[kFxMaster] == kMasterUnity,
           "version 1 set loads the master at 0 dB");

    KitData kit;
    memcpy(kit.machine, "EFMD", 4);
    kit.count = 2;
    kit.values[1] = 9;
    const int kn = encodeKit(kit, 3, buf, kPresetBytes);
    KitData kout;
    expect(decodeKit(buf, kn, kout, seq) && seq == 3 && kout.values[1] == 9, "kit round trip");
    expect(!decodeSet(buf, kn, out, seq), "a kit does not decode as a set");
}

void testClock() {
    MidiClockBridge bridge;
    expect(!bridge.playing(0), "clock: stopped at boot");
    expect(bridge.accept(0, 0xF8, 0) == SyncDecision::NewMaster, "clock: first source is master");
    expect(!bridge.playing(10), "clock: clock alone is not playing");
    bridge.accept(0, 0xFA, 20);
    expect(bridge.playing(30), "clock: start means playing");
    expect(bridge.accept(1, 0xFC, 40) == SyncDecision::Ignore, "clock: echo from another device ignored");
    expect(bridge.playing(50), "clock: an ignored stop does not stop");
    bridge.accept(0, 0xF8, 60);
    expect(!bridge.playing(60 + MidiClockBridge::kPlayTimeoutMs), "clock: silence ends playing");
    bridge.accept(0, 0xFB, 3000);
    expect(bridge.playing(3001), "clock: continue means playing");
    bridge.accept(0, 0xFC, 3002);
    expect(!bridge.playing(3003), "clock: stop");
}

// A small in-memory card: up to 100 files, each up to a project's size.
class MemoryStorage : public Storage {
public:
    bool ready() const override { return true; }
    bool read(const char* name, uint8_t* buf, int cap, int* len) override {
        *len = 0;
        const File* f = find(name);
        if (!f || f->len > cap) return false;
        memcpy(buf, f->data, f->len);
        *len = f->len;
        return true;
    }
    bool write(const char* name, const uint8_t* buf, int len) override {
        ++writes;
        File* f = find(name);
        if (!f && count < 100) {
            f = &files[count++];
            strncpy(f->name, name, sizeof f->name - 1);
            f->data = new uint8_t[kProjectBytes];
        }
        if (!f || len > kProjectBytes) return false;
        memcpy(f->data, buf, len);
        f->len = len;
        return true;
    }
    int writes = 0;
    bool has(const char* name) { return find(name) != nullptr; }

private:
    struct File {
        char name[24] = {};
        uint8_t* data = nullptr;
        int len = 0;
    };
    File* find(const char* name) {
        for (int i = 0; i < count; ++i) {
            if (!strcmp(files[i].name, name)) return &files[i];
        }
        return nullptr;
    }
    File files[100];
    int count = 0;
};

void testAutosave() {
    static Rig r;
    static MemoryStorage disk;
    static Console console(r.synth, &disk);
    console.arm(0);

    auto edit = [&](uint32_t) { r.send(0xB0 | 1, kFirstParamCc, 50); };

    edit(100);
    console.tick(100, true);
    console.tick(5000, true);
    expect(disk.writes == 0, "autosave waits while playing");
    console.tick(5100, false);
    expect(disk.writes == 1, "autosave writes after stop");

    edit(6000);
    console.tick(6000, false);
    console.tick(9100, false);
    expect(disk.writes == 2, "autosave writes after 3 s quiet when stopped");

    edit(10000);
    console.tick(10000, true);
    console.tick(9100 + 299000, true);
    expect(disk.writes == 2, "no write before the 5 minute safety net");
    console.tick(9100 + 300000, true);
    expect(disk.writes == 3, "safety net writes during a long song");
}

// Rewrites the payload length and CRC after a test has cut bytes off the end.
int truncatePayload(uint8_t* buf, int n, int drop) {
    const int payload = buf[12] | (buf[13] << 8);
    buf[12] = static_cast<uint8_t>((payload - drop) & 0xFF);
    buf[13] = static_cast<uint8_t>((payload - drop) >> 8);
    n -= drop;
    const uint32_t crc = crcOf(buf, n - 4);
    for (int i = 0; i < 4; ++i) buf[n - 4 + i] = static_cast<uint8_t>(crc >> (8 * i));
    return n;
}

void testPan() {
    char buf[8];
    expect(!strcmp(formatMixValue(kMixPan, kPanCenter, buf), "C"), "pan: centre shows C");
    expect(!strcmp(formatMixValue(kMixPan, 0, buf), "L64"), "pan: hard left shows L64");
    expect(!strcmp(formatMixValue(kMixPan, 127, buf), "R63"), "pan: hard right shows R63");
    expect(!strcmp(formatMixValue(kMixPan, 70, buf), "R6"), "pan: R6");
    expect(formatMixValue(0, 100, buf) == nullptr, "pan: volume stays a number");

    float l = 0.0f, r = 0.0f;
    panGains(kPanCenter, &l, &r);
    expect(fabsf(l - 1.0f) < 1e-4f && fabsf(r - 1.0f) < 1e-4f, "pan: centre is unity on both sides");
    panGains(0, &l, &r);
    expect(fabsf(l - 1.41421f) < 1e-3f && fabsf(r) < 1e-4f, "pan: hard left");
    panGains(127, &l, &r);
    expect(fabsf(l) < 1e-4f && fabsf(r - 1.41421f) < 1e-3f, "pan: hard right");
    panGains(96, &l, &r);
    expect(fabsf(l * l + r * r - 2.0f) < 1e-3f, "pan: constant power");

    // BeatStep Pro: MIX page, encoder 10 is slot 6, pan.
    static Rig r1;
    r1.send(0x90 | kCtl, 53, 100);  // SID
    r1.send(0x90 | kCtl, 47, 100);  // MIX
    r1.send(0xB0 | kCtl, 10, 64 - 10);
    expect(r1.synth.mixValue(1, kMixPan) == kPanCenter - 10, "encoder 10 turns pan on the MIX page");

    // Hard left: the right output is silent once the ramp has passed.
    static Rig r2;
    static float out[2 * 4800];
    r2.synth.perform({SynthOp::SetMix, 1, kMixPan, 0});
    // Two seconds first: the drive's DC blocker settles from power-up in both channels.
    for (int i = 0; i < 20; ++i) r2.synth.process(out, 4800, 2);
    r2.queue.push({0x91, 48, 127});
    r2.synth.process(out, 4800, 2);
    float left = 0.0f, right = 0.0f;
    for (int i = 0; i < 4800; ++i) {
        left = fmaxf(left, fabsf(out[2 * i]));
        right = fmaxf(right, fabsf(out[2 * i + 1]));
    }
    expect(left > 0.05f && right < 1e-6f, "hard left pan leaves the right side silent");

    // Kits from before pan, and factory kits, come up centred.
    KitData kit;
    expect(factoryKit(1, kit) && kit.mix[kMixPan] == kPanCenter, "factory kit pan is centred");
    uint8_t buf2[kPresetBytes];
    memcpy(kit.machine, "SID", 4);
    kit.count = 1;
    int n = encodeKit(kit, 1, buf2, kPresetBytes);
    // Cut the pan byte off the payload: the layout written before pan existed.
    n = truncatePayload(buf2, n, 1);
    kit.mix[kMixPan] = 3;
    uint32_t seq = 0;
    expect(decodeKit(buf2, n, kit, seq) && kit.mix[kMixPan] == kPanCenter, "kit from before pan loads centred");
}

// Every channel a SID: 15 x (machine + 24 parameters + 6 strip bytes) + 17 FX
// commands, more than the 256 the command queue used to hold.
void fullSidSet(SetData& set) {
    memcpy(set.name, "FULL", 4);
    for (int ch = 0; ch < kChannels; ++ch) {
        KitData& kit = set.channels[ch];
        memcpy(kit.machine, "SID", 4);
        kit.count = 24;
        for (int i = 0; i < 24; ++i) kit.values[i] = static_cast<uint8_t>(10 + ch + i);
        kit.mix[kMixPan] = static_cast<uint8_t>(ch * 8);
    }
    for (int i = 0; i < kFxParams; ++i) set.fx[i] = fxDefault(i);
}

void expectFullSidSet(Synth& synth, const char* what) {
    bool ok = true;
    for (int ch = 0; ch < kChannels; ++ch) {
        ok &= synth.machineOnChannel(ch) == kMachineSid;
        ok &= synth.view(ch).value(23) == 10 + ch + 23;
        ok &= synth.mixValue(ch, kMixPan) == ch * 8;
    }
    expect(ok, what);
}

void testSetLoadFits() {
    static Rig r;
    static MemoryStorage disk;
    static Console console(r.synth, &disk);
    SetData set;
    fullSidSet(set);
    uint8_t buf[kPresetBytes];
    const int n = encodeSet(set, 1, buf, kPresetBytes);
    disk.write("set_01.bin", buf, n);

    console.handle({PanelControl::Key, 0, 1}, 0);      // K1: menu
    console.handle({PanelControl::Encoder, 1, 1}, 0);  // E2: SET LOAD
    console.handle({PanelControl::Key, 2, 1}, 0);      // K3: open, slot 1
    console.handle({PanelControl::Key, 2, 1}, 0);      // K3: load
    r.pump(64);
    expectFullSidSet(r.synth, "a full set load reaches every channel");
}

void testTempoAndSyncedDelay() {
    MidiClockBridge bridge;
    uint32_t t = 1000;
    bridge.accept(0, 0xF8, 1, t);
    for (int i = 0; i < 4; ++i) bridge.accept(0, 0xF8, 1, t += 20833);
    expect(bridge.tempoTenths(t) == 0, "tempo: needs six ticks first");
    for (int i = 0; i < 30; ++i) bridge.accept(0, 0xF8, 1, t += 20833);  // 120 BPM
    expect(bridge.tempoTenths(t) == 1200, "tempo: 120 BPM from 20833 us ticks");
    for (int i = 0; i < 30; ++i) bridge.accept(0, 0xF8, 1, t += 25000);  // 100 BPM
    expect(bridge.tempoTenths(t) == 1000, "tempo: follows a change within a beat");
    expect(bridge.tempoTenths(t + 600000) == 0, "tempo: gone after half a second of silence");
    bridge.accept(1, 0xF8, 1, t + 1000);
    expect(bridge.tempoTenths(t + 1000) == 1000, "tempo: an echo from another device is ignored");

    char buf[8];
    expect(!strcmp(formatFxValue(kFxDelaySync, 0, buf), "OFF"), "sync: 0 is OFF");
    expect(!strcmp(formatFxValue(kFxDelaySync, 127, buf), "1/2"), "sync: top is 1/2");
    expect(fabsf(delaySyncBeats(89) - 1.0f) < 1e-6f, "sync: 89 is a quarter note");
    expect(fxSlots(0) == 5 && fxParamIndex(0, 4) == kFxDelaySync, "sync: fifth slot of the delay page");

    // A quarter note at 120 BPM is 0.5 s: one echo of an impulse, 24000 samples later.
    static MixFx fx;
    fx.prepare(48000.0f);
    fx.setParam(1, 0);    // no feedback
    fx.setParam(2, 127);  // tone open
    fx.setParam(kFxDelaySync, 89);
    fx.setTempo(120.0f);
    static float dry[4800], send[4800], none[4800], l[4800], r[4800];
    for (int i = 0; i < 20; ++i) fx.process(dry, dry, none, none, none, none, l, r, 4800);  // glide to the target
    float best = 0.0f;
    int bestAt = -1;
    for (int block = 0; block < 8; ++block) {
        memset(send, 0, sizeof send);
        if (block == 0) send[0] = 1.0f;
        fx.process(dry, dry, send, none, none, none, l, r, 4800);
        for (int i = 0; i < 4800; ++i) {
            if (fabsf(l[i]) > best) {
                best = fabsf(l[i]);
                bestAt = block * 4800 + i;
            }
        }
    }
    expect(bestAt >= 23998 && bestAt <= 24002, "synced quarter note echoes 0.5 s later at 120 BPM");

    // Sets saved before SYNC have 16 FX bytes. They load with SYNC off.
    SetData set;
    set.fx[kFxDelaySync] = 99;
    uint8_t file[kPresetBytes];
    int n = encodeSet(set, 1, file, kPresetBytes);
    n = truncatePayload(file, n, kFxParams - 16);
    SetData out;
    uint32_t seq = 0;
    expect(decodeSet(file, n, out, seq) && out.fx[kFxDelaySync] == 0, "set from before SYNC loads it OFF");
}

void testProgramChange() {
    static Rig r;
    static MemoryStorage disk;
    static PresetCache cache;
    static Console console(r.synth, &disk, &cache);
    SetData set;
    fullSidSet(set);
    uint8_t buf[kPresetBytes];
    disk.write("set_03.bin", buf, encodeSet(set, 1, buf, kPresetBytes));
    console.loadStartup();  // reads the card into the cache
    expect(cache.loaded && cache.setOk[2] && !cache.setOk[0], "cache holds the saved sets");

    // Program 2 on channel 16 is set 3. The note right behind it waits for the set.
    r.queue.push({0xC0 | kCtl, 2, 0});
    r.queue.push({0x90, 60, 100});
    r.pump();
    expect(r.synth.programPending(), "program change holds the MIDI");
    expect(r.synth.view(0).triggerCount() == 0, "the note waits");
    console.servicePrograms();
    r.pump();
    expect(!r.synth.programPending(), "the console releases the MIDI");
    expectFullSidSet(r.synth, "program change loads the whole set");
    expect(r.synth.view(0).triggerCount() == 1, "the waiting note plays after the set is in");

    // An empty slot changes nothing and does not stall.
    r.queue.push({0xC0 | kCtl, 9, 0});
    r.queue.push({0x91, 60, 100});
    r.pump();
    console.servicePrograms();
    r.pump();
    expect(!r.synth.programPending() && r.synth.view(1).triggerCount() == 1, "empty set slot lets MIDI on");
    expectFullSidSet(r.synth, "empty set slot keeps the sound");

    // Program 16 on channel 3 is kit 17, the factory 808 BD; the channel takes the kit's machine.
    r.queue.push({0xC2, 16, 0});
    r.pump();
    console.servicePrograms();
    r.pump();
    expect(r.synth.machineOnChannel(2) == kMachine808, "program change on a channel loads a kit");
    expect(!strcmp(r.synth.kitLabel(2), "808 BD"), "the kit name shows in the header");

    // Nobody answers: MIDI goes on after 50 ms.
    static Rig lone;
    lone.queue.push({0xC0 | kCtl, 0, 0});
    lone.queue.push({0x90, 60, 100});
    lone.pump();
    expect(lone.synth.programPending(), "held without a console");
    for (int i = 0; i < 10; ++i) lone.pump(256);  // 53 ms
    expect(!lone.synth.programPending() && lone.synth.view(0).triggerCount() == 1, "50 ms timeout lets MIDI on");

    // Saving updates the cache, so the next program change sees the new set.
    expect(cache.setOk[2], "slot 3 cached");
    console.handle({PanelControl::Key, 0, 1}, 0);       // menu
    console.handle({PanelControl::Key, 2, 1}, 0);       // SET SAVE, slot 1
    console.handle({PanelControl::Key, 2, 1}, 0);       // save
    expect(cache.setOk[0], "a saved set goes into the cache");
}

// First frame of the left channel that is not silent, or -1.
int onset(const float* frames, int n) {
    for (int i = 0; i < n; ++i) {
        if (fabsf(frames[2 * i]) > 1e-6f) return i;
    }
    return -1;
}

void testTimedNotes() {
    // 256 frames at 48 kHz is 5333 us: a note plays one block after it arrived.
    const uint32_t block = 5333;
    static Rig r;
    // Let the drive's DC blocker settle so the output is silent before the note.
    for (int i = 0; i < 400; ++i) r.synth.process(r.frames, 256, 2, 1000);

    uint32_t now = 10000000;
    MidiMessage note{0x90, 60, 127};
    note.timeUs = now - block + 1000;  // arrived 1 ms into the previous block
    r.queue.push(note);
    r.synth.process(r.frames, 256, 2, now);
    const int at = onset(r.frames, 256);
    expect(at >= 47 && at <= 50, "a timed note starts at its own sample (1 ms = 48 frames)");

    // Without a time it plays at the start of the block, as before.
    for (int i = 0; i < 400; ++i) r.synth.process(r.frames, 256, 2, now += block);
    MidiMessage loose{0x90, 60, 127};
    r.queue.push(loose);
    r.synth.process(r.frames, 256, 2, now += block);
    expect(onset(r.frames, 256) <= 1, "an untimed note plays at the start");

    // Older than a block (it waited, say behind a program change): the start, not the past.
    for (int i = 0; i < 400; ++i) r.synth.process(r.frames, 256, 2, now += block);
    MidiMessage late{0x90, 60, 127};
    late.timeUs = now - 3 * block;
    r.queue.push(late);
    r.synth.process(r.frames, 256, 2, now += block);
    expect(onset(r.frames, 256) <= 1, "a late note plays at the start");

    // Two notes in one block keep their spacing: a parameter change between
    // them reaches only the second.
    static Rig s;
    MidiMessage cc{0xB1, kFirstParamCc + SidVoice::WAVE, 100};
    MidiMessage first{0x91, 48, 100};
    MidiMessage second{0x91, 50, 100};
    uint32_t t = 20000000;
    first.timeUs = t - block + 500;
    cc.timeUs = t - block + 2000;
    second.timeUs = t - block + 4000;
    s.queue.push(second);  // queued out of order: the time decides
    s.queue.push(cc);
    s.queue.push(first);
    s.synth.process(s.frames, 256, 2, t);
    expect(s.synth.view(1).value(SidVoice::WAVE) == 100, "timed CC applied within the block");
    expect(s.synth.view(1).triggerCount() == 2, "both timed notes played");
}

void testMachineList() {
    expect(kMachineChoices[kMachineChoiceCount - 1] == kMachineNone, "machine list ends with empty");
    bool unique = true;
    for (int i = 0; i < kMachineChoiceCount; ++i) {
        for (int j = i + 1; j < kMachineChoiceCount; ++j) unique &= kMachineChoices[i] != kMachineChoices[j];
    }
    expect(unique, "machine list has no repeats");
}

}  // namespace

// Drum map: notes 36-51 on the DRUM channel play channels PAD1, PAD1+1, ...
void testDrumMap() {
    char buf[8];
    expect(!strcmp(formatFxValue(kFxDrumIn, 0, buf), "OFF"), "drum map: 0 is off");
    expect(!strcmp(formatFxValue(kFxDrumIn, 11, buf), "CH11"), "drum map: input channel shows CH11");
    expect(!strcmp(formatFxValue(kFxDrumStart, 0, buf), "CH1"), "drum map: PAD1 is 1-based on screen");
    expect(fxSlots(kFxMasterPage) == 4 && fxParamIndex(kFxMasterPage, 1) == kFxDrumIn &&
               fxParamIndex(kFxMasterPage, 2) == kFxDrumStart && fxParamIndex(kFxMasterPage, 3) == kFxDrumFollow,
           "drum map: DRUM, PAD1 and FOLW follow VOL on the master page");

    static Rig r;
    Synth& s = r.synth;
    s.perform({SynthOp::SetMachine, 4, static_cast<int8_t>(kMachine808), 0});  // channel 5
    // Off by default: channel 11 notes go to channel 11 as before.
    r.send(0x9A, 36, 100);
    expect(s.view(0).triggerCount() == 0, "drum map: off by default");

    s.perform({SynthOp::SetFx, kFxDrumIn, 0, 11});
    s.perform({SynthOp::SetFx, kFxDrumStart, 0, 0});
    r.send(0x9A, 36, 100);  // pad 1
    r.send(0x8A, 36, 0);
    r.send(0x9A, 37, 100);  // pad 2
    expect(s.view(0).triggerCount() == 1 && s.view(1).triggerCount() == 1, "drum map: pads 1 and 2 play channels 1 and 2");
    r.send(0x9A, 35, 100);
    r.send(0x9A, 52, 100);
    expect(s.view(0).triggerCount() == 1 && s.view(1).triggerCount() == 1, "drum map: notes outside 36-51 are dropped");

    // PAD1 at channel 5: pad 1 plays channel 5, pad 12 would be channel 16 and plays nothing.
    s.perform({SynthOp::SetFx, kFxDrumStart, 0, 4});
    r.send(0x9A, 36, 100);
    r.send(0x9A, 47, 100);
    expect(s.view(4).triggerCount() == 1 && s.view(0).triggerCount() == 1, "drum map: offset moves pad 1");

    // Values past the channel range are clamped, from an encoder or a file.
    s.perform({SynthOp::SetFx, kFxDrumIn, 0, 90});
    expect(s.fxValue(kFxDrumIn) == kChannels, "drum map: input clamps to channel 15");
    s.perform({SynthOp::FocusFx, 1, 0, 0});
    s.perform({SynthOp::PageDelta, 0, kFxMasterPage, 0});
    s.perform({SynthOp::Nudge, 2, 50, 0});
    expect(s.fxValue(kFxDrumStart) == kChannels - 1, "drum map: PAD1 stops at channel 15");
    expect(s.focusedSlot() == 2, "drum map: the edited cell is the highlighted one");

    // A set carries the drum map: which channels hold drums is part of the set.
    static MemoryStorage disk;
    static PresetCache cache;
    static Console console(r.synth, &disk, &cache);
    SetData set;
    fullSidSet(set);
    set.fx[kFxDrumIn] = 3;
    uint8_t file[kPresetBytes];
    disk.write("set_02.bin", file, encodeSet(set, 1, file, kPresetBytes));
    console.loadStartup();  // reads the card into the cache
    s.perform({SynthOp::SetFx, kFxDrumIn, 0, 11});
    r.queue.push({0xC0 | kCtl, 1, 0});
    r.pump();
    console.servicePrograms();
    for (int i = 0; i < 8; ++i) r.pump(256);
    expectFullSidSet(s, "drum map: the set loaded");
    expect(s.fxValue(kFxDrumIn) == 3, "drum map: a set brings its own");

    // A set saved before the drum map (17 FX bytes) still loads, map off.
    set.fx[kFxDrumIn] = 0;
    const int n = encodeSet(set, 2, file, kPresetBytes);
    const int shorter = truncatePayload(file, n, kFxParams - 17);
    SetData out;
    uint32_t seq = 0;
    expect(decodeSet(file, shorter, out, seq) && out.fx[kFxDrumIn] == 0 && out.fx[kFxDelaySync] == set.fx[kFxDelaySync],
           "drum map: a set from before it loads");
}

// FOLW: a drum pad hit shows its channel, by default only while the clock is stopped.
void testDrumFollow() {
    char buf[8];
    expect(fxDefault(kFxDrumFollow) == kFollowStopped && !strcmp(formatFxValue(kFxDrumFollow, 1, buf), "STOP"),
           "follow: STOP by default");
    static Rig r;
    Synth& s = r.synth;
    for (int ch = 2; ch < 5; ++ch) s.perform({SynthOp::SetMachine, static_cast<uint8_t>(ch), static_cast<int8_t>(kMachine808), 0});
    s.perform({SynthOp::SetFx, kFxDrumIn, 0, 10});
    s.perform({SynthOp::SetFx, kFxDrumStart, 0, 2});
    s.perform({SynthOp::FocusChannel, 0, 0, 0});

    r.send(0x99, 37, 100);  // pad 2 -> channel 4
    expect(s.focusedChannel() == 3, "follow: a pad hit shows its channel while stopped");
    r.send(0x99, 37, 0);
    r.send(0x99, 36, 0);    // velocity 0 is a note-off
    expect(s.focusedChannel() == 3, "follow: a note-off does not move the screen");

    s.setPlaying(true);
    r.send(0x99, 36, 100);
    expect(s.focusedChannel() == 3, "follow: STOP stays put while the clock runs");
    s.perform({SynthOp::SetFx, kFxDrumFollow, 0, kFollowAlways});
    r.send(0x99, 36, 100);
    expect(s.focusedChannel() == 2, "follow: ON follows while playing");
    r.send(0x99, 45, 100);  // pad 10 -> channel 12, empty
    expect(s.focusedChannel() == 2, "follow: an empty channel is not shown");

    s.perform({SynthOp::FocusFx, 1, 0, 0});
    r.send(0x99, 37, 100);
    expect(s.editingFx() && s.focusedChannel() == 2, "follow: an open effect page stays");
    s.perform({SynthOp::SetFx, kFxDrumFollow, 0, 9});
    expect(s.fxValue(kFxDrumFollow) == kFollowAlways, "follow: clamps to ON");
    s.perform({SynthOp::SetFx, kFxDrumFollow, 0, kFollowOff});
    s.perform({SynthOp::FocusChannel, 0, 0, 0});
    r.send(0x99, 36, 100);
    expect(s.focusedChannel() == 0, "follow: OFF never moves the screen");
}

// Sum of |sample| over `blocks` blocks of 256 frames.
float energy(Rig& r, int blocks) {
    float sum = 0.0f;
    for (int b = 0; b < blocks; ++b) {
        r.pump(256);
        for (int i = 0; i < 2 * 256; ++i) sum += r.frames[i] < 0 ? -r.frames[i] : r.frames[i];
    }
    return sum;
}

float sumAbs(const float* x, int n) {
    float sum = 0.0f;
    for (int i = 0; i < n; ++i) sum += x[i] < 0 ? -x[i] : x[i];
    return sum;
}

// DRUMS: one channel, sixteen pads, each with its own engine, level, pan,
// velocity, choke group and sends.
void testDrums() {
    static MachinePool pool;
    pool.prepare(48000.0f);
    DrumKitVoice& kit = *static_cast<DrumKitVoice*>(pool.voice(0, kMachineDrums));
    expect(kit.paramCount() == 16 && !strcmp(kit.pageName(1), "PAD"), "drums: an engine page and a pad page");
    DrumPad pad;
    kit.getPad(0, pad);
    expect(pad.engine == 0 && pad.values[0] == 8, "drums: pad 1 starts as the 808 BD");
    kit.getPad(13, pad);
    expect(pad.engine == 1, "drums: pads 13-16 start as EFM drums");
    char buf[8];
    expect(!strcmp(kit.name(), "P1 BD"), "drums: the header names the pad");
    kit.select(1);
    expect(!strcmp(kit.name(), "P2 SD") && kit.value(0) == 27, "drums: selecting shows that pad");
    expect(!strcmp(kit.formatValue(8 + kPadChoke, 2, buf), "2") && !strcmp(kit.formatValue(8 + kPadPan, 64, buf), "C"),
           "drums: pad page values read as text");

    // Per-pad sends: only the pad with a delay send feeds the delay.
    static float dryL[256], dryR[256], d[256], rv[256], c[256], x[256], scratch[256];
    auto render = [&](int frames) {
        for (float* b : {dryL, dryR, d, rv, c, x}) memset(b, 0, sizeof(float) * 256);
        const float kitSends[4] = {0, 0, 0, 0};
        kit.renderMix({dryL, dryR, {d, rv, c, x}, scratch}, frames, 1.0f, 1.0f, 1.0f, kitSends);
    };
    kit.setPadValue(1, 8 + kPadDly, 127);
    kit.noteOn(37, 1.0f);  // pad 2, snare, delay send
    render(256);
    expect(sumAbs(dryL, 256) > 0.1f && sumAbs(d, 256) > 0.1f && sumAbs(rv, 256) == 0.0f,
           "drums: pad 2 feeds the delay only");
    for (int i = 0; i < 400; ++i) render(256);  // let it die
    kit.noteOn(36, 1.0f);  // pad 1, kick, no sends
    render(256);
    expect(sumAbs(dryL, 256) > 0.1f && sumAbs(d, 256) == 0.0f, "drums: pad 1 has no delay");
    for (int i = 0; i < 40; ++i) render(256);

    // Pan: a hard-left pad is silent on the right.
    kit.setPadValue(0, 8 + kPadPan, 0);
    kit.noteOn(36, 1.0f);
    render(256);
    expect(sumAbs(dryL, 256) > 0.1f && sumAbs(dryR, 256) < 0.001f, "drums: pad pan");
    kit.setPadValue(0, 8 + kPadPan, 64);
    for (int i = 0; i < 40; ++i) render(256);

    // Choke: the closed hat (pad 3) cuts the open hat (pad 4) within ~5 ms.
    for (int p = 0; p < kDrumPads; ++p) kit.setPadValue(p, 8 + kPadLev, p == 3 ? 127 : 0);
    kit.noteOn(39, 1.0f);
    render(256);
    render(256);
    expect(sumAbs(dryL, 256) > 0.01f, "drums: the open hat rings on");
    kit.noteOn(38, 1.0f);
    render(256);
    render(256);
    expect(sumAbs(dryL, 256) == 0.0f, "drums: the closed hat chokes it");
    kit.setPadValue(3, 8 + kPadChoke, 0);
    kit.noteOn(39, 1.0f);
    render(256);
    kit.noteOn(38, 1.0f);
    render(256);
    render(256);
    expect(sumAbs(dryL, 256) > 0.01f, "drums: without a choke group it rings on");
    for (int i = 0; i < 80; ++i) render(256);

    // Velocity: VEL 0 plays a soft hit as loud as a hard one.
    kit.setPadValue(3, 8 + kPadVel, 0);
    kit.noteOn(39, 1.0f);
    render(256);
    const float hard = sumAbs(dryL, 256);
    for (int i = 0; i < 120; ++i) render(256);
    kit.noteOn(39, 0.2f);
    render(256);
    expect(sumAbs(dryL, 256) > hard * 0.9f, "drums: VEL 0 ignores velocity");
    for (int i = 0; i < 120; ++i) render(256);
    kit.setPadValue(3, 8 + kPadVel, 127);
    kit.noteOn(39, 0.2f);
    render(256);
    expect(sumAbs(dryL, 256) < hard * 0.5f, "drums: VEL 127 follows velocity");

    // Engine change resets that pad's engine page.
    kit.setEngine(5, 2);
    kit.getPad(5, pad);
    expect(pad.engine == 2 && pad.values[0] == 64, "drums: METAL engine with its defaults");
    expect(drumEngineOf(kMachine808) == 0 && drumEngineMachine(2) == kMachineMetal, "drums: engine and machine map");
}

// The synth side of DRUMS: notes, FOLW, encoders 5 and 6, saving and loading.
void testDrumsChannel() {
    static Rig r;
    Synth& s = r.synth;
    s.perform({SynthOp::SetMachine, 9, static_cast<int8_t>(kMachineDrums), 0});
    s.perform({SynthOp::FocusChannel, 9, 0, 0});
    expect(s.voicePages(9) == 2, "drums channel: two pages, then MIX");
    r.send(0x99, 38, 100);  // pad 3
    const DrumKitVoice* kit = s.drumsOn(9);
    expect(kit && kit->padActive(2) && kit->selected() == 2, "drums channel: a hit plays and selects its pad (FOLW STOP)");
    s.setPlaying(true);
    r.send(0x99, 36, 100);
    expect(kit->selected() == 2, "drums channel: playing, the selection stays");
    s.setPlaying(false);

    r.send(0xB0 | kCtl, 6, 66);  // encoder 6 +2
    expect(kit->selected() == 4 && s.view(9).value(0) == 82, "drums channel: encoder 6 walks the pads");
    r.send(0xB0 | kCtl, 5, 65);  // encoder 5: next engine
    DrumPad pad;
    kit->getPad(4, pad);
    expect(pad.engine == 1 && s.machineOnChannel(9) == kMachineDrums, "drums channel: encoder 5 changes the pad's engine");
    r.send(0xB0 | kCtl, 1, 70);  // encoder 1: engine page, first cell
    kit->getPad(4, pad);
    expect(pad.values[0] == s.view(9).value(0), "drums channel: encoders edit the selected pad");
    r.send(0x90 | kCtl, 45, 100);  // bottom pad 2: pad page
    r.send(0xB0 | kCtl, 9, 74);    // encoder 9: DLY +10
    kit->getPad(4, pad);
    expect(s.focusedPage() == 1 && pad.pad[kPadDly] == 10, "drums channel: the pad page holds its sends");

    // Other channels' encoder 5 walks past DRUMS.
    s.perform({SynthOp::SetMachine, 3, static_cast<int8_t>(kMachineChord), 0});
    s.perform({SynthOp::FocusChannel, 3, 0, 0});
    r.send(0xB0 | kCtl, 5, 65);
    expect(s.machineOnChannel(3) == kMachineNone, "encoder 5: from CHORD past DRUMS to empty");

    // Capture, encode, decode and load onto another channel.
    KitData captured;
    s.capture(9, captured);
    expect(machineKind(captured.machine) == kMachineDrums && captured.pads[4].pad[kPadDly] == 10, "drums: capture takes the pads");
    uint8_t file[kPresetBytes];
    KitData back;
    uint32_t seq = 0;
    const int n = encodeKit(captured, 1, file, kPresetBytes);
    expect(decodeKit(file, n, back, seq) && !memcmp(&back.pads, &captured.pads, sizeof back.pads), "drums: a kit file keeps the pads");
    SetData set;
    fullSidSet(set);
    set.channels[9] = captured;
    set.channels[12] = captured;
    set.channels[12].pads[0].values[2] = 3;
    SetData setBack;
    const int sn = encodeSet(set, 1, file, kPresetBytes);
    expect(decodeSet(file, sn, setBack, seq) && setBack.channels[12].pads[0].values[2] == 3 &&
               setBack.channels[9].pads[4].pad[kPadDly] == 10 && setBack.channels[0].values[0] == set.channels[0].values[0],
           "drums: a set keeps the pads of each DRUMS channel");
    expect(!decodeSet(file, sn - 1, setBack, seq), "drums: a cut set is refused");

    static MemoryStorage disk;
    static PresetCache cache;
    static Console console(r.synth, &disk, &cache);
    disk.write("set_03.bin", file, sn);
    console.loadStartup();
    r.queue.push({0xC0 | kCtl, 2, 0});
    r.pump();
    console.servicePrograms();
    for (int i = 0; i < 8; ++i) r.pump(256);
    const DrumKitVoice* k12 = s.drumsOn(12);
    DrumPad p0;
    if (k12) k12->getPad(0, p0);
    expect(k12 && p0.values[2] == 3, "drums: loading a set brings its pads");
}

// Mutes and solos: hold top pad 5 or 6 and press number buttons.
void testMutes() {
    static Rig r;
    Synth& s = r.synth;
    s.perform({SynthOp::SetMachine, 2, static_cast<int8_t>(kMachine808), 0});
    energy(r, 400);  // let the DC blocker settle
    auto hits = [&]() {
        float sum = 0.0f;
        for (int i = 0; i < 4; ++i) {
            r.send(0x92, 60, 120);
            sum += energy(r, 20);
        }
        return sum;
    };
    const float open = hits();
    expect(open > 1.0f, "mutes: channel 3 plays");
    r.send(0x90 | kCtl, 40, 100);   // hold MUTE
    r.send(0x90 | kCtl, 54, 100);   // number button 3
    r.send(0x80 | kCtl, 40, 0);
    expect(s.muted(2) && !s.audible(2) && s.focusedChannel() != 2, "mutes: MUTE + button 3 mutes it, without selecting");
    expect(hits() < open * 0.01f, "mutes: a muted channel is silent");
    const uint32_t before = s.triggerCount(2);
    r.send(0x92, 60, 120);
    expect(s.triggerCount(2) == before + 1, "mutes: a muted channel still counts its hits");
    r.send(0x90 | kCtl, 41, 100);   // hold SOLO
    r.send(0x90 | kCtl, 53, 100);   // button 2
    r.send(0x80 | kCtl, 41, 0);
    expect(s.soloed(1) && !s.audible(0) && s.audible(1) && !s.audible(2), "mutes: solo silences the rest");
    r.send(0x90 | kCtl, 41, 100);
    r.send(0x90 | kCtl, 53, 100);
    r.send(0x80 | kCtl, 41, 0);
    r.send(0x90 | kCtl, 40, 100);
    r.send(0x90 | kCtl, 54, 100);
    r.send(0x80 | kCtl, 40, 0);
    expect(s.audible(0) && s.audible(2) && hits() > open * 0.5f, "mutes: pressed again, all back");
    r.send(0x90 | kCtl, 40, 100);
    r.send(0x90 | kCtl, 52, 100);
    r.send(0x80 | kCtl, 40, 0);
    s.perform({SynthOp::ClearMutes, 0, 0, 0});
    expect(s.audible(0), "mutes: a set load clears them");

    // The strip on the screen: muted channel 1 is an outline.
    PageState page;
    page.midiChannel = 1;
    page.voice = s.voiceOnChannel(1);
    page.loaded = 0x7;
    page.silent = 0x1;
    page.flashing = 0x4;
    Canvas canvas;
    drawParamPage(canvas, page);
    expect(canvas.at(4 + 1, 61) == 0 && canvas.at(4 + 1, 60) > 0, "strip: a muted channel is hollow");
    expect(canvas.at(4 + 16 + 1, 61) == 15, "strip: a channel that played lights up");
}

// Encoders 7, 8, 13, 14 and 15, and COPY.
void testIdleControls() {
    static Rig r;
    Synth& s = r.synth;
    r.send(0x90 | kCtl, 53, 100);  // channel 2, SID
    r.send(0xB0 | kCtl, 7, 60);    // VOL -4
    expect(s.mixValue(1, 0) == 123 && s.focusedPage() == s.voicePages(1) && s.focusedSlot() == 4,
           "encoder 7: volume, shown on MIX");
    r.send(0xB0 | kCtl, 8, 54);    // PAN -10
    expect(s.mixValue(1, kMixPan) == kPanCenter - 10, "encoder 8: pan");
    r.send(0xB0 | kCtl, 13, 69);
    r.send(0xB0 | kCtl, 14, 67);
    expect(s.mixValue(1, 1) == 5 && s.mixValue(1, 2) == 3, "encoders 13 and 14: delay and reverb sends");
    r.send(0x90 | kCtl, 37, 100);  // reverb page
    r.send(0xB0 | kCtl, 15, 74);   // TONE +10
    expect(!s.editingFx() && s.view(1).value(16) == 10 && s.focusedPage() == 2, "encoder 15: the SID's filter, its page shown");

    r.send(0x90 | kCtl, 48, 100);  // hold COPY
    r.send(0x90 | kCtl, 56, 100);  // button 5
    r.send(0x80 | kCtl, 48, 0);
    expect(s.machineOnChannel(4) == kMachineSid && s.view(4).value(16) == 10 && s.mixValue(4, kMixPan) == kPanCenter - 10 &&
               s.focusedChannel() == 4,
           "COPY: channel 2 onto 5, then shows it");
}

// SAVE (hold top pad 7) and SET back/next (bottom pads 6 and 7).
void testSetPads() {
    static Rig r;
    static MemoryStorage disk;
    static PresetCache cache;
    static Console console(r.synth, &disk, &cache);
    Synth& s = r.synth;
    uint8_t buf[kPresetBytes];
    SetData set;
    fullSidSet(set);
    memcpy(set.name, "ONE", 4);
    disk.write("set_02.bin", buf, encodeSet(set, 1, buf, kPresetBytes));
    memcpy(set.name, "TWO", 4);
    set.channels[0].values[0] = 99;
    disk.write("set_05.bin", buf, encodeSet(set, 1, buf, kPresetBytes));
    console.loadStartup();

    r.send(0x90 | kCtl, 42, 100);  // hold SAVE with no set loaded
    console.tick(10);
    console.tick(1200);
    r.send(0x80 | kCtl, 42, 0);
    console.tick(1300);
    expect(!disk.has("set_01.bin"), "SAVE: nothing loaded, nothing saved");
    console.tick(5000);

    r.send(0x90 | kCtl, 50, 100);  // SET next: slot 2
    console.servicePrograms();
    for (int i = 0; i < 4; ++i) r.pump(256);
    console.tick(6000);
    expect(s.view(0).value(0) == 10 && console.open(),
           "SET next: from nothing to the first saved set, with a notice");
    console.tick(8000);
    expect(!console.open(), "SET next: the notice goes back to play");
    r.send(0x90 | kCtl, 50, 100);  // slot 5
    console.servicePrograms();
    for (int i = 0; i < 4; ++i) r.pump(256);
    expect(s.view(0).value(0) == 99, "SET next: skips empty slots");
    r.send(0x90 | kCtl, 50, 100);  // slot 16, the demo
    console.servicePrograms();
    for (int i = 0; i < 4; ++i) r.pump(256);
    expect(s.machineOnChannel(9) == kMachineDrums, "SET next: the demo counts");
    r.send(0x90 | kCtl, 49, 100);  // back to 5
    console.servicePrograms();
    for (int i = 0; i < 4; ++i) r.pump(256);
    expect(s.view(0).value(0) == 99, "SET back");
    console.tick(9000);
    console.tick(11000);

    s.perform({SynthOp::SetParam, 0, 0, 42});
    r.send(0x90 | kCtl, 42, 100);  // hold SAVE
    console.tick(12000);
    console.tick(12500);
    SetData saved;
    uint32_t seq = 0;
    int len = 0;
    disk.read("set_05.bin", buf, kPresetBytes, &len);
    decodeSet(buf, len, saved, seq);
    expect(saved.channels[0].values[0] == 99, "SAVE: not before a second");
    console.tick(13100);
    r.send(0x80 | kCtl, 42, 0);
    disk.read("set_05.bin", buf, kPresetBytes, &len);
    decodeSet(buf, len, saved, seq);
    expect(saved.channels[0].values[0] == 42 && !memcmp(saved.name, "TWO", 4), "SAVE: held a second, over set 5, name kept");
}

// K2/K3 on the delay page reach SYNC, the fifth cell, and wrap from it to TIME.
void testFxSlots() {
    static Rig r;
    Synth& s = r.synth;
    s.perform({SynthOp::FocusFx, 1, 0, 0});
    for (int i = 0; i < 4; ++i) s.perform({SynthOp::MoveSlot, 0, 1, 0});
    expect(s.fxTouched() == kFxDelaySync && s.focusedSlot() == 4, "fx slots: K3 reaches SYNC");
    s.perform({SynthOp::MoveSlot, 0, 1, 0});
    expect(s.fxTouched() == 0, "fx slots: K3 wraps from SYNC to TIME");
}

// Set slot 16 holds a built-in DEMO set until a set is saved there.
void testDemoSet() {
    SetData demo;
    expect(factorySet(kDemoSetSlot, demo) && !factorySet(1, demo) == true, "demo: only slot 16 is built in");
    factorySet(kDemoSetSlot, demo);
    bool rest = true;
    for (int ch = 2; ch < kChannels; ++ch) rest &= ch == 9 || !demo.channels[ch].machine[0];
    expect(machineKind(demo.channels[0].machine) == kMachineSid && machineKind(demo.channels[1].machine) == kMachine303 &&
               machineKind(demo.channels[9].machine) == kMachineDrums && rest,
           "demo: SID on 1, 303 on 2, DRUMS on 10, the rest free");
    uint8_t buf[kPresetBytes];
    SetData back;
    uint32_t seq = 0;
    expect(decodeSet(buf, encodeSet(demo, 1, buf, kPresetBytes), back, seq), "demo: encodes as a normal set");

    static Rig r;
    static MemoryStorage disk;
    static PresetCache cache;
    static Console console(r.synth, &disk, &cache);
    console.loadStartup();
    Synth& s = r.synth;
    r.queue.push({0xC0 | kCtl, 15, 0});  // program 15: set 16
    r.pump();
    console.servicePrograms();
    for (int i = 0; i < 8; ++i) r.pump(256);
    expect(s.machineOnChannel(0) == kMachineSid && s.machineOnChannel(1) == kMachine303 &&
               s.machineOnChannel(9) == kMachineDrums && s.machineOnChannel(14) == kMachineNone,
           "demo: program change loads it");
    expect(s.fxValue(kFxDrumIn) == 0, "demo: no drum map needed");
    const DrumKitVoice* kit = s.drumsOn(9);
    DrumPad oh;
    kit->getPad(3, oh);
    expect(oh.pad[kPadChoke] == 1 && oh.pad[kPadRev] == 10, "demo: the kit's pads came with it");
    r.send(0x99, 36, 100);  // BeatStep Pro drum pad 1, channel 10
    r.send(0x99, 48, 100);  // pad 13
    expect(s.view(9).triggerCount() == 2 && kit->padActive(0) && kit->padActive(12), "demo: pads 1 and 13 play the kit");

    // A set saved into slot 16 replaces the demo.
    SetData mine;
    fullSidSet(mine);
    disk.write("set_16.bin", buf, encodeSet(mine, 1, buf, kPresetBytes));
    console.loadStartup();
    r.queue.push({0xC0 | kCtl, 15, 0});
    r.pump();
    console.servicePrograms();
    for (int i = 0; i < 8; ++i) r.pump(256);
    expectFullSidSet(s, "demo: a saved set 16 wins");
}

// A project is one file with the state, master volume, drum map, sets and kits.
void testProject() {
    static ProjectData p;
    static ProjectData back;
    static uint8_t file[kProjectBytes];
    memcpy(p.name, "LIVE", 4);
    fullSidSet(p.state);
    p.state.fx[kFxMaster] = 100;
    p.state.fx[kFxDrumIn] = 10;
    for (int i = 0; i < kSetSlots; ++i) {
        p.setOk[i] = true;
        fullSidSet(p.sets[i]);
    }
    for (int i = 0; i < kKitSlots; ++i) p.kitOk[i] = factoryKit(17, p.kits[i]);
    const int n = encodeProject(p, 4, file, kProjectBytes);
    uint32_t seq = 0;
    expect(n > 0 && n < kProjectBytes && decodeProject(file, n, back, seq) && seq == 4, "project: a full one fits and reads back");
    expect(!memcmp(back.name, "LIVE", 4) && back.state.fx[kFxMaster] == 100 && back.state.fx[kFxDrumIn] == 10 &&
               back.setOk[15] && back.kitOk[63] && !memcmp(&back.kits[63], &p.kits[63], sizeof(KitData)),
           "project: keeps every part");
    file[n / 2] ^= 1;
    expect(!decodeProject(file, n, back, seq), "project: a damaged file is refused");

    // Save on one card, change everything, load it back.
    static Rig r;
    static MemoryStorage disk;
    static PresetCache cache;
    static Console console(r.synth, &disk, &cache);
    uint8_t buf[kPresetBytes];
    SetData set;
    fullSidSet(set);
    disk.write("set_02.bin", buf, encodeSet(set, 1, buf, kPresetBytes));
    KitData kit;
    factoryKit(18, kit);
    disk.write("kit_05.bin", buf, encodeKit(kit, 1, buf, kPresetBytes));
    console.loadStartup();
    Synth& s = r.synth;
    s.perform({SynthOp::SetFx, kFxMaster, 0, 70});
    s.perform({SynthOp::SetFx, kFxDrumIn, 0, 10});
    s.perform({SynthOp::SetMachine, 6, static_cast<int8_t>(kMachineChord), 0});

    auto press = [&](int key) { console.handle({PanelControl::Key, static_cast<uint8_t>(key), 1}, 0); };
    auto turn = [&](int enc, int d) { console.handle({PanelControl::Encoder, static_cast<uint8_t>(enc), static_cast<int8_t>(d)}, 0); };
    int menuAt = 0;
    auto openMenu = [&](int item) {
        press(0);  // K1: menu
        for (; menuAt != item; menuAt = (menuAt + 1) % 8) turn(1, 1);
        press(2);  // K3: open
    };
    auto closeNotice = [&]() {
        console.tick(1000);  // the notice times out into the menu
        press(0);            // K1: back to play
    };
    openMenu(6);  // PROJ SAVE, slot 1
    press(2);
    r.pump();
    expect(disk.writes > 0, "project: saved to the card");
    closeNotice();

    // Everything changes: other sound, other master, a set and a kit gone, a new set.
    s.perform({SynthOp::SetFx, kFxMaster, 0, 91});
    s.perform({SynthOp::SetFx, kFxDrumIn, 0, 0});
    s.perform({SynthOp::SetMachine, 6, static_cast<int8_t>(kMachineNone), 0});
    SetData other;
    fullSidSet(other);
    other.channels[0].values[0] = 1;
    disk.write("set_03.bin", buf, encodeSet(other, 1, buf, kPresetBytes));
    disk.write("set_02.bin", buf, 0);
    disk.write("kit_05.bin", buf, 0);
    console.loadStartup();

    openMenu(7);  // PROJ LOAD, slot 1
    press(2);
    for (int i = 0; i < 8; ++i) r.pump(256);
    expect(s.fxValue(kFxMaster) == 70 && s.fxValue(kFxDrumIn) == 10, "project: brings master volume and drum map");
    expect(s.machineOnChannel(6) == kMachineChord, "project: brings the sound");
    console.loadStartup();  // read the card again
    expect(cache.setOk[1] && !cache.setOk[2] && cache.kitOk[4], "project: sets and kits on the card are as saved");
}

void runRecordTests(int& fails);

// The web page edits through the bridge; the console applies the ops on its
// own loop and publishes what the page shows.
void testWebEditor() {
    static Rig r;
    static MemoryStorage disk;
    static PresetCache cache;
    static Console console(r.synth, &disk, &cache);
    static WebBridge bridge;
    static WebSnapshot snap;
    bridge.setPool(&r.pool);
    console.attachWeb(&bridge);
    console.loadStartup();
    uint32_t now = 0;
    auto step = [&]() {
        now += 200;
        console.tick(now);
        r.pump();
        console.tick(now + 150);  // published after the synth took the op
        return bridge.read(snap);
    };
    auto op = [&](WebOpCode code, int a, int b, int c, const char* name = nullptr) {
        WebOp o;
        o.op = code;
        o.a = static_cast<uint8_t>(a);
        o.b = static_cast<uint8_t>(b);
        o.c = static_cast<uint8_t>(c);
        if (name) webCleanName(name, o.name);
        expect(bridge.push(o), "web: op queued");
        step();
    };

    expect(step(), "web: a snapshot is published");
    const uint32_t v0 = snap.version;
    step();
    expect(snap.version == v0, "web: version stays while nothing changes");

    op(WebOpCode::Param, 1, SidVoice::PW, 99);
    expect(r.synth.view(1).value(SidVoice::PW) == 99, "web: a parameter reaches the synth");
    expect(snap.version != v0, "web: the change bumps the version");

    op(WebOpCode::Mute, 0, 0, 1);
    expect(snap.muteMask & 1, "web: mute shows in the snapshot");
    op(WebOpCode::Mute, 0, 0, 0);
    expect(!(snap.muteMask & 1), "web: unmute");

    char clean[9];
    webCleanName("my jam! too long", clean);
    expect(!strcmp(clean, "MY JAM-"), "web: names are cleaned and cut");

    const uint32_t lib0 = snap.libraryVersion;
    op(WebOpCode::SetSave, 3, 0, 0, "groove");
    expect(snap.setState[2] == kSlotSaved && !strncmp(snap.setNames[2], "GROOVE", 6), "web: set saved with its name");
    expect(snap.libraryVersion != lib0, "web: library version moves");
    op(WebOpCode::SetRename, 3, 0, 0, "beats");
    expect(!strncmp(snap.setNames[2], "BEATS", 5), "web: set renamed");
    op(WebOpCode::SetClear, 3, 0, 0);
    expect(snap.setState[2] == kSlotEmpty, "web: set cleared");

    op(WebOpCode::ProjSave, 2, 0, 0, "live");
    expect(snap.projState[1] == kSlotSaved && !strncmp(snap.projNames[1], "LIVE", 4), "web: project saved");
    op(WebOpCode::ProjRename, 2, 0, 0, "show");
    expect(!strncmp(snap.projNames[1], "SHOW", 4), "web: project renamed");

    // Import: a good file lands in its slot, a bad one is refused and leaves it empty.
    uint8_t buf[kProjectBytes];
    int len = 0;
    expect(disk.read("proj_02.bin", buf, kProjectBytes, &len) && len > 0, "web: project on the card");
    disk.write(kWebImportFile, buf, len);
    op(WebOpCode::ProjImport, 5, 0, 0);
    expect(snap.projState[4] == kSlotSaved && !strncmp(snap.projNames[4], "SHOW", 4), "web: project imported");
    disk.write(kWebImportFile, reinterpret_cast<const uint8_t*>("not a project"), 13);
    op(WebOpCode::ProjImport, 6, 0, 0);
    expect(snap.projState[5] == kSlotEmpty && !strcmp(snap.notice, "BAD FILE"), "web: a bad upload is refused");
    op(WebOpCode::ProjClear, 5, 0, 0);
    expect(snap.projState[4] == kSlotEmpty, "web: project cleared");

    // The OLED picture: packed two pixels a byte, version moves only on change.
    static uint8_t screen[WebBridge::kScreenBytes];
    uint32_t sv = 0;
    expect(!bridge.readScreen(screen, sv), "web: no screen before the first draw");
    Canvas canvas;
    canvas.pixel(0, 0, 15);
    canvas.pixel(1, 0, 3);
    canvas.pixel(127, 63, 9);
    bridge.showScreen(canvas);
    expect(bridge.readScreen(screen, sv) && sv == 1, "web: screen published");
    expect(screen[0] == 0xF3 && screen[WebBridge::kScreenBytes - 1] == 0x09, "web: screen packed high nibble first");
    bridge.showScreen(canvas);
    bridge.readScreen(screen, sv);
    expect(sv == 1, "web: the same picture keeps its version");
    canvas.pixel(5, 5, 1);
    bridge.showScreen(canvas);
    bridge.readScreen(screen, sv);
    expect(sv == 2 && screen[(5 * 128 + 5) / 2] == 0x01, "web: a change bumps it");
}

int main() {
    testRelative();
    testController();
    testMaster();
    testPresets();
    testClock();
    testAutosave();
    testPan();
    testSetLoadFits();
    testTempoAndSyncedDelay();
    testProgramChange();
    testTimedNotes();
    testMachineList();
    testDrumMap();
    testDrumFollow();
    testFxSlots();
    testDemoSet();
    testDrums();
    testDrumsChannel();
    testMutes();
    testIdleControls();
    testSetPads();
    testProject();
    testWebEditor();
    runRecordTests(fails);
    printf(fails ? "%d failed\n" : "core tests ok\n", fails);
    return fails ? 1 : 0;
}
