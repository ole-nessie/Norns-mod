#pragma once

#include <circle/actled.h>
#include <circle/cputhrottle.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/i2cmaster.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/nulldevice.h>
#include <circle/sched/scheduler.h>
#include <circle/screen.h>
#include <circle/serial.h>
#include <circle/spimaster.h>
#include <circle/timer.h>
#include <circle/types.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/usb/usbmidi.h>
#include <SDCard/emmc.h>

#include "cs4270.h"
#include "drumbox_sound.h"
#include "machines.h"
#include "midi.h"
#include "midi_sync.h"
#include "net_service.h"
#include "recorder.h"
#include "panel.h"
#include "sd_storage.h"
#include "ssd1322.h"
#include "synth.h"
#include "ui/canvas.h"
#include "ui/console.h"

class CKernel {
public:
    CKernel();

    boolean Initialize();
    void Run();

    // After a failed Initialize(): blinks the green LED N times in a loop,
    // N = the stage that failed. Never returns.
    void BlinkFailedStage();

private:
    enum class Stage { System = 1, Display, I2c, Usb, Codec, Audio, Running };

    void enterStage(Stage stage);

    void attachUsbMidi();
    void pollSerialMidi(unsigned nowMs);
    // USB clock is queued in the receive handler and sent from here. Sending
    // from the handler would wait inside the USB completion and never finish.
    void forwardSync(unsigned nowMs);
    void offerSync(unsigned source, const SyncEvent& event, unsigned nowMs);
    void showMessage(const char* line1, const char* line2);

    static void usbMidiPacket(unsigned cable, u8* packet, unsigned length, unsigned device,
                              void* param);
    static void usbMidiRemoved(CDevice* device, void* context);

    // Construction order matters (Circle's system objects first).
    CActLED actLed_;
    CKernelOptions options_;
    CDeviceNameService deviceNames_;
    CCPUThrottle cpu_;      // the Pi 3 boots at a reduced clock otherwise
    CScreenDevice screen_;  // HDMI log output, handy for debugging
    CNullDevice nullLog_;
    CExceptionHandler exceptions_;
    CInterruptSystem interrupt_;
    CTimer timer_;
    CLogger logger_;
    // Tasks: the recorder's writer and the network. The main loop yields to
    // them every pass; the audio IRQ is not affected.
    CScheduler scheduler_;
    CUSBHCIDevice usb_;
    CEMMCDevice emmc_;
    CI2CMaster i2c_;
    CSPIMaster spi_;
    CSerialDevice serial_;  // DIN MIDI in on the UART RX pin (GPIO15), 31250 baud

    Cs4270 codec_;
    Ssd1322 oled_;
    Canvas canvas_;

    SdStorage sd_;
    // CKernel lives on main()'s stack (128 KB in Circle), and the audio IRQ
    // runs on top of it. The big buffers are static members, outside the object.
    static MachinePool pool_;
    Synth synth_;
    Console console_;
    Panel panel_;
    DrumboxSound* sound_ = nullptr;

    static constexpr int kUsbMidiPorts = 4;
    static constexpr unsigned kSerialSyncSource = kUsbMidiPorts;
    static MidiQueue usbQueues_[kUsbMidiPorts];  // one producer IRQ per USB device
    static SpscQueue<SyncEvent, 64> syncQueues_[kUsbMidiPorts];
    static MidiQueue serialQueue_;               // producer: main loop
    // The clock master's clock and transport, for the recorder. Producer: main loop.
    static MidiQueue clockQueue_;
    RecordWriter* writer_ = nullptr;
    RecordControl* record_ = nullptr;
    NetService* net_ = nullptr;
    static void say(const char* text, void* kernel);
    MidiParser serialParser_;
    MidiClockBridge clockBridge_;
    int sppNeed_ = 0;
    uint8_t sppByte_[2] = {};
    CUSBMIDIDevice* usbMidi_[kUsbMidiPorts] = {};
    boolean serialReady_ = FALSE;
    Stage stage_ = Stage::System;

    static CKernel* instance_;
};
