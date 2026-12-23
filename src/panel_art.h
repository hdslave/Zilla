// SPDX-License-Identifier: MIT
#pragma once

#include "canvas.h"

namespace zilla::panel
{
using Ink = uint32_t;

enum Family { Retro, Future, Robo, Vocalist, FamilyCount };
struct Finish
{
    Family family;
    Ink light, accent, shade;
    Ink base, text, value, glass, backlight;
};

constexpr Ink black = 0xff050709, white = 0xfff0f3f0, silver = 0xffb1babc;
constexpr Finish style[] = {
    {Retro,  0xffffdfa0, 0xffffb34c, 0xffb67630, 0xff151412, 0xfff3ead9, 0xffffca75, 0xff0e0e0c, 0xffffe6b7},
    {Future, 0xffc7ffff, 0xff5de5ed, 0xff208ca6, 0xff0e161f, 0xffe6f2fc, 0xff85f6fa, 0xff06121c, 0xffccfaff},
    {Robo,   0xffffce9e, 0xffff7540, 0xffcc481e, 0xff121518, 0xffeceff0, 0xffff925f, 0xff0a0e10, 0xffffd8af},
    {Vocalist, 0xfff1dcff, 0xffce9aff, 0xff9458cd, 0xff18131e, 0xfff9efff, 0xffddb7ff, 0xff100b18, 0xffeddaff}
};

void pageButton(Canvas& c, Rect r, const Finish& f, int index, const char* name, bool on);
void harness(Canvas& c, Rect r, const Finish& f, int index);
void deck(Canvas& c, Rect r, const Finish& f);
void cabinet(Canvas& c, Rect r, int headerHeight, const Finish& f);
void display(Canvas& c, Rect r, Rect badge, const Finish& f);
void dial(Canvas& c, Rect r, int centre, const Finish& f, const char* name, const char* value, double position);
void inputKey(Canvas& c, Rect r, const Finish& f, const char* name, int index, bool selected);
void bankKey(Canvas& c, Rect r, const Finish& f, const char* name, bool on);
void source(Canvas& c, Rect r, const Finish& f, const char* name, const char* value, bool enabled);
Ink mix(Ink a, Ink b, int amount);
Rect inset(Rect r, int dx, int dy);
Rect half(Rect r, int i);
void plate(Canvas& c, Rect r, Ink top, Ink bottom, int radius = 4);
void label(Canvas& c, Rect r, const char* s, int height, Ink colour, int align = 0);
void keysLabel(Canvas& c, Rect r, const Finish& f, bool keys);
void modeButton(Canvas& c, Rect r, const Finish& f, int index);
Rect choice(Rect r, int i, bool carrier);
void picker(Canvas& c, Rect r, const Finish& f, bool carrier, int current, const char* labels[]);
Rect keySlot(Rect r, int i);
Rect piano(Rect r, int slot);
Rect muteNote(Rect r);
int hitKey(Rect bed, int x, int y);
void keyboard(Canvas& c, Rect r, const Finish& f, const int notes[], int slot, int base, const int* previous);
void key(Canvas& c, Rect r, const char* name, bool selected, const Finish& f, bool hold = false);
void spectrum(Canvas& c, Rect r, const Finish& f, const uint8_t* values, int count, const uint8_t* previous);
Rect padArea(Rect r);
void pad(Canvas& c, Rect r, const Finish& f, const char* names[2], const char* values[2],
         double x, double y, bool down, bool notes, bool upper);
Rect rail(Rect r);
void slider(Canvas& c, Rect r, const Finish& f, const char* name, const char* str, double value);
} // namespace zilla::panel
