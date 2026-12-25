// SPDX-License-Identifier: MIT
// What the notes are played with. Two octaves of keys, whose drawing and hit testing share the same geometry, and what
// takes their place while the pads play.
#include "panel_art.h"

#include <algorithm>
#include <cstdio>

namespace zilla::panel
{
namespace
{
constexpr int kWhites = 15;
constexpr int8_t whiteOf[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6}; // -1: a black key
constexpr int8_t semitone[7] = {0, 2, 4, 5, 7, 9, 11};
} // namespace

Rect whiteKey(Rect bed, int i)
{
    return cell(bed, i, kWhites, 2);
}

Rect pianoKey(Rect bed, int offset)
{
    const int octave = offset / 12, white = whiteOf[offset % 12];
    if (white >= 0)
        return whiteKey(bed, 7 * octave + white);
    const Rect left = whiteKey(bed, 7 * octave + whiteOf[offset % 12 - 1]);
    const int w = left.w * 64 / 100;
    return {left.x + left.w + 1 - w / 2, bed.y, w, bed.h * 58 / 100};
}

int hitKey(Rect bed, int x, int y)
{
    if (!bed.contains(x, y))
        return -1;
    for (int i = 0; i < kKeys; ++i)
        if (whiteOf[i % 12] < 0 && pianoKey(bed, i).contains(x, y))
            return i;
    // Two pixels part the white keys. Give them to the key on their left.
    for (int i = kWhites; i-- > 0;)
        if (x >= whiteKey(bed, i).x)
            return i / 7 * 12 + semitone[i % 7];
    return 0;
}

void piano(Canvas& c, Rect bed, const Skin& s, const Keyboard& k)
{
    c.plate({bed.x - 2, bed.y - 2, bed.w + 4, bed.h + 4}, 4, black, black);
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < kKeys; ++i)
        {
            const bool sharp = whiteOf[i % 12] < 0;
            if (sharp != (pass == 1))
                continue;
            const Rect r = pianoKey(bed, i);
            const int slot = k.slotOf[i];
            const bool held = i == k.held, lit = held || slot >= 0, off = k.base + i > k.top;
            Ink top, foot;
            if (lit)
            {
                const Ink ink = held || slot == k.selected ? s.accent : mix(s.accent, black, 90);
                top = mix(ink, black, 70), foot = mix(ink, white, 60);
            }
            else if (sharp)
                top = off ? 0xff232629 : 0xff101214, foot = off ? 0xff2d3034 : 0xff33373b;
            else
                top = off ? 0xff4a4e52 : 0xffaeb0ae, foot = off ? 0xff5a5f63 : 0xffe9e8e2;
            if (sharp)
                c.plate({r.x - 2, r.y - 2, r.w + 4, r.h + 4}, 4, black, black);
            c.plate(r, sharp ? 3 : 4, top, foot);
            if (sharp)
                c.fill({r.x + 3, r.y + r.h - 8, r.w - 6, 2}, mix(foot, white, 60));
            const Rect tag{r.x + 1, r.y + r.h - 18, r.w - 2, 13};
            const Ink print = lit ? black : off ? 0xff24272a : 0xff55585a;
            char text[4];
            if (slot >= 0 && k.numbered)
            {
                std::snprintf(text, sizeof text, "%d", slot + 1);
                label(c, sharp ? Rect{tag.x, tag.y - 6, tag.w, tag.h} : tag, text, 13, black);
            }
            else if (!sharp && (i % 12 == 0 || lit))
            {
                // Name every C, and the keys that sound, in the register the host uses for notes.
                std::snprintf(text, sizeof text, "%c%d", "CxDxEFxGxAxB"[i % 12], std::clamp((k.base + i) / 12 - 1, 0, 9));
                label(c, tag, text, 11, print);
            }
        }
}

void chord(Canvas& c, int x, int y, const Skin& s, const int8_t (&above)[3])
{
    const auto lit = [&](int note) { return note == 0 || std::find(above, above + 3, note) != above + 3; };
    const Ink held = mix(s.accent, white, 40);
    c.plate({x - 3, y - 3, kChordWidth + 6, kChordHeight + 6}, 4, black, black);
    for (int i = 0; i < 8; ++i)
        c.plate({x + 12 * i, y, 13, kChordHeight}, 3, black, black),
            c.plate({x + 12 * i + 1, y, 11, kChordHeight}, 2, lit(i / 7 * 12 + semitone[i % 7]) ? held : 0xff777b7f,
                    lit(i / 7 * 12 + semitone[i % 7]) ? held : 0xffa4a7a8);
    for (int note = 1; note < 12; ++note)
        if (whiteOf[note] < 0)
        {
            const Rect key{x + 12 * whiteOf[note - 1] + 8, y, 9, kChordHeight * 6 / 10};
            c.plate({key.x - 1, key.y, key.w + 2, key.h + 1}, 2, black, black);
            if (lit(note))
                c.plate(key, 2, held, held);
        }
}

void field(Canvas& c, Rect r, const Skin& s, const Field& f)
{
    const bool live = f.liveX || f.liveY;
    const Ink ink = live ? s.accent : s.off;
    c.plate(r, 8, mix(black, ink, 130), mix(black, ink, 90));
    const Rect glass = inset(r, 2, 2);
    c.plate(glass, 6, mix(black, ink, 26), mix(black, ink, 14));
    const auto column = [&](float v) { return r.x + kFieldEdge + int((r.w - 2 * kFieldEdge) * v + .5f); };
    const auto line = [&](float v) { return r.y + r.h - kFieldEdge - int((r.h - 2 * kFieldEdge) * v + .5f); };
    const int x = column(f.x), y = line(f.y);
    // A fill that starts at an end starts at the glass.
    const int x0 = f.fromX > 0 ? column(f.fromX) : glass.x + 2, y0 = f.fromY > 0 ? line(f.fromY) : glass.y + glass.h - 2;
    c.plate({std::min(x, x0), std::min(y, y0), std::abs(x - x0) + 1, std::abs(y - y0) + 1}, 0, mix(black, ink, 84), mix(black, ink, 48));
    c.fill({x, glass.y, 1, glass.h}, mix(black, f.liveX ? s.light : s.off, 130));
    c.fill({glass.x, y, glass.w, 1}, mix(black, f.liveY ? s.light : s.off, 130));
}

} // namespace zilla::panel
