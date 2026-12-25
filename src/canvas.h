// SPDX-License-Identifier: MIT
//
// Drawing into the host's canvas: 32-bit 0xAARRGGBB pixels, rows `stride` pixels apart (SPEC 9, The plug-in's
// screen). Every call is clipped, first to the canvas and then to the clip rectangle, so a panel drawn with its own
// rectangle as the clip never touches a pixel outside it. That is what makes the dirty rectangles of version 2 honest.
#pragma once

#include <cstdint>

namespace zilla
{

struct Rect
{
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    Rect intersect(const Rect& o) const;
    Rect unite(const Rect& o) const;
};

class Canvas
{
  public:
    Canvas(uint32_t* pixels, int width, int height, int stride);
    int width() const { return w_; }
    int height() const { return h_; }
    void setClip(const Rect& r) { clip_ = r.intersect({0, 0, w_, h_}); }

    const Rect& clip() const { return clip_; }

    void fill(const Rect& r, uint32_t argb);
    void stroke(float x0, float y0, float x1, float y1, uint32_t argb, float weight);
    // Smooth corners, and a fill that runs from top to bottom. alpha: 0..256.
    void plate(const Rect& r, float radius, uint32_t top, uint32_t bottom, int alpha = 256);
    void disc(float x, float y, float radius, uint32_t argb, int alpha = 256);
    // Light: adds a soft ellipse to what is there, inside the given shape.
    void shine(const Rect& shape, float shapeRadius, float x, float y, float rx, float ry, uint32_t argb, int strength);
    // A graph over r, one height a column (canvas rows, r.w + 1 of them), with a glow below it that fades down.
    void graph(const Rect& r, const float* rows, uint32_t line, uint32_t below, int alpha, float weight = 2.4f);
    void image(int x, int y, const uint16_t* rgb565, int width, int height, float radius);

    // Cap height in pixels. Use the same metrics for fitting, centring and drawing.
    enum Font : uint8_t { Plain, Title }; // Title has capitals only
    static int textWidth(const char* s, int height, Font font = Plain);
    static int smallest(Font font);
    void text(int x, int y, const char* s, int height, uint32_t argb, Font font = Plain);

    uint32_t* row(int y) { return px_ + y * stride_; }

  private:
    uint32_t* px_;
    int w_, h_, stride_;
    Rect clip_;
};

// How much of the pixel at (x, y) a shape with round corners covers, 0..256.
unsigned coverage(const Rect& r, float radius, int x, int y);

inline uint32_t blend(uint32_t under, uint32_t over, unsigned a) // a: 0..256
{
    const auto part = [&](uint32_t m) { return (((over & m) * a + (under & m) * (256 - a)) >> 8) & m; };
    return 0xff000000 | part(0xff00ff) | part(0xff00);
}
// Adds light to a pixel and stops at full.
inline uint32_t add(uint32_t a, uint32_t b)
{
    constexpr uint32_t high = 0x808080;
    const uint32_t low = (a & 0x7f7f7f) + (b & 0x7f7f7f), sum = low ^ ((a ^ b) & high);
    const uint32_t carry = ((a & b) | ((a | b) & ~sum)) & high;
    return 0xff000000 | sum | ((carry << 1) - (carry >> 7));
}
inline uint32_t dim(uint32_t c, unsigned a) // a: 0..256
{
    return (((c & 0xff00ff) * a >> 8) & 0xff00ff) | (((c & 0xff00) * a >> 8) & 0xff00);
}

} // namespace zilla
