#include "net_service.h"

#include <circle/logger.h>
#include <circle/net/in.h>
#include <circle/net/mdnsdaemon.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/scheduler.h>
#include <circle/startup.h>
#include <circle/string.h>
#include <wlan/bcm4343.h>
#include <wlan/hostap/wpa_supplicant/wpasupplicant.h>

namespace {

const char kFrom[] = "net";
const char kModeFile[] = "net.cfg";
const char kWifiConfig[] = "SD:/wpa_supplicant.conf";
const char kWifiFirmware[] = "SD:/firmware/";
const char kHostname[] = "drumbox";
const char kVersion[] = "pi " __DATE__ " " __TIME__;

class SocketConnection : public WebConnection {
public:
    explicit SocketConnection(CSocket* socket) : socket_(socket) {}
    int receive(void* buffer, int len) override {
        const int n = socket_->Receive(buffer, static_cast<unsigned>(len), 0);
        return n;
    }
    bool send(const void* data, int len) override {
        return len <= 0 || socket_->Send(data, static_cast<unsigned>(len), 0) == len;
    }

private:
    CSocket* socket_;
};

// Accepts one connection at a time on port 80 and serves it.
class WebTask : public CTask {
public:
    WebTask(CNetSubSystem* net, WebServer* server) : CTask(0x10000), net_(net), server_(server) {}
    void Run() override {
        CSocket listener(net_, IPPROTO_TCP);
        if (listener.Bind(80) < 0 || listener.Listen(8) < 0) {
            CLogger::Get()->Write(kFrom, LogError, "cannot listen on port 80");
            return;
        }
        for (;;) {
            CIPAddress from;
            u16 port = 0;
            CSocket* connection = listener.Accept(&from, &port);
            if (!connection) {
                CScheduler::Get()->MsSleep(100);
                continue;
            }
            connection->SetOptionReceiveTimeout(10 * 1000000);
            SocketConnection c(connection);
            server_->serve(c);
            delete connection;
        }
    }

private:
    CNetSubSystem* net_;
    WebServer* server_;
};

bool fileExists(const char* path) {
    FILINFO info;
    return f_stat(path, &info) == FR_OK;
}

}  // namespace

void RecordTask::Run() {
    for (;;) {
        // More waiting: only let the others have a turn. Else rest a little.
        if (writer_->service()) CScheduler::Get()->Yield();
        else CScheduler::Get()->MsSleep(5);
    }
}

const char* NetService::version() const { return kVersion; }

void NetService::saveNetMode(NetMode mode) {
    saved_ = mode;
    const uint8_t byte = static_cast<uint8_t>(mode);
    card_->write(kModeFile, &byte, 1);
}

void NetService::start(void (*say)(const char*, void*), void* context) {
    uint8_t byte = 0;
    int len = 0;
    if (card_->ready() && card_->read(kModeFile, &byte, 1, &len) && len == 1 && byte <= 2) {
        saved_ = static_cast<NetMode>(byte);
    }
    status_.mode = saved_;
    if (saved_ == NetMode::Off) return;
    if (!card_->ready()) {
        status_.state = NetState::Failed;
        return;
    }

    TNetDeviceType type = NetDeviceTypeEthernet;
    if (saved_ == NetMode::Wifi) {
        if (!fileExists(kWifiConfig)) {
            status_.state = NetState::NoConfig;
            return;
        }
        say("wifi...", context);
        status_.state = NetState::Starting;
        wlan_ = new CBcm4343Device(kWifiFirmware);
        if (!wlan_->Initialize()) {
            CLogger::Get()->Write(kFrom, LogError, "WLAN did not start (firmware in SD:/firmware/?)");
            status_.state = NetState::Failed;
            return;
        }
        type = NetDeviceTypeWLAN;
    } else {
        say("network...", context);
    }
    net_ = new CNetSubSystem(0, 0, 0, 0, kHostname, type);
    if (!net_->Initialize(FALSE)) {
        status_.state = NetState::Failed;
        return;
    }
    if (saved_ == NetMode::Wifi) {
        supplicant_ = new CWPASupplicant(kWifiConfig);
        if (!supplicant_->Initialize()) {
            status_.state = NetState::Failed;
            return;
        }
    }
    status_.state = NetState::Connecting;
}

void NetService::service() {
    if (!net_ || serving_ || !net_->IsRunning()) return;
    CString address;
    net_->GetConfig()->GetIPAddress()->Format(&address);
    int i = 0;
    for (const char* p = address; *p && i < static_cast<int>(sizeof status_.address) - 1; ++p) {
        status_.address[i++] = *p;
    }
    status_.address[i] = '\0';
    CmDNSDaemon::Get();  // answers drumbox.local
    web_ = new WebServer(card_, this);
    web_->setEditor(editor_);
    new WebTask(net_, web_);
    serving_ = true;
    status_.state = NetState::Up;
    CLogger::Get()->Write(kFrom, LogNotice, "http://%s.local/ (%s)", kHostname, address.c_str());
}

void NetService::installFirmware() {
    if (!firmwareWaiting_) return;
    // Keep the running one as kernel8.old: if the new one does not start,
    // rename it back on a computer.
    card_->remove("/kernel8.old");
    if (!card_->rename("/kernel8.img", "/kernel8.old") || !card_->rename("/kernel8.new", "/kernel8.img")) {
        CLogger::Get()->Write(kFrom, LogError, "firmware swap failed");
        card_->rename("/kernel8.old", "/kernel8.img");
        firmwareWaiting_ = false;
        return;
    }
    CLogger::Get()->Write(kFrom, LogNotice, "new firmware in place, restarting");
    CScheduler::Get()->MsSleep(200);
    reboot();
}

void NetService::discardFirmware() {
    card_->remove("/kernel8.new");
    firmwareWaiting_ = false;
}
