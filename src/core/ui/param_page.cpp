#include "ui/param_page.h"

#include <string.h>

#include "fx.h"
#include "synth.h"
#include "ui/canvas.h"

namespace {

constexpr int kColumns = 4;
constexpr int kCellWidth = Canvas::kWidth / kColumns;
constexpr int kRowTop[2] = {12, 37};
constexpr int kCellHeight = 22;
constexpr uint32_t kFlashMs = 80;

// Writes 0..999 as decimal; returns `buf`.
char* formatNumber(int value, char (&buf)[4]) {
    char* p = buf + 3;
    *p = '\0';
    do {
        *--p = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value > 0 && p > buf);
    return p;
}

void drawCentered(Canvas& c, int cellX, int y, const char* s, uint8_t level) {
    c.text(cellX + (kCellWidth - Canvas::textWidth(s)) / 2, y, s, level);
}

void drawCell(Canvas& c, int index, const char* name, const char* text, uint8_t value,
              bool touched) {
    const int x = (index % kColumns) * kCellWidth;
    const int y = kRowTop[index / kColumns];
    const uint8_t fg = touched ? 0 : 15;
    if (touched) c.fillRect(x, y - 1, kCellWidth, kCellHeight - 3, 15);

    drawCentered(c, x, y, name, touched ? 0 : 6);
    drawCentered(c, x, y + 9, text, fg);

    const int barY = y + kCellHeight - 2;
    const int barWidth = kCellWidth - 4;
    c.fillRect(x + 2, barY, barWidth, 2, 2);
    c.fillRect(x + 2, barY, value * barWidth / 127, 2, 12);
}

}  // namespace

bool PageState::operator==(const PageState& o) const {
    return voice == o.voice && midiChannel == o.midiChannel && page == o.page &&
           memcmp(values, o.values, sizeof(values)) == 0 && lastTouched == o.lastTouched &&
           triggerFlash == o.triggerFlash && master == o.master && strip == o.strip &&
           memcmp(kitName, o.kitName, sizeof(kitName)) == 0 && load == o.load &&
           limitTenths == o.limitTenths && tempoTenths == o.tempoTenths && loaded == o.loaded &&
           silent == o.silent && flashing == o.flashing && recording == o.recording;
}

enum class Cells { Mix, Fx };

void drawCells(Canvas& c, const PageState& s, const ParamInfo* params, int count, Cells kind) {
    for (int i = 0; i < count && i < kParamsPerPage; ++i) {
        if (!params[i].name) continue;
        char buf[6];
        char number[4];
        const char* text = nullptr;
        if (kind == Cells::Fx) text = formatFxValue(fxParamIndex(s.page, i), s.values[i], buf);
        else text = formatMixValue(mixStoreIndex(i), s.values[i], buf);
        if (!text) text = formatNumber(s.values[i], number);
        uint8_t bar = s.values[i];
        if (kind == Cells::Fx) {
            // Channel numbers fill the bar over their own range.
            const int max = fxMax(fxParamIndex(s.page, i));
            bar = static_cast<uint8_t>(bar * 127 / max);
        }
        drawCell(c, i, params[i].name, text, bar, i == s.lastTouched);
    }
}

// Master page, lower row: audio load and limiter gain reduction.
void drawMeters(Canvas& c, const PageState& s) {
    const int y = kRowTop[1];
    char number[4];
    c.text(2, y, "CPU", 6);
    char cpu[6];
    const char* n = formatNumber(s.load, number);
    int i = 0;
    for (; n[i]; ++i) cpu[i] = n[i];
    cpu[i++] = '%';
    cpu[i] = '\0';
    c.text(2, y + 9, cpu, s.load >= 80 ? 15 : 12);
    c.fillRect(2, y + kCellHeight - 2, kCellWidth * 2 - 4, 2, 2);
    const int loadWidth = (s.load > 100 ? 100 : s.load) * (kCellWidth * 2 - 4) / 100;
    c.fillRect(2, y + kCellHeight - 2, loadWidth, 2, 12);

    const int x = kCellWidth * 2 + 2;
    c.text(x, y, "LIMIT", 6);
    char gr[8];
    if (s.limitTenths <= 0) {
        memcpy(gr, "-", 2);
    } else {
        const int t = s.limitTenths > 999 ? 999 : s.limitTenths;
        char* p = gr;
        *p++ = '-';
        const char* whole = formatNumber(t / 10, number);
        while (*whole) *p++ = *whole++;
        *p++ = '.';
        *p++ = static_cast<char>('0' + t % 10);
        memcpy(p, "dB", 3);
    }
    c.text(x, y + 9, gr, s.limitTenths > 0 ? 15 : 8);
    c.fillRect(x, y + kCellHeight - 2, kCellWidth * 2 - 4, 2, 2);
    const int grWidth = (s.limitTenths > 120 ? 120 : s.limitTenths) * (kCellWidth * 2 - 4) / 120;
    c.fillRect(x, y + kCellHeight - 2, grWidth, 2, 12);
}

// Fifteen small cells along the bottom, one per channel. A muted channel's
// cell is only an outline; a channel that just played lights up; the shown
// channel is brighter.
void drawStrip(Canvas& c, const PageState& s) {
    constexpr int kY = 60;
    constexpr int kPitch = 8;
    constexpr int kX0 = (Canvas::kWidth - 15 * kPitch) / 2;
    for (int ch = 0; ch < 15; ++ch) {
        const int x = kX0 + ch * kPitch;
        const bool shown = ch == s.midiChannel;
        const uint16_t b = static_cast<uint16_t>(1u << ch);
        if (!(s.loaded & b)) {
            c.fillRect(x + 3, kY + 1, 1, 2, shown ? 8 : 2);
        } else if (s.silent & b) {
            const uint8_t level = shown ? 15 : 9;
            c.fillRect(x, kY, 7, 1, level);
            c.fillRect(x, kY + 3, 7, 1, level);
            c.fillRect(x, kY, 1, 4, level);
            c.fillRect(x + 6, kY, 1, 4, level);
        } else {
            c.fillRect(x, kY, 7, 4, (s.flashing & b) ? 15 : shown ? 9 : 4);
        }
    }
}

void drawParamPage(Canvas& c, const PageState& s) {
    c.clear();
    drawStrip(c, s);
    c.fillRect(Canvas::kWidth - 7, 1, 6, 6, s.triggerFlash ? 15 : 2);
    if (s.recording == 1 || s.recording == 2) {
        // A ring around the MIDI light: dim while armed, blinking while recording.
        const uint8_t level = s.recording == 1 ? 6 : 15;
        const int x = Canvas::kWidth - 9;
        c.fillRect(x, 0, 9, 1, level);
        c.fillRect(x, 8, 9, 1, level);
        c.fillRect(x, 0, 1, 9, level);
        c.fillRect(x + 8, 0, 1, 9, level);
    }
    c.fillRect(0, 9, Canvas::kWidth, 1, 3);

    char channel[4];
    if (s.master) {
        c.text(0, 0, "CH", 15);
        const char* ch = formatNumber(s.midiChannel + 1, channel);
        c.text(2 * Canvas::kCharAdvance, 0, ch, 15);
        const char* pageName = fxPageName(s.page);
        c.text(Canvas::kWidth - 10 - Canvas::textWidth(pageName), 0, pageName, 9);
        drawCells(c, s, fxParams(s.page), fxSlots(s.page), Cells::Fx);
        if (s.page == kFxMasterPage) drawMeters(c, s);
        if (s.page == 0 && s.tempoTenths > 0) {
            // "120.5BPM" between the channel and the page name: the tempo SYNC follows.
            char bpm[12];
            char number[4];
            const char* whole = formatNumber(s.tempoTenths / 10 > 999 ? 999 : s.tempoTenths / 10, number);
            int i = 0;
            while (*whole) bpm[i++] = *whole++;
            bpm[i++] = '.';
            bpm[i++] = static_cast<char>('0' + s.tempoTenths % 10);
            memcpy(bpm + i, "BPM", 4);
            c.text(5 * Canvas::kCharAdvance, 0, bpm, 9);
        }
        return;
    }

    const char* ch = formatNumber(s.midiChannel + 1, channel);
    const int label = (3 + static_cast<int>(strlen(ch))) * Canvas::kCharAdvance;
    if (s.silent & (1u << s.midiChannel)) {
        // A muted channel's number is in reverse video.
        c.fillRect(0, 0, label - Canvas::kCharAdvance + 1, 8, 15);
        c.text(0, 0, "CH", 0);
        c.text(2 * Canvas::kCharAdvance, 0, ch, 0);
    } else {
        c.text(0, 0, "CH", 15);
        c.text(2 * Canvas::kCharAdvance, 0, ch, 15);
    }
    if (!s.voice) {
        c.text(label, 0, "EMPTY", 8);
        return;
    }

    c.text(label, 0, s.kitName[0] ? s.kitName : s.voice->name(), 15);
    const char* pageName = s.strip ? "MIX" : s.voice->pageName(s.page);
    c.text(Canvas::kWidth - 10 - Canvas::textWidth(pageName), 0, pageName, 9);
    if (s.strip) {
        drawCells(c, s, mixParams(), kMixSlots, Cells::Mix);
        return;
    }

    const int first = s.page * kParamsPerPage;
    const ParamInfo* params = s.voice->params();
    for (int i = 0; i < kParamsPerPage && first + i < s.voice->paramCount(); ++i) {
        if (!params[first + i].name) continue;
        char buf[6];
        const char* text = s.voice->formatValue(first + i, s.values[i], buf);
        char number[4];
        if (!text) text = formatNumber(s.values[i], number);
        drawCell(c, i, params[first + i].name, text, s.values[i], i == s.lastTouched);
    }
}

bool PageView::update(Canvas& canvas, uint32_t nowMs) {
    const int ch = synth_.focusedChannel();
    const VoiceView& view = synth_.view(ch);

    const uint32_t midi = synth_.midiCount();
    if (midi != seenTriggers_) {
        seenTriggers_ = midi;
        flashUntilMs_ = nowMs + kFlashMs;
    }

    PageState state;
    state.midiChannel = ch;
    for (int i = 0; i < kChannels; ++i) {
        const uint16_t b = static_cast<uint16_t>(1u << i);
        if (synth_.voiceOnChannel(i)) state.loaded |= b;
        if (!synth_.audible(i)) state.silent |= b;
        const uint32_t hits = synth_.triggerCount(i);
        if (hits != seenChannel_[i]) {
            seenChannel_[i] = hits;
            channelFlashUntil_[i] = nowMs + kFlashMs;
        }
        if (static_cast<int32_t>(channelFlashUntil_[i] - nowMs) > 0) state.flashing |= b;
    }
    const char* kit = synth_.kitLabel(ch);
    for (int i = 0; i < 8 && kit[i]; ++i) state.kitName[i] = kit[i];
    const RecState rec = synth_.recorder().state();
    if (rec == RecState::Armed) state.recording = 1;
    else if (rec != RecState::Idle) state.recording = (nowMs / 400) % 2 == 0 ? 2 : 3;
    state.triggerFlash = static_cast<int32_t>(flashUntilMs_ - nowMs) > 0;
    if (synth_.editingFx()) {
        state.master = true;
        state.page = synth_.fxPage();
        const int slots = fxSlots(state.page);
        for (int i = 0; i < slots; ++i) state.values[i] = synth_.fxValue(fxParamIndex(state.page, i));
        state.lastTouched = fxSlotOf(state.page, synth_.fxTouched());
        if (state.page == 0) state.tempoTenths = static_cast<int>(synth_.tempoTenths());
        if (state.page == kFxMasterPage) {
            state.load = synth_.loadPercent();
            // Half-dB steps keep the screen from redrawing on every tiny change.
            state.limitTenths = (synth_.limitTenths() + 2) / 5 * 5;
        }
    } else if (const Voice* voice = synth_.voiceOnChannel(ch)) {
        const int touched = view.lastTouched();
        state.voice = voice;
        state.page = view.page();
        const int voicePages = synth_.voicePages(ch);
        if (state.page >= voicePages) {
            state.strip = true;
            state.page = voicePages;
            for (int i = 0; i < kMixSlots; ++i) state.values[i] = synth_.mixValue(ch, mixStoreIndex(i));
            const int first = voicePages * kParamsPerPage;
            state.lastTouched = touched < first || touched >= first + kMixSlots ? -1 : touched - first;
        } else {
            const int first = state.page * kParamsPerPage;
            for (int i = 0; i < kParamsPerPage && first + i < voice->paramCount(); ++i) {
                state.values[i] = view.value(first + i);
            }
            state.lastTouched = touched < 0 ? -1 : touched - first;
        }
    }

    if (drawn_ && state == shown_) return false;
    drawParamPage(canvas, state);
    shown_ = state;
    drawn_ = true;
    return true;
}
