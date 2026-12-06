#pragma once

#include <stdint.h>

// What the platform offers the console beyond sound and files: the network
// and firmware updates. The desktop simulator offers a stand-in.
enum class NetMode : uint8_t { Off = 0, Wifi, Cable };
enum class NetState : uint8_t { Off = 0, NoConfig, Starting, Connecting, Up, Failed };

struct NetStatus {
    NetMode mode = NetMode::Off;      // as running now
    NetState state = NetState::Off;
    char address[16] = {};            // "192.168.1.23" when up
};

class Host {
public:
    virtual ~Host() = default;
    virtual NetStatus netStatus() const = 0;
    // The mode for the next start; the network starts only at power-up.
    virtual NetMode savedNetMode() const = 0;
    virtual void saveNetMode(NetMode mode) = 0;
    // A new firmware came in over the network and passed its checks.
    virtual bool firmwareWaiting() const = 0;
    // Puts it in place of the running one and restarts. Keeps the old one
    // as kernel8.old on the card.
    virtual void installFirmware() = 0;
    virtual void discardFirmware() = 0;
};
