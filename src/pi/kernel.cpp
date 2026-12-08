#include "kernel.h"

#include <circle/machineinfo.h>

#include "ui/param_page.h"
#include "web_bridge.h"

namespace {

const char kFrom[] = "drumbox";

constexpr int kKickChannel = 0;           // MIDI channel 1
constexpr int kSidChannel = 1;            // MIDI channel 2
constexpr unsigned kSpiClockHz = 16000000;
constexpr unsigned kFrameMs = 33;         // OLED refresh, about 30 fps

// Saved sets and kits in memory. Static: CKernel lives on the stack.
PresetCache gPresets;
// Recording: the ring between the audio IRQ and the writer task.
RecordRing gRecordRing;
constexpr uint32_t kRecordRingBytes = 64u << 20;  // about 13 s of every track at 24-bit

}  // namespace

CKernel* CKernel::instance_ = nullptr;
MachinePool CKernel::pool_;
MidiQueue CKernel::usbQueues_[CKernel::kUsbMidiPorts];
SpscQueue<SyncEvent, 64> CKernel::syncQueues_[CKernel::kUsbMidiPorts];
MidiQueue CKernel::serialQueue_;
MidiQueue CKernel::clockQueue_;
// The web editor's queue and snapshot (about 9 KB): static, not on the stack.
static WebBridge gWebBridge;

CKernel::CKernel()
    : cpu_(CPUSpeedMaximum),
      screen_(options_.GetWidth(), options_.GetHeight()),
      timer_(&interrupt_),
      logger_(options_.GetLogLevel(), &timer_),
      usb_(&interrupt_, &timer_, TRUE),  // TRUE: plug-and-play
      emmc_(&interrupt_, &timer_, nullptr),
      i2c_(CMachineInfo::Get()->GetDevice(DeviceI2CMaster), TRUE),
      spi_(kSpiClockHz, 0, 0, 0),
      // With USE_USB_FIQ the FIQ belongs to USB, so the UART uses the IRQ.
      serial_(&interrupt_, FALSE),
      codec_(&i2c_),
      oled_(&spi_),
      synth_(static_cast<float>(kSampleRate)),
      console_(synth_, &sd_, &gPresets) {
    instance_ = this;
    actLed_.Blink(3);
}

void CKernel::enterStage(Stage stage) {
    stage_ = stage;
    logger_.Write(kFrom, LogNotice, "stage %d", static_cast<int>(stage));
}

void CKernel::BlinkFailedStage() {
    // Repeats "N blinks, pause" forever, N = the stage that failed.
    for (;;) {
        actLed_.Blink(static_cast<unsigned>(stage_), 200, 300);
        CTimer::SimpleMsDelay(2000);
    }
}

boolean CKernel::Initialize() {
    // The HDMI log is optional; without a framebuffer, log into the void.
    enterStage(Stage::System);
    const boolean haveScreen = screen_.Initialize();
    boolean ok = logger_.Initialize(haveScreen ? static_cast<CDevice*>(&screen_) : &nullLog_);
    if (ok) ok = interrupt_.Initialize();
    if (ok) ok = timer_.Initialize();
    if (!ok) return FALSE;

    enterStage(Stage::Display);
    if (!spi_.Initialize() || !oled_.Initialize()) return FALSE;
    showMessage("DRUMBOX", "starting...");

    enterStage(Stage::I2c);
    if (!i2c_.Initialize()) {
        showMessage("I2C FAILED", "");
        return FALSE;
    }

    // MIDI on UART is optional hardware; the rest works without it.
    serialReady_ = serial_.Initialize(31250);

    enterStage(Stage::Usb);
    showMessage("DRUMBOX", "usb...");
    if (!usb_.Initialize()) {
        showMessage("USB FAILED", "");
        return FALSE;
    }

    enterStage(Stage::Codec);
    showMessage("DRUMBOX", "codec...");
    if (!codec_.Initialize()) {
        showMessage("CODEC FAILED", "check CS4270/I2C");
        return FALSE;
    }

    showMessage("DRUMBOX", "card...");
    if (!emmc_.Initialize() || !sd_.mount()) {
        showMessage("NO SD CARD", "saves off");
        CTimer::SimpleMsDelay(800);
    }

    pool_.prepare(static_cast<float>(kSampleRate));
    synth_.setPool(&pool_);
    synth_.perform({SynthOp::SetMachine, static_cast<uint8_t>(kKickChannel),
                    static_cast<int8_t>(kMachineEfmDrum), 0});
    synth_.perform({SynthOp::SetMachine, static_cast<uint8_t>(kSidChannel),
                    static_cast<int8_t>(kMachineSid), 0});
    console_.loadStartup();
    console_.arm(static_cast<uint32_t>(CTimer::GetClockTicks64() / (CLOCKHZ / 1000)));
    for (MidiQueue& queue : usbQueues_) synth_.addQueue(&queue);
    synth_.addQueue(&serialQueue_);
    synth_.addQueue(&clockQueue_);

    if (!gRecordRing.allocate(kRecordRingBytes)) gRecordRing.allocate(kRecordRingBytes / 4);
    synth_.setRecordRing(&gRecordRing);
    writer_ = new RecordWriter(&sd_, &gRecordRing);
    record_ = new RecordControl(synth_, writer_);
    net_ = new NetService(&sd_, writer_);
    console_.attach(record_, net_);
    gWebBridge.setPool(&pool_);
    console_.attachWeb(&gWebBridge);
    net_->setEditor(&gWebBridge);
    new RecordTask(writer_);

    enterStage(Stage::Audio);
    showMessage("DRUMBOX", "audio...");
    sound_ = new DrumboxSound(&interrupt_, &synth_);
    if (!sound_->Start()) {
        showMessage("AUDIO FAILED", "no I2S clock?");
        return FALSE;
    }
    // The network last: WiFi takes a few seconds to come up, the sound
    // should not wait for it.
    net_->start(say, this);
    enterStage(Stage::Running);

    logger_.Write(kFrom, LogNotice, "ready: EFM drums on MIDI channel %d, SID on %d, CC %u-%u",
                  kKickChannel + 1, kSidChannel + 1, kFirstParamCc, kFirstParamCc + kMaxParams - 1);
    return TRUE;
}

void CKernel::say(const char* text, void* kernel) {
    static_cast<CKernel*>(kernel)->showMessage("DRUMBOX", text);
}

void CKernel::showMessage(const char* line1, const char* line2) {
    canvas_.clear();
    canvas_.text(0, 20, line1, 15);
    canvas_.text(0, 34, line2, 8);
    oled_.Show(canvas_);
}

void CKernel::usbMidiPacket(unsigned, u8* packet, unsigned length, unsigned device, void*) {
    if (device < 1 || device > kUsbMidiPorts || length < 1 || !(packet[0] & 0x80)) return;
    const int syncLen = syncMessageLength(packet[0]);
    if (syncLen > 0) {
        if (static_cast<int>(length) < syncLen) return;
        SyncEvent event;
        event.status = packet[0];
        event.length = static_cast<uint8_t>(syncLen);
        if (syncLen > 1) event.data1 = packet[1];
        if (syncLen > 2) event.data2 = packet[2];
        event.timeUs = CTimer::GetClockTicks();
        // Queued, not sent here: the USB send waits for a completion, and this
        // function is already running inside one.
        instance_->syncQueues_[device - 1].push(event);
        return;
    }
    if (length < 2 || packet[0] >= 0xF0) return;
    MidiMessage msg;
    msg.status = packet[0];
    msg.data1 = packet[1];
    msg.data2 = length > 2 ? packet[2] : 0;
    msg.timeUs = CTimer::GetClockTicks();
    instance_->usbQueues_[device - 1].push(msg);
}

void CKernel::usbMidiRemoved(CDevice* device, void* context) {
    const unsigned index = static_cast<unsigned>(reinterpret_cast<unsigned long>(context));
    if (index < kUsbMidiPorts && instance_->usbMidi_[index] == device) {
        instance_->usbMidi_[index] = nullptr;
    }
}

void CKernel::attachUsbMidi() {
    for (unsigned i = 0; i < kUsbMidiPorts; ++i) {
        if (usbMidi_[i]) continue;
        auto* midi = static_cast<CUSBMIDIDevice*>(
            CDeviceNameService::Get()->GetDevice("umidi", i + 1, FALSE));
        if (!midi) continue;
        midi->RegisterRemovedHandler(usbMidiRemoved,
                                     reinterpret_cast<void*>(static_cast<unsigned long>(i)));
        midi->RegisterPacketHandler(usbMidiPacket, nullptr);
        usbMidi_[i] = midi;
        logger_.Write(kFrom, LogNotice, "USB MIDI device umidi%u attached", i + 1);
    }
}

void CKernel::offerSync(unsigned source, const SyncEvent& event, unsigned nowMs) {
    const SyncDecision decision =
        clockBridge_.accept(static_cast<int>(source), event.status, nowMs, event.timeUs);
    if (decision == SyncDecision::Ignore) return;
    if (decision == SyncDecision::NewMaster) {
        if (source == kSerialSyncSource) logger_.Write(kFrom, LogNotice, "midi clock master is DIN");
        else logger_.Write(kFrom, LogNotice, "midi clock master is umidi%u", source + 1);
    }
    MidiMessage clock;
    clock.status = event.status;
    clock.data1 = event.data1;
    clock.data2 = event.data2;
    clock.timeUs = event.timeUs;
    clockQueue_.push(clock);
    u8 data[3] = {event.status, event.data1, event.data2};
    for (unsigned i = 0; i < kUsbMidiPorts; ++i) {
        if (i == source || !usbMidi_[i]) continue;
        usbMidi_[i]->SendPlainMIDI(0, data, event.length);
    }
}

void CKernel::forwardSync(unsigned nowMs) {
    SyncEvent event;
    for (unsigned source = 0; source < kUsbMidiPorts; ++source) {
        while (syncQueues_[source].pop(event)) offerSync(source, event, nowMs);
    }
}

void CKernel::pollSerialMidi(unsigned nowMs) {
    if (!serialReady_) return;
    u8 bytes[64];
    const int n = serial_.Read(bytes, sizeof bytes);
    MidiMessage msg;
    for (int i = 0; i < n; ++i) {
        const u8 byte = bytes[i];
        // Real-time bytes may sit between the two data bytes of a song position.
        if (byte >= 0xF8) {
            if (syncMessageLength(byte) == 1) {
                SyncEvent event;
                event.status = byte;
                event.length = 1;
                event.timeUs = CTimer::GetClockTicks();
                offerSync(kSerialSyncSource, event, nowMs);
            }
            continue;
        }
        if (sppNeed_ > 0) {
            if (byte < 0x80) {
                sppByte_[2 - sppNeed_] = byte;
                if (--sppNeed_ == 0) {
                    SyncEvent event;
                    event.status = 0xF2;
                    event.data1 = sppByte_[0];
                    event.data2 = sppByte_[1];
                    event.length = 3;
                    offerSync(kSerialSyncSource, event, nowMs);
                }
                continue;
            }
            sppNeed_ = 0;
        }
        if (byte == 0xF2) {
            sppNeed_ = 2;
            continue;
        }
        if (serialParser_.feed(byte, msg)) {
            msg.timeUs = CTimer::GetClockTicks();
            serialQueue_.push(msg);
        }
    }
}

void CKernel::Run() {
    PageView page(synth_);
    panel_.begin();
    unsigned lastFrame = 0;
    unsigned lastBeat = 0;
    boolean ledOn = FALSE;
    boolean menuWasOpen = FALSE;

    for (;;) {
        // Slow heartbeat on the green LED: the kernel is running.
        const unsigned nowBeat = static_cast<unsigned>(CTimer::GetClockTicks64() / (CLOCKHZ / 1000));
        if (nowBeat - lastBeat >= 500) {
            lastBeat = nowBeat;
            ledOn = !ledOn;
            if (ledOn) actLed_.On(); else actLed_.Off();
        }

        // Must run at task level to notice USB devices being plugged in.
        // Also scans once per loop: a device can finish enumerating without a
        // later plug event, and a removed slot has to be picked up again.
        const unsigned nowMs = static_cast<unsigned>(CTimer::GetClockTicks64() / (CLOCKHZ / 1000));
        forwardSync(nowMs);
        synth_.setTempoTenths(clockBridge_.tempoTenths(CTimer::GetClockTicks()));
        synth_.setPlaying(clockBridge_.playing(nowMs));
        usb_.UpdatePlugAndPlay();
        attachUsbMidi();
        pollSerialMidi(nowMs);
        console_.servicePrograms();
        record_->service();
        net_->service();
        forwardSync(nowMs);
        PanelEvent events[8];
        const int nEvents = panel_.poll(events, 8, nowMs);
        for (int i = 0; i < nEvents; ++i) console_.handle(events[i], nowMs);
        if (nowMs - lastFrame >= kFrameMs) {
            lastFrame = nowMs;
            console_.tick(nowMs, clockBridge_.playing(nowMs));
            if (console_.open()) {
                menuWasOpen = TRUE;
                if (console_.update(canvas_, nowMs)) {
                    oled_.Show(canvas_);
                    gWebBridge.showScreen(canvas_);
                }
            } else {
                if (menuWasOpen) {
                    menuWasOpen = FALSE;
                    page.invalidate();
                }
                if (page.update(canvas_, nowMs)) {
                    oled_.Show(canvas_);
                    gWebBridge.showScreen(canvas_);
                }
            }
        }
        // The display transfer above is the long stretch of this loop. Clocks
        // that arrived during it go out before the next plug-and-play scan.
        forwardSync(static_cast<unsigned>(CTimer::GetClockTicks64() / (CLOCKHZ / 1000)));
        // Let the writer and the network run. They give the CPU back when
        // they wait for the card or the air.
        scheduler_.Yield();
    }
}
