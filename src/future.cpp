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
    if (engineMode_ == 2)
    {
        // VF-11 crossover edges (rev 23): the hardware's crossover points, not the Moog 1/3-octave
        // edges. Our 16 lanes sit on the hardware's 11 bands (paired lanes share a centre area);
        // Spread still widens/narrows the ladder geometrically around 190 Hz so the front panel
        // keeps working. Band 0 is the hardware's 50-190 low-pass channel.
        static const float kVfEdges[17] = {50.0f, 190.0f, 228.0f, 270.0f, 330.0f, 395.0f, 575.0f, 700.0f,
                                           845.0f, 1030.0f, 1245.0f, 1830.0f, 2280.0f, 2690.0f, 3950.0f,
                                           5810.0f, 8500.0f};
        const float base = 190.0f;
        edge[0] = 50.0f;
        for (uint32_t k = 1; k < 17; ++k)
        {
            float e = kVfEdges[k];
            edge[k] = base * std::exp2(std::log2(e / base) * w);
        }
        edge[16] = 8500.0f * std::exp2(std::log2(8500.0f / base) * (w - 1.0f));
    }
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
        const float lpHz = engineMode_ == 2 ? edge[1] : 159.0f;
        const float fA = std::min(std::max(lpHz, 20.0f), maxF);
        const float gA = std::tan(kPi * fA / fs);
        bands_.anA1[0] = 1.0f / (1.0f + gA * (gA + kLp));
        bands_.anA2[0] = gA * bands_.anA1[0];
        bands_.anA3[0] = gA * bands_.anA2[0];
        bands_.anB1[0] = topA1;
        bands_.anB2[0] = topA2;
        bands_.anB3[0] = topA3;
        const float fS = std::min(std::max(lpHz * std::exp2(shiftOct), 20.0f), maxF);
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
    if (engineMode_ == 2)
    {
        // VF-11 voicing (rev 19): the hardware units are 11-band crossover vocoders (50 Hz-12.7 kHz,
        // half-octave centres 100...9000 Hz). Our 16 bands group onto those centres with a dark,
        // resonant tilt: strong lows, gentle mid scoop, rolled-off top. Trim by nearest VF centre;
        // the follower links the paired bands' envelopes (see runFollowers) so the ear hears eleven
        // bands, not sixteen.
        static const float kVf11Trim[kBands] = {
            1.00f, // b0  LP 50-190        -> VF 100
            0.85f, // b1  190-228          -> VF 225 (lower half)
            1.00f, // b2  228-270          -> VF 225 (upper half)
            0.85f, // b3  270-330          -> VF 330 (lower half)
            1.00f, // b4  330-395          -> VF 330 (upper half)
            1.00f, // b5  395-575          -> VF 470
            0.85f, // b6  575-700          -> VF 700 (lower half)
            1.00f, // b7  700-845          -> VF 700 (upper half)
            0.85f, // b8  845-1030         -> VF 1030 (lower half)
            1.00f, // b9  1030-1245        -> VF 1030 (upper half)
            1.00f, // b10 1245-1830        -> VF 1500
            0.85f, // b11 1830-2280        -> VF 2280 (lower half)
            1.00f, // b12 2280-2690        -> VF 2280 (upper half)
            0.90f, // b13 2690-3950        -> VF 3300
            0.85f, // b14 3950-5810        -> VF 4700
            0.58f  // b15 5810-8500+       -> VF 9000 HP (rolled off, the hardware top is quiet)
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
    // VF-11 Filter offset (rev 23): the hardware adds the offset to the envelope *control voltage*
    // after detection, so gain = sqrt(max(env-thr,0)) + off with off from the Gate knob. At the
    // preset's Gate (0.35) the bleed is a whisper of carrier at silence - the manual's setup point.
    const float vfOff = vf11 ? gateV * 0.007f : 0.0f;
    for (uint32_t i = 0; i < kBands; ++i)
    {
        float excess = bands_.env[i] - thr;
        if (excess < 0.0f)
            excess = 0.0f;
        float t = std::sqrt(excess) + vfOff;
        if (hold_)
            t = fGate_[i];
        fTgt_[i] = t;
        fCoef_[i] = t > fGate_[i] ? fAtt : fRel;
    }
    if (vf11 && !hold_)
    {
        static const int8_t kPartner[kBands] = {-1, 2, 1, 4, 3, 6, 5, -1, 9, 8, -1, 12, 11, 14, 13, -1};
        for (uint32_t i = 0; i < kBands; ++i)
        {
            const int8_t pi = kPartner[i];
            if (pi > 0 && static_cast<uint32_t>(pi) > i && fTgt_[i] > 0.0f && fTgt_[pi] > 0.0f)
            {
                const float g = std::sqrt(fTgt_[i] * fTgt_[static_cast<uint32_t>(pi)]);
                fTgt_[i] = fTgt_[static_cast<uint32_t>(pi)] = g;
                // Re-derive both coefficients against the linked target.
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
    // VF-11 VUD noise (rev 23): one filtered-white-noise sample per frame, generated once per segment
    // in mode 2 so every band group shares the same sequence (block-split invariant: the sequence
    // depends only on sample index). Injected per-band at the synthesis VCA inputs below.
    float vfNoise[kSeg] = {};
    if (engineMode_ == 2 && vf11Unvoiced_ > 0.0f)
    {
        for (uint32_t k = 0; k < n; ++k)
        {
            vf11NoiseState_ ^= vf11NoiseState_ << 13;
            vf11NoiseState_ ^= vf11NoiseState_ >> 17;
            vf11NoiseState_ ^= vf11NoiseState_ << 5;
            const float white = static_cast<float>(static_cast<int32_t>(vf11NoiseState_)) * (1.0f / 2147483648.0f);
            vf11NoiseFilt_ += 0.35f * (white - vf11NoiseFilt_);
            vfNoise[k] = vf11NoiseFilt_;
        }
    }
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

    // Follower + synthesis fused per group (rev 21 optimisation, sound locked): analysis stays a
    // separate pass (register discipline), but the follower no longer round-trips gains through
    // envScratch - the synthesis filter consumes the gain register directly in the same loop.
    // Identical intrinsics in identical order per sample; only the scratch store/load pair and
    // the second loop's overhead are removed. Kept only while the bench and the audio hash agree.
    const auto runFollowerSynthesisT = [&](auto lpfTag, uint32_t b, auto vfTag)
    {
        constexpr bool LPF = decltype(lpfTag)::value;
        const float32x4_t a1 = vld1q_f32(&bands_.syA1[b]);
        const float32x4_t a2 = vld1q_f32(&bands_.syA2[b]);
        const float32x4_t a3 = vld1q_f32(&bands_.syA3[b]);
        const uint32x4_t sel = LPF ? lpfMask : zeroMask;
        float32x4_t sp1 = vld1q_f32(&bands_.sy1S1[b]);
        float32x4_t sp2 = vld1q_f32(&bands_.sy1S2[b]);
        float32x4_t env = vld1q_f32(&bands_.env[b]);
        const float32x4_t gg = vld1q_f32(&fGain_[b]);
        const float32x4_t tgt = vld1q_f32(&fTgt_[b]);
        const float32x4_t coef = vld1q_f32(&fCoef_[b]);
        float32x4_t gain = vld1q_f32(&fGate_[b]);
        constexpr bool VF = decltype(vfTag)::value;
        const float vcaU = (VF && b >= 12) ? vf11Unvoiced_ : 0.0f;
        for (uint32_t k = 0; k < n; ++k)
        {
            float32x4_t vca;
            if (! hold)
            {
                const float32x4_t band = vld1q_f32(&envScratch_[k][b]);
                const float32x4_t r2 = vmulq_f32(band, band); // band power input
                env = vmlaq_f32(env, smv, vsubq_f32(r2, env));
                gain = vmlaq_f32(gain, coef, vsubq_f32(tgt, gain));
                vca = vmulq_f32(gain, gg);
            }
            else
            {
                vca = vmulq_f32(gain, gg);
            }
            // Mode 1 (digital): filter first, gain after. Mode 2 (VF-11 hardware order): the VCA
            // precedes the synthesis band-pass, so bands ring naturally after the envelope closes.
            float32x4_t y;
            if constexpr (VF)
            {
                // Per-band VUD replacement (groups b>=12, bands 12-15): the noise takes over the VCA
                // input as the unvoiced amount rises, through the same synthesis band-passes.
                const float blended = carrier[k] * (1.0f - vcaU) + vfNoise[k] * vcaU * 2.2f;
                y = vmulq_f32(vdupq_n_f32(blended), vca);
            }
            else
            {
                y = vdupq_n_f32(carrier[k]);
            }
            float32x4_t v3 = vsubq_f32(y, sp2);
            float32x4_t v1 = vaddq_f32(vmulq_f32(a1, sp1), vmulq_f32(a2, v3));
            float32x4_t v2 = vaddq_f32(vaddq_f32(sp2, vmulq_f32(a2, sp1)), vmulq_f32(a3, v3));
            sp1 = vsubq_f32(vaddq_f32(v1, v1), sp1);
            sp2 = vsubq_f32(vaddq_f32(v2, v2), sp2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1; // single-stage (parked stage skipped)
            vst1q_f32(&envScratch_[k][b], VF ? band : vmulq_f32(band, vca));
        }
        if (! hold)
            vst1q_f32(&bands_.env[b], env);
        vst1q_f32(&bands_.sy1S1[b], sp1);
        vst1q_f32(&bands_.sy1S2[b], sp2);
        vst1q_f32(&fGate_[b], gain);
    };

    if (engineMode_ == 2)
    {
        for (uint32_t b = 0; b < kBands; b += 4)
        {
            if (b == 0)
            {
                runAnalysisFilter(std::true_type{}, b);
                runFollowerSynthesisT(std::true_type{}, b, std::true_type{});
            }
            else
            {
                runAnalysisFilter(std::false_type{}, b);
                runFollowerSynthesisT(std::false_type{}, b, std::true_type{});
            }
        }
    }
    else
    {
        for (uint32_t b = 0; b < kBands; b += 4)
        {
            if (b == 0)
            {
                runAnalysisFilter(std::true_type{}, b);
                runFollowerSynthesisT(std::true_type{}, b, std::false_type{});
            }
            else
            {
                runAnalysisFilter(std::false_type{}, b);
                runFollowerSynthesisT(std::false_type{}, b, std::false_type{});
            }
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
        // (VF-11 VUD noise now enters per-band at the synthesis VCA inputs; see runFollowerSynthesis.)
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
            const float y = engineMode_ == 2 ? ((i >= 12 ? carrier[k] * (1.0f - vf11Unvoiced_) + vfNoise[k] * vf11Unvoiced_ * 2.2f : carrier[k]) * gain * g) : carrier[k];
            v3 = y - t2;
            const float c1 = sa1 * t1 + sa2 * v3;
            const float c2 = t2 + sa2 * t1 + sa3 * v3;
            t1 = 2.0f * c1 - t1;
            t2 = 2.0f * c2 - t2;
            const float syo = lpf ? c2 : c1; // single-stage (parked stage skipped)
            wet[k] += (engineMode_ == 2 ? syo : syo * gain * g);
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
