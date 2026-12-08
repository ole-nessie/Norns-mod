// The editor and library API under /api/. Edits go to the console through
// the WebBridge; what the page shows comes from the console's snapshot.

#include <string.h>

#include "fx.h"
#include "machines.h"
#include "web_bridge.h"
#include "web_out.h"
#include "web_server.h"

namespace {

// The web side's copy of the snapshot: web task (or thread) only.
WebSnapshot gSeen;
uint8_t gApiChunk[8192];

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void jsonHead(Out& out, int status = 200) {
    out << (status == 204 ? "HTTP/1.1 204 No Content\r\n" : "HTTP/1.1 200 OK\r\n")
        << "Content-Type: application/json\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
}

// 128 texts for a parameter's values, or nothing when they are all plain numbers.
template <class Format>
void labels(Out& out, Format format) {
    char buf[16];
    bool any = false;
    for (int v = 0; v < 128 && !any; ++v) any = format(v, buf) != nullptr;
    if (!any) return;
    out << ",\"l\":[";
    for (int v = 0; v < 128; ++v) {
        if (v) out << ",";
        const char* text = format(v, buf);
        if (text) out.str(text, 8);
        else out.num(v);
    }
    out << "]";
}

void voiceParams(Out& out, const Voice* voice, int first, int count) {
    const ParamInfo* info = voice->params();
    out << "[";
    for (int i = first; i < first + count; ++i) {
        if (i > first) out << ",";
        out << "{\"n\":";
        out.str(info[i].name ? info[i].name : "", 8);
        out << ",\"i\":";
        out.num(info[i].initial);
        labels(out, [&](int v, char* buf) { return voice->formatValue(i, static_cast<uint8_t>(v), buf); });
        out << "}";
    }
    out << "]";
}

struct OpName {
    const char* name;
    WebOpCode code;
};
const OpName kOps[] = {
    {"param", WebOpCode::Param},         {"machine", WebOpCode::Machine},
    {"mix", WebOpCode::Mix},             {"fx", WebOpCode::Fx},
    {"mute", WebOpCode::Mute},           {"solo", WebOpCode::Solo},
    {"pad", WebOpCode::PadSelect},       {"padparam", WebOpCode::PadParam},
    {"padengine", WebOpCode::PadEngine}, {"setload", WebOpCode::SetLoad},
    {"setsave", WebOpCode::SetSave},     {"setrename", WebOpCode::SetRename},
    {"setclear", WebOpCode::SetClear},   {"kitload", WebOpCode::KitLoad},
    {"kitsave", WebOpCode::KitSave},     {"kitrename", WebOpCode::KitRename},
    {"kitclear", WebOpCode::KitClear},   {"projload", WebOpCode::ProjLoad},
    {"projsave", WebOpCode::ProjSave},   {"projrename", WebOpCode::ProjRename},
    {"projclear", WebOpCode::ProjClear},
};

void projectFile(int slot, char* out) {
    memcpy(out, "proj_00.bin", 12);
    out[5] = static_cast<char>('0' + slot / 10);
    out[6] = static_cast<char>('0' + slot % 10);
}

}  // namespace

bool WebServer::query(const char* key, char* out, int cap) const {
    const int keyLen = static_cast<int>(strlen(key));
    const char* p = query_;
    while (*p) {
        const char* end = p;
        while (*end && *end != '&') ++end;
        if (end - p > keyLen && strncmp(p, key, static_cast<size_t>(keyLen)) == 0 && p[keyLen] == '=') {
            int n = 0;
            for (const char* v = p + keyLen + 1; v < end && n < cap - 1; ++v) {
                if (*v == '+') {
                    out[n++] = ' ';
                } else if (*v == '%' && v + 2 < end && hexValue(v[1]) >= 0 && hexValue(v[2]) >= 0) {
                    out[n++] = static_cast<char>(hexValue(v[1]) * 16 + hexValue(v[2]));
                    v += 2;
                } else {
                    out[n++] = *v;
                }
            }
            out[n] = '\0';
            return true;
        }
        p = *end ? end + 1 : end;
    }
    if (cap > 0) out[0] = '\0';
    return false;
}

long WebServer::queryNumber(const char* key, long fallback) const {
    char text[16];
    if (!query(key, text, sizeof text) || !text[0]) return fallback;
    long v = 0;
    bool negative = false;
    const char* p = text;
    if (*p == '-') {
        negative = true;
        ++p;
    }
    if (*p < '0' || *p > '9') return fallback;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    return negative ? -v : v;
}

void WebServer::api(WebConnection& c) {
    if (!bridge_) {
        reply(c, 404, "No editor on this build");
        return;
    }
    const bool get = strcmp(method_, "GET") == 0;
    const bool put = strcmp(method_, "PUT") == 0 || strcmp(method_, "POST") == 0;
    const char* route = path_ + 5;
    if (get && strcmp(route, "meta") == 0) {
        meta(c);
    } else if (get && strcmp(route, "state") == 0) {
        state(c);
    } else if (get && strcmp(route, "screen") == 0) {
        screen(c);
    } else if (put && strcmp(route, "op") == 0) {
        op(c);
    } else if (strncmp(route, "proj/", 5) == 0 && (get || put)) {
        const char* digits = route + 5;
        int slot = 0;
        while (*digits >= '0' && *digits <= '9') slot = slot * 10 + (*digits++ - '0');
        if (*digits || slot < 1 || slot > kProjectSlots) reply(c, 404, "No such project slot");
        else if (get) projectDownload(c, slot);
        else projectUpload(c, slot);
    } else {
        reply(c, 404, "Not found");
    }
}

void WebServer::meta(WebConnection& c) {
    MachinePool* pool = bridge_->pool();
    if (!pool) {
        reply(c, 503, "Not ready");
        return;
    }
    Out out(c);
    jsonHead(out);
    // The channel 15 instances stand in for every channel: names and value
    // texts depend only on the machine.
    const int ch = kChannels - 1;
    out << "{\"channels\":";
    out.num(kChannels);
    out << ",\"machines\":[";
    for (int m = 0; m < kMachineChoiceCount; ++m) {
        const uint8_t kind = kMachineChoices[m];
        if (m) out << ",";
        out << "{\"k\":";
        out.num(kind);
        out << ",\"code\":";
        out.str(machineCode(kind), 8);
        out << ",\"name\":";
        out.str(kind == kMachineNone ? "EMPTY" : machineName(kind), 12);
        const Voice* voice = kind == kMachineNone || kind == kMachineDrums ? nullptr : pool->voice(ch, kind);
        out << ",\"pages\":[";
        if (voice) {
            const int pages = (voice->paramCount() + kParamsPerPage - 1) / kParamsPerPage;
            for (int p = 0; p < pages; ++p) {
                if (p) out << ",";
                const char* name = voice->pageName(p);
                out.str(name && name[0] ? name : "SYN", 8);
            }
        }
        out << "],\"p\":";
        if (voice) voiceParams(out, voice, 0, voice->paramCount());
        else out << "[]";
        out << "}";
    }
    out << "],\"engines\":[";
    for (int e = 0; e < kDrumEngines; ++e) {
        if (e) out << ",";
        out << "{\"name\":";
        out.str(drumEngineName(e), 8);
        out << ",\"p\":";
        voiceParams(out, pool->voice(ch, drumEngineMachine(e)), 0, kParamsPerPage);
        out << "}";
    }
    out << "],\"pad\":";
    voiceParams(out, pool->voice(ch, kMachineDrums), kParamsPerPage, kPadParams);
    out << ",\"mix\":[";
    const ParamInfo* mix = mixParams();
    for (int slot = 0; slot < kMixSlots; ++slot) {
        if (slot) out << ",";
        const int store = mixStoreIndex(slot);
        out << "{\"n\":";
        out.str(mix[slot].name ? mix[slot].name : "", 8);
        out << ",\"s\":";
        out.num(store);
        labels(out, [&](int v, char* buf) { return formatMixValue(store, static_cast<uint8_t>(v), buf); });
        out << "}";
    }
    out << "],\"fx\":[";
    for (int page = 0; page < kFxPages; ++page) {
        if (page) out << ",";
        out << "{\"name\":";
        out.str(fxPageName(page), 8);
        out << ",\"p\":[";
        const ParamInfo* info = fxParams(page);
        for (int slot = 0; slot < fxSlots(page); ++slot) {
            const int index = fxParamIndex(page, slot);
            if (slot) out << ",";
            out << "{\"n\":";
            out.str(info[slot].name ? info[slot].name : "", 8);
            out << ",\"x\":";
            out.num(index);
            out << ",\"max\":";
            out.num(fxMax(index));
            labels(out, [&](int v, char* buf) {
                return v <= fxMax(index) ? formatFxValue(index, static_cast<uint8_t>(v), buf) : nullptr;
            });
            out << "}";
        }
        out << "]}";
    }
    out << "]}";
}

// The OLED picture: 4 bytes of version (little endian), then 128x64 pixels
// packed two per byte, high nibble first. 204 when `v` is still current.
void WebServer::screen(WebConnection& c) {
    static uint8_t frame[4 + WebBridge::kScreenBytes];
    uint32_t version = 0;
    if (!bridge_->readScreen(frame + 4, version)) {
        reply(c, 503, "Starting");
        return;
    }
    Out out(c);
    if (queryNumber("v", -1) == static_cast<long>(version)) {
        out << "HTTP/1.1 204 No Content\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
        return;
    }
    for (int i = 0; i < 4; ++i) frame[i] = static_cast<uint8_t>(version >> (8 * i));
    out << "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nCache-Control: no-store\r\n"
           "Connection: close\r\nContent-Length: ";
    out.num(static_cast<long>(sizeof frame));
    out << "\r\n\r\n";
    out.flush();
    c.send(frame, sizeof frame);
}

void WebServer::state(WebConnection& c) {
    if (!bridge_->read(gSeen)) {
        reply(c, 503, "Starting");
        return;
    }
    const WebSnapshot& s = gSeen;
    const long seen = queryNumber("v", -1);
    const long library = queryNumber("lib", -1);
    Out out(c);
    if (seen == static_cast<long>(s.version) && library == static_cast<long>(s.libraryVersion)) {
        jsonHead(out, 204);
        return;
    }
    jsonHead(out);
    out << "{\"v\":";
    out.num(s.version);
    out << ",\"focus\":";
    out.num(s.focus);
    out << ",\"tempo\":";
    out.num(static_cast<long>(s.tempoTenths));
    out << ",\"cpu\":";
    out.num(s.loadPercent);
    out << ",\"mute\":";
    out.num(static_cast<long>(s.muteMask));
    out << ",\"solo\":";
    out.num(static_cast<long>(s.soloMask));
    out << ",\"notice\":{\"id\":";
    out.num(static_cast<long>(s.noticeId));
    out << ",\"t\":";
    out.str(s.notice, 15);
    out << "},\"fx\":[";
    for (int i = 0; i < kFxParams; ++i) {
        if (i) out << ",";
        out.num(s.now.fx[i]);
    }
    out << "],\"ch\":[";
    for (int ch = 0; ch < kChannels; ++ch) {
        const KitData& kit = s.now.channels[ch];
        const uint8_t kind = machineKind(kit.machine);
        if (ch) out << ",";
        out << "{\"k\":";
        out.num(kind);
        out << ",\"label\":";
        out.str(s.kitLabel[ch], 8);
        out << ",\"v\":[";
        for (int i = 0; i < kit.count && i < kMaxParams; ++i) {
            if (i) out << ",";
            out.num(kit.values[i]);
        }
        out << "],\"x\":[";
        for (int i = 0; i < kMixSlots; ++i) {
            if (i) out << ",";
            out.num(kit.mix[i]);
        }
        out << "]";
        if (kind == kMachineDrums) {
            out << ",\"sp\":";
            out.num(s.selectedPad[ch]);
            out << ",\"pads\":[";
            for (int p = 0; p < kDrumPads; ++p) {
                const DrumPad& pad = kit.pads[p];
                if (p) out << ",";
                out << "[";
                out.num(pad.engine);
                for (int i = 0; i < kParamsPerPage; ++i) {
                    out << ",";
                    out.num(pad.values[i]);
                }
                for (int i = 0; i < kPadParams; ++i) {
                    out << ",";
                    out.num(pad.pad[i]);
                }
                out << "]";
            }
            out << "]";
        }
        out << "}";
    }
    out << "]";
    if (library != static_cast<long>(s.libraryVersion)) {
        out << ",\"lib\":{\"v\":";
        out.num(s.libraryVersion);
        out << ",\"sets\":[";
        for (int i = 0; i < kSetSlots; ++i) {
            if (i) out << ",";
            out << "[";
            out.num(s.setState[i]);
            out << ",";
            out.str(s.setNames[i], 11);
            out << "]";
        }
        out << "],\"kits\":[";
        for (int i = 0; i < kKitSlots; ++i) {
            if (i) out << ",";
            out << "[";
            out.num(s.kitState[i]);
            out << ",";
            out.str(s.kitNames[i], 11);
            out << ",";
            out.num(s.kitState[i] ? machineKind(s.kitMachines[i]) : 0);
            out << "]";
        }
        out << "],\"proj\":[";
        for (int i = 0; i < kProjectSlots; ++i) {
            if (i) out << ",";
            out << "[";
            out.num(s.projState[i]);
            out << ",";
            out.str(s.projNames[i], 11);
            out << "]";
        }
        out << "]}";
    }
    out << "}";
}

void WebServer::op(WebConnection& c) {
    char name[16];
    if (!query("o", name, sizeof name)) {
        reply(c, 400, "No operation");
        return;
    }
    WebOp op;
    for (const OpName& known : kOps) {
        if (strcmp(known.name, name) == 0) op.op = known.code;
    }
    if (op.op == WebOpCode::None) {
        reply(c, 400, "Unknown operation");
        return;
    }
    auto byte = [&](const char* key) {
        const long v = queryNumber(key, 0);
        return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v);
    };
    op.a = byte("a");
    op.b = byte("b");
    op.c = byte("c");
    op.d = byte("d");
    char raw[40];
    query("n", raw, sizeof raw);
    webCleanName(raw, op.name);
    if (!bridge_->push(op)) {
        reply(c, 503, "Busy: try again");
        return;
    }
    reply(c, 200, "ok");
}

void WebServer::projectDownload(WebConnection& c, int slot) {
    char path[16];
    projectFile(slot, path);
    const int h = files_ ? files_->open(path, false) : -1;
    const uint32_t size = h >= 0 ? files_->size(h) : 0;
    if (h < 0 || size == 0) {
        if (h >= 0) files_->close(h);
        reply(c, 404, "That project slot is empty");
        return;
    }
    Out out(c);
    out << "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nConnection: close\r\nContent-Length: ";
    out.num(static_cast<long>(size));
    out << "\r\nContent-Disposition: attachment; filename=\"drumbox-proj-";
    out.num(slot);
    out << ".bin\"\r\n\r\n";
    out.flush();
    bool ok = true;
    for (uint32_t at = 0; ok && at < size;) {
        const uint32_t want = size - at < sizeof gApiChunk ? size - at : static_cast<uint32_t>(sizeof gApiChunk);
        const int got = files_->readAt(h, at, gApiChunk, want);
        if (got <= 0) break;
        ok = c.send(gApiChunk, got);
        at += static_cast<uint32_t>(got);
    }
    files_->close(h);
}

void WebServer::projectUpload(WebConnection& c, int slot) {
    if (contentLength_ < 16 || contentLength_ > static_cast<uint32_t>(kProjectBytes)) {
        reply(c, 413, "That is not a drumbox project (wrong size).");
        return;
    }
    const int h = files_ ? files_->open(kWebImportFile, true) : -1;
    if (h < 0) {
        reply(c, 500, "Cannot write to the card.");
        return;
    }
    bool ok = true;
    uint32_t got = 0;
    int inHeader = headerLen_ - bodyStart_;
    if (inHeader > static_cast<int>(contentLength_)) inHeader = static_cast<int>(contentLength_);
    if (inHeader > 0) {
        ok = files_->append(h, header_ + bodyStart_, static_cast<uint32_t>(inHeader));
        got += static_cast<uint32_t>(inHeader);
    }
    while (ok && got < contentLength_) {
        const uint32_t want =
            contentLength_ - got < sizeof gApiChunk ? contentLength_ - got : static_cast<uint32_t>(sizeof gApiChunk);
        const int n = c.receive(gApiChunk, static_cast<int>(want));
        if (n <= 0) break;
        ok = files_->append(h, gApiChunk, static_cast<uint32_t>(n));
        got += static_cast<uint32_t>(n);
    }
    files_->close(h);
    if (!ok || got != contentLength_) {
        reply(c, 400, "The upload broke off. Nothing was changed.");
        return;
    }
    WebOp op;
    op.op = WebOpCode::ProjImport;
    op.a = static_cast<uint8_t>(slot);
    if (!bridge_->push(op)) {
        reply(c, 503, "Busy: try again");
        return;
    }
    reply(c, 200, "Uploaded: the norns checks it and puts it in the slot.");
}
