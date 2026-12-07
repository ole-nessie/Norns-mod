#include "web_bridge.h"

#include <string.h>

void WebBridge::publish(const WebSnapshot& snapshot) {
    __atomic_add_fetch(&generation_, 1u, __ATOMIC_ACQ_REL);  // odd: writing
    memcpy(&snapshot_, &snapshot, sizeof snapshot_);
    __atomic_add_fetch(&generation_, 1u, __ATOMIC_ACQ_REL);  // even: stable
}

bool WebBridge::read(WebSnapshot& out) const {
    // On the Pi the tasks only switch where one waits, so a copy is never
    // torn; on the desktop the web thread may race the main loop: retry.
    for (int tries = 0; tries < 1000; ++tries) {
        const uint32_t before = __atomic_load_n(&generation_, __ATOMIC_ACQUIRE);
        if (before == 0) return false;
        if (before & 1u) continue;
        memcpy(&out, &snapshot_, sizeof out);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&generation_, __ATOMIC_ACQUIRE) == before) return true;
    }
    return false;
}

void webCleanName(const char* in, char* out9) {
    int n = 0;
    for (int i = 0; in && in[i] && n < 8; ++i) {
        char ch = in[i];
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == ' ';
        out9[n++] = ok ? ch : '-';
    }
    while (n > 0 && out9[n - 1] == ' ') --n;
    out9[n] = '\0';
}
