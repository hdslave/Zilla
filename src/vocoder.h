// SPDX-License-Identifier: MIT
//
// Syllable: a vintage-style vocoder effect for the SP-16 (sp16plugins SPEC 0.2). A 16-band analysis/synthesis
// filter bank with diode-style envelope followers, a sibilance (unvoiced noise) path, analog component tolerance, a
// warm output stage, and a built-in Kerf-style monophonic carrier voice: one oscillator and a resonant low-pass.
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
    kTolerance
};
constexpr uint32_t kParamCount = 22;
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
    struct Bands // coefficients and state of the two 16-band filter banks
    {
        alignas(16) float anA1[kBands] {}, anA2[kBands] {}, anA3[kBands] {};
        alignas(16) float syA1[kBands] {}, syA2[kBands] {}, syA3[kBands] {};
        alignas(16) float anS1[kBands] {}, anS2[kBands] {};
        alignas(16) float syS1[kBands] {}, syS2[kBands] {};
        alignas(16) float env[kBands] {};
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
    void processSegment(const float* mod, const float* carrier, float* wet, uint32_t n);
    void publishLevels();
    bool quietEnough() const { return bands_.envMax < 1e-5f && sibEnv_ < 1e-5f; }
    float valueOf(VocoderParam id) const { return static_cast<float>(value(paramIndex(id))); }

    Bands bands_;
    Route modRoute_, carRoute_;
    bool hold_ = false;
    int wave_ = 0;

    // Per-sample parameter ramps (output stage) and per-control-tick ramps (bank and voice tuning).
    Ramp mixS_, driveS_, sibS_, gainS_, vlevelS_;
    Ramp shiftT_, spreadT_, sharpT_, tolT_, attackT_, releaseT_, sibHzT_, cutoffT_, resoT_, toneT_, pitchT_;
    float lastShift_ = 1e9f, lastSpread_ = 1e9f, lastSharp_ = 1e9f, lastTol_ = 1e9f;
    float lastAttack_ = 1e9f, lastRelease_ = 1e9f, lastSibHz_ = 1e9f, lastCut_ = 1e9f, lastRes_ = 1e9f, lastTone_ = 1e9f;
    float lastPitch_ = 1e9f;

    // Envelope followers, sibilance and tone.
    float attCoef_ = 0.1f, relCoef_ = 0.001f;
    float sibAttCoef_ = 0.01f, sibRelCoef_ = 0.001f;
    float sibA1_ = 0, sibA2_ = 0, sibA3_ = 0, sibK_ = 1.41421356f;
    float sibModS1_ = 0, sibModS2_ = 0, sibNoiseS1_ = 0, sibNoiseS2_ = 0, sibEnv_ = 0;
    uint32_t rng_ = 0x1234567u;
    float toneLp_ = 0, toneFcCoef_ = 0.1f, toneLowGain_ = 1, toneHighGain_ = 1;

    // Built-in carrier voice: one oscillator through a resonant low-pass (in the spirit of Kerf).
    float phase_ = 0, voiceInc_ = 0;
    SvfTuning voiceTune_;
    SvfState voiceFilter_;

    // Segment scratch (a control segment is at most 16 frames).
    static constexpr uint32_t kSeg = 16;
    alignas(32) float modBuf_[kSeg] {}, carBuf_[kSeg] {}, wetBuf_[kSeg] {}, sibBuf_[kSeg] {};
    alignas(32) float envScratch_[kSeg][kBands] {};

    uint32_t tickCountdown_ = 0;
    std::atomic<uint8_t> levels_[kBands];
    uint8_t shownLevels_[kBands] {};
    VocoderScreen screen_{*this};
};

} // namespace syl
