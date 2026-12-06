#pragma once

#include <fatfs/ff.h>

#include "storage.h"

// Files live in SD:/drumbox/ on the Pi's SD card. Mount failure leaves the
// synth running; saves then report that the card is unavailable.
// FatFs is built re-entrant, so the recorder's writer task, the web task and
// the main loop may use the card at once (each with its own files).
class SdStorage : public Storage, public FileStore {
public:
    bool mount();
    bool ready() const override { return ready_; }
    bool read(const char* name, uint8_t* buf, int cap, int* len) override;
    bool write(const char* name, const uint8_t* buf, int len) override;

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
    // "SD:/drumbox/<path>", or "SD:<path>" for a path from the root.
    static bool fullPath(const char* path, char* out, int cap);

private:
    bool path(const char* name, char* out) const;

    static constexpr int kHandles = 24;  // a take's 17 tracks, a download, spares
    FATFS fs_{};
    bool ready_ = false;
    FIL files_[kHandles];
    bool used_[kHandles] = {};
};
