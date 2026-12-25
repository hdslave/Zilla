// SPDX-License-Identifier: MIT
//
// Zilla. Projects find the plug-in by its ID, which has been the same since the first release.
// The DSP lives in Vocoder::renderSpan / processSegment. The CLAP glue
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
#if defined(__aarch64__)
#include "bank_neon.h"
#endif
#endif

namespace zilla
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

const char* const kModeNames[] = {"Classic 16", "Future", "Intergalactic", "Robo", "Clockwork", "Daft"};
void modeText(double v, char* out, uint32_t size)
{
    choiceText(kModeNames, v, out, size);
}
bool modeFromText(const char* t, double* out)
{
    if (!std::strcmp(t, "Retro"))
    {
        *out = 0;
        return true;
    }
    return choiceFromText(kModeNames, t, out);
}

void delayText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%.2f ms", v);
}
bool delayFromText(const char* t, double* out)
{
    const char* unit;
    return units::number(t, *out, unit) && (!*unit || !std::strcmp(unit, "ms"));
}

const char* const kRoboStyleNames[] = {"Droid", "Lex"};
void roboStyleText(double v, char* out, uint32_t size)
{
    choiceText(kRoboStyleNames, v, out, size);
}
bool roboStyleFromText(const char* t, double* out)
{
    return choiceFromText(kRoboStyleNames, t, out);
}

const char* const kFutureVoices[] = {"Crystal", "Glass"};
void futureVoiceText(double v, char* out, uint32_t size)
{
    choiceText(kFutureVoices, v, out, size);
}
bool futureVoiceFromText(const char* t, double* out)
{
    return choiceFromText(kFutureVoices, t, out);
}

const char* const kDelayVoices[] = {"Planet", "Circuit"};
void delayVoiceText(double v, char* out, uint32_t size)
{
    choiceText(kDelayVoices, v, out, size);
}
bool delayVoiceFromText(const char* t, double* out)
{
    return choiceFromText(kDelayVoices, t, out);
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

const char* const kPadChordNames[] = {"Solo", "Octave", "Fifth", "Sus 4", "Minor", "Major", "Minor 7", "Major 7"};
static_assert(sizeof kPadChordNames / sizeof *kPadChordNames == kPadChordCount);
void padChordText(double v, char* out, uint32_t size)
{
    choiceText(kPadChordNames, v, out, size);
}
bool padChordFromText(const char* t, double* out)
{
    return choiceFromText(kPadChordNames, t, out);
}

void trackText(double v, char* out, uint32_t size)
{
    const int track = int(v + 0.5);
    std::snprintf(out, size, track ? "Track %d" : "Off", track);
}
bool trackFromText(const char* t, double* out)
{
    if (!std::strcmp(t, "Off") || !std::strcmp(t, "off"))
        return *out = 0, true;
    t += std::strcspn(t, "0123456789");
    const int track = std::atoi(t);
    if (track < 1 || track > 16)
        return false;
    *out = track;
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
    {kNote, "Note", 24, 96, 45, kAuto | CLAP_PARAM_IS_STEPPED, units::noteText, units::noteFromText},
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
    {kMode, "Mode", 0, kVocalistMode, 2, kChoice, modeText, modeFromText},
    {kRoboStyle, "Robo", 0, 1, 0, kChoice, roboStyleText, roboStyleFromText},
    {kWidth, "Width", 0, 1, 0, kAuto, units::percentText, units::percentFromText},
    {kDelay, "Delay", 4, 22, 6.8, kAuto, delayText, delayFromText},
    {kReturn, "Return", 0.48, 0.92, 0.89, kAuto, units::percentText, units::percentFromText},
    {kDelayVoice, "Delay voice", 0, 1, 0, kChoice, delayVoiceText, delayVoiceFromText},
    {kFutureVoice, "Future voice", 0, 1, 0, kChoice, futureVoiceText, futureVoiceFromText},
    {kDetail, "Detail", 0, 1, 0, kAuto, units::percentText, units::percentFromText},
    {kVoiceTrack, "Voice track", 0, 16, 0, kAuto | CLAP_PARAM_IS_STEPPED, trackText, trackFromText},
    {kToneTrack, "Tone track", 0, 16, 0, kAuto | CLAP_PARAM_IS_STEPPED, trackText, trackFromText},
    {kPadChord, "Pad chord", 0, kPadChordCount - 1, 0, kChoice, padChordText, padChordFromText},
};

// The same groups, in the same order, as the panel's pages. Hosts show these while the panel is closed.
const RemotePage kVocoderPages[] = {
    {"Voice", {kShift, kSpread, kSharp, kDetail, kTolerance, kGate, kNone, kNone}},
    {"Speech", {kAttack, kRelease, kSibilance, kSibFreq, kHissMode, kBalance, kNone, kNone}},
    {"Synth", {kWave, kFine, kCutoff, kResonance, kGlide, kLevel, kNone, kNone}},
    {"Chord", {kNote, kNote2, kNote3, kNote4, kNote5, kGlide, kPadChord, kNone}},
    {"In/Out", {kDrive, kTone, kWidth, kHold, kGain, kMix, kNone, kNone}},
    {"Engine", {kMode, kRoboStyle, kFutureVoice, kDelayVoice, kDelay, kReturn, kModSrc, kCarSrc}},
    {"Tracks", {kModSrc, kVoiceTrack, kCarSrc, kToneTrack, kNone, kNone, kNone, kNone}},
};

const char* const kVocoderFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_INSTRUMENT,
                                        CLAP_PLUGIN_FEATURE_STEREO,
                                        "hdslave:vocoder", nullptr};
} // namespace

// The id never changes once released: projects store it (SPEC 1, Format and binary).
const clap_plugin_descriptor_t kVocoderDescriptor = {
    CLAP_VERSION_INIT,
    "com.hdslave.syllable",
    kDisplayName,
    "hdslave",
    "",
    "",
    "",
    "0.4.6",
    "Analog and digital vocoding, robot voices and live vocal harmony",
    kVocoderFeatures};

namespace
{
// Version 2 uses keyed parameters. Missing Delay voice selects the 0.3.0 path.
const PluginDef kVocoderDef = {&kVocoderDescriptor, kVocoderParams, paramCountOf(kVocoderParams), kVocoderPages, 7,
                               true,  2,    2};

// The 1979 Moog 16-channel vocoder (Model 327A / MBVO, designed by Harald Bode) splits the program with a low
// channel from 50 to 159 Hz and fifteen bands of four semitones (a major third) from 159 Hz to 5080 Hz. Those edges
// are the default channeliser here (Spread 50 %). Per the Bode 7702 circuit description, the lowest channel is a
// low-pass filter, and each of the other fifteen is two cascaded 2-pole band-passes with a high stage Q (about
// 7.8), stagger-tuned about the band centre so the pair covers the 1/3-octave band with steeper skirts than two
// identical stages. The synthesizer filters correspond exactly to the analyzer filters (same shape and Q).
constexpr float kMakeup = 17.0f;    // overall wet-path gain (set against the test signal, see README)
constexpr float kBankTilt = -0.05f; // per-octave band trim above 159 Hz (negative: high bands trimmed)
constexpr float kBand0Trim = 0.33f;  // the 50..159 Hz low-pass channel trim (set for a warm, even sum)
// Gently lift the vowel range and ease the top octave back down.
constexpr float kRetroTrim[Vocoder::kBands] = {1.0f, 0.87f, 0.93f, 0.96f, 1.0f, 1.02f, 1.0f, 0.98f,
                                               1.0f, 1.04f, 1.1f, 1.16f, 1.2f, 1.18f, 1.07f, 0.92f};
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
const clap_plugin_note_ports_t kNotePorts = {
    [](const clap_plugin_t*, bool input) -> uint32_t { return input ? 1 : 0; },
    [](const clap_plugin_t*, uint32_t index, bool input, clap_note_port_info_t* info) {
        if (!input || index != 0 || !info)
            return false;
        *info = {0, CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI, CLAP_NOTE_DIALECT_CLAP, "Pitch"};
        return true;
    }
};

// Read just the selected port. The external carrier uses the same
// choices offset by one, since carrier zero is the internal oscillator.
#if defined(__GNUC__)
__attribute__((noinline))
#endif
float readInput(int source, const float* left, const float* right, const float* auxL,
                       const float* auxR, uint32_t i)
{
    switch (source)
    {
    case 1: return left[i];
    case 2: return right[i];
    case 3: return 0.5f * ((auxL ? auxL[i] : 0) + (auxR ? auxR[i] : 0));
    case 4: return auxL ? auxL[i] : 0;
    case 5: return auxR ? auxR[i] : 0;
    default: return 0.5f * (left[i] + right[i]);
    }
}

// Outside a crossfade the selected port is fixed for the whole span.
// Preserve the stereo sum even when only one aux channel is connected.
#if defined(__GNUC__)
__attribute__((noinline))
#endif
void readSpan(float* dst, int source, const float* left, const float* right,
              const float* auxL, const float* auxR, uint32_t start, uint32_t n)
{
    if (source >= 3)
    {
        left = auxL;
        right = auxR;
        source -= 3;
    }
    if (!source)
    {
        for (uint32_t k = 0; k < n; ++k)
            dst[k] = 0.5f * ((left ? left[start + k] : 0) + (right ? right[start + k] : 0));
    }
    else if (const float* mono = source == 1 ? left : right)
        std::copy_n(mono + start, n, dst);
    else
        std::fill_n(dst, n, 0.0f);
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
    return (((t + t) - 1.0f) - polyBlep(t, dt)) * 0.66f; // saw
}

#if !defined(__aarch64__)
// Each frame consumes two successive phases. On the linear section
// of the saw the second phase alone proves that neither sample wraps
// or needs a BLEP correction. Still advance by two individual adds.
void addOscillator(float* mix, uint32_t frames, int wave, float& state, float step, float gain)
{
    float phase = state;
    for (uint32_t i = 0; i < frames; ++i)
    {
        float a = phase + step;
        if (wave == 0 && a + step < 1.0f - step)
        {
            phase = a + step;
            mix[2 * i] += gain * (((a + a) - 1.0f) * 0.66f);
            mix[2 * i + 1] += gain * (((phase + phase) - 1.0f) * 0.66f);
            continue;
        }
        if (a >= 1.0f)
            a -= 1.0f;
        phase = a + step;
        if (phase >= 1.0f)
            phase -= 1.0f;
        mix[2 * i] += gain * oscSample(wave, a, step);
        mix[2 * i + 1] += gain * oscSample(wave, phase, step);
    }
    state = phase;
}

#if defined(__GNUC__)
__attribute__((noinline))
#endif
void addRank(float* mix, uint32_t frames, float& state, float step, float shimmer,
            const float* chime, const float* overtones)
{
    float phase = state;
    for (uint32_t k = 0; k < frames; ++k)
    {
        phase += step;
        if (phase >= 1)
            phase -= 1;
        // The positive rank step is below one. After wrapping, multiplying
        // by 256 is exact and the guard entry covers the next table value.
        const float index = phase * 256;
        const auto j = static_cast<uint32_t>(index);
        const float t = index - j;
        float sum = mix[k] + (chime[j] + t * (chime[j + 1] - chime[j]));
        if (shimmer > 0)
            sum += shimmer * (overtones[j] + t * (overtones[j + 1] - overtones[j]));
        mix[k] = sum;
    }
    state = phase;
}
#endif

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
    // The quieter digital oscillator has a glassy octave and a few
    // bell-like upper partials. Keep them below Nyquist even at C7.
    const double limit = 0.5 * sampleRate / 2200.0; // C7 plus Fine and unison
    for (uint32_t i = 0; i < kTableSize; ++i)
    {
        const double t = (2.0 * kPi / kTableSize) * i;
        chime_[i] = static_cast<float>(-0.21 * std::sin(t)
            + (limit > 2 ? 0.19 * std::cos(2 * t) : 0)
            - (limit > 3 ? 0.087 * std::sin(3 * t) : 0)
            - (limit > 4 ? 0.105 * std::cos(4 * t) : 0)
            + (limit > 6 ? 0.063 * std::sin(6 * t) : 0)
            + (limit > 8 ? 0.061 * std::cos(8 * t) : 0));
        // A second spectrum on the same phase adds motion without
        // detuning the chord or creating an independent release tail.
        overtones_[i] = static_cast<float>(
              (limit > 3 ? 0.088 * std::cos(3 * t) : 0)
            + (limit > 4 ? 0.135 * std::sin(4 * t) : 0)
            - (limit > 6 ? 0.083 * std::cos(6 * t) : 0)
            - (limit > 8 ? 0.064 * std::sin(8 * t) : 0));
    }
    chime_[kTableSize] = chime_[0];
    overtones_[kTableSize] = overtones_[0];
    const auto rampSamples = std::max<uint32_t>(1, static_cast<uint32_t>(sampleRate * 0.010));
    const auto rampTicks = std::max<uint32_t>(1, static_cast<uint32_t>(sampleRate * 0.010 / kControlFrames));
    for (Ramp* r : {&mixS_, &driveS_, &sibS_, &gainS_, &vlevelS_})
        r->setLength(rampSamples);
    for (Ramp* r : {&shiftT_, &spreadT_, &sharpT_, &tolT_, &attackT_, &releaseT_, &sibHzT_, &cutoffT_, &resoT_, &toneT_})
        r->setLength(rampTicks);
    for (Ramp* r : {&pitch2T_, &pitch3T_, &pitch4T_, &pitch5T_})
        r->setLength(rampTicks);
    delayT_.setLength(rampTicks);
    returnT_.setLength(rampTicks);
    gateT_.setLength(rampTicks);
    detailT_.setLength(rampTicks);
    detailCoef_ = 1.0f - static_cast<float>(std::exp(-double(kControlFrames) / (0.024 * sampleRate)));
    widthS_.setLength(rampSamples);
    balS_.setLength(rampSamples);
    driveS_.setLength(rampTicks);
    fadeStep_ = 1.0f / (0.004f * static_cast<float>(sampleRate));
    auto pole = [sampleRate](float hz) { return static_cast<float>(1.0 - std::exp(-2 * kPi * hz / sampleRate)); };
    retroBodyCoef_ = pole(350);
    retroPresenceCoef_ = pole(3400);
    combLpCoef_ = pole(6900);
    combHpCoef_ = pole(62);
    circuitLpCoef_ = pole(4250);
    circuitHpCoef_ = pole(115);
    corrCoef_ = static_cast<float>(1.0 - std::exp(-4.0 / (0.008 * sampleRate)));
    for (int i = 0; i < 2; ++i)
        antiAlias_[i].set(0.098f * sampleRate, (2.0f - (i ? 0.765367f : 1.847759f)) / 1.9f, sampleRate);
    modRoute_.fade.setLength(rampSamples);
    carRoute_.fade.setLength(rampSamples);
    for (auto& feed : feeds_)
        feed.gain.setLength(rampSamples);
    // The post-follower smoothing pole trims the rectifier's pitch-rate ripple (a fixed 2 ms, short enough to keep
    // the analyzer's few-millisecond response), and the tone split sits at 700 Hz.
    smCoef_ = 1.0f - static_cast<float>(std::exp(-1.0 / (0.002 * sampleRate)));
    sm2Coef_ = 1.0f - static_cast<float>(std::exp(-1.0 / (0.001 * sampleRate)));
    sibLpCoef_ = 1.0f - static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 15000.0 / sampleRate));
    toneFcCoef_ = 1.0f - static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 700.0 / sampleRate));
    // Hiss/Buzz discriminator gate (updated every 4th control tick: 1.45 ms at 44.1 kHz), 2 ms / 12 ms.
    const double hissDt = 4.0 * static_cast<double>(kControlFrames) / sampleRate;
    hissAttCoef_ = 1.0f - static_cast<float>(std::exp(-hissDt / 0.002));
    hissRelCoef_ = 1.0f - static_cast<float>(std::exp(-hissDt / 0.012));
    // Analog drift: two tiny, fixed pitch LFOs (0.37 Hz and a faster shimmer) rotated with quadrature oscillators
    // once per control tick (about 0.36 ms at 44.1 kHz).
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
    if (!vocalist_.prepare(static_cast<float>(sampleRate)))
        return false;
    onReset();
    return true;
}

void Vocoder::clearAudioState()
{
    for (float& ph : phase_)
        ph = 0.0f;
    for (float& ph : rankPhase_)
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
    sideTargetsDirty_ = true;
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
        vowel_[i] = 0.0f;
        detailMemory_[i] = 0.0f;
    }
    futHighsGain_ = 1.0f;
    vf11CompGain_ = 1.0f;
    vf11NoiseFilt_ = 0.0f;
    vf11NoiseState_ = 0x2545F491u;
    vf11Unvoiced_ = 0.0f;
    rackBody_ = chimeLast_ = 0;
    pinkB0_ = pinkB1_ = pinkB2_ = 0.0f;
    topPower_ = topVolume_ = 0;
    topMod_.clear();
    topCarrier_.clear();
    robot_ = {};
    if (engineMode_ == kVocalistMode)
        vocalist_.reset();
    if (engineMode_ == 3 || engineMode_ == kVocalistMode)
        tickCountdown_ = 0; // reconstruct the variable clock before the first sample on wake
    sideWrite_ = sideValid_ = sideTail_ = 0;
    sideBass_ = ensemble_ = 0;
    retroBody_ = retroPresence_ = directPower_ = 0;
    tail_ = 0;
    previousWet_ = switchFrom_ = switchFade_ = 0;
}

// Never carry power envelopes into an amplitude bank (or a delay into a lattice).
// Slew from the last wet sample while the new engine builds its first envelope.
void Vocoder::switchEngine()
{
    const float last = previousWet_;
    clearFilters();
    switchFrom_ = last;
    switchFade_ = 1;
    lastShift_ = lastSpread_ = 1e9f;
    tickCountdown_ = 0;
}

void Vocoder::upgradeState(uint8_t, double* values)
{
    // Version 1 used these two response knobs for the delay in Lex.
    if (values[paramIndex(kMode)] == 3 && values[paramIndex(kRoboStyle)] == 1)
    {
        values[paramIndex(kDelay)] = 4 + 18 * values[paramIndex(kSibFreq)];
        values[paramIndex(kReturn)] = 0.48 + 0.44 * values[paramIndex(kRelease)];
    }
}

void Vocoder::onReset()
{
    guide_.reset(unsigned(0.003 * sampleRate_ / kControlFrames + 0.5));
    std::fill_n(bends_, kVoices, 0.0f);
    padChord_ = static_cast<int>(valueOf(kPadChord) + 0.5f);
    spreadKeys();
    padGate_.setLength(static_cast<uint32_t>(sampleRate_ * 0.004));
    padGate_.snap(0);
    delayT_.snap(valueOf(kDelay));
    returnT_.snap(valueOf(kReturn));
    widthS_.snap(valueOf(kWidth));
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
    circuit_ = valueOf(kDelayVoice) >= 0.5f;
    glass_ = valueOf(kFutureVoice) >= 0.5f;
    detailT_.snap(valueOf(kDetail));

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
    settleFeeds();

    // Force every coefficient to be rebuilt.
    lastShift_ = lastSpread_ = lastSharp_ = lastTol_ = 1e9f;
    lastAttack_ = lastRelease_ = lastSibHz_ = lastCut_ = lastRes_ = lastTone_ = lastPitch_ = 1e9f;
    lastPitch2_ = lastPitch3_ = lastPitch4_ = lastPitch5_ = 1e9f;

    clearAudioState();
    tickCountdown_ = 0;
    controlTick();
    tickCountdown_ = kControlFrames;
}

// One pad can play a whole chord. The newest one brings it, and the others that are held fill the voices left over.
void Vocoder::spreadKeys()
{
    unsigned n = 0;
    const auto add = [&](int key, unsigned by) {
        if (n < kVoices && std::find(played_, played_ + n, key) == played_ + n)
            played_[n] = uint8_t(key), bentBy_[n++] = uint8_t(by);
    };
    const int lead = guide_.key();
    const bool chord = lead && padChord_ && liveInput();
    tones_ = 0;
    if (chord)
    {
        add(lead, 0);
        for (int above : kPadChords[padChord_])
            if (above)
                add(lead + above > 96 ? lead + above - 12 : lead + above, 0);
        tones_ = n;
    }
    for (unsigned i = chord; i < kVoices; ++i)
        if (const int key = guide_.key(i); chord && key)
            add(key, i);
        else if (!chord)
            played_[i] = uint8_t(key), bentBy_[i] = uint8_t(i);
    if (chord)
        std::fill(played_ + n, played_ + kVoices, 0);
}

// Pad notes belong to this performance. Keep the panel chord intact for
// effects, presets and return to the saved pitch in desktop hosts.
void Vocoder::updatePlayedNotes(bool first)
{
    spreadKeys();
    const bool held = guide_.key() != 0;
    padGate_.setTarget(held ? 1.0f : 0.0f);
    if (!held)
    {
        if (liveInput())
            return; // finish the release at the played pitch, including bend
        std::fill_n(bends_, kVoices, 0.0f);
    }
    const float lead = (held ? float(guide_.key()) : valueOf(kNote)) + valueOf(kFine) / 100;
    if (first && liveInput())
        pitchT_.snap(lead);
    else
        pitchT_.setTarget(lead);
    Ramp* extra[] = {&pitch2T_, &pitch3T_, &pitch4T_, &pitch5T_};
    const VocoderParam ids[] = {kNote2, kNote3, kNote4, kNote5};
    for (unsigned i = 0; i < 4; ++i)
        extra[i]->snap(held ? float(played_[i + 1]) : valueOf(ids[i]));
}

void Vocoder::onParamChanged(uint32_t index, double value)
{
    const auto id = param(index).id;
    if (guide_.key() && (id == kNote || id == kFine || (id >= kNote2 && id <= kNote5)))
    {
        if (id == kFine)
            pitchT_.setTarget(guide_.key() + static_cast<float>(value) / 100);
        return;
    }
    switch (param(index).id)
    {
    case kModSrc: setRoute(modRoute_, static_cast<int>(value + 0.5)); break;
    case kCarSrc: setRoute(carRoute_, static_cast<int>(value + 0.5)); break;
    case kShift: shiftT_.setTarget(static_cast<float>(value)); break;
    case kSpread: spreadT_.setTarget(static_cast<float>(value)); break;
    case kSharp: sharpT_.setTarget(static_cast<float>(value)); break;
    case kDelay: delayT_.setTarget(static_cast<float>(value)); break;
    case kReturn: returnT_.setTarget(static_cast<float>(value)); break;
    case kWidth: widthS_.setTarget(static_cast<float>(value)); break;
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
    case kDetail: detailT_.setTarget(static_cast<float>(value)); break;
    case kPadChord:
        padChord_ = static_cast<int>(value + 0.5);
        if (guide_.key())
            updatePlayedNotes(false);
        break;
    case kFutureVoice:
        if (glass_ != (value >= 0.5))
        {
            glass_ = value >= 0.5;
            if (engineMode_ == 1)
                switchEngine();
        }
        break;
    case kMode:
        if (engineMode_ != static_cast<int>(value + 0.5))
        {
            engineMode_ = static_cast<int>(value + 0.5);
            switchEngine();
        }
        break;
    case kRoboStyle:
        if (roboStyle_ != static_cast<int>(value + 0.5))
        {
            roboStyle_ = static_cast<int>(value + 0.5);
            if (engineMode_ == 3)
                switchEngine();
        }
        break;
    case kDelayVoice:
        if (circuit_ != (value >= 0.5))
        {
            circuit_ = value >= 0.5;
            if (engineMode_ == 3 && roboStyle_ == 1)
                switchEngine();
        }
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

// ---- Other tracks on the Aux inputs ----------------------------------------------------------------------------

// The track a feed should carry now: none while nothing listens, so the host need not wake or copy one.
uint32_t Vocoder::trackFor(int feed) const
{
    const Route& route = feed ? carRoute_ : modRoute_;
    const int aux = feed ? 4 : 3;
    if (feed && (engineMode_ == 3 || engineMode_ == kVocalistMode))
        return 0; // Droid, Lex and Daft make their own tone
    if (route.cur < aux)
        return 0; // the feed still fades out before it lets go
    const auto track = uint32_t(valueOf(feed ? kToneTrack : kVoiceTrack) + 0.5f);
    return track <= tracks_ ? track : 0;
}

uint32_t Vocoder::wantedTrack(uint32_t port)
{
    if (port < 1 || port > 2)
        return 0;
    Feed& feed = feeds_[port - 1];
    const uint32_t next = trackFor(int(port - 1));
    if (next == feed.asked)
        feed.gain.setTarget(1.0f);
    else if (!feed.asked || (feed.gain.settled() && feed.gain.value() == 0))
    {
        feed.asked = next;
        feed.gain.snap(0.0f);
        feed.gain.setTarget(1.0f);
    }
    else
        feed.gain.setTarget(0.0f);
    return feed.asked;
}

// Nothing sounds, so there is nothing to fade.
void Vocoder::settleFeeds()
{
    for (int i = 0; i < 2; ++i)
    {
        feeds_[i].asked = trackFor(i);
        feeds_[i].gain.snap(1.0f);
    }
}

Vocoder::Stereo Vocoder::take(Feed& feed, const Stereo& port, uint32_t from, uint32_t n)
{
    if (!port.l)
        return {};
    if (feed.gain.settled() && feed.gain.value() == 1.0f)
        return {port.l + from, port.r + from};
    for (uint32_t k = 0; k < n; ++k)
    {
        const float gain = feed.gain.fast();
        feed.faded[0][k] = port.l[from + k] * gain;
        feed.faded[1][k] = port.r[from + k] * gain;
    }
    return {feed.faded[0], feed.faded[1]};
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
    const bool retune = spread != lastSpread_ || sharp != lastSharp_ || tolerance != lastTol_;
    if (spread != lastSpread_)
    {
        const float w = 0.8f + 0.4f * spread;
        float lo = 159.0f * std::exp2(kBaseLog[1] * w);
        for (uint32_t i = 1; i < kBands; ++i)
        {
            const float hi = 159.0f * std::exp2(kBaseLog[i + 1] * w);
            bankHz_[i] = std::sqrt(lo * hi);
            lo = hi;
        }
    }

    // Sharp scales the high stage Q about the Moog channel widths: at 50 % Q is 7.8, giving the Moog 1/3-octave
    // bands; 0 % is half as selective and 100 % twice as selective. Band 0 stays the Moog low-pass.
    const float sharpScale = std::exp2(2.0f * (sharp - 0.5f));
    const float maxF = 0.42f * fs;
    const float shiftOct = shift / 12.0f;
    const float scatterOct = tolerance * 1.8f / 12.0f;       // +-1.8 semitones at Tolerance 1
    const float scatterGain = tolerance * 1.5f * 0.1660964f; // +-1.5 dB at Tolerance 1
    // Keep the two peaks together as Sharp rises. Fixed stagger at high Q splits
    // one vowel peak into two whistles.
    const float rootD = std::sqrt(1.0f + (kMoogDetune - 1.0f) / std::max(1.0f, sharpScale));
    const float invRootD = 1.0f / rootD;
    const float x = rootD - invRootD;
    retroNorm_ = x * x + 1.0f / (kMoogStageQ * kMoogStageQ * sharpScale * sharpScale);

    // Band 0: 2-pole Butterworth low-pass at 159 Hz (the Moog 50..159 Hz channel, with the 45 Hz system
    // high-pass below it). Its second vector stage is parked at maxF as a unity pass-through, so the whole
    // 16-lane bank keeps one code path; a high-cutoff 2-pole section is flat and nearly phase-free at 159 Hz.
    {
        if (retune)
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
        }
        const float fS = std::min(std::max(kLpfHz * std::exp2(shiftOct + kScatterPitchS[0] * scatterOct), 20.0f),
                                  maxF);
        const float gS = std::tan(kPi * fS / fs);
        bands_.syA1[0] = 1.0f / (1.0f + gS * (gS + kLpfK));
        bands_.syA2[0] = gS * bands_.syA1[0];
        bands_.syA3[0] = gS * bands_.syA2[0];
        bands_.syB1[0] = bands_.anB1[0];
        bands_.syB2[0] = bands_.anB2[0];
        bands_.syB3[0] = bands_.anB3[0];
        if (retune)
            bands_.gain[0] = kMakeup * kBand0Trim * std::exp2(kScatterGain[0] * scatterGain);
    }

    for (uint32_t i = 1; i < kBands; ++i)
    {
        const float fc = bankHz_[i];
        // Stage Q and stagger. With stage Q = 7.8 and detune d = 1.180814 the pair's -3 dB points sit on the
        // 1/3-octave band edges. The cascade's peak gain (raw stage output peak Q each) is Q^2 / (1 + (Q*x)^2),
        // x = sqrt(d) - 1/sqrt(d); scale each stage by its inverse square root for unit peak gain.
        const float qs = kMoogStageQ * sharpScale;
        const float k = 1.0f / qs;
        if (retune)
        {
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
            // Alternate the polarity of neighbouring synthesis bands: the band-passes are 180 degrees apart at a
            // shared crossover, so flipping every other one puts them in phase and removes the comb notch.
            const float polarity = (i & 1u) ? -1.0f : 1.0f;
            const float baseOct = std::log2(fc / 159.0f);
            const float tilt = std::exp2(kBankTilt * baseOct);
            bands_.gain[i] = polarity * kMakeup * tilt * kRetroTrim[i] * std::exp2(kScatterGain[i] * scatterGain) * kv4;
        }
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

void Vocoder::controlTick()
{
    sideTargetsDirty_ = true;
    // Hiss/Buzz discriminator gate every fourth control tick (about 1.45 ms at 44.1 kHz).
    if (engineMode_ == 0 && ++hissTick_ >= 4)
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
        // Bound long-running phase rotation error before deriving the
        // double-rate ensemble taps. Leave normal short rotations alone.
        auto stabilise = [](float& c, float& s) {
            const float error = 1 - c * c - s * s;
            if (std::fabs(error) > 0.01f)
            {
                c *= 1 + 0.5f * error;
                s *= 1 + 0.5f * error;
            }
        };
        stabilise(drift1C_, drift1S_);
        stabilise(drift2C_, drift2S_);
        driftPitch_ = 1.0f + 0.0031f * n1s + 0.0009f * n2s;
    }
    delayT_.fast();
    returnT_.fast();
    const float shift = shiftT_.fast();
    const float spread = spreadT_.fast();
    const float sharp = sharpT_.fast();
    const float tol = tolT_.fast();
    const float attack = attackT_.fast();
    const float release = releaseT_.fast();
    const float sibHzV = sibHzT_.fast();
    const float cutV = cutoffT_.fast();
    const float resV = resoT_.fast();
    const float toneV = toneT_.fast();
    const float note = pitchT_.fast();
    if (guide_.held())
    {
        float bend[kVoices];
        for (unsigned i = 0; i < kVoices; ++i)
            bend[i] = guide_.stepBend(i);
        for (unsigned i = 0; i < kVoices; ++i)
            bends_[i] = bend[bentBy_[i]];
    }
    const float pitch = note + bends_[0];
    const float detail = detailT_.fast();
    // Less output saturation in Future to keep the chord voices distinct.
    {
        const float d = driveS_.fast();
        outSatPre_ = (crystal() ? 0.98f : 1.15f) + 3.0f * d;
        outSatInv_ = 1.0f / outSatPre_;
        const float bias = engineMode_ == 2 ? 0.25f : engineMode_ == 4 ? 0.18f : engineMode_ == 0 ? 0.14f : 0;
        ladderBias_ = bias * (1 + 0.50f * d);
    }

    if (shift != lastShift_ || spread != lastSpread_ || sharp != lastSharp_ || tol != lastTol_)
    {
        // Compare with the last completed design, then latch the new keys.
        if (engineMode_ == 0)
            updateBankCoefficients(shift, spread, sharp, tol);
        else if (engineMode_ != 3 && engineMode_ != kVocalistMode)
            updateFutureBankCoefficients(shift, spread, sharp);
        lastShift_ = shift;
        lastSpread_ = spread;
        lastSharp_ = sharp;
        lastTol_ = tol;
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
        updateChordNotes(note);
    if (engineMode_ == 3)
    {
        updateRoboControl();
        return;
    }
    if (engineMode_ == kVocalistMode)
    {
        // Empty live keys release at the last played pitches. Fine follows
        // the whole pad chord, including a key that stops being the newest.
        const float fine = valueOf(kFine) / 100;
        float notes[Vocalist::voices]{};
        if (liveInput() || guide_.key())
        {
            for (unsigned i = 0; i < Vocalist::voices; ++i)
                if (const int key = played_[i])
                    notes[i] = key + fine;
        }
        else
        {
            notes[0] = valueOf(kNote) + fine;
            notes[1] = valueOf(kNote2);
            notes[2] = valueOf(kNote3);
            notes[3] = valueOf(kNote4);
            notes[4] = valueOf(kNote5);
        }
        vocalist_.tune(notes, bends_, unsigned(units::glideSeconds(valueOf(kGlide)) * sampleRate_ / kControlFrames + 0.5),
                       shift, gateT_.value());
        return;
    }
    // Keep the digital fundamental steady. Analogue chord notes wander
    // in different directions, with a common slow drift from the supply.
    const bool future = engineMode_ == 1;
    shimmer_ = detail * (0.84f + 0.38f * drift1S_);
    const float tuning = future ? 1.0f : engineMode_ == 2 ? 1 + tol * (driftPitch_ - 1) : driftPitch_;
    static constexpr float offsets[] = {0, -0.010f, 0.008f, -0.005f, 0.012f};
    for (uint32_t v = 0; v < (voiceCount_ > 1 ? kVoices : 1u); ++v)
    {
        const float motion = (v & 2) ? drift1S_ : drift1C_;
        const float wander = future || v == 0 ? 0 : (v & 1 ? -0.005f : 0.005f) * motion;
        oscStep_[v] = 0.5f * voiceInc_[v] * (tuning + (offsets[v] + wander) * tol);
        if (crystal() || engineMode_ == 4)
        {
            const float beat = future ? 0.0031f + 0.0008f * motion :
                               (0.0014f + tol * 0.004f + 0.0011f * detail) * (1 + 0.6f * motion);
            // The octave runs at 2x, the digital unison at the host rate.
            rankStep_[v] = oscStep_[v] * 2 * (1 + (v & 1 ? -beat : beat));
        }
    }
    if (engineMode_ == 0 && detailT_.value() > 0)
        updateClassicDetail();
    else if (engineMode_ != 0)
        updateDigitalControl();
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
    // Compare like units. The BP cascade has an unnormalised gain of ~23.
    sibEnvCtrl_ = std::sqrt(directPower_) * 0.7f / retroNorm_;
    float total = bands_.sm2[0] / retroNorm_;
    for (uint32_t i = 1; i < kBands; ++i)
        total += bands_.sm2[i];
    const float high = bands_.sm2[11] + bands_.sm2[12] + bands_.sm2[13] + bands_.sm2[14] + bands_.sm2[15] + sibEnvCtrl_;
    total += sibEnvCtrl_;
    const float ratio = high / (total + 0.0015f / retroNorm_);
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

void Vocoder::updateClassicDetail()
{
    // Bring out the mouth movement over low chords without brightening
    // the direct hiss. The tap is before the synthesis filters.
    static constexpr float focus[kBands] = {
        0.14f,0.04f,0,0,0.03f,0.13f,0.28f,0.45f,0.61f,0.78f,0.88f,0.93f,0.89f,0.71f,0.42f,0.17f
    };
    for (uint32_t i = 0; i < kBands; ++i)
        classicGain_[i] = bands_.gain[i] * articulate(i, bands_.sm2[i], focus[i]);
}

// ---- The band bank: one control segment of up to 16 frames -----------------------------------------------------
//
// Each band is a topology-preserving state-variable filter (band-pass output). On ARM the 16 bands run four lanes
// at a time: the analysis filters and their envelope followers fill a 16 x 16 gain scratch, then the synthesis
// filters read it. Coefficients and states stay in registers for the whole segment.

void Vocoder::processSegment(const float* mod, const float* carrier, float* wet, uint32_t n)
{
    const float* gains = detailT_.value() > 0 ? classicGain_ : bands_.gain;
#if defined(__ARM_NEON)
    const float32x4_t attv = vdupq_n_f32(attCoef_);
    const float32x4_t relv = vdupq_n_f32(relCoef_);
    const float32x4_t smv = vdupq_n_f32(smCoef_);
    const float32x4_t sm2v = vdupq_n_f32(sm2Coef_);
    const uint32x4_t zeroMask = vdupq_n_u32(0u);
    const uint32x4_t lpfMask = vld1q_u32(kLpfMask);
    const bool hold = hold_;

#if defined(__aarch64__)
    for (uint32_t b = 0; b < kBands; b += 4)
    {
        const auto mask = b == 0 ? lpfMask : zeroMask;
        BankSection analysisA(b, bands_.anA1, bands_.anA2, bands_.anA3, bands_.an1S1, bands_.an1S2);
        BankSection analysisB(b, bands_.anB1, bands_.anB2, bands_.anB3, bands_.anS1, bands_.anS2);
        BankSection synthesisA(b, bands_.syA1, bands_.syA2, bands_.syA3, bands_.sy1S1, bands_.sy1S2);
        BankSection synthesisB(b, bands_.syB1, bands_.syB2, bands_.syB3, bands_.syS1, bands_.syS2);
        const auto gg = vld1q_f32(gains + b);
        auto env = vld1q_f32(bands_.env + b);
        auto sm = vld1q_f32(bands_.sm + b), sm2 = vld1q_f32(bands_.sm2 + b);
        for (uint32_t k = 0; k < n; ++k)
        {
            const auto band = analysisB.run(analysisA.run(vdupq_n_f32(mod[k]), mask), mask);
            if (!hold)
            {
                const auto r = vabsq_f32(band);
                const auto gt = vcgtq_u32(vreinterpretq_u32_f32(r), vreinterpretq_u32_f32(env));
                env = vmlaq_f32(env, vbslq_f32(gt, attv, relv), vsubq_f32(r, env));
                sm = vmlaq_f32(sm, smv, vsubq_f32(env, sm));
                sm2 = vmlaq_f32(sm2, sm2v, vsubq_f32(sm, sm2));
            }
            const auto y = vmulq_f32(vdupq_n_f32(carrier[k]), vmulq_f32(sm2, gg));
            vst1q_f32(&envRow(k)[b], synthesisB.run(synthesisA.run(y, mask), mask));
        }
        analysisA.store(b, bands_.an1S1, bands_.an1S2);
        analysisB.store(b, bands_.anS1, bands_.anS2);
        synthesisA.store(b, bands_.sy1S1, bands_.sy1S2);
        synthesisB.store(b, bands_.syS1, bands_.syS2);
        vst1q_f32(bands_.env + b, env);
        vst1q_f32(bands_.sm + b, sm);
        vst1q_f32(bands_.sm2 + b, sm2);
    }
#else
    // Two loop bodies: group 0's lane 0 is the band-0 low-pass (output v2 selected with a lane mask), while
    // groups 1..3 are all band-pass (output v1, one scalar stage gain). Keeping them separate lets the three
    // band-pass-only groups avoid the mask and gain registers and the two selects per sample.
    // ARMv7 VMLA rounds its multiply before the add. This keeps the
    // two scalar roundings and the original low-pass accumulation order.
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
            float32x4_t v1 = vmlaq_f32(vmulq_f32(a1, p1), a2, v3);
            float32x4_t v2 = vmlaq_f32(vmlaq_f32(p2, a2, p1), a3, v3);
            p1 = vsubq_f32(vaddq_f32(v1, v1), p1);
            p2 = vsubq_f32(vaddq_f32(v2, v2), p2);
            const float32x4_t o1 = LPF ? vbslq_f32(sel, v2, v1) : v1;
            v3 = vsubq_f32(o1, q2);
            v1 = vmlaq_f32(vmulq_f32(b1, q1), b2, v3);
            v2 = vmlaq_f32(vmlaq_f32(q2, b2, q1), b3, v3);
            q1 = vsubq_f32(vaddq_f32(v1, v1), q1);
            q2 = vsubq_f32(vaddq_f32(v2, v2), q2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1;
            vst1q_f32(&envRow(k)[b], band);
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
        const float32x4_t gg = vld1q_f32(&gains[b]);
        if (hold)
        {
            for (uint32_t k = 0; k < n; ++k)
                vst1q_f32(&envRow(k)[b], vmulq_f32(sm2, gg));
            return;
        }
        float32x4_t env = vld1q_f32(&bands_.env[b]);
        float32x4_t sm = vld1q_f32(&bands_.sm[b]);
        for (uint32_t k = 0; k < n; ++k)
        {
            const float32x4_t r = vabsq_f32(vld1q_f32(&envRow(k)[b]));
            // env and r are both non-negative, so their IEEE bit patterns order like the floats:
            // an unsigned integer compare gives the one-instruction NEON mask.
            const uint32x4_t gt = vcgtq_u32(vreinterpretq_u32_f32(r), vreinterpretq_u32_f32(env));
            const float32x4_t c = vbslq_f32(gt, attv, relv);
            env = vmlaq_f32(env, c, vsubq_f32(r, env));
            // Fixed 2 ms pole, then a fixed 1 ms pole: trims the rectifier's ripple so the band gain is smooth.
            sm = vmlaq_f32(sm, smv, vsubq_f32(env, sm));
            sm2 = vmlaq_f32(sm2, sm2v, vsubq_f32(sm, sm2));
            vst1q_f32(&envRow(k)[b], vmulq_f32(sm2, gg));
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
            const float32x4_t vca = vld1q_f32(&envRow(k)[b]);
            const float32x4_t y = vmulq_f32(vdupq_n_f32(carrier[k]), vca);
            float32x4_t v3 = vsubq_f32(y, p2);
            float32x4_t v1 = vmlaq_f32(vmulq_f32(a1, p1), a2, v3);
            float32x4_t v2 = vmlaq_f32(vmlaq_f32(p2, a2, p1), a3, v3);
            p1 = vsubq_f32(vaddq_f32(v1, v1), p1);
            p2 = vsubq_f32(vaddq_f32(v2, v2), p2);
            const float32x4_t o1 = LPF ? vbslq_f32(sel, v2, v1) : v1;
            v3 = vsubq_f32(o1, q2);
            v1 = vmlaq_f32(vmulq_f32(b1, q1), b2, v3);
            v2 = vmlaq_f32(vmlaq_f32(q2, b2, q1), b3, v3);
            q1 = vsubq_f32(vaddq_f32(v1, v1), q1);
            q2 = vsubq_f32(vaddq_f32(v2, v2), q2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1;
            // Overwrite this group's scratch with its four band contributions; the 16 contributions are
            // summed once after all four groups (one horizontal reduction per frame instead of four).
            vst1q_f32(&envRow(k)[b], band);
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
#endif
    for (uint32_t k = 0; k < n; ++k)
    {
        const float32x4_t lo = vaddq_f32(vld1q_f32(&envRow(k)[0]), vld1q_f32(&envRow(k)[4]));
        const float32x4_t hi = vaddq_f32(vld1q_f32(&envRow(k)[8]), vld1q_f32(&envRow(k)[12]));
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
        const float g = gains[i];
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

// Chord voices 2..5 at control rate (see the declaration in vocoder.h for why this is separate).
void Vocoder::updateChordNotes(float pitch)
{
    const float pitch2 = pitch2T_.fast();
    const float pitch3 = pitch3T_.fast();
    const float pitch4 = pitch4T_.fast();
    const float pitch5 = pitch5T_.fast();
    gateT_.fast();
    // The default patch has all four extra voices off and settled.
    if (pitch2 <= 0.5f && pitch3 <= 0.5f && pitch4 <= 0.5f && pitch5 <= 0.5f && voiceCount_ == 1 &&
        pitch2T_.settled() && pitch3T_.settled() && pitch4T_.settled() && pitch5T_.settled())
        return;

    // A chord voice starts only when its MIDI note differs from the
    // base note. Recalculate its exponential when it starts or glides.
    auto chordVoice = [&](uint32_t v, float np, float& last) {
        const float note = v < tones_ ? pitch + float(played_[v] - played_[0]) : np;
        uint32_t on = 0;
        if (np > 0.5f && std::fabs(note - pitch) > 0.01f)
            on = 1;
        const bool starting = on && !voiceOn_[v];
        voiceOn_[v] = on;
        const float bent = note + bends_[v];
        if (bent != last || starting)
        {
            last = bent;
            if (on != 0)
            {
                const float f = 440.0f * std::exp2((bent - 69.0f) / 12.0f);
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
    static constexpr float inv[] = {1, 1, 0.5f, 1.0f/3, 0.25f, 0.2f};
    carrierScale_ = inv[voiceCount_];
}

void Vocoder::updateDigitalControl()
{
    updateFutureTargets();
    if (engineMode_ == 4 || hold_)
        return;
    const bool mam = engineMode_ == 2;
    const uint32_t count = mam ? 11 : 16;
    float total = 0, high = 0;
    for (uint32_t b = 0; b < count; ++b)
    {
        const float p = bands_.env[b];
        total += p;
        if (b >= (mam ? 8u : 11u))
            high += p;
    }
    if (mam)
    {
        // Level the modulator ahead of the analysis bank. Normalise by Q so
        // moving Sharp does not also change the compressor setting.
        const float rms = std::sqrt(total) / futureQ_;
        const float g = std::clamp(0.13f / (0.048f + rms), 0.48f, 1.85f);
        vf11CompGain_ += (g < vf11CompGain_ ? 0.095f : 0.009f) * (g - vf11CompGain_);
    }
    // Once noise has taken over, let the saw return at a lower threshold.
    // This avoids repeated hand-offs inside a single fricative.
    const float threshold = mam ? 0.29f - 0.105f * vf11Unvoiced_ : 0.24f;
    float target = std::clamp((high / (total + 1e-9f) - threshold) * (mam ? 5.2f : 3.8f), 0.0f, 1.0f);
    target = target * target * (3.0f - 2.0f * target);
    if (mam)
        vf11Unvoiced_ += (target > vf11Unvoiced_ ? 0.38f : 0.11f) * (target - vf11Unvoiced_);
    else
    {
        const float breath = 0.15f + 0.85f * target;
        const float rate = glass_ ? 0.3506f : breath > futHighsGain_ ? 0.31f : 0.074f;
        futHighsGain_ += rate * (breath - futHighsGain_);
    }
}

// A span ends at the next event or control tick. Within it, steps,
// waveform and voice membership are fixed. ARMv7 renders one oscillator
// at a time to keep phase local. Preserve the original addition order at
// every sample, including the modular octave between adjacent voices.
void Vocoder::generateVoice(uint32_t frames)
{
    const bool poly = voiceCount_ > 1;
#if !defined(__aarch64__)
    static_assert(kBands >= 3 && kTableSize == 256);
    float* const rawVoice = scratch_;
    float* const chimes = scratch_ + 2 * kSeg;
    // Fixed sizes avoid variable-length clears on full ticks and
    // on single-frame slices under dense automation.
    if (frames == kSeg)
    {
        std::fill_n(rawVoice, 2 * kSeg, 0.0f);
        if (crystal())
            std::fill_n(chimes, kSeg, 0.0f);
    }
    else if (frames == 1)
        rawVoice[0] = rawVoice[1] = chimes[0] = 0;
    else
    {
        std::fill_n(rawVoice, 2 * frames, 0.0f);
        if (crystal())
            std::fill_n(chimes, frames, 0.0f);
    }
    const float octave = 0.42f + 0.10f * detailT_.value();
    for (uint32_t v = 0; v < (poly ? kVoices : 1u); ++v)
    {
        if (v && !voiceOn_[v])
            continue;
        addOscillator(rawVoice, frames, wave_, phase_[v], oscStep_[v], 1.0f);
        if (engineMode_ == 4)
            addOscillator(rawVoice, frames, wave_, rankPhase_[v], rankStep_[v], octave);
        else if (crystal())
            addRank(chimes, frames, rankPhase_[v], rankStep_[v], shimmer_, chime_, overtones_);
    }
#endif

#if defined(__ARM_NEON) && !defined(__aarch64__)
    // Shift the 16-tap history by a pair in registers at each output
    // sample. Keep the same four partial sums and final reduction order.
    auto z0 = vld1q_f32(decZ_), z4 = vld1q_f32(decZ_ + 4);
    auto z8 = vld1q_f32(decZ_ + 8), z12 = vld1q_f32(decZ_ + 12);
#endif
    for (uint32_t k = 0; k < frames; ++k)
    {
#if defined(__aarch64__)
        // The wider register file can advance the independent oscillators
        // together. Keep their phase updates interleaved with the ladder.
        float chime = 0;
        if (crystal())
        {
            for (uint32_t v = 0; v < (poly ? kVoices : 1u); ++v)
            {
                if (poly && !voiceOn_[v])
                    continue;
                float& phase = rankPhase_[v];
                phase += rankStep_[v];
                if (phase >= 1)
                    phase -= 1;
                const float index = phase * kTableSize;
                const auto j = std::min(static_cast<uint32_t>(index), kTableSize - 1);
                chime += chime_[j] + (index - j) * (chime_[j + 1] - chime_[j]);
                if (shimmer_ > 0)
                    chime += shimmer_ * (overtones_[j] + (index - j) * (overtones_[j + 1] - overtones_[j]));
            }
        }
#else
        const float chime = crystal() ? chimes[k] : 0;
#endif
        float subOut[2];
        for (int sub = 0; sub < 2; ++sub)
        {
#if defined(__aarch64__)
            float mix = 0.0f;
            for (uint32_t v = 0; v < (poly ? kVoices : 1u); ++v)
            {
                if (poly && voiceOn_[v] == 0)
                    continue;
                const float halfInc = oscStep_[v];
                float& ph = phase_[v];
                ph += halfInc;
                if (ph >= 1.0f)
                    ph -= 1.0f;
                mix += oscSample(wave_, ph, halfInc);
                if (engineMode_ == 4)
                {
                    float& other = rankPhase_[v];
                    other += rankStep_[v];
                    if (other >= 1)
                        other -= 1;
                    mix += (0.42f + 0.10f * detailT_.value()) * oscSample(wave_, other, rankStep_[v]);
                }
            }
#else
            float mix = rawVoice[k * 2 + sub];
#endif
            if (crystal())
                mix = 0.69f * mix + (sub ? chime : 0.5f * (chimeLast_ + chime));
            const float raw = voiceLadder(poly ? mix * carrierScale_ : mix);
            const float s1 = sh1B0_ * raw + sh1B1_ * sh1X1_ - sh1A1_ * sh1Y1_;
            sh1X1_ = raw;
            sh1Y1_ = s1;
            const float s2 = sh2B0_ * s1 + sh2B1_ * sh2X1_ - sh2A1_ * sh2Y1_;
            sh2X1_ = s1;
            sh2Y1_ = s2;
            subOut[sub] = s2;
        }
        chimeLast_ = chime;
#if defined(__ARM_NEON)
#if !defined(__aarch64__)
        z12 = vextq_f32(z8, z12, 2);
        z8 = vextq_f32(z4, z8, 2);
        z4 = vextq_f32(z0, z4, 2);
        z0 = vcombine_f32(vrev64_f32(vld1_f32(subOut)), vget_low_f32(z0));
        float32x4_t a = vmulq_f32(vld1q_f32(decTaps_), z0);
        a = vmlaq_f32(a, vld1q_f32(decTaps_ + 4), z4);
        a = vmlaq_f32(a, vld1q_f32(decTaps_ + 8), z8);
        a = vmlaq_f32(a, vld1q_f32(decTaps_ + 12), z12);
#else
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
#endif
        float32x2_t p2 = vadd_f32(vget_low_f32(a), vget_high_f32(a));
        p2 = vpadd_f32(p2, p2);
        float acc = vget_lane_f32(p2, 0);
#else
        for (uint32_t j = kDecTaps - 1; j >= 2; --j)
            decZ_[j] = decZ_[j - 2];
        decZ_[0] = subOut[1];
        decZ_[1] = subOut[0];
        float acc = 0.0f;
        for (uint32_t j = 0; j < kDecTaps; ++j)
            acc += decTaps_[j] * decZ_[j];
#endif
        if (engineMode_ == 0)
        {
            // Feed the vowel range more harmonic energy without boosting the saw's
            // fundamental or changing the response to an external instrument.
            retroBody_ += retroBodyCoef_ * (acc - retroBody_);
            retroPresence_ += retroPresenceCoef_ * (acc - retroPresence_);
            acc = 0.78f * acc + 0.56f * (retroPresence_ - retroBody_) + 0.12f * retroBody_;
        }
        else if (engineMode_ == 2 || engineMode_ == 1)
        {
            // The rack favours a hard-edged VCO and a tight low end.
            // Future uses a brighter, more even bed of upper partials.
            retroBody_ += retroBodyCoef_ * (acc - retroBody_);
            retroPresence_ += retroPresenceCoef_ * (acc - retroPresence_);
            if (engineMode_ == 2)
                acc = (poly ? 0.80f : 1.0f) * (softSat(1.52f * acc - 0.74f * retroBody_) + 0.16f * (acc - retroPresence_));
            else if (glass_)
                acc += 0.27f * (acc - retroBody_) + 0.35f * (acc - retroPresence_);
            else
                acc += 0.20f * (retroPresence_ - retroBody_) + 0.09f * (acc - retroPresence_);
        }
        carBuf_[k] = acc * vlevelS_.fast();
    }
#if defined(__ARM_NEON) && !defined(__aarch64__)
    vst1q_f32(decZ_, z0);
    vst1q_f32(decZ_ + 4, z4);
    vst1q_f32(decZ_ + 8, z8);
    vst1q_f32(decZ_ + 12, z12);
#endif
}

void Vocoder::fillCarrier(const float* left, const float* right, const float* auxL, const float* auxR, uint32_t n)
{
    // On a fade away from the oscillator, advance its clocks through
    // the last crossfade sample only. External-only spans freeze them.
    const uint32_t voiced = carRoute_.cur == 0 ? n :
                            carRoute_.prev == 0 ? std::min(n, carRoute_.fade.remaining()) : 0;
    if (voiced)
        generateVoice(voiced);
    // Keep the per-sample path active through the last ramp sample.
    if (carRoute_.fade.settled() && balS_.settled())
    {
        if (carRoute_.cur)
            readSpan(carBuf_, carRoute_.cur - 1, left, right, auxL, auxR, 0, n);
        const bool blend = hissMode_ == 1;
        const float bal = balS_.value();
        std::fill_n(hissGainBuf_, n, blend ? 1.0f + bal : 1.0f);
        if (engineMode_ != 1 && hissMode_ == 2)
            std::fill_n(carBuf_, n, 0.0f);
        else if (blend && bal != 0.0f)
            for (uint32_t k = 0; k < n; ++k)
                carBuf_[k] *= 1.0f - 0.65f * bal;
        return;
    }
    for (uint32_t k = 0; k < n; ++k)
    {
        auto read = [&](int source) {
            return source == 0 ? carBuf_[k] :
                readInput(source - 1, left, right, auxL, auxR, k);
        };
        float car = read(carRoute_.cur);
        if (!carRoute_.fade.settled())
        {
            const float f = carRoute_.fade.next();
            const float prev = read(carRoute_.prev);
            car = prev + f * (car - prev);
        }
        const float bal = balS_.fast();
        const bool blend = hissMode_ == 1;
        hissGainBuf_[k] = blend ? 1.0f + bal : 1;
        carBuf_[k] = engineMode_ != 1 && hissMode_ == 2 ? 0 : car * (blend ? 1 - 0.65f * bal : 1);
    }
}

// Add the same signal in opposite polarity. The mono fold is the original vocal,
// and side energy never forces the centre into a limiter. Low notes stay centred.
void Vocoder::addStereo(float* left, float* right, uint32_t n)
{
    const bool circuit = engineMode_ == 3 && roboStyle_ == 1 && circuit_;
    const bool future = engineMode_ == 1;
    // The LFOs advance only at a control tick, even if automation
    // divides that tick into 16 calls. Keep smoothing at audio rate.
    if (sideTargetsDirty_)
    {
        const float fs = static_cast<float>(sampleRate_);
        sideTargets_.a = std::min(2045.0f, fs * (0.0072f + 0.0016f * drift1S_));
        sideTargets_.b = std::min(2045.0f, fs * (0.0136f + 0.0019f * drift1C_));
        sideTargets_.tail = static_cast<uint32_t>((crystal() ? 0.024f : 0.018f) * fs);
        if (crystal())
        {
            // The longer ensemble pair moves at twice the rate, in quadrature.
            sideTargets_.c = std::min(2045.0f, fs * (0.0168f + 0.0018f * drift1S_ * drift1C_));
            sideTargets_.d = std::min(2045.0f, fs * (0.0201f + 0.0011f * (drift1C_ * drift1C_ - drift1S_ * drift1S_)));
            sideTargets_.space = detailT_.value() * (0.45f - 0.65f * futHighsGain_);
        }
        sideTargetsDirty_ = false;
    }
    const auto& t = sideTargets_;
    // Keep all read heads local to the span. The line is shared, so each
    // write must still happen after the taps for that exact sample.
    float sideA = sideValid_ ? sideA_ : t.a, sideB = sideValid_ ? sideB_ : t.b;
    float sideC = sideValid_ ? sideC_ : t.c, sideD = sideValid_ ? sideD_ : t.d;
    float sideBass = sideBass_, ensemble = ensemble_;
    uint32_t sideWrite = sideWrite_, sideValid = sideValid_, sideTail = sideTail_;
    auto tap = [&](float delay) {
        const auto whole = static_cast<uint32_t>(delay);
        if (sideValid <= whole)
            return 0.0f;
        const uint32_t j = (sideWrite - whole) & 2047;
        const float x = sideLine_[j];
        return x + (delay - whole) * (sideLine_[(j - 1) & 2047] - x);
    };
    for (uint32_t i = 0; i < n; ++i)
    {
        const float mid = wetBuf_[i];
        sideBass += retroBodyCoef_ * (mid - sideBass);
        sideA += smCoef_ * (t.a - sideA);
        sideB += smCoef_ * (t.b - sideB);
        const float taps = tap(sideA) - tap(sideB);
        // Circuit retains the 0.2.0 gain order for sample-exact stereo recall.
        const float width = widthS_.fast();
        float spread;
        if (future && glass_)
            spread = width * (0.22f * taps + 0.54f * softSat(spectralSide_[i]));
        else if (future)
        {
            sideC += smCoef_ * (t.c - sideC);
            sideD += smCoef_ * (t.d - sideD);
            const float chorus = 0.32f * taps + 0.25f * (tap(sideC) - tap(sideD));
            ensemble += retroPresenceCoef_ * (chorus - ensemble);
            // Let sustained vowel harmonics bloom across the image,
            // keeping sharp consonant attacks close to the centre.
            spread = width * ((1 + t.space) * ensemble + 0.46f * softSat(spectralSide_[i]));
        }
        else
            spread = circuit ? (0.52f * width) * taps : width * (0.52f * taps);
        sideLine_[sideWrite] = mid - sideBass;
        sideWrite = (sideWrite + 1) & 2047;
        sideValid = std::min(2048u, sideValid + 1);
        if (std::fabs(mid - sideBass) > 1e-6f)
            sideTail = t.tail;
        else if (sideTail)
            --sideTail;
        // Leave reconstruction headroom. Round the side only when a
        // centre peak and a delayed transient arrive at the same time.
        const float room = 0.89f - std::fabs(mid);
        float side = spread;
        if (std::fabs(spread) > 0.6f * room)
        {
            const float over = std::fabs(spread) - 0.6f * room;
            side = std::copysign(room * (0.6f + 0.4f * over / (0.4f * room + over)), spread);
        }
        side *= sibBuf_[i];
        if (right)
        {
            left[i] += side;
            right[i] -= side;
        }
    }
    sideA_ = sideA;
    sideB_ = sideB;
    sideC_ = sideC;
    sideD_ = sideD;
    sideBass_ = sideBass;
    ensemble_ = ensemble;
    sideWrite_ = sideWrite;
    sideValid_ = sideValid;
    sideTail_ = sideTail;
}

void Vocoder::renderSpan(uint32_t from, uint32_t to, const float* inL, const float* inR, const Stereo& voicePort,
                         const Stereo& tonePort, float* outL, float* outR)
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

        const Stereo voice = take(feeds_[0], voicePort, pos, n), tone = take(feeds_[1], tonePort, pos, n);
        // Keep the common main stereo path inline.
        if (modRoute_.cur == 0 && modRoute_.fade.settled())
        {
            for (uint32_t k = 0; k < n; ++k)
                modBuf_[k] = 0.5f * (inL[pos + k] + inR[pos + k]);
        }
        else if (modRoute_.fade.settled())
            readSpan(modBuf_, modRoute_.cur, inL + pos, inR + pos, voice.l, voice.r, 0, n);
        else
        {
            for (uint32_t k = 0; k < n; ++k)
            {
                float mod = readInput(modRoute_.cur, inL + pos, inR + pos, voice.l, voice.r, k);
                if (!modRoute_.fade.settled())
                {
                    const float f = modRoute_.fade.next();
                    const float prev = readInput(modRoute_.prev, inL + pos, inR + pos, voice.l, voice.r, k);
                    mod = prev + f * (mod - prev);
                }
                modBuf_[k] = mod;
            }
        }
        // Keep the three serial high-pass stages in registers for this
        // span. Events and control ticks can only change them between spans.
        float modHpS1 = modHpS1_, modHpS2 = modHpS2_;
        float sib1S1 = sib1S1_, sib1S2 = sib1S2_, sib2S1 = sib2S1_, sib2S2 = sib2S2_;
        float sibLpT = sibLpT_, directPower = directPower_;
        for (uint32_t k = 0; k < n; ++k)
        {
            float mod = modBuf_[k];
            // 45 Hz rumble high-pass on the modulator (keeps mic-pre rumble out of the 50..159 Hz low band).
            {
                const float m3 = mod - modHpS2;
                const float m1 = hpA1_ * modHpS1 + hpA2_ * m3;
                const float m2 = modHpS2 + hpA2_ * modHpS1 + hpA3_ * m3;
                modHpS1 = 2.0f * m1 - modHpS1;
                modHpS2 = 2.0f * m2 - modHpS2;
                mod = mod - hpK_ * m1 - m2;
            }

            modBuf_[k] = engineMode_ == 2 ? mod * vf11CompGain_ : mod;
            if (engineMode_ == kVocalistMode || (engineMode_ == 3 && roboStyle_ == 1))
                continue;
            // The Moog vocoder's DIRECT high channel: the program above the split (default 5.08 kHz) added to the
            // output, two cascaded Butterworth high-passes (24 dB/oct) so only the sibilant region gets through.
            float h3 = mod - sib1S2;
            const float h1 = sib1A1_ * sib1S1 + sib1A2_ * h3;
            const float h2 = sib1S2 + sib1A2_ * sib1S1 + sib1A3_ * h3;
            sib1S1 = 2.0f * h1 - sib1S1;
            sib1S2 = 2.0f * h2 - sib1S2;
            const float hp1 = mod - sib1K_ * h1 - h2;
            h3 = hp1 - sib2S2;
            const float g1 = sib2A1_ * sib2S1 + sib2A2_ * h3;
            const float g2 = sib2S2 + sib2A2_ * sib2S1 + sib2A3_ * h3;
            sib2S1 = 2.0f * g1 - sib2S1;
            sib2S2 = 2.0f * g2 - sib2S2;
            const float hp2 = hp1 - sib2K_ * g1 - g2;
            sibLpT += sibLpCoef_ * (hp2 - sibLpT); // 15 kHz roof: Moog's 5080..15000 Hz DIRECT channel
            directPower += smCoef_ * (sibLpT * sibLpT - directPower);
            sibBuf_[k] = sibLpT * sibS_.fast();
        }
        modHpS1_ = modHpS1;
        modHpS2_ = modHpS2;
        sib1S1_ = sib1S1;
        sib1S2_ = sib1S2;
        sib2S1_ = sib2S1;
        sib2S2_ = sib2S2;
        sibLpT_ = sibLpT;
        directPower_ = directPower;
        float direct = 0;
        if (engineMode_ == 3 || engineMode_ == kVocalistMode)
        {
            if (engineMode_ == kVocalistMode)
                for (uint32_t k = 0; k < n; ++k)
                    wetBuf_[k] = vocalist_.process(modBuf_[k], ring_, hold_);
            else
                processRobo(n);
            // These voices have no analysis bank. Show recent output peaks
            // from left to right rather than unrelated filter levels.
            for (uint32_t k = 0; k < n; ++k)
                robot_.peak = std::max(robot_.peak, std::fabs(wetBuf_[k]));
            robot_.scopeFrames += n;
            if (tickCountdown_ == n && robot_.scopeFrames >= static_cast<uint32_t>(sampleRate_ * 0.018))
            {
                for (uint32_t j = 1; j < kBands; ++j)
                    robot_.scope[j - 1] = robot_.scope[j];
                robot_.scope[kBands - 1] = robot_.peak;
                robot_.scopeFrames = 0;
                robot_.peak = 0;
            }
        }
        else
        {
            fillCarrier(inL + pos, inR + pos, tone.l, tone.r, n);
            if (engineMode_ == 0)
            {
                if (hissMode_ != 0 && hissGate_ > 0)
                    addHissNoise(carBuf_, n);
                processSegment(modBuf_, carBuf_, wetBuf_, n);
            }
            else
                processSegmentFuture(modBuf_, carBuf_, wetBuf_, n);
            // The original fricative supplies the leading edge before the slower
            // noise discriminator opens. Buzz remains completely carrier-only.
            direct = engineMode_ == 0 ? (hissMode_ == 0 ? 0 :
                (hissMode_ == 2 ? hissGate_ : 1.1f + 1.6f * hissGate_)) :
                engineMode_ == 2 ? (hissMode_ == 0 ? 0 : 0.25f + 0.9f * vf11Unvoiced_) :
                engineMode_ == 4 ? (hissMode_ == 0 ? 0 : 0.68f) :
                glass_ ? 0.64f + 1.37f * futHighsGain_ : 0.48f + 1.24f * futHighsGain_;
        }

        float wetHpS1 = wetHpS1_, wetHpS2 = wetHpS2_;
        float toneLp = toneLp_, switchFade = switchFade_;
        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            float wet = wetBuf_[k];
            if (engineMode_ == 2)
            {
                // Drive the vowel range into the output stage and leave
                // the dry consonant attack clear of the extra coloration.
                rackBody_ += retroBodyCoef_ * (wet - rackBody_);
                const float body = std::clamp(rackBody_, -1.0f, 1.0f);
                wet += 0.22f * (wet - rackBody_) + 0.20f * body * body;
            }
            if (direct > 0)
                wet += sibBuf_[k] * direct * hissGainBuf_[k];
            // 45 Hz rumble high-pass on the wet path (Moog's 50 Hz bottom).
            {
                const float w3 = wet - wetHpS2;
                const float w1 = hpA1_ * wetHpS1 + hpA2_ * w3;
                const float w2 = wetHpS2 + hpA2_ * wetHpS1 + hpA3_ * w3;
                wetHpS1 = 2.0f * w1 - wetHpS1;
                wetHpS2 = 2.0f * w2 - wetHpS2;
                wet = wet - hpK_ * w1 - w2;
            }
            {
                // Rational tanh for the wet stage, unity small-signal gain: z*(27+z^2)/(27+9z^2).
                const float z = std::clamp(wet * outSatPre_, -3.0f, 3.0f);
                const float z2 = z * z;
                wet = z * (27.0f + z2) / (27.0f + 9.0f * z2) * outSatInv_;
            }
            toneLp += toneFcCoef_ * (wet - toneLp);
            wet = toneLowGain_ * toneLp + toneHighGain_ * (wet - toneLp);
            wet *= gainS_.fast();
            if (engineMode_ == 1)
                spectralSide_[k] *= gainS_.value() * (1.0f - std::max(0.0f, switchFade));
            // Unity slope into a soft knee. Leave the dry path bit-transparent.
            if (std::fabs(wet) > 0.66f)
            {
                const float over = std::fabs(wet) - 0.66f;
                wet = std::copysign(0.66f + 0.22f * over / (0.22f + over), wet);
            }
            if (switchFade > 0)
            {
                wet += switchFade * (switchFrom_ - wet);
                switchFade -= fadeStep_;
            }
            const float dryL = inL[i], dryR = inR[i]; // read before writing: the buffers may be shared
            const float mix = mixS_.fast();
            wetBuf_[k] = wet;
            sibBuf_[k] = mix; // scratch is free once DIRECT has been mixed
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
        wetHpS1_ = wetHpS1;
        wetHpS2_ = wetHpS2;
        toneLp_ = toneLp;
        switchFade_ = switchFade;
        previousWet_ = wetBuf_[n - 1];
        if (widthS_.value() > 0 || !widthS_.settled())
            addStereo(outL + pos, outR ? outR + pos : nullptr, n);
        if (widthS_.settled() && widthS_.value() == 0)
        {
            sideValid_ = sideTail_ = 0;
            sideBass_ = ensemble_ = 0;
        }
        // Keep speech analysis warm between hits, but never leak monitored
        // input (including the dry path) when the last pad is released.
        if (liveInput())
            for (uint32_t k = 0; k < n; ++k)
            {
                const float gain = padGate_.fast();
                outL[pos + k] *= gain;
                if (outR)
                    outR[pos + k] *= gain;
            }
        tickCountdown_ -= n;
        pos += n;
    }
}

void Vocoder::publishLevels()
{
    // Kept up to date while the screen is closed, so it opens on the right note.
    const uint8_t held = uint8_t(guide_.key());
    bool changed = held != heldNote_.load(std::memory_order_relaxed);
    if (changed)
        heldNote_.store(held, std::memory_order_relaxed);
    if (!screenOpen_.load(std::memory_order_relaxed))
        return;
    // Dispatch once for all sixteen meter taps. Preserve the exact
    // multiplication order before the square root and byte conversion.
    auto publish = [&](auto levelAt) {
        for (uint32_t i = 0; i < kBands; ++i)
        {
            float d = __builtin_sqrtf(levelAt(i));
            if (!(d >= 0.0f))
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
    };
    if (engineMode_ == 3 || engineMode_ == kVocalistMode)
        publish([&](uint32_t i) { return robot_.scope[i] * 2.0f; });
    else if (engineMode_ == 0)
        publish([&](uint32_t i) { return bands_.sm2[i] * (i ? retroNorm_ : 1.0f) * 7.0f; });
    else
    {
        const float scale = 7.0f / futureQ_;
        publish([&](uint32_t i) {
            return engineMode_ == 4 && i == 9 ? topVolume_ * 7.0f : fGate_[i] * (i ? scale : 7.0f);
        });
    }
    if (changed)
        screenChanged();
}

// ---- Process ---------------------------------------------------------------------------------------------------

// Only a silent block can sleep. Read the final envelope values here
// instead of reducing the same bank after every short automation span.
// Switching engines clears both the followers and the Robo tail counter.
bool Vocoder::quietEnough() const
{
    if (sideTail_ || tail_ || hissGate_ != 0 || (engineMode_ == kVocalistMode && vocalist_.active()))
        return false;
    if (engineMode_ == 0)
    {
        for (float level : bands_.sm2)
            if (level >= 1e-5f)
                return false;
    }
    else if (engineMode_ != 3 && engineMode_ != kVocalistMode)
    {
        // The power detector settles before the VCAs. Test both.
        if (directPower_ > 1e-10f)
            return false;
        float peak = topVolume_;
        for (float level : fGate_)
            peak = std::max(peak, level);
        if (peak > 1e-5f)
            return false;
    }
    return true;
}

clap_process_status Vocoder::onProcess(const clap_process_t* p)
{
    if (p->audio_inputs_count < 1 || p->audio_outputs_count < 1 || !p->audio_inputs[0].data32 ||
        !p->audio_outputs[0].data32 || p->audio_inputs[0].channel_count < 1 || p->audio_outputs[0].channel_count < 1 ||
        !p->audio_inputs[0].data32[0] || !p->audio_outputs[0].data32[0] ||
        (p->audio_outputs[0].channel_count > 1 && !p->audio_outputs[0].data32[1]))
        return CLAP_PROCESS_ERROR;
    Stereo ports[2];
    for (uint32_t i = 1; i < std::min(p->audio_inputs_count, 3u); ++i)
    {
        const auto& aux = p->audio_inputs[i];
        if (!aux.data32 || aux.channel_count < 1)
            continue;
        if (aux.channel_count > 1 && !aux.data32[1])
            return CLAP_PROCESS_ERROR;
        ports[i - 1] = {aux.data32[0], aux.data32[aux.channel_count > 1]};
    }
    // Without a host that feeds tracks there is one Aux, for the voice and the tone.
    if (!tracks_)
        ports[1] = ports[0];
    const Stereo &voice = ports[0], &tone = ports[1];
    const auto& in = p->audio_inputs[0];
    const auto& out = p->audio_outputs[0];
    const uint32_t frames = p->frames_count;
    if (frames == 0)
        return CLAP_PROCESS_CONTINUE;
    // renderSpan chunks arbitrary host blocks into at most kControlFrames samples.

    const float* inL = in.data32[0];
    const float* inR = in.channel_count > 1 ? in.data32[1] : inL;
    float* outL = out.data32[0];
    float* outR = out.channel_count > 1 ? out.data32[1] : nullptr;
    // Sleep needs only a threshold test. Check each distinct channel at
    // most once, stopping at the first active sample before any in-place write.
    auto silent = [frames](const float* channel) {
        for (uint32_t i = 0; i < frames; ++i)
            if (std::fabs(channel[i]) > 1.0e-6f)
                return false;
        return true;
    };
    const auto quiet = [&](const Stereo& aux) { return !aux.l || (silent(aux.l) && (aux.r == aux.l || silent(aux.r))); };
    const bool silentInput = silent(inL) && (inR == inL || silent(inR)) && quiet(voice) && (tone.l == voice.l || quiet(tone));

    // Resolve simultaneous chord edits together. An off per note and
    // a wildcard off must start the same release, on the same frame.
    bool changed = false, first = false;
    const auto handle = [&](const clap_event_header_t* e) {
        if (paramEvent(e) || inputSource_ == SIXTEEN_INPUT_TRACK)
            return;
        if (!changed)
            first = guide_.key() == 0;
        changed |= guide_.event(e);
    };
    const auto applyNotes = [&] {
        if (changed)
            updatePlayedNotes(first);
        changed = false;
    };
    // Idle: silent input and envelopes already down. Freeze everything (the oscillator phase too) and let the host
    // stop calling process. Both a host that keeps calling and one that sleeps from here sound identical on wake.
    if (silentInput && quietEnough() && switchFade_ <= 0)
    {
        for (uint32_t i = 0; i < frames; ++i)
        {
            outL[i] = 0.0f;
            if (outR)
                outR[i] = 0.0f;
        }
        slices(p, [](uint32_t, uint32_t) {}, handle);
        applyNotes();
        settleFeeds();
        padGate_.snap(guide_.key() ? 1.0f : 0.0f);
        clearFilters();
        publishLevels();
        return CLAP_PROCESS_SLEEP;
    }

    slices(p, [&](uint32_t from, uint32_t to) {
        applyNotes();
        // Anchor the pitch detector to the first audible frame. A zero
        // prefix can be a separate sleeping call or part of this one.
        if (engineMode_ == kVocalistMode && vocalist_.empty() && switchFade_ <= 0)
        {
            const uint32_t begin = from;
            while (from < to && std::fabs(inL[from]) <= 1e-6f && std::fabs(inR[from]) <= 1e-6f &&
                   (!voice.l || (std::fabs(voice.l[from]) <= 1e-6f && std::fabs(voice.r[from]) <= 1e-6f)))
            {
                outL[from] = 0;
                if (outR)
                    outR[from] = 0;
                ++from;
            }
            if (from != begin)
            {
                padGate_.snap(guide_.key() ? 1.0f : 0.0f);
                tickCountdown_ = 0;
            }
        }
        renderSpan(from, to, inL, inR, voice, tone, outL, outR);
    }, handle);
    applyNotes();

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
            // The tracks belong to the song. A voice that comes from one stays on it.
            double next[kParamCount];
            std::copy_n(kVocoderPresets[i].values, kParamCount, next);
            for (auto id : {kVoiceTrack, kToneTrack})
                next[paramIndex(id)] = value(paramIndex(id));
            if (next[paramIndex(kVoiceTrack)] > 0 && value(paramIndex(kModSrc)) >= 3)
                next[paramIndex(kModSrc)] = value(paramIndex(kModSrc));
            setAllFromMain(next);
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
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))
        return &kNotePorts;
    if (!std::strcmp(id, SIXTEEN_EXT_AUDIO_INPUT))
    {
        static const sixteen_plugin_audio_input_t input = {
            sizeof(sixteen_plugin_audio_input_t), SIXTEEN_AUDIO_INPUT_VERSION,
            [](const clap_plugin_t* p, uint32_t source) {
                static_cast<Vocoder*>(PluginBase::from(p))->inputSource_ = source;
            }};
        return &input;
    }
    if (!std::strcmp(id, SIXTEEN_EXT_TRACK_INPUT))
    {
        static const sixteen_plugin_track_input_t input = {
            sizeof(sixteen_plugin_track_input_t), SIXTEEN_TRACK_INPUT_VERSION,
            [](const clap_plugin_t* p, uint32_t count, uint32_t own) {
                auto* v = static_cast<Vocoder*>(PluginBase::from(p));
                v->tracks_ = std::min(count, 16u);
                v->ownTrack_ = own;
            },
            [](const clap_plugin_t* p, uint32_t port) {
                return static_cast<Vocoder*>(PluginBase::from(p))->wantedTrack(port);
            }};
        return &input;
    }
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN))
        return &VocoderScreen::kVersion2;
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN_V1))
        return &VocoderScreen::kVersion1;
    return nullptr;
}

} // namespace zilla
