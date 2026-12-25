// SPDX-License-Identifier: MIT
#include "canvas.h"

#include <algorithm>
#include <cmath>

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

// A fractional stroke for the small pictograms. Work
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

const Lettering& lettering(Canvas::Font font) { return font == Canvas::Title ? audiowide : barlow; }

const Glyph& glyph(const Lettering& l, char ch, int h)
{
    if (ch < ' ' || ch > l.last)
        ch = '?';
    return l.glyphs[(h - l.low) * (l.last - ' ' + 1) + ch - ' '];
}

int tracking(Canvas::Font font, int h, char next)
{
    return font == Canvas::Title || h <= 9 || (h <= 13 && next >= 'a' && next <= 'z') ? 1 : 2;
}

// Paints a row of a shape with round corners: part(from, to) for the span that is whole, and soft(x) for each pixel of
// a corner.
template <class Part, class Soft> void roundedRow(const Rect& r, const Rect& a, float radius, int y, Part part, Soft soft)
{
    const int cut = y < r.y + radius || y >= r.y + r.h - radius ? int(std::ceil(radius)) : 0;
    const int from = std::clamp(r.x + cut, a.x, a.x + a.w), to = std::clamp(r.x + r.w - cut, from, a.x + a.w);
    for (int x = a.x; x < from; ++x)
        soft(x);
    part(from, to);
    for (int x = to; x < a.x + a.w; ++x)
        soft(x);
}

bool corner(const Rect& r, float radius, int x, int y)
{
    return (x < r.x + radius || x >= r.x + r.w - radius) && (y < r.y + radius || y >= r.y + r.h - radius);
}
} // namespace

unsigned coverage(const Rect& r, float radius, int x, int y)
{
    const float dx = std::max({r.x + radius - x - .5f, x + .5f - (r.x + r.w - radius), 0.f});
    const float dy = std::max({r.y + radius - y - .5f, y + .5f - (r.y + r.h - radius), 0.f});
    if (dx <= 0 || dy <= 0)
        return 256;
    return unsigned(256 * std::clamp(radius + .5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f));
}

void Canvas::plate(const Rect& r, float radius, uint32_t top, uint32_t bottom, int alpha)
{
    const Rect a = r.intersect(clip_);
    for (int y = a.y; y < a.y + a.h; ++y)
    {
        const uint32_t ink = blend(top, bottom, 256 * (y - r.y) / std::max(1, r.h - 1));
        auto* out = row(y);
        roundedRow(
            r, a, radius, y,
            [&](int from, int to) {
                if (alpha >= 256)
                    return fill({from, y, to - from, 1}, ink);
                for (int x = from; x < to; ++x)
                    out[x] = blend(out[x], ink, alpha);
            },
            [&](int x) { out[x] = blend(out[x], ink, coverage(r, radius, x, y) * alpha >> 8); });
    }
}

void Canvas::disc(float x, float y, float radius, uint32_t ink, int alpha)
{
    const int x0 = int(std::floor(x - radius)), y0 = int(std::floor(y - radius)), d = int(std::ceil(2 * radius)) + 1;
    const Rect a = Rect{x0, y0, d, d}.intersect(clip_);
    for (int j = a.y; j < a.y + a.h; ++j)
    {
        auto* out = row(j);
        for (int i = a.x; i < a.x + a.w; ++i)
        {
            const float dx = i + .5f - x, dy = j + .5f - y;
            const float in = radius + .5f - std::sqrt(dx * dx + dy * dy);
            if (in > 0)
                out[i] = blend(out[i], ink, unsigned(alpha * std::min(in, 1.f)));
        }
    }
}

void Canvas::shine(const Rect& shape, float shapeRadius, float x, float y, float rx, float ry, uint32_t ink, int strength)
{
    const Rect reach{int(x - rx), int(y - ry), int(2 * rx) + 2, int(2 * ry) + 2};
    const Rect a = reach.intersect(shape).intersect(clip_);
    const float ix = 1 / rx, iy = 1 / ry;
    for (int j = a.y; j < a.y + a.h; ++j)
    {
        auto* out = row(j);
        const float v = (j + .5f - y) * iy;
        for (int i = a.x; i < a.x + a.w; ++i)
        {
            const float u = (i + .5f - x) * ix, in = 1 - u * u - v * v;
            if (in <= 0)
                continue;
            unsigned amount = unsigned(strength * in * in);
            if (corner(shape, shapeRadius, i, j))
                amount = amount * coverage(shape, shapeRadius, i, j) >> 8;
            out[i] = add(out[i], dim(ink, amount));
        }
    }
}

void Canvas::graph(const Rect& r, const float* rows, uint32_t line, uint32_t below, int alpha, float weight)
{
    const Rect a = r.intersect(clip_);
    const int foot = r.y + r.h;
    for (int x = a.x; x < a.x + a.w; ++x)
    {
        const float y0 = rows[x - r.x], y1 = rows[x - r.x + 1], mid = .5f * (y0 + y1), slope = y1 - y0;
        // The line's height in this column grows with its slope, so it looks equally thick everywhere.
        const float half = .5f * weight * std::sqrt(1 + slope * slope);
        const int from = std::max(a.y, int(mid - half - 1)), last = a.y + a.h;
        const int edge = std::min(last, int(mid + half + 2)); // the line ends above this row
        const float fade = alpha / std::max(1.f, foot - mid);
        for (int y = from; y < edge; ++y)
        {
            auto& px = row(y)[x];
            const float d = y + .5f - mid, in = half + .5f - std::fabs(d);
            if (d > 0 && alpha)
                px = blend(px, below, unsigned(std::max(0.f, (foot - y) * fade)));
            if (in > 0)
                px = blend(px, line, unsigned(256 * std::min(in, 1.f)));
        }
        if (alpha)
            for (int y = std::max(from, edge); y < last; ++y)
            {
                auto& px = row(y)[x];
                px = blend(px, below, unsigned(std::max(0.f, (foot - y) * fade)));
            }
    }
}

void Canvas::image(int x, int y, const uint16_t* pixels, int width, int height, float radius)
{
    const Rect whole{x, y, width, height}, a = whole.intersect(clip_);
    for (int j = a.y; j < a.y + a.h; ++j)
    {
        const auto* in = pixels + (j - y) * width - x;
        auto* out = row(j);
        const auto wide = [in](int i) {
            const uint32_t p = in[i];
            return 0xff000000 | (p & 0xf800) << 8 | (p & 0xe000) << 3 | (p & 0x7e0) << 5 | (p & 0x600) >> 1 | (p & 31) << 3 |
                   (p & 28) >> 2;
        };
        roundedRow(
            whole, a, radius, j,
            [&](int from, int to) {
                for (int i = from; i < to; ++i)
                    out[i] = wide(i);
            },
            [&](int i) { out[i] = blend(out[i], wide(i), coverage(whole, radius, i, j)); });
    }
}

int Canvas::smallest(Font font) { return lettering(font).low; }

int Canvas::textWidth(const char* s, int height, Font font)
{
    const auto& l = lettering(font);
    const int h = std::clamp(height, l.low, l.high);
    int width = 0;
    for (; *s; ++s)
        width += glyph(l, *s, h).width + (s[1] ? tracking(font, h, s[1]) : 0);
    return width;
}

void Canvas::text(int x, int y, const char* s, int height, uint32_t ink, Font font)
{
    const auto& l = lettering(font);
    const int h = std::clamp(height, l.low, l.high);
    for (; *s; ++s)
    {
        const Glyph& g = glyph(l, *s, h);
        const auto r = Rect{x, y, g.width, g.rows}.intersect(clip_);
        for (int j = r.y; j < r.y + r.h; ++j)
        {
            int k = (j - y) * g.width + r.x - x;
            auto* out = row(j);
            for (int i = r.x; i < r.x + r.w; ++i, ++k)
            {
                const unsigned a = (l.ink[g.offset + k / 2] >> (4 * (k & 1))) & 15;
                if (a)
                    out[i] = a == 15 ? ink : blend(out[i], ink, a * 17);
            }
        }
        x += g.width + tracking(font, h, s[1]);
    }
}

} // namespace zilla
