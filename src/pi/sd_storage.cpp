#include "sd_storage.h"

#include <string.h>

bool SdStorage::mount() {
    ready_ = false;
    if (f_mount(&fs_, "SD:", 1) != FR_OK) return false;
    const FRESULT made = f_mkdir("SD:/drumbox");
    if (made != FR_OK && made != FR_EXIST) return false;
    ready_ = true;
    return true;
}

bool SdStorage::path(const char* name, char* out) const {
    const char* prefix = "SD:/drumbox/";
    int n = 0;
    for (; prefix[n]; ++n) out[n] = prefix[n];
    for (int i = 0; name[i] && n < 40; ++i) out[n++] = name[i];
    out[n] = '\0';
    return name[0] != '\0';
}

bool SdStorage::read(const char* name, uint8_t* buf, int cap, int* len) {
    *len = 0;
    if (!ready_) return false;
    char full[48];
    if (!path(name, full)) return false;
    FIL file;
    if (f_open(&file, full, FA_READ) != FR_OK) return false;
    UINT got = 0;
    const bool ok = f_read(&file, buf, static_cast<UINT>(cap), &got) == FR_OK;
    f_close(&file);
    *len = static_cast<int>(got);
    return ok && got > 0;
}

bool SdStorage::write(const char* name, const uint8_t* buf, int len) {
    if (!ready_) return false;
    char full[48];
    if (!path(name, full)) return false;
    FIL file;
    if (f_open(&file, full, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    UINT wrote = 0;
    const bool ok = f_write(&file, buf, static_cast<UINT>(len), &wrote) == FR_OK && wrote == static_cast<UINT>(len);
    f_sync(&file);
    f_close(&file);
    return ok;
}

bool SdStorage::fullPath(const char* path, char* out, int cap) {
    const char* prefix = path[0] == '/' ? "SD:" : "SD:/drumbox/";
    int n = 0;
    for (; prefix[n] && n < cap - 1; ++n) out[n] = prefix[n];
    for (int i = 0; path[i] && n < cap - 1; ++i) out[n++] = path[i];
    out[n] = '\0';
    return path[0] != '\0' && n < cap - 1;
}

bool SdStorage::makeDir(const char* dir) {
    char full[80];
    if (!ready_ || !fullPath(dir, full, sizeof full)) return false;
    const FRESULT made = f_mkdir(full);
    return made == FR_OK || made == FR_EXIST;
}

int SdStorage::open(const char* file, bool create) {
    char full[80];
    if (!ready_ || !fullPath(file, full, sizeof full)) return -1;
    // Tasks switch only where they wait, so claiming a slot needs no lock.
    int h = 0;
    while (h < kHandles && used_[h]) ++h;
    if (h == kHandles) return -1;
    used_[h] = true;
    const BYTE mode = create ? (FA_READ | FA_WRITE | FA_CREATE_ALWAYS) : (FA_READ | FA_WRITE | FA_OPEN_EXISTING);
    FRESULT result = f_open(&files_[h], full, mode);
    if (result != FR_OK && !create) result = f_open(&files_[h], full, FA_READ);
    if (result != FR_OK) {
        used_[h] = false;
        return -1;
    }
    return h;
}

bool SdStorage::append(int h, const void* data, uint32_t len) {
    if (h < 0 || h >= kHandles || !used_[h]) return false;
    FIL* f = &files_[h];
    if (f_tell(f) != f_size(f) && f_lseek(f, f_size(f)) != FR_OK) return false;
    UINT wrote = 0;
    return f_write(f, data, len, &wrote) == FR_OK && wrote == len;
}

bool SdStorage::writeAt(int h, uint32_t offset, const void* data, uint32_t len) {
    if (h < 0 || h >= kHandles || !used_[h]) return false;
    FIL* f = &files_[h];
    UINT wrote = 0;
    const bool ok = f_lseek(f, offset) == FR_OK && f_write(f, data, len, &wrote) == FR_OK && wrote == len;
    // The directory entry gets the size too, so a power cut leaves a file that opens.
    f_sync(f);
    return ok;
}

int SdStorage::readAt(int h, uint32_t offset, void* data, uint32_t len) {
    if (h < 0 || h >= kHandles || !used_[h]) return -1;
    FIL* f = &files_[h];
    UINT got = 0;
    if (f_tell(f) != offset && f_lseek(f, offset) != FR_OK) return -1;
    if (f_read(f, data, len, &got) != FR_OK) return -1;
    return static_cast<int>(got);
}

uint32_t SdStorage::size(int h) {
    if (h < 0 || h >= kHandles || !used_[h]) return 0;
    return static_cast<uint32_t>(f_size(&files_[h]));
}

void SdStorage::close(int h) {
    if (h < 0 || h >= kHandles || !used_[h]) return;
    f_close(&files_[h]);
    used_[h] = false;
}

bool SdStorage::remove(const char* file) {
    char full[80];
    return ready_ && fullPath(file, full, sizeof full) && f_unlink(full) == FR_OK;
}

bool SdStorage::rename(const char* from, const char* to) {
    char a[80];
    char b[80];
    if (!ready_ || !fullPath(from, a, sizeof a) || !fullPath(to, b, sizeof b)) return false;
    return f_rename(a, b) == FR_OK;
}

int SdStorage::list(const char* dir, FileInfo* out, int cap) {
    char full[80];
    if (!ready_ || !fullPath(dir, full, sizeof full)) return 0;
    DIR d;
    if (f_opendir(&d, full) != FR_OK) return 0;
    int n = 0;
    FILINFO info;
    while (n < cap && f_readdir(&d, &info) == FR_OK && info.fname[0]) {
        if (info.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
        int i = 0;
        for (; info.fname[i] && i < static_cast<int>(sizeof out[n].name) - 1; ++i) out[n].name[i] = info.fname[i];
        out[n].name[i] = '\0';
        out[n].size = static_cast<uint32_t>(info.fsize);
        ++n;
    }
    f_closedir(&d);
    return n;
}
