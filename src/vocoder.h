// SPDX-License-Identifier: MIT
//
// Syllable: a vintage-style vocoder effect for the SP-16 (sp16plugins SPEC 0.2). A 16-band analysis/synthesis
// filter bank with diode-style envelope followers, a sibilance (unvoiced noise) path, analog component tolerance, a
// warm output stage, and a built-in Kerf-style five-voice carrier synth: five oscillators (Note + Note2..Note5)
// summed into one resonant low-pass.
// The modulator and the carrier are routable: each can come from the main input, the optional aux input, or the
// built-in voice (carrier only). Its own page shows the band envelopes and two touch pads.
#pragma once

#include "canvas.h"
#include "dsp.h"
#include "plugin_base.h"

#include <sixteen/screen-v1.h>

#include <atomic>

namespace syl
{

// Parameter ids. Their order is also the order a host without clap.remote-controls pages through, six per encoder
// page (SPEC 6, Parameters and the encoders), which matches the remote-controls pages below.
enum VocoderParam : clap_id
{
    kModSrc = 1,
    kCarSrc,
    kShift,
    kSpread,
    kSharp,
    kMix,
    kAttack,
    kRelease,
    kHold,
    kSibilance,
    kSibFreq,
    kWave,
    kNote,
    kFine,
    kCutoff,
    kResonance,
    kGlide,
    kLevel,
    kDrive,
    kTone,
    kGain,
    kTolerance,
    kHissMode,
    kBalance,
    kNote2,
    kNote3,
    kNote4,
    kNote5,
    kGate,
    kMode,
    kRoboStyle
};
constexpr uint32_t kParamCount = 31;
inline uint32_t paramIndex(VocoderParam id)
{
    return id - 1;
}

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

  private:
    enum Panel
    {
        kFormant,
        kResponse,
        kBands,
        kInfo,
        kPanels
    };
    struct View
    {
        double v[kParamCount];
        uint8_t level[16];
        bool dragFormant, dragResponse;
    };
    enum Drag
    {
        kNoDrag,
        kFormantDrag,
        kResponseDrag
    };
    bool differs(Panel panel, const View& a, const View& b) const;
    void draw(Canvas& c, Panel panel, const View& v);
    void padValues(int32_t x, int32_t y, double& xValue, double& yValue) const;
    void endDrag();

    Vocoder& v_;
    int width_ = 0, height_ = 0;
    Rect rect_[kPanels];
    View shown_{};
    bool valid_ = false;
    Drag drag_ = kNoDrag;
};

class Vocoder final : public PluginBase
{
  public:
    explicit Vocoder(const clap_host_t* host);

    static constexpr uint32_t kBands = 16;
    // Shared by the Retro and Future engines (vocoder.cpp / future.cpp).
    static constexpr float kFutureMakeup = 33.0f; // Future wet gain (single-stage bank; calibrated to the test signal)
    static constexpr float kVf11Makeup = 40.0f; // VF11 wet gain (grouped-band trims; calibrated to the test signal)
    static constexpr uint32_t kLpfMask[4] = {0xFFFFFFFFu, 0u, 0u, 0u}; // lane 0 of group 0 is the band-0 low-pass
    static constexpr uint32_t kControlFrames = 16; // the control rate: envelopes, tuning and the bank coefficients

    VocoderScreen& screen() { return screen_; }
    bool loadPreset(const char* key); // [main]
    uint8_t bandLevel(uint32_t band) const
    {
        return levels_[band < kBands ? band : 0].load(std::memory_order_relaxed);
    }
    void screenOpened();
    void screenClosed();

  protected:
    bool onActivate(double sampleRate) override;
    void onReset() override;
    clap_process_status onProcess(const clap_process_t* p) override;
    const void* onExtension(const char* id) override;
    void onParamChanged(uint32_t index, double value) override;

  private:
    struct Route
    {
        int cur = 0;
        int prev = 0;
        Ramp fade;
    };
    struct Bands // coefficients and state of the two 16-band, 4-pole filter banks
    {
        // Two stagger-tuned 2-pole stages per channel: A = stage 1, B = stage 2. Band 0 is a 4th-order
        // Butterworth low-pass (stage 1 Q 0.5412, stage 2 Q 1.3066); bands 1..15 are two 2-pole band-passes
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
        float envMax = 0;
    };

    void setRoute(Route& r, int source);
    void controlTick();
    void updateBankCoefficients(float shift, float spread, float sharp, float tolerance);
    void updateVoiceTuning(float cutoff, float resonance);
    void clearAudioState(); // all filter and follower state, and the oscillator phase
    void clearFilters();    // filter and follower state only (the idle path keeps the oscillator phase)
    void renderSpan(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                    const float* auxR, float* outL, float* outR);
    // Polyphonic voice path (voiceCount_ > 1): a thin wrapper used only then, so renderSpan's compiled body --
    // and its register allocation -- is exactly the monophonic one when the chord is off.
    void renderSpanPoly(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                        const float* auxR, float* outL, float* outR);
    // Future-mode span renderer (its own compiled body for the same reason as renderSpanPoly).
    void renderSpanFuture(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                          const float* auxR, float* outL, float* outR);
    // Robo mode span renderer (robo.cpp; its own translation unit so its code cannot perturb the
    // Retro/Future bodies, same discipline as future.cpp).
    void renderSpanRobo(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                        const float* auxR, float* outL, float* outR);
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
    // The oversampled poly carrier voice, one host frame at a time (kept out of renderSpan's main loop so the
    // voice loop's registers cannot spill into it: the same separate-function discipline as addHissNoise).
    void updateHissGate();
    void publishLevels();
    bool quietEnough() const { return bands_.envMax < 1e-5f && hissGate_ == 0.0f; }
    uint32_t activeVoices() const { return voiceCount_; }
    float valueOf(VocoderParam id) const { return static_cast<float>(value(paramIndex(id))); }

    Bands bands_;
    Route modRoute_, carRoute_;
    bool hold_ = false;
    int wave_ = 0;

    // Per-sample parameter ramps (output stage) and per-control-tick ramps (bank and voice tuning).
    Ramp mixS_, driveS_, sibS_, gainS_, vlevelS_, balS_;
    Ramp shiftT_, spreadT_, sharpT_, tolT_, attackT_, releaseT_, sibHzT_, cutoffT_, resoT_, toneT_, pitchT_;
    Ramp gateT_; // Future per-band noise gate threshold (0..1), control-rate
    // Chord notes 2..5 glide with the same ramp length as the base note (set wherever pitchT_ is lengthed).
    Ramp pitch2T_, pitch3T_, pitch4T_, pitch5T_;
    float lastShift_ = 1e9f, lastSpread_ = 1e9f, lastSharp_ = 1e9f, lastTol_ = 1e9f;
    float lastAttack_ = 1e9f, lastRelease_ = 1e9f, lastSibHz_ = 1e9f, lastCut_ = 1e9f, lastRes_ = 1e9f, lastTone_ = 1e9f;
    float lastPitch_ = 1e9f;
    float lastGate_ = 1e9f;
    bool futureBankDirty_ = true; // Future coefficients rebuild when Shift/Spread/Gate change
    float lastPitch2_ = 1e9f, lastPitch3_ = 1e9f, lastPitch4_ = 1e9f, lastPitch5_ = 1e9f;

    // Envelope followers, sibilance (the DIRECT high channel) and tone.
    float attCoef_ = 0.1f, relCoef_ = 0.001f;
    float smCoef_ = 0.01f;      // the post-follower smoothing pole (fixed 2 ms)
    float sm2Coef_ = 0.02f;     // a second smoothing pole (fixed 1 ms): more ripple trim, negligible cost
    int hissMode_ = 1;          // 0 Buzz, 1 Hiss+Buzz, 2 Hiss (the Moog front-panel HISS/BUZZ mode)
    int engineMode_ = 0;        // 0 Retro (Bode/Moog analog simulation), 1 Future (digital, Radias/Vocodex-style),
                                // 2 VF11 (MAM VF-11/PCP330-style 11-band crossover voicing on the Future engine)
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
        // Soft saturation at the ladder input, unity small-signal gain. It rounds the saw's wrap and limits
        // the resonant peak as an analog ladder's input pair does.
        x1 = softSat(x1 * 1.30f) * (1.0f / 1.30f) * 1.25f;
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
    alignas(32) float envScratch_[kSeg][kBands] {};

    uint32_t tickCountdown_ = 0;
    std::atomic<uint8_t> levels_[kBands];
    uint8_t shownLevels_[kBands] {};
    VocoderScreen screen_{*this};
    // Future-mode per-band storage, kept OUTSIDE Bands at the object's end: enlarging Bands measurably
    // perturbs the Retro path's code generation (+1,100 guest instructions measured for two unused arrays).
    alignas(16) float fGain_[kBands] {}; // Future synthesis gains (no polarity alternation, no tilt)
    alignas(16) float fGate_[kBands] {}; // Future per-band gains at the last tick (thresholded envelopes)
    alignas(16) float fTgt_[kBands] {};  // Future/VF11 per-tick target gains (tick-aligned: block-split invariant)
    alignas(16) float fCoef_[kBands] {}; // Future per-band gain-pole coefficients for the current tick
    float futHighsGain_ = 1.0f; // Future DIRECT-highs level, updated once per segment from the band-power ratio
    // VF11 (mode 2) VUD state: white-noise generator feeding the synthesis VCAs when the modulator is
    // unvoiced, plus the per-segment unvoiced amount. Kept at the object end (layout safety, rev 16).
    float vf11CompGain_ = 1.0f;  // VF11 analysis compressor gain (tick-rate, from modulator envelope)
    float vf11NoiseFilt_ = 0.0f;
    uint32_t vf11NoiseState_ = 0x2545F491u;
    float vf11Unvoiced_ = 0.0f;
    // Future attack/release reuse attCoef_/relCoef_ (power-domain poles are their squares; see future.cpp).
    // --- Robo mode (mode 3, robo.cpp), kept at the object's end like the Future state above. ---
    int roboStyle_ = 0;          // 0 Boss (VT-1: fixed pitch + free formant), 1 Lexicon (PCM 41: tight
                                 // feedback comb + mild pitch offset; the Planet Rock voice)
    Ramp roboPitchScaleT_;       // control-rate pitch multiplier (robot pitch from Note/Fine/Glide, else 1)
    float roboPhase_ = 0.0f;     // excitation oscillator phase (Boss); also the comb's write phase (Lexicon)
    float roboFiltX_[12] = {};   // tone/pink filter state kept by the shared span fill (not used by robo.cpp)
    float roboEnv_ = 0.0f;       // control-rate modulator level (gate + sleep), smoothed per tick
    float roboExc_ = 0.0f;       // low-passed white noise for unvoiced Boss segments
    float roboUnvoiced_ = 0.0f;  // per-tick unvoiced amount (upper-band share), set once per tick
    uint32_t roboNoiseState_ = 0x9E3779B9u;
    // Boss formant bank: four resonant 2-pole band-passes (TPT state-variable form) whose gains come
    // from the 16-band envelope scratch (groups of bands). One shared bank, not per-band.
    static constexpr uint32_t kRoboFormants = 4;
    float rbA1_[kRoboFormants] = {}, rbA2_[kRoboFormants] = {}, rbA3_[kRoboFormants] = {};
    float rbS1_[kRoboFormants] = {}, rbS2_[kRoboFormants] = {};
    float rbGain_[kRoboFormants] = {}; // per-tick formant gains (from bands_.sm2 groups)
    alignas(16) float roboHist_[2048] = {}; // Lexicon comb delay history (46 ms at 44.1 kHz); Boss wets
                                           // the same buffer with silence (idle path friendly).
    float roboCombA1_ = 0.0f, roboCombA2_ = 0.0f, roboCombA3_ = 0.0f; // comb low-pass coefficients
    // Lexicon comb state (one-pole low-pass in the feedback loop, like the PCM 41's darkening repeats).
    float roboCombLp_ = 0.0f, roboCombCoef_ = 0.35f;
    float roboLastPitch_ = 1e9f; // Robo pitch cache (rebuild guard)
};

} // namespace syl
