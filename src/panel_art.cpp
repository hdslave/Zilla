// SPDX-License-Identifier: MIT
#include "panel_art.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace zilla::panel
{
Ink mix(Ink a, Ink b, int amount)
{
    const unsigned t = std::clamp(amount, 0, 256);
    auto channel = [=](unsigned mask) { return (((a & mask) * (256 - t) + (b & mask) * t) >> 8) & mask; };
    return 0xff000000 | channel(0xff00ff) | channel(0xff00);
}

Rect inset(Rect r, int dx, int dy)
{
    return {r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy};
}

Rect half(Rect r, int i)
{
    const int gap = r.w >= 280 ? 5 : 3;
    const int w = (r.w - gap) / 2;
    return i == 0 ? Rect{r.x, r.y, w, r.h} : Rect{r.x + w + gap, r.y, r.w - w - gap, r.h};
}

void plate(Canvas& c, Rect r, Ink top, Ink bottom, int radius)
{
    radius = std::min({radius, r.w / 2, r.h / 2});
    for (int i = 0; i < r.h; ++i)
    {
        const int edge = std::min(i, r.h - i - 1);
        const float y = radius - edge - .5f;
        const int cut = edge >= radius ? 0 : radius - int(std::sqrt(radius * radius - y * y) + .5f);
        c.fill({r.x + cut, r.y + i, r.w - 2 * cut, 1}, mix(top, bottom, i * 256 / std::max(1, r.h - 1)));
    }
}

void label(Canvas& c, Rect r, const char* s, int height, Ink colour, int align)
{
    height = std::min(r.h, height);
    while (height > 7 && Canvas::textWidth(s, height) > r.w)
        --height;
    if (height < 7 || Canvas::textWidth(s, height) > r.w)
        return;
    const int off = (r.w - Canvas::textWidth(s, height)) * (align + 1) / 2;
    c.text(r.x + off, r.y + (r.h - height) / 2, s, height, colour);
}

namespace
{
constexpr Ink seam = 0xff080b0c, edge = 0xff667074;
constexpr Ink alloys[] = {0xff4d443a, 0xff35495c, 0xff44494d, 0xff50405c};

// Horizontal brush marks stay registered across separately redrawn controls.
void metal(Canvas& c, Rect r, Ink top, Ink bottom)
{
    for (int j = 0; j < r.h; ++j)
    {
        const unsigned y = r.y + j;
        const int t = (y * 73 + (y * y * 31) % 43) % 23;
        const auto tone = mix(top, bottom, (j * 256) / std::max(1, r.h));
        c.fill({r.x, r.y + j, r.w, 1}, mix(tone, t > 11 ? silver : black, std::abs(t - 11) / 2));
    }
}

void screw(Canvas& c, int x, int y)
{
    c.disc(x, y + 1, 5, 0xff596065);
    c.disc(x, y, 5, black);
    c.disc(x, y, 4, 0xff8c9698);
    c.disc(x, y + 1, 3, 0xff454c4f);
    c.line(x - 2, y + 2, x + 2, y - 2, seam, 2);
}

// The same recessed aperture is used for readouts, bus indicators and scopes.
void recess(Canvas& c, Rect r, Ink face)
{
    plate(c, r, seam, 0xff677073, 3);
    plate(c, inset(r, 1, 1), black, black, 2);
    plate(c, inset(r, 2, 2), face, face, 1);
    c.fill({r.x + 3, r.y + 2, r.w - 6, 1}, mix(face, white, 23));
}

// Rounded bevels use the colour underneath at the four curved edges.
// Flat spans stay on the same packed fill path as the rest of the panel.
void satin(Canvas& c, Rect r, int radius, Ink top, Ink bottom, Ink under)
{
    radius = std::min({radius, r.w / 2, r.h / 2});
    for (int y = 0; y < r.h; ++y)
    {
        const int d = std::min(y, r.h - 1 - y);
        const Ink ink = mix(top, bottom, y * 256 / std::max(1, r.h - 1));
        int cut = 0;
        if (d < radius)
        {
            const float dy = radius - d - .5f;
            const float dx = radius - std::sqrt(radius * radius - dy * dy);
            cut = int(dx);
            const Ink rim = mix(ink, under, int((dx - cut) * 256));
            c.fill({r.x + cut, r.y + y, 1, 1}, rim);
            c.fill({r.x + r.w - cut - 1, r.y + y, 1, 1}, rim);
            ++cut;
        }
        c.fill({r.x + cut, r.y + y, r.w - 2 * cut, 1}, ink);
    }
}

// A small inset indicator with a polished lens and a dark socket.
void lens(Canvas& c, int x, int y, const Finish& f, bool on)
{
    const Ink col = on ? f.accent : mix(alloys[f.family], black, 60);
    auto dot = [&](int v, float size, Ink ink) { c.stroke(x, v, x, v, ink, size); };
    dot(y + 1, 12, mix(col, white, on ? 24 : 45));
    dot(y, 12, mix(seam, col, on ? 82 : 0));
    dot(y, 9, seam);
    dot(y, 7, col);
    dot(y - 1, 4, on ? f.light : mix(col, silver, 45));
    if (on)
        dot(y - 2, 2, white);
}

void actuator(Canvas& c, Rect r, const Finish& f, bool on)
{
    const Ink alloy = alloys[f.family];
    const Ink face = on ? mix(f.base, f.shade, 72) : mix(f.base, alloy, 116);
    const Ink trim = on ? mix(face, f.accent, 178) : mix(face, silver, 80);
    const Rect b = inset(r, 1, 2);
    c.fill(r, f.base);
    satin(c, b, 7, trim, mix(trim, black, on ? 90 : 177), f.base);
    satin(c, inset(b, 1, 1), 6, mix(face, white, 12), mix(face, black, 42), face);
}

} // namespace

void cabinet(Canvas& c, Rect r, int h, const Finish& f)
{
    c.fill(r, f.base);
    metal(c, {0, 0, r.w, h}, mix(alloys[f.family], black, 148), f.base);
    c.fill({0, 0, r.w, 1}, edge);
    c.fill({0, h - 2, r.w, 2}, black);
    c.fill({0, h, r.w, 1}, mix(edge, black, 134));
}

void keysLabel(Canvas& c, Rect r, const Finish& f, bool keys)
{
    actuator(c, r, f, keys);
    const bool wide = r.w >= 100;
    if (wide && keys)
    {
        const int u = r.x + (r.w - Canvas::textWidth("Back", 15) - 30) / 2 + 2;
        const int v = r.y + r.h / 2;
        c.stroke(u, v, u + 16, v, f.light, 2);
        c.stroke(u + 6, v - 6, u, v, f.light, 2);
        c.stroke(u + 6, v + 6, u, v, f.light, 2);
    }
    else if (wide)
    {
        const int x = r.x + (r.w - Canvas::textWidth("Keys", 15) - 30) / 2;
        const int y = r.y + (r.h - 12) / 2;
        c.fill({x, y, 20, 12}, f.text);
        for (int i = 1; i < 5; ++i)
        {
            c.fill({x + 4 * i - 1, y, 1, 12}, seam);
            if (i != 3)
                c.fill({x + 4 * i - 2, y, 3, 7}, seam);
        }
    }
    const int off = wide ? 30 : 0;
    label(c, {r.x + off, r.y, r.w - off, r.h}, keys ? "Back" : "Keys", wide ? 15 : 12, keys ? f.light : f.text);
}

void modeButton(Canvas& c, Rect t, const Finish& f, int i)
{
    constexpr const char* names[] = {"RETRO", "FUTURE", "ROBO", "VOCALIST"};
    const bool on = f.family == i;
    const Rect b = inset(t, 1, 2);
    c.fill(t, f.base);
    const Ink top = on ? mix(f.accent, white, 97) : mix(alloys[f.family], silver, 13);
    const Ink bottom = on ? mix(f.accent, f.shade, 56) : mix(alloys[f.family], f.base, 143);
    const Ink rim = on ? mix(top, white, 130) : mix(top, silver, 69);
    satin(c, b, 8, rim, mix(bottom, black, 72), f.base);
    satin(c, inset(b, 1, 1), 7, top, bottom, mix(rim, bottom, 167));
    const Ink legend = on ? f.glass : f.text;
    const int h = std::min(15, t.h * 2 / 5);
    label(c, b, names[i], h, legend);
    if (on && t.w >= 100 && Canvas::textWidth(names[i], h) <= t.w - 38)
    {
        // A pair of inset grip marks distinguishes the selected rocker in monochrome.
        for (int side : {-1, 1})
        {
            const int inset = t.w >= 140 ? 15 : 9;
            const int x = t.x + t.w / 2 + side * (t.w / 2 - inset);
            const int y = t.y + t.h / 2;
            const int n = t.w >= 140 ? 3 : 2;
            for (int k = 0; k < n; ++k)
            {
                const int u = x - side * k * 4, d = 7 - k * 2;
                c.stroke(u + 1, y - d, u + 1, y + d, mix(top, white, 82), 1.4f);
                c.stroke(u, y - d, u, y + d, mix(bottom, black, 134), 1.6f);
            }
        }
    }
}

void pageButton(Canvas& c, Rect r, const Finish& f, int index, const char* name, bool on)
{
    const int h = r.h >= 32 ? 15 : 12;
    const int iconW = r.w >= 112 ? 29 : 0;
    const int cx = r.x + (r.w - Canvas::textWidth(name, h) - iconW) / 2 + 10, cy = r.y + r.h / 2 - 1;
    const Ink ink = on ? f.accent : mix(f.text, f.base, 85);
    if (on)
    {
        const int mid = r.x + r.w / 2, span = r.w / 3, y = r.y + r.h - 4;
        const Ink face = mix(f.base, f.shade, 38);
        satin(c, inset(r, 2, 2), 6, f.base, face, f.base);
        c.stroke(mid - span, y, mid + span, y, f.accent, 2);
    }
    else if (index < 2)
        c.fill({r.x + r.w - 1, r.y + r.h / 4, 1, r.h / 2}, mix(f.base, silver, 45));
    if (iconW)
    {
        auto line = [&](int x, int y, int u, int v, float w = 1.6f) {
            c.stroke(cx + x, cy + y, cx + u, cy + v, ink, w);
        };
        if (index == 0)
            for (int i = -1; i <= 1; ++i)
            {
                const int v = i == 0 ? -4 : i < 0 ? 2 : 5;
                line(i * 7, -8, i * 7, 8, 1.2f);
                line(i * 7 - 1, v, i * 7 + 1, v, 4);
            }
        else if (index == 1)
        {
            line(-8, -8, 8, -8);
            line(-8, 8, 8, 8);
            line(-9, -7, -9, 7);
            line(9, -7, 9, 7);
            line(2, -6, 2, 6, 1);
            line(-7, -2, 7, -2, 1);
            line(2, -2, 2, -2, 5);
        }
        else
        {
            line(-6, 0, 0, 0);
            line(0, -6, 0, 6);
            for (int y : {-6, 6})
            {
                line(0, y, 7, y);
                line(7, y, 7, y, 5);
            }
            line(-7, 0, -7, 0, 6);
        }
    }
    label(c, {r.x + iconW, r.y - 1, r.w - iconW, r.h}, name, h, on ? f.light : mix(f.text, f.base, 48));
}

void key(Canvas& c, Rect r, const char* name, bool on, const Finish& f, bool hold)
{
    actuator(c, r, f, on);
    const int mid = r.y + r.h / 2;
    const int h = std::min(15, r.h * 2 / 5);
    const int offset = r.w > 86 && Canvas::textWidth(name, h) + 36 < r.w ? 22 : 0;
    if (offset)
    {
        const int x = r.x + (r.w - Canvas::textWidth(name, h) - offset) / 2 + 5;
        if (hold)
        {
            c.stroke(x - 3, mid - 5, x - 3, mid + 5, on ? f.accent : silver, 3);
            c.stroke(x + 3, mid - 5, x + 3, mid + 5, on ? f.accent : silver, 3);
        }
        else
            lens(c, x, mid, f, on);
    }
    label(c, {r.x + offset + 4, r.y, r.w - offset - 8, r.h}, name, h, on ? f.light : f.text);
}

void inputKey(Canvas& c, Rect r, const Finish& f, const char* name, int index, bool selected)
{
    const bool cancel = index == 7;
    const int mid = r.y + r.h / 2;
    const int pad = r.h >= 30 ? 20 : 12;
    const int x = r.x + pad;
    const Ink ink = selected ? f.light : cancel ? silver : f.text;
    const Ink face = mix(f.base, selected ? f.shade : alloys[f.family], selected ? 82 : 80);
    c.fill(r, f.base);
    const auto b = inset(r, 2, 1);
    if (cancel)
    {
        const int h = std::min(14, r.h * 2 / 5);
        const int u = r.x + (r.w - Canvas::textWidth(name, h) - 20) / 2 + 4;
        satin(c, b, 6, mix(f.base, silver, 44), mix(f.base, silver, 25), f.base);
        satin(c, inset(b, 1, 1), 5, f.base, f.base, f.base);
        c.stroke(u - 4, mid - 4, u + 4, mid + 4, ink, 1.6f);
        c.stroke(u - 4, mid + 4, u + 4, mid - 4, ink, 1.6f);
        label(c, {r.x + 20, r.y, r.w - 20, r.h}, name, h, ink);
        return;
    }
    const Ink rim = selected ? f.accent : mix(face, silver, 32);
    satin(c, b, 6, rim, mix(rim, f.base, selected ? 91 : 144), f.base);
    satin(c, inset(b, 1, 1), 5, mix(face, white, 5), face, rim);
    if (selected)
    {
        c.stroke(x, mid, x, mid, f.accent, 16);
        c.stroke(x - 4, mid, x - 1, mid + 3, black, 2);
        c.stroke(x - 1, mid + 3, x + 4, mid - 3, black, 2);
    }
    else
        lens(c, x, mid, f, false);
    const int text = x + pad;
    const int right = r.x + r.w - pad;
    const int h = std::min(14, r.h * 2 / 5);
    label(c, {text, r.y, r.w / 2, r.h}, name, h, ink, -1);
    if (index == 6)
    {
        label(c, {r.x + r.w / 2, r.y, r.w / 2 - pad, r.h}, "Internal synth", h - 1, ink, 1);
        return;
    }
    // Separate left and right signal marks show the channel pair before a tap.
    const int channel = index % 3;
    for (int i = 0; i < 2; ++i)
    {
        const bool lit = channel == 0 || channel == i + 1;
        const int u = right - 38 + i * 23;
        const Ink tint = lit ? (selected ? f.accent : f.text) : mix(ink, face, 146);
        c.stroke(u, mid + 7, u + 13, mid + 7, lit ? tint : seam, 2);
        label(c, {u - 1, mid - 10, 16, 14}, i ? "R" : "L", 10, tint);
    }
}

void bankKey(Canvas& c, Rect r, const Finish& f, const char* name, bool on)
{
    const int h = std::clamp(r.w / 7, 10, 14);
    c.fill(r, f.base);
    const Rect b = inset(r, 1, 3);
    const Ink face = mix(f.base, on ? f.shade : alloys[f.family], on ? 83 : 72);
    const Ink trim = on ? mix(face, f.accent, 155) : mix(face, silver, 43);
    satin(c, b, 6, trim, on ? trim : mix(face, black, 38), f.base);
    satin(c, inset(b, 1, 1), 5, mix(face, white, on ? 5 : 10), face, mix(trim, face, 93));
    label(c, inset(r, 5, 0), name, h, on ? f.light : mix(f.text, f.base, 22));
    if (on && r.h > 34)
    {
        const int x = r.x + r.w / 2;
        c.stroke(x - 8, r.y + r.h - 8, x + 8, r.y + r.h - 8, f.accent, 2);
    }
}

namespace
{
void jack(Canvas& c, int x, int y, const Finish& f, bool enabled)
{
    const auto ring = [&](int v, int d, Ink col) { c.stroke(x, v, x, v, col, d); };
    ring(y + 1, 25, seam);
    ring(y, 24, mix(silver, white, 71));
    ring(y + 1, 22, 0xff313537);
    ring(y, 18, black);
    ring(y, 15, enabled ? f.accent : edge);
    ring(y, 12, black);
    ring(y + 2, 5, 0xff42484a);
}
} // namespace

void display(Canvas& c, Rect r, Rect badge, const Finish& f)
{
    recess(c, r, f.glass);
    if (badge.empty())
        return;
    const int x = badge.x + 12, y = badge.y + badge.h / 2;
    for (int s : {-1, 1})
    {
        const Ink ink = s < 0 ? f.accent : silver;
        c.line(x + 24, y + s * 16, x + 38, y + s * 16, ink, 2);
        c.line(x + 38, y + s * 16, x + 50, y + s * 4, ink, 2);
        c.line(x + 50, y + s * 4, x + 56, y + s * 4, ink, 2);
        jack(c, x + 15, y + s * 16, f, s < 0);
    }
    c.outline({x + 55, y - 10, 15, 20}, f.backlight, 1);
    for (int i = -1; i <= 1; ++i)
        c.fill({x + 61 + i * 3, y - 5, 1, 10}, f.accent);
}

void source(Canvas& c, Rect r, const Finish& f, const char* name, const char* value, bool enabled)
{
    actuator(c, r, f, false);
    const int left = r.w * 49 / 100;
    const int socket = r.h > 30 ? 37 : 0;
    if (socket)
        jack(c, r.x + 20, r.y + r.h / 2, f, enabled);
    label(c, {r.x + socket + 3, r.y, left - socket - 6, r.h}, name, socket ? 14 : 12, f.text);
    const Rect readout = inset({r.x + left, r.y, r.w - left, r.h}, 6, 6);
    recess(c, readout, f.glass);
    const int arrow = enabled ? 23 : 0;
    label(c, {readout.x, readout.y, readout.w - arrow, readout.h}, value,
          std::min(16, readout.h - 6), enabled ? f.value : silver);
    if (enabled)
    {
        const int x = readout.x + readout.w - 15;
        const int y = readout.y + readout.h / 2;
        c.stroke(x - 4, y - 2, x, y + 2, f.accent, 1.6f);
        c.stroke(x, y + 2, x + 4, y - 2, f.accent, 1.6f);
    }
}

namespace
{
constexpr auto finishes()
{
    std::array<std::array<Ink, 256>, FamilyCount> caps{};
    for (int i = 0; i < 256; ++i)
    {
        const auto rgb = [](int r, int g, int b) {
            return 0xff000000u | (std::min(255, r) << 16) | (std::min(255, g) << 8) | std::min(255, b);
        };
        const int brass = i + std::max(0, i - 60) / 2;
        caps[Retro][i] = rgb(brass, brass * 85 / 100, brass * 65 / 100);
        caps[Future][i] = rgb(i + i / 7, i + i / 3, i + i / 2);
        caps[Vocalist][i] = rgb(i + i / 3, i + i / 8, i + i / 2);
        const int steel = i < 89 ? i * 5 / 8 : i * 9 / 8 - 45;
        caps[Robo][i] = rgb(steel, steel + steel / 15, steel + steel / 11);
    }
    return caps;
}
constexpr auto caps = finishes();

} // namespace

// Recessed cable runs between the knobs. These belong to the fixed chassis,
// outside the value and dial clips, so automation never repaints them.
void harness(Canvas& c, Rect r, const Finish& f, int index)
{
    if (r.w < 27 || r.h < 75)
        return;
    const int x = r.x + r.w / 2, y = r.y + r.h * 48 / 100;
    const int d = std::min(18, r.w / 2 - 2);
    if (r.h > 100)
        screw(c, x, r.y + 13);
    if (d < 18)
        return;
    const bool wide = index % 2 == 0;
    const Ink cable = f.family == Future ? 0xff3aaaca : f.family == Retro ? 0xffb87336 :
                      f.family == Vocalist ? 0xffb073e4 : 0xffdc5022;
    const Ink wires[] = {cable, 0xff4e595e, wide ? 0xffb09b72 : cable};
    const int drop = wide ? 5 : -5;
    const int shift = wide ? -4 : 4;
    recess(c, {x - d, y - 17, d * 2 + 1, 35}, 0xff080a0b);
    // Shading each strand across its width makes the insulation cylindrical.
    for (int n = 0; n < 3; ++n)
    {
        const int v = y + 6 * (n - 1);
        const Ink tone = mix(wires[n], black, 56);
        const Ink colours[] = {black, mix(black, tone, 131), mix(tone, white, 70), tone, mix(black, tone, 140), black};
        for (int u = -d + 3; u <= d - 3; ++u)
        {
            const int t = (v - drop / 2) * 256 + 256 * drop * (d * d - u * u) / (d * d);
            for (int k = 0; k < 6; ++k)
                c.fill({x + u, t / 256 + k - 2, 1, 1}, mix(colours[k], colours[k ? k - 1 : 0], t & 255));
        }
    }
    const int v = y + drop - drop / 2;
    c.fill({x + shift - 3, v - 10, 7, 21}, seam);
    plate(c, {x + shift - 2, v - 9, 4, 19}, 0xff757d80, 0xff141718, 1);
    c.fill({x + shift - 1, v - 8, 1, 16}, 0xff858e8a);
    for (int side : {-1, 1})
    {
        const int u = x + side * (d - 4);
        c.fill({u - 1, y - 14, 3, 29}, 0xff090a0b);
        c.fill({u, y - 14, 1, 29}, 0xff2d3131);
    }
}

void deck(Canvas& c, Rect r, const Finish& f)
{
    metal(c, r, mix(alloys[f.family], black, 117), f.base);
    c.fill({r.x, r.y, r.w, 1}, mix(edge, f.base, 85));
    c.fill({r.x, r.y + r.h - 1, r.w, 1}, black);
}

void dial(Canvas& c, Rect r, int cx, const Finish& f, const char* name, const char* value, double position)
{
    deck(c, r, f);
    const int margin = std::min(cx - r.x, r.x + r.w - cx);
    const int top = r.h * 19 / 100, bottom = r.h * 23 / 100;
    const int cy = r.y + top + (r.h - top - bottom) / 2;
    const int rad = std::min(margin - 3, (r.h - top - bottom) / 2 - 1);
    const int half = margin - 1;
    label(c, {cx - half, r.y + 1, 2 * half, top}, name, std::min(13, top - 4), f.text);
    const Rect readout{cx - half, r.y + r.h - bottom, 2 * half, bottom - 3};
    recess(c, readout, f.glass);
    label(c, inset(readout, 5, 1), value, std::min(15, readout.h - 7), f.value);
    if (rad < 8)
        return;
    // Fixed engraved divisions around the rotating pointer.
    struct Scale
    {
        float x[25], y[25];
        Scale()
        {
            for (int i = 0; i <= 24; ++i)
            {
                const float a = (i - 12) * (2.35619449f / 12);
                x[i] = std::sin(a);
                y[i] = -std::cos(a);
            }
        }
    };
    static const Scale scale;
    const int knob = std::min(30, rad * 79 / 100);
    c.disc(cx, cy + 2, knob + 3, mix(alloys[f.family], black, 88));
    c.disc(cx, cy + 1, knob + 2, black);
    for (int i = 0; i <= 24; ++i)
    {
        const float outer = rad - (i % 3 ? 2 : 0), inner = knob + 3;
        const float x = scale.x[i], y = scale.y[i];
        const bool active = i <= position * 24;
        c.stroke(cx + x * inner, cy + y * inner, cx + x * outer, cy + y * outer,
                 active ? f.accent : (i % 3 ? 0xff717978 : silver), i % 3 ? 1.1f : 2.f);
    }
    c.knob(cx, cy, knob, caps[f.family].data());
    const float angle = float((position - .5) * 4.71238898);
    const float x = std::sin(angle), y = -std::cos(angle);
    auto pointer = [&](float inner, float outer, Ink col, float w) {
        c.stroke(cx + x * inner, cy + y * inner, cx + x * outer, cy + y * outer, col, w);
    };
    pointer(knob * .39f, knob - 1, black, 5);
    pointer(knob * .43f, knob - 1, f.accent, 3);
    pointer(knob * .47f, knob - 2, f.light, 1);
    if (rad >= 32)
        for (int i = -1; i <= 1; ++i)
            c.fill({cx - 2 + i * 7, cy + knob + 5, 5, 2}, i ? edge : f.accent);
}

void spectrum(Canvas& c, Rect r, const Finish& f, const uint8_t* values, int count, const uint8_t* previous)
{
    // Both screen APIs retain the last frame. If a level moves inside one
    // LED step there is no pixel to write, even when the raw reading changed.
    if (!previous)
        c.fill(r, f.glass);
    const int gap = r.w >= 190 ? 3 : 1;
    const int step = r.h >= 52 ? 4 : 3;
    const int rows = std::clamp(r.h / step, 1, 32);
    const bool mirrored = f.family == Robo;
    const int stride = mirrored ? 2 : 1;
    const int span = r.w + gap;
    const auto level = [rows](int v) { return (v * rows + 127) / 255; };
    for (int i = 0; i < count; ++i)
    {
        const int now = level(values[i]);
        const int old = previous ? level(previous[i]) : -1;
        if (old == now)
            continue;
        const int left = i * span / count;
        const int width = (i + 1) * span / count - gap - left;
        // Include the former and current white peaks. Robo mirrors both
        // halves of its time history around the centre of the glass.
        const int first = previous && !mirrored ? std::max(0, std::min(old, now) - 1) : 0;
        const int end = previous && !mirrored ? std::max(old, now) : rows;
        for (int j = first; j < end; ++j)
        {
            const int k = mirrored ? (std::abs(2 * j - rows + 1) / 2) * 2 : j;
            if (previous && mirrored && (k >= std::max(old, now) || k + stride < std::min(old, now)))
                continue;
            const int t = j * 256 / rows;
            const Ink colour = k >= now ? mix(f.glass, f.backlight, 22 + t / 24) :
                               k + stride >= now ? white :
                               mix(f.family == Retro ? f.accent : f.shade, f.light, t);
            c.fill({r.x + left, r.y + r.h - (j + 1) * step, width, step - 1}, colour);
        }
    }
}

Rect padArea(Rect r)
{
    const int header = std::clamp(r.h * 29 / 100, 14, 32);
    const int edge = std::clamp(r.h / 12, 4, 9);
    return {r.x + edge + 2, r.y + header + 5, std::max(2, r.w - 2 * edge - 4),
            std::max(2, r.h - header - edge - 7)};
}

namespace
{
void axis(Canvas& c, Rect r, const Finish& f, const char* axis, const char* name, const char* value)
{
    const int cap = std::min(13, r.h / 2);
    const int tag = r.w >= 125 ? 23 : 0;
    if (tag)
    {
        const Rect id{r.x, r.y + (r.h - 17) / 2, 17, 17};
        c.fill(id, f.glass);
        label(c, id, axis, 10, f.value);
    }
    const int width = std::min((r.w - tag) / 2, Canvas::textWidth(name, cap) + 2);
    label(c, {r.x + tag, r.y, width, r.h}, name, cap, f.text, -1);
    label(c, {r.x + tag + width, r.y, r.w - tag - width, r.h}, value, cap + 1, f.value, 1);
}
} // namespace

void pad(Canvas& c, Rect r, const Finish& f, const char* names[2], const char* values[2],
         double x, double y, bool down, bool notes, bool first)
{
    const auto area = padArea(r);
    const auto glass = inset(area, -5, -5);
    deck(c, r, f);
    recess(c, glass, f.glass);
    Rect header{r.x + 4, r.y, r.w - 8, glass.y - r.y};
    axis(c, inset(half(header, 0), 6, 0), f, "X", names[0], values[0]);
    axis(c, inset(half(header, 1), 6, 0), f, "Y", names[1], values[1]);
    c.fill({r.x + r.w / 2, r.y + 6, 1, header.h - 12}, edge);

    const Ink phosphor = first ? f.accent : f.family == Robo ? 0xff7bdfcd : f.light;
    const int u = area.x + int(x * (area.w - 1) + .5);
    const int v = area.y + int((1 - y) * (area.h - 1) + .5);
    plate(c, area, mix(f.glass, phosphor, 16), f.glass, 0);
    for (int j = 0; j < area.h; j += 3)
        c.fill({area.x, area.y + j, area.w, 1}, mix(f.glass, phosphor, 19));
    const int rows = 4, cols = 12;
    const auto grid = mix(f.glass, phosphor, 66);
    for (int j = 0; j <= rows; ++j)
    {
        const int py = area.y + (area.h - 1) * j / rows;
        c.fill({area.x, py, area.w, 1}, j == 2 ? grid : mix(f.glass, grid, 131));
    }
    for (int i = 0; i <= cols; ++i)
    {
        const int px = area.x + (area.w - 1) * i / cols;
        c.fill({px, area.y, 1, area.h}, i % 3 ? mix(f.glass, grid, 129) : grid);
        for (int j = 0; j <= rows; ++j)
        {
            const int py = area.y + (area.h - 1) * j / rows;
            c.fill({px - 2, py, 5, 1}, grid);
            c.fill({px, py - 2, 1, 5}, grid);
        }
    }
    if (notes)
        for (int i = 0; i <= 72; ++i)
        {
            const int px = area.x + i * (area.w - 1) / 72;
            constexpr unsigned dark = (1 << 1) | (1 << 3) | (1 << 6) | (1 << 8) | (1 << 10);
            const int n = (dark & (1 << (i % 12))) ? 4 : 9;
            c.fill({px, area.y + area.h - n, 2, n}, n == 4 ? grid : silver);
        }
    // Leave the pitch scale clear on the keyboard pad.
    const int end = area.y + area.h - 1;
    for (int k = 1; !notes && k < 48; ++k)
    {
        const int px = area.x + k * (area.w - 1) / 48;
        const int n = k % 4 ? 2 : 4;
        c.fill({px, end - n, 1, n}, mix(f.glass, phosphor, k % 4 ? 60 : 107));
    }
    for (int d = 2; d >= 0; --d)
    {
        const auto col = d ? mix(f.glass, phosphor, d == 1 ? 83 : 37) : phosphor;
        c.fill({u - d, area.y, 2 * d + 1, area.h}, col);
        c.fill({area.x, v - d, area.w, 2 * d + 1}, col);
    }
    for (int i = 0; i < 4; ++i)
    {
        c.fill({u - 3 + i, area.y + i, 7 - 2 * i, 1}, phosphor);
        c.fill({u - 3 + i, end - i, 7 - 2 * i, 1}, phosphor);
    }
    const int rad = std::min({down ? 11 : 8, u - r.x, r.x + r.w - 1 - u, r.y + r.h - 1 - v});
    if (rad < 4)
        return;
    c.stroke(u, v, u, v, black, rad * 2);
    c.stroke(u, v, u, v, down ? white : phosphor, rad * 2 - 2);
    c.stroke(u, v, u, v, f.glass, rad * 2 - 6);
    c.stroke(u, v, u, v, white, 4);
}

Rect rail(Rect r)
{
    const int dx = r.w >= 152 ? 10 : 6;
    return {r.x + dx, r.y + r.h - std::clamp(r.h / 4, 4, 12), std::max(1, r.w - 2 * dx), 4};
}

void slider(Canvas& c, Rect r, const Finish& f, const char* name, const char* str, double value)
{
    deck(c, r, f);
    const auto bar = rail(r);
    const Rect title{bar.x, r.y + 1, bar.w, bar.y - r.y - 2};
    const int h = std::min(13, title.h / 2);
    const int space = std::min(Canvas::textWidth(str, h), title.w / 2);
    label(c, {title.x, title.y, title.w - space - 3, title.h}, name, h, f.text, -1);
    label(c, {title.x + title.w - space, title.y, space, title.h}, str, h, f.value, 1);
    const int pos = bar.x + int(value * (bar.w - 1) + .5);
    recess(c, inset(bar, -2, -2), seam);
    c.fill({bar.x, bar.y + 1, pos - bar.x, 2}, f.accent);
    const int cap = std::clamp(r.y + r.h - bar.y - 2, 2, 7);
    satin(c, {pos - 6, bar.y - cap + 1, 13, 2 * cap + 1}, 3, black, black, f.base);
    satin(c, {pos - 5, bar.y - cap + 2, 11, 2 * cap - 1}, 2, white, edge, black);
    c.fill({pos - 1, bar.y - cap + 2, 3, 2 * cap - 1}, black);
    c.fill({pos, bar.y - cap + 3, 1, 2 * cap - 3}, f.light);
}
} // namespace zilla::panel
