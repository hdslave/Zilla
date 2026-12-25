// SPDX-License-Identifier: MIT
//
// Which controls make a difference to the sound right now. The panel grays out the others and prints the reason, and
// testControlState() in tests/plugin_test.cpp moves every parameter in every engine to hold this table to the audio.
// A grayed control stays editable (SPEC 9, Taps), so it can be set up before the change that wakes it.
#pragma once

#include "params.h"

#include <initializer_list>

namespace zilla
{

enum Engine : uint8_t { Classic, Crystalline, Intergalactic, Droid, Clockwork, Daft, Lex, EngineCount };

// The saved Mode, with the two Robo styles told apart. values are in parameter order.
inline Engine engineOf(const double* values)
{
    const int mode = int(values[kMode - 1] + 0.5);
    return mode == Droid && values[kRoboStyle - 1] >= 0.5 ? Lex : Engine(mode);
}

namespace control
{
template <class... Ids> constexpr uint64_t set(Ids... ids)
{
    return (... | (uint64_t(1) << ids));
}
constexpr uint64_t chord = set(kNote2, kNote3, kNote4, kNote5);
constexpr uint64_t synth = chord | set(kPadChord, kWave, kNote, kFine, kCutoff, kResonance, kGlide, kLevel);
constexpr uint64_t comb = set(kDelay, kReturn, kDelayVoice);
constexpr uint64_t consonants = set(kSibilance, kSibFreq, kHissMode, kBalance);

// Parameters an engine never reads.
constexpr uint64_t unused[EngineCount] = {
    comb | set(kGate, kRoboStyle, kFutureVoice),
    comb | set(kRoboStyle),
    comb | set(kRoboStyle, kFutureVoice),
    comb | chord | set(kPadChord, kCarSrc, kSpread, kWave, kCutoff, kResonance, kLevel, kTolerance, kHissMode, kBalance, kFutureVoice),
    comb | set(kRoboStyle, kFutureVoice),
    comb | consonants | set(kCarSrc, kSpread, kSharp, kAttack, kRelease, kWave, kCutoff, kResonance, kLevel, kTolerance,
                            kRoboStyle, kFutureVoice, kDetail),
    synth | consonants | set(kCarSrc, kShift, kSpread, kSharp, kAttack, kRelease, kTolerance, kGate, kFutureVoice, kDetail)};

// Parameters that only shape what Hold has frozen.
constexpr uint64_t frozen[EngineCount] = {
    set(kAttack, kRelease),
    set(kAttack, kRelease, kGate),
    set(kAttack, kRelease, kGate, kDetail),
    set(kAttack, kRelease, kGate, kSharp),
    set(kAttack, kRelease, kGate),
    set(kModSrc, kGate),
    set(kModSrc, kDelay, kReturn)};

constexpr const char* absent[EngineCount] = {"NOT IN CLASSIC 16", "NOT IN FUTURE", "NOT IN INTERGALACTIC", "NOT IN DROID",
                                             "NOT IN CLOCKWORK", "NOT IN DAFT", "NOT IN LEX"};
} // namespace control

// Null while the parameter is live, otherwise the few words the panel prints under the grayed control.
inline const char* inactiveReason(VocoderParam id, const double* values, bool liveInput)
{
    using namespace control;
    const auto in = [id](uint64_t ids) { return (ids >> id & 1) != 0; };
    const auto at = [values](VocoderParam p) { return values[p - 1]; };
    // A track number matters while its Aux is in use.
    if (id == kVoiceTrack)
        return at(kModSrc) < 3 ? "NOT ON A TRACK" : inactiveReason(kModSrc, values, liveInput);
    if (id == kToneTrack)
        return at(kCarSrc) < 4 ? "NOT ON A TRACK" : inactiveReason(kCarSrc, values, liveInput);
    const Engine engine = engineOf(values);
    if (in(unused[engine]))
        return absent[engine];
    if (in(set(kMix, kMode, kRoboStyle, kFutureVoice, kDelayVoice)))
        return nullptr; // the wet level itself, and the choice of voice
    if (at(kMix) <= 0)
        return "MIX IS 0%";

    const bool bank = engine != Droid && engine != Daft && engine != Lex;
    const int hiss = int(at(kHissMode) + 0.5);
    if (bank && engine != Crystalline)
    {
        if (hiss == 0 && in(set(kSibilance, kSibFreq, kBalance)))
            return "BUZZ ONLY";
        // Hiss takes the carrier away. Clockwork then passes just its direct high channel.
        if (hiss == 2 && (in(synth | set(kCarSrc, kBalance)) ||
                          (engine == Clockwork && in(set(kShift, kSpread, kSharp, kAttack, kRelease, kHold, kTolerance,
                                                       kGate, kDetail)))))
            return "HISS ONLY";
    }
    if (engine == Crystalline)
    {
        if (id == kBalance && hiss != 1)
            return "NEEDS HISS+BUZZ";
        if (id == kHissMode && at(kBalance) == 0)
            return "BALANCE IS 0";
    }
    if (bank && at(kCarSrc) >= 0.5 && (in(synth) || (engine == Crystalline && id == kTolerance)))
        return "SYNTH IS OFF";
    if (at(kHold) >= 0.5 && (in(frozen[engine]) ||
                             (engine == Crystalline && id == kDetail && at(kFutureVoice) >= 0.5)))
        return "HOLD IS ON";
    if (liveInput && in(chord | set(kNote)))
        return "PADS PLAY IT";
    if (id == kPadChord && !liveInput)
        return "NEEDS THE PADS";
    if (engine == Crystalline && id == kTolerance && !liveInput)
    {
        bool harmony = false;
        for (auto note : {kNote2, kNote3, kNote4, kNote5})
            harmony = harmony || (at(note) >= 0.5 && at(note) != at(kNote));
        if (!harmony)
            return "NEEDS A CHORD";
    }
    if (id == kSibFreq && at(kSibilance) <= 0 && engine != Classic)
        return "SIBILANCE IS 0";
    return nullptr;
}

} // namespace zilla
