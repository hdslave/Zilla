// SPDX-License-Identifier: MIT
//
// Syllable's Future engine: the digital (Radias/Vocodex-style) vocoder mode, in its own translation unit so
// its code cannot perturb the Retro path's register allocation (measured: in-TU, the extra code cost the
// monophonic bench ~1,700 guest instructions per call through codegen drift alone).
#include "vocoder.h"

#include <algorithm>
#include <cmath>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace syl
{

#if defined(__ARM_NEON)
// Vector square root for ARMv7: NEON has no vsqrtq_f32 (that is ARMv8); use the reciprocal-sqrt estimate
// with one Newton iteration, sqrt(x) = x * rsqrt(x). Accurate to ~1e-6 relative - far beyond audibility
// for an envelope gain, and the gain smoothing pole hides the rest.
inline float32x4_t vsqrtApprox(float32x4_t x)
{
    const float32x4_t half = vdupq_n_f32(0.5f);
    float32x4_t r = vrsqrteq_f32(vmaxq_f32(x, vdupq_n_f32(1e-18f)));
    // One Newton iteration: the estimate starts at ~11 bits, squaring the error leaves ~22 bits -
    // inaudible in a smoothed envelope gain, and saves a third of this helper's cost.
    r = vmulq_f32(r, vsubq_f32(vdupq_n_f32(1.5f), vmulq_f32(vmulq_f32(half, x), vmulq_f32(r, r))));
    return vmulq_f32(x, r);
}
#endif

// ---- Future mode: the digital (Radias/Vocodex-style) bank ---------------------------------------------------
// One 2-pole band-pass per band on both sides (the second vector stage parks at maxF, as band 0 does in
// Retro), constant-Q about 3.0 at Sharp 50 % (Sharp scales Q by 2^(2*(sharp-0.5))): narrower bands so
// neighbouring bands reject each other and formants stay distinct. No stagger, polarity alternation, tilt
// or scatter. Analysis
// and synthesis use the same edges (Formant Shift = the Shift control, in semitones, on the synthesis side
// only, like the Radias FrmntSft/FcOffset). Gains carry the kv^2 normalisation of the single stage.
void Vocoder::updateFutureBankCoefficients(float shift, float spread, float sharp)
{
    const float fs = static_cast<float>(sampleRate_);
    static const float kBaseLog[17] = {0.0f,     0.0f,     0.33097f, 0.66440f, 0.99546f, 1.33097f,
                                       1.66440f, 1.99773f, 2.33097f, 2.66440f, 2.99773f, 3.33097f,
                                       3.66440f, 3.99773f, 4.33097f, 4.66440f, 4.99773f};
    const float w = 0.8f + 0.4f * spread;
    float edge[17];
    edge[0] = 50.0f;
    for (uint32_t k = 1; k < 17; ++k)
        edge[k] = 159.0f * std::exp2(kBaseLog[k] * w);
    const float maxF = 0.42f * fs;
    const float shiftOct = shift / 12.0f;
    const float qs = 3.0f * std::exp2(2.0f * (sharp - 0.5f)); // Sharp 50 % = Q 3.0; 0 % = 1.5, 100 % = 6.0
    const float k = 1.0f / qs;
    const float kv = 1.0f / qs; // single-stage peak gain is Q, so the gain fold is kv^2
    const float kv2 = kv * kv;
    const float gTop = std::tan(kPi * maxF / fs);
    const float topA1 = 1.0f / (1.0f + gTop * (gTop + k));
    const float topA2 = gTop * topA1;
    const float topA3 = gTop * topA2;
    // Band 0: low-pass at 159 Hz (same edge as Retro) but Butterworth Q=0.7071, not the band Q:
    // at Q 3.0 the low-pass output would peak +9.5 dB at the cutoff and boom the bottom band.
    const float kLp = 1.41421356f;
    {
        const float fA = std::min(std::max(159.0f, 20.0f), maxF);
        const float gA = std::tan(kPi * fA / fs);
        bands_.anA1[0] = 1.0f / (1.0f + gA * (gA + kLp));
        bands_.anA2[0] = gA * bands_.anA1[0];
        bands_.anA3[0] = gA * bands_.anA2[0];
        bands_.anB1[0] = topA1;
        bands_.anB2[0] = topA2;
        bands_.anB3[0] = topA3;
        const float fS = std::min(std::max(159.0f * std::exp2(shiftOct), 20.0f), maxF);
        const float gS = std::tan(kPi * fS / fs);
        bands_.syA1[0] = 1.0f / (1.0f + gS * (gS + kLp));
        bands_.syA2[0] = gS * bands_.syA1[0];
        bands_.syA3[0] = gS * bands_.syA2[0];
        bands_.syB1[0] = topA1;
        bands_.syB2[0] = topA2;
        bands_.syB3[0] = topA3;
        fGain_[0] = kFutureMakeup * 0.40f;
    }
    for (uint32_t i = 1; i < kBands; ++i)
    {
        const float lo = edge[i], hi = edge[i + 1];
        const float fc = std::sqrt(lo * hi);
        const float gA = std::tan(kPi * std::min(std::max(fc, 20.0f), maxF) / fs);
        bands_.anA1[i] = 1.0f / (1.0f + gA * (gA + k));
        bands_.anA2[i] = gA * bands_.anA1[i];
        bands_.anA3[i] = gA * bands_.anA2[i];
        bands_.anB1[i] = topA1;
        bands_.anB2[i] = topA2;
        bands_.anB3[i] = topA3;
        const float fcS = fc * std::exp2(shiftOct);
        const float gS = std::tan(kPi * std::min(std::max(fcS, 20.0f), maxF) / fs);
        bands_.syA1[i] = 1.0f / (1.0f + gS * (gS + k));
        bands_.syA2[i] = gS * bands_.syA1[i];
        bands_.syA3[i] = gS * bands_.syA2[i];
        bands_.syB1[i] = topA1;
        bands_.syB2[i] = topA2;
        bands_.syB3[i] = topA3;
        fGain_[i] = kFutureMakeup * kv2;
    }
}

// One control segment in Future mode: single-stage analysis, single-pole RMS-treating followers with the
// Gate threshold, synthesis after the VCA (digital order), no polarity alternation. Shares the Retro filter
// states and scratch layout, so switching modes needs no state reset beyond the coefficients.
void Vocoder::processSegmentFuture(const float* mod, const float* carrier, float* wet, uint32_t n)
{
#if defined(__ARM_NEON)
    const float32x4_t smv = vdupq_n_f32(smCoef_);
    // Attack/Release shaping coefficients for this segment (see runFollowers): the per-sample loop
    // keeps rev 17's single fixed pole - a per-sample compare/select in that loop measured +5,500
    // guest instructions per call through codegen knock-on, so the shaping runs once per segment.
    // 1-(1-c)^n by binary exponentiation (no libm on the audio thread: exp/log cost thousands here).
    auto segCoef = [](float c, uint32_t n) {
        float base = 1.0f - c;
        float acc = 1.0f;
        uint32_t m = n;
        while (m)
        {
            if (m & 1u)
                acc *= base;
            base *= base;
            m >>= 1;
        }
        return 1.0f - acc;
    };
    // Power-domain poles have half the time constant: (1-fAtt) = (1-attCoef)^2 per sample, so over
    // n samples the shaped approach uses exponent 2n on the shared Attack/Release coefficients.
    const float attSeg = segCoef(attCoef_, 2 * n);
    const float relSeg = segCoef(relCoef_, 2 * n);
    const uint32x4_t zeroMask = vdupq_n_u32(0u);
    const uint32x4_t lpfMask = vld1q_u32(kLpfMask);
    const bool hold = hold_;
    const float gateV = gateT_.value();
    const float gateThresh = gateV * gateV * 0.25f; // threshold on the squared envelope scale (0 = always open)

    auto runAnalysisFilter = [&](auto lpfTag, uint32_t b)
    {
        constexpr bool LPF = decltype(lpfTag)::value;
        const float32x4_t a1 = vld1q_f32(&bands_.anA1[b]);
        const float32x4_t a2 = vld1q_f32(&bands_.anA2[b]);
        const float32x4_t a3 = vld1q_f32(&bands_.anA3[b]);
        const uint32x4_t sel = LPF ? lpfMask : zeroMask;
        float32x4_t p1 = vld1q_f32(&bands_.an1S1[b]);
        float32x4_t p2 = vld1q_f32(&bands_.an1S2[b]);
        for (uint32_t k = 0; k < n; ++k)
        {
            const float32x4_t x = vdupq_n_f32(mod[k]);
            float32x4_t v3 = vsubq_f32(x, p2);
            float32x4_t v1 = vaddq_f32(vmulq_f32(a1, p1), vmulq_f32(a2, v3));
            float32x4_t v2 = vaddq_f32(vaddq_f32(p2, vmulq_f32(a2, p1)), vmulq_f32(a3, v3));
            p1 = vsubq_f32(vaddq_f32(v1, v1), p1);
            p2 = vsubq_f32(vaddq_f32(v2, v2), p2);
            // Future is single-stage: the parked second stage (unity pass-through at maxF) is skipped.
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1;
            vst1q_f32(&envScratch_[k][b], band);
        }
        vst1q_f32(&bands_.an1S1[b], p1);
        vst1q_f32(&bands_.an1S2[b], p2);
    };

    auto runFollowers = [&](uint32_t b)
    {
        // Digital envelope: one fixed pole smoothing band *power* (mean square) per sample, then
        // subtractive denoising: gain = sqrt(max(power - thr, 0)) with the SAME thr for every band
        // (Gate^2 * 0.25). The gain is proportional to how loud the band itself is - loud bands are
        // never clamped to unity, quiet bands below threshold are shut - so the envelope keeps its
        // dynamics instead of flattening against a 0..1 window. The sqrt runs once per segment per
        // band (not per sample: a vrsqrte+Newton sqrt per sample-group measured +1,700 instructions
        // per call); the gain is linearly interpolated across the segment, which is also the
        // smoothing that keeps the threshold crossing click-free.
        // Attack/Release shape the gain's approach to the segment target (rising: attack coefficient,
        // falling: release), once per segment per band: per-sample compare/select in the loop above
        // measured +5,500 instructions per call, so the shaping stays off the per-sample path.
        float32x4_t env = vld1q_f32(&bands_.env[b]);
        const float32x4_t gg = vld1q_f32(&fGain_[b]);
        const float32x4_t thr = vdupq_n_f32(gateThresh);
        const float32x4_t zero = vdupq_n_f32(0.0f);
        float32x4_t gain = vld1q_f32(&fGate_[b]); // previous segment's end gain (fGate_ holds gains here)
        if (! hold)
        {
            for (uint32_t k = 0; k < n; ++k)
            {
                const float32x4_t band = vld1q_f32(&envScratch_[k][b]);
                const float32x4_t r2 = vmulq_f32(band, band); // band power input
                env = vmlaq_f32(env, smv, vsubq_f32(r2, env));
            }
            vst1q_f32(&bands_.env[b], env);
        }
        // End-of-segment target gain (held env is untouched while held, so this freezes correctly).
        const float32x4_t target = vsqrtApprox(vmaxq_f32(vsubq_f32(env, thr), zero));
        const uint32x4_t rising = vcgtq_u32(vreinterpretq_u32_f32(target), vreinterpretq_u32_f32(gain));
        const float32x4_t coef = vbslq_f32(rising, vdupq_n_f32(attSeg), vdupq_n_f32(relSeg));
        const float32x4_t shaped = vmlaq_f32(gain, coef, vsubq_f32(target, gain));
        const float32x4_t step = vmulq_f32(vsubq_f32(shaped, gain), vdupq_n_f32(1.0f / static_cast<float>(n)));
        for (uint32_t k = 0; k < n; ++k)
        {
            gain = vaddq_f32(gain, step);
            vst1q_f32(&envScratch_[k][b], vmulq_f32(gain, gg));
        }
        vst1q_f32(&fGate_[b], shaped);
    };

    auto runSynthesis = [&](auto lpfTag, uint32_t b)
    {
        constexpr bool LPF = decltype(lpfTag)::value;
        const float32x4_t a1 = vld1q_f32(&bands_.syA1[b]);
        const float32x4_t a2 = vld1q_f32(&bands_.syA2[b]);
        const float32x4_t a3 = vld1q_f32(&bands_.syA3[b]);
        const uint32x4_t sel = LPF ? lpfMask : zeroMask;
        float32x4_t p1 = vld1q_f32(&bands_.sy1S1[b]);
        float32x4_t p2 = vld1q_f32(&bands_.sy1S2[b]);
        for (uint32_t k = 0; k < n; ++k)
        {
            // Digital order: filter the carrier first, then apply the (gated) envelope gain.
            const float32x4_t y = vdupq_n_f32(carrier[k]);
            float32x4_t v3 = vsubq_f32(y, p2);
            float32x4_t v1 = vaddq_f32(vmulq_f32(a1, p1), vmulq_f32(a2, v3));
            float32x4_t v2 = vaddq_f32(vaddq_f32(p2, vmulq_f32(a2, p1)), vmulq_f32(a3, v3));
            p1 = vsubq_f32(vaddq_f32(v1, v1), p1);
            p2 = vsubq_f32(vaddq_f32(v2, v2), p2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1; // single-stage (parked stage skipped)
            const float32x4_t vca = vld1q_f32(&envScratch_[k][b]);
            vst1q_f32(&envScratch_[k][b], vmulq_f32(band, vca));
        }
        vst1q_f32(&bands_.sy1S1[b], p1);
        vst1q_f32(&bands_.sy1S2[b], p2);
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
    // Mirror the power envelope into bands_.sm2 (Retro's meter/sleep source): publishLevels sqrt's
    // it back to an amplitude for the meters, and envMax (max sm2) then tracks Future energy so the
    // sleep path waits out the release tail instead of cutting it. No sqrt needed here.
    for (uint32_t b = 0; b < kBands; b += 4)
        vst1q_f32(&bands_.sm2[b], vld1q_f32(&bands_.env[b]));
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
    const bool hold = hold_;
    const float gateThresh = [&] { const float g = gateT_.value(); return g * g * 0.25f; }();
    for (uint32_t k = 0; k < n; ++k)
        wet[k] = 0.0f;
    for (uint32_t i = 0; i < kBands; ++i)
    {
        const float a1 = bands_.anA1[i], a2 = bands_.anA2[i], a3 = bands_.anA3[i];
        const float b1 = bands_.anB1[i], b2 = bands_.anB2[i], b3 = bands_.anB3[i];
        const float sa1 = bands_.syA1[i], sa2 = bands_.syA2[i], sa3 = bands_.syA3[i];
        const float sb1 = bands_.syB1[i], sb2 = bands_.syB2[i], sb3 = bands_.syB3[i];
        float p1 = bands_.an1S1[i], p2 = bands_.an1S2[i], q1 = bands_.anS1[i], q2 = bands_.anS2[i];
        float t1 = bands_.sy1S1[i], t2 = bands_.sy1S2[i], u1 = bands_.syS1[i], u2 = bands_.syS2[i];
        float env = bands_.env[i];
        const float g = fGain_[i];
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
            float glvl = fGate_[i]; // held gain (used when hold_ freezes the envelope)
            float sm = bands_.sm[i]; // Retro's trim scratch is free in Future mode
            if (! hold)
            {
                const float band = o1;
                const float r2 = band * band;
                const float fAtt = 1.0f - (1.0f - attCoef_) * (1.0f - attCoef_);
                const float fRel = 1.0f - (1.0f - relCoef_) * (1.0f - relCoef_);
                env += (r2 > env ? fAtt : fRel) * (r2 - env);
                sm += sm2Coef_ * (env - sm);
                bands_.sm[i] = sm;
                float excess = sm - gateThresh;
                if (excess < 0.0f)
                    excess = 0.0f;
                const float target = std::sqrt(excess);
                glvl += smCoef_ * (target - glvl);
                fGate_[i] = glvl;
            }
            const float y = carrier[k];
            v3 = y - t2;
            const float c1 = sa1 * t1 + sa2 * v3;
            const float c2 = t2 + sa2 * t1 + sa3 * v3;
            t1 = 2.0f * c1 - t1;
            t2 = 2.0f * c2 - t2;
            const float syo = lpf ? c2 : c1; // single-stage (parked stage skipped)
            (void)sb1; (void)sb2; (void)sb3; (void)u1; (void)u2; (void)t1; (void)t2;
            wet[k] += syo * glvl * g;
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
        bands_.sm2[i] = env;
    }
#endif
}


} // namespace syl
