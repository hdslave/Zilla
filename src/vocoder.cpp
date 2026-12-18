// SPDX-License-Identifier: MIT
//
// Syllable: a vintage-style vocoder effect. The DSP lives in Vocoder::renderSpan / processSegment; the CLAP glue
// is the sp16plugins template's, shared by plugin_base.cpp.
//
// Signal flow (every stage runs frame by frame, so block splits do not change the result):
//
//   modulator (main input, aux input) ──► 16 analysis band-pass filters ──► diode-style envelope followers
//                                                 │                                 │  (attack / release, Hold)
//                                                 └──► sibilance high-pass → follower → filtered noise
//   carrier (built-in Kerf-style voice, main or aux input) ──► 16 synthesis band-pass filters × envelopes
//                                                 │
//                                                 └──► + sibilance ──► Drive ──► Tone ──► Gain ──► Mix with dry
#include "vocoder.h"

#include "plugins.h"
#include "units.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace syl
{

// ---- What the host sees ---------------------------------------------------------------------------------------

namespace
{
constexpr uint32_t kAuto = CLAP_PARAM_IS_AUTOMATABLE;
constexpr uint32_t kChoice = kAuto | CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM;
constexpr clap_id kNone = CLAP_INVALID_ID;

const char* const kModNames[] = {"In L+R", "In L", "In R", "Aux L+R", "Aux L", "Aux R"};
const char* const kCarNames[] = {"Voice", "In L+R", "In L", "In R", "Aux L+R", "Aux L", "Aux R"};
const char* const kWaveNames[] = {"Saw", "Square", "Triangle"};
const char* const kHoldNames[] = {"Off", "On"};
const char* const kHissNames[] = {"Buzz", "Hiss+Buzz", "Hiss"};

template <uint32_t N> void choiceText(const char* const (&names)[N], double v, char* out, uint32_t size)
{
    int i = static_cast<int>(v + 0.5);
    if (i < 0)
        i = 0;
    if (i >= static_cast<int>(N))
        i = static_cast<int>(N) - 1;
    std::snprintf(out, size, "%s", names[i]);
}

template <uint32_t N> bool choiceFromText(const char* const (&names)[N], const char* text, double* out)
{
    const char* s = units::skipSpaces(text);
    char* end = nullptr;
    const long n = std::strtol(s, &end, 10);
    if (end != s)
    {
        *out = static_cast<double>(n);
        return true;
    }
    for (uint32_t i = 0; i < N; ++i)
    {
        size_t k = 0;
        while (names[i][k] != 0 && s[k] != 0)
        {
            char a = names[i][k], b = s[k];
            if (a >= 'A' && a <= 'Z')
                a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z')
                b = static_cast<char>(b - 'A' + 'a');
            if (a != b)
                break;
            ++k;
        }
        if (names[i][k] == 0)
        {
            *out = static_cast<double>(i);
            return true;
        }
    }
    return false;
}

void modSrcText(double v, char* out, uint32_t size)
{
    choiceText(kModNames, v, out, size);
}
bool modSrcFromText(const char* t, double* out)
{
    return choiceFromText(kModNames, t, out);
}
void carSrcText(double v, char* out, uint32_t size)
{
    choiceText(kCarNames, v, out, size);
}
bool carSrcFromText(const char* t, double* out)
{
    return choiceFromText(kCarNames, t, out);
}
void waveText(double v, char* out, uint32_t size)
{
    choiceText(kWaveNames, v, out, size);
}
bool waveFromText(const char* t, double* out)
{
    return choiceFromText(kWaveNames, t, out);
}
void holdText(double v, char* out, uint32_t size)
{
    choiceText(kHoldNames, v, out, size);
}
bool holdFromText(const char* t, double* out)
{
    return choiceFromText(kHoldNames, t, out);
}
void hissText(double v, char* out, uint32_t size)
{
    choiceText(kHissNames, v, out, size);
}
bool hissFromText(const char* t, double* out)
{
    return choiceFromText(kHissNames, t, out);
}
void voiceNoteText(double v, char* out, uint32_t size)
{
    if (v < 12.5)
        std::snprintf(out, size, "Off");
    else
        units::noteText(v, out, size);
}
bool voiceNoteFromText(const char* t, double* out)
{
    const char* txt = units::skipSpaces(t);
    if (txt[0] != 0 && (txt[0] == 'O' || txt[0] == 'o') && (txt[1] == 'F' || txt[1] == 'f') &&
        (txt[2] == 'F' || txt[2] == 'f'))
    {
        *out = 0.0;
        return true;
    }
    // The stored value is already the MIDI note (0 = Off, 12..96 = C1..C7); a bare number is read the same way.
    double v = 0;
    if (! units::noteFromText(t, &v))
        return false;
    *out = v;
    return true;
}

const char* const kModeNames[] = {"Retro", "Future", "VF11", "Robo"};
void modeText(double v, char* out, uint32_t size)
{
    choiceText(kModeNames, v, out, size);
}
bool modeFromText(const char* t, double* out)
{
    return choiceFromText(kModeNames, t, out);
}

const char* const kRoboStyleNames[] = {"Boss", "Lexicon"};
void roboStyleText(double v, char* out, uint32_t size)
{
    choiceText(kRoboStyleNames, v, out, size);
}
bool roboStyleFromText(const char* t, double* out)
{
    return choiceFromText(kRoboStyleNames, t, out);
}

void balanceText(double v, char* out, uint32_t size)
{
    if (v > 0.005)
        std::snprintf(out, size, "%d%% Hiss", static_cast<int>(std::lround(v * 100)));
    else if (v < -0.005)
        std::snprintf(out, size, "%d%% Buzz", static_cast<int>(std::lround(-v * 100)));
    else
        std::snprintf(out, size, "Balanced");
}
bool balanceFromText(const char* t, double* out)
{
    // Case-insensitive scan for the two words; "Balanced" means 0.
    char buf[48];
    size_t n = 0;
    for (; t[n] && n + 1 < sizeof buf; ++n)
        buf[n] = static_cast<char>(std::tolower(static_cast<unsigned char>(t[n])));
    buf[n] = 0;
    if (std::strstr(buf, "balanced"))
    {
        *out = 0.0;
        return true;
    }
    const bool hiss = std::strstr(buf, "hiss") != nullptr;
    const bool buzz = std::strstr(buf, "buzz") != nullptr;
    if (hiss == buzz)
        return false;
    const double num = std::atof(buf);
    if (! (num >= 0.0 && num <= 100.0))
        return false;
    *out = (hiss ? 1.0 : -1.0) * num / 100.0;
    return true;
}

const ParamInfo kVocoderParams[kParamCount] = {
    {kModSrc, "Mod src", 0, 5, 0, kChoice, modSrcText, modSrcFromText},
    {kCarSrc, "Carrier", 0, 6, 0, kChoice, carSrcText, carSrcFromText},
    {kShift, "Shift", -12, 12, 0, kAuto, units::semitoneText, nullptr},
    {kSpread, "Spread", 0, 1, 0.5, kAuto, units::percentText, units::percentFromText},
    {kSharp, "Sharp", 0, 1, 0.5, kAuto, units::percentText, units::percentFromText},
    {kMix, "Mix", 0, 1, 1, kAuto, units::percentText, units::percentFromText},
    {kAttack, "Attack", 0, 1, 0.46, kAuto, units::attackText, units::attackFromText},
    {kRelease, "Release", 0, 1, 0.23, kAuto, units::releaseText, units::releaseFromText},
    {kHold, "Hold", 0, 1, 0, kChoice, holdText, holdFromText},
    {kSibilance, "Sibilance", 0, 1, 0.25, kAuto, units::percentText, units::percentFromText},
    {kSibFreq, "Sib freq", 0, 1, 0.52, kAuto, units::sibilanceText, units::sibilanceFromText},
    {kWave, "Wave", 0, 2, 0, kChoice, waveText, waveFromText},
    {kNote, "Note", 24, 96, 33, kAuto | CLAP_PARAM_IS_STEPPED, units::noteText, units::noteFromText},
    {kFine, "Fine", -50, 50, 0, kAuto, units::centsText, nullptr},
    {kCutoff, "Cutoff", 0, 1, 0.86, kAuto, units::hzText, units::hzFromText},
    {kResonance, "Resonance", 0, 1, 0.18, kAuto, units::percentText, units::percentFromText},
    {kGlide, "Glide", 0, 1, 0.05, kAuto, units::glideText, units::glideFromText},
    {kLevel, "Level", -24, 12, -9, kAuto, units::dbText, nullptr},
    {kDrive, "Drive", 0, 1, 0.0, kAuto, units::percentText, units::percentFromText},
    {kTone, "Tone", 0, 1, 0.5, kAuto, units::toneText, nullptr},
    {kGain, "Gain", -24, 12, 0, kAuto, units::dbText, nullptr},
    {kTolerance, "Tolerance", 0, 1, 0.12, kAuto, units::percentText, units::percentFromText},
    {kHissMode, "Hiss/Buzz", 0, 2, 1, kChoice, hissText, hissFromText},
    {kBalance, "Balance", -1, 1, 0, kAuto, balanceText, balanceFromText},
    {kNote2, "Note 2", 0, 84, 0, kAuto | CLAP_PARAM_IS_STEPPED, voiceNoteText, voiceNoteFromText},
    {kNote3, "Note 3", 0, 84, 0, kAuto | CLAP_PARAM_IS_STEPPED, voiceNoteText, voiceNoteFromText},
    {kNote4, "Note 4", 0, 84, 0, kAuto | CLAP_PARAM_IS_STEPPED, voiceNoteText, voiceNoteFromText},
    {kNote5, "Note 5", 0, 84, 0, kAuto | CLAP_PARAM_IS_STEPPED, voiceNoteText, voiceNoteFromText},
    {kGate, "Gate", 0, 1, 0.18, kAuto, units::percentText, units::percentFromText},
    {kMode, "Mode", 0, 3, 0, kChoice, modeText, modeFromText},
    {kRoboStyle, "Robo", 0, 1, 0, kChoice, roboStyleText, roboStyleFromText},
};

const RemotePage kVocoderPages[] = {
    {"Vocoder", {kModSrc, kCarSrc, kShift, kSpread, kSharp, kMix, kNone, kNone}},
    {"Response", {kAttack, kRelease, kHold, kSibilance, kSibFreq, kHissMode, kNone, kNone}},
    {"Voice", {kWave, kNote, kFine, kCutoff, kResonance, kGlide, kNone, kNone}},
    {"Output", {kLevel, kDrive, kTone, kGain, kTolerance, kBalance, kNone, kNone}},
    {"Chord", {kNote2, kNote3, kNote4, kNote5, kNone, kNone, kNone, kNone}},
    {"Engine", {kMode, kGate, kRoboStyle, kNone, kNone, kNone, kNone, kNone}},
};

const char* const kVocoderFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_STEREO,
                                        "hdslave:vocoder", nullptr};
} // namespace

// The id never changes once released: projects store it (SPEC 1, Format and binary).
const clap_plugin_descriptor_t kVocoderDescriptor = {
    CLAP_VERSION_INIT,
    "com.hdslave.syllable",
    "Syllable",
    "hdslave",
    "",
    "",
    "",
    "0.1.0",
    "A vintage-style 16-band vocoder with a routable modulator and carrier and a built-in carrier voice",
    kVocoderFeatures};

namespace
{
// State version 1, the format of plugin_base.cpp.
const PluginDef kVocoderDef = {&kVocoderDescriptor, kVocoderParams, paramCountOf(kVocoderParams), kVocoderPages, 6,
                               true,  true, 1};

// Fixed per-band scatter patterns (in -1..1) that the Tolerance control scales: analog component tolerance in a
// band's pitch (semitones) and level (dB). They never change, so a patch sounds the same every time.
constexpr float kScatterPitchA[Vocoder::kBands] = {-0.848f, -0.590f, 0.103f, 0.257f, 0.831f, -0.007f, -0.047f, 0.234f,
                                                   -0.876f, 0.788f,  -0.899f, 0.006f, -0.383f, 0.996f, -0.178f, 0.816f};
constexpr float kScatterPitchS[Vocoder::kBands] = {-0.935f, 0.315f, -0.138f, -0.127f, -0.724f, 0.214f, -0.736f, -0.124f,
                                                   -0.613f, 0.389f, 0.734f,  0.432f,  0.510f,  -0.892f, -0.792f, -0.539f};
constexpr float kScatterGain[Vocoder::kBands] = {-0.569f, 0.038f, 0.611f, -0.797f, 0.644f, -0.910f, -0.898f, -0.124f,
                                                 -0.659f, 0.641f, 0.844f, -0.722f, -0.966f, -0.674f, 0.922f, -0.110f};
static_assert(Vocoder::kBands == 16, "the scatter tables list sixteen bands");

// The 1979 Moog 16-channel vocoder (Model 327A / MBVO, designed by Harald Bode) splits the program with a low
// channel from 50 to 159 Hz and fifteen bands of four semitones (a major third) from 159 Hz to 5080 Hz. Those edges
// are the default channeliser here (Spread 50 %). Per the Bode 7702 circuit description, the lowest channel is a
// low-pass filter, and each of the other fifteen is two cascaded 2-pole band-passes with a high stage Q (about
// 7.8), stagger-tuned about the band centre so the pair covers the 1/3-octave band with steeper skirts than two
// identical stages. The synthesizer filters correspond exactly to the analyzer filters (same shape and Q).
// Rev 24 folds the MAM VF-11 family's tonal balance into this Moog bank (the hardware pairing the user
// asked for): the VF-11's crossover analysis is darker and warmer than the Moog's flat 1/3-octave ladder,
// so Retro now carries the same per-band trims the VF11 mode measured against the hardware family
// (strong lows, a gentle mid scoop, a rolled-off top; see kRetroTrim). The Future/Radias bank keeps its
// flat digital balance.
constexpr float kMakeup = 17.0f;    // overall wet-path gain (set against the test signal, see README)
constexpr float kBankTilt = -0.05f; // per-octave band trim above 159 Hz (negative: high bands trimmed)
constexpr float kBand0Trim = 0.40f;  // the 50..159 Hz low-pass channel trim (set for a warm, even sum)
// Retro per-band trims (rev 24): the MAM-family balance mapped onto the 16 Moog lanes. One trim per lane,
// the same values the VF11 mode's hardware pass settled on; the coherent sweep test tolerates the
// resulting gentle shape (the bank is no longer flat by design - it is warm).
constexpr float kRetroTrim[Vocoder::kBands] = {1.00f, 0.88f, 1.00f, 0.88f, 1.00f, 1.00f, 0.88f, 1.00f,
                                               0.88f, 1.00f, 1.00f, 0.88f, 1.00f, 0.92f, 0.88f, 0.72f};
constexpr float kMoogStageQ = 7.8f; // Bode/Moog 2-pole stage Q (from the Bode 7702 schematic)
// Two stages at Q 7.8, centres fc/sqrt(d) and fc*sqrt(d), have their -3 dB points on a 1/3-octave band's edges
// when d = 1.180814 (solved numerically against the exact TPT state-variable response).
constexpr float kMoogDetune = 1.180814f;
constexpr float kLpfHz = 159.0f;     // band 0: low-pass cutoff, the top of the Moog 50..159 Hz channel
constexpr float kLpfK = 1.41421356f; // 1/Q of the 2-pole Butterworth low-pass (Q 0.7071)
constexpr float kRumbleHz = 45.0f;  // 2-pole Butterworth high-pass on the modulator and the wet output

bool presetFromLocation(const clap_plugin_t* p, uint32_t kind, const char* location, const char* key)
{
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN || location != nullptr || key == nullptr)
        return false;
    return static_cast<Vocoder*>(PluginBase::from(p))->loadPreset(key);
}
const clap_plugin_preset_load_t kPresetLoadExt = {presetFromLocation};

inline float pickMod(int src, float l, float r, float al, float ar)
{
    switch (src)
    {
    case 0: return 0.5f * (l + r);
    case 1: return l;
    case 2: return r;
    case 3: return 0.5f * (al + ar);
    case 4: return al;
    case 5: return ar;
    default: return 0.5f * (l + r);
    }
}

// Carrier source index from the Carrier parameter: 0 is the built-in voice; 1..6 pick from the inputs as pickMod does.
inline float pickCarInput(int src, float l, float r, float al, float ar)
{
    return pickMod(src - 1, l, r, al, ar);
}

inline float oscSample(int wave, float t, float dt)
{
    if (wave == 1) // square, PolyBLEP at both edges
    {
        float sq = t < 0.5f ? 1.0f : -1.0f;
        sq += polyBlep(t, dt);
        float t2 = t + 0.5f;
        if (t2 >= 1.0f)
            t2 -= 1.0f;
        sq -= polyBlep(t2, dt);
        return sq * 0.42f;
    }
    if (wave == 2) // triangle
        return (4.0f * std::fabs(t - 0.5f) - 1.0f) * 0.78f;
    return (((t + t) - 1.0f) - polyBlep(t, dt)) * 0.72f; // saw
}

} // namespace

Vocoder::Vocoder(const clap_host_t* host) : PluginBase(host, kVocoderDef)
{
    for (uint32_t i = 0; i < kBands; ++i)
        levels_[i].store(0, std::memory_order_relaxed);
}

const clap_plugin_t* createVocoder(const clap_host_t* host)
{
    auto* v = new (std::nothrow) Vocoder(host);
    return v ? v->clapPlugin() : nullptr;
}

// ---- Activation, parameters, reset ----------------------------------------------------------------------------

bool Vocoder::onActivate(double sampleRate)
{
    const auto rampSamples = std::max<uint32_t>(1, static_cast<uint32_t>(sampleRate * 0.010));
    const auto rampTicks = std::max<uint32_t>(1, static_cast<uint32_t>(sampleRate * 0.010 / kControlFrames));
    for (Ramp* r : {&mixS_, &driveS_, &sibS_, &gainS_, &vlevelS_})
        r->setLength(rampSamples);
    for (Ramp* r : {&shiftT_, &spreadT_, &sharpT_, &tolT_, &attackT_, &releaseT_, &sibHzT_, &cutoffT_, &resoT_, &toneT_})
        r->setLength(rampTicks);
    for (Ramp* r : {&pitch2T_, &pitch3T_, &pitch4T_, &pitch5T_})
        r->setLength(rampTicks);
    gateT_.setLength(rampTicks);
    roboPitchScaleT_.setLength(rampTicks);
    modRoute_.fade.setLength(rampSamples);
    carRoute_.fade.setLength(rampSamples);
    // The post-follower smoothing pole trims the rectifier's pitch-rate ripple (a fixed 2 ms, short enough to keep
    // the analyzer's few-millisecond response), and the tone split sits at 700 Hz.
    smCoef_ = 1.0f - static_cast<float>(std::exp(-1.0 / (0.002 * sampleRate)));
    sm2Coef_ = 1.0f - static_cast<float>(std::exp(-1.0 / (0.001 * sampleRate)));
    sibLpCoef_ = 1.0f - static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 15000.0 / sampleRate));
    toneFcCoef_ = 1.0f - static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 700.0 / sampleRate));
    // Hiss/Buzz discriminator gate (updated every 4th control tick: 1.45 ms at 44.1 kHz), 4 ms / 35 ms.
    const double hissDt = 4.0 * static_cast<double>(kControlFrames) / sampleRate;
    hissAttCoef_ = 1.0f - static_cast<float>(std::exp(-hissDt / 0.004));
    hissRelCoef_ = 1.0f - static_cast<float>(std::exp(-hissDt / 0.035));
    // Analog drift: two tiny, fixed pitch LFOs (0.37 Hz and a faster shimmer) rotated with quadrature oscillators
    // once per control tick (a 2.75 ms step at 44.1 kHz, far finer than the LFOs need).
    {
        const double w1 = 2.0 * 3.14159265358979 * 0.37 * kControlFrames / sampleRate;
        drift1DC_ = static_cast<float>(std::cos(w1));
        drift1DS_ = static_cast<float>(std::sin(w1));
        const double w2 = 2.0 * 3.14159265358979 * 5.3 * kControlFrames / sampleRate;
        drift2DC_ = static_cast<float>(std::cos(w2));
        drift2DS_ = static_cast<float>(std::sin(w2));
    }
    // The voice's two brightness shelves (zeros at 260 Hz and 2.37 kHz, poles at 1.23 kHz and 7.62 kHz),
    // bilinear at the voice's 2x sample rate.
    const double fs2 = 2.0 * sampleRate;
    auto setupShelf = [&](double fz, double fp, float& b0, float& b1, float& a1) {
        const double K = 2.0 * fs2;
        const double maxF = 0.45 * fs2;
        const double wz = K * std::tan(3.14159265358979 * std::min(fz, maxF) / fs2);
        const double wp = K * std::tan(3.14159265358979 * std::min(fp, maxF) / fs2);
        const double a0 = K + wp;
        b0 = static_cast<float>(wp / wz * (K + wz) / a0);
        b1 = static_cast<float>(wp / wz * (wz - K) / a0);
        a1 = static_cast<float>((wp - K) / a0);
    };
    setupShelf(260.0, 1230.0, sh1B0_, sh1B1_, sh1A1_);
    setupShelf(2369.4, 7615.8, sh2B0_, sh2B1_, sh2A1_);
    // 16-tap Blackman-windowed-sinc decimator for the 2x voice (cutoff 0.42 fs, just below the output Nyquist).
    {
        const uint32_t N = kDecTaps;
        const double fc = 0.42 * sampleRate;
        const double mid = 0.5 * static_cast<double>(N - 1);
        double sum = 0.0;
        for (uint32_t n = 0; n < N; ++n)
        {
            const double x = static_cast<double>(n) - mid;
            const double h = std::fabs(x) < 1e-9 ? 2.0 * fc / fs2
                                                 : std::sin(2.0 * 3.14159265358979 * fc * x / fs2) / (3.14159265358979 * x);
            const double w = 0.42 - 0.5 * std::cos(2.0 * 3.14159265358979 * n / static_cast<double>(N - 1))
                             + 0.08 * std::cos(4.0 * 3.14159265358979 * n / static_cast<double>(N - 1));
            decTaps_[n] = static_cast<float>(h * w);
            sum += decTaps_[n];
        }
        for (uint32_t n = 0; n < N; ++n)
        {
            decTaps_[n] = static_cast<float>(decTaps_[n] / sum);
            decZ_[n] = 0.0f;
        }
    }
    // 45 Hz 2-pole Butterworth high-pass coefficients (modulator and wet output).
    {
        const double g = std::tan(3.14159265358979 * kRumbleHz / sampleRate);
        const double k = 1.41421356;
        const double a1 = 1.0 / (1.0 + g * (g + k));
        hpA1_ = static_cast<float>(a1);
        hpA2_ = static_cast<float>(g * a1);
        hpA3_ = static_cast<float>(g * g * a1);
        hpK_ = static_cast<float>(k);
    }
    onReset();
    return true;
}

void Vocoder::clearAudioState()
{
    for (float& ph : phase_)
        ph = 0.0f;
    drift1C_ = drift2C_ = 1.0f;
    drift1S_ = drift2S_ = 0.0f;
    driftPitch_ = 1.0f;
    noiseState_ = 0x9E3779B9u;
    hissTick_ = 0;
    clearFilters();
}

void Vocoder::clearFilters()
{
    for (uint32_t i = 0; i < kBands; ++i)
    {
        bands_.an1S1[i] = bands_.an1S2[i] = 0.0f;
        bands_.anS1[i] = bands_.anS2[i] = 0.0f;
        bands_.sy1S1[i] = bands_.sy1S2[i] = 0.0f;
        bands_.syS1[i] = bands_.syS2[i] = 0.0f;
        bands_.env[i] = 0.0f;
        bands_.sm[i] = 0.0f;
        bands_.sm2[i] = 0.0f;
    }
    bands_.envMax = 0.0f;
    for (float& s : voiceS_)
        s = 0.0f;
    sh1X1_ = sh1Y1_ = sh2X1_ = sh2Y1_ = 0.0f;
    for (uint32_t i = 0; i < kDecTaps; ++i)
        decZ_[i] = 0.0f;
    modHpS1_ = modHpS2_ = wetHpS1_ = wetHpS2_ = 0.0f;
    sib1S1_ = sib1S2_ = sib2S1_ = sib2S2_ = 0.0f;
    sibLpT_ = 0.0f;
    toneLp_ = 0.0f;
    hissGate_ = 0.0f;
    sibEnvCtrl_ = 0.0f;
    for (uint32_t i = 0; i < kBands; ++i)
    {
        fGate_[i] = 0.0f;
        fTgt_[i] = 0.0f;
        fCoef_[i] = 0.0f;
    }
    futHighsGain_ = 1.0f;
    vf11CompGain_ = 1.0f;
    vf11NoiseFilt_ = 0.0f;
    vf11NoiseState_ = 0x2545F491u;
    vf11Unvoiced_ = 0.0f;
    pinkB0_ = pinkB1_ = pinkB2_ = 0.0f;
    roboPhase_ = 0.0f;
    roboEnv_ = 0.0f;
    roboExc_ = 0.0f;
    roboNoiseState_ = 0x9E3779B9u;
    roboCombLp_ = 0.0f;
    roboLastPitch_ = 1e9f;
    for (uint32_t i = 0; i < kRoboFormants; ++i)
        rbS1_[i] = rbS2_[i] = rbGain_[i] = 0.0f;
    for (float& h : roboHist_)
        h = 0.0f;
}

void Vocoder::onReset()
{
    const float fs = static_cast<float>(sampleRate_);
    (void) fs;
    mixS_.snap(valueOf(kMix));
    driveS_.snap(valueOf(kDrive));
    sibS_.snap(valueOf(kSibilance));
    gainS_.snap(units::gain(valueOf(kGain)));
    vlevelS_.snap(units::gain(valueOf(kLevel)));
    balS_.snap(valueOf(kBalance));

    shiftT_.snap(valueOf(kShift));
    spreadT_.snap(valueOf(kSpread));
    sharpT_.snap(valueOf(kSharp));
    tolT_.snap(valueOf(kTolerance));
    attackT_.snap(valueOf(kAttack));
    releaseT_.snap(valueOf(kRelease));
    sibHzT_.snap(valueOf(kSibFreq));
    cutoffT_.snap(valueOf(kCutoff));
    resoT_.snap(valueOf(kResonance));
    toneT_.snap(valueOf(kTone));

    hold_ = valueOf(kHold) >= 0.5f;
    wave_ = static_cast<int>(valueOf(kWave) + 0.5f);
    hissMode_ = static_cast<int>(valueOf(kHissMode) + 0.5f);
    engineMode_ = static_cast<int>(valueOf(kMode) + 0.5f);
    gateT_.snap(valueOf(kGate));
    roboStyle_ = static_cast<int>(valueOf(kRoboStyle) + 0.5f);
    roboPitchScaleT_.snap(1.0f);

    const float glide = static_cast<float>(units::glideSeconds(valueOf(kGlide)));
    const auto pitchTicks = std::max<uint32_t>(1, static_cast<uint32_t>(glide * sampleRate_ / kControlFrames + 0.5));
    pitchT_.setLength(pitchTicks);
    pitch2T_.setLength(pitchTicks);
    pitch3T_.setLength(pitchTicks);
    pitch4T_.setLength(pitchTicks);
    pitch5T_.setLength(pitchTicks);
    pitchT_.snap(valueOf(kNote) + valueOf(kFine) / 100.0f);
    pitch2T_.snap(valueOf(kNote2));
    pitch3T_.snap(valueOf(kNote3));
    pitch4T_.snap(valueOf(kNote4));
    pitch5T_.snap(valueOf(kNote5));

    modRoute_.cur = modRoute_.prev = static_cast<int>(valueOf(kModSrc) + 0.5f);
    modRoute_.fade.snap(1.0f);
    carRoute_.cur = carRoute_.prev = static_cast<int>(valueOf(kCarSrc) + 0.5f);
    carRoute_.fade.snap(1.0f);

    // Force every coefficient to be rebuilt.
    lastShift_ = lastSpread_ = lastSharp_ = lastTol_ = 1e9f;
    lastAttack_ = lastRelease_ = lastSibHz_ = lastCut_ = lastRes_ = lastTone_ = lastPitch_ = 1e9f;
    lastPitch2_ = lastPitch3_ = lastPitch4_ = lastPitch5_ = 1e9f;
    lastGate_ = 1e9f;
    futureBankDirty_ = true;

    clearAudioState();
    tickCountdown_ = 0;
    controlTick();
    tickCountdown_ = kControlFrames;
}

void Vocoder::onParamChanged(uint32_t index, double value)
{
    switch (param(index).id)
    {
    case kModSrc: setRoute(modRoute_, static_cast<int>(value + 0.5)); break;
    case kCarSrc: setRoute(carRoute_, static_cast<int>(value + 0.5)); break;
    case kShift: shiftT_.setTarget(static_cast<float>(value)); break;
    case kSpread: spreadT_.setTarget(static_cast<float>(value)); break;
    case kSharp: sharpT_.setTarget(static_cast<float>(value)); break;
    case kMix: mixS_.setTarget(static_cast<float>(value)); break;
    case kAttack: attackT_.setTarget(static_cast<float>(value)); break;
    case kRelease: releaseT_.setTarget(static_cast<float>(value)); break;
    case kHold: hold_ = value >= 0.5; break;
    case kSibilance: sibS_.setTarget(static_cast<float>(value)); break;
    case kSibFreq: sibHzT_.setTarget(static_cast<float>(value)); break;
    case kWave: wave_ = static_cast<int>(value + 0.5); break;
    case kNote:
        pitchT_.setTarget(static_cast<float>(value) + valueOf(kFine) / 100.0f);
        break;
    case kFine:
        pitchT_.setTarget(valueOf(kNote) + static_cast<float>(value) / 100.0f);
        break;
    case kNote2: pitch2T_.setTarget(static_cast<float>(value)); break;
    case kNote3: pitch3T_.setTarget(static_cast<float>(value)); break;
    case kNote4: pitch4T_.setTarget(static_cast<float>(value)); break;
    case kNote5: pitch5T_.setTarget(static_cast<float>(value)); break;
    case kCutoff: cutoffT_.setTarget(static_cast<float>(value)); break;
    case kResonance: resoT_.setTarget(static_cast<float>(value)); break;
    case kGlide:
    {
        const float glide = static_cast<float>(units::glideSeconds(value));
        {
            const uint32_t ticks = std::max<uint32_t>(1, static_cast<uint32_t>(glide * sampleRate_ / kControlFrames + 0.5));
            pitchT_.setLength(ticks);
            pitch2T_.setLength(ticks);
            pitch3T_.setLength(ticks);
            pitch4T_.setLength(ticks);
            pitch5T_.setLength(ticks);
        }
        break;
    }
    case kLevel: vlevelS_.setTarget(units::gain(value)); break;
    case kDrive: driveS_.setTarget(static_cast<float>(value)); break;
    case kTone: toneT_.setTarget(static_cast<float>(value)); break;
    case kGain: gainS_.setTarget(units::gain(value)); break;
    case kTolerance: tolT_.setTarget(static_cast<float>(value)); break;
    case kHissMode: hissMode_ = static_cast<int>(value + 0.5); break;
    case kBalance: balS_.setTarget(static_cast<float>(value)); break;
    case kGate: gateT_.setTarget(static_cast<float>(value)); break;
    case kMode:
        engineMode_ = static_cast<int>(value + 0.5);
        futureBankDirty_ = true;
        break;
    case kRoboStyle:
        roboStyle_ = static_cast<int>(value + 0.5);
        // Style switch: restart the comb/excitation so the other engine starts clean (no click
        // beyond the existing output ramps; the history buffer is zeroed like a power-on).
        roboPhase_ = 0.0f;
        roboCombLp_ = 0.0f;
        roboExc_ = 0.0f;
        for (float& h : roboHist_)
            h = 0.0f;
        break;
    default: break;
    }
}

void Vocoder::setRoute(Route& r, int source)
{
    if (source == r.cur)
        return;
    r.prev = r.cur;
    r.cur = source;
    r.fade.snap(0.0f);
    r.fade.setTarget(1.0f);
}

// ---- Control rate (every 16 frames) ----------------------------------------------------------------------------

void Vocoder::updateBankCoefficients(float shift, float spread, float sharp, float tolerance)
{
    const float fs = static_cast<float>(sampleRate_);
    // Crossover edges of the Moog 16-channel vocoder: a 50..159 Hz low channel, then fifteen bands of four
    // semitones from 159 Hz to 5080 Hz. kBaseLog[k] is log2(edge[k] / 159).
    static const float kBaseLog[17] = {0.0f,     0.0f,     0.33097f, 0.66440f, 0.99546f, 1.33097f,
                                       1.66440f, 1.99773f, 2.33097f, 2.66440f, 2.99773f, 3.33097f,
                                       3.66440f, 3.99773f, 4.33097f, 4.66440f, 4.99773f};
    // Spread stretches the 159..5080 Hz spacing about 159 Hz: 50 % is the exact Moog spacing (w = 1), 0 % is
    // 0.8x (2.5 kHz top) and 100 % is 1.2x (10.1 kHz top). Band 0 stays 50..159 Hz.
    const float w = 0.8f + 0.4f * spread;
    float edge[17];
    edge[0] = 50.0f;
    for (uint32_t k = 1; k < 17; ++k)
        edge[k] = 159.0f * std::exp2(kBaseLog[k] * w);

    // Sharp scales the high stage Q about the Moog channel widths: at 50 % Q is 7.8, giving the Moog 1/3-octave
    // bands; 0 % is half as selective and 100 % twice as selective. Band 0 stays the Moog low-pass.
    const float sharpScale = std::exp2(2.0f * (sharp - 0.5f));
    const float maxF = 0.42f * fs;
    const float shiftOct = shift / 12.0f;
    const float scatterOct = tolerance * 1.8f / 12.0f;       // +-1.8 semitones at Tolerance 1
    const float scatterGain = tolerance * 1.5f * 0.1660964f; // +-1.5 dB at Tolerance 1
    const float rootD = std::sqrt(kMoogDetune);
    const float invRootD = 1.0f / rootD;

    // Band 0: 2-pole Butterworth low-pass at 159 Hz (the Moog 50..159 Hz channel, with the 45 Hz system
    // high-pass below it). Its second vector stage is parked at maxF as a unity pass-through, so the whole
    // 16-lane bank keeps one code path; a high-cutoff 2-pole section is flat and nearly phase-free at 159 Hz.
    {
        const float fA = std::min(std::max(kLpfHz * std::exp2(kScatterPitchA[0] * scatterOct), 20.0f), maxF);
        const float gA = std::tan(kPi * fA / fs);
        bands_.anA1[0] = 1.0f / (1.0f + gA * (gA + kLpfK));
        bands_.anA2[0] = gA * bands_.anA1[0];
        bands_.anA3[0] = gA * bands_.anA2[0];
        const float gTop = std::tan(kPi * maxF / fs);
        bands_.anB1[0] = 1.0f / (1.0f + gTop * (gTop + kLpfK));
        bands_.anB2[0] = gTop * bands_.anB1[0];
        bands_.anB3[0] = gTop * bands_.anB2[0];
        const float fS = std::min(std::max(kLpfHz * std::exp2(shiftOct + kScatterPitchS[0] * scatterOct), 20.0f),
                                  maxF);
        const float gS = std::tan(kPi * fS / fs);
        bands_.syA1[0] = 1.0f / (1.0f + gS * (gS + kLpfK));
        bands_.syA2[0] = gS * bands_.syA1[0];
        bands_.syA3[0] = gS * bands_.syA2[0];
        bands_.syB1[0] = bands_.anB1[0];
        bands_.syB2[0] = bands_.anB2[0];
        bands_.syB3[0] = bands_.anB3[0];
        bands_.gain[0] = kMakeup * kBand0Trim * std::exp2(kScatterGain[0] * scatterGain);
    }

    for (uint32_t i = 1; i < kBands; ++i)
    {
        const float lo = edge[i], hi = edge[i + 1];
        const float fc = std::sqrt(lo * hi);
        const float baseOct = std::log2(fc / 159.0f);
        // Stage Q and stagger. With stage Q = 7.8 and detune d = 1.180814 the pair's -3 dB points sit on the
        // 1/3-octave band edges. The cascade's peak gain (raw stage output peak Q each) is Q^2 / (1 + (Q*x)^2),
        // x = sqrt(d) - 1/sqrt(d); scale each stage by its inverse square root for unit peak gain.
        const float qs = kMoogStageQ * sharpScale;
        const float k = 1.0f / qs;
        const float qx = qs * (rootD - invRootD);
        const float rawPeak = (qs * qs) / (1.0f + qx * qx);
        const float kv = 1.0f / std::sqrt(rawPeak);
        // The filters run unnormalised (raw peak gain ~rawPeak); the follower and synthesis gain absorb
        // kv^4 so the whole bank output has unit peak gain per band without any per-sample scaling multiplies.
        const float kv2 = kv * kv;
        const float kv4 = kv2 * kv2;
        // Analyzer: two stagger-tuned 2-pole band-passes around the scattered band centre.
        const float fcA = fc * std::exp2(kScatterPitchA[i] * scatterOct);
        const float fA1 = std::min(std::max(fcA * invRootD, 20.0f), maxF);
        const float fA2 = std::min(std::max(fcA * rootD, 20.0f), maxF);
        const float gA1 = std::tan(kPi * fA1 / fs);
        bands_.anA1[i] = 1.0f / (1.0f + gA1 * (gA1 + k));
        bands_.anA2[i] = gA1 * bands_.anA1[i];
        bands_.anA3[i] = gA1 * bands_.anA2[i];
        const float gA2 = std::tan(kPi * fA2 / fs);
        bands_.anB1[i] = 1.0f / (1.0f + gA2 * (gA2 + k));
        bands_.anB2[i] = gA2 * bands_.anB1[i];
        bands_.anB3[i] = gA2 * bands_.anB2[i];
        // Synthesizer: exactly corresponding filters, shifted by Shift (plus its own scatter).
        const float fcS = fc * std::exp2(shiftOct + kScatterPitchS[i] * scatterOct);
        const float fS1 = std::min(std::max(fcS * invRootD, 20.0f), maxF);
        const float fS2 = std::min(std::max(fcS * rootD, 20.0f), maxF);
        const float gS1 = std::tan(kPi * fS1 / fs);
        bands_.syA1[i] = 1.0f / (1.0f + gS1 * (gS1 + k));
        bands_.syA2[i] = gS1 * bands_.syA1[i];
        bands_.syA3[i] = gS1 * bands_.syA2[i];
        const float gS2 = std::tan(kPi * fS2 / fs);
        bands_.syB1[i] = 1.0f / (1.0f + gS2 * (gS2 + k));
        bands_.syB2[i] = gS2 * bands_.syB1[i];
        bands_.syB3[i] = gS2 * bands_.syB2[i];
        // Alternate the polarity of neighbouring synthesis bands: the band-passes are 180 degrees apart at a
        // shared crossover, so flipping every other one puts them in phase and removes the comb notch.
        const float polarity = (i & 1u) ? -1.0f : 1.0f;
        const float tilt = std::exp2(kBankTilt * baseOct);
        bands_.gain[i] = polarity * kMakeup * tilt * kRetroTrim[i] * std::exp2(kScatterGain[i] * scatterGain) * kv4;
    }
}
void Vocoder::updateVoiceTuning(float cutoff, float resonance)
{
    const float fs = 2.0f * static_cast<float>(sampleRate_); // the voice runs oversampled 2x
    const float c = std::min(std::max(cutoff, 20.0f), 0.45f * fs);
    // Four-pole Moog-style ladder low-pass: four one-pole TPT low-passes, the last feeding back with k up to 3.2
    // (below the self-oscillation point at 4). x1 is solved exactly from the states, so it stays stable at any
    // cutoff; the input gain trims the ladder's bass loss as resonance rises.
    const float g = std::tan(kPi * c / fs);
    voiceG_ = g / (1.0f + g);
    voiceK_ = std::min(std::max(resonance, 0.0f), 1.0f) * 3.2f;
    voiceA4_ = voiceG_ * voiceG_ * voiceG_ * voiceG_;
    voiceDenom_ = 1.0f / (1.0f + voiceK_ * voiceA4_);
    voiceInGain_ = 1.0f + 0.75f * voiceK_;
}

// Chord voices 2..5 at control rate (see the declaration in vocoder.h for why this is separate).
void Vocoder::updateChordNotes(float pitch)
{
    const float pitch2 = pitch2T_.next();
    const float pitch3 = pitch3T_.next();
    const float pitch4 = pitch4T_.next();
    const float pitch5 = pitch5T_.next();
    {
        const float gateV = gateT_.next();
        if (gateV != lastGate_)
        {
            lastGate_ = gateV;
            futureBankDirty_ = true;
        }
    }
    // Fast path (the default patch): every chord voice off and settled, so there is nothing to update.
    if (pitch2 <= 0.5f && pitch3 <= 0.5f && pitch4 <= 0.5f && pitch5 <= 0.5f && voiceCount_ == 1 &&
        pitch2T_.settled() && pitch3T_.settled() && pitch4T_.settled() && pitch5T_.settled())
        return;
// Chord voices 2..5: the stored value is the MIDI note itself (0 = Off). A voice sounds only when it is on
// and its gliding note differs from the base note; its increment is recomputed only while its ramp moves
// (exp2 at control rate). Unrolled per voice: this runs once per 16-frame tick, but a table/pointer loop
// here was enough to disturb controlTick's register allocation measurably.
{
    auto chordVoice = [&](uint32_t v, float np, float& last) {
        const float note = np;
        uint32_t on = 0;
        if (np > 0.5f && std::fabs(note - pitch) > 0.01f)
            on = 1;
        voiceOn_[v] = on;
        if (np != last)
        {
            last = np;
            if (on != 0)
            {
                const float f = 440.0f * std::exp2((note - 69.0f) / 12.0f);
                voiceInc_[v] = std::min(std::max(f / static_cast<float>(sampleRate_), 1.0e-5f), 0.45f);
            }
        }
    };
    chordVoice(1, pitch2, lastPitch2_);
    chordVoice(2, pitch3, lastPitch3_);
    chordVoice(3, pitch4, lastPitch4_);
    chordVoice(4, pitch5, lastPitch5_);
    voiceOn_[0] = 1;
    voiceCount_ = 1u + voiceOn_[1] + voiceOn_[2] + voiceOn_[3] + voiceOn_[4];
}
}

void Vocoder::controlTick()
{
    // Hiss/Buzz discriminator gate every fourth control tick (about 1.45 ms at 44.1 kHz).
    if (++hissTick_ >= 4)
    {
        hissTick_ = 0;
        updateHissGate();
    }
    // Analog drift LFOs: rotate their quadrature oscillators once per tick and keep the pitch offset ready.
    {
        const float n1c = drift1C_ * drift1DC_ - drift1S_ * drift1DS_;
        const float n1s = drift1S_ * drift1DC_ + drift1C_ * drift1DS_;
        drift1C_ = n1c;
        drift1S_ = n1s;
        const float n2c = drift2C_ * drift2DC_ - drift2S_ * drift2DS_;
        const float n2s = drift2S_ * drift2DC_ + drift2C_ * drift2DS_;
        drift2C_ = n2c;
        drift2S_ = n2s;
        driftPitch_ = 1.0f + 0.0031f * n1s + 0.0009f * n2s;
    }
    const float shift = shiftT_.next();
    const float spread = spreadT_.next();
    const float sharp = sharpT_.next();
    const float tol = tolT_.next();
    const float attack = attackT_.next();
    const float release = releaseT_.next();
    const float sibHzV = sibHzT_.next();
    const float cutV = cutoffT_.next();
    const float resV = resoT_.next();
    const float toneV = toneT_.next();
    const float pitch = pitchT_.next();
    // Wet output-stage saturation coefficients at control rate (Drive 0 keeps the x1.35 always-on floor).
    {
        const float d = driveS_.next();
        outSatPre_ = 1.15f + 3.0f * d;
        outSatInv_ = 1.0f / outSatPre_;
    }

    if (shift != lastShift_ || spread != lastSpread_ || sharp != lastSharp_ || tol != lastTol_)
    {
        lastShift_ = shift;
        lastSpread_ = spread;
        lastSharp_ = sharp;
        lastTol_ = tol;
        updateBankCoefficients(shift, spread, sharp, tol);
        futureBankDirty_ = true; // Future edges/Q follow Shift/Spread/Sharp too (rebuilt lazily)
    }
    if (attack != lastAttack_ || release != lastRelease_)
    {
        lastAttack_ = attack;
        lastRelease_ = release;
        attCoef_ = 1.0f - static_cast<float>(std::exp(-1.0 / (units::attackSeconds(attack) * sampleRate_)));
        relCoef_ = 1.0f - static_cast<float>(std::exp(-1.0 / (units::releaseSeconds(release) * sampleRate_)));

    }
    if (sibHzV != lastSibHz_)
    {
        lastSibHz_ = sibHzV;
        const float fs = static_cast<float>(sampleRate_);
        const float f = std::min(static_cast<float>(units::sibilanceHz(sibHzV)), 0.45f * fs);
        const float g = std::tan(kPi * f / fs);
        // 4th-order Butterworth high-pass: two 2-pole sections with Q 0.5412 and 1.3066 (-3 dB on the split,
        // 24 dB/oct above it), the Moog DIRECT channel's crossover.
        const float k1 = 1.8477591f, k2 = 0.7653669f;
        sib1K_ = k1;
        sib2K_ = k2;
        sib1A1_ = 1.0f / (1.0f + g * (g + k1));
        sib1A2_ = g * sib1A1_;
        sib1A3_ = g * sib1A2_;
        sib2A1_ = 1.0f / (1.0f + g * (g + k2));
        sib2A2_ = g * sib2A1_;
        sib2A3_ = g * sib2A2_;
    }
    if (cutV != lastCut_ || resV != lastRes_)
    {
        lastCut_ = cutV;
        lastRes_ = resV;
        updateVoiceTuning(static_cast<float>(units::hz(cutV)), resV);
    }
    if (toneV != lastTone_)
    {
        lastTone_ = toneV;
        const float db = (toneV - 0.5f) * 12.0f;
        toneLowGain_ = std::exp2(db * 0.1660964f);
        toneHighGain_ = 1.0f / toneLowGain_;
    }
    if (pitch != lastPitch_)
    {
        lastPitch_ = pitch;
        const float f = 440.0f * std::exp2((pitch - 69.0f) / 12.0f);
        voiceInc_[0] = std::min(std::max(f / static_cast<float>(sampleRate_), 1.0e-5f), 0.45f);
    }
    if (engineMode_ != 0 || voiceCount_ > 1 || pitch2T_.value() > 0.5f || pitch3T_.value() > 0.5f ||
        pitch4T_.value() > 0.5f || pitch5T_.value() > 0.5f || !pitch2T_.settled() || !pitch3T_.settled() ||
        !pitch4T_.settled() || !pitch5T_.settled())
        updateChordNotes(pitch);
    float m = 0.0f;
    for (uint32_t i = 0; i < kBands; ++i)
        m = std::max(m, bands_.sm2[i]);
    bands_.envMax = m;
}

// ---- The band bank: one control segment of up to 16 frames -----------------------------------------------------
//
// Each band is a topology-preserving state-variable filter (band-pass output). On ARM the 16 bands run four lanes
// at a time: the analysis filters and their envelope followers fill a 16 x 16 gain scratch, then the synthesis
// filters read it. Coefficients and states stay in registers for the whole segment.

void Vocoder::processSegment(const float* mod, const float* carrier, float* wet, uint32_t n)
{
#if defined(__ARM_NEON)
    const float32x4_t attv = vdupq_n_f32(attCoef_);
    const float32x4_t relv = vdupq_n_f32(relCoef_);
    const float32x4_t smv = vdupq_n_f32(smCoef_);
    const float32x4_t sm2v = vdupq_n_f32(sm2Coef_);
    const uint32x4_t zeroMask = vdupq_n_u32(0u);
    const uint32x4_t lpfMask = vld1q_u32(kLpfMask);
    const bool hold = hold_;

    // Two loop bodies: group 0's lane 0 is the band-0 low-pass (output v2 selected with a lane mask), while
    // groups 1..3 are all band-pass (output v1, one scalar stage gain). Keeping them separate lets the three
    // band-pass-only groups avoid the mask and gain registers and the two selects per sample.
    auto runAnalysisFilter = [&](auto lpfTag, uint32_t b)
    {
        constexpr bool LPF = decltype(lpfTag)::value;
        const float32x4_t a1 = vld1q_f32(&bands_.anA1[b]);
        const float32x4_t a2 = vld1q_f32(&bands_.anA2[b]);
        const float32x4_t a3 = vld1q_f32(&bands_.anA3[b]);
        const float32x4_t b1 = vld1q_f32(&bands_.anB1[b]);
        const float32x4_t b2 = vld1q_f32(&bands_.anB2[b]);
        const float32x4_t b3 = vld1q_f32(&bands_.anB3[b]);
        const uint32x4_t sel = LPF ? lpfMask : zeroMask;
        float32x4_t p1 = vld1q_f32(&bands_.an1S1[b]);
        float32x4_t p2 = vld1q_f32(&bands_.an1S2[b]);
        float32x4_t q1 = vld1q_f32(&bands_.anS1[b]);
        float32x4_t q2 = vld1q_f32(&bands_.anS2[b]);
        for (uint32_t k = 0; k < n; ++k)
        {
            const float32x4_t x = vdupq_n_f32(mod[k]);
            float32x4_t v3 = vsubq_f32(x, p2);
            float32x4_t v1 = vaddq_f32(vmulq_f32(a1, p1), vmulq_f32(a2, v3));
            float32x4_t v2 = vaddq_f32(vaddq_f32(p2, vmulq_f32(a2, p1)), vmulq_f32(a3, v3));
            p1 = vsubq_f32(vaddq_f32(v1, v1), p1);
            p2 = vsubq_f32(vaddq_f32(v2, v2), p2);
            const float32x4_t o1 = LPF ? vbslq_f32(sel, v2, v1) : v1;
            v3 = vsubq_f32(o1, q2);
            v1 = vaddq_f32(vmulq_f32(b1, q1), vmulq_f32(b2, v3));
            v2 = vaddq_f32(vaddq_f32(q2, vmulq_f32(b2, q1)), vmulq_f32(b3, v3));
            q1 = vsubq_f32(vaddq_f32(v1, v1), q1);
            q2 = vsubq_f32(vaddq_f32(v2, v2), q2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1;
            vst1q_f32(&envScratch_[k][b], band);
        }
        vst1q_f32(&bands_.an1S1[b], p1);
        vst1q_f32(&bands_.an1S2[b], p2);
        vst1q_f32(&bands_.anS1[b], q1);
        vst1q_f32(&bands_.anS2[b], q2);
    };

    // Envelope followers run as their own pass per group: the filter loop above then needs no follower state
    // or constants in registers, which removes the register spills the combined loop had.
    auto runFollowers = [&](uint32_t b)
    {
        float32x4_t sm2 = vld1q_f32(&bands_.sm2[b]);
        const float32x4_t gg = vld1q_f32(&bands_.gain[b]);
        if (hold)
        {
            for (uint32_t k = 0; k < n; ++k)
                vst1q_f32(&envScratch_[k][b], vmulq_f32(sm2, gg));
            return;
        }
        float32x4_t env = vld1q_f32(&bands_.env[b]);
        float32x4_t sm = vld1q_f32(&bands_.sm[b]);
        for (uint32_t k = 0; k < n; ++k)
        {
            const float32x4_t r = vabsq_f32(vld1q_f32(&envScratch_[k][b]));
            // env and r are both non-negative, so their IEEE bit patterns order like the floats:
            // an unsigned integer compare gives the one-instruction NEON mask.
            const uint32x4_t gt = vcgtq_u32(vreinterpretq_u32_f32(r), vreinterpretq_u32_f32(env));
            const float32x4_t c = vbslq_f32(gt, attv, relv);
            env = vmlaq_f32(env, c, vsubq_f32(r, env));
            // Fixed 2 ms pole, then a fixed 1 ms pole: trims the rectifier's ripple so the band gain is smooth.
            sm = vmlaq_f32(sm, smv, vsubq_f32(env, sm));
            sm2 = vmlaq_f32(sm2, sm2v, vsubq_f32(sm, sm2));
            vst1q_f32(&envScratch_[k][b], vmulq_f32(sm2, gg));
        }
        vst1q_f32(&bands_.env[b], env);
        vst1q_f32(&bands_.sm[b], sm);
        vst1q_f32(&bands_.sm2[b], sm2);
    };

    auto runSynthesis = [&](auto lpfTag, uint32_t b)
    {
        constexpr bool LPF = decltype(lpfTag)::value;
        const float32x4_t a1 = vld1q_f32(&bands_.syA1[b]);
        const float32x4_t a2 = vld1q_f32(&bands_.syA2[b]);
        const float32x4_t a3 = vld1q_f32(&bands_.syA3[b]);
        const float32x4_t b1 = vld1q_f32(&bands_.syB1[b]);
        const float32x4_t b2 = vld1q_f32(&bands_.syB2[b]);
        const float32x4_t b3 = vld1q_f32(&bands_.syB3[b]);
        const uint32x4_t sel = LPF ? lpfMask : zeroMask;
        float32x4_t p1 = vld1q_f32(&bands_.sy1S1[b]);
        float32x4_t p2 = vld1q_f32(&bands_.sy1S2[b]);
        float32x4_t q1 = vld1q_f32(&bands_.syS1[b]);
        float32x4_t q2 = vld1q_f32(&bands_.syS2[b]);
        for (uint32_t k = 0; k < n; ++k)
        {
            // Bode/Moog synthesis order: the VCA (envelope x band gain) precedes the band-pass filter, so the
            // filter rings naturally after an envelope closes. Gain and polarity are constant per band and
            // commute with the linear filter, so folding them into the VCA gain is equivalent.
            const float32x4_t vca = vld1q_f32(&envScratch_[k][b]);
            const float32x4_t y = vmulq_f32(vdupq_n_f32(carrier[k]), vca);
            float32x4_t v3 = vsubq_f32(y, p2);
            float32x4_t v1 = vaddq_f32(vmulq_f32(a1, p1), vmulq_f32(a2, v3));
            float32x4_t v2 = vaddq_f32(vaddq_f32(p2, vmulq_f32(a2, p1)), vmulq_f32(a3, v3));
            p1 = vsubq_f32(vaddq_f32(v1, v1), p1);
            p2 = vsubq_f32(vaddq_f32(v2, v2), p2);
            const float32x4_t o1 = LPF ? vbslq_f32(sel, v2, v1) : v1;
            v3 = vsubq_f32(o1, q2);
            v1 = vaddq_f32(vmulq_f32(b1, q1), vmulq_f32(b2, v3));
            v2 = vaddq_f32(vaddq_f32(q2, vmulq_f32(b2, q1)), vmulq_f32(b3, v3));
            q1 = vsubq_f32(vaddq_f32(v1, v1), q1);
            q2 = vsubq_f32(vaddq_f32(v2, v2), q2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1;
            // Overwrite this group's scratch with its four band contributions; the 16 contributions are
            // summed once after all four groups (one horizontal reduction per frame instead of four).
            vst1q_f32(&envScratch_[k][b], band);
        }
        vst1q_f32(&bands_.sy1S1[b], p1);
        vst1q_f32(&bands_.sy1S2[b], p2);
        vst1q_f32(&bands_.syS1[b], q1);
        vst1q_f32(&bands_.syS2[b], q2);
    };

    for (uint32_t b = 0; b < kBands; b += 4)
    {
        if (b == 0)
        {
            runAnalysisFilter(std::true_type{}, b);
            runFollowers(b);
            runSynthesis(std::true_type{}, b);
        }
        else
        {
            runAnalysisFilter(std::false_type{}, b);
            runFollowers(b);
            runSynthesis(std::false_type{}, b);
        }
    }
    for (uint32_t k = 0; k < n; ++k)
    {
        const float32x4_t lo = vaddq_f32(vld1q_f32(&envScratch_[k][0]), vld1q_f32(&envScratch_[k][4]));
        const float32x4_t hi = vaddq_f32(vld1q_f32(&envScratch_[k][8]), vld1q_f32(&envScratch_[k][12]));
        const float32x4_t sum4 = vaddq_f32(lo, hi);
        float32x2_t sum2 = vadd_f32(vget_low_f32(sum4), vget_high_f32(sum4));
        sum2 = vpadd_f32(sum2, sum2);
        wet[k] = vget_lane_f32(sum2, 0);
    }

#else
    for (uint32_t k = 0; k < n; ++k)
        wet[k] = 0.0f;
    const bool hold = hold_;
    for (uint32_t i = 0; i < kBands; ++i)
    {
        const float a1 = bands_.anA1[i], a2 = bands_.anA2[i], a3 = bands_.anA3[i];
        const float b1 = bands_.anB1[i], b2 = bands_.anB2[i], b3 = bands_.anB3[i];
        const float sa1 = bands_.syA1[i], sa2 = bands_.syA2[i], sa3 = bands_.syA3[i];
        const float sb1 = bands_.syB1[i], sb2 = bands_.syB2[i], sb3 = bands_.syB3[i];
        float p1 = bands_.an1S1[i], p2 = bands_.an1S2[i], q1 = bands_.anS1[i], q2 = bands_.anS2[i];
        float t1 = bands_.sy1S1[i], t2 = bands_.sy1S2[i], u1 = bands_.syS1[i], u2 = bands_.syS2[i];
        float env = bands_.env[i], sm = bands_.sm[i], sm2 = bands_.sm2[i];
        const float g = bands_.gain[i];
        const bool lpf = (i == 0);
        for (uint32_t k = 0; k < n; ++k)
        {
            const float x = mod[k];
            float v3 = x - p2;
            float v1 = a1 * p1 + a2 * v3;
            float v2 = p2 + a2 * p1 + a3 * v3;
            p1 = 2.0f * v1 - p1;
            p2 = 2.0f * v2 - p2;
            const float o1 = lpf ? v2 : v1;
            v3 = o1 - q2;
            const float w1 = b1 * q1 + b2 * v3;
            const float w2 = q2 + b2 * q1 + b3 * v3;
            q1 = 2.0f * w1 - q1;
            q2 = 2.0f * w2 - q2;
            if (! hold)
            {
                const float band = lpf ? w2 : w1;
                const float r = band < 0.0f ? -band : band;
                const float c = r > env ? attCoef_ : relCoef_;
                env += c * (r - env);
                sm += smCoef_ * (env - sm);
                sm2 += sm2Coef_ * (sm - sm2);
            }
            // VCA (envelope x band gain) before the band-pass filter, as in the Bode/Moog synthesizer.
            const float y = carrier[k] * (sm2 * g);
            v3 = y - t2;
            const float c1 = sa1 * t1 + sa2 * v3;
            const float c2 = t2 + sa2 * t1 + sa3 * v3;
            t1 = 2.0f * c1 - t1;
            t2 = 2.0f * c2 - t2;
            const float s1o = lpf ? c2 : c1;
            v3 = s1o - u2;
            const float d1 = sb1 * u1 + sb2 * v3;
            const float d2 = u2 + sb2 * u1 + sb3 * v3;
            u1 = 2.0f * d1 - u1;
            u2 = 2.0f * d2 - u2;
            const float syo = lpf ? d2 : d1;
            wet[k] += syo;
        }
        bands_.an1S1[i] = p1;
        bands_.an1S2[i] = p2;
        bands_.anS1[i] = q1;
        bands_.anS2[i] = q2;
        bands_.sy1S1[i] = t1;
        bands_.sy1S2[i] = t2;
        bands_.syS1[i] = u1;
        bands_.syS2[i] = u2;
        bands_.env[i] = env;
        bands_.sm[i] = sm;
        bands_.sm2[i] = sm2;
    }
#endif
}
// ---- One span between events ------------------------------------------------------------------------------------

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void Vocoder::updateHissGate()
{
    if (hissMode_ == 0)
    {
        hissGate_ = 0.0f;
        return;
    }
    // The analyzer's upper bands (11..15, 1.8..5.08 kHz) against all sixteen, plus a control-rate envelope of
    // the DIRECT channel's own 5.08..15 kHz output (so content above 5.08 kHz, which the bank only sees through
    // its top-band skirts, also opens the gate): a voiced vowel carries most of its envelope in the low and mid
    // bands, an unvoiced sibilant or breath in the upper bands.
    sibEnvCtrl_ += 0.35f * (std::fabs(sibLpT_) - sibEnvCtrl_);
    float total = 0.0f;
    for (uint32_t i = 0; i < kBands; ++i)
        total += bands_.sm2[i];
    const float high = bands_.sm2[11] + bands_.sm2[12] + bands_.sm2[13] + bands_.sm2[14] + bands_.sm2[15] + sibEnvCtrl_;
    total += sibEnvCtrl_;
    const float ratio = high / (total + 1e-9f);
    float target = (ratio - 0.30f) * (1.0f / 0.15f);
    target = std::min(std::max(target, 0.0f), 1.0f);
    target = target * target * (3.0f - 2.0f * target);
    const float c = target > hissGate_ ? hissAttCoef_ : hissRelCoef_;
    hissGate_ += c * (target - hissGate_);
    // Close the last -40 dB of the release promptly: it is inaudible, and keeping the gate exactly at zero
    // lets the noise loop be skipped (and the idle path sleep) once a sibilant has passed.
    if (target <= 0.0f && hissGate_ < 0.01f)
        hissGate_ = 0.0f;
    if (hissGate_ < 1e-5f)
        hissGate_ = 0.0f;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void Vocoder::addHissNoise(float* carBuf, uint32_t n)
{
    const float gate = hissGate_;
    const float open = 1.0f - gate;
    for (uint32_t k = 0; k < n; ++k)
    {
        noiseState_ ^= noiseState_ << 13;
        noiseState_ ^= noiseState_ >> 17;
        noiseState_ ^= noiseState_ << 5;
        const float white = static_cast<float>(static_cast<int32_t>(noiseState_)) * (1.0f / 2147483648.0f);
        pinkB0_ = 0.99765f * pinkB0_ + 0.0990460f * white;
        pinkB1_ = 0.96300f * pinkB1_ + 0.2965164f * white;
        pinkB2_ = 0.57000f * pinkB2_ + 1.0526913f * white;
        const float pink = (pinkB0_ + pinkB1_ + pinkB2_ + 0.1848f * white) * 0.35f;
        carBuf[k] = carBuf[k] * open + pink * gate * hissGainBuf_[k];
    }
}

void Vocoder::renderSpan(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                         const float* auxR, float* outL, float* outR)
{
    uint32_t pos = from;
    while (pos < to)
    {
        if (tickCountdown_ == 0)
        {
            controlTick();
            tickCountdown_ = kControlFrames;
        }
        const uint32_t n = std::min<uint32_t>(to - pos, tickCountdown_);

        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            const float l = inL[i], r = inR[i];
            const float al = auxL ? auxL[i] : 0.0f;
            const float ar = auxR ? auxR[i] : 0.0f;

            // Modulator source
            float mod;
            if (modRoute_.fade.settled())
                mod = pickMod(modRoute_.cur, l, r, al, ar);
            else
            {
                const float f = modRoute_.fade.next();
                const float cv = pickMod(modRoute_.cur, l, r, al, ar);
                const float pv = pickMod(modRoute_.prev, l, r, al, ar);
                mod = pv + f * (cv - pv);
            }
            // 45 Hz rumble high-pass on the modulator (keeps mic-pre rumble out of the 50..159 Hz low band).
            {
                const float m3 = mod - modHpS2_;
                const float m1 = hpA1_ * modHpS1_ + hpA2_ * m3;
                const float m2 = modHpS2_ + hpA2_ * modHpS1_ + hpA3_ * m3;
                modHpS1_ = 2.0f * m1 - modHpS1_;
                modHpS2_ = 2.0f * m2 - modHpS2_;
                mod = mod - hpK_ * m1 - m2;
            }

            // Carrier source; the built-in voice runs whenever it is the carrier or part of a crossfade.
            const bool fading = ! carRoute_.fade.settled();
            const bool needVoice = carRoute_.cur == 0 || (fading && carRoute_.prev == 0);
            float voice = 0.0f;
            if (needVoice)
            {
                const float inc = voiceInc_[0] * driftPitch_;
                const float halfInc = 0.5f * inc;
                float subOut[2];
                for (int sub = 0; sub < 2; ++sub)
                {
                    phase_[0] += halfInc;
                    if (phase_[0] >= 1.0f)
                        phase_[0] -= 1.0f;
                    const float osc = oscSample(wave_, phase_[0], halfInc);
                    const float raw = voiceLadder(osc);
                    const float s1 = sh1B0_ * raw + sh1B1_ * sh1X1_ - sh1A1_ * sh1Y1_;
                    sh1X1_ = raw;
                    sh1Y1_ = s1;
                    const float s2 = sh2B0_ * s1 + sh2B1_ * sh2X1_ - sh2A1_ * sh2Y1_;
                    sh2X1_ = s1;
                    sh2Y1_ = s2;
                    subOut[sub] = s2;
                }
#if defined(__ARM_NEON)
                    vst1q_f32(&decZ_[12], vld1q_f32(&decZ_[10]));
                    vst1q_f32(&decZ_[8], vld1q_f32(&decZ_[6]));
                    vst1q_f32(&decZ_[4], vld1q_f32(&decZ_[2]));
                    decZ_[3] = decZ_[1];
                    decZ_[2] = decZ_[0];
                    decZ_[0] = subOut[1];
                    decZ_[1] = subOut[0];
                    float32x4_t a = vmulq_f32(vld1q_f32(&decTaps_[0]), vld1q_f32(&decZ_[0]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[4]), vld1q_f32(&decZ_[4]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[8]), vld1q_f32(&decZ_[8]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[12]), vld1q_f32(&decZ_[12]));
                    float32x2_t p2 = vadd_f32(vget_low_f32(a), vget_high_f32(a));
                    p2 = vpadd_f32(p2, p2);
                    const float acc = vget_lane_f32(p2, 0);
                #else
                    for (uint32_t j = kDecTaps - 1; j >= 2; --j)
                        decZ_[j] = decZ_[j - 2];
                    decZ_[0] = subOut[1];
                    decZ_[1] = subOut[0];
                    float acc = 0.0f;
                    for (uint32_t j = 0; j < kDecTaps; ++j)
                        acc += decTaps_[j] * decZ_[j];
                #endif
                    
                voice = acc * vlevelS_.fast();
            }
            float car;
            if (! fading)
                car = carRoute_.cur == 0 ? voice : pickCarInput(carRoute_.cur, l, r, al, ar);
            else
            {
                const float f = carRoute_.fade.next();
                const float cv = carRoute_.cur == 0 ? voice : pickCarInput(carRoute_.cur, l, r, al, ar);
                const float pv = carRoute_.prev == 0 ? voice : pickCarInput(carRoute_.prev, l, r, al, ar);
                car = pv + f * (cv - pv);
            }
            modBuf_[k] = mod;
            // Moog Hiss/Buzz Balance: in Hiss+Buzz mode it sets the relative gain of the external carrier
            // ("buzz", 1 - 0.65 b) and of the internal pink-noise carrier plus DIRECT highs ("hiss", 1 + b)
            // entering the synthesis VCAs, rather than merely tilting the finished output.
            const float bal = balS_.fast();
            const bool mixMode = hissMode_ == 1;
            const bool hissOnly = hissMode_ == 2;
            const float buzzGain = mixMode ? 1.0f - 0.65f * bal : 1.0f;
            const float hissGain = mixMode ? 1.0f + bal : 1.0f;
            hissGainBuf_[k] = hissGain;
            // Hiss mode suppresses all buzz: the external carrier is zeroed, leaving only the gated pink-noise
            // carrier's synthesized hiss through the bands plus the gated DIRECT highs.
            if (hissOnly)
                car = 0.0f;
            else
                car *= buzzGain;

            // The Moog vocoder's DIRECT high channel: the program above the split (default 5.08 kHz) added to the
            // output, two cascaded Butterworth high-passes (24 dB/oct) so only the sibilant region gets through.
            float h3 = mod - sib1S2_;
            const float h1 = sib1A1_ * sib1S1_ + sib1A2_ * h3;
            const float h2 = sib1S2_ + sib1A2_ * sib1S1_ + sib1A3_ * h3;
            sib1S1_ = 2.0f * h1 - sib1S1_;
            sib1S2_ = 2.0f * h2 - sib1S2_;
            const float hp1 = mod - sib1K_ * h1 - h2;
            h3 = hp1 - sib2S2_;
            const float g1 = sib2A1_ * sib2S1_ + sib2A2_ * h3;
            const float g2 = sib2S2_ + sib2A2_ * sib2S1_ + sib2A3_ * h3;
            sib2S1_ = 2.0f * g1 - sib2S1_;
            sib2S2_ = 2.0f * g2 - sib2S2_;
            const float hp2 = hp1 - sib2K_ * g1 - g2;
            sibLpT_ += sibLpCoef_ * (hp2 - sibLpT_); // 15 kHz roof: Moog's 5080..15000 Hz DIRECT channel
            // The Bode 7702 manual gates the 5080..15000 Hz bypass in the presence of unvoiced "s" sounds in its
            // switched position; here the DIRECT channel follows the same Hiss/Buzz discriminator gate in Hiss
            // and Hiss+Buzz modes, so voiced vowels do not leak high-frequency modulator hiss.
            sibBuf_[k] = sibLpT_ * sibS_.fast() * hissGate_ * hissGain;

            carBuf_[k] = car;
        }

        // Hiss/Buzz gate: in Hiss+Buzz mode, unvoiced sounds replace the carrier input of the synthesis VCAs
        // with the Bode 7702's internal pink noise. The noise loop lives in its own function so its code does
        // not disturb the register allocation of renderSpan's main loop; when the gate is closed it is one
        // branch per segment.
        if (hissMode_ != 0 && hissGate_ > 0.0f)
            addHissNoise(carBuf_, n);
        else
            pinkB0_ = pinkB1_ = pinkB2_ = 0.0f;

        processSegment(modBuf_, carBuf_, wetBuf_, n);

        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            // HISS/BUZZ mode: Buzz keeps the 16 vocoded bands, Hiss adds the DIRECT high channel, Hiss alone
            // sends only the channel. Balance was already applied to the carrier/noise/direct inputs above.
            float wet;
            if (hissMode_ == 0)
                wet = wetBuf_[k];
            else
                wet = wetBuf_[k] + sibBuf_[k]; // Hiss+Buzz, and Hiss: synthesized noise bands + DIRECT highs
            // 45 Hz rumble high-pass on the wet path (Moog's 50 Hz bottom).
            {
                const float w3 = wet - wetHpS2_;
                const float w1 = hpA1_ * wetHpS1_ + hpA2_ * w3;
                const float w2 = wetHpS2_ + hpA2_ * wetHpS1_ + hpA3_ * w3;
                wetHpS1_ = 2.0f * w1 - wetHpS1_;
                wetHpS2_ = 2.0f * w2 - wetHpS2_;
                wet = wet - hpK_ * w1 - w2;
            }
            {
                // Rational tanh for the wet stage, unity small-signal gain: z*(27+z^2)/(27+9z^2).
                // The always-on floor pre-gain is 1.15, so normal peaks stay in the gently rounding region.
                const float z = wet * outSatPre_;
                const float z2 = z * z;
                wet = z * (27.0f + z2) / (27.0f + 9.0f * z2) * outSatInv_;
            }
            toneLp_ += toneFcCoef_ * (wet - toneLp_);
            wet = toneLowGain_ * toneLp_ + toneHighGain_ * (wet - toneLp_);
            wet *= gainS_.fast();
            const float dryL = inL[i], dryR = inR[i]; // read before writing: the buffers may be shared
            const float mix = mixS_.fast();
            const float yL = dryL + mix * (wet - dryL);
            const float yR = dryR + mix * (wet - dryR);
            if (outR)
            {
                outL[i] = yL;
                outR[i] = yR;
            }
            else
                outL[i] = 0.5f * (yL + yR);
        }
        tickCountdown_ -= n;
        pos += n;
    }
}

void Vocoder::publishLevels()
{
    bool changed = false;
    for (uint32_t i = 0; i < kBands; ++i)
    {
        float d = __builtin_sqrtf(bands_.sm2[i] * 0.62f);
        if (! (d >= 0.0f))
            d = 0.0f;
        if (d > 1.0f)
            d = 1.0f;
        const uint8_t lv = static_cast<uint8_t>(d * 255.0f + 0.5f);
        if (lv != shownLevels_[i])
        {
            shownLevels_[i] = lv;
            levels_[i].store(lv, std::memory_order_relaxed);
            changed = true;
        }
    }
    if (changed && screenOpen_.load(std::memory_order_relaxed))
        screenChanged();
}

// ---- Process ---------------------------------------------------------------------------------------------------

void Vocoder::renderSpanPoly(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                         const float* auxR, float* outL, float* outR)
{
    uint32_t pos = from;
    while (pos < to)
    {
        if (tickCountdown_ == 0)
        {
            controlTick();
            tickCountdown_ = kControlFrames;
        }
        const uint32_t n = std::min<uint32_t>(to - pos, tickCountdown_);

        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            const float l = inL[i], r = inR[i];
            const float al = auxL ? auxL[i] : 0.0f;
            const float ar = auxR ? auxR[i] : 0.0f;

            // Modulator source
            float mod;
            if (modRoute_.fade.settled())
                mod = pickMod(modRoute_.cur, l, r, al, ar);
            else
            {
                const float f = modRoute_.fade.next();
                const float cv = pickMod(modRoute_.cur, l, r, al, ar);
                const float pv = pickMod(modRoute_.prev, l, r, al, ar);
                mod = pv + f * (cv - pv);
            }
            // 45 Hz rumble high-pass on the modulator (keeps mic-pre rumble out of the 50..159 Hz low band).
            {
                const float m3 = mod - modHpS2_;
                const float m1 = hpA1_ * modHpS1_ + hpA2_ * m3;
                const float m2 = modHpS2_ + hpA2_ * modHpS1_ + hpA3_ * m3;
                modHpS1_ = 2.0f * m1 - modHpS1_;
                modHpS2_ = 2.0f * m2 - modHpS2_;
                mod = mod - hpK_ * m1 - m2;
            }

            // Carrier source; the built-in voice runs whenever it is the carrier or part of a crossfade.
            const bool fading = ! carRoute_.fade.settled();
            const bool needVoice = carRoute_.cur == 0 || (fading && carRoute_.prev == 0);
            float voice = 0.0f;
            if (needVoice)
            {
                // Polyphonic carrier: up to five oscillators summed into ONE shared ladder, then shelves +
                // decimator. Off/doubled voices are skipped. Normalised by the sounding count.
                const uint32_t nOn = voiceCount_;
                const float invN = nOn > 0 ? 1.0f / static_cast<float>(nOn) : 0.0f;
                float subOut[2];
                for (int sub = 0; sub < 2; ++sub)
                {
                    float mix = 0.0f;
                    for (uint32_t v = 0; v < kVoices; ++v)
                    {
                        if (voiceOn_[v] == 0)
                            continue;
                        const float halfInc = 0.5f * voiceInc_[v] * driftPitch_;
                        float& ph = phase_[v];
                        ph += halfInc;
                        if (ph >= 1.0f)
                            ph -= 1.0f;
                        mix += oscSample(wave_, ph, halfInc);
                    }
                    const float raw = voiceLadder(mix * invN);
                    const float s1 = sh1B0_ * raw + sh1B1_ * sh1X1_ - sh1A1_ * sh1Y1_;
                    sh1X1_ = raw;
                    sh1Y1_ = s1;
                    const float s2 = sh2B0_ * s1 + sh2B1_ * sh2X1_ - sh2A1_ * sh2Y1_;
                    sh2X1_ = s1;
                    sh2Y1_ = s2;
                    subOut[sub] = s2;
                }
#if defined(__ARM_NEON)
                    vst1q_f32(&decZ_[12], vld1q_f32(&decZ_[10]));
                    vst1q_f32(&decZ_[8], vld1q_f32(&decZ_[6]));
                    vst1q_f32(&decZ_[4], vld1q_f32(&decZ_[2]));
                    decZ_[3] = decZ_[1];
                    decZ_[2] = decZ_[0];
                    decZ_[0] = subOut[1];
                    decZ_[1] = subOut[0];
                    float32x4_t a = vmulq_f32(vld1q_f32(&decTaps_[0]), vld1q_f32(&decZ_[0]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[4]), vld1q_f32(&decZ_[4]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[8]), vld1q_f32(&decZ_[8]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[12]), vld1q_f32(&decZ_[12]));
                    float32x2_t p2 = vadd_f32(vget_low_f32(a), vget_high_f32(a));
                    p2 = vpadd_f32(p2, p2);
                    const float acc = vget_lane_f32(p2, 0);
                #else
                    for (uint32_t j = kDecTaps - 1; j >= 2; --j)
                        decZ_[j] = decZ_[j - 2];
                    decZ_[0] = subOut[1];
                    decZ_[1] = subOut[0];
                    float acc = 0.0f;
                    for (uint32_t j = 0; j < kDecTaps; ++j)
                        acc += decTaps_[j] * decZ_[j];
                #endif
                    
                
                voice = acc * vlevelS_.fast();
            }
            float car;
            if (! fading)
                car = carRoute_.cur == 0 ? voice : pickCarInput(carRoute_.cur, l, r, al, ar);
            else
            {
                const float f = carRoute_.fade.next();
                const float cv = carRoute_.cur == 0 ? voice : pickCarInput(carRoute_.cur, l, r, al, ar);
                const float pv = carRoute_.prev == 0 ? voice : pickCarInput(carRoute_.prev, l, r, al, ar);
                car = pv + f * (cv - pv);
            }
            modBuf_[k] = mod;
            // Moog Hiss/Buzz Balance: in Hiss+Buzz mode it sets the relative gain of the external carrier
            // ("buzz", 1 - 0.65 b) and of the internal pink-noise carrier plus DIRECT highs ("hiss", 1 + b)
            // entering the synthesis VCAs, rather than merely tilting the finished output.
            const float bal = balS_.fast();
            const bool mixMode = hissMode_ == 1;
            const bool hissOnly = hissMode_ == 2;
            const float buzzGain = mixMode ? 1.0f - 0.65f * bal : 1.0f;
            const float hissGain = mixMode ? 1.0f + bal : 1.0f;
            hissGainBuf_[k] = hissGain;
            // Hiss mode suppresses all buzz: the external carrier is zeroed, leaving only the gated pink-noise
            // carrier's synthesized hiss through the bands plus the gated DIRECT highs.
            if (hissOnly)
                car = 0.0f;
            else
                car *= buzzGain;

            // The Moog vocoder's DIRECT high channel: the program above the split (default 5.08 kHz) added to the
            // output, two cascaded Butterworth high-passes (24 dB/oct) so only the sibilant region gets through.
            float h3 = mod - sib1S2_;
            const float h1 = sib1A1_ * sib1S1_ + sib1A2_ * h3;
            const float h2 = sib1S2_ + sib1A2_ * sib1S1_ + sib1A3_ * h3;
            sib1S1_ = 2.0f * h1 - sib1S1_;
            sib1S2_ = 2.0f * h2 - sib1S2_;
            const float hp1 = mod - sib1K_ * h1 - h2;
            h3 = hp1 - sib2S2_;
            const float g1 = sib2A1_ * sib2S1_ + sib2A2_ * h3;
            const float g2 = sib2S2_ + sib2A2_ * sib2S1_ + sib2A3_ * h3;
            sib2S1_ = 2.0f * g1 - sib2S1_;
            sib2S2_ = 2.0f * g2 - sib2S2_;
            const float hp2 = hp1 - sib2K_ * g1 - g2;
            sibLpT_ += sibLpCoef_ * (hp2 - sibLpT_); // 15 kHz roof: Moog's 5080..15000 Hz DIRECT channel
            // The Bode 7702 manual gates the 5080..15000 Hz bypass in the presence of unvoiced "s" sounds in its
            // switched position; here the DIRECT channel follows the same Hiss/Buzz discriminator gate in Hiss
            // and Hiss+Buzz modes, so voiced vowels do not leak high-frequency modulator hiss.
            sibBuf_[k] = sibLpT_ * sibS_.fast() * hissGate_ * hissGain;

            carBuf_[k] = car;
        }

        // Hiss/Buzz gate: in Hiss+Buzz mode, unvoiced sounds replace the carrier input of the synthesis VCAs
        // with the Bode 7702's internal pink noise. The noise loop lives in its own function so its code does
        // not disturb the register allocation of renderSpan's main loop; when the gate is closed it is one
        // branch per segment.
        if (hissMode_ != 0 && hissGate_ > 0.0f)
            addHissNoise(carBuf_, n);
        else
            pinkB0_ = pinkB1_ = pinkB2_ = 0.0f;

        processSegment(modBuf_, carBuf_, wetBuf_, n);

        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            // HISS/BUZZ mode: Buzz keeps the 16 vocoded bands, Hiss adds the DIRECT high channel, Hiss alone
            // sends only the channel. Balance was already applied to the carrier/noise/direct inputs above.
            float wet;
            if (hissMode_ == 0)
                wet = wetBuf_[k];
            else
                wet = wetBuf_[k] + sibBuf_[k]; // Hiss+Buzz, and Hiss: synthesized noise bands + DIRECT highs
            // 45 Hz rumble high-pass on the wet path (Moog's 50 Hz bottom).
            {
                const float w3 = wet - wetHpS2_;
                const float w1 = hpA1_ * wetHpS1_ + hpA2_ * w3;
                const float w2 = wetHpS2_ + hpA2_ * wetHpS1_ + hpA3_ * w3;
                wetHpS1_ = 2.0f * w1 - wetHpS1_;
                wetHpS2_ = 2.0f * w2 - wetHpS2_;
                wet = wet - hpK_ * w1 - w2;
            }
            {
                // Rational tanh for the wet stage, unity small-signal gain: z*(27+z^2)/(27+9z^2).
                // The always-on floor pre-gain is 1.15, so normal peaks stay in the gently rounding region.
                const float z = wet * outSatPre_;
                const float z2 = z * z;
                wet = z * (27.0f + z2) / (27.0f + 9.0f * z2) * outSatInv_;
            }
            toneLp_ += toneFcCoef_ * (wet - toneLp_);
            wet = toneLowGain_ * toneLp_ + toneHighGain_ * (wet - toneLp_);
            wet *= gainS_.fast();
            const float dryL = inL[i], dryR = inR[i]; // read before writing: the buffers may be shared
            const float mix = mixS_.fast();
            const float yL = dryL + mix * (wet - dryL);
            const float yR = dryR + mix * (wet - dryR);
            if (outR)
            {
                outL[i] = yL;
                outR[i] = yR;
            }
            else
                outL[i] = 0.5f * (yL + yR);
        }
        tickCountdown_ -= n;
        pos += n;
    }
}

void Vocoder::renderSpanFuture(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                         const float* auxR, float* outL, float* outR)
{
    uint32_t pos = from;
    while (pos < to)
    {
        if (tickCountdown_ == 0)
        {
            controlTick();
            tickCountdown_ = kControlFrames;
            // Per-tick envelope targets + highs/VUD levels, from the previous tick's band powers:
            // tick-aligned only, so host block splits cannot change the result. The highs pole
            // coefficient is the constant for one 16-frame tick at the 37-frame time constant
            // (1 - exp(-16*0.02696) = 0.3506; no libm on the audio thread).
            updateFutureTargets();
            if (engineMode_ == 2)
            {
                // VF-11 analysis compressor (rev 23): gentle downward gain riding on the summed band
                // power, updated per tick (block-split invariant). Soft knee above a reference level:
                // loud vowels are pulled down ~6 dB, quiet consonants untouched - the hardware's
                // consistency punch. Gain is applied to the modulator samples in the fill loop below.
                float tot = 0.0f;
                for (uint32_t b = 0; b < kBands; ++b)
                    tot += bands_.env[b];
                const float lvl = std::sqrt(tot > 0.0f ? tot : 0.0f); // ~band-RMS sum scale
                const float over = lvl - 1.15f;
                const float targetG = over > 0.0f ? std::exp(-over * 0.55f) : 1.0f;
                vf11CompGain_ += 0.3506f * (targetG - vf11CompGain_);
                if (vf11CompGain_ < 0.55f)
                    vf11CompGain_ = 0.55f;
            }
            {
                float total = 0.0f, high = 0.0f;
                for (uint32_t b = 0; b < kBands; ++b)
                {
                    total += bands_.env[b];
                    if (b >= 11)
                        high += bands_.env[b];
                }
                float target = (high / (total + 1e-9f) - 0.30f) * (1.0f / 0.15f);
                target = target < 0.0f ? 0.0f : (target > 1.0f ? 1.0f : target);
                target = target * target * (3.0f - 2.0f * target);
                futHighsGain_ += 0.3506f * ((0.15f + 0.85f * target) - futHighsGain_);
                if (engineMode_ == 2)
                    vf11Unvoiced_ += 0.3506f * (target - vf11Unvoiced_);
            }
        }
        const uint32_t n = std::min<uint32_t>(to - pos, tickCountdown_);

        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            const float l = inL[i], r = inR[i];
            const float al = auxL ? auxL[i] : 0.0f;
            const float ar = auxR ? auxR[i] : 0.0f;

            // Modulator source
            float mod;
            if (modRoute_.fade.settled())
                mod = pickMod(modRoute_.cur, l, r, al, ar);
            else
            {
                const float f = modRoute_.fade.next();
                const float cv = pickMod(modRoute_.cur, l, r, al, ar);
                const float pv = pickMod(modRoute_.prev, l, r, al, ar);
                mod = pv + f * (cv - pv);
            }
            // 45 Hz rumble high-pass on the modulator (keeps mic-pre rumble out of the 50..159 Hz low band).
            {
                const float m3 = mod - modHpS2_;
                const float m1 = hpA1_ * modHpS1_ + hpA2_ * m3;
                const float m2 = modHpS2_ + hpA2_ * modHpS1_ + hpA3_ * m3;
                modHpS1_ = 2.0f * m1 - modHpS1_;
                modHpS2_ = 2.0f * m2 - modHpS2_;
                mod = mod - hpK_ * m1 - m2;
            }

            // Carrier source; the built-in voice runs whenever it is the carrier or part of a crossfade.
            const bool fading = ! carRoute_.fade.settled();
            const bool needVoice = carRoute_.cur == 0 || (fading && carRoute_.prev == 0);
            float voice = 0.0f;
            if (needVoice)
            {
                // Polyphonic carrier: up to five oscillators summed into ONE shared ladder, then shelves +
                // decimator. Off/doubled voices are skipped. Normalised by the sounding count.
                const uint32_t nOn = voiceCount_;
                const float invN = nOn > 0 ? 1.0f / static_cast<float>(nOn) : 0.0f;
                float subOut[2];
                for (int sub = 0; sub < 2; ++sub)
                {
                    float mix = 0.0f;
                    for (uint32_t v = 0; v < kVoices; ++v)
                    {
                        if (voiceOn_[v] == 0)
                            continue;
                        const float halfInc = 0.5f * voiceInc_[v] * driftPitch_;
                        float& ph = phase_[v];
                        ph += halfInc;
                        if (ph >= 1.0f)
                            ph -= 1.0f;
                        mix += oscSample(wave_, ph, halfInc);
                    }
                    const float raw = voiceLadder(mix * invN);
                    const float s1 = sh1B0_ * raw + sh1B1_ * sh1X1_ - sh1A1_ * sh1Y1_;
                    sh1X1_ = raw;
                    sh1Y1_ = s1;
                    const float s2 = sh2B0_ * s1 + sh2B1_ * sh2X1_ - sh2A1_ * sh2Y1_;
                    sh2X1_ = s1;
                    sh2Y1_ = s2;
                    subOut[sub] = s2;
                }
#if defined(__ARM_NEON)
                    vst1q_f32(&decZ_[12], vld1q_f32(&decZ_[10]));
                    vst1q_f32(&decZ_[8], vld1q_f32(&decZ_[6]));
                    vst1q_f32(&decZ_[4], vld1q_f32(&decZ_[2]));
                    decZ_[3] = decZ_[1];
                    decZ_[2] = decZ_[0];
                    decZ_[0] = subOut[1];
                    decZ_[1] = subOut[0];
                    float32x4_t a = vmulq_f32(vld1q_f32(&decTaps_[0]), vld1q_f32(&decZ_[0]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[4]), vld1q_f32(&decZ_[4]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[8]), vld1q_f32(&decZ_[8]));
                    a = vmlaq_f32(a, vld1q_f32(&decTaps_[12]), vld1q_f32(&decZ_[12]));
                    float32x2_t p2 = vadd_f32(vget_low_f32(a), vget_high_f32(a));
                    p2 = vpadd_f32(p2, p2);
                    const float acc = vget_lane_f32(p2, 0);
                #else
                    for (uint32_t j = kDecTaps - 1; j >= 2; --j)
                        decZ_[j] = decZ_[j - 2];
                    decZ_[0] = subOut[1];
                    decZ_[1] = subOut[0];
                    float acc = 0.0f;
                    for (uint32_t j = 0; j < kDecTaps; ++j)
                        acc += decTaps_[j] * decZ_[j];
                #endif
                    
                
                voice = acc * vlevelS_.fast();
            }
            float car;
            if (! fading)
                car = carRoute_.cur == 0 ? voice : pickCarInput(carRoute_.cur, l, r, al, ar);
            else
            {
                const float f = carRoute_.fade.next();
                const float cv = carRoute_.cur == 0 ? voice : pickCarInput(carRoute_.cur, l, r, al, ar);
                const float pv = carRoute_.prev == 0 ? voice : pickCarInput(carRoute_.prev, l, r, al, ar);
                car = pv + f * (cv - pv);
            }
            modBuf_[k] = engineMode_ == 2 ? mod * vf11CompGain_ : mod;
            // Moog Hiss/Buzz Balance: in Hiss+Buzz mode it sets the relative gain of the external carrier
            // ("buzz", 1 - 0.65 b) and of the internal pink-noise carrier plus DIRECT highs ("hiss", 1 + b)
            // entering the synthesis VCAs, rather than merely tilting the finished output.
            const float bal = balS_.fast();
            const bool mixMode = hissMode_ == 1;
            const float buzzGain = mixMode ? 1.0f - 0.65f * bal : 1.0f;
            const float hissGain = mixMode ? 1.0f + bal : 1.0f;
            hissGainBuf_[k] = hissGain;
            // Hiss mode suppresses all buzz: the external carrier is zeroed, leaving only the gated pink-noise
            // carrier's synthesized hiss through the bands plus the gated DIRECT highs.
            car *= buzzGain;

            // The Moog vocoder's DIRECT high channel: the program above the split (default 5.08 kHz) added to the
            // output, two cascaded Butterworth high-passes (24 dB/oct) so only the sibilant region gets through.
            float h3 = mod - sib1S2_;
            const float h1 = sib1A1_ * sib1S1_ + sib1A2_ * h3;
            const float h2 = sib1S2_ + sib1A2_ * sib1S1_ + sib1A3_ * h3;
            sib1S1_ = 2.0f * h1 - sib1S1_;
            sib1S2_ = 2.0f * h2 - sib1S2_;
            const float hp1 = mod - sib1K_ * h1 - h2;
            h3 = hp1 - sib2S2_;
            const float g1 = sib2A1_ * sib2S1_ + sib2A2_ * h3;
            const float g2 = sib2S2_ + sib2A2_ * sib2S1_ + sib2A3_ * h3;
            sib2S1_ = 2.0f * g1 - sib2S1_;
            sib2S2_ = 2.0f * g2 - sib2S2_;
            const float hp2 = hp1 - sib2K_ * g1 - g2;
            sibLpT_ += sibLpCoef_ * (hp2 - sibLpT_); // 15 kHz roof: Moog's 5080..15000 Hz DIRECT channel
            // The Bode 7702 manual gates the 5080..15000 Hz bypass in the presence of unvoiced "s" sounds in its
            // switched position; here the DIRECT channel follows the same Hiss/Buzz discriminator gate in Hiss
            // and Hiss+Buzz modes, so voiced vowels do not leak high-frequency modulator hiss.
            sibBuf_[k] = sibLpT_ * sibS_.fast() * hissGain * futHighsGain_ *
                         (engineMode_ == 2 ? (1.0f - 0.8f * vf11Unvoiced_) : 1.0f);

            carBuf_[k] = car;
        }

        // Hiss/Buzz gate: in Hiss+Buzz mode, unvoiced sounds replace the carrier input of the synthesis VCAs
        // with the Bode 7702's internal pink noise. The noise loop lives in its own function so its code does
        // not disturb the register allocation of renderSpan's main loop; when the gate is closed it is one
        // branch per segment.
        if (futureBankDirty_)
        {
            futureBankDirty_ = false;
            updateFutureBankCoefficients(shiftT_.value(), spreadT_.value(), sharpT_.value());
        }
        processSegmentFuture(modBuf_, carBuf_, wetBuf_, n);

        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            // HISS/BUZZ mode: Buzz keeps the 16 vocoded bands, Hiss adds the DIRECT high channel, Hiss alone
            // sends only the channel. Balance was already applied to the carrier/noise/direct inputs above.
            float wet;
            wet = wetBuf_[k] + sibBuf_[k]; // Future: bands + continuous DIRECT highs
            // 45 Hz rumble high-pass on the wet path (Moog's 50 Hz bottom).
            {
                const float w3 = wet - wetHpS2_;
                const float w1 = hpA1_ * wetHpS1_ + hpA2_ * w3;
                const float w2 = wetHpS2_ + hpA2_ * wetHpS1_ + hpA3_ * w3;
                wetHpS1_ = 2.0f * w1 - wetHpS1_;
                wetHpS2_ = 2.0f * w2 - wetHpS2_;
                wet = wet - hpK_ * w1 - w2;
            }
            {
                // Rational tanh for the wet stage, unity small-signal gain: z*(27+z^2)/(27+9z^2).
                // The always-on floor pre-gain is 1.15, so normal peaks stay in the gently rounding region.
                const float z = wet * outSatPre_;
                const float z2 = z * z;
                wet = z * (27.0f + z2) / (27.0f + 9.0f * z2) * outSatInv_;
            }
            toneLp_ += toneFcCoef_ * (wet - toneLp_);
            wet = toneLowGain_ * toneLp_ + toneHighGain_ * (wet - toneLp_);
            wet *= gainS_.fast();
            const float dryL = inL[i], dryR = inR[i]; // read before writing: the buffers may be shared
            const float mix = mixS_.fast();
            const float yL = dryL + mix * (wet - dryL);
            const float yR = dryR + mix * (wet - dryR);
            if (outR)
            {
                outL[i] = yL;
                outR[i] = yR;
            }
            else
                outL[i] = 0.5f * (yL + yR);
        }
        tickCountdown_ -= n;
        pos += n;
    }
}

clap_process_status Vocoder::onProcess(const clap_process_t* p)
{
    if (p->audio_inputs_count < 1 || p->audio_outputs_count < 1 || !p->audio_inputs[0].data32 ||
        !p->audio_outputs[0].data32 || p->audio_inputs[0].channel_count < 1 || p->audio_outputs[0].channel_count < 1 ||
        !p->audio_inputs[0].data32[0] || !p->audio_outputs[0].data32[0] ||
        (p->audio_outputs[0].channel_count > 1 && !p->audio_outputs[0].data32[1]) ||
        (p->audio_inputs_count > 1 && p->audio_inputs[1].channel_count > 1 && p->audio_inputs[1].data32 &&
         !p->audio_inputs[1].data32[1]))
        return CLAP_PROCESS_ERROR;
    const auto& in = p->audio_inputs[0];
    const auto& out = p->audio_outputs[0];
    const uint32_t frames = p->frames_count;
    if (frames == 0)
        return CLAP_PROCESS_CONTINUE;
    // No frames cap: renderSpan chunks into control-rate segments itself, so a host running 128-frame
    // blocks (hdslaveOS) renders correctly instead of erroring every block. Samples for <=64-frame blocks
    // are bit-identical to the capped path.

    const float* inL = in.data32[0];
    const float* inR = in.channel_count > 1 ? in.data32[1] : inL;
    float* outL = out.data32[0];
    float* outR = out.channel_count > 1 ? out.data32[1] : nullptr;
    const float* auxL = nullptr;
    const float* auxR = nullptr;
    if (p->audio_inputs_count > 1 && p->audio_inputs[1].data32 && p->audio_inputs[1].channel_count > 0)
    {
        auxL = p->audio_inputs[1].data32[0];
        auxR = p->audio_inputs[1].channel_count > 1 ? p->audio_inputs[1].data32[1] : auxL;
    }

    // Is the whole block's input silent (SPEC 11: every sample at most 1e-6)?
    float inPeak = 0.0f;
    for (uint32_t i = 0; i < frames; ++i)
    {
        float a = inL[i] < 0.0f ? -inL[i] : inL[i];
        inPeak = a > inPeak ? a : inPeak;
        if (inR != inL)
        {
            a = inR[i] < 0.0f ? -inR[i] : inR[i];
            inPeak = a > inPeak ? a : inPeak;
        }
        if (auxL)
        {
            a = auxL[i] < 0.0f ? -auxL[i] : auxL[i];
            inPeak = a > inPeak ? a : inPeak;
            if (auxR != auxL)
            {
                a = auxR[i] < 0.0f ? -auxR[i] : auxR[i];
                inPeak = a > inPeak ? a : inPeak;
            }
        }
    }
    const bool silentInput = inPeak <= 1.0e-6f;

    // Idle: silent input and envelopes already down. Freeze everything (the oscillator phase too) and let the host
    // stop calling process. Both a host that keeps calling and one that sleeps from here sound identical on wake.
    if (silentInput && quietEnough())
    {
        for (uint32_t i = 0; i < frames; ++i)
        {
            outL[i] = 0.0f;
            if (outR)
                outR[i] = 0.0f;
        }
        slices(p, [](uint32_t, uint32_t) {}, [&](const clap_event_header_t* e) { paramEvent(e); });
        clearFilters();
        publishLevels();
        return CLAP_PROCESS_SLEEP;
    }

    if (engineMode_ == 3)
    {
        slices(
            p,
            [&](uint32_t from, uint32_t to) { renderSpanRobo(from, to, inL, inR, auxL, auxR, outL, outR); },
            [&](const clap_event_header_t* e) { paramEvent(e); });
    }
    else if (engineMode_ != 0)
    {
        slices(
            p,
            [&](uint32_t from, uint32_t to) { renderSpanFuture(from, to, inL, inR, auxL, auxR, outL, outR); },
            [&](const clap_event_header_t* e) { paramEvent(e); });
    }
    else if (voiceCount_ > 1)
    {
        // Polyphonic carrier: a separate span renderer (its own register allocation), so the monophonic
        // renderSpan above keeps exactly the code shape measured at the monophonic bench.
        slices(
            p,
            [&](uint32_t from, uint32_t to) { renderSpanPoly(from, to, inL, inR, auxL, auxR, outL, outR); },
            [&](const clap_event_header_t* e) { paramEvent(e); });
    }
    else
    {
        slices(
            p,
            [&](uint32_t from, uint32_t to) { renderSpan(from, to, inL, inR, auxL, auxR, outL, outR); },
            [&](const clap_event_header_t* e) { paramEvent(e); });
    }

    float m = 0.0f;
    for (uint32_t i = 0; i < kBands; ++i)
        m = std::max(m, bands_.sm2[i]);
    bands_.envMax = m;
    publishLevels();
    return CLAP_PROCESS_CONTINUE;
}

// ---- Screen open/close flags (main thread) ---------------------------------------------------------------------

void Vocoder::screenOpened()
{
    screenOpen_.store(true, std::memory_order_relaxed);
    screenRendered();
}

void Vocoder::screenClosed()
{
    screenOpen_.store(false, std::memory_order_relaxed);
    screenRendered();
}

// ---- Presets ---------------------------------------------------------------------------------------------------

bool Vocoder::loadPreset(const char* key)
{
    for (uint32_t i = 0; i < kVocoderPresetCount; ++i)
        if (! std::strcmp(kVocoderPresets[i].key, key))
        {
            setAllFromMain(kVocoderPresets[i].values);
            if (hostParams_)
                hostParams_->rescan(host_, CLAP_PARAM_RESCAN_VALUES);
            if (hostPresetLoad_)
                hostPresetLoad_->loaded(host_, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key);
            return true;
        }
    if (hostPresetLoad_)
        hostPresetLoad_->on_error(host_, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key, 0, "no such preset");
    return false;
}

const void* Vocoder::onExtension(const char* id)
{
    if (! std::strcmp(id, CLAP_EXT_PRESET_LOAD) || ! std::strcmp(id, CLAP_EXT_PRESET_LOAD_COMPAT))
        return &kPresetLoadExt;
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN))
        return &VocoderScreen::kVersion2;
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN_V1))
        return &VocoderScreen::kVersion1;
    return nullptr;
}

} // namespace syl
