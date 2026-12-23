// SPDX-License-Identifier: MIT
// Robo uses only the modulator. Boss estimates a moving vocal tract and
// excites it at the selected note. Lexicon recirculates the voice itself.
#include "vocoder.h"

#include <algorithm>
#include <cmath>

namespace zilla
{

void Vocoder::updateRoboControl()
{
    auto& r = robot_;
    if (roboStyle_ == 1)
    {
        // Preserve the original 4–22 ms conversion and its fractional tap
        // rounding for Circuit, while both voices follow the Delay control.
        const float ms = delayT_.value();
        const float seconds = circuit_ ? 0.004f + 0.018f * ((ms - 4.0f) / 18.0f) : 0.001f * ms;
        const float delay = seconds * static_cast<float>(sampleRate_);
        r.step = std::clamp(delay, 8.0f, static_cast<float>(kRing - 2));
        if (r.tap == 0)
            r.tap = r.step;
        return;
    }
    // Formant transposition changes the synthesis sample rate, never the
    // pulse period in host samples. No pitch tracker or octave decisions.
    r.step = 0.25f * std::exp2(shiftT_.value() / 12);
    r.increment = std::min(0.45f, voiceInc_[0] / r.step);
    r.pulse = 1.0f / std::sqrt(r.increment);
}

// Levinson recursion on a leaky autocorrelation estimate. Diagonal loading
// and a lag window keep narrow, nearly periodic inputs well conditioned.
// Interpolate reflection coefficients, not the direct-form polynomial:
// each intermediate synthesis lattice stays inside its stability bounds.
void Vocoder::fitTract()
{
    auto& r = robot_;
    constexpr int N = Robot::order;
    const float energy = r.correlation[0];
    const float gate = gateT_.value();
    const float floor = 0.045f * gate * gate * gate;
    if (energy < floor * floor + 1e-10f)
    {
        r.targetGain = r.unvoiced = 0;
        return;
    }
    float a[N + 1] = {1.0f}, ac[N + 1];
    float error = energy * 1.002f;
    const float rho = 0.946f + 0.049f * sharpT_.value();
    float window = rho;
    for (int m = 1; m <= N; ++m)
    {
        ac[m] = r.correlation[m] * window;
        window *= rho;
        float cross = ac[m];
        for (int i = 1; i < m; ++i)
            cross += a[i] * ac[m - i];
        const float k = std::clamp(-cross / error, -0.975f, 0.975f);
        r.target[m - 1] = a[m] = k;
        for (int i = 1; i <= m / 2; ++i)
        {
            const float x = a[i], y = a[m - i];
            a[i] = x + k * y;
            a[m - i] = y + k * x;
        }
        error = std::max(energy * 0.0001f, error * (1.0f - k * k));
    }
    r.targetGain = std::sqrt(error);
    // Fricatives have much more energy after pre-emphasis. Leave the
    // original consonant attacks intact instead of pitching them as vowels.
    const float fraction = (energy + 0.5f * directPower_) / (r.power + 1e-8f);
    // A predictable high vowel can also have a strong first difference.
    // Require prediction error as well before admitting the unpitched source.
    const float noise = std::clamp((error / energy - 0.08f) * 3.0f, 0.0f, 1.0f);
    r.unvoiced = noise * std::clamp((fraction - 0.34f) * 1.6f, 0.0f, 1.0f);
}

void Vocoder::processRobo(uint32_t n)
{
    auto& r = robot_;
    if (roboStyle_ == 1)
    {
        const float feedback = returnT_.value();
        const float lp = circuit_ ? circuitLpCoef_ : combLpCoef_;
        const float hp = circuit_ ? circuitHpCoef_ : combHpCoef_;
        const float direct = hold_ ? 0.0f : (circuit_ ? 0.55f : 0.16f);
        const float delayed = circuit_ ? 0.63f : 0.78f;
        const uint32_t hang = static_cast<uint32_t>(sampleRate_ * 0.030);
        for (uint32_t i = 0; i < n; ++i)
        {
            // Glide the fractional read head. Interpolation is convex, so
            // a moving tap cannot increase the recirculated peak.
            // Hold repeats exactly one whole cycle, without the damping
            // filter or interpolation gradually erasing the frozen voice.
            if (!hold_)
                r.tap += smCoef_ * (r.step - r.tap);
            const auto d = static_cast<uint32_t>(r.tap);
            const uint32_t at = (r.write - d) & (kRing - 1);
            const float a = r.valid >= d ? ring_[at] : 0;
            const float b = r.valid > d ? ring_[(at - 1) & (kRing - 1)] : 0;
            const float tap = a + (r.tap - d) * (b - a);
            r.damping += lp * (tap - r.damping);
            r.bass += hp * (r.damping - r.bass);
            float send = a;
            if (circuit_)
            {
                // The 0.2.0 voice feeds speech straight into the loop.
                if (!hold_)
                    send = modBuf_[i] + feedback * softSat(r.damping - 0.85f * r.bass);
            }
            else
            {
                // Planet Rock emphasizes the attack and preserves more ring.
                const float echo = r.damping - 0.94f * r.bass;
                r.inputLow += toneFcCoef_ * (modBuf_[i] - r.inputLow);
                if (!hold_)
                    send = (modBuf_[i] - 0.32f * r.inputLow) + feedback * softSat(echo * 0.72f) * (1 / 0.72f);
            }
            ring_[r.write] = send;
            r.write = (r.write + 1) & (kRing - 1);
            r.valid = std::min(r.valid + 1, kRing);
            wetBuf_[i] = direct * modBuf_[i] + delayed * tap;
            if (std::fabs(send) > 1e-6f)
                tail_ = hang;
            else if (tail_)
                --tail_;
        }
        return;
    }

    // Soften the buzzy pulse under voiced sounds and back off the
    // direct top end as the unpitched consonant path opens.
    const float detail = detailT_.value();
    const float closure = 0.36f + 0.45f * detail;
    for (uint32_t i = 0; i < n; ++i)
    {
        float low = modBuf_[i], band, high;
        r.aa[0].run(antiAlias_[0], low, low, band, high);
        r.aa[1].run(antiAlias_[1], low, low, band, high);
        if (++r.decimate == 4)
        {
            r.decimate = 0;
            const float x = low - 0.86f * r.previous;
            r.previous = low;
            if (!hold_)
            {
                r.power += corrCoef_ * (low * low - r.power);
                r.correlation[0] += corrCoef_ * (x * x - r.correlation[0]);
                for (int m = Robot::order; m > 0; --m)
                {
                    const float lag = r.history[m - 1];
                    r.correlation[m] += corrCoef_ * (x * lag - r.correlation[m]);
                    r.history[m - 1] = m > 1 ? r.history[m - 2] : x;
                }
                if (++r.frame == 32)
                {
                    r.frame = 0;
                    fitTract();
                }
            }
        }

        r.clock += r.step;
        if (r.clock >= 1)
        {
            r.clock -= 1;
            // Fractional impulse train with zero DC. Split each impulse
            // across the two nearest synthesis samples to avoid timing jitter.
            r.phase += r.increment;
            if (r.phase >= 1)
                r.phase -= 1;
            const float distance = std::min(r.phase, 1 - r.phase);
            const float pulse = distance < r.increment ? 1 - distance / r.increment : 0;
            const float rate = r.targetGain > r.gain ? attCoef_ : relCoef_;
            r.gain += std::min(1.0f, rate / r.step) * (r.targetGain - r.gain);
            // Give the excitation a brief closure after each pulse. It
            // retains the fixed period, with less of a buzzer's sharp edge.
            const float source = pulse - r.increment;
            r.pulseTail += 0.56f * (source - r.pulseTail);
            float y = ((1 - closure) * source + closure * r.pulseTail) * r.pulse * r.gain;
            for (int m = Robot::order - 1; m >= 0; --m)
            {
                float& k = r.reflection[m];
                k += 0.065f * (r.target[m] - k);
                y -= k * r.memory[m];
                r.memory[m + 1] = r.memory[m] + k * y;
            }
            r.memory[0] = y;
            r.y0 = r.y1;
            r.y1 = r.y2;
            r.y2 = r.y3;
            r.y3 = y + 0.86f * r.y3;
        }

        // Cubic interpolation back to host rate. The pitch source is
        // independent of both the input's pitch and the formant control.
        const float u = r.clock;
        const float y = r.y1 + 0.5f * u * (r.y2 - r.y0 + u * (2*r.y0 - 5*r.y1 + 4*r.y2 - r.y3 +
                                                u * (3*(r.y1 - r.y2) + r.y3 - r.y0)));
        r.high += sm2Coef_ * (r.unvoiced - r.high);
        // Keep turbulent consonants natural. Open the unpitched path
        // only when prediction breaks down, closing it on a steady vowel.
        r.presence += toneFcCoef_ * (y - r.presence);
        const float voiced = 1.36f * y - 0.45f * r.presence;
        const float breath = 2.65f - detail * (0.27f + 0.98f * r.high);
        wetBuf_[i] = voiced * (1 - 0.94f * r.high) + 0.91f * r.high * low + breath * sibBuf_[i];
        if (std::fabs(modBuf_[i]) > 1e-6f || r.gain > 1e-6f)
            tail_ = static_cast<uint32_t>(sampleRate_ * 0.06);
        else if (tail_)
            --tail_;
    }
}

} // namespace zilla
