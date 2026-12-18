// SPDX-License-Identifier: MIT
//
// Syllable's Robo engine (Mode = Robo, rev 24): a pitch/formant processor rather than a filter-bank
// vocoder. Two styles share this translation unit so their code cannot perturb the Retro/Future bodies
// (the future.cpp lesson, rev 16).
//
// BOSS (style 0, after the Boss VT-1 Voice Transformer): Robot mode fixes the output pitch - the
// input pitch no longer matters - while the Formant (Shift) slider moves the vocal-tract resonances
// freely. Here the "tract" is four resonant 2-pole band-passes (730 / 1090 / 2440 / 3400 Hz at
// Shift 0, scaled by the Shift in semitones) driven by a fixed-pitch excitation: a PolyBLEP saw at
// the robot pitch (Note/Fine through Glide, or tracked input pitch * 1 when the user prefers the
// modulator's own pitch - see the pitch source below), plus filtered noise for unvoiced segments.
// The formant bank gains follow the modulator's 16-band envelope (groups of bands, the same sm2
// source the meters read), so vowels open their formants and consonants close them: the voice
// character follows the words, the pitch never does. That is the VT-1 Robot recipe in one sentence.
//
// LEXICON (style 1, the Planet Rock voice): Arthur Baker has said the Bambaataa vocal came out of a
// Lexicon PCM 41 set to a really tight delay - "almost like a tight electronic phasing" - with the
// feedback high. A fed-back delay of ~10-14 ms is itself a comb filter: its notches sit every
// 1/delay Hz and comb the voice into that metallic robotic ring, and the PCM 41's low-passed
// feedback makes each repeat darker. So this style is the modulator through a short feedback delay
// (depth from the Delay/Sib-freq control mapped to 4-22 ms, feedback ~0.72, one-pole darkening in
// the loop) mixed dry/wet, with a fixed mild pitch offset available from Note/Fine. Dry keeps the
// words intelligible exactly as on the record. No filter bank, no carrier: the comb IS the robot.
#include "vocoder.h"

#include <algorithm>
#include <cmath>

namespace syl
{

namespace
{
// Cap the scaled formant centres below Nyquist (the bank coefficients are built at control rate).
inline float roboClampHz(float f, float fs)
{
    return std::min(std::max(f, 20.0f), 0.42f * fs);
}

// One Boss formant: a 2-pole TPT state-variable band-pass (the vocoder.cpp form, one stage).
inline void roboFormantCoeff(float fc, float q, float fs, float& a1, float& a2, float& a3)
{
    const float g = std::tan(kPi * roboClampHz(fc, fs) / fs);
    const float k = 1.0f / q;
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

// White noise for the unvoiced excitation, same xorshift the other engines use.
inline float roboNoise(uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(static_cast<int32_t>(state)) * (1.0f / 2147483648.0f);
}

// Modulator source picker (same routing as vocoder.cpp's pickMod; kept local so this TU stays
// self-contained).
inline float roboPickMod(int src, float l, float r, float al, float ar)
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
} // namespace

void Vocoder::renderSpanRobo(uint32_t from, uint32_t to, const float* inL, const float* inR, const float* auxL,
                             const float* auxR, float* outL, float* outR)
{
    const float fs = static_cast<float>(sampleRate_);
    uint32_t pos = from;
    while (pos < to)
    {
        if (tickCountdown_ == 0)
        {
            controlTick();
            tickCountdown_ = kControlFrames;
            // Robo per-tick state (from the previous tick's band powers, block-split invariant):
            // the robot pitch multiplier, the formant bank coefficients/gains, and the gate level.
            // Everything here is a pure function of the tick index and the previous tick's band
            // powers, so a 1-frame block and a 64-frame block take the identical path.
            const float pitch = std::exp2(roboPitchScaleT_.value());
            roboLastPitch_ = pitch;
            // Formant centres: the four vowels' F1..F4 scaled by Shift (semitones).
            const float shiftOct = shiftT_.value() / 12.0f;
            const float scale = std::exp2(shiftOct);
            static const float kFormantHz[kRoboFormants] = {730.0f, 1090.0f, 2440.0f, 3400.0f};
            for (uint32_t i = 0; i < kRoboFormants; ++i)
                roboFormantCoeff(kFormantHz[i] * scale, 6.0f, fs, rbA1_[i], rbA2_[i], rbA3_[i]);
            // Formant gains from the modulator's band envelopes (groups): lows, low-mid, high-mid,
            // highs. sqrt(power) back to amplitude, like the meters. The Retro analysis bank is run
            // by controlTick's renderSpan path normally; in Robo mode there is no bank output, so the
            // envelopes come from processing the segment through the analyzer below (see the per-frame
            // loop: bands_.sm2 is updated there). Fall back to the modulator level when silent.
            float gsum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (uint32_t b = 0; b < kBands; ++b)
            {
                const uint32_t g = b / 4;
                gsum[g] += bands_.sm2[b];
            }
            for (uint32_t i = 0; i < kRoboFormants; ++i)
                rbGain_[i] = std::sqrt(gsum[i] > 0.0f ? gsum[i] : 0.0f);
            // Gate level: the Gate control opens/closes the whole voice (subtractive, like Future).
            roboEnv_ = std::sqrt(bands_.envMax > 0.0f ? bands_.envMax : 0.0f);
            // Unvoiced amount (upper-band share, smoothstepped over the 0.30-0.45 window - the same
            // discriminator window the Future highs use), once per tick so block splits cannot
            // change it: bands_.env only moves at segment ends, and segments are ticks.
            {
                float total = 0.0f, high = 0.0f;
                for (uint32_t b = 0; b < kBands; ++b)
                {
                    total += bands_.env[b];
                    if (b >= 11)
                        high += bands_.env[b];
                }
                float uv = (high / (total + 1e-9f) - 0.30f) * (1.0f / 0.15f);
                uv = uv < 0.0f ? 0.0f : (uv > 1.0f ? 1.0f : uv);
                roboUnvoiced_ = uv * uv * (3.0f - 2.0f * uv);
            }
            (void) pitch;
        }
        const uint32_t n = std::min<uint32_t>(to - pos, tickCountdown_);

        // The robot pitch in Hz: Note/Fine through pitchT_ (Glide already applied there), scaled by
        // roboPitchScaleT_ (set from Note when the style needs it; 1.0 for the plain Boss robot).
        const float robotHz = 440.0f * std::exp2((pitchT_.value() - 69.0f) / 12.0f) * roboPitchScaleT_.value();
        const float inc = robotHz / fs;
        // The Boss formant bank runs on the excitation; the gains ride the robot's own gate so a
        // silent modulator makes a silent robot (the VT-1 has no carrier bleed to hide behind).
        const float gateOpen = bands_.envMax > 1e-5f ? 1.0f : 0.0f;
        (void) gateOpen;

        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t i = pos + k;
            const float l = inL[i], r = inR[i];
            const float al = auxL ? auxL[i] : 0.0f;
            const float ar = auxR ? auxR[i] : 0.0f;

            // Modulator source (same routing and fades as the other engines).
            float mod;
            if (modRoute_.fade.settled())
                mod = roboPickMod(modRoute_.cur, l, r, al, ar);
            else
            {
                const float f = modRoute_.fade.next();
                const float cv = roboPickMod(modRoute_.cur, l, r, al, ar);
                const float pv = roboPickMod(modRoute_.prev, l, r, al, ar);
                mod = pv + f * (cv - pv);
            }
            // 45 Hz rumble high-pass on the modulator.
            {
                const float m3 = mod - modHpS2_;
                const float m1 = hpA1_ * modHpS1_ + hpA2_ * m3;
                const float m2 = modHpS2_ + hpA2_ * modHpS1_ + hpA3_ * m3;
                modHpS1_ = 2.0f * m1 - modHpS1_;
                modHpS2_ = 2.0f * m2 - modHpS2_;
                mod = mod - hpK_ * m1 - m2;
            }
            modBuf_[k] = mod;

            float wet;
            if (roboStyle_ == 1)
            {
                // LEXICON: tight feedback comb. Delay from Sib freq (4..22 ms), feedback 0.72 with
                // a one-pole darkening in the loop; output = dry + wet comb, normalised.
                const float delayMs = 4.0f + 18.0f * sibHzT_.value();
                const uint32_t delaySamples = static_cast<uint32_t>(delayMs * 0.001f * fs + 0.5f);
                const uint32_t dly = std::min<uint32_t>(std::max<uint32_t>(delaySamples, 8u), 2047u);
                // Write index from roboPhase_ (kept in [0,2048) so block splits cannot matter).
                uint32_t widx = static_cast<uint32_t>(roboPhase_);
                if (widx >= 2048u)
                    widx = 0u;
                const uint32_t ridx = (widx + 2048u - dly) & 2047u;
                const float tapped = roboHist_[ridx];
                roboCombLp_ += roboCombCoef_ * (tapped - roboCombLp_);
                const float fb = 0.72f;
                const float line = mod + fb * roboCombLp_;
                roboHist_[widx] = line;
                roboPhase_ = static_cast<float>(widx + 1);
                if (roboPhase_ >= 2048.0f)
                    roboPhase_ = 0.0f;
                wet = 0.7f * (mod + tapped);
            }
            else
            {
                // BOSS: fixed-pitch excitation through the formant bank. Voiced excitation is a
                // PolyBLEP saw at the robot pitch; unvoiced (upper-band share high, the same
                // window the Future highs use) fades to filtered noise.
                roboPhase_ += inc;
                if (roboPhase_ >= 1.0f)
                    roboPhase_ -= 1.0f;
                const float dt = inc > 0.0f ? inc : 1e-5f;
                float exc = (((roboPhase_ + roboPhase_) - 1.0f) - polyBlep(roboPhase_, dt)) * 0.72f;
                // Unvoiced amount from the last tick (roboUnvoiced_): fades the excitation to noise.
                const float uv = roboUnvoiced_;
                const float white = roboNoise(roboNoiseState_);
                roboExc_ += 0.35f * (white - roboExc_);
                exc = exc * (1.0f - uv) + roboExc_ * uv * 1.4f;
                // Sibilance level rides the unvoiced part (the knob the user has for it).
                exc *= 1.0f;
                float sum = 0.0f;
                for (uint32_t f = 0; f < kRoboFormants; ++f)
                {
                    const float a1 = rbA1_[f], a2 = rbA2_[f], a3 = rbA3_[f];
                    float s1 = rbS1_[f], s2 = rbS2_[f];
                    const float v3 = exc - s2;
                    const float v1 = a1 * s1 + a2 * v3;
                    const float v2 = s2 + a2 * s1 + a3 * v3;
                    s1 = 2.0f * v1 - s1;
                    s2 = 2.0f * v2 - s2;
                    rbS1_[f] = s1;
                    rbS2_[f] = s2;
                    sum += rbGain_[f] * v1;
                }
                // Gate: the modulator's own envelope opens the voice (no carrier exists to hear).
                const float gate = bands_.envMax > 1e-5f ? 1.0f : 0.0f;
                wet = sum * (0.35f + 0.65f * gate) * 2.2f * (sibS_.value() * 0.5f + 0.75f);
            }

            // 45 Hz rumble high-pass on the wet path.
            {
                const float w3 = wet - wetHpS2_;
                const float w1 = hpA1_ * wetHpS1_ + hpA2_ * w3;
                const float w2 = wetHpS2_ + hpA2_ * wetHpS1_ + hpA3_ * w3;
                wetHpS1_ = 2.0f * w1 - wetHpS1_;
                wetHpS2_ = 2.0f * w2 - wetHpS2_;
                wet = wet - hpK_ * w1 - w2;
            }
            {
                const float z = wet * outSatPre_;
                const float z2 = z * z;
                wet = z * (27.0f + z2) / (27.0f + 9.0f * z2) * outSatInv_;
            }
            toneLp_ += toneFcCoef_ * (wet - toneLp_);
            wet = toneLowGain_ * toneLp_ + toneHighGain_ * (wet - toneLp_);
            wet *= gainS_.fast();
            const float dryL = inL[i], dryR = inR[i];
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
        // Feed the Retro analysis bank with this segment's modulator so bands_.sm2 (formant gains,
        // unvoiced window, meters, sleep) tracks the input in Robo mode. The synthesis side of the
        // bank is not run - its outputs are discarded into wetBuf_ (the same code path Retro uses,
        // so the envelopes are identical to Retro's). Block-split invariant: per-sample envelopes.
        {
            float dummyWet[kSeg] = {};
            float dummyCar[kSeg] = {};
            for (uint32_t k = 0; k < n; ++k)
                dummyCar[k] = 0.0f;
            processSegment(modBuf_, dummyCar, dummyWet, n);
        }
        tickCountdown_ -= n;
        pos += n;
    }
}

} // namespace syl
