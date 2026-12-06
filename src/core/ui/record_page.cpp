// The RECORD and NETWORK pages of the menu, and the new-firmware question.
#include <string.h>

#include "host.h"
#include "recorder.h"
#include "synth.h"
#include "ui/canvas.h"
#include "ui/console.h"

namespace {

constexpr int kRecordRows = 4;  // MODE LENGTH STEMS BITS
constexpr uint32_t kWordMs = 2000;
const char* const kNetNames[] = {"OFF", "WIFI", "CABLE"};

char* put(char* dst, const char* text) {
    while (*text) *dst++ = *text++;
    *dst = '\0';
    return dst;
}

char* putNumber(char* dst, int value) {
    char tmp[12];
    int n = 0;
    if (value < 0) value = 0;
    do {
        tmp[n++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value > 0);
    while (n > 0) *dst++ = tmp[--n];
    *dst = '\0';
    return dst;
}

// "1:05" from seconds.
char* putTime(char* dst, uint32_t seconds) {
    dst = putNumber(dst, static_cast<int>(seconds / 60));
    *dst++ = ':';
    *dst++ = static_cast<char>('0' + seconds % 60 / 10);
    *dst++ = static_cast<char>('0' + seconds % 10);
    *dst = '\0';
    return dst;
}

void row(Canvas& canvas, int y, const char* label, const char* value, bool selected, bool dim) {
    if (selected) canvas.fillRect(0, y - 1, Canvas::kWidth, 9, 15);
    const uint8_t level = selected ? 0 : (dim ? 5 : 12);
    canvas.text(2, y, label, level);
    canvas.text(52, y, value, selected ? 0 : (dim ? 5 : 15));
}

void rightText(Canvas& canvas, int y, const char* text, uint8_t level) {
    canvas.text(Canvas::kWidth - Canvas::textWidth(text), y, text, level);
}

const char* netStateName(NetState state) {
    switch (state) {
    case NetState::Off: return "OFF";
    case NetState::NoConfig: return "NO WIFI FILE";
    case NetState::Starting: return "STARTING";
    case NetState::Connecting: return "CONNECTING";
    case NetState::Up: return "UP";
    case NetState::Failed: return "FAILED";
    }
    return "";
}

}  // namespace

void Console::recordToggle(uint32_t nowMs) {
    if (!record_) return;
    const char* word = record_->toggle();
    if (mode_ == Mode::Record) {
        int i = 0;
        for (; word[i] && i < 11; ++i) recordWord_[i] = word[i];
        recordWord_[i] = '\0';
        recordWordUntil_ = nowMs + kWordMs;
        return;
    }
    char text[16];
    put(put(text, "REC "), strcmp(word, "REC") == 0 ? "STARTED" : word);
    notify(text, nowMs);
}

void Console::serviceRecord(uint32_t nowMs) {
    if (host_ && host_->firmwareWaiting() && mode_ != Mode::Firmware) {
        beforeFirmware_ = mode_ == Mode::Notice ? Mode::Play : mode_;
        mode_ = Mode::Firmware;
        drawn_ = false;
    }
    if (synth_.takeRecPress() > 0 && record_) {
        // SAVE + bottom pad 8: the held SAVE pad must not also save the set.
        saveHoldDone_ = true;
        recordToggle(nowMs);
    }
    if (!record_ || !record_->writer()) return;
    const uint32_t takes = record_->writer()->finishedCount();
    if (takes == seenTakes_) return;
    seenTakes_ = takes;
    const RecordWriter* writer = record_->writer();
    char text[16];
    if (writer->failed()) put(text, "REC FAILED");
    else if (!writer->lastKept()) put(text, "REC CANCELLED");
    else putNumber(put(text, "SAVED TAKE "), writer->lastTake());
    if (mode_ == Mode::Record) {
        int i = 0;
        for (; text[i] && i < 11; ++i) recordWord_[i] = text[i];
        recordWord_[i] = '\0';
        recordWordUntil_ = nowMs + kWordMs;
    } else if (mode_ == Mode::Play || mode_ == Mode::Menu) {
        notify(text, nowMs);
    }
}

bool Console::handlePages(const PanelEvent& event, uint32_t nowMs) {
    const bool key = event.control == PanelControl::Key && event.delta > 0;
    const bool encoder = event.control == PanelControl::Encoder && event.delta != 0;
    if (mode_ == Mode::Firmware) {
        if (key && event.index == 2 && host_) {
            host_->installFirmware();  // restarts on the Pi
            mode_ = beforeFirmware_;
        } else if (key && event.index == 1 && host_) {
            host_->discardFirmware();
            mode_ = beforeFirmware_;
        }
        drawn_ = false;
        return true;
    }
    if (mode_ != Mode::Record && mode_ != Mode::Network) return false;
    if (key && event.index < 2) return false;  // K1 play, K2 menu: as everywhere
    const int step = event.delta > 0 ? 1 : -1;
    if (mode_ == Mode::Network) {
        if (encoder && event.index == 2) netChoice_ = static_cast<uint8_t>((netChoice_ + 3 + step) % 3);
        if (key && event.index == 2 && host_) {
            host_->saveNetMode(static_cast<NetMode>(netChoice_));
            const char* word = "RESTART NOW";
            memcpy(recordWord_, word, strlen(word) + 1);
            recordWordUntil_ = nowMs + 3 * kWordMs;
        }
        return true;
    }
    if (!record_) return true;
    if (encoder && event.index == 1) recordRow_ = (recordRow_ + kRecordRows + step) % kRecordRows;
    if (encoder && event.index == 2 && record_->state() == RecState::Idle) {
        RecordControl& r = *record_;
        if (recordRow_ == 0) r.mode = r.mode == RecMode::Loop ? RecMode::Take : RecMode::Loop;
        else if (recordRow_ == 1) r.length = (r.length + RecordControl::kLengthChoices + step) % RecordControl::kLengthChoices;
        else if (recordRow_ == 2) r.stems = !r.stems;
        else r.bits = r.bits == 24 ? 16 : 24;
    }
    if (key && event.index == 2) recordToggle(nowMs);
    return true;
}

void Console::drawPages(Canvas& canvas, uint32_t nowMs) {
    canvas.clear();
    if (mode_ == Mode::Firmware) {
        canvas.text(0, 0, "NEW FIRMWARE", 15);
        canvas.fillRect(0, 9, Canvas::kWidth, 1, 3);
        canvas.text(0, 16, "CAME OVER THE NETWORK", 10);
        canvas.text(0, 32, "K3 INSTALL + RESTART", 15);
        canvas.text(0, 44, "K2 KEEP THE OLD ONE", 12);
        return;
    }
    const bool word = recordWord_[0] && static_cast<int32_t>(recordWordUntil_ - nowMs) > 0;

    if (mode_ == Mode::Network) {
        canvas.text(0, 0, "NETWORK", 15);
        canvas.fillRect(0, 9, Canvas::kWidth, 1, 3);
        if (!host_) {
            canvas.text(0, 20, "NOT ON THIS BUILD", 10);
            return;
        }
        if (!drawn_) {
            netChoice_ = static_cast<uint8_t>(host_->savedNetMode());
            drawn_ = true;
        }
        const NetStatus st = host_->netStatus();
        char now[24];
        char* p = put(now, kNetNames[static_cast<int>(st.mode) % 3]);
        if (st.mode != NetMode::Off) put(put(p, " "), netStateName(st.state));
        row(canvas, 12, "NOW", now, false, false);
        if (st.state == NetState::Up) {
            row(canvas, 21, "OPEN", "drumbox.local", false, false);
            row(canvas, 30, "", st.address, false, false);
        }
        row(canvas, 40, "NEXT", kNetNames[netChoice_ % 3], true, false);
        canvas.text(0, 54, word ? recordWord_ : "AT POWER-UP", word ? 15 : 6);
        rightText(canvas, 54, "K3 SAVE", 8);
        return;
    }

    canvas.text(0, 0, "RECORD", 15);
    canvas.fillRect(0, 9, Canvas::kWidth, 1, 3);
    if (!record_) {
        canvas.text(0, 20, "NOT ON THIS BUILD", 10);
        return;
    }
    const RecordControl& r = *record_;
    const Recorder& rec = synth_.recorder();
    const RecState state = rec.state();
    char status[16];
    if (state == RecState::Idle) {
        put(status, "IDLE");
    } else if (state == RecState::Armed) {
        put(status, "ARMED");
    } else {
        char* p = put(status, state == RecState::Tail ? "TAIL " : "REC ");
        putTime(p, rec.recordedFrames() / static_cast<uint32_t>(synth_.sampleRate()));
    }
    const bool lit = state == RecState::Recording && (nowMs / 400) % 2 == 0;
    rightText(canvas, 0, status, state == RecState::Idle ? 8 : (lit || state != RecState::Recording ? 15 : 9));

    char length[16];
    const bool loop = r.mode == RecMode::Loop;
    if (r.length == RecordControl::kLenAuto) {
        char* p = put(length, "AUTO ");
        const int32_t ticks = r.detected();
        if (ticks > 0) put(putNumber(p, static_cast<int>(ticks / kTicksPerBar)), ticks == kTicksPerBar ? " BAR" : " BARS");
        else put(p, "--");
    } else {
        const int bars = RecordControl::lengthBars(r.length);
        put(putNumber(length, bars), bars == 1 ? " BAR" : " BARS");
    }
    char stems[12];
    if (r.stems) {
        int n = 0;
        const uint32_t channels = (r.trackMaskNow() >> 1) & ((1u << kChannels) - 1);
        for (uint32_t m = channels; m; m >>= 1) n += static_cast<int>(m & 1u);
        put(putNumber(put(stems, "ON "), n), "");
    } else {
        put(stems, "OFF");
    }
    row(canvas, 12, "MODE", loop ? "LOOP" : "TAKE", recordRow_ == 0, false);
    row(canvas, 21, "LENGTH", loop ? length : "PLAY-STOP", recordRow_ == 1, !loop);
    row(canvas, 30, "STEMS", stems, recordRow_ == 2, false);
    row(canvas, 39, "BITS", r.bits == 24 ? "24" : "16", recordRow_ == 3, false);

    char info[16];
    const RecordWriter* writer = r.writer();
    if (word) {
        put(info, recordWord_);
    } else if (state != RecState::Idle && rec.droppedFrames() > 0) {
        put(info, "CARD TOO SLOW");
    } else if (state == RecState::Armed && loop && rec.running()) {
        const int32_t left = rec.loopStart() - rec.tick();
        put(putNumber(put(info, "IN "), (left + kTicksPerBar - 1) / kTicksPerBar), left > kTicksPerBar ? " BARS" : " BAR");
    } else if (state == RecState::Armed) {
        put(info, loop ? "WAITS FOR PLAY" : "PLAY OR K3");
    } else if (writer && writer->lastTake() > 0) {
        putNumber(put(info, writer->active() ? "TAKE " : "LAST TAKE "), writer->lastTake());
    } else {
        info[0] = '\0';
    }
    canvas.text(0, 54, info, word ? 15 : 8);
    rightText(canvas, 54, state == RecState::Idle ? "K3 REC" : (state == RecState::Armed && !loop ? "K3 GO" : "K3 STOP"), 8);
}
