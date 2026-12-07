#pragma once

#include <string.h>

#include "web_server.h"

// Buffers small writes into one send.
class Out {
public:
    explicit Out(WebConnection& c) : c_(c) {}
    ~Out() { flush(); }
    Out& operator<<(const char* text) {
        const int n = static_cast<int>(strlen(text));
        if (used_ + n > static_cast<int>(sizeof buf_)) flush();
        if (n > static_cast<int>(sizeof buf_)) {
            ok_ = ok_ && c_.send(text, n);
            return *this;
        }
        memcpy(buf_ + used_, text, static_cast<size_t>(n));
        used_ += n;
        return *this;
    }
    Out& num(long value) {
        char tmp[24];
        char* p = tmp + sizeof tmp;
        *--p = '\0';
        const bool negative = value < 0;
        unsigned long v = negative ? 0ul - static_cast<unsigned long>(value) : static_cast<unsigned long>(value);
        do {
            *--p = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v > 0);
        if (negative) *--p = '-';
        return *this << p;
    }
    // A JSON string of at most `max` characters of `text`, quotes included.
    Out& str(const char* text, int max = 64) {
        char tmp[2 + 6 * 64 + 1];
        if (max > 64) max = 64;
        int n = 0;
        tmp[n++] = '"';
        for (int i = 0; i < max && text && text[i]; ++i) {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            if (c == '"' || c == '\\') {
                tmp[n++] = '\\';
                tmp[n++] = static_cast<char>(c);
            } else if (c < 0x20 || c >= 0x7f) {
                tmp[n++] = '?';
            } else {
                tmp[n++] = static_cast<char>(c);
            }
        }
        tmp[n++] = '"';
        tmp[n] = '\0';
        return *this << tmp;
    }
    void flush() {
        if (used_ > 0) ok_ = ok_ && c_.send(buf_, used_);
        used_ = 0;
    }

private:
    WebConnection& c_;
    char buf_[1400];
    int used_ = 0;
    bool ok_ = true;
};
