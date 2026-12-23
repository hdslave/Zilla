// SPDX-License-Identifier: MIT
// Zilla's single-stage banks share filter arithmetic and storage. Each
// instrument has its own centres, envelope timing and excitation path.
#include "vocoder.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#if defined(__aarch64__)
#include "bank_neon.h"
#endif
#endif

namespace zilla
{

void Vocoder::updateFutureBankCoefficients(float shift, float spread, float sharp)
{
    const bool mam = engineMode_ == 2, modular = engineMode_ == 4;
    // The two analogue rows follow the panel labels. The modular end
    // channels are low-pass and high-pass. The rack uses eleven band-passes.
    static constexpr float rack[] = {100,225,330,470,700,1030,1500,2200,3300,4700,9000};
    static constexpr float organ[] = {180,250,350,500,700,1000,1400,2000,2800,3900};
    static constexpr float digital[] = {136,170,220,285,370,475,606,770,972,1220,1550,1970,2500,3200,4300,6050};
    static constexpr float rackTrim[] = {0.47f,0.78f,0.99f,1.17f,1.68f,2.09f,2.39f,2.36f,2.04f,1.52f,0.63f};
    static constexpr float organTrim[] = {0.36f,0.89f,1.03f,1.14f,1.19f,1.27f,1.46f,1.52f,1.45f};
    static constexpr float presence[] = {0.24f,0.76f,0.81f,0.86f,0.95f,1,1.10f,1.18f,
                                         1.27f,1.44f,1.63f,1.75f,1.91f,2.07f,2.12f,1.96f};
    const float fs = static_cast<float>(sampleRate_);
    const float *centres = mam ? rack : modular ? organ : digital;
    const float *weight = mam ? rackTrim : modular ? organTrim : presence;
    const uint32_t count = mam ? 11 : modular ? 9 : 16;
    // Shift only changes synthesis. The unshifted row depends on the
    // bank and Spread, including the modular high-pass at index 9.
    // Tolerance detunes digital oscillators but only scatters analogue filters.
    const bool retune = spread != lastSpread_ || sharp != lastSharp_ ||
                        ((mam || modular) && tolT_.value() != lastTol_);
    if (!retune && shift == lastShift_)
        return;
    if (spread != lastSpread_)
    {
        const float stretch = 0.8f + 0.4f * spread;
        for (uint32_t i = 0; i < count + (modular ? 1u : 0u); ++i)
            bankHz_[i] = centres[0] * std::pow(centres[i] / centres[0], stretch);
        // Disconnect the SIMD padding lanes when selecting a bank.
        for (uint32_t i = count; i < kBands; ++i)
        {
            bands_.anA1[i] = bands_.anA2[i] = bands_.anA3[i] = 0;
            bands_.syA1[i] = bands_.syA2[i] = bands_.syA3[i] = fGain_[i] = 0;
        }
    }
    const float ratio = std::exp2(shift / 12);
    if (retune)
        futureQ_ = (mam ? 3.45f : modular ? 4.1f : 5.1f) * std::exp2(2.0f * (sharp - 0.5f));
    const float q = futureQ_;
    const float makeup = mam ? kVf11Makeup : modular ? 19.5f : kFutureMakeup;
    const float scatter = mam || modular ? tolT_.value() : 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const float hz = bankHz_[i];
        const bool lp = i == 0 && !mam;
        const float qa = lp ? 0.707107f : mam && i == 0 ? 0.81f : mam && i == 10 ? 1.45f : q;
        const float qs = !lp && engineMode_ == 1 ? 2.25f + 2.55f * sharp : qa;
        // Fixed parts tolerances. Tuning an analysis filter does not
        // precisely track the corresponding synthesis filter.
        if (retune)
        {
            const float fa = hz * (1 + 0.075f * scatter * kScatterPitchA[i]);
            const float ga = std::tan(kPi * std::min(0.42f, fa / fs));
            bands_.anA1[i] = 1 / (1 + ga * (ga + 1 / qa));
            bands_.anA2[i] = ga * bands_.anA1[i];
            bands_.anA3[i] = ga * bands_.anA2[i];
            fGain_[i] = makeup * weight[i] * (1 + 0.16f * scatter * kScatterGain[i]) / (lp ? 1 : qa * qs);
        }
        const float fsyn = engineMode_ == 1 ? hz * ratio : hz * ratio * (1 + 0.075f * scatter * kScatterPitchS[i]);
        const float gs = std::tan(kPi * std::min(0.42f, fsyn / fs));
        bands_.syA1[i] = 1 / (1 + gs * (gs + 1 / qs));
        bands_.syA2[i] = gs * bands_.syA1[i];
        bands_.syA3[i] = gs * bands_.syA2[i];
    }
    if (modular)
    {
        const float edge = bankHz_[9];
        if (retune)
            topAnalysis_.set(edge * (1 + 0.075f * scatter * kScatterPitchA[9]), 0.3083f, fs);
        topSynthesis_.set(edge * ratio * (1 + 0.075f * scatter * kScatterPitchS[9]), 0.3083f, fs);
    }
}

void Vocoder::updateFutureTargets()
{
    const bool mam = engineMode_ == 2, modular = engineMode_ == 4;
    const float gateV = gateT_.value();
    const float floor = (mam ? 0.075f : modular ? 0.042f : 0.19f) * gateV * gateV * gateV;
    const uint32_t count = mam ? 11 : modular ? 10 : 16;
    // A smooth contrast curve cleans up remote leakage from a strong
    // partial. The reference follows the peak of the analysis bank.
    float reference = 1e-12f;
    if (engineMode_ == 1)
        for (uint32_t i = 1; i < count; ++i)
            reference = std::max(reference, bands_.env[i]);
    const float focus = 0.002f + 0.027f * sharpT_.value();
    // One slow contour underneath the syllables. Confine it to the
    // vowel bands so neither the bass nor consonants build up. The
    // contour follows the current chord even through a brief speech gap.
    static constexpr float sustain[kBands] = {0,0,0,0.05f,0.10f,0.19f,0.28f,0.32f,
                                             0.35f,0.35f,0.33f,0.27f,0.18f,0,0,0};
    const float rise = kControlFrames * smCoef_ * 0.085f;
    // With long user releases the main envelope already bridges words.
    const float fall = kControlFrames * std::clamp(0.01f * smCoef_, 0.29f * relCoef_, relCoef_);
    // The banks use different centre frequencies. Keep the focus on
    // moving vowels and let the fast upper channels handle consonants.
    static constexpr float rack[] = {0.26f,0.03f,0.09f,0.29f,0.54f,0.67f,0.86f,0.77f,0.43f,0.11f,0.06f};
    static constexpr float organ[] = {0.35f,0.18f,0.16f,0.23f,0.41f,0.65f,0.70f,0.54f,0.24f,0.07f};
    static constexpr float digital[] = {0.14f,0.08f,0.05f,0,0.06f,0.12f,0.22f,0.28f,
                                         0.36f,0.54f,0.75f,0.92f,0.91f,0.69f,0.32f,0.16f};
    const float* shape = mam ? rack : modular ? organ : digital;
    const float detail = detailT_.value();
    const float middleFloor = floor * floor * futureQ_ * futureQ_;
    const float referencePower = focus * reference;
    const float breathTrim = 1.08f - 0.52f * futHighsGain_;
    const bool future = engineMode_ == 1;
    for (uint32_t i = 0; i < count; ++i)
    {
        const bool high = modular && i == 9;
        const float threshold = i == 0 || high ? floor * floor :
                                mam && i == 10 ? floor * floor * 1.45f * 1.45f : middleFloor;
        const float previous = high ? topVolume_ : fGate_[i];
        float excess = (high ? topPower_ : bands_.env[i]) - threshold;
        if (future && i >= 2 && i + 1 < kBands)
        {
            // Suppress skirts without punching holes in adjacent formants.
            const float neighbours = bands_.env[i - 1] + bands_.env[i + 1];
            excess -= std::min(0.54f * bands_.env[i], 0.046f * neighbours);
        }
        float target = std::sqrt(std::max(0.0f, excess));
        if (future && i > 0)
        {
            const float power = bands_.env[i];
            const float contrast = power / (power + referencePower);
            // Articulate breath through the dedicated HPF path instead
            // of playing the noise as a sustained, pitched whistle.
            target *= (0.18f + 0.87f * contrast) * breathTrim;
            if (!glass_ && !hold_ && sustain[i] > 0)
            {
                float& vowel = vowel_[i];
                vowel += (target > vowel ? rise : fall) * (target - vowel);
                target += sustain[i] * (vowel - target);
            }
        }
        if (detail > 0 && !hold_)
            target *= articulate(i, target, shape[i]);
        if (hold_)
            target = previous;
        fTgt_[i] = target;
        float attack, release;
        if (mam || modular)
        {
            // Rack consonants close quickly. The choir has slower legato
            // vowels but a quicker high-pass channel.
            const float response = 1 + 0.26f * tolT_.value() * kScatterGain[i];
            const float position = static_cast<float>(i) * 0.1f;
            attack = response * (mam ? 0.84f + 1.55f * (1 - attackT_.value()) + 0.42f * position :
                                 high ? 1.9f : 0.55f + 0.34f * position);
            release = response * (mam ? 1.24f + 0.98f * position : high ? 1.6f : 0.34f + 0.21f * position);
        }
        else if (glass_)
        {
            attack = 1.34f;
            release = 0.90f;
        }
        else
        {
            // Smooth low vowel transitions without stretching an S or T.
            const float treble = std::clamp((static_cast<float>(i) - 6) * 0.125f, 0.0f, 1.0f);
            attack = 0.58f + 0.79f * treble + 0.24f * detail * treble;
            release = 0.65f + 0.49f * treble + 0.28f * detail * (1 - treble);
        }
        fCoef_[i] = std::min(1.0f, target > previous ? attCoef_ * attack : relCoef_ * release);
    }
}

// The tenth modular channel has independent analysis and synthesis high
// passes. The direct sibilance control stays separate from its envelope.
void Vocoder::processTop(const float* mod, const float* carrier, float* wet, uint32_t n)
{
    for (uint32_t k = 0; k < n; ++k)
    {
        float lo, bp, hp;
        topMod_.run(topAnalysis_, mod[k], lo, bp, hp);
        if (!hold_)
        {
            topPower_ += smCoef_ * (hp * hp - topPower_);
            topVolume_ += fCoef_[9] * (fTgt_[9] - topVolume_);
        }
        topCarrier_.run(topSynthesis_, carrier[k], lo, bp, hp);
        wet[k] += 11.5f * hp * topVolume_;
    }
}

void Vocoder::processSegmentFuture(const float* mod, const float* carrier, float* wet, uint32_t n)
{
    const bool mam = engineMode_ == 2, modular = engineMode_ == 4;
    // A single noise source feeds the same physical filter bank as the
    // oscillator. Buzz bypasses the discriminator and Hiss mutes the VCO.
    float unvoiced[kSeg];
    if (mam)
    {
        const float amount = hissMode_ == 0 ? 0 : vf11Unvoiced_;
        for (uint32_t k = 0; k < n; ++k)
        {
            vf11NoiseState_ ^= vf11NoiseState_ << 13;
            vf11NoiseState_ ^= vf11NoiseState_ >> 17;
            vf11NoiseState_ ^= vf11NoiseState_ << 5;
            const float white = static_cast<float>(static_cast<int32_t>(vf11NoiseState_)) * (1.0f / 2147483648.0f);
            vf11NoiseFilt_ += 0.23f * (white - vf11NoiseFilt_);
            const float hiss = 0.215f * (white - vf11NoiseFilt_) * hissGainBuf_[k];
            unvoiced[k] = carrier[k] + amount * (hiss - carrier[k]);
        }
        carrier = unvoiced;
    }
    // Use a common per-band stereo field, with centred fundamentals.
    alignas(16) static constexpr float pan[kBands] = {
        0,0,0,-0.14f,0.29f,0.48f,-0.44f,-0.65f,0.62f,0.78f,-0.71f,-0.83f,0.76f,0.92f,-0.9f,-0.62f
    };
#if defined(__ARM_NEON)
    const uint32_t lanes = engineMode_ == 1 ? 16 : 12;
    const float32x4_t smv = vdupq_n_f32(smCoef_);
    const uint32x4_t zeroMask = vdupq_n_u32(0u);
    const uint32x4_t lpfMask = vld1q_u32(kLpfMask);
    const bool hold = hold_;

#if defined(__aarch64__)
    // With 32 vector registers both filters fit in the same loop.
    // Keep advancing analysis during Hold so release resumes in phase.
    for (uint32_t b = 0; b < lanes; b += 4)
    {
        const auto mask = (b == 0 && !mam) ? lpfMask : zeroMask;
        BankSection analysisA(b, bands_.anA1, bands_.anA2, bands_.anA3, bands_.an1S1, bands_.an1S2);
        BankSection synthesisA(b, bands_.syA1, bands_.syA2, bands_.syA3, bands_.sy1S1, bands_.sy1S2);
        auto env = vld1q_f32(bands_.env + b), gain = vld1q_f32(fGate_ + b);
        const auto gg = vld1q_f32(fGain_ + b), tgt = vld1q_f32(fTgt_ + b), coef = vld1q_f32(fCoef_ + b);
        for (uint32_t k = 0; k < n; ++k)
        {
            const auto input = analysisA.run(vdupq_n_f32(mod[k]), mask);
            const auto output = synthesisA.run(vdupq_n_f32(carrier[k]), mask);
            if (!hold)
            {
                env = vmlaq_f32(env, smv, vsubq_f32(vmulq_f32(input, input), env));
                gain = vmlaq_f32(gain, coef, vsubq_f32(tgt, gain));
            }
            vst1q_f32(&envRow(k)[b], vmulq_f32(output, vmulq_f32(gain, gg)));
        }
        analysisA.store(b, bands_.an1S1, bands_.an1S2);
        synthesisA.store(b, bands_.sy1S1, bands_.sy1S2);
        vst1q_f32(bands_.env + b, env);
        vst1q_f32(fGate_ + b, gain);
    }
#else
    // ARMv7 VMLA rounds its multiply before the add. This keeps the
    // two scalar roundings and the original low-pass accumulation order.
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
            float32x4_t v1 = vmlaq_f32(vmulq_f32(a1, p1), a2, v3);
            float32x4_t v2 = vmlaq_f32(vmlaq_f32(p2, a2, p1), a3, v3);
            p1 = vsubq_f32(vaddq_f32(v1, v1), p1);
            p2 = vsubq_f32(vaddq_f32(v2, v2), p2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1;
            vst1q_f32(&envRow(k)[b], band);
        }
        vst1q_f32(&bands_.an1S1[b], p1);
        vst1q_f32(&bands_.an1S2[b], p2);
    };

    // Consume each group's detector gains while the synthesis filter is live.
    const auto runFollowerSynthesisT = [&](auto lpfTag, uint32_t b)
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
        for (uint32_t k = 0; k < n; ++k)
        {
            float32x4_t vca;
            if (! hold)
            {
                const float32x4_t band = vld1q_f32(&envRow(k)[b]);
                const float32x4_t r2 = vmulq_f32(band, band); // band power input
                env = vmlaq_f32(env, smv, vsubq_f32(r2, env));
                gain = vmlaq_f32(gain, coef, vsubq_f32(tgt, gain));
                vca = vmulq_f32(gain, gg);
            }
            else
            {
                vca = vmulq_f32(gain, gg);
            }
            const float32x4_t y = vdupq_n_f32(carrier[k]);
            float32x4_t v3 = vsubq_f32(y, sp2);
            float32x4_t v1 = vmlaq_f32(vmulq_f32(a1, sp1), a2, v3);
            float32x4_t v2 = vmlaq_f32(vmlaq_f32(sp2, a2, sp1), a3, v3);
            sp1 = vsubq_f32(vaddq_f32(v1, v1), sp1);
            sp2 = vsubq_f32(vaddq_f32(v2, v2), sp2);
            const float32x4_t band = LPF ? vbslq_f32(sel, v2, v1) : v1;
            vst1q_f32(&envRow(k)[b], vmulq_f32(band, vca));
        }
        if (! hold)
            vst1q_f32(&bands_.env[b], env);
        vst1q_f32(&bands_.sy1S1[b], sp1);
        vst1q_f32(&bands_.sy1S2[b], sp2);
        vst1q_f32(&fGate_[b], gain);
    };

    for (uint32_t b = 0; b < lanes; b += 4)
    {
        if (b == 0 && !mam)
        {
            runAnalysisFilter(std::true_type{}, b);
            runFollowerSynthesisT(std::true_type{}, b);
        }
        else
        {
            runAnalysisFilter(std::false_type{}, b);
            runFollowerSynthesisT(std::false_type{}, b);
        }
    }
#endif
    auto sum = [](float32x4_t x) {
        auto pair = vadd_f32(vget_low_f32(x), vget_high_f32(x));
        return vget_lane_f32(vpadd_f32(pair, pair), 0);
    };
    for (uint32_t k = 0; k < n; ++k)
    {
        const float* row = envRow(k);
        const auto a = vld1q_f32(row), b = vld1q_f32(row + 4), c = vld1q_f32(row + 8);
        const auto d = lanes == 16 ? vld1q_f32(row + 12) : vdupq_n_f32(0);
        wet[k] = sum(vaddq_f32(vaddq_f32(a, b), vaddq_f32(c, d)));
        if (engineMode_ == 1)
        {
            auto side = vmulq_f32(a, vld1q_f32(pan));
            side = vmlaq_f32(side, b, vld1q_f32(pan + 4));
            side = vmlaq_f32(side, c, vld1q_f32(pan + 8));
            spectralSide_[k] = sum(vmlaq_f32(side, d, vld1q_f32(pan + 12)));
        }
    }
#else
    const uint32_t count = mam ? 11 : modular ? 9 : 16;
    std::fill_n(spectralSide_, n, 0.0f);
    const bool hold = hold_;
    for (uint32_t k = 0; k < n; ++k)
        wet[k] = 0.0f;
    // Same law as the NEON path: per-sample power pole, gain approaches the tick target
    // (fTgt_/fCoef_ from updateFutureTargets) per sample on both builds.
    for (uint32_t i = 0; i < count; ++i)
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
        const bool lpf = i == 0 && !mam;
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
                env += smCoef_ * (r2 - env);
                gain += coef * (tgt - gain);
            }
            const float y = carrier[k];
            v3 = y - t2;
            const float c1 = sa1 * t1 + sa2 * v3;
            const float c2 = t2 + sa2 * t1 + sa3 * v3;
            t1 = 2.0f * c1 - t1;
            t2 = 2.0f * c2 - t2;
            const float syo = lpf ? c2 : c1;
            const float sample = syo * (gain * g);
            wet[k] += sample;
            if (engineMode_ == 1)
                spectralSide_[k] += sample * pan[i];
        }
        bands_.an1S1[i] = p1;
        bands_.an1S2[i] = p2;
        bands_.sy1S1[i] = t1;
        bands_.sy1S2[i] = t2;
        bands_.env[i] = env;

        fGate_[i] = gain;
    }
#endif
    if (modular)
        processTop(mod, carrier, wet, n);
}


} // namespace zilla
