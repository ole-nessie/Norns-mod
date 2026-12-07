#pragma once

#include <circle/sched/task.h>

#include "host.h"
#include "recorder.h"
#include "sd_storage.h"
#include "web_bridge.h"
#include "web_server.h"

class CBcm4343Device;
class CNetSubSystem;
class CWPASupplicant;

// Drains the recording ring to the card. A task of its own: with
// NO_BUSY_WAIT a slow card write lets the main loop run on.
class RecordTask : public CTask {
public:
    explicit RecordTask(RecordWriter* writer) : writer_(writer) {}
    void Run() override;

private:
    RecordWriter* writer_;
};

// The network (WiFi or the Ethernet socket), drumbox.local, the web page,
// and the firmware swap. Starts at power-up when the saved mode says so.
class NetService : public Host, public WebHost {
public:
    NetService(SdStorage* card, const RecordWriter* writer) : card_(card), writer_(writer) {}

    // At startup, after the card is mounted. Shows progress through `say`.
    void start(void (*say)(const char*, void*), void* context);
    // Every main-loop pass: notices DHCP and starts the page.
    void service();

    // Host
    NetStatus netStatus() const override { return status_; }
    NetMode savedNetMode() const override { return saved_; }
    void saveNetMode(NetMode mode) override;
    bool firmwareWaiting() const override { return firmwareWaiting_; }
    void installFirmware() override;
    void discardFirmware() override;

    // The editor and library on the page. Call before start().
    void setEditor(WebBridge* bridge) { editor_ = bridge; }

    // WebHost
    bool recordingBusy() const override { return writer_ && writer_->active(); }
    void firmwareArrived() override { firmwareWaiting_ = true; }
    const char* version() const override;

private:
    SdStorage* card_;
    const RecordWriter* writer_;
    NetMode saved_ = NetMode::Off;
    NetStatus status_;
    volatile bool firmwareWaiting_ = false;
    CBcm4343Device* wlan_ = nullptr;
    CNetSubSystem* net_ = nullptr;
    CWPASupplicant* supplicant_ = nullptr;
    WebServer* web_ = nullptr;
    WebBridge* editor_ = nullptr;
    bool serving_ = false;
};
