// SPDX-License-Identifier: MIT
//
// How Zilla's parameters turn the value the host stores (usually 0..1) into what you hear and read. A parameter
// that is not a level or a choice stores 0..1 and maps it through a curve, so each encoder step changes it evenly
// by ear: the host steps the stored value in a straight line (SPEC 6, Parameters and the encoders).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace zilla::units
{

inline float gain(double db)
{
    return static_cast<float>(std::pow(10.0, db / 20.0));
}

// ---- Frequencies and times -------------------------------------------------------------------------------------

// Carrier low-pass cutoff: 0..1 -> 80 Hz .. 12 kHz, evenly in octaves.
inline double hz(double v)
{
    return 80.0 * std::pow(150.0, v);
}
inline double hzToValue(double f)
{
    const double c = f < 80.0 ? 80.0 : f > 12000.0 ? 12000.0 : f;
    return std::log(c / 80.0) / std::log(150.0);
}

// Envelope follower attack: 0..1 -> 1 ms .. 50 ms (the Moog 16-channel vocoder's analyzer response is a few ms;
// 6 ms is the default).
inline double attackSeconds(double v)
{
    return 0.001 * std::pow(50.0, v);
}
// Envelope follower release: 0..1 -> 5 ms .. 1 s; the default (value 0.23) is about 16 ms, still the Moog's
// fast analyzer response, a shade tighter on consonants than the older 20 ms default.
inline double releaseSeconds(double v)
{
    return 0.005 * std::pow(200.0, v);
}
// Sibilance (DIRECT high channel) corner: 0..1 -> 2 kHz .. 12 kHz; 5.08 kHz is the Moog channel's split.
inline double sibilanceHz(double v)
{
    return 2000.0 * std::pow(6.0, v);
}
// Carrier voice glide: 0..1 -> 0 .. 500 ms.
inline double glideSeconds(double v)
{
    return 0.5 * v;
}

// ---- Value text ------------------------------------------------------------------------------------------------

inline void hzText(double v, char* out, uint32_t size)
{
    const double f = hz(v);
    if (f >= 1000)
        std::snprintf(out, size, "%.2f kHz", f / 1000);
    else
        std::snprintf(out, size, "%.0f Hz", f);
}

inline void attackText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%.1f ms", attackSeconds(v) * 1000);
}
inline void releaseText(double v, char* out, uint32_t size)
{
    const double ms = releaseSeconds(v) * 1000;
    if (ms < 1000)
        std::snprintf(out, size, "%.0f ms", ms);
    else
        std::snprintf(out, size, "%.2f s", ms / 1000);
}
inline void sibilanceText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%.2f kHz", sibilanceHz(v) / 1000);
}
inline void glideText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%.0f ms", glideSeconds(v) * 1000);
}
inline void semitoneText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%+.1f st", v);
}
inline void centsText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%+.0f ct", v);
}
inline void percentText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%.0f %%", v * 100);
}
inline void dbText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%.1f dB", v);
}
// Tone: 0..1 -> -6 dB (dark) .. +6 dB (bright), 0.5 flat.
inline void toneText(double v, char* out, uint32_t size)
{
    std::snprintf(out, size, "%+.1f dB", (v - 0.5) * 12.0);
}

inline const char* noteName(int midi, char* out, uint32_t size)
{
    static const char* const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int m = midi < 0 ? 0 : midi > 127 ? 127 : midi;
    std::snprintf(out, size, "%s%d", names[m % 12], m / 12 - 1);
    return out;
}
inline void noteText(double v, char* out, uint32_t size)
{
    char name[16];
    noteName(static_cast<int>(std::lround(v)), name, sizeof name);
    const double f = 440.0 * std::pow(2.0, (v - 69.0) / 12.0);
    std::snprintf(out, size, "%s (%.1f Hz)", name, f);
}

// ---- Text typed by the user: a number, then an optional unit --------------------------------------------------

inline const char* skipSpaces(const char* s)
{
    while (*s == ' ')
        ++s;
    return s;
}
inline bool number(const char* text, double& value, const char*& rest)
{
    char* end = nullptr;
    value = std::strtod(text, &end);
    rest = skipSpaces(end);
    return end != text && std::isfinite(value);
}
inline bool percentFromText(const char* text, double* out)
{
    double p;
    const char* unit;
    if (! number(text, p, unit))
        return false;
    *out = p / 100;
    return true;
}
inline bool hzFromText(const char* text, double* out)
{
    double f;
    const char* unit;
    if (! number(text, f, unit))
        return false;
    if (*unit == 'k' || *unit == 'K')
        f *= 1000;
    *out = hzToValue(f);
    return true;
}
inline bool timeInSecondsFromText(const char* text, double& seconds)
{
    double t;
    const char* unit;
    if (! number(text, t, unit))
        return false;
    const bool inSeconds = (unit[0] == 's' || unit[0] == 'S');
    seconds = inSeconds ? t : t / 1000; // a bare number is milliseconds
    return true;
}
// Inverts a monotonic mapping by bisection (short; runs on the main thread only).
template <class Map> bool invertTime(double target, Map map, double& out)
{
    double a = 0.0, b = 1.0;
    if (target < map(a))
        target = map(a);
    if (target > map(b))
        target = map(b);
    for (int i = 0; i < 32; ++i)
    {
        const double m = 0.5 * (a + b);
        if (map(m) < target)
            a = m;
        else
            b = m;
    }
    out = 0.5 * (a + b);
    return true;
}
inline bool attackFromText(const char* text, double* out)
{
    double s;
    if (! timeInSecondsFromText(text, s))
        return false;
    return invertTime(s, attackSeconds, *out);
}
inline bool releaseFromText(const char* text, double* out)
{
    double s;
    if (! timeInSecondsFromText(text, s))
        return false;
    return invertTime(s, releaseSeconds, *out);
}
inline bool sibilanceFromText(const char* text, double* out)
{
    double f;
    const char* unit;
    if (! number(text, f, unit))
        return false;
    if (*unit != 'k' && *unit != 'K')
        f /= 1000; // a bare number is kHz here, as the text shows
    const double c = f < 2.0 ? 2.0 : f > 12.0 ? 12.0 : f;
    *out = std::log(c / 2.0) / std::log(6.0);
    return true;
}
inline bool glideFromText(const char* text, double* out)
{
    double s;
    if (! timeInSecondsFromText(text, s))
        return false;
    *out = s / 0.5;
    return true;
}
// A note name such as "C3", "F#2" or "Bb4", or a MIDI note number.
inline bool noteFromText(const char* text, double* out)
{
    const char* s = skipSpaces(text);
    static const int base[7] = {9, 11, 0, 2, 4, 5, 7}; // A=0 .. G
    const char letter = s[0];
    if ((letter >= 'A' && letter <= 'G') || (letter >= 'a' && letter <= 'g'))
    {
        const bool lower = letter >= 'a';
        const char up = lower ? static_cast<char>(letter - 'a' + 'A') : letter;
        if (up < 'A' || up > 'G')
            return false;
        int idx = up - 'A'; // A B C D E F G
        int semis = idx == 0 ? 9 : idx == 1 ? 11 : idx - 2; // A=9, B=11, C=0, D=2, E=4, F=5, G=7
        (void) base;
        ++s;
        if (*s == '#')
        {
            ++semis;
            ++s;
        }
        else if (*s == 'b')
        {
            --semis;
            ++s;
        }
        char* end = nullptr;
        const long octave = std::strtol(s, &end, 10);
        if (end == s)
            return false;
        const int midi = (static_cast<int>(octave) + 1) * 12 + semis;
        *out = midi < 0 ? 0 : midi > 127 ? 127 : midi;
        return true;
    }
    double v;
    const char* rest;
    if (! number(text, v, rest))
        return false;
    *out = v;
    return true;
}

} // namespace zilla::units
