// SPDX-License-Identifier: MIT
#pragma once

#include <clap/id.h>

#include <cstdint>

namespace zilla
{

// Stable parameter IDs. The remote-control pages separately define their encoder order.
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
    kRoboStyle,
    kWidth,
    kDelay,
    kReturn,
    kDelayVoice,
    kFutureVoice,
    kDetail,
    kVoiceTrack, // which track feeds the voice's Aux, and which one the tone's. 0: none
    kToneTrack,
    kPadChord // what one pad plays on a live track, from kPadChords. 0: its own note
};
constexpr int kVocalistMode = 5;
constexpr uint32_t kParamCount = kPadChord;
// Semitones above the pad.
constexpr int8_t kPadChords[][3] = {{}, {12}, {7}, {5, 7}, {3, 7}, {4, 7}, {3, 7, 10}, {4, 7, 11}};
constexpr int kPadChordCount = sizeof kPadChords / sizeof *kPadChords;
inline uint32_t paramIndex(VocoderParam id)
{
    return id - 1;
}

} // namespace zilla
