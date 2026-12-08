#pragma once

#include <stdint.h>

#include "storage.h"

class WebBridge;

// The page at http://drumbox.local: recordings to download or delete, and a
// firmware upload. Platform-free: the Pi feeds it a TCP socket, the desktop
// simulator a POSIX one, the tests a string. One request per connection.

class WebConnection {
public:
    virtual ~WebConnection() = default;
    // Bytes read (> 0), 0 when the other side closed, < 0 on error or timeout.
    virtual int receive(void* buffer, int len) = 0;
    virtual bool send(const void* data, int len) = 0;
};

class WebHost {
public:
    virtual ~WebHost() = default;
    // A take is being written: downloads and deletes wait, so the card keeps up.
    virtual bool recordingBusy() const = 0;
    // /kernel8.new is on the card and passed the checks. The norns asks the
    // player before it is used.
    virtual void firmwareArrived() = 0;
    virtual const char* version() const = 0;
};

// Every drumbox firmware carries this text; an upload without it is refused.
extern const char kFirmwareMagic[];

class WebServer {
public:
    WebServer(FileStore* files, WebHost* host) : files_(files), host_(host) {}

    void serve(WebConnection& connection);
    // The editor and library (/api/...). Without it the page has recordings only.
    void setEditor(WebBridge* bridge) { bridge_ = bridge; }

    static constexpr uint32_t kMaxFirmwareBytes = 32u * 1024u * 1024u;
    static constexpr uint32_t kMinFirmwareBytes = 64u * 1024u;

private:
    bool readHeader(WebConnection& c);
    void page(WebConnection& c);
    void download(WebConnection& c, const char* name);
    void remove(WebConnection& c, const char* name);
    void firmware(WebConnection& c);
    void reply(WebConnection& c, int status, const char* text);
    // web_api.cpp
    void api(WebConnection& c);
    void meta(WebConnection& c);
    void state(WebConnection& c);
    void screen(WebConnection& c);
    void op(WebConnection& c);
    void projectDownload(WebConnection& c, int slot);
    void projectUpload(WebConnection& c, int slot);
    // The query's value for `key`, decoded, or false when it is missing.
    bool query(const char* key, char* out, int cap) const;
    long queryNumber(const char* key, long fallback) const;

    FileStore* files_;
    WebHost* host_;
    WebBridge* bridge_ = nullptr;
    char header_[2048];
    int headerLen_ = 0;
    int bodyStart_ = 0;      // body bytes already in header_
    char method_[8] = {};
    char path_[96] = {};
    char query_[160] = {};
    uint32_t contentLength_ = 0;
};
