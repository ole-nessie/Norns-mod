#include "web_thread.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdio>

#include "web_server.h"

namespace {

class SocketConnection : public WebConnection {
public:
    explicit SocketConnection(int fd) : fd_(fd) {}
    int receive(void* buffer, int len) override {
        return static_cast<int>(recv(fd_, buffer, static_cast<size_t>(len), 0));
    }
    bool send(const void* data, int len) override {
        const char* p = static_cast<const char*>(data);
        while (len > 0) {
            const ssize_t n = ::send(fd_, p, static_cast<size_t>(len), 0);
            if (n <= 0) return false;
            p += n;
            len -= static_cast<int>(n);
        }
        return true;
    }

private:
    int fd_;
};

}  // namespace

bool WebThread::start(WebServer* server, int port) {
    server_ = server;
    listen_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_ < 0) return false;
    int yes = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || listen(listen_, 8) != 0) {
        std::fprintf(stderr, "web: port %d is busy\n", port);
        ::close(listen_);
        listen_ = -1;
        return false;
    }
    running_ = true;
    thread_ = std::thread([this] { run(); });
    std::fprintf(stderr, "web: http://127.0.0.1:%d\n", port);
    return true;
}

void WebThread::stop() {
    running_ = false;
    if (listen_ >= 0) {
        shutdown(listen_, SHUT_RDWR);
        ::close(listen_);
        listen_ = -1;
    }
    if (thread_.joinable()) thread_.join();
}

void WebThread::run() {
    while (running_) {
        const int fd = accept(listen_, nullptr, nullptr);
        if (fd < 0) continue;
        timeval timeout = {10, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
        SocketConnection connection(fd);
        server_->serve(connection);
        ::close(fd);
    }
}
