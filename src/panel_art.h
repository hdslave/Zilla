// SPDX-License-Identifier: MIT
//
// The robots and the parts of their console. Everything is drawn from its place and state alone, so a part repainted
// on its own matches the same part in a full render pixel for pixel. All coordinates are on the 780 x 285 panel.
#pragma once

#include "canvas.h"

#include <vector>

namespace zilla::panel
{
using Ink = uint32_t;

enum Voice : uint8_t { Intergalactic, Clockwork, Classic, Crystal, Glass, Droid, Planet, Circuit, Daft, VoiceCount };
enum class Eyes : uint8_t { Round, Square, Visor };
struct Robot
{
    const char* name;
    const char* character;
    Ink accent, metal; // the colour of everything lit, and the tint of the console
    Eyes eyes;
    float eyeX, eyeY, eyeW, eyeH; // the right eye from the middle of the face, or the visor
    int bands;                    // the bars in its mouth
};
extern const Robot robots[VoiceCount];

constexpr Ink black = 0xff050709, white = 0xfff6f7f4;

// a at 0, b at 256.
inline Ink mix(Ink a, Ink b, int amount) { return blend(a, b, amount < 0 ? 0 : amount > 256 ? 256 : amount); }

// The console in one voice's colours.
struct Skin
{
    int voice = -1;
    Ink accent, light, deep;     // lit, hottest, and an outline that is there but not lit
    Ink text, quiet, off;        // lettering: names, small print, and a control that does nothing now
    uint32_t metal[256], glow[256], tube[256];
    std::vector<uint32_t> console; // the metal in this light, painted once for each robot
    void wear(int voice);
    void forge();
};

Rect inset(Rect r, int dx, int dy);
Rect cell(Rect r, int i, int count, int gap);

// Lettering that shrinks to fit. align: -1 left, 0 centre, 1 right.
void label(Canvas& c, Rect r, const char* s, int height, Ink ink, int align = 0, Canvas::Font font = Canvas::Plain);
void title(Canvas& c, Rect r, const char* s, int height, Ink ink, int align = 0);

void console(Canvas& c, const Skin& s);
// A key of the console: PLAY..IN/OUT, and HOLD, which burns brighter.
enum class Lamp : uint8_t { Off, On, Hot };
void key(Canvas& c, Rect r, const Skin& s, const char* name, Lamp lamp, bool live);
// A button on the glass.
void button(Canvas& c, Rect r, const Skin& s, const char* name, bool on, bool live = true);

struct DialLook
{
    const char* name;
    char number[16], unit[12];
    const char* reason; // null while the control is live
    double position;    // 0..1
    double origin;      // where the light starts: 0, or .5 for a control that swings both ways
    int choices;        // 0 for a continuous control
};
constexpr int kDialY = 260;
// A small knob at `centre`, with its name and value to the right of it, in one column of the strip.
void dial(Canvas& c, Rect column, int centre, const Skin& s, const DialLook& look);

// ---- The robot, in its window ----
constexpr Rect kWindow{10, 10, 186, 220}, kEyes{33, 63, 141, 50}, kMouth{54, 124, 98, 37};
constexpr Rect kPlate{14, 188, 178, 38}, kLid{10, 10, 186, 26}; // the name plate, and the shaded strip for the title
struct Gaze
{
    float x, y;       // 0..1, where the finger or the dials point it
    bool shut, awake; // Hold closes the eyes. They glow when a voice comes in
};
void robot(Canvas& c, const Skin& s);
// Drawn on a face at (x, y) and that size. The first is the robot in the window, and a card shows a smaller one.
struct Face
{
    float x, y, scale;
};
constexpr Face kFace{-10.3f, 14.9f, 1.1f};
void eyes(Canvas& c, int voice, const Gaze& gaze, Face face = kFace);
constexpr int kMouthSteps = 17;
Rect mouthBar(int voice, int i);
// words: what the robot says instead of the voice, or null.
void mouth(Canvas& c, const Skin& s, const uint8_t* steps, const char* words);

// The round grip on a picture that a finger can move.
void grip(Canvas& c, int x, int y, const Skin& s, bool live);
void arrow(Canvas& c, int x, int y, int size, bool right, Ink ink);

// ---- The keyboard: two octaves and the C above ----
constexpr int kKeys = 25;
Rect whiteKey(Rect bed, int i);
Rect pianoKey(Rect bed, int offset);
int hitKey(Rect bed, int x, int y); // semitones above the base, or -1
struct Keyboard
{
    int8_t slotOf[kKeys]; // the note slot (0..4) that plays each key, or -1
    int selected, held;   // the slot being set, and the key a pad or MIDI note plays, or -1
    int base, top;        // the lowest note, and the highest that can be chosen
    bool numbered;        // print the slots on their keys
};
void piano(Canvas& c, Rect bed, const Skin& s, const Keyboard& k);
// One octave of small keys with a chord on it: the C, and `above` in semitones over it.
constexpr int kChordWidth = 97, kChordHeight = 34;
void chord(Canvas& c, int x, int y, const Skin& s, const int8_t (&above)[3]);
// An XY pad on the glass, filled from the origins (0..1) to the grip.
struct Field
{
    float x, y, fromX, fromY;
    bool liveX, liveY;
};
void field(Canvas& c, Rect r, const Skin& s, const Field& f);
constexpr int kFieldEdge = 13; // how near the grip comes to the edge
} // namespace zilla::panel
