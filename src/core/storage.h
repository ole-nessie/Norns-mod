#pragma once

#include <stdint.h>

// File names only, such as "state_a.bin". The implementation adds its folder.
class Storage {
public:
    virtual ~Storage() = default;
    virtual bool ready() const = 0;
    virtual bool read(const char* name, uint8_t* buf, int cap, int* len) = 0;
    virtual bool write(const char* name, const uint8_t* buf, int len) = 0;
};

struct FileInfo {
    char name[48];
    uint32_t size;
};

// Open files, for recordings, downloads and firmware. A path is relative to
// the drumbox folder ("rec/take001-master.wav"); one starting with '/' is
// from the card's root ("/kernel8.img"). Several tasks may use it at once on
// the Pi, but never the same handle.
class FileStore {
public:
    virtual ~FileStore() = default;
    virtual bool ready() const = 0;
    virtual bool makeDir(const char* path) = 0;
    // Returns a handle >= 0, or -1. `create` makes a new empty file for writing.
    virtual int open(const char* path, bool create) = 0;
    virtual bool append(int handle, const void* data, uint32_t len) = 0;
    // Overwrites bytes inside the file; the next append goes to the end again.
    virtual bool writeAt(int handle, uint32_t offset, const void* data, uint32_t len) = 0;
    // Bytes read, or -1.
    virtual int readAt(int handle, uint32_t offset, void* data, uint32_t len) = 0;
    virtual uint32_t size(int handle) = 0;
    virtual void close(int handle) = 0;
    virtual bool remove(const char* path) = 0;
    virtual bool rename(const char* from, const char* to) = 0;
    // Plain files in a folder, up to `cap`. Returns how many.
    virtual int list(const char* dir, FileInfo* out, int cap) = 0;
};
