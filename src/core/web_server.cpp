#include "web_server.h"

#include <string.h>

extern const char kFirmwareMagic[] = "DRUMBOX-FIRMWARE-1";

namespace {

constexpr int kMaxFiles = 512;
FileInfo gFiles[kMaxFiles];
uint8_t gChunk[16384];

const char kFirmwarePath[] = "/kernel8.new";

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool startsWithNoCase(const char* text, const char* prefix) {
    for (; *prefix; ++text, ++prefix) {
        if (lower(*text) != lower(*prefix)) return false;
    }
    return true;
}

// Recording names only: letters, digits, dot, dash, underscore, ending .wav.
bool safeName(const char* name) {
    const int n = static_cast<int>(strlen(name));
    if (n < 5 || n > 44 || name[0] == '.') return false;
    for (int i = 0; i < n; ++i) {
        const char c = name[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '-' || c == '_';
        if (!ok) return false;
    }
    return startsWithNoCase(name + n - 4, ".wav");
}

char* putText(char* dst, const char* text) {
    while (*text) *dst++ = *text++;
    *dst = '\0';
    return dst;
}

char* putNumber(char* dst, uint32_t value) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value > 0);
    while (n > 0) *dst++ = tmp[--n];
    *dst = '\0';
    return dst;
}

// "12.3 MB", "456 KB".
char* putSize(char* dst, uint32_t bytes) {
    if (bytes >= 1024u * 1024u) {
        const uint32_t tenths = static_cast<uint32_t>((static_cast<uint64_t>(bytes) * 10 + 524288) / 1048576);
        dst = putNumber(dst, tenths / 10);
        *dst++ = '.';
        *dst++ = static_cast<char>('0' + tenths % 10);
        return putText(dst, " MB");
    }
    return putText(putNumber(dst, (bytes + 1023) / 1024), " KB");
}

// "take012" from "take012-master.wav"; empty for other names.
void takeOf(const char* name, char* out) {
    out[0] = '\0';
    if (strncmp(name, "take", 4) != 0) return;
    int i = 4;
    while (name[i] >= '0' && name[i] <= '9' && i < 12) ++i;
    if (i == 4) return;
    memcpy(out, name, static_cast<size_t>(i));
    out[i] = '\0';
}

int numberAfter(const char* text) {
    int v = 0;
    while (*text >= '0' && *text <= '9') v = v * 10 + (*text++ - '0');
    return v;
}

// Newest take first; inside a take the master, then the channels, then effects.
bool listedBefore(const FileInfo& a, const FileInfo& b) {
    char ta[12];
    char tb[12];
    takeOf(a.name, ta);
    takeOf(b.name, tb);
    const int na = ta[0] ? numberAfter(ta + 4) : -1;
    const int nb = tb[0] ? numberAfter(tb + 4) : -1;
    if (na != nb) return na > nb;
    auto rank = [](const char* name) { return strstr(name, "-master") ? 0 : strstr(name, "-fx") ? 2 : 1; };
    if (rank(a.name) != rank(b.name)) return rank(a.name) < rank(b.name);
    return strcmp(a.name, b.name) < 0;
}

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

const char kStyle[] =
    "<style>"
    "body{font:15px/1.4 -apple-system,system-ui,sans-serif;max-width:720px;margin:0 auto;padding:16px;"
    "background:#111;color:#ddd}"
    "h1{font-size:22px;margin:0}h2{font-size:16px;margin:28px 0 8px;color:#fff}"
    ".v{color:#888;margin:2px 0 0}.warn{background:#5a3b00;padding:8px 10px;border-radius:6px}"
    ".take{background:#1c1c1c;border-radius:8px;padding:10px 12px;margin:10px 0}"
    ".th{display:flex;gap:10px;align-items:center}.th span{color:#888;flex:1}"
    "ul{list-style:none;padding:0;margin:8px 0 0}li{display:flex;gap:10px;align-items:center;padding:3px 0}"
    "li a{flex:1;color:#8cf;text-decoration:none;word-break:break-all}li span{color:#888;font-size:13px}"
    "button{background:#333;color:#ddd;border:0;border-radius:5px;padding:5px 10px;font:inherit;cursor:pointer}"
    "button:hover{background:#444}.x{padding:2px 8px}.empty{color:#888}"
    "</style>";

const char kScript[] =
    "<script>"
    "async function del(n){if(!confirm('Delete '+n+'?'))return;"
    "const r=await fetch('/rec/'+n,{method:'DELETE'});if(!r.ok)alert(await r.text());location.reload()}"
    "async function delTake(b){const ns=[...b.closest('.take').querySelectorAll('a')].map(a=>a.textContent);"
    "if(!confirm('Delete all '+ns.length+' files of this take?'))return;"
    "for(const n of ns){const r=await fetch('/rec/'+n,{method:'DELETE'});if(!r.ok){alert(await r.text());break}}"
    "location.reload()}"
    "async function up(){const f=document.getElementById('fw').files[0],m=document.getElementById('fwmsg');"
    "if(!f){m.textContent='Choose kernel8.img first.';return}m.textContent='Uploading '+f.name+'...';"
    "try{const r=await fetch('/firmware',{method:'PUT',body:f});m.textContent=await r.text()}"
    "catch(e){m.textContent='Upload failed: '+e}}"
    "</script>";

}  // namespace

void WebServer::reply(WebConnection& c, int status, const char* text) {
    const char* reason = status == 200 ? "OK"
                         : status == 400 ? "Bad Request"
                         : status == 404 ? "Not Found"
                         : status == 409 ? "Conflict"
                         : status == 413 ? "Payload Too Large"
                                         : "Internal Server Error";
    char head[200];
    char* p = putText(head, "HTTP/1.1 ");
    p = putNumber(p, static_cast<uint32_t>(status));
    p = putText(putText(p, " "), reason);
    p = putText(p, "\r\nContent-Type: text/plain; charset=utf-8\r\nConnection: close\r\nContent-Length: ");
    p = putText(putNumber(p, static_cast<uint32_t>(strlen(text))), "\r\n\r\n");
    c.send(head, static_cast<int>(p - head));
    c.send(text, static_cast<int>(strlen(text)));
}

bool WebServer::readHeader(WebConnection& c) {
    headerLen_ = 0;
    bodyStart_ = 0;
    contentLength_ = 0;
    method_[0] = '\0';
    path_[0] = '\0';
    const int cap = static_cast<int>(sizeof header_) - 1;
    char* end = nullptr;
    while (!end) {
        if (headerLen_ >= cap) return false;
        const int n = c.receive(header_ + headerLen_, cap - headerLen_);
        if (n <= 0) return false;
        headerLen_ += n;
        header_[headerLen_] = '\0';
        end = strstr(header_, "\r\n\r\n");
    }
    bodyStart_ = static_cast<int>(end - header_) + 4;

    // "PUT /firmware HTTP/1.1"
    const char* p = header_;
    int i = 0;
    while (*p && *p != ' ' && i < static_cast<int>(sizeof method_) - 1) method_[i++] = *p++;
    method_[i] = '\0';
    if (*p != ' ') return false;
    ++p;
    i = 0;
    while (*p && *p != ' ' && *p != '?' && i < static_cast<int>(sizeof path_) - 1) path_[i++] = *p++;
    path_[i] = '\0';

    for (const char* line = strstr(header_, "\r\n"); line && line < end; line = strstr(line + 2, "\r\n")) {
        if (startsWithNoCase(line + 2, "content-length:")) {
            const char* v = line + 2 + 15;
            while (*v == ' ') ++v;
            uint32_t len = 0;
            while (*v >= '0' && *v <= '9') len = len * 10 + static_cast<uint32_t>(*v++ - '0');
            contentLength_ = len;
        }
    }
    return true;
}

void WebServer::serve(WebConnection& c) {
    if (!readHeader(c)) {
        reply(c, 400, "Bad request");
        return;
    }
    const bool get = strcmp(method_, "GET") == 0;
    if (get && (strcmp(path_, "/") == 0 || strcmp(path_, "/index.html") == 0)) {
        page(c);
    } else if (strncmp(path_, "/rec/", 5) == 0 && (get || strcmp(method_, "DELETE") == 0)) {
        const char* name = path_ + 5;
        if (!safeName(name)) reply(c, 404, "No such recording");
        else if (get) download(c, name);
        else remove(c, name);
    } else if (strcmp(path_, "/firmware") == 0 && (strcmp(method_, "PUT") == 0 || strcmp(method_, "POST") == 0)) {
        firmware(c);
    } else {
        reply(c, 404, "Not found");
    }
}

void WebServer::page(WebConnection& c) {
    Out out(c);
    out << "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
           "Connection: close\r\n\r\n";
    out << "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>drumbox</title>"
        << kStyle << "</head><body><h1>drumbox</h1><p class=\"v\">firmware " << host_->version() << "</p>";

    out << "<h2>Recordings</h2>";
    if (host_->recordingBusy()) {
        out << "<p class=\"warn\">Recording now. Downloads and deletes wait until the take is written.</p>";
    }
    int n = files_ && files_->ready() ? files_->list("rec", gFiles, kMaxFiles) : 0;
    int kept = 0;
    for (int i = 0; i < n; ++i) {
        if (safeName(gFiles[i].name)) gFiles[kept++] = gFiles[i];
    }
    n = kept;
    for (int i = 1; i < n; ++i) {
        const FileInfo f = gFiles[i];
        int j = i;
        for (; j > 0 && listedBefore(f, gFiles[j - 1]); --j) gFiles[j] = gFiles[j - 1];
        gFiles[j] = f;
    }
    if (n == 0) out << "<p class=\"empty\">No recordings yet. Menu &gt; RECORD on the norns.</p>";
    char line[400];  // one list row: the name appears three times
    for (int i = 0; i < n;) {
        char take[12];
        takeOf(gFiles[i].name, take);
        int end = i + 1;
        uint32_t total = gFiles[i].size;
        char other[12];
        while (end < n && (takeOf(gFiles[end].name, other), strcmp(other, take) == 0) && take[0]) {
            total += gFiles[end].size;
            ++end;
        }
        char* p = putText(line, "<div class=\"take\"><div class=\"th\"><b>");
        if (take[0]) p = putNumber(putText(p, "Take "), static_cast<uint32_t>(numberAfter(take + 4)));
        else p = putText(p, "Other");
        p = putNumber(putText(p, "</b><span>"), static_cast<uint32_t>(end - i));
        p = putSize(putText(p, end - i == 1 ? " file &middot; " : " files &middot; "), total);
        putText(p, "</span><button onclick=\"delTake(this)\">Delete take</button></div><ul>");
        out << line;
        for (int k = i; k < end; ++k) {
            p = putText(line, "<li><a href=\"/rec/");
            p = putText(putText(putText(p, gFiles[k].name), "\" download>"), gFiles[k].name);
            p = putSize(putText(p, "</a><span>"), gFiles[k].size);
            putText(putText(putText(p, "</span><button class=\"x\" onclick=\"del('"), gFiles[k].name),
                    "')\">&times;</button></li>");
            out << line;
        }
        out << "</ul></div>";
        i = end;
    }

    out << "<h2>Firmware</h2><p>Upload a <b>kernel8.img</b> built for the drumbox. The norns asks before it "
           "installs it, and keeps the old one as kernel8.old on the card.</p>"
           "<input type=\"file\" id=\"fw\" accept=\".img\"> <button onclick=\"up()\">Upload</button>"
           "<p id=\"fwmsg\"></p>"
        << kScript << "</body></html>";
}

void WebServer::download(WebConnection& c, const char* name) {
    if (host_->recordingBusy()) {
        reply(c, 409, "Recording now: try again when the take is written.");
        return;
    }
    char path[64];
    putText(putText(path, "rec/"), name);
    const int h = files_ ? files_->open(path, false) : -1;
    if (h < 0) {
        reply(c, 404, "No such recording");
        return;
    }
    const uint32_t size = files_->size(h);
    char head[256];
    char* p = putText(head, "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nConnection: close\r\nContent-Length: ");
    p = putText(putNumber(p, size), "\r\nContent-Disposition: attachment; filename=\"");
    p = putText(putText(p, name), "\"\r\n\r\n");
    bool ok = c.send(head, static_cast<int>(p - head));
    for (uint32_t at = 0; ok && at < size;) {
        const uint32_t want = size - at < sizeof gChunk ? size - at : static_cast<uint32_t>(sizeof gChunk);
        const int got = files_->readAt(h, at, gChunk, want);
        if (got <= 0) break;
        ok = c.send(gChunk, got);
        at += static_cast<uint32_t>(got);
    }
    files_->close(h);
}

void WebServer::remove(WebConnection& c, const char* name) {
    if (host_->recordingBusy()) {
        reply(c, 409, "Recording now: try again when the take is written.");
        return;
    }
    char path[64];
    putText(putText(path, "rec/"), name);
    if (files_ && files_->remove(path)) reply(c, 200, "deleted");
    else reply(c, 404, "No such recording");
}

void WebServer::firmware(WebConnection& c) {
    if (host_->recordingBusy()) {
        reply(c, 409, "Recording now: upload when the take is written.");
        return;
    }
    if (contentLength_ < kMinFirmwareBytes || contentLength_ > kMaxFirmwareBytes) {
        reply(c, 413, "That is not a drumbox firmware (wrong size).");
        return;
    }
    const int h = files_ ? files_->open(kFirmwarePath, true) : -1;
    if (h < 0) {
        reply(c, 500, "Cannot write to the card.");
        return;
    }
    const int magicLen = static_cast<int>(strlen(kFirmwareMagic));
    char window[64] = {};  // the last bytes of the previous chunk, for a match across chunks
    int windowLen = 0;
    bool found = false;
    bool ok = true;
    uint32_t got = 0;
    auto take = [&](const uint8_t* data, int n) {
        if (!files_->append(h, data, static_cast<uint32_t>(n))) ok = false;
        got += static_cast<uint32_t>(n);
        if (found) return;
        // Search window + the start of this chunk, then the chunk itself.
        char joined[128];
        const int head = n < magicLen ? n : magicLen;
        memcpy(joined, window, static_cast<size_t>(windowLen));
        memcpy(joined + windowLen, data, static_cast<size_t>(head));
        for (int i = 0; i + magicLen <= windowLen + head && !found; ++i) {
            found = memcmp(joined + i, kFirmwareMagic, static_cast<size_t>(magicLen)) == 0;
        }
        for (int i = 0; i + magicLen <= n && !found; ++i) {
            found = data[i] == static_cast<uint8_t>(kFirmwareMagic[0]) &&
                    memcmp(data + i, kFirmwareMagic, static_cast<size_t>(magicLen)) == 0;
        }
        const int keep = magicLen - 1;
        if (n >= keep) {
            memcpy(window, data + n - keep, static_cast<size_t>(keep));
            windowLen = keep;
        } else {
            const int drop = windowLen + n > keep ? windowLen + n - keep : 0;
            memmove(window, window + drop, static_cast<size_t>(windowLen - drop));
            memcpy(window + windowLen - drop, data, static_cast<size_t>(n));
            windowLen = windowLen - drop + n;
        }
    };
    int inHeader = headerLen_ - bodyStart_;
    if (inHeader > static_cast<int>(contentLength_)) inHeader = static_cast<int>(contentLength_);
    if (inHeader > 0) take(reinterpret_cast<const uint8_t*>(header_ + bodyStart_), inHeader);
    while (ok && got < contentLength_) {
        const uint32_t want = contentLength_ - got < sizeof gChunk ? contentLength_ - got : static_cast<uint32_t>(sizeof gChunk);
        const int n = c.receive(gChunk, static_cast<int>(want));
        if (n <= 0) break;
        take(gChunk, n);
    }
    files_->close(h);
    if (!ok || got != contentLength_) {
        files_->remove(kFirmwarePath);
        reply(c, 400, "The upload broke off. Nothing was changed.");
        return;
    }
    if (!found) {
        files_->remove(kFirmwarePath);
        reply(c, 400, "That is not a drumbox firmware. Nothing was changed.");
        return;
    }
    host_->firmwareArrived();
    reply(c, 200, "Uploaded. Press K3 on the norns to install it and restart (K2 keeps the old one).");
}
