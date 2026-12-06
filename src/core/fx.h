#pragma once

#include <stdint.h>

#include "voice.h"

// Master effects. One delay, one reverb, one chorus and one drive for the whole mix.
// Each machine feeds them from its MIX page. The lines live in static
// storage; prepare() only clears them.

constexpr int kFxParams = 20;
constexpr int kFxPages = 5;
constexpr int kMixSlots = 6;
// Stored order of the channel strip: volume, delay, reverb, chorus, drive, pan.
constexpr int kMixPan = 5;
constexpr uint8_t kPanCenter = 64;
constexpr uint8_t kMixInit[kMixSlots] = {127, 0, 0, 0, 0, kPanCenter};

// Stored order stays TIME FDBK DTNE DLEV / SIZE DECA RTNE RLEV / MODE DPTH CLEV / DRV SAG TONE LEV / VOL / SYNC / DRUM PAD1 / FOLW.
// The pages are delay (0-3 and 16), reverb (4-7), chorus (8-10), drive (11-14) and master (15, 17, 18, 19).
// SYNC is the delay page's fifth slot: OFF uses TIME in milliseconds, the
// others are note lengths at the tempo of the incoming MIDI clock.
// Master volume is 0.5 dB a step: 0 is off, kMasterUnity is 0 dB, 127 is +18 dB.
// A limiter after it keeps the output under full scale.
constexpr int kFxMaster = 15;
constexpr int kFxDelaySync = 16;
// Drum map, on the master page: notes 36-51 arriving on channel DRUM (0 is
// off, 1-15 a channel) play channels PAD1, PAD1+1, ... at note 60, one pad
// per channel. PAD1 is stored 0-based. A set carries them, since which
// channels hold drums is part of the set.
constexpr int kFxDrumIn = 17;
constexpr int kFxDrumStart = 18;
constexpr int kDrumFirstNote = 36;
constexpr int kDrumPads = 16;
// FOLW, the master page's fourth slot: whether a drum pad hit shows its channel.
// OFF never, STOP only while the clock is stopped (so a running pattern does not
// make the screen jump), ON always. A preference like the master volume: sets
// leave it alone.
constexpr int kFxDrumFollow = 19;
enum DrumFollow : uint8_t { kFollowOff = 0, kFollowStopped = 1, kFollowAlways = 2 };
// Highest value a parameter takes: 127, or fewer for the drum map's channel numbers.
uint8_t fxMax(int index);
// Slot of a parameter on a page, or -1 when it is not on that page.
int fxSlotOf(int page, int index);
// Delay length in quarter notes for a SYNC value, or 0 for OFF.
float delaySyncBeats(uint8_t value);
constexpr int kFxMasterPage = 4;
constexpr uint8_t kMasterUnity = 91;
float masterGain(uint8_t value);
uint8_t fxDefault(int index);
const ParamInfo* fxParams(int page);
int fxSlots(int page);
int fxParamIndex(int page, int slot);
const char* fxPageName(int page);
const char* formatFxValue(int index, uint8_t value, char* buf);

const ParamInfo* mixParams();
// Screen order is delay, reverb, chorus, drive, then volume and pan on the lower row.
// Stored order is volume first, so a kit saved before the drive send still lines up.
int mixStoreIndex(int slot);
// "C" for the centre, "L12" or "R40" either side, or nullptr for a plain number.
const char* formatMixValue(int storeIndex, uint8_t value, char* buf);
// Constant power, normalised so the centre is 1.0 on both sides (the level
// from before pan existed). Hard left is +3 dB on the left, nothing on the right.
void panGains(uint8_t value, float* left, float* right);

class MixFx {
public:
    void prepare(float sampleRate);
    void setParam(int index, uint8_t value);

    // dry is the channel sum. The other four are post-fader sends.
    // left and right may alias none of the inputs.
    void process(const float* dryL, const float* dryR, const float* delaySend, const float* reverbSend,
                 const float* chorusSend, const float* driveSend, float* left, float* right,
                 int frames, float* returnL = nullptr, float* returnR = nullptr);
    // returnL/R, when given, get the four effect returns alone (before the
    // master volume and the limiter): the recorder's FX track.
    // Tempo of the incoming clock in BPM, or 0 when there is none. A synced
    // delay falls back to TIME while it is 0.
    void setTempo(float bpm);
    // Lowest limiter gain during the last process() call. 1 means it did nothing.
    float limitFloor() const { return limitFloor_; }

private:
    float sampleRate_ = 48000.0f;
    void updateDelayTarget();

    float delayTarget_ = 1000.0f;
    float delayTimeSamples_ = 1000.0f;  // from TIME
    float delayBeats_ = 0.0f;           // from SYNC; 0 is off
    float tempo_ = 0.0f;
    float delayPos_ = 1000.0f;
    float delayFeedback_ = 0.0f;
    float delayTone_ = 1.0f;
    float delayLevel_ = 0.0f;
    float delayLp_ = 0.0f;
    int delayWrite_ = 0;

    float reverbFeedback_ = 0.5f;
    float reverbDamp_ = 0.5f;
    float reverbLevel_ = 0.0f;
    float reverbLp_[4] = {};
    int combLength_[4] = {};
    int combWrite_[4] = {};
    int apWrite_[4] = {};

    float chorusDepth_ = 0.0f;
    float chorusLevel_ = 0.0f;
    float chorusLp_ = 0.0f;
    float driveGain_ = 1.0f;
    float driveTone_ = 1.0f;
    float driveLevel_ = 0.0f;
    float driveLp_ = 0.0f;
    float sagPull_ = 0.0f;
    float sagRecover_ = 0.0001f;
    float sagRail_ = 1.0f;
    float driveDcIn_ = 0.0f;
    float driveDcOut_ = 0.0f;
    float phase1_ = 0.0f;
    float phase2_ = 0.0f;
    int chorusMode_ = 0;
    int chorusWrite_ = 0;
    float masterTarget_ = 1.0f;
    float master_ = 1.0f;
    float limit_ = 1.0f;
    float limitRelease_ = 0.0001f;
    float limitFloor_ = 1.0f;
};
