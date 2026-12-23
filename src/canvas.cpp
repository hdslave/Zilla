// SPDX-License-Identifier: MIT
#include "canvas.h"

#include <algorithm>
#include <array>
#include <cstdlib>

#if defined(__ARM_NEON) && !defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace zilla
{

Rect Rect::intersect(const Rect& o) const
{
    const int x0 = std::max(x, o.x), y0 = std::max(y, o.y);
    const int x1 = std::min(x + w, o.x + o.w), y1 = std::min(y + h, o.y + o.h);
    return x1 > x0 && y1 > y0 ? Rect{x0, y0, x1 - x0, y1 - y0} : Rect{};
}

Rect Rect::unite(const Rect& o) const
{
    if (empty())
        return o;
    if (o.empty())
        return *this;
    const int x0 = std::min(x, o.x), y0 = std::min(y, o.y);
    const int x1 = std::max(x + w, o.x + o.w), y1 = std::max(y + h, o.y + o.h);
    return {x0, y0, x1 - x0, y1 - y0};
}

Canvas::Canvas(uint32_t* pixels, int width, int height, int stride)
    : px_(pixels), w_(width), h_(height), stride_(stride), clip_{0, 0, width, height}
{
}

void Canvas::fill(const Rect& r, uint32_t c)
{
    const Rect a = r.intersect(clip_);
#if defined(__ARM_NEON) && !defined(__aarch64__)
    if (a.empty())
        return;
    // The screen API guarantees pixel alignment, but pitch may include padding.
    const auto colour = vdupq_n_u32(c);
    for (int y = a.y; y < a.y + a.h; ++y)
    {
        uint32_t* out = px_ + y * stride_ + a.x;
        int left = a.w;
        for (; left >= 16; left -= 16, out += 16)
        {
            vst1q_u32(out, colour);
            vst1q_u32(out + 4, colour);
            vst1q_u32(out + 8, colour);
            vst1q_u32(out + 12, colour);
        }
        for (; left >= 4; left -= 4, out += 4)
            vst1q_u32(out, colour);
        if (left & 2)
        {
            out[0] = out[1] = c;
            out += 2;
        }
        if (left & 1)
            *out = c;
    }
#else
    for (int y = a.y; y < a.y + a.h; ++y)
        std::fill_n(px_ + y * stride_ + a.x, a.w, c);
#endif
}

void Canvas::outline(const Rect& r, uint32_t c, int t)
{
    fill({r.x, r.y, r.w, t}, c);
    fill({r.x, r.y + r.h - t, r.w, t}, c);
    fill({r.x, r.y, t, r.h}, c);
    fill({r.x + r.w - t, r.y, t, r.h}, c);
}

void Canvas::line(int x0, int y0, int x1, int y1, uint32_t c, int t)
{
    // Bresenham's line, drawn with a square brush of t x t pixels.
    const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;)
    {
        fill({x0 - t / 2, y0 - t / 2, t, t}, c);
        if (x0 == x1 && y0 == y1)
            return;
        const int e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
    }
}

void Canvas::disc(int cx, int cy, int r, uint32_t c)
{
    for (int y = -r; y <= r; ++y)
    {
        int half = 0;
        while ((half + 1) * (half + 1) + y * y <= r * r)
            ++half;
        fill({cx - half, cy + y, 2 * half + 1, 1}, c);
    }
}

// A fractional stroke for the panel lettering and small pictograms. Work
// within the clip and use squared distance for one pixel of edge coverage.
void Canvas::stroke(float x0, float y0, float x1, float y1, uint32_t ink, float weight)
{
    const float outer = 0.5f * (weight + 1), edge = outer * outer;
    const float dx = x1 - x0, dy = y1 - y0;
    const float inv = 1.0f / std::max(0.0001f, dx * dx + dy * dy);
    const int xMin = std::max(clip_.x, int(std::min(x0, x1) - outer));
    const int yMin = std::max(clip_.y, int(std::min(y0, y1) - outer));
    const int xMax = std::min(clip_.x + clip_.w, int(std::max(x0, x1) + outer) + 1);
    const int yMax = std::min(clip_.y + clip_.h, int(std::max(y0, y1) + outer) + 1);
    const float slope = 256 / weight;
#if defined(__ARM_NEON) && !defined(__aarch64__)
    // Project four pixel centres at a time. Preserve the scalar operation
    // order, truncation and packed-channel rounding at the stroke edges.
    const uint32x4_t opaque = vdupq_n_u32(0xff000000);
    const float32x4_t zero = vdupq_n_f32(0.f), one = vdupq_n_f32(1.f);
    const float32x4_t delta = {0.f, 1.f, 2.f, 3.f};
#endif
    for (int y = yMin; y < yMax; ++y)
    {
        int x = xMin;
#if defined(__ARM_NEON) && !defined(__aarch64__)
        const auto py = vdupq_n_f32(y - y0);
        for (; x + 4 <= xMax; x += 4)
        {
            const auto px = vsubq_f32(vaddq_f32(vdupq_n_f32(float(x)), delta), vdupq_n_f32(x0));
            const auto dot = vaddq_f32(vmulq_n_f32(px, dx), vmulq_n_f32(py, dy));
            const auto t = vmaxq_f32(zero, vminq_f32(one, vmulq_n_f32(dot, inv)));
            const auto u = vsubq_f32(px, vmulq_n_f32(t, dx));
            const auto v = vsubq_f32(py, vmulq_n_f32(t, dy));
            const auto remaining = vsubq_f32(vdupq_n_f32(edge), vmulq_f32(u, u));
            const auto coverage = vsubq_f32(remaining, vmulq_f32(v, v));
            const auto mask = vcgtq_f32(coverage, zero);
            const auto a = vminq_u32(vdupq_n_u32(256), vcvtq_u32_f32(vmulq_n_f32(vmaxq_f32(coverage, zero), slope)));
            uint32_t* out = px_ + y * stride_ + x;
            const auto dest = vld1q_u32(out);
            auto channel = [&](uint32_t bits) {
                const auto part = vandq_u32(dest, vdupq_n_u32(bits));
                const auto diff = vsubq_u32(vdupq_n_u32(ink & bits), part);
                const auto sum = vmlaq_u32(vshlq_n_u32(part, 8), diff, a);
                return vandq_u32(vshrq_n_u32(sum, 8), vdupq_n_u32(bits));
            };
            const auto rgb = vorrq_u32(channel(0xff00ff), channel(0xff00));
            vst1q_u32(out, vbslq_u32(mask, vorrq_u32(opaque, rgb), dest));
        }
#endif
        for (; x < xMax; ++x)
        {
            const float t = std::clamp(((x - x0) * dx + (y - y0) * dy) * inv, 0.f, 1.f);
            const float u = (x - x0) - t * dx, v = (y - y0) - t * dy;
            const float coverage = edge - u * u - v * v;
            if (coverage <= 0)
                continue;
            auto& pixel = px_[y * stride_ + x];
            const unsigned a = std::min(256u, unsigned(coverage * slope));
            auto channel = [&](unsigned mask) {
                return (((ink & mask) * a + (pixel & mask) * (256 - a)) >> 8) & mask;
            };
            pixel = 0xff000000 | channel(0xff00ff) | channel(0xff00);
        }
    }
}

namespace
{
#include "panel_assets.inc"

const Glyph& glyph(char ch, int h)
{
    if (ch >= 'a' && ch <= 'z')
        return lettering[h - 7]['Z' - ' ' + 1 + ch - 'a'];
    return lettering[h - 7][(ch >= ' ' && ch <= 'Z' ? ch : '?') - ' '];
}

int tracking(int h, char next) { return h <= 9 || (h <= 13 && next >= 'a' && next <= 'z') ? 1 : 2; }
} // namespace

int Canvas::textWidth(const char* s, int height)
{
    const int h = std::clamp(height, 7, 16);
    int width = 0;
    for (; *s; ++s)
        width += glyph(*s, h).width + (s[1] ? tracking(h, s[1]) : 0);
    return width;
}

void Canvas::text(int x, int y, const char* s, int height, uint32_t ink)
{
    const int h = std::clamp(height, 7, 16);
    for (; *s; ++s)
    {
        const Glyph& g = glyph(*s, h);
        const auto r = Rect{x, y, g.width, g.rows}.intersect(clip_);
        for (int j = r.y; j < r.y + r.h; ++j)
        {
            int k = (j - y) * g.width + r.x - x;
            auto* row = px_ + j * stride_;
            for (int i = r.x; i < r.x + r.w; ++i, ++k)
            {
                const unsigned a = (coverage[g.offset + k / 2] >> (4 * (k & 1))) & 15;
                if (a == 0)
                    continue;
                if (a == 15)
                {
                    row[i] = ink;
                    continue;
                }
                const unsigned t = a * 17;
                auto channel = [&](unsigned mask) {
                    return (((ink & mask) * t + (row[i] & mask) * (256 - t)) >> 8) & mask;
                };
                row[i] = 0xff000000 | channel(0xff00ff) | channel(0xff00);
            }
        }
        x += g.width + tracking(h, s[1]);
    }
}

void Canvas::knob(int cx, int cy, int radius, const uint32_t* palette)
{
    static_assert(sizeof knobMask == 61 * 61);
    const int d = 2 * radius + 1;
    const auto r = Rect{cx - radius, cy - radius, d, d}.intersect(clip_);
    if (r.empty())
        return;
    const int scale = (61 << 16) / d;
    for (int y = r.y; y < r.y + r.h; ++y)
    {
        const int v = ((y - cy + radius) * scale + scale / 2) >> 16;
        const auto* mask = knobMask + 61 * v;
        auto* row = px_ + y * stride_;
        int u = (r.x - cx + radius) * scale + scale / 2;
        for (int x = r.x; x < r.x + r.w; ++x, u += scale)
            if (const int tone = mask[u >> 16])
                row[x] = palette[tone];
    }
}

} // namespace zilla
