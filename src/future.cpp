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
        fGain_[0] = (engineMode_ == 2 ? kVf11Makeup : kFutureMakeup) * 0.40f;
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
    if (engineMode_ == 1)
    {
        static const float kRadiasTrim[kBands] = {
            1.00f, 1.00f, 1.02f, 1.04f, 1.06f, 1.08f, 1.10f, 1.12f,
            1.10f, 1.08f, 1.12f, 1.16f, 1.14f, 1.10f, 1.05f, 0.98f};
        fGain_[0] *= kRadiasTrim[0];
        for (uint32_t i = 1; i < kBands; ++i)
            fGain_[i] *= kRadiasTrim[i];
        futRadiasHighs_ = 1.18f;
    }
    else
        futRadiasHighs_ = 1.0f;
    if (engineMode_ == 2)
    {
        // VF-11 voicing (rev 19): the hardware units are 11-band crossover vocoders (50 Hz-12.7 kHz,
        // half-octave centres 100...9000 Hz). Our 16 bands group onto those centres with a dark,
        // resonant tilt: strong lows, gentle mid scoop, rolled-off top. Trim by nearest VF centre;
        // the follower links the paired bands' envelopes (see runFollowers) so the ear hears eleven
        // bands, not sixteen.
        static const float kVf11Trim[kBands] = {
            1.00f, // b0  LP 50-159        -> VF 100 (low-pass channel)
            0.70f, // b1  178              -> VF 225
            1.00f, // b2  224              -> VF 225
            0.80f, // b3  283              -> VF 330
            0.90f, // b4  356              -> VF 330
            1.00f, // b5  449              -> VF 470
            0.85f, // b6  566              -> VF 700
            1.00f, // b7  713              -> VF 700
            0.85f, // b8  898              -> VF 1030
            0.90f, // b9  1131             -> VF 1030
            1.00f, // b10 1426             -> VF 1500
            0.80f, // b11 1796             -> VF 2280
            0.85f, // b12 2263             -> VF 2280
            0.60f, // b13 2851             -> VF 3300
            0.45f, // b14 3592             -> VF 4700
            0.50f  // b15 4526             -> VF 4700 (+9000 channel skirt)
        };
        const float scale = kVf11Makeup / kFutureMakeup;
        fGain_[0] *= scale;
        for (uint32_t i = 1; i < kBands; ++i)
            fGain_[i] *= scale * kVf11Trim[i];
    }
}

// Per-tick envelope targets for Future/VF11, computed at tick boundaries only (from renderSpanFuture
// where controlTick runs), so the result cannot depend on how the host split its blocks: bands_.env
// at the previous tick's end is a pure function of the sample index. Target law: subtractive
// denoising on band power, gain = sqrt(max(env - Gate^2*0.25, 0)); VF11 adds its Filter-style
// sensitivity offset (a constant power floor holding every band partly open) and links paired bands
// onto one gain (the 11-band crossover feel). The per-band coefficient is the Attack pole when the
// target rises past the current gain, the Release pole when it falls - both power-domain versions
// of the shared attCoef_/relCoef_ (half time constant on squared level).
void Vocoder::updateFutureTargets()
{
    const float gateV = gateT_.value();
    const float thr = gateV * gateV * 0.25f;
    const float fAtt = 1.0f - (1.0f - attCoef_) * (1.0f - attCoef_);
    const float fRel = 1.0f - (1.0f - relCoef_) * (1.0f - relCoef_);
    const bool vf11 = engineMode_ == 2;
    if (hold_)
    {
        for (uint32_t i = 0; i < kBands; ++i)
        {
            fTgt_[i] = fGate_[i];
            fCoef_[i] = fRel;
        }
        return;
    }
#if defined(__ARM_NEON)
    // Vector targets: ARMv7 has no vector sqrt and scalar sqrtf is a libm call (~24 guest
    // instructions each; 64 per process call measured +1,550). vsqrtApprox (rsqrt estimate + Newton)
    // is ~8 vector ops per four bands. The gain smoothing pole hides its ~1e-6 error completely.
    const float32x4_t thrV = vdupq_n_f32(thr);
    const float32x4_t zeroV = vdupq_n_f32(0.0f);
    const float th = std::sqrt(thr);
    const float32x4_t thV = vdupq_n_f32(th);
    const float32x4_t kneeLoV = vdupq_n_f32(0.65f * th);
    const float32x4_t kneeInvV = vdupq_n_f32(th > 1e-9f ? 1.0f / (0.35f * th) : 0.0f);
    const float32x4_t vfOffV = vdupq_n_f32(vf11 ? gateV * gateV * 0.02f : 0.0f);
    for (uint32_t b = 0; b < kBands; b += 4)
    {
        const float32x4_t env = vld1q_f32(&bands_.env[b]);
        float32x4_t t;
        if (vf11)
        {
            float32x4_t excess = vmaxq_f32(vsubq_f32(env, thrV), zeroV);
            t = vsqrtApprox(vaddq_f32(excess, vfOffV));
        }
        else
        {
            const float32x4_t amp = vsqrtApprox(vmaxq_f32(env, zeroV));
            float32x4_t hard = vsqrtApprox(vmaxq_f32(vsubq_f32(env, thrV), zeroV));
            if (th > 1e-9f)
            {
                // Soft floor below threshold only: +5% of amp fading out across [0.65th, th].
                float32x4_t u = vmulq_f32(vsubq_f32(amp, kneeLoV), kneeInvV);
                u = vmaxq_f32(vminq_f32(u, vdupq_n_f32(1.0f)), zeroV);
                float32x4_t uu = vmulq_f32(u, vsubq_f32(vdupq_n_f32(3.0f), vmulq_f32(vdupq_n_f32(2.0f), u)));
                uu = vmulq_f32(uu, u);
                const uint32x4_t below = vcltq_f32(amp, thV);
                float32x4_t floorV = vmulq_f32(vdupq_n_f32(0.05f), vmulq_f32(amp, vsubq_f32(vdupq_n_f32(1.0f), uu)));
                hard = vaddq_f32(hard, vbslq_f32(below, floorV, zeroV));
            }
            t = hard;
        }
        vst1q_f32(&fTgt_[b], t);
    }
#else
    const float vfOff = vf11 ? gateV * gateV * 0.02f : 0.0f;
    for (uint32_t i = 0; i < kBands; ++i)
    {
        float excess = bands_.env[i] - thr;
        if (excess < 0.0f)
            excess = 0.0f;
        float t;
        if (vf11)
        {
            t = std::sqrt(excess + vfOff);
        }
        else
        {
            const float amp = std::sqrt(bands_.env[i] > 0.0f ? bands_.env[i] : 0.0f);
            const float hard = std::sqrt(excess);
            t = hard;
            const float th = std::sqrt(thr);
            if (th > 1e-9f && amp < th)
            {
                float u = (amp - 0.65f * th) / (0.35f * th);
                u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
                const float uu = u * u * (3.0f - 2.0f * u);
                t = hard + 0.05f * amp * (1.0f - uu);
            }
        }
        fTgt_[i] = t;
    }
#endif
    for (uint32_t i = 0; i < kBands; ++i)
        fCoef_[i] = fTgt_[i] > fGate_[i] ? fAtt : fRel;
    if (vf11)
    {
        static const int8_t kPartner[kBands] = {-1, 2, 1, 4, 3, 6, 5, -1, 9, 8, -1, 12, 11, 14, 13, -1};
        for (uint32_t i = 0; i < kBands; ++i)
        {
            const int8_t pi = kPartner[i];
            if (pi > 0 && static_cast<uint32_t>(pi) > i && fTgt_[i] > 0.0f && fTgt_[pi] > 0.0f)
            {
                const float g = std::sqrt(fTgt_[i] * fTgt_[static_cast<uint32_t>(pi)]);
                fTgt_[i] = fTgt_[static_cast<uint32_t>(pi)] = g;
                fCoef_[i] = g > fGate_[i] ? fAtt : fRel;
                fCoef_[pi] = g > fGate_[pi] ? fAtt : fRel;
            }
        }
    }
}

// One control segment in Future mode: single-stage analysis, single-pole RMS-treating followers with the
// Gate threshold, synthesis after the VCA (digital order), no polarity alternation. Shares the Retro filter
// states and scratch layout, so switching modes needs no state reset beyond the coefficients.
void Vocoder::processSegmentFuture(const float* mod, const float* carrier, float* wet, uint32_t n)
{
#if defined(__ARM_NEON)
    const float32x4_t smv = vdupq_n_f32(smCoef_);
    const uint32x4_t zeroMask = vdupq_n_u32(0u);
    const uint32x4_t lpfMask = vld1q_u32(kLpfMask);
    const bool hold = hold_;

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

    // Per-sample follower: fixed power pole, then the gain approaches this tick's target
    // (fTgt_/fCoef_, set at tick boundaries by updateFutureTargets) with the per-band pole chosen
    // there. Everything continuous is per-sample and everything segmented is tick-aligned, so
    // host block splits cannot change the result (measured discipline from Retro).
    auto runFollowers = [&](uint32_t b)
    {
        float32x4_t env = vld1q_f32(&bands_.env[b]);
        const float32x4_t gg = vld1q_f32(&fGain_[b]);
        const float32x4_t tgt = vld1q_f32(&fTgt_[b]);
        const float32x4_t coef = vld1q_f32(&fCoef_[b]);
        float32x4_t gain = vld1q_f32(&fGate_[b]);
        if (! hold)
        {
            for (uint32_t k = 0; k < n; ++k)
            {
                const float32x4_t band = vld1q_f32(&envScratch_[k][b]);
                const float32x4_t r2 = vmulq_f32(band, band); // band power input
                env = vmlaq_f32(env, smv, vsubq_f32(r2, env));
                gain = vmlaq_f32(gain, coef, vsubq_f32(tgt, gain));
                vst1q_f32(&envScratch_[k][b], vmulq_f32(gain, gg));
            }
            vst1q_f32(&bands_.env[b], env);
        }
        else
        {
            for (uint32_t k = 0; k < n; ++k)
                vst1q_f32(&envScratch_[k][b], vmulq_f32(gain, gg));
        }
        vst1q_f32(&fGate_[b], gain);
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
    // VF-11 VUD: when the modulator is unvoiced (upper-band share high, same window as the highs
    // balance), internal white noise replaces part of the carrier in the synthesis bands - the
    // hardware's voiced/unvoiced detector feeding its noise generator into the synthesis crossover.
    // Implemented as an additive noise term through the top bands' gains, computed in the wet sum
    // below from the same envScratch gains (bands 11..15 lanes), scaled by vf11Unvoiced_ (set in
    // renderSpanFuture per segment from the band-power ratio) and the Sibilance-independent level.
    // White noise per sample from one xorshift32 (scalar, once per sample - the wet sum is scalar
    // per sample anyway after the horizontal reduction).
    for (uint32_t k = 0; k < n; ++k)
    {
        const float32x4_t lo = vaddq_f32(vld1q_f32(&envScratch_[k][0]), vld1q_f32(&envScratch_[k][4]));
        const float32x4_t hi = vaddq_f32(vld1q_f32(&envScratch_[k][8]), vld1q_f32(&envScratch_[k][12]));
        const float32x4_t sum4 = vaddq_f32(lo, hi);
        float32x2_t sum2 = vadd_f32(vget_low_f32(sum4), vget_high_f32(sum4));
        sum2 = vpadd_f32(sum2, sum2);
        float wsum = vget_lane_f32(sum2, 0);
        if (engineMode_ == 2 && vf11Unvoiced_ > 0.0f)
        {
            // One-pole filtered white noise (the hardware's hiss is band-limited by the top
            // synthesis bands; a single 8 kHz-ish pole approximates their summed response).
            vf11NoiseState_ ^= vf11NoiseState_ << 13;
            vf11NoiseState_ ^= vf11NoiseState_ >> 17;
            vf11NoiseState_ ^= vf11NoiseState_ << 5;
            const float white = static_cast<float>(static_cast<int32_t>(vf11NoiseState_)) * (1.0f / 2147483648.0f);
            vf11NoiseFilt_ += 0.35f * (white - vf11NoiseFilt_);
            wsum += vf11NoiseFilt_ * vf11Unvoiced_ * 0.9f;
        }
        wet[k] = wsum;
    }

#else
    const bool hold = hold_;
    for (uint32_t k = 0; k < n; ++k)
        wet[k] = 0.0f;
    // Same law as the NEON path: per-sample power pole, gain approaches the tick target
    // (fTgt_/fCoef_ from updateFutureTargets) per sample. Scalar env pole keeps the
    // attack/release-weighted form (desktop path only; the difference is inaudible).
    const float fAtt = 1.0f - (1.0f - attCoef_) * (1.0f - attCoef_);
    const float fRel = 1.0f - (1.0f - relCoef_) * (1.0f - relCoef_);
    for (uint32_t i = 0; i < kBands; ++i)
    {
        const float a1 = bands_.anA1[i], a2 = bands_.anA2[i], a3 = bands_.anA3[i];
        const float sa1 = bands_.syA1[i], sa2 = bands_.syA2[i], sa3 = bands_.syA3[i];
        float p1 = bands_.an1S1[i], p2 = bands_.an1S2[i];
        float t1 = bands_.sy1S1[i], t2 = bands_.sy1S2[i];
        float env = bands_.env[i];
        float gain = fGate_[i];
        const float tgt = fTgt_[i];
        const float coef = fCoef_[i];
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
            if (! hold)
            {
                const float band = lpf ? v2 : v1;
                const float r2 = band * band;
                env += (r2 > env ? fAtt : fRel) * (r2 - env);
                gain += coef * (tgt - gain);
            }
            const float y = carrier[k];
            v3 = y - t2;
            const float c1 = sa1 * t1 + sa2 * v3;
            const float c2 = t2 + sa2 * t1 + sa3 * v3;
            t1 = 2.0f * c1 - t1;
            t2 = 2.0f * c2 - t2;
            const float syo = lpf ? c2 : c1; // single-stage (parked stage skipped)
            wet[k] += syo * gain * g;
            if (engineMode_ == 2 && i >= 11 && vf11Unvoiced_ > 0.0f)
            {
                vf11NoiseState_ ^= vf11NoiseState_ << 13;
                vf11NoiseState_ ^= vf11NoiseState_ >> 17;
                vf11NoiseState_ ^= vf11NoiseState_ << 5;
                const float white = static_cast<float>(static_cast<int32_t>(vf11NoiseState_)) * (1.0f / 2147483648.0f);
                vf11NoiseFilt_ += 0.35f * (white - vf11NoiseFilt_);
                wet[k] += vf11NoiseFilt_ * vf11Unvoiced_ * 0.18f * gain;
            }
        }
        bands_.an1S1[i] = p1;
        bands_.an1S2[i] = p2;
        bands_.sy1S1[i] = t1;
        bands_.sy1S2[i] = t2;
        bands_.env[i] = env;
        bands_.sm2[i] = env;
        fGate_[i] = gain;
    }
#endif
}


} // namespace syl
