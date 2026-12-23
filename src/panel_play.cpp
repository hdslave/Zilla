// SPDX-License-Identifier: MIT
// Shared geometry for the channel picker and playable carrier.
#include "panel_art.h"
#include "units.h"

#include <algorithm>
#include <cstdio>

namespace zilla::panel
{
Rect choice(Rect r, int i, bool carrier)
{
    const int header = r.h / 8;
    const int row = i < 6 ? i % 3 : 3;
    const int y = r.y + header + row * (r.h - header) / 4;
    const int end = r.y + header + (row + 1) * (r.h - header) / 4;
    const Rect line{r.x, y, r.w, end - y - (row == 3 ? 0 : 2)};
    if (!carrier && row == 3)
        return i == 7 ? line : Rect{};
    return half(line, i < 6 ? i / 3 : i - 6);
}

void picker(Canvas& c, Rect r, const Finish& f, bool carrier, int current, const char* labels[])
{
    const Rect title{r.x, r.y, r.w, r.h / 8 - 4};
    c.fill(r, f.base);
    const int mid = title.y + title.h / 2;
    const int gap = std::min(95, r.w / 3);
    for (int side : {-1, 1})
    {
        const int x = r.x + r.w / 2 + gap * side;
        const int len = r.w / 2 - gap - 12;
        if (len > 0)
            c.fill({x - (side < 0 ? len : 0), mid, len, 1}, mix(f.base, f.accent, 78));
    }
    label(c, title, carrier ? "CARRIER SOURCE" : "MODULATOR SOURCE", 11, f.backlight);
    for (int i = 0; i < 8; ++i)
    {
        const auto cell = choice(r, i, carrier);
        if (cell.empty())
            continue;
        const int id = i == 6 ? 0 : i + int(carrier);
        inputKey(c, cell, f, i == 7 ? "Cancel" : labels[id], i, i != 7 && id == current);
    }
}

Rect keySlot(Rect r, int i)
{
    const int left = i * (r.w + 3) / 7;
    return {r.x + left, r.y, (i + 1) * (r.w + 3) / 7 - left - 3, r.h / 3};
}

Rect muteNote(Rect r)
{
    const int w = keySlot(r, 0).w;
    return {r.x + r.w - w, r.y + r.h / 3 + 4, w, r.h - r.h / 3 - 4};
}

Rect piano(Rect r, int slot)
{
    const Rect mute = muteNote(r);
    return {r.x, mute.y, r.w - (slot > 0 ? mute.w + 3 : 0), mute.h};
}

namespace
{
constexpr int natural[] = {0, 2, 4, 5, 7, 9, 11, 12};

Rect ivory(Rect r, int i)
{
    const int left = i * r.w / 8;
    return {r.x + left, r.y, (i + 1) * r.w / 8 - left, r.h};
}

Rect ebony(Rect r, int i)
{
    const int w = std::max(2, r.w / 14);
    return {ivory(r, i + 1).x - w / 2, r.y, w, r.h * 3 / 5};
}
} // namespace

int hitKey(Rect bed, int x, int y)
{
    for (int i = 0; i < 7; ++i)
        if (natural[i + 1] - natural[i] == 2 && ebony(bed, i).contains(x, y))
            return natural[i] + 1;
    for (int i = 0; i < 8; ++i)
        if (ivory(bed, i).contains(x, y))
            return natural[i];
    return -1;
}

void keyboard(Canvas& c, Rect r, const Finish& f, const int notes[], int slot, int base, const int* previous)
{
    const bool boss = f.family == Robo;
    const int maxBase = slot ? 72 : 84;
    auto button = [&](Rect t, const char* text, bool active, bool enabled) {
        if (enabled)
            bankKey(c, t, f, text, active);
        else
        {
            c.fill(t, f.glass);
            label(c, t, text, 11, 0xff869094);
        }
    };
    if (!previous)
    {
        button(keySlot(r, 0), "< OCT", false, base > 24);
        button(keySlot(r, 6), "OCT >", false, base < maxBase);
    }
    for (int i = 0; i < (boss ? 1 : 5); ++i)
    {
        if (previous && previous[i] == notes[i])
            continue;
        char name[8], text[32];
        const char* pitch = notes[i] ? units::noteName(notes[i], name, sizeof name) : "+";
        if (boss)
        {
            std::snprintf(text, sizeof text, "PULSE  %s", pitch);
            button(keySlot(r, 1).unite(keySlot(r, 5)), text, true, true);
        }
        else
            button(keySlot(r, i + 1), pitch, i == slot, true);
    }
    if (slot && (!previous || (previous[slot] == 0) != (notes[slot] == 0)))
        button(muteNote(r), "OFF", notes[slot] == 0, true);

    const auto bed = piano(r, slot);
    auto changed = [&](int midi) {
        if (!previous || (midi == notes[slot]) != (midi == previous[slot]))
            return true;
        const auto lit = [midi](const int* chord) { return std::find(chord, chord + 5, midi) != chord + 5; };
        return !boss && lit(notes) != lit(previous);
    };
    auto drawKey = [&](Rect key, int midi, bool dark) {
        const bool focus = midi == notes[slot];
        const bool chord = !boss && std::find(notes, notes + 5, midi) != notes + 5;
        plate(c, key, black, black, 2);
        const Ink ivory = f.family == Retro ? 0xffefe6d5 : white;
        const Ink top = dark ? 0xff393e44 : mix(ivory, black, 78);
        const Ink face = focus ? f.light : dark ? 0xff15191c : ivory;
        const auto cap = inset(key, 1, 1);
        plate(c, cap, mix(top, black, 62), mix(top, black, 92), 2);
        plate(c, {cap.x, cap.y, cap.w, cap.h - 4}, top, face, 2);
        const int cy = key.y + key.h - 6;
        c.fill({cap.x + 2, cy - 1, cap.w - 4, 1}, dark ? 0xff646b6e : white);
        if (chord || focus)
            c.fill({key.x + 3, cy, key.w - 6, 4}, focus ? f.accent : f.shade);
        if (dark)
        {
            if (focus)
                c.fill({cap.x + 1, cap.y + 2, cap.w - 2, 3}, f.accent);
            return;
        }
        char name[8];
        units::noteName(midi, name, sizeof name);
        const int h = key.h * 2 / 5;
        label(c, {key.x, key.y + key.h - h, key.w, h - 5}, name, std::min(h / 2, 12), black);
    };
    // A redrawn white key also covers part of each adjacent black key.
    bool repaint[8];
    for (int i = 0; i < 8; ++i)
    {
        repaint[i] = changed(base + natural[i]);
        if (repaint[i])
            drawKey(ivory(bed, i), base + natural[i], false);
    }
    for (int i = 0; i < 7; ++i)
        if (natural[i + 1] - natural[i] == 2 && (repaint[i] || repaint[i + 1] || changed(base + natural[i] + 1)))
            drawKey(ebony(bed, i), base + natural[i] + 1, true);
}
} // namespace zilla::panel
