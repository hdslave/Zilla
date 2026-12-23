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

    void fill(const Rect& r, uint32_t argb);
    void outline(const Rect& r, uint32_t argb, int thickness = 2);
    void line(int x0, int y0, int x1, int y1, uint32_t argb, int thickness = 2);
    void disc(int cx, int cy, int radius, uint32_t argb);
    void stroke(float x0, float y0, float x1, float y1, uint32_t argb, float weight);
    // Cap height in pixels. Use the same metrics for fitting, centring and drawing.
    static int textWidth(const char* s, int height);
    void text(int x, int y, const char* s, int height, uint32_t argb);
    void knob(int cx, int cy, int radius, const uint32_t* palette);

  private:
    uint32_t* px_;
    int w_, h_, stride_;
    Rect clip_;
};

} // namespace zilla
