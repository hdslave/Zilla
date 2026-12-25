// SPDX-License-Identifier: MIT
#include "panel_art.h"

#include "art.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace zilla::panel
{

const Robot robots[VoiceCount] = {
    {"INTERGALACTIC", "Warm and punchy", 0xffff9a2e, 0xfffff0de, Eyes::Round, 30.6f, 66.9f, 18.4f, 18.4f, 11},
    {"CLOCKWORK", "Deep, long vowels", 0xffffbe4a, 0xfffcecd8, Eyes::Round, 29.0f, 70.3f, 17.8f, 17.8f, 10},
    {"CLASSIC 16", "The first Zilla", 0xfff2dc62, 0xfff6f4e4, Eyes::Round, 30.6f, 70.6f, 16.7f, 16.7f, 16},
    {"CRYSTAL", "Clear and wide", 0xff35e0f2, 0xffdceefc, Eyes::Visor, 0, 67.1f, 114, 28.8f, 16},
    {"GLASS", "Soft and glassy", 0xff9ae8ff, 0xffe6f2ff, Eyes::Visor, 0, 67.1f, 116, 32, 16},
    {"DROID", "One-note robot", 0xffff6a35, 0xffffeae0, Eyes::Square, 31.2f, 64.7f, 39, 24.5f, 16},
    {"LEX PLANET", "Metal echo, wide", 0xffff4a4a, 0xffffe8e6, Eyes::Visor, 0, 67.2f, 117, 17.5f, 16},
    {"LEX CIRCUIT", "Metal echo, tight", 0xff5cf08a, 0xffe4faea, Eyes::Square, 31.2f, 67.0f, 36.7f, 25.6f, 16},
    {"DAFT", "Sings your notes", 0xffcb96ff, 0xfff4eaff, Eyes::Round, 27.9f, 69.2f, 16.7f, 16.7f, 16}};

namespace
{
constexpr float kFaceX = 103, kPi = 3.14159265f;
constexpr Ink kReason = 0xffa7adb1;

Ink scaled(Ink ink, float by)
{
    const auto part = [&](int shift) { return uint32_t(std::min(255.f, (ink >> shift & 255) * by)) << shift; };
    return part(16) | part(8) | part(0);
}

// Where each pixel of a dial's tube lies along its 270 degrees: 0..kTurn, or beyond it in the gap at the foot.
constexpr int kTurn = 4096;
struct Turn
{
    int16_t at[art::kTubeWidth * art::kTubeHeight];
    Turn()
    {
        for (int y = 0; y < art::kTubeHeight; ++y)
            for (int x = 0; x < art::kTubeWidth; ++x)
            {
                float a = std::atan2(y + .5f - art::kTubeCentre, x + .5f - art::kTubeCentre) * (180 / kPi) - 135;
                a = std::fmod(a + 720, 360.f);
                // Split the gap between the two ends, so that both fade out alike.
                at[y * art::kTubeWidth + x] = int16_t((a > 315 ? a - 360 : a) / 270 * kTurn);
            }
    }
};
constexpr int kTurnPerPixel = 50; // at the tube's radius
} // namespace

void Skin::wear(int v)
{
    voice = v;
    console.clear();
    const Robot& r = robots[v];
    accent = r.accent;
    light = mix(accent, white, 150);
    deep = mix(black, accent, 92);
    text = mix(r.metal, white, 100);
    quiet = mix(black, r.metal, 166);
    off = 0xff70757a;
    for (int i = 0; i < 256; ++i)
    {
        metal[i] = 0xff000000 | scaled(r.metal, i * 1.02f / 255);
        glow[i] = scaled(accent, i * .72f / 255);
        tube[i] = scaled(mix(accent, white, i * i / 1600), i / 255.f);
    }
}

Rect inset(Rect r, int dx, int dy) { return {r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy}; }

Rect cell(Rect r, int i, int count, int gap)
{
    const int span = r.w + gap, x = i * span / count;
    return {r.x + x, r.y, (i + 1) * span / count - x - gap, r.h};
}

void label(Canvas& c, Rect r, const char* s, int height, Ink ink, int align, Canvas::Font font)
{
    int h = std::max(height, Canvas::smallest(font));
    while (h > Canvas::smallest(font) && Canvas::textWidth(s, h, font) > r.w)
        --h;
    const int w = Canvas::textWidth(s, h, font);
    c.text(align < 0 ? r.x : align > 0 ? r.x + r.w - w : r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, s, h, ink, font);
}
void title(Canvas& c, Rect r, const char* s, int height, Ink ink, int align)
{
    label(c, r, s, height, ink, align, Canvas::Title);
}

void Skin::forge()
{
    if (!console.empty())
        return;
    console.resize(art::kWidth * art::kHeight);
    const uint8_t *shade = art::console(), *light = art::glow();
    for (size_t i = 0; i < console.size(); ++i)
        console[i] = light[i] ? add(metal[shade[i]], glow[light[i]]) : metal[shade[i]];
}

void console(Canvas& c, const Skin& s)
{
    const Rect& a = c.clip();
    for (int y = a.y; y < a.y + a.h; ++y)
        std::copy_n(s.console.data() + y * art::kWidth + a.x, a.w, c.row(y) + a.x);
}

void key(Canvas& c, Rect r, const Skin& s, const char* name, Lamp lamp, bool live)
{
    if (lamp != Lamp::Off)
    {
        const Ink ink = lamp == Lamp::Hot ? s.light : s.accent;
        c.plate(r, 7, mix(ink, black, 120), mix(ink, black, 60));
        c.plate(inset(r, 2, 2), 5, mix(ink, white, 90), mix(ink, black, 30));
    }
    title(c, inset(r, 3, 0), name, 11, lamp != Lamp::Off ? black : live ? s.text : s.off);
}

void button(Canvas& c, Rect r, const Skin& s, const char* name, bool on, bool live)
{
    const Ink edge = on ? (live ? s.light : s.off) : live ? mix(s.deep, s.accent, 70) : 0xff2b2e31;
    c.plate(r, 7, edge, on ? edge : mix(edge, black, 90));
    const Rect face = inset(r, 2, 2);
    if (on)
        c.plate(face, 5, live ? mix(s.accent, white, 50) : 0xff5c6165, live ? mix(s.accent, black, 40) : 0xff45494d);
    else
        c.plate(face, 5, mix(black, s.accent, live ? 40 : 10), mix(black, s.accent, live ? 16 : 6));
    label(c, inset(r, 5, 0), name, 13, on ? black : live ? s.text : s.off);
}

void dial(Canvas& c, Rect column, int centre, const Skin& s, const DialLook& look)
{
    static const Turn turn;
    const bool live = !look.reason;
    const Rect tile{centre - art::kTubeCentre, kDialY - art::kTubeCentre, art::kTubeWidth, art::kTubeHeight};
    const int from = int(kTurn * std::min(look.position, look.origin)), to = int(kTurn * std::max(look.position, look.origin));
    const int tip = int(kTurn * look.position);
    const auto along = [&](int t, int a, int b) { // the light at t between a and b, soft over one pixel at the ends
        return std::clamp(std::min(t - a, b - t) * 256 / kTurnPerPixel + 128, 0, 256);
    };
    int lamps[9]; // where the lamp of each choice begins
    for (int i = 0; i <= look.choices; ++i)
        lamps[i] = i * kTurn / std::max(1, look.choices);
    const Rect a = tile.intersect(c.clip());
    for (int y = a.y; y < a.y + a.h; ++y)
    {
        const int line = (y - tile.y) * tile.w - tile.x;
        const auto* tube = art::tube() + line;
        const auto* at = turn.at + line;
        auto* out = c.row(y);
        for (int x = a.x; x < a.x + a.w; ++x)
        {
            if (!tube[x])
                continue;
            const int t = at[x];
            const int span = along(t, 0, kTurn);
            int glow = span * (live ? 30 : 14) >> 8;
            if (live && look.choices)
            {
                // One lamp for each choice.
                const int i = std::clamp(t * look.choices / kTurn, 0, look.choices - 1);
                const int lamp = along(t, lamps[i] + 100, lamps[i + 1] - 100);
                glow = lamp * (i == int(look.position * (look.choices - 1) + .5) ? 256 : 44) >> 8;
            }
            else if (live)
                glow = std::max({glow, along(t, from, to) * 224 >> 8, along(t, tip - 120, tip + 120)});
            if (live)
                out[x] = add(out[x], dim(s.tube[tube[x]], glow));
            else
                out[x] = add(out[x], dim(0xffffff, tube[x] * glow >> 8));
        }
    }
    // The mark on the knob points at the light.
    const float turnTo = float((135 + 270 * look.position) * kPi / 180), dx = std::cos(turnTo), dy = std::sin(turnTo);
    c.stroke(centre + .5f + 4 * dx, kDialY + .5f + 4 * dy, centre + .5f + 10 * dx, kDialY + .5f + 10 * dy, live ? white : s.off, 3);

    // The last column stops short of the screw in the corner.
    const Rect words{centre + 25, 239, std::min(column.x + column.w - 3, 767) - centre - 25, 11};
    label(c, words, look.name, 11, live ? s.text : s.off, -1);
    if (!live)
    {
        // The reason, in the place of the value: on one line, or on two of the most even length.
        const auto width = [](const char* text) { return Canvas::textWidth(text, 10); };
        if (width(look.reason) <= words.w)
            return label(c, {words.x, 257, words.w, 11}, look.reason, 10, kReason, -1);
        char lines[2][24] = {}, first[24];
        int widest = 1 << 20;
        for (const char* gap = std::strchr(look.reason, ' '); gap; gap = std::strchr(gap + 1, ' '))
        {
            std::snprintf(first, sizeof first, "%.*s", int(gap - look.reason), look.reason);
            if (const int wide = std::max(width(first), width(gap + 1)); wide < widest)
            {
                widest = wide;
                std::snprintf(lines[0], sizeof lines[0], "%s", first);
                std::snprintf(lines[1], sizeof lines[1], "%s", gap + 1);
            }
        }
        label(c, {words.x, 254, words.w, 10}, lines[0], 10, kReason, -1);
        return label(c, {words.x, 267, words.w, 10}, lines[1], 10, kReason, -1);
    }
    // The unit follows the number on one line.
    int size = 17;
    while (size > 10 && Canvas::textWidth(look.number, size) + (look.unit[0] ? 4 + Canvas::textWidth(look.unit, 10) : 0) > words.w)
        --size;
    c.text(words.x, 275 - size, look.number, size, white);
    if (look.unit[0])
        c.text(words.x + Canvas::textWidth(look.number, size) + 4, 265, look.unit, 10, s.accent);
}

// ---- The robot ------------------------------------------------------------------------------------------------

void robot(Canvas& c, const Skin& s)
{
    c.image(kWindow.x, kWindow.y, art::robot(s.voice), kWindow.w, kWindow.h, 9);
    // Shade behind the title, over antennas and cables.
    const Rect a = kLid.intersect(c.clip());
    for (int y = a.y; y < a.y + a.h; ++y)
        for (int x = a.x, shade = std::min(225, 22 * (kLid.y + kLid.h - y)); x < a.x + a.w; ++x)
            c.row(y)[x] = 0xff000000 | dim(c.row(y)[x], 256 - shade);
}

void eyes(Canvas& c, int voice, const Gaze& g, Face face)
{
    const float ox = face.x, oy = face.y, k = face.scale;
    const Robot& r = robots[voice];
    const Ink accent = r.accent, light = mix(accent, white, 150);
    const int power = g.awake ? 256 : 120;
    const float lookX = 2 * g.x - 1, lookY = 1 - 2 * g.y, faceX = ox + kFaceX * k, ey = oy + r.eyeY * k;
    const float w = r.eyeW * k, h = r.eyeH * k;
    if (r.eyes == Eyes::Visor)
    {
        const Rect v{int(faceX - w / 2 + 4 * k), int(ey - h / 2 + 3 * k), int(w - 8 * k), int(h - 5 * k)};
        if (g.shut)
        {
            c.shine(v, 6, faceX, ey, v.w * .6f, 5 * k, accent, 100);
            return c.shine(v, 6, faceX, ey, v.w * .56f, 3 * k, light, 256);
        }
        const float x = faceX + lookX * (v.w / 2 - 14 * k), y = ey + lookY * (h / 2 - 7 * k);
        c.shine(v, 6, faceX, ey, v.w * .62f, 5 * k, accent, power / 3);
        c.shine(v, 6, x, y, 46 * k, h * .7f, accent, power);
        return c.shine(v, 6, x, y, 17 * k, std::min(9 * k, h * .42f), light, power);
    }
    const bool round = r.eyes == Eyes::Round;
    const float hw = (round ? w : w / 2) - 2 * k, hh = (round ? h : h / 2) - 2 * k;
    for (int side : {-1, 1})
    {
        const float ex = faceX + side * r.eyeX * k;
        const Rect shape{int(ex - hw), int(ey - hh), int(2 * hw + 1), int(2 * hh + 1)};
        const float corners = round ? hw : 3 * k;
        if (g.shut)
        {
            c.shine(shape, corners, ex, ey, hw, 6 * k, accent, 200);
            c.shine(shape, corners, ex, ey, hw * .95f, 2.6f * k, light, 256);
            continue;
        }
        const float x = ex + lookX * hw * .42f, y = ey + lookY * hh * (round ? .42f : .34f);
        c.shine(shape, corners, x, y, hw * 1.25f, hw * 1.25f, accent, power);
        c.shine(shape, corners, x, y, hw * .52f, round ? hw * .52f : hh * .62f, light, power);
        if (g.awake)
            c.disc(x, y, (round ? 3.6f : 3.f) * k, white);
    }
}

Rect mouthBar(int voice, int i)
{
    return cell({kMouth.x + 3, kMouth.y + 2, kMouth.w - 6, kMouth.h - 4}, i, robots[voice].bands, robots[voice].bands > 12 ? 1 : 2);
}

void mouth(Canvas& c, const Skin& s, const uint8_t* steps, const char* words)
{
    if (words)
    {
        c.shine(kMouth, 3, kFaceX, kMouth.y + kMouth.h / 2, kMouth.w * .7f, kMouth.h * .9f, s.accent, 40);
        title(c, inset(kMouth, 5, 4), words, 11, s.accent);
        return;
    }
    const int middle = kMouth.y + kMouth.h / 2;
    for (int i = 0; i < robots[s.voice].bands; ++i)
    {
        const Rect b = mouthBar(s.voice, i);
        const int h = steps[i];
        // Hot in the middle, and cooler towards the lips.
        for (int y = std::max(b.y, middle - 1 - h); y < std::min(b.y + b.h, middle + 1 + h); ++y)
        {
            const int away = y < middle ? middle - 1 - y : y - middle;
            c.fill({b.x, y, b.w, 1}, h ? mix(mix(s.accent, s.light, 150), mix(s.accent, black, 70), away * 17) : mix(s.accent, black, 120));
        }
    }
}

// ---- Pictures -------------------------------------------------------------------------------------------------

void grip(Canvas& c, int x, int y, const Skin& s, bool live)
{
    const Rect reach{x - 30, y - 30, 61, 61};
    if (live)
        c.shine(reach, 0, x + .5f, y + .5f, 27, 27, s.accent, 190);
    c.disc(x + .5f, y + .5f, 11, live ? s.light : s.off);
    c.disc(x + .5f, y + .5f, 8.4f, live ? mix(s.accent, black, 96) : 0xff2a2d30);
    c.disc(x + .5f, y + .5f, 4.6f, live ? white : s.off);
}

void arrow(Canvas& c, int x, int y, int size, bool right, Ink ink)
{
    for (int i = 0; i <= size; ++i)
        c.fill({right ? x - size / 2 + i : x + size / 2 - i, y - (size - i), 1, 2 * (size - i) + 1}, ink);
}

} // namespace zilla::panel
