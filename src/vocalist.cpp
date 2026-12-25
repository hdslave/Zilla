// SPDX-License-Identifier: MIT
#include "vocalist.h"
#include <iterator>
#if defined(__ARM_NEON) && defined(__arm__)
#include <arm_neon.h>
#endif

namespace zilla
{
static float smoothStep(float t)
{
    return t * t * (3 - 2 * t);
}

void PitchGuide::reset(unsigned bendTicks)
{
    count_ = 0;
    pedal_ = false;
    bendTicks_ = bendTicks;
    std::fill(std::begin(channelBend_), std::end(channelBend_), 0.0f);
}

bool PitchGuide::Note::matches(int32_t otherId, int16_t otherChannel, int16_t otherKey) const
{
    return (otherId == -1 || id == otherId) && (otherChannel == -1 || channel == otherChannel) &&
           (otherKey == -1 || key == otherKey);
}

void PitchGuide::bend(int32_t id, int16_t channel, int16_t key, float semitones)
{
    // DriftOS sends the strip and MIDI IN as channel-wide tuning. Remember
    // the value for the next pad as well as applying it to the held chord.
    if (id == -1 && key == -1)
    {
        if (channel == -1)
            std::fill(std::begin(channelBend_), std::end(channelBend_), semitones);
        else
            channelBend_[channel] = semitones;
    }
    for (unsigned i = 0; i < count_; ++i)
        if (notes_[i].matches(id, channel, key))
            notes_[i].bend.setTarget(semitones);
}

// The pedal comes up: what only it held ends.
bool PitchGuide::lift()
{
    pedal_ = false;
    const unsigned before = count_;
    count_ = std::remove_if(notes_, notes_ + count_, [](const Note& n) { return n.pedal; }) - notes_;
    return count_ != before;
}

bool PitchGuide::event(const clap_event_header_t* e)
{
    if (e->space_id != CLAP_CORE_EVENT_SPACE_ID)
        return false;
    // Tuning changes the sounding clocks at the next control tick. It
    // does not change the note stack or trigger a new pad attack.
    if (e->type == CLAP_EVENT_NOTE_EXPRESSION && e->size >= sizeof(clap_event_note_expression_t))
    {
        const auto& n = *reinterpret_cast<const clap_event_note_expression_t*>(e);
        if (n.expression_id == CLAP_NOTE_EXPRESSION_TUNING && (n.port_index == 0 || n.port_index == -1) &&
            n.channel >= -1 && n.channel < 16 && n.key >= -1 && n.key <= 127 && n.note_id >= -1 &&
            std::isfinite(n.value))
            bend(n.note_id, n.channel, n.key, float(std::clamp(n.value, -120.0, 120.0)));
        return false;
    }
    Note note{-1, -1, -1, {}};
    bool on = false, up = false; // up: a key that the pedal may hold
    if (e->type == CLAP_EVENT_MIDI && e->size >= sizeof(clap_event_midi_t))
    {
        const auto& m = *reinterpret_cast<const clap_event_midi_t*>(e);
        if (m.port_index != 0)
            return false;
        note.channel = m.data[0] & 15;
        const int type = m.data[0] & 0xf0;
        if (type == 0xe0)
        {
            const int value = (m.data[1] & 127) | ((m.data[2] & 127) << 7);
            bend(-1, note.channel, -1, (value - 8192) / 4096.0f); // MIDI wheel range: two semitones
            return false;
        }
        if (type == 0x90 || type == 0x80)
        {
            note.key = m.data[1];
            on = type == 0x90 && m.data[2] != 0;
            up = !on;
        }
        else if (type == 0xb0 && (m.data[1] == 64 || m.data[1] == 121)) // sustain pedal, reset all controllers
        {
            if (m.data[1] == 121 || m.data[2] < 64)
                return lift();
            pedal_ = true;
            return false;
        }
        else if (type != 0xb0 || (m.data[1] != 120 && m.data[1] != 123))
            return false;
    }
    else if ((e->type == CLAP_EVENT_NOTE_ON || e->type == CLAP_EVENT_NOTE_OFF ||
              e->type == CLAP_EVENT_NOTE_CHOKE) && e->size >= sizeof(clap_event_note_t))
    {
        const auto& n = *reinterpret_cast<const clap_event_note_t*>(e);
        on = e->type == CLAP_EVENT_NOTE_ON;
        if (n.port_index != 0 && (on || n.port_index != -1))
            return false;
        note = {n.note_id, n.channel, n.key, {}};
        // A release that names no key is a stop. It ends what the pedal holds too.
        up = e->type == CLAP_EVENT_NOTE_OFF && (n.key != -1 || n.note_id != -1);
    }
    else
        return false;

    if (on)
    {
        if (note.key < 0 || note.key > 127 || note.channel < 0 || note.channel > 15)
            return false;
        // A key played again replaces the note the pedal kept. With every voice in use, the pedal's oldest note makes
        // way before one whose key is down.
        const auto drop = [&](auto gone) {
            Note* const end = notes_ + count_;
            Note* const old = std::find_if(notes_, end, gone);
            if (old == end)
                return false;
            std::move(old + 1, end, old);
            --count_;
            return true;
        };
        drop([&](const Note& n) { return n.pedal && n.key == note.key; });
        while (count_ >= kVoices && drop([](const Note& n) { return n.pedal; })) {}
        if (count_ == std::size(notes_))
        {
            std::move(notes_ + 1, notes_ + count_, notes_);
            --count_;
        }
        note.bend.setLength(bendTicks_);
        note.bend.snap(channelBend_[note.channel]);
        notes_[count_++] = note;
    }
    else
    {
        auto matches = [&](const Note& held) {
            return held.matches(note.id, note.channel, note.key);
        };
        if (up && pedal_)
        {
            for (unsigned i = 0; i < count_; ++i)
                notes_[i].pedal |= matches(notes_[i]);
            return false;
        }
        count_ = std::remove_if(notes_, notes_ + count_, matches) - notes_;
    }
    return true;
}

bool Vocalist::prepare(float rate)
{
    rate_ = rate;
    stride_ = std::max(1u, unsigned(rate / 4000 + 0.5f));
    delay_ = std::max(3u, unsigned(0.016f * rate + 0.5f));
    fadeFrames_ = std::max(1u, unsigned(0.003f * rate + 0.5f));
    fadeStep_ = 1.0f / fadeFrames_;
    edge_ = 0.00075f * rate;
    edgeStep_ = 1 / edge_;
    // Leave room for both sides of a window even at the slowest key.
    const unsigned length = rate <= 48000 ? ringSize : rate <= 96000 ? 8192u : 16384u;
    mask_ = length - 1;
    extended_.reset(length > ringSize ? new (std::nothrow) float[length] : nullptr);
    if (length > ringSize && !extended_)
        return false;
    smooth_ = 1 - std::exp(-1 / (0.0015f * rate));
    match_ = 1 - std::exp(-1 / (0.016f * rate));
    dc_ = 1 - std::exp(-2 * kPi * 42 / rate);
    // Fourth-order low-pass before the roughly 4 kHz pitch detector.
    filter_[0].set(980, (2 - 1.8477591f) / 1.9f, rate);
    filter_[1].set(980, (2 - 0.7653669f) / 1.9f, rate);
    reset();
    return true;
}

void Vocalist::reset()
{
    state_ = {};
    state_.period = rate_ / 160;
    state_.mark = delay_;
}

void Vocalist::tune(const float (&notes)[voices], const float (&bends)[voices], unsigned glideTicks, float shift, float gate)
{
    auto& s = state_;
    if (shift != s.shift)
    {
        s.shift = shift;
        s.formant = std::exp2(shift / 12);
    }
    const float floor = 0.045f * gate * gate * gate;
    s.threshold = floor * floor;
    // Gentle power matching, bounded near silence and at large intervals.
    // Follow the singer's dynamics rather than a fixed output level.
    constexpr float epsilon = 1e-6f;
    const float ratio = (s.natural - s.shifted) / (s.natural + s.shifted + epsilon);
    s.trim = 1 + std::clamp(ratio * (0.85f + 0.5f * ratio), -0.32f, 0.68f);
    // MIDI is newest-first. Reserve all held keys before assigning a new
    // one so a harmony never steals the running clock of the lead.
    if (!std::equal(std::begin(notes), std::end(notes), s.chord))
    {
        std::copy(std::begin(notes), std::end(notes), s.chord);
        unsigned slots[voices]{};
        bool matched[voices]{};
        for (unsigned i = 0; i < voices; ++i)
        {
            if (!notes[i] || std::find(notes, notes + i, notes[i]) != notes + i)
            {
                matched[i] = true; // blank slot or duplicate key
                continue;
            }
            for (unsigned j = 0; j < voices; ++j)
                if (s.voice[j].target == notes[i])
                {
                    slots[j] = i + 1;
                    matched[i] = true;
                    break;
                }
        }
        unsigned next = 0;
        for (unsigned j = 0; j < voices; ++j)
        {
            auto& v = s.voice[j];
            if (!slots[j])
            {
                while (next < voices && matched[next])
                    ++next;
                if (next < voices)
                    slots[j] = ++next;
            }
            const float target = slots[j] ? notes[slots[j] - 1] : 0;
            if (!v.target && target)
                v.note.snap(target);
            v.target = target;
            if (target)
                v.slot = slots[j] - 1;
            if (v.target)
                s.used = std::max(s.used, j + 1);
            v.level.setLength(unsigned(0.004f * rate_));
            v.level.setTarget(v.target ? 1.0f : 0.0f);
        }
    }
    for (auto& v : s.voice)
    {
        if (!v.target)
            continue;
        v.note.setLength(glideTicks);
        v.note.setTarget(v.target);
        const float pitch = v.note.fast() + bends[v.slot];
        if (v.pitch != pitch)
        {
            v.pitch = pitch;
            const float step = std::min(0.45f, 440 * std::exp2((pitch - 69) / 12) / rate_);
            // A sudden upward jump would clock the old, wide windows at
            // the new speed for up to two cycles. Shorten each about its
            // current read position so the waveform continues in place.
            if (v.next.span && step > v.step * 1.04f)
            {
                const float scale = v.step / step;
                const auto shorten = [scale](Grain& g, float phase) {
                    const float span = g.span * scale;
                    g.age += phase * (g.span - span);
                    g.span = span;
                };
                shorten(v.current, -v.phase);
                shorten(v.next, 1 - v.phase);
            }
            v.step = step;
        }
    }
}

void Vocalist::analyse(float sample)
{
    auto& s = state_;
    history_[s.cursor] = sample;
    if (s.cursor < 128)
        history_[256 + s.cursor] = sample;
    lowFraction_[s.cursor] = s.lowPower / (s.broadband + 1e-10f);
    s.cursor = (s.cursor + 1) & 255;
    // Compare about 12 ms at each lag. Spread a full scan over 20
    // decimated samples with one common endpoint. Short lags can lock
    // on the very first vowel without waiting for the lowest bass note.
    s.filled = std::min(256u, s.filled + 1);
    if (s.filled < 56)
        return;
    const unsigned elapsed = s.lag / 4;
    const unsigned end = s.cursor - 1 - elapsed;
    const float* last = history_ + ((end - 127) & 255) + 127;
#if defined(__ARM_NEON) && defined(__arm__)
    // One lag per lane. Reverse the lag order so every load is
    // contiguous. Each sum still runs newest to oldest, and division
    // stays scalar for the same score as the portable path.
    if (s.filled >= elapsed + 48 + s.lag + 3)
    {
        float32x4_t cross = vdupq_n_f32(0);
        float32x4_t energy = vdupq_n_f32(1e-9f);
        const float* delayed = last - s.lag - 3;
        for (unsigned j = 0; j < 48; ++j)
        {
            const auto a = vdupq_n_f32(*(last - j));
            const auto b = vld1q_f32(delayed - j);
            cross = vaddq_f32(cross, vmulq_f32(a, b));
            energy = vaddq_f32(energy, vaddq_f32(vmulq_f32(a, a), vmulq_f32(b, b)));
        }
        float c[4], e[4];
        vst1q_f32(c, cross);
        vst1q_f32(e, energy);
        for (unsigned i = 0; i < 4; ++i)
            score_[s.lag++] = 2 * c[3 - i] / e[3 - i];
    }
    else
#endif
    {
        for (unsigned i = 0; i < 4; ++i)
        {
            const unsigned lag = s.lag++;
            if (s.filled < elapsed + 48 + lag)
            {
                score_[lag] = 0;
                continue;
            }
            float cross = 0, energy = 1e-9f;
            for (unsigned j = 0; j < 48; ++j)
            {
                const float a = *(last - j);
                const float b = *(last - j - lag);
                cross += a * b;
                energy += a * a + b * b;
            }
            score_[lag] = 2 * cross / energy;
        }
    }
    if (s.lag != std::size(score_))
        return;
    s.lag = 0;

    // Estimate the height as well as the position of each peak. An
    // otherwise periodic vowel with strong upper harmonics can lose much
    // of its score when the best lag is halfway between detector samples.
    float period = 0, strength = 0, merit = 0;
    for (unsigned lag = 7; lag + 1 < std::size(score_); ++lag)
    {
        const float b = score_[lag];
        if (b < 0.30f || b <= score_[lag - 1] || b < score_[lag + 1])
            continue;
        const float a = score_[lag - 1], c = score_[lag + 1];
        const float delta = 0.5f * (c - a) / std::max(1e-6f, (b - a) + (b - c));
        const float height = b + 0.25f * delta * (c - a);
        const float length = (lag + delta) * stride_;
        const bool nearby = std::fabs(length - s.period) < 0.14f * s.period;
        const float rank = height + (nearby ? 0.16f * s.confidence : 0);
        if (rank > merit + 0.075f)
        {
            merit = rank;
            period = length;
            strength = height;
        }
    }
    // Require a clear onset. Once singing, allow a weaker match within
    // the current register. High-frequency consonants still pass once.
    const float low = lowFraction_[(s.cursor - 1 - delay_ / stride_) & 255];
    if (low >= 0.025f)
    {
        const bool nearby = s.confidence && std::fabs(period - s.period) <= 0.24f * s.period;
        if ((nearby && strength > 0.34f) || (!s.confidence && strength > 0.52f) ||
            (s.weak && strength > 0.62f))
        {
            s.weak = 0;
            s.period = period;
            s.confidence = std::clamp((strength - 0.40f) * 4.5f + (nearby ? 0.90f : 0), 0.0f, 1.0f);
            return;
        }
    }
    if (low < 0.025f || ++s.weak > 2)
    {
        s.confidence = 0;
        s.polarity = 0;
        s.weak = 0;
    }
}

// Find a repeatable point in the actual waveform. Predict the next pulse
// from the period, then refine its position on the filtered voice. Onsets
// choose the strongest lobe and subsequent marks keep its polarity.
void Vocalist::nextMark()
{
    auto& s = state_;
    const float lag = s.period / stride_;
    const float predicted = (s.mark - s.period) / stride_;
    const int centre = int(predicted + 0.5f);
    const int radius = std::max(1, int((s.polarity ? 0.14f : 0.5f) * lag));
    const auto sample = [&](int i) { return history_[(s.cursor - 1 - i) & 255]; };
    const bool first = !s.polarity;
    const float preference = s.polarity ? 0.4f / (radius * radius) : 0;
    float peak = -1e9f;
    int index = centre;
    for (int i = std::max(1, centre - radius); i <= centre + radius; ++i)
    {
        const float x = sample(i);
        const float strength = s.polarity ? x * s.polarity : std::fabs(x);
        const float distance = i - predicted;
        const float score = strength - preference * distance * distance * std::fabs(strength);
        if (score > peak)
        {
            peak = score;
            index = i;
        }
    }
    if (first)
        s.polarity = sample(index) < 0 ? -1 : 1;
    const float a = sample(index - 1), b = sample(index), c = sample(index + 1);
    const float curve = s.polarity * (2 * b - a - c);
    const float offset = 0.5f * s.polarity * (c - a) / std::max(1e-6f, curve);
    const float mark = (index + std::clamp(offset, -0.5f, 0.5f)) * stride_;
    s.interval = first ? 0 : s.mark - mark;
    s.mark = mark;
}

void Vocalist::beginResume(const float* ring)
{
    auto& s = state_;
    // Continue the frozen vowel into the new mic signal. Pick a
    // join near one period back with a similar value and slope.
    // Keep the crossfade shorter than the available history.
    s.resume = fadeFrames_;
    s.cycle = 0;
    if (s.valid > fadeFrames_ + 2)
    {
        const unsigned period = std::max(fadeFrames_, unsigned(s.period + 0.5f));
        const unsigned centre = std::min(period, s.valid - 2);
        const unsigned radius = std::min(8u, centre - fadeFrames_);
        const float last = ring[s.write], prev = ring[(s.write - 1) & mask_];
        float best = 1e9f;
        for (unsigned d = centre - radius; d <= std::min(centre + 8, s.valid - 2); ++d)
        {
            const float a = ring[(s.write - d) & mask_] - last;
            const float b = ring[(s.write - d - 1) & mask_] - prev;
            const float error = a * a + b * b;
            if (error < best)
            {
                s.cycle = d;
                best = error;
            }
        }
    }
}

inline float Vocalist::tap(const float* ring, float delay) const
{
    const auto& s = state_;
    const auto d = unsigned(delay);
    const unsigned index = s.write - d;
    const float a = ring[index & mask_];
    const float b = ring[(index - 1) & mask_];
    return a + (delay - d) * (b - a);
}

// Taper a window that reaches the frozen write head or runs out of
// recorded history at startup. The interior path need not do this
// twice for every pair of aligned pulses.
float Vocalist::edgeTap(const float* ring, float delay) const
{
    const auto& s = state_;
    if (!(delay >= 0 && delay + 2 <= s.valid))
        return 0;
    const float value = tap(ring, delay);
    const float room = std::min(delay, s.valid - 2.0f - delay);
    return room < edge_ ? value * (room * edgeStep_) : value;
}

float Vocalist::process(float input, float (&shared)[ringSize], bool hold)
{
    auto& s = state_;
    float* ring = extended_ ? extended_.get() : shared;
    // Finish a 3 ms splice before another freeze can interrupt it.
    hold = hold && !s.resume;
    if (s.held && !hold)
        beginResume(ring);
    s.held = hold;
    if (!hold)
    {
        if (s.resume)
        {
            const float t = s.resume * fadeStep_;
            const float old = s.cycle ? ring[(s.write + 1 - s.cycle) & mask_] : 0;
            input += smoothStep(t) * (old - input);
        }
        s.write = (s.write + 1) & mask_;
        ring[s.write] = input;
        s.valid = std::min(s.valid + 1, mask_ + 1);
        if (std::fabs(input) > 1e-6f)
            s.tail = delay_ * 3;
        else if (s.tail)
            --s.tail;

        float low = input, band, high;
        s.low[0].run(filter_[0], low, low, band, high);
        s.low[1].run(filter_[1], low, low, band, high);
        s.broadband += smooth_ * (input * input - s.broadband);
        s.lowPower += smooth_ * (low * low - s.lowPower);
        s.mark += 1;
        if (++s.divider == stride_)
        {
            s.divider = 0;
            analyse(low);
            // Keep a pair of pulses around the synthesis time. Allow
            // one target cycle of headroom before the window peaks near
            // 16 ms for A3. A bass voice needs more history to align.
            s.position = std::max(delay_ * 0.72f, 1.50f * s.period);
            if (!s.confidence)
            {
                s.mark = s.position;
                s.interval = 0;
            }
            else if (s.mark >= s.position)
                nextMark();
        }
    }

    const float speech = s.valid > delay_ ? ring[(s.write - delay_) & mask_] : 0;
    if (!hold)
    {
        s.power += smooth_ * (speech * speech - s.power);
        s.gain += smooth_ * ((s.power >= s.threshold ? 1.0f : 0.0f) - s.gain);
    }
    // Ease both ends of the change between the vowel and the
    // unshifted consonant, even when a detector score changes abruptly.
    s.voiced += smooth_ * (s.confidence - s.voiced);
    s.blend += smooth_ * (s.voiced - s.blend);
    const float oldest = (s.valid - 2.0f) - edge_;
    // Interpolate between two aligned input cycles inside each window.
    // A new output note can then follow the vowel continuously, even
    // when its pitch calls for repeating or skipping an input pulse.
    const auto read = [&](const Grain& grain, float offset) {
        const float age = grain.age + offset;
        const float previous = age + grain.interval;
        // The previous mark is always at least as old as the first.
        if (age >= edge_ && previous < oldest)
        {
            const float a = tap(ring, age);
            return a + grain.fraction * (tap(ring, previous) - a);
        }
        // Both marks can predate the first recorded sample. A new
        // voice can also have just one pulse before the first lock.
        if (age + 2 > s.valid)
            return 0.0f;
        const float a = edgeTap(ring, age);
        if (!grain.fraction)
            return a;
        return a + grain.fraction * (edgeTap(ring, previous) - a);
    };
    float sum = 0, weight = 0;
    // A released harmony keeps its slot until the fade has finished.
    // The usual solo line never needs to visit the other four slots.
    for (unsigned i = 0; i < s.used; ++i)
    {
        auto& v = s.voice[i];
        const float ramp = v.level.fast();
        if (ramp == 0)
        {
            v.next.span = 0;
            if (i + 1 == s.used)
                --s.used;
            continue;
        }
        // One pair of overlapping windows per note. The destination
        // clock controls the spacing of the source pulses.
        if (!hold)
        {
            v.current.age += 1;
            v.next.age += 1;
        }
        v.phase += v.step;
        if (v.phase >= 1 || !v.next.span)
        {
            // The target period sets the nominal window. Limit the read
            // rate at extreme transpositions and compensate the detector
            // filter's group delay (about 1.9 decimated samples).
            const float span = std::clamp(s.formant / v.step, 0.22f * s.period, 1.45f * s.period);
            float age = s.mark + 1.9f * stride_;
            float fraction = s.interval > 0 ? std::clamp((s.position - s.mark) / s.interval, 0.0f, 1.0f) : 0;
            if (hold && age < span)
            {
                // The write head is frozen. Use the previous complete pulse.
                age += s.interval > 0 ? s.interval : s.period;
                fraction = 0;
            }
            const Grain start{age, span, s.interval, fraction};
            if (!v.next.span)
            {
                v.phase = 0;
                v.current = start;
            }
            else
            {
                v.phase -= 1;
                v.current = v.next;
            }
            v.next = start;
        }
        const float q = v.phase;
        const float a = read(v.current, -q * v.current.span);
        const float b = read(v.next, (1 - q) * v.next.span);
        // Symmetric approximation of a raised cosine, with exact zero
        // slopes at the two joins. The two weights always sum to one.
        const float mix = q * q * (3 - 2 * q + 0.55f * (2 * q - 1) * (1 - q) * (1 - q));
        const float level = smoothStep(ramp);
        sum += level * (a + mix * (b - a));
        weight += level;
    }
    // Keep one copy of unvoiced speech even under a chord. Hold freezes
    // the source cycle while the keyboard and the output clocks keep moving.
    const float pitched = sum / std::max(1.0f, weight);
    // Let the delayed consonant play into a short fade instead of
    // cutting it at the button edge or repeating a frozen DC sample.
    float dry = speech;
    if (hold || s.resume)
    {
        if (hold)
            s.fade = std::min(s.fade + 1, fadeFrames_);
        const float t = s.fade * fadeStep_;
        const unsigned age = delay_ - s.fade;
        const float tail = s.valid > age ? ring[(s.write - age) & mask_] * (1 - smoothStep(t)) : 0;
        if (hold)
            dry = tail;
        else
        {
            const float x = --s.resume * fadeStep_;
            dry += smoothStep(x) * (tail - dry);
            if (!s.resume)
                s.fade = 0;
        }
    }
    // A high target note can use only the crest of a low input pulse.
    // Restore lost body gently, ignoring DC and leaving breaths alone.
    if (!hold)
    {
        s.dc += dc_ * (pitched - s.dc);
        const float ac = pitched - s.dc;
        const float w = s.blend * std::min(weight, 1.0f);
        s.natural += match_ * (w * speech * speech - s.natural);
        s.shifted += match_ * (w * ac * ac - s.shifted);
        s.compensation += (2 * match_) * ((w > 0.5f ? s.trim : 1.0f) - s.compensation);
    }
    return s.gain * (dry + s.blend * (pitched * s.compensation - dry));
}
} // namespace zilla
