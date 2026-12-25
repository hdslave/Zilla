// SPDX-License-Identifier: MIT
//
// Zilla: a vintage-style vocoder effect for the SP-16 (sp16plugins SPEC 0.2). A 16-band analysis/synthesis
// filter bank with diode-style envelope followers, a sibilance (unvoiced noise) path, analog component tolerance, a
// warm output stage, and a built-in Kerf-style five-voice carrier synth: five oscillators (Note + Note2..Note5)
// summed into one resonant low-pass.
// The modulator and the carrier are routable: each can come from the main input, another track (Aux), or the
// built-in voice (carrier only). The editor shares its active encoder bank with the host.
#pragma once

#include "canvas.h"
#include "dsp.h"
#include "panel_art.h"
#include "params.h"
#include "plugin_base.h"
#include "vocalist.h"

#include <sixteen/audio-input.h>
#include <sixteen/screen-v1.h>
#include <sixteen/track-input.h>

#include <atomic>
#include <vector>

namespace zilla
{

// A bundled preset (SPEC 8, Presets): a load key the host passes back, a name it shows, and one value per parameter.
struct VocoderPreset
{
    const char* key;
    const char* name;
    double values[kParamCount];
};
extern const VocoderPreset kVocoderPresets[];
extern const uint32_t kVocoderPresetCount;

class Vocoder;

// The plug-in's own page (SPEC 9, The plug-in's screen): org.sixteen.screen/2, and /1 for hosts that only have
// version 1. Both versions share the drawing; version 2 reports which panels it repainted. Every call is on the main
// thread.
class VocoderScreen
{
  public:
    explicit VocoderScreen(Vocoder& v) : v_(v) {}
    void open(int width, int height);
    void close();
    // Paints what changed (everything when full) and lists the rectangles it painted. Returns how many.
    uint32_t paint(Canvas& c, bool full, sixteen_screen_rect_t* dirty, uint32_t maxDirty);
    bool touch(int32_t phase, int32_t x, int32_t y);
    bool selectorTurn(int32_t delta);
    bool selectorPush();

    static const sixteen_plugin_screen_t kVersion2;
    static const sixteen_plugin_screen_v1_t kVersion1;

    const RemotePage& bank() const;
    bool isOpen() const { return width_ > 0; }

    // The six pages. Each binds the six encoders and picks the picture above the dials.
    enum Section : uint8_t { Play, Voice, Speech, Synth, Chord, InOut, SectionCount };

  private:
    enum Drag : uint8_t { Idle, Button, Dial, Choice, Piano, Face, Echo, Formants, AttackGrip, ReleaseGrip, Consonants, Filter, LeftField, RightField, Throw };
    struct View
    {
        double v[kParamCount];
        uint8_t mouth[16], band[16]; // the levels, in the steps the mouth and the filter bank show
        Section section;
        bool live, lineup, quiet, awake;
        uint8_t held;
        uint8_t gaze[2];   // where the eyes look, in steps of about a third of a pixel
        uint8_t moving[2]; // the controls the plate explains, or 0
        int8_t slot, base;
        uint8_t pick, tracks, own; // the open track picker (1 the voice's, 2 the tone's), and the host's tracks
        uint8_t thrown;            // the button on PLAY that a finger holds down, counted from 1, or 0
    };
    void endDrag();
    void reconcile();
    void draw(Canvas& c, const View& now) const;        // everything, inside the canvas's clip
    void drawStage(Canvas& c, const View& now) const;
    static const char* words(const View& now);
    void drawTracks(Canvas& c, const View& now) const;
    void drawLineup(Canvas& c, const View& now) const;
    bool pressed(int x, int y, const double* values);   // a finger lands on something that acts at once
    void grab(int x, int y, const double* values);      // ... or on something it can move
    void drag(int x, int y, PluginBase::Gesture gesture);
    struct Point
    {
        float x, y;
    };
    Point gripOf(Drag drag, const double* values) const; // where a picture's grip sits
    void setVoice(int voice);
    // Chords move with their root while they still match one of the four chord buttons.
    int chordShape(const double* values) const;
    void setChord(int shape, double root, PluginBase::Gesture gesture);
    void setRoot(double root, PluginBase::Gesture gesture);
    void showKey(int key); // pages the keyboard to a note outside its two octaves

    Vocoder& v_;
    int width_ = 0, height_ = 0;
    std::vector<uint32_t> panel_; // the 780 x 285 panel, when the host wants another size
    panel::Skin skin_;
    View shown_{};
    bool valid_ = false;
    // Navigation and drag state never enter a patch.
    Section section_ = Play;
    bool lineup_ = false;
    int8_t slot_ = 0, base_ = 36;
    uint8_t pick_ = 0;
    int silence_ = 0;
    Drag drag_ = Idle;
    int8_t dragShape_ = 0;
    bool travelled_ = false;
    clap_id xParam_ = 0, yParam_ = 0; // what the finger moves; 0 for nothing
    clap_id moving_[2] = {};          // what moved last, and for how many more frames the plate explains it
    int movingFor_ = 0;
    double startValue_ = 0;
    uint8_t thrown_ = 0;
    double thrownTo_ = 0;
    bool caught_ = false;             // the finger landed on the grip, this far from its middle
    Point catch_{};
    int startY_ = 0, startBank_ = -1, activeBank_ = -1;
};

class Vocoder final : public PluginBase
{
  public:
    explicit Vocoder(const clap_host_t* host);

    static constexpr uint32_t kBands = 16;
    // Shared by the Retro and Future engines (vocoder.cpp / future.cpp).
    static constexpr float kFutureMakeup = 23.0f; // Future wet gain (single-stage bank; calibrated to the test signal)
    static constexpr float kVf11Makeup = 31.5f;
    static constexpr uint32_t kLpfMask[4] = {0xFFFFFFFFu, 0u, 0u, 0u}; // lane 0 of group 0 is the band-0 low-pass
    static constexpr uint32_t kControlFrames = 16; // the control rate: envelopes, tuning and the bank coefficients

    bool liveInput() const { return inputSource_ == SIXTEEN_INPUT_EXTERNAL; }
    // The host's tracks, when it can feed them to Aux, and the one Zilla is on. 0: none.
    uint32_t tracks() const { return tracks_; }
    uint32_t ownTrack() const { return ownTrack_; }
    VocoderScreen& screen() { return screen_; }
    bool loadPreset(const char* key); // [main]
    uint8_t bandLevel(uint32_t band) const
    {
        return levels_[band < kBands ? band : 0].load(std::memory_order_relaxed);
    }
    // The newest note a pad or MIDI holds, or 0. The panel shows it on the keyboard.
    uint8_t heldNote() const { return heldNote_.load(std::memory_order_relaxed); }
    void screenOpened();
    void screenClosed();

  protected:
    bool onActivate(double sampleRate) override;
    void onReset() override;
    void upgradeState(uint8_t, double* values) override;
    clap_process_status onProcess(const clap_process_t* p) override;
    const void* onExtension(const char* id) override;
    void onParamChanged(uint32_t index, double value) override;

  private:
    // Tolerance scales these fixed parts variations so a patch is repeatable.
    static constexpr float kScatterPitchA[kBands] = {-0.848f, -0.590f, 0.103f, 0.257f, 0.831f, -0.007f, -0.047f, 0.234f,
                                                       -0.876f, 0.788f,  -0.899f, 0.006f, -0.383f, 0.996f, -0.178f, 0.816f};
    static constexpr float kScatterPitchS[kBands] = {-0.935f, 0.315f, -0.138f, -0.127f, -0.724f, 0.214f, -0.736f, -0.124f,
                                                       -0.613f, 0.389f, 0.734f,  0.432f,  0.510f,  -0.892f, -0.792f, -0.539f};
    static constexpr float kScatterGain[kBands] = {-0.569f, 0.038f, 0.611f, -0.797f, 0.644f, -0.910f, -0.898f, -0.124f,
                                                     -0.659f, 0.641f, 0.844f, -0.722f, -0.966f, -0.674f, 0.922f, -0.110f};
    static_assert(kBands == 16, "the scatter tables list sixteen bands");

    struct Route
    {
        int cur = 0;
        int prev = 0;
        Ramp fade;
    };
    struct Stereo
    {
        const float* l = nullptr;
        const float* r = nullptr;
    };
    // One Aux: the voice's or the tone's. A change of track fades out, asks the host for the other one, and fades in.
    struct Feed
    {
        uint32_t asked = 0;
        Ramp gain;
        float faded[2][kControlFrames];
    };
    struct Bands // coefficients and state of the two 16-band, 4-pole filter banks
    {
        // Two stagger-tuned 2-pole stages per channel: A = stage 1, B = stage 2. Band 0 is a 2-pole
        // Butterworth low-pass with its second stage parked; bands 1..15 are two 2-pole band-passes
        // with stage Q 7.8, detuned by 1.1808 about the band centre (the Bode/Moog channel filter).
        alignas(16) float anA1[kBands] {}, anA2[kBands] {}, anA3[kBands] {};
        alignas(16) float anB1[kBands] {}, anB2[kBands] {}, anB3[kBands] {};
        alignas(16) float syA1[kBands] {}, syA2[kBands] {}, syA3[kBands] {};
        alignas(16) float syB1[kBands] {}, syB2[kBands] {}, syB3[kBands] {};
        alignas(16) float an1S1[kBands] {}, an1S2[kBands] {}; // analyzer, first 2-pole band-pass
        alignas(16) float anS1[kBands] {}, anS2[kBands] {};   // analyzer, second 2-pole band-pass (the band output)
        alignas(16) float sy1S1[kBands] {}, sy1S2[kBands] {}; // synthesizer, first 2-pole band-pass
        alignas(16) float syS1[kBands] {}, syS2[kBands] {};   // synthesizer, second 2-pole band-pass (the band output)
        alignas(16) float env[kBands] {};
        alignas(16) float sm[kBands] {};  // the followers' output after a fixed 2 ms smoothing pole (ripple trim)
        alignas(16) float sm2[kBands] {}; // and a second, faster 1 ms pole: the final band gain is much smoother
        alignas(16) float gain[kBands] {};
    };

    void setRoute(Route& r, int source);
    uint32_t trackFor(int feed) const;
    uint32_t wantedTrack(uint32_t port); // [audio] what the host puts on that input next
    void settleFeeds();
    Stereo take(Feed& feed, const Stereo& port, uint32_t from, uint32_t n);
    void controlTick();
    void updateBankCoefficients(float shift, float spread, float sharp, float tolerance);
    void updateVoiceTuning(float cutoff, float resonance);
    void clearAudioState(); // all filter and follower state, and the oscillator phase
    void clearFilters();    // filter and follower state only (the idle path keeps the oscillator phase)
    void renderSpan(uint32_t from, uint32_t to, const float* inL, const float* inR, const Stereo& voicePort,
                    const Stereo& tonePort, float* outL, float* outR);
    void fillCarrier(const float* left, const float* right, const float* auxL,
                     const float* auxR, uint32_t n);
    void updateDigitalControl();
    void addStereo(float* left, float* right, uint32_t n);
    void updateRoboControl();
    void processRobo(uint32_t n);
    void fitTract();
    void switchEngine();
    void processSegment(const float* mod, const float* carrier, float* wet, uint32_t n);
    void updateFutureBankCoefficients(float shift, float spread, float sharp);
    // Per-tick Future/VF11 envelope targets (called from renderSpanFuture at tick boundaries only,
    // so block splits cannot change the result): reads bands_.env at the previous tick's end.
    void updateFutureTargets();
    void processSegmentFuture(const float* mod, const float* carrier, float* wet, uint32_t n);
    void addHissNoise(float* carBuf, uint32_t n);
    // Chord-note update (voices 2..5) at control rate, in its own function so its branches cannot bloat
    // controlTick (measured: inlining it grew controlTick by ~900 bytes and cost ~800 instructions/call).
    __attribute__((noinline)) void updateChordNotes(float basePitch);
    void updateHissGate();
    void publishLevels();
    bool quietEnough() const;
    uint32_t activeVoices() const { return voiceCount_; }
    float valueOf(VocoderParam id) const { return static_cast<float>(value(paramIndex(id))); }

    Bands bands_;
    Route modRoute_, carRoute_;
    Feed feeds_[2]; // the voice, the tone
    bool hold_ = false;
    int wave_ = 0;

    // Per-sample parameter ramps (output stage) and per-control-tick ramps (bank and voice tuning).
    Ramp mixS_, driveS_, sibS_, gainS_, vlevelS_, balS_;
    Ramp shiftT_, spreadT_, sharpT_, tolT_, attackT_, releaseT_, sibHzT_, cutoffT_, resoT_, toneT_, pitchT_;
    Ramp delayT_, returnT_;
    Ramp gateT_; // Future per-band noise gate threshold (0..1), control-rate
    // Chord notes 2..5 glide with the same ramp length as the base note (set wherever pitchT_ is lengthed).
    Ramp pitch2T_, pitch3T_, pitch4T_, pitch5T_;
    float lastShift_ = 1e9f, lastSpread_ = 1e9f, lastSharp_ = 1e9f, lastTol_ = 1e9f;
    float lastAttack_ = 1e9f, lastRelease_ = 1e9f, lastSibHz_ = 1e9f, lastCut_ = 1e9f, lastRes_ = 1e9f, lastTone_ = 1e9f;
    float lastPitch_ = 1e9f;
    float lastPitch2_ = 1e9f, lastPitch3_ = 1e9f, lastPitch4_ = 1e9f, lastPitch5_ = 1e9f;

    // Envelope followers, sibilance (the DIRECT high channel) and tone.
    float attCoef_ = 0.1f, relCoef_ = 0.001f;
    float smCoef_ = 0.01f;      // the post-follower smoothing pole (fixed 2 ms)
    float sm2Coef_ = 0.02f;     // a second smoothing pole (fixed 1 ms): more ripple trim, negligible cost
    int hissMode_ = 1;          // 0 Buzz, 1 Hiss+Buzz, 2 Hiss (the Moog front-panel HISS/BUZZ mode)
    // Saved Mode values. Classic 16 remains available to existing sessions and presets.
    int engineMode_ = 2; // 0 Classic, 1 Future, 2 Intergalactic, 3 Robo, 4 Clockwork, 5 Daft
    // Hiss/Buzz discriminator and pink-noise generator (Bode 7702): the analyzer's upper bands against all
    // sixteen decide voiced "buzz" (external carrier) vs unvoiced "hiss" (pink noise), which replaces the
    // carrier input of the synthesis VCAs in Hiss+Buzz mode.
    float hissGate_ = 0.0f, hissAttCoef_ = 0.005f, hissRelCoef_ = 0.001f;
    float sibEnvCtrl_ = 0.0f; // control-rate envelope of the DIRECT highs, used by the discriminator
    float pinkB0_ = 0.0f, pinkB1_ = 0.0f, pinkB2_ = 0.0f;
    uint32_t noiseState_ = 0x9E3779B9u;
    uint32_t hissTick_ = 0; // counts control ticks; the discriminator gate updates every 4th tick
    // DIRECT high channel: a true 4th-order Butterworth high-pass (two 2-pole sections, Q 0.5412 and 1.3066,
    // -3 dB on the split) rather than two identical sections.
    float sib1A1_ = 0, sib1A2_ = 0, sib1A3_ = 0, sib1K_ = 1.8477591f;
    float sib2A1_ = 0, sib2A2_ = 0, sib2A3_ = 0, sib2K_ = 0.7653669f;
    float sib1S1_ = 0, sib1S2_ = 0, sib2S1_ = 0, sib2S2_ = 0;
    float sibLpCoef_ = 0.2f, sibLpT_ = 0; // 15 kHz one-pole low-pass: the Moog DIRECT channel spans 5080..15000 Hz
    float toneLp_ = 0, toneFcCoef_ = 0.1f, toneLowGain_ = 1, toneHighGain_ = 1;
    float outSatPre_ = 1.15f, outSatInv_ = 0.8696f; // wet output-stage saturation (Drive adds above this floor)

    // Built-in carrier voice: five oscillators (Note, Note2..Note5) summed into one four-pole Moog-style
    // ladder low-pass (one shared filter, so a five-voice chord costs oscillators, not five filters), with a
    // little always-on saturation at the ladder input and a touch of analog pitch drift. Voices 2..5 only run
    // when their note differs from the base note (see voiceOn_[1..4]).
    static constexpr uint32_t kVoices = 5;
    float phase_[kVoices] = {};
    // Free upper register in the modular voice, close unison in Future.
    float rankPhase_[kVoices] {}, rankStep_[kVoices] {};
    static constexpr uint32_t kTableSize = 256;
    float chime_[kTableSize + 1] {}, overtones_[kTableSize + 1] {}, chimeLast_ = 0;
    float shimmer_ = 0;
    void generateVoice(uint32_t frames);
    float ladderBias_ = 0;
    float voiceInc_[kVoices] = {};
    uint32_t voiceOn_[kVoices] = {1, 0, 0, 0, 0}; // per-voice sounding flags (1 = sounding)
    uint32_t voiceCount_ = 1;                     // cached sounding count (voiceFrame's normaliser; control-rate)
    float voiceG_ = 0.1f, voiceK_ = 0.0f, voiceA4_ = 0.0f, voiceDenom_ = 1.0f, voiceInGain_ = 1.0f;
    float voiceS_[4] = {0, 0, 0, 0};
    float drift1C_ = 1.0f, drift1S_ = 0.0f, drift1DC_ = 1.0f, drift1DS_ = 0.0f;
    float drift2C_ = 1.0f, drift2S_ = 0.0f, drift2DC_ = 1.0f, drift2DS_ = 0.0f;
    float driftPitch_ = 1.0f; // 1 + the two drift LFOs' pitch offset, updated once per control tick
    // The built-in carrier voice's own spectral voicing: two first-order shelves that tilt it up by about
    // (f / 159 Hz)^0.65 (about +3.9 dB of power per octave above 159 Hz, within +-1 dB from 178 Hz to 4.5 kHz),
    // so a low saw note lands in the 16 bands with the same warm, even balance as a flat (noise) carrier would.
    float sh1B0_ = 1.0f, sh1B1_ = 0.0f, sh1A1_ = 0.0f, sh1X1_ = 0.0f, sh1Y1_ = 0.0f;
    float sh2B0_ = 1.0f, sh2B1_ = 0.0f, sh2A1_ = 0.0f, sh2X1_ = 0.0f, sh2Y1_ = 0.0f;

    // The voice runs at 2x the host rate (oscillator, ladder saturation and shelves), then a 16-tap
    // windowed-sinc decimator drops it back: this keeps the boosted saw's aliasing and saturation products out
    // of the audio band. The shelves and ladder coefficients are set for the 2x rate in onActivate/tuning.
    static constexpr uint32_t kDecTaps = 16;
    alignas(16) float decTaps_[kDecTaps] {};
    alignas(16) float decZ_[kDecTaps] {};

    // 45 Hz 2-pole Butterworth high-passes on the modulator and on the wet output: mic-pre rumble cannot pump
    // the 50..159 Hz low band, and nothing below Moog's 50 Hz bottom leaves the plug-in.
    float hpA1_ = 0.0f, hpA2_ = 0.0f, hpA3_ = 0.0f, hpK_ = 1.41421356f;
    float modHpS1_ = 0.0f, modHpS2_ = 0.0f, wetHpS1_ = 0.0f, wetHpS2_ = 0.0f;

    inline float voiceLadder(float x)
    {
        // Four TPT one-poles, each in its one-multiply integrator form: v = (in - s) * a; y = v + s; s' = y + v.
        // The zero-input response of the cascade is free4; solving the feedback loop exactly gives x1.
        const float a = voiceG_;
        const float s1 = voiceS_[0], s2 = voiceS_[1], s3 = voiceS_[2], s4 = voiceS_[3];
        const float free4 = (1.0f - a) * (s4 + a * (s3 + a * (s2 + a * s1)));
        float x1 = (x * voiceInGain_ - voiceK_ * free4) * voiceDenom_;
        // The asymmetric term rounds one half-cycle sooner. Keep this
        // inside the 2x path, with the same small-signal slope at zero.
        const float rounded = softSat(x1 * 1.30f);
        // Glass keeps the two separate multiplies of the original ladder.
        x1 = engineMode_ == 1 && glass_ ? rounded * (1.0f / 1.30f) * 1.25f :
             (rounded + ladderBias_ * rounded * rounded) * (1.25f / 1.30f);
        float v = (x1 - s1) * a;
        const float y1 = v + s1;
        const float n1 = y1 + v;
        v = (y1 - s2) * a;
        const float y2 = v + s2;
        const float n2 = y2 + v;
        v = (y2 - s3) * a;
        const float y3 = v + s3;
        const float n3 = y3 + v;
        v = (y3 - s4) * a;
        const float y4 = v + s4;
        const float n4 = y4 + v;
        voiceS_[0] = n1;
        voiceS_[1] = n2;
        voiceS_[2] = n3;
        voiceS_[3] = n4;
        return y4;
    }

    // Segment scratch (a control segment is at most 16 frames).
    static constexpr uint32_t kSeg = 16;
    alignas(32) float modBuf_[kSeg] {}, carBuf_[kSeg] {}, wetBuf_[kSeg] {}, sibBuf_[kSeg] {};
    alignas(32) float hissGainBuf_[kSeg] {}; // per-sample Hiss gain for the pink-noise carrier (Balance ramp)
    // Oscillators finish before either analysis bank starts. Reuse the
    // same lines for the oversampled mix, then for the band rows.
    alignas(32) float scratch_[kSeg * kBands] {};
    float* envRow(uint32_t k) { return scratch_ + k * kBands; }

    uint32_t tickCountdown_ = 0;
    std::atomic<uint8_t> levels_[kBands];
    uint8_t shownLevels_[kBands] {};
    VocoderScreen screen_{*this};
    // Future-mode per-band storage, kept OUTSIDE Bands at the object's end: enlarging Bands measurably
    // perturbs the Retro path's code generation (+1,100 guest instructions measured for two unused arrays).
    alignas(16) float fGain_[kBands] {}; // Future synthesis gains (presence weights, no polarity alternation)
    alignas(16) float fGate_[kBands] {}; // Future per-band gains at the last tick (thresholded envelopes)
    alignas(16) float fTgt_[kBands] {};  // Future/VF11 per-tick target gains (tick-aligned: block-split invariant)
    alignas(16) float fCoef_[kBands] {}; // Future per-band gain-pole coefficients for the current tick
    float futureQ_ = 1;
    // The modular bank has a separate high-pass channel above its eight middle bands.
    SvfTuning topAnalysis_, topSynthesis_;
    float topPower_ = 0, topVolume_ = 0;
    SvfState topMod_, topCarrier_;
    float spectralSide_[kSeg] {};
    float vowel_[kBands] {}; // slower vowel envelope in Future
    void processTop(const float* mod, const float* carrier, float* wet, uint32_t n);
    float futHighsGain_ = 1.0f; // Future DIRECT-highs level, updated once per tick from the band-power ratio
    // VF11 (mode 2) VUD state: white-noise generator feeding the synthesis VCAs when the modulator is
    // unvoiced, plus the per-segment unvoiced amount. Kept at the object end (layout safety, rev 16).
    float vf11CompGain_ = 1.0f;  // VF11 analysis compressor gain (tick-rate, from modulator envelope)
    float vf11NoiseFilt_ = 0.0f;
    uint32_t vf11NoiseState_ = 0x2545F491u;
    float vf11Unvoiced_ = 0.0f;
    float rackBody_ = 0;
    // Each model scales the common attack and release for its envelope detector.
    // Switching between banks also switches envelope units and filter topology.
    uint32_t tail_ = 0;
    // Modulated side channel. All taps share a ring, with no feedback.
    Ramp widthS_;
    float sideLine_[2048] {}, sideBass_ = 0, sideA_ = 0, sideB_ = 0;
    float sideC_ = 0, sideD_ = 0, ensemble_ = 0;
    uint32_t sideWrite_ = 0, sideValid_ = 0, sideTail_ = 0;
    float oscStep_[kVoices] {};
    float previousWet_ = 0, switchFrom_ = 0, switchFade_ = 0, fadeStep_ = 0;
    float carrierScale_ = 1, retroBody_ = 0, retroPresence_ = 0;
    float retroBodyCoef_ = 0, retroPresenceCoef_ = 0, retroNorm_ = 1;
    float directPower_ = 0;
    int roboStyle_ = 0;
    bool circuit_ = false;
    bool glass_ = false;
    bool crystal() const { return engineMode_ == 1 && !glass_; }
    Ramp detailT_;
    // A slow copy of each envelope separates fresh formants from sustained ones.
    float detailMemory_[kBands] {}, detailCoef_ = 0;
    alignas(16) float classicGain_[kBands] {};
    void updateClassicDetail();
    // Follow the shape of the word rather than its absolute level. A new
    // formant gets a short lift, then the sustained vowel returns to its
    // normal balance. The contrast term is bounded even on a hard attack.
    float articulate(uint32_t band, float level, float focus)
    {
        float& memory = detailMemory_[band];
        if (!hold_)
            memory += detailCoef_ * (level - memory);
        const float onset = std::max(0.0f, level - memory) / (level + memory + 0.0001f);
        return 1 + detailT_.value() * (focus * (0.62f + 0.85f * onset) - 0.19f);
    }
    // The short delay is logically emptied by resetting valid, with no bulk clear in process().
    static constexpr uint32_t kRing = Vocalist::ringSize;
    float ring_[kRing] {};
    struct Robot
    {
        uint32_t write = 0, valid = 0;
        float scope[kBands] {}, peak = 0;
        uint32_t scopeFrames = 0;
        float tap = 0, damping = 0, bass = 0, inputLow = 0, pulseTail = 0, presence = 0;
        // Quarter-rate speech analysis. Lattice synthesis runs on a separate variable clock.
        static constexpr int order = 14;
        SvfState aa[2];
        float previous = 0, history[order] {}, correlation[order+1] {};
        float reflection[order] {}, target[order] {}, memory[order+1] {};
        float clock = 0, phase = 0, step = 0, increment = 0, pulse = 0;
        float y0 = 0, y1 = 0, y2 = 0, y3 = 0;
        float gain = 0, targetGain = 0, unvoiced = 0, high = 0, power = 0;
        uint32_t decimate = 0, frame = 0;
    } robot_;
    SvfTuning antiAlias_[2];
    float corrCoef_ = 0, combLpCoef_ = 0, combHpCoef_ = 0;
    float circuitLpCoef_ = 0, circuitHpCoef_ = 0;
    // Exact, unshifted centres for the current engine and Spread.
    // Reset and engine switches invalidate the key before the next tick.
    float bankHz_[kBands] {};
    struct StereoTargets
    {
        float a = 0, b = 0, c = 0, d = 0, space = 0;
        uint32_t tail = 0;
    } sideTargets_;
    bool sideTargetsDirty_ = true;
    Vocalist vocalist_;
    PitchGuide guide_;
    uint32_t inputSource_ = SIXTEEN_INPUT_NONE;
    uint32_t tracks_ = 0, ownTrack_ = 0;
    Ramp padGate_;
    float bends_[kVoices]{};
    // The notes that sound for the held keys, the newest first, and the key that bends each. 0: none
    int padChord_ = 0;
    unsigned tones_ = 0; // so many of them are one pad's chord, and slide with it
    uint8_t played_[kVoices]{}, bentBy_[kVoices]{};
    void spreadKeys();
    std::atomic<uint8_t> heldNote_{0};
    void updatePlayedNotes(bool first);
};

} // namespace zilla
