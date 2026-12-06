#pragma once

#include <mutex>
#include <string>

#include "storage.h"

// Saves under ~/.drumbox/ so the simulator can test sets without the Pi.
class FileStorage : public Storage {
public:
    FileStorage();
    bool ready() const override { return ready_; }
    bool read(const char* name, uint8_t* buf, int cap, int* len) override;
    bool write(const char* name, const uint8_t* buf, int len) override;

private:
    std::string path(const char* name) const;

    std::string dir_;
    bool ready_ = false;
};

// Recordings and uploads for the simulator: paths under ~/.drumbox/, and
// "/name" (the card's root on the Pi) under ~/.drumbox/card/.
class DesktopFiles : public FileStore {
public:
    DesktopFiles();
    ~DesktopFiles() override;
    bool ready() const override { return ready_; }
    bool makeDir(const char* path) override;
    int open(const char* path, bool create) override;
    bool append(int handle, const void* data, uint32_t len) override;
    bool writeAt(int handle, uint32_t offset, const void* data, uint32_t len) override;
    int readAt(int handle, uint32_t offset, void* data, uint32_t len) override;
    uint32_t size(int handle) override;
    void close(int handle) override;
    bool remove(const char* path) override;
    bool rename(const char* from, const char* to) override;
    int list(const char* dir, FileInfo* out, int cap) override;
    std::string full(const char* path) const;

private:
    static constexpr int kHandles = 32;
    std::string dir_;
    bool ready_ = false;
    void* files_[kHandles] = {};  // FILE*
    std::mutex mu_;
};
