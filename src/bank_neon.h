// SPDX-License-Identifier: MIT
#pragma once

#include <arm_neon.h>

namespace zilla
{
// A group of four state-variable filters. AArch64 can keep analysis,
// synthesis and envelope state live together across the sample loop.
struct BankSection
{
    float32x4_t a1, a2, a3, s1, s2;

    BankSection(uint32_t b, const float* c1, const float* c2, const float* c3, const float* u, const float* v)
        : a1(vld1q_f32(c1 + b)), a2(vld1q_f32(c2 + b)), a3(vld1q_f32(c3 + b)),
          s1(vld1q_f32(u + b)), s2(vld1q_f32(v + b)) {}

    float32x4_t run(float32x4_t x, uint32x4_t lowPass)
    {
        const auto d = vsubq_f32(x, s2);
        const auto bp = vaddq_f32(vmulq_f32(a1, s1), vmulq_f32(a2, d));
        const auto lp = vaddq_f32(vaddq_f32(s2, vmulq_f32(a2, s1)), vmulq_f32(a3, d));
        s1 = vsubq_f32(vaddq_f32(bp, bp), s1);
        s2 = vsubq_f32(vaddq_f32(lp, lp), s2);
        return vbslq_f32(lowPass, lp, bp);
    }

    void store(uint32_t b, float* u, float* v) const
    {
        vst1q_f32(u + b, s1);
        vst1q_f32(v + b, s2);
    }
};
} // namespace zilla
