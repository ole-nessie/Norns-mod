#include "file_storage.h"

#include <sys/stat.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>

FileStorage::FileStorage() {
    const char* home = std::getenv("HOME");
    dir_ = home ? std::string(home) + "/.drumbox" : ".drumbox";
    ready_ = mkdir(dir_.c_str(), 0755) == 0 || errno == EEXIST;
}

std::string FileStorage::path(const char* name) const { return dir_ + "/" + name; }

bool FileStorage::read(const char* name, uint8_t* buf, int cap, int* len) {
    *len = 0;
    if (!ready_) return false;
    FILE* f = std::fopen(path(name).c_str(), "rb");
    if (!f) return false;
    *len = static_cast<int>(std::fread(buf, 1, static_cast<size_t>(cap), f));
    std::fclose(f);
    return *len > 0;
}

bool FileStorage::write(const char* name, const uint8_t* buf, int len) {
    if (!ready_) return false;
    FILE* f = std::fopen(path(name).c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(buf, 1, static_cast<size_t>(len), f) == static_cast<size_t>(len);
    std::fflush(f);
    std::fclose(f);
    return ok;
}

// ---------------------------------------------------------------- DesktopFiles

#include <dirent.h>

DesktopFiles::DesktopFiles() {
    const char* home = std::getenv("HOME");
    dir_ = home ? std::string(home) + "/.drumbox" : ".drumbox";
    mkdir(dir_.c_str(), 0755);
    mkdir((dir_ + "/card").c_str(), 0755);
    ready_ = true;
}

DesktopFiles::~DesktopFiles() {
    for (void*& f : files_) {
        if (f) std::fclose(static_cast<FILE*>(f));
        f = nullptr;
    }
}

std::string DesktopFiles::full(const char* path) const {
    if (path[0] == '/') return dir_ + "/card" + path;
    return dir_ + "/" + path;
}

bool DesktopFiles::makeDir(const char* path) {
    return mkdir(full(path).c_str(), 0755) == 0 || errno == EEXIST;
}

int DesktopFiles::open(const char* path, bool create) {
    FILE* f = std::fopen(full(path).c_str(), create ? "w+b" : "r+b");
    if (!f && !create) f = std::fopen(full(path).c_str(), "rb");
    if (!f) return -1;
    std::lock_guard<std::mutex> lock(mu_);
    for (int h = 0; h < kHandles; ++h) {
        if (!files_[h]) {
            files_[h] = f;
            return h;
        }
    }
    std::fclose(f);
    return -1;
}

bool DesktopFiles::append(int h, const void* data, uint32_t len) {
    FILE* f = static_cast<FILE*>(files_[h]);
    if (!f || std::fseek(f, 0, SEEK_END) != 0) return false;
    return std::fwrite(data, 1, len, f) == len;
}

bool DesktopFiles::writeAt(int h, uint32_t offset, const void* data, uint32_t len) {
    FILE* f = static_cast<FILE*>(files_[h]);
    if (!f || std::fseek(f, static_cast<long>(offset), SEEK_SET) != 0) return false;
    const bool ok = std::fwrite(data, 1, len, f) == len;
    std::fflush(f);
    return ok;
}

int DesktopFiles::readAt(int h, uint32_t offset, void* data, uint32_t len) {
    FILE* f = static_cast<FILE*>(files_[h]);
    if (!f || std::fseek(f, static_cast<long>(offset), SEEK_SET) != 0) return -1;
    return static_cast<int>(std::fread(data, 1, len, f));
}

uint32_t DesktopFiles::size(int h) {
    FILE* f = static_cast<FILE*>(files_[h]);
    if (!f || std::fseek(f, 0, SEEK_END) != 0) return 0;
    return static_cast<uint32_t>(std::ftell(f));
}

void DesktopFiles::close(int h) {
    std::lock_guard<std::mutex> lock(mu_);
    if (h < 0 || h >= kHandles || !files_[h]) return;
    std::fclose(static_cast<FILE*>(files_[h]));
    files_[h] = nullptr;
}

bool DesktopFiles::remove(const char* path) { return std::remove(full(path).c_str()) == 0; }

bool DesktopFiles::rename(const char* from, const char* to) {
    return std::rename(full(from).c_str(), full(to).c_str()) == 0;
}

int DesktopFiles::list(const char* dir, FileInfo* out, int cap) {
    DIR* d = opendir(full(dir).c_str());
    if (!d) return 0;
    int n = 0;
    while (dirent* e = readdir(d)) {
        if (n >= cap) break;
        if (e->d_name[0] == '.') continue;
        struct stat st;
        const std::string path = full(dir) + "/" + e->d_name;
        if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
        std::snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
        out[n].size = static_cast<uint32_t>(st.st_size);
        ++n;
    }
    closedir(d);
    return n;
}
