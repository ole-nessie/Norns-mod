#pragma once

#include <atomic>
#include <thread>

class WebServer;

// Serves the drumbox page on 127.0.0.1:<port>, one connection at a time,
// like the Pi does on port 80.
class WebThread {
public:
    bool start(WebServer* server, int port);
    void stop();

private:
    void run();

    WebServer* server_ = nullptr;
    int listen_ = -1;
    std::atomic<bool> running_{false};
    std::thread thread_;
};
