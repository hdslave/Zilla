// SPDX-License-Identifier: MIT
#pragma once

#include "dsp.h"
#include <clap/clap.h>
#include <memory>

namespace zilla
{
// The pitch guide is separate from the saved keyboard. It survives quiet
// gaps between words, but never edits a parameter or enters a saved patch.
class PitchGuide
{
  public:
    bool event(const clap_event_header_t* e);
    void reset(unsigned bendTicks);
    bool held() const { return count_ != 0; }
    float stepBend(unsigned i)
    {
        return i < count_ ? notes_[count_ - 1 - i].bend.fast() : 0;
    }
    // Match releases on the actual MIDI key even when the pitch is
    // limited to the instrument's supported register.
    int key(unsigned i = 0) const
    {
        return i < count_ ? std::clamp<int>(notes_[count_ - 1 - i].key, 24, 96) : 0;
    }

  private:
    struct Note
    {
        int32_t id;
        int16_t channel, key;
        Ramp bend;
        bool pedal = false; // its key is up and the sustain pedal holds it
        bool matches(int32_t otherId, int16_t otherChannel, int16_t otherKey) const;
    };
    void bend(int32_t id, int16_t channel, int16_t key, float semitones);
    float channelBend_[16]{};
    unsigned bendTicks_ = 1;
    // Pads, steps and a keyboard reach one track on different channels, so the pedal holds them all.
    bool lift();
    static constexpr unsigned kVoices = 5;
    Note notes_[32]{};
    unsigned count_ = 0;
    bool pedal_ = false;
};

class Vocalist
{
  public:
    static constexpr unsigned voices = 5;
    static constexpr unsigned ringSize = 4096;
    bool prepare(float rate);
    void reset();
    void tune(const float (&notes)[voices], const float (&bends)[voices], unsigned glideTicks, float shift, float gate);
    float process(float input, float (&ring)[ringSize], bool hold);
    bool empty() const { return state_.valid == 0; }
    bool active() const { return state_.tail != 0; }

  private:
    void analyse(float sample);
    void nextMark();
    void beginResume(const float* ring);
    float tap(const float* ring, float delay) const;
    float edgeTap(const float* ring, float delay) const;
    struct Grain
    {
        float age = 0, span = 0, interval = 0, fraction = 0;
    };
    struct Voice
    {
        Ramp note, level;
        Grain current, next;
        float phase = 0, step = 0, pitch = -1, target = 0;
        unsigned slot = 0;
    };
    struct State
    {
        Voice voice[voices];
        unsigned used = 0;
        float chord[voices]{};
        SvfState low[2];
        unsigned write = 0, valid = 0, tail = 0;
        bool held = false;
        unsigned fade = 0, resume = 0, cycle = 0;
        unsigned divider = 0, cursor = 0, lag = 0, filled = 0;
        float interval = 0, position = 0;
        float mark = 0, polarity = 0, period = 0, confidence = 0, voiced = 0, blend = 0;
        unsigned weak = 0;
        float broadband = 0, lowPower = 0;
        float natural = 0, shifted = 0, dc = 0, trim = 1, compensation = 1;
        float power = 0, gain = 0, formant = 1, shift = 0, threshold = 0;
    } state_;
    // A scan reads up to 48 + 79 samples. Mirror the first 128 so
    // each scan is contiguous across a wrap. filled excludes old data.
    float history_[256 + 128]{}, score_[80]{}, lowFraction_[256]{};
    // At the unit rate use Robo's existing buffer. Only higher-rate hosts
    // need more history for two full windows at the bottom of the keyboard.
    std::unique_ptr<float[]> extended_;
    unsigned mask_ = ringSize - 1;
    SvfTuning filter_[2];
    float rate_ = 44100, smooth_ = 0, match_ = 0, dc_ = 0;
    unsigned stride_ = 11, delay_ = 706, fadeFrames_ = 0;
    float fadeStep_ = 0, edge_ = 0, edgeStep_ = 0;
};
} // namespace zilla
