// SPDX-License-Identifier: MIT
// The two screen extensions share one set of drawing and touch coordinates.
//
// The robot is the instrument: its window on the left shows the voice in use and is always an XY pad. Beside it, six
// pages each show one picture of what their controls do, over the six dials above the six encoders. control_state.h
// says which controls do nothing at the moment. Those turn gray and say why, and when a whole picture sleeps, a button
// in its place wakes it.
#include "art.h"
#include "control_state.h"
#include "units.h"
#include "vocoder.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace zilla
{
namespace ui = panel;
namespace
{
constexpr VocoderParam notes[] = {kNote, kNote2, kNote3, kNote4, kNote5};
constexpr clap_id empty = CLAP_INVALID_ID;
constexpr int kPanelW = art::kWidth, kPanelH = art::kHeight;

// IDs 0..6 remain the pages of the closed editor. Play has one bank per engine, made of controls that engine uses.
enum { FirstBank = 7, PlayRetro = FirstBank, PlayFuture, PlayDroid, PlayLex, PlayDaft, DaftPads, DroidPads, ChordPads, FirstSection };
constexpr RemotePage bankOf[] = {
    {"Retro", {kShift, kSharp, kAttack, kRelease, kDetail, kMix, empty, empty}},
    {"Future", {kShift, kSharp, kWidth, kDetail, kRelease, kMix, empty, empty}},
    {"Droid", {kShift, kSharp, kNote, kDrive, kDetail, kMix, empty, empty}},
    {"Lex", {kDelay, kReturn, kTone, kDrive, kWidth, kMix, empty, empty}},
    {"Daft", {kNote, kGlide, kShift, kTone, kWidth, kMix, empty, empty}},
    // While the pads play, the notes on these pages have nothing to do.
    {"Daft pads", {kFine, kGlide, kShift, kTone, kWidth, kMix, empty, empty}},
    {"Droid pads", {kShift, kSharp, kFine, kDrive, kDetail, kMix, empty, empty}},
    {"Chord pads", {kPadChord, kFine, kGlide, kWidth, kDrive, kMix, empty, empty}},
    {"Voice", {kShift, kSpread, kSharp, kDetail, kTolerance, kGate, empty, empty}},
    {"Speech", {kAttack, kRelease, kSibilance, kSibFreq, kHissMode, kBalance, empty, empty}},
    {"Synth", {kWave, kFine, kCutoff, kResonance, kGlide, kLevel, empty, empty}},
    {"Chord", {kNote, kNote2, kNote3, kNote4, kNote5, kGlide, empty, empty}},
    {"In/Out", {kDrive, kTone, kWidth, kGate, kGain, kMix, empty, empty}},
};
constexpr const char* sectionName[] = {"PLAY", "VOICE", "SPEECH", "SYNTH", "CHORD", "IN/OUT"};
static_assert(FirstSection - FirstBank + VocoderScreen::SectionCount - 1 == sizeof bankOf / sizeof *bankOf);

int playBank(Engine engine, bool live)
{
    switch (engine)
    {
    case Crystalline: return PlayFuture;
    case Droid: return live ? DroidPads : PlayDroid;
    case Lex: return PlayLex;
    case Daft: return live ? DaftPads : PlayDaft;
    default: return PlayRetro;
    }
}

const RemotePage& bankFor(VocoderScreen::Section section, Engine engine, bool live, int* id = nullptr)
{
    const int i = section == VocoderScreen::Play ? playBank(engine, live) :
                  section == VocoderScreen::Chord && live && engine != Lex ? ChordPads : FirstSection + section - 1;
    if (id)
        *id = i;
    return bankOf[i - FirstBank];
}

ui::Voice voiceOf(const double* values)
{
    const bool second = values[paramIndex(engineOf(values) == Lex ? kDelayVoice : kFutureVoice)] >= .5;
    switch (engineOf(values))
    {
    case Crystalline: return second ? ui::Glass : ui::Crystal;
    case Droid: return ui::Droid;
    case Lex: return second ? ui::Circuit : ui::Planet;
    case Daft: return ui::Daft;
    case Clockwork: return ui::Clockwork;
    case Classic: return ui::Classic;
    default: return ui::Intergalactic;
    }
}

// Whether the engine has this control at all. One that merely sleeps can still be set.
bool exists(clap_id id, const double* values) { return !(control::unused[engineOf(values)] >> id & 1); }

// Chord buttons, as semitones above the root. A note past the top of Notes 2-5 folds down an octave.
constexpr const char* chordName[] = {"SOLO", "FIFTH", "MINOR", "MAJOR"};
constexpr int8_t chordShapes[4][4] = {{0, 0, 0, 0}, {7, 0, 0, 0}, {3, 7, 0, 0}, {4, 7, 0, 0}};
constexpr int kTopRoot = 96, kTopHarmony = 84;
double harmony(int shape, int i, double root)
{
    if (!chordShapes[shape][i])
        return 0;
    double note = root + chordShapes[shape][i];
    while (note > kTopHarmony)
        note -= 12;
    return note;
}

// ---- The layout, on the unit's 780 x 285 panel ------------------------------------------------------------------
// The console's artwork has its openings in these places (tools/art/console.py).

constexpr Rect kPanel{0, 0, kPanelW, kPanelH}, kStage{208, 48, 566, 186}, kGlass{217, 55, 548, 170};
constexpr int kStrip = 236; // the knobs begin here
constexpr Rect kHoldKey{674, 6, 76, 36};
constexpr Rect tabKey(int i) { return {208 + 77 * i, 6, 74, 36}; }
// The columns lie under the machine's six encoders. A finger owns the whole column of a knob.
constexpr int kColumns[] = {0, 115, 252, 389, 526, 663, kPanelW}, kKnobs[] = {28, 143, 280, 417, 554, 687};
constexpr Rect dialColumn(int i) { return {kColumns[i], kStrip, kColumns[i + 1] - kColumns[i], kPanelH - kStrip}; }

constexpr Rect kPlateBack{ui::kPlate.x, ui::kPlate.y, 42, ui::kPlate.h};
constexpr Rect kPlateNext{ui::kPlate.x + ui::kPlate.w - 42, ui::kPlate.y, 42, ui::kPlate.h};
constexpr Rect kPad{26, 32, 154, 148}; // the part of the robot's window that spans the whole range

// The keyboard pages: a row of buttons over the keys.
constexpr Rect kKeyRow{217, 54, 548, 38}, kBed{219, 98, 544, 128};
constexpr Rect octave(int side) { return {side ? 705 : 217, 54, 60, 38}; }
constexpr Rect kBetween{283, 54, 416, 38};
// While the pads play, PLAY has two XY pads over a row of buttons for the other hand, and CHORD what one pad plays.
constexpr Rect kFields{217, 72, 548, 101}, kSounding{420, 55, 345, 14};
Rect fieldAt(int side) { return ui::cell(kFields, side, 2, 6); }
Rect throwKey(int i) { return ui::cell({217, 179, 548, 46}, i, 5, 6); }
Rect chordPad(int i) { return ui::cell({217, 74 + 78 * (i / 4), 548, 73}, i % 4, 4, 6); }
Rect chordKey(int i) { return ui::cell(kBetween, i, 4, 5); }
Rect slotKey(int i) { return ui::cell(kBetween, i, 5, 5); }

// The line-up: nine cards and the way out.
constexpr Rect card(int i) { return {2 + 156 * (i % 5), 2 + 142 * (i / 5), 152, 139}; }

// SPEECH and SYNTH have two pictures side by side.
constexpr Rect kWords{217, 55, 262, 170}, kNoise{499, 55, 266, 170};
Rect noiseKey(int i) { return ui::cell({kNoise.x, 55, kNoise.w, 38}, i, 3, 5); }
constexpr Rect kNoisePlot{499, 98, 266, 126};
constexpr Rect kWaves{217, 74, 222, 150}, kFilterPlot{457, 74, 308, 148};
Rect waveKey(int i) { return ui::cell(kWaves, i, 3, 5); }

// IN/OUT: the voice above the robot's tone, with the same channel in the same column.
constexpr Rect routeRow(int line) { return {217, 56 + 58 * line, 548, 50}; }
Rect routeKey(int line, int i) { return ui::cell({321, routeRow(line).y, 444, 50}, i, 5, 5); }
constexpr Rect kSplit{321, 172, 138, 50}, kSwap{464, 172, 84, 50}, kAdvice{556, 172, 209, 50};
// The picker over it: the host's tracks in two rows of eight, then which side of the track, and the way out.
Rect trackKey(int i) { return ui::cell({217, 79 + 49 * (i / 8), 548, 44}, i % 8, 8, 5); }
Rect sideKey(int i) { return ui::cell({217, 179, 300, 44}, i, 3, 5); }
constexpr Rect kPicked{635, 179, 130, 44};

// The filter bank, on a true frequency axis: 79.5 Hz at the left edge, and eight octaves.
constexpr Rect kBank{217, 72, 548, 142};
constexpr float kOctave = kBank.w / 8.f;
constexpr int kBandSteps = 24;
struct Bands
{
    int count;
    bool recent; // Droid and Daft have no filter bank. Theirs are the last moments of the voice, the newest on the right.
    float first, pitch, sharpness; // panel columns
    explicit Bands(const double* v)
    {
        // Spread stretches the five octaves from 159 Hz, and Sharp doubles or halves the Q, as in the DSP.
        const auto at = [&](VocoderParam p) { return float(v[paramIndex(p)]); };
        count = ui::robots[voiceOf(v)].bands;
        recent = engineOf(v) == Droid || engineOf(v) == Daft;
        if (recent)
        {
            pitch = float(kBank.w) / count;
            first = kBank.x + pitch / 2;
            sharpness = 0;
            return;
        }
        first = kBank.x + kOctave * (1 + at(kShift) / 12);
        pitch = kOctave * 5 * (exists(kSpread, v) ? .8f + .4f * at(kSpread) : 1.f) / (count - 1);
        sharpness = 4.3f * std::exp2(exists(kSharp, v) ? 2 * (at(kSharp) - .5f) : 0.f) * 1.386f / kOctave;
    }
    int nearest(float x) const { return std::clamp(int(std::floor((x - first) / pitch + .5f)), 0, count - 1); }
    float height(float x) const
    {
        const float u = sharpness * (x - first - pitch * nearest(x));
        return 1 / (1 + u * u);
    }
    // The columns in which bands a..b are the nearest.
    Rect columns(int a, int b) const
    {
        const int from = a ? int(first + pitch * (a - .5f)) - 1 : kBank.x;
        const int to = b < count - 1 ? int(first + pitch * (b + .5f)) + 2 : kBank.x + kBank.w;
        return Rect{from, kBank.y, to - from, kBank.h}.intersect(kBank);
    }
};

// Where each grip sits, and the values a finger at a point asks for. Positions run from 0 to 1.
constexpr float kBankLeft = kBank.x + 16, kBankSpan = kBank.w - 32, kBankTop = 82, kBankFall = 120;
constexpr Rect kEchoes{217, 74, 548, 148};
constexpr float kEchoPerMs = 15, kEchoFoot = 220, kEchoTall = 138;

constexpr float kWordsFoot = 220, kWordsTop = 86;
float attackX(double v) { return kWords.x + 16 + 96 * float(v); }
float releaseX(double v) { return kWords.x + 150 + 98 * float(v); }

float noiseX(double v) { return kNoisePlot.x + 60 + 180 * float(v); }
float noiseY(double v) { return kNoisePlot.y + kNoisePlot.h - 12 - 90 * float(v); }

// A two-pole low-pass in decibels, on the same log axis as Cutoff: 80 Hz to 12 kHz.
constexpr float kFilterLeft = kFilterPlot.x + 24, kFilterSpan = kFilterPlot.w - 70, kFilterPeak = .7f, kFilterRange = 6;
constexpr float kFilterPerDb = 3.2f;
float filterRow(float db) { return kFilterPlot.y + 62 - db * kFilterPerDb; }
float filterQ(double resonance) { return kFilterPeak + kFilterRange * float(resonance); }

// ---- Words --------------------------------------------------------------------------------------------------------

int choicesOf(const ParamInfo& p) { return p.flags & CLAP_PARAM_IS_ENUM ? int(p.max - p.min) + 1 : 0; }

void capitals(char* s)
{
    for (; *s; ++s)
        if (*s >= 'a' && *s <= 'z')
            *s -= 'a' - 'A';
}

// What a sleeping picture says, and the button that wakes it.
struct Notice
{
    const char* title; // null when the picture is awake
    const char* text;
    const char* fix; // null when there is nothing to press
    clap_id id;      // the parameter the button sets, or 0 to choose another robot
    double value;
};
Notice noticeFor(const char* reason, const char* absent = "")
{
    if (!reason)
        return {};
    const auto is = [reason](const char* s) { return !std::strcmp(reason, s); };
    if (is("MIX IS 0%"))
        return {reason, "You only hear your own voice.", "SET MIX TO 100%", kMix, 1};
    if (is("SYNTH IS OFF"))
        return {reason, "An input is the robot's tone.", "TURN SYNTH ON", kCarSrc, 0};
    if (is("HISS ONLY"))
        return {reason, "The robot whispers. It has no tone.", "ADD THE TONE", kHissMode, 1};
    if (is("HOLD IS ON"))
        return {reason, "The robot holds its last sound.", "RELEASE HOLD", kHold, 0};
    return {reason, absent, "CHOOSE ANOTHER ROBOT", 0, 0};
}
Rect noticeKey(Rect area)
{
    const int w = std::min(area.w - 20, 236);
    return {area.x + (area.w - w) / 2, area.y + area.h - 78, w, 50};
}

// The parameter that speaks for a whole picture. Side 1 is the right half of SPEECH.
Notice noticeOf(VocoderScreen::Section section, int side, const double* values, bool live)
{
    const auto reason = [&](VocoderParam id) { return inactiveReason(id, values, live); };
    switch (section)
    {
    case VocoderScreen::Play:
        if (engineOf(values) == Lex)
            return noticeFor(reason(kReturn));
        return live ? noticeFor(values[paramIndex(kMix)] <= 0 ? "MIX IS 0%" : nullptr) : noticeFor(reason(kNote));
    case VocoderScreen::Voice: return noticeFor(reason(kShift), "This robot is an echo. It has no voice filters.");
    case VocoderScreen::Speech:
        if (!side)
            return noticeFor(reason(kAttack), "This robot follows your words by itself.");
        return noticeFor(reason(kHissMode) ? reason(kSibilance) : nullptr, "It has no hiss to set.");
    case VocoderScreen::Synth: return noticeFor(reason(kCutoff), "This robot has no synth to shape.");
    case VocoderScreen::Chord:
        return noticeFor(reason(live ? kPadChord : kNote), exists(kNote, values) ? "This robot sings one note at a time."
                                                                                : "This robot is an echo. It sings no notes.");
    default: return noticeFor(values[paramIndex(kMix)] <= 0 ? "MIX IS 0%" : nullptr);
    }
}
bool halves(VocoderScreen::Section section, const double* values, bool live)
{
    // Two notices that would read the same make one.
    const Notice a = noticeOf(section, 0, values, live), b = noticeOf(section, 1, values, live);
    return section == VocoderScreen::Speech && !(a.title && b.title && !std::strcmp(a.title, b.title));
}

// The two controls a finger on the robot moves.
struct Axes
{
    VocoderParam x, y;
};
Axes faceAxes(const double* values)
{
    const Engine engine = engineOf(values);
    return engine == Lex ? Axes{kDelay, kReturn} : Axes{kShift, engine == Daft ? kTone : kSharp};
}

// What the two XY pads on PLAY move: controls that neither the robot's face nor the knobs of that page have.
Axes fieldAxes(int side, const double* values, bool live)
{
    switch (engineOf(values))
    {
    case Droid: return side ? Axes{kGlide, kWidth} : Axes{kRelease, kTone};
    case Daft: return side ? Axes{kGlide, kWidth} : Axes{kFine, kDrive};
    default:
        if (inactiveReason(kCutoff, values, live)) // no synth to play with
            return side ? Axes{kTone, kDrive} : Axes{kSpread, kWidth};
        return side ? Axes{kGlide, kDrive} : Axes{kCutoff, kResonance};
    }
}
const char* directionOf(VocoderParam id, bool up)
{
    switch (id)
    {
    case kRelease: return "SHORT TO LONG";
    case kTone: return up ? "WARMTH" : "BRIGHT TO WARM";
    case kGlide: return "SLIDE TO THE NEXT PAD";
    case kWidth: return "WIDTH";
    case kFine: return "FLAT TO SHARP";
    case kDrive: return "DIRT";
    case kSpread: return "PACKED TO STRETCHED";
    case kCutoff: return "DARK TO BRIGHT";
    default: return "RINGING EDGE";
    }
}

// The buttons below them act while a finger is down. The control then goes back to where it was.
struct Throwing
{
    const char* name;
    const char* text;
    VocoderParam id;
    double value;
};
constexpr int kThrows = 5;
Throwing throwOf(int i, const double* values)
{
    constexpr Throwing all[] = {{"GIANT", "A giant, until you lift", kShift, -12}, {"TINY", "A tiny one, until you lift", kShift, 12},
                                {"BLUR", "Blurred, until you lift", kRelease, .8}, {"FREEZE", "Frozen, until you lift", kHold, 1},
                                {"HUMAN", "You, until you lift", kMix, 0}, {"SLIDE", "Notes slide, until you lift", kGlide, .6}};
    return all[i == 2 && !exists(kRelease, values) ? 5 : i];
}

constexpr int kSilentFrames = 45; // about a second, so the robot does not speak up between words
constexpr int kMovingFrames = 45;
constexpr int kGazeSteps = 48;

// What each control does, for the plate under the robot while it moves.
constexpr const char* meaning[] = {
    "Where the voice comes from", "Where the tone comes from", "From a giant to a tiny voice", "Packs or stretches the voice",
    "Smooth or crisp words", "Your voice or the robot", "How fast words start", "How long words ring", "Holds the sound",
    "Level of S and T sounds", "Where S and T sounds begin", "The raw tone", "The note it sings", "Fine tuning",
    "A dark or bright tone", "A ringing edge on the tone", "Slides between notes", "How strong the synth is",
    "Adds warmth and dirt", "+ for more lows, - for highs", "How loud the robot is", "Perfect or loosely tuned", "Tone, whisper or both",
    "More tone or more whisper", "One more note", "One more note", "One more note", "One more note",
    "Shuts out quiet noise", "", "", "Spreads it left and right", "Time between echoes", "How long echoes ring", "", "",
    "Clearer, livelier words", "", "", "What one pad plays"};
static_assert(sizeof meaning / sizeof *meaning == kParamCount);
} // namespace

const RemotePage& VocoderScreen::bank() const
{
    if (activeBank_ >= 0)
        return bankOf[activeBank_ - FirstBank];
    double values[kParamCount];
    for (uint32_t i = 0; i < kParamCount; ++i)
        values[i] = v_.value(i);
    return bankFor(section_, engineOf(values), v_.liveInput());
}

void VocoderScreen::reconcile()
{
    double values[kParamCount];
    for (uint32_t i = 0; i < kParamCount; ++i)
        values[i] = v_.value(i);
    const Engine engine = engineOf(values);
    if (engine == Droid || engine == Lex)
        slot_ = 0;
    int id = 0;
    const RemotePage& next = bankFor(section_, engine, v_.liveInput(), &id);
    if (id != activeBank_)
    {
        activeBank_ = id;
        v_.setScreenBank(&next, id);
    }
}

void VocoderScreen::setVoice(int voice)
{
    struct Setting
    {
        int mode, style;
        clap_id model;
    };
    constexpr Setting settings[] = {{Intergalactic, 0, 0}, {Clockwork, 0, 0}, {Classic, 0, 0},
                                    {Crystalline, 0, kFutureVoice}, {Crystalline, 1, kFutureVoice},
                                    {Droid, 0, kRoboStyle}, {Droid, 0, kDelayVoice}, {Droid, 1, kDelayVoice},
                                    {Daft, 0, 0}};
    const Setting& s = settings[voice];
    const auto set = [&](clap_id id, double value) {
        const uint32_t i = paramIndex(VocoderParam(id));
        if (v_.value(i) != value)
            v_.editFromScreen(i, value, PluginBase::Gesture::Single);
    };
    set(kMode, s.mode);
    if (s.mode == Droid)
        set(kRoboStyle, s.model == kDelayVoice);
    if (s.model && s.model != kRoboStyle)
        set(s.model, s.style);
}

int VocoderScreen::chordShape(const double* values) const
{
    const double root = values[paramIndex(kNote)];
    for (int shape = 0; shape < 4; ++shape)
    {
        bool same = true;
        for (int i = 0; i < 4; ++i)
            same = same && values[paramIndex(notes[i + 1])] == harmony(shape, i, root);
        if (same)
            return shape;
    }
    return -1;
}

void VocoderScreen::setChord(int shape, double root, PluginBase::Gesture gesture)
{
    using G = PluginBase::Gesture;
    for (int i = 0; i < 4; ++i)
    {
        const uint32_t p = paramIndex(notes[i + 1]);
        const double next = harmony(shape, i, root);
        // A drag brackets only the notes it moves. A button writes only what differs.
        if (gesture == G::Single ? v_.value(p) != next : next > 0)
            v_.editFromScreen(p, next, gesture);
    }
}

void VocoderScreen::setRoot(double root, PluginBase::Gesture gesture)
{
    using G = PluginBase::Gesture;
    if (gesture == G::Begin || gesture == G::Single)
    {
        double values[kParamCount];
        for (uint32_t i = 0; i < kParamCount; ++i)
            values[i] = v_.value(i);
        dragShape_ = int8_t(engineOf(values) == Droid ? 0 : chordShape(values));
    }
    v_.editFromScreen(paramIndex(kNote), root, gesture);
    if (dragShape_ > 0)
        setChord(dragShape_, root, gesture);
}

void VocoderScreen::showKey(int key)
{
    if (key >= 13 && (key < base_ || key > base_ + 24))
        base_ = int8_t(std::clamp(key / 12 * 12, 24, 72));
}

void VocoderScreen::open(int width, int height)
{
    endDrag();
    width_ = width;
    height_ = height;
    valid_ = false;
    lineup_ = false;
    pick_ = 0;
    silence_ = kSilentFrames;
    movingFor_ = 0;
    panel_.assign(width == kPanelW && height == kPanelH ? 0 : kPanelW * kPanelH, 0);
    showKey(int(v_.value(paramIndex(kNote))));
    v_.screenOpened();
    reconcile();
}

void VocoderScreen::close()
{
    endDrag();
    width_ = height_ = 0;
    activeBank_ = -1;
    std::vector<uint32_t>().swap(panel_);
    skin_ = {};
    v_.setScreenBank(nullptr);
    v_.screenClosed();
}

void VocoderScreen::endDrag()
{
    using G = PluginBase::Gesture;
    const auto end = [&](clap_id id) {
        const uint32_t i = paramIndex(VocoderParam(id));
        v_.editFromScreen(i, v_.value(i), G::End);
    };
    if (drag_ == Throw)
    {
        // Back to where it was, unless a knob, a preset or the host has moved it since.
        const uint32_t i = paramIndex(VocoderParam(xParam_));
        const ParamInfo& p = v_.param(i);
        const double now = v_.value(i);
        v_.editFromScreen(i, std::fabs(now - thrownTo_) < .01 * (p.max - p.min) ? startValue_ : now, G::End);
    }
    else if (drag_ != Idle && drag_ != Button)
    {
        if (xParam_)
            end(xParam_);
        if (yParam_)
            end(yParam_);
        for (int i = 0; drag_ == Piano && xParam_ == kNote && dragShape_ > 0 && i < 4; ++i)
            if (chordShapes[dragShape_][i])
                end(notes[i + 1]);
    }
    drag_ = Idle;
    xParam_ = yParam_ = 0;
    thrown_ = 0;
}

// ---- Drawing ------------------------------------------------------------------------------------------------------

namespace
{
void drawNotice(Canvas& c, const ui::Skin& s, Rect area, const Notice& n)
{
    const int top = area.y + (n.fix ? 20 : 56);
    ui::title(c, {area.x + 6, top, area.w - 12, 22}, n.title, 17, s.light);
    ui::label(c, {area.x + 6, top + 28, area.w - 12, 16}, n.text, 12, s.quiet);
    if (n.fix)
        ui::button(c, noticeKey(area), s, n.fix, true);
}

void caption(Canvas& c, const ui::Skin& s, int x, int y, int w, const char* text, int align = -1)
{
    ui::label(c, {x, y, w, 11}, text, 10, s.quiet, align);
}

// The two directions a grip moves in, as arrows with what they do.
void directions(Canvas& c, const ui::Skin& s, int x, int y, const char* across, const char* up)
{
    ui::arrow(c, x + 4, y + 5, 5, false, s.accent);
    ui::arrow(c, x + 13, y + 5, 5, true, s.accent);
    c.text(x + 21, y, across, 10, s.quiet);
    if (!up)
        return;
    const int next = x + 21 + Canvas::textWidth(across, 10) + 18;
    for (int i = 0; i < 5; ++i)
    {
        c.fill({next - i, y - 1 + i, 2 * i + 1, 1}, s.accent);
        c.fill({next - i, y + 11 - i, 2 * i + 1, 1}, s.accent);
    }
    c.text(next + 11, y, up, 10, s.quiet);
}

void drawBank(Canvas& c, const ui::Skin& s, const double* v, const uint8_t* level)
{
    const Bands bands(v);
    const int foot = kBank.y + kBank.h;
    if (bands.recent)
    {
        for (int i = 0; i < bands.count; ++i)
        {
            const int h = 5 + (kBank.h - 12) * level[i] / kBandSteps, x = int(bands.first + bands.pitch * i) - 11;
            const Rect bar{x, kBank.y + (kBank.h - h) / 2, 23, h};
            c.plate(bar, 5, ui::mix(s.light, s.accent, 110), ui::mix(s.accent, ui::black, level[i] ? 70 : 150));
        }
        return;
    }
    for (const auto& mark : {std::pair<float, const char*>{100, "100"}, {300, "300"}, {1000, "1k"}, {3000, "3k"}, {10000, "10k"}})
    {
        const int x = int(kBank.x + kOctave * (1 + std::log2(mark.first / 159)));
        c.fill({x, kBank.y, 1, kBank.h}, ui::mix(ui::black, s.accent, 34));
        ui::label(c, {x - 14, foot + 2, 28, 9}, mark.second, 9, s.quiet);
    }
    const Rect a = kBank.intersect(c.clip());
    float rows[kBank.w + 1];
    for (int x = a.x; x < std::min(a.x + a.w + 1, kBank.x + kBank.w + 1); ++x)
        rows[x - kBank.x] = foot - 3 - 128 * bands.height(x + .5f);
    const ui::Ink low = ui::mix(ui::black, s.accent, 60), high = ui::mix(s.accent, ui::black, 30);
    for (int x = a.x; x < a.x + a.w; ++x)
    {
        // The hump of each filter, filled as far as its band sounds.
        const int top = int(rows[x - kBank.x]), lit = level[bands.nearest(x + .5f)];
        const int fill = foot - (foot - top) * lit / kBandSteps, fade = 0x10000 / std::max(1, foot - fill);
        for (int y = std::max(top, a.y); y < std::min(fill, a.y + a.h); ++y)
            c.row(y)[x] = low;
        for (int y = std::max(fill, a.y); y < std::min(foot, a.y + a.h); ++y)
            c.row(y)[x] = ui::mix(s.light, high, (y - fill) * fade >> 8);
    }
    c.graph(kBank, rows, s.accent, ui::black, 0, 2.2f);
}

void drawWave(Canvas& c, Rect r, int wave, ui::Ink ink)
{
    const float l = r.x, m = r.x + r.w * .5f, e = r.x + r.w, t = r.y, b = r.y + r.h, w = 3;
    if (wave == 0)
    {
        c.stroke(l, b, m, t, ink, w), c.stroke(m, t, m, b, ink, w);
        c.stroke(m, b, e, t, ink, w), c.stroke(e, t, e, b, ink, w);
    }
    else if (wave == 1)
    {
        c.stroke(l, b, l, t, ink, w), c.stroke(l, t, m, t, ink, w);
        c.stroke(m, t, m, b, ink, w), c.stroke(m, b, e, b, ink, w), c.stroke(e, b, e, t, ink, w);
    }
    else
    {
        const float q = r.w * .25f;
        c.stroke(l, b, l + q, t, ink, w), c.stroke(l + q, t, m + q, b, ink, w), c.stroke(m + q, b, e, t, ink, w);
    }
}
} // namespace

VocoderScreen::Point VocoderScreen::gripOf(Drag drag, const double* values) const
{
    const auto at = [&](VocoderParam id) {
        const ParamInfo& p = v_.param(paramIndex(id));
        return float((values[paramIndex(id)] - p.min) / (p.max - p.min));
    };
    const float back = float(values[paramIndex(kReturn)]);
    if (drag == LeftField || drag == RightField)
    {
        const Rect r = ui::inset(fieldAt(drag == RightField), ui::kFieldEdge, ui::kFieldEdge);
        const Axes axis = fieldAxes(drag == RightField, values, v_.liveInput());
        return {r.x + r.w * at(axis.x), r.y + r.h * (1 - at(axis.y))};
    }
    switch (drag)
    {
    case Echo: return {kEchoes.x + 8 + kEchoPerMs * float(values[paramIndex(kDelay)]), kEchoFoot - kEchoTall * back * back};
    case Formants: return {kBankLeft + kBankSpan * at(kShift), kBankTop + kBankFall * (exists(kSharp, values) ? 1 - at(kSharp) : .5f)};
    case AttackGrip: return {attackX(at(kAttack)), kWordsTop};
    case ReleaseGrip: return {releaseX(at(kRelease)), kWordsFoot - 8};
    case Consonants: return {noiseX(at(kSibFreq)), noiseY(at(kSibilance))};
    case Filter: return {kFilterLeft + kFilterSpan * at(kCutoff), filterRow(20 * std::log10(filterQ(at(kResonance))))};
    default: return {-1000, -1000};
    }
}

void VocoderScreen::drawStage(Canvas& c, const View& now) const
{
    const ui::Skin& s = skin_;
    const auto value = [&](VocoderParam p) { return now.v[paramIndex(p)]; };
    const auto reason = [&](VocoderParam p) { return inactiveReason(p, now.v, now.live); };
    const auto grip = [&](Drag which, bool live = true) {
        const Point at = gripOf(which, now.v);
        ui::grip(c, int(at.x), int(at.y), s, live);
    };
    const Engine engine = engineOf(now.v);
    const Notice notice = noticeOf(now.section, 0, now.v, now.live);
    if (notice.title && !halves(now.section, now.v, now.live))
        return drawNotice(c, s, kGlass, notice);

    const Section picture = now.section;
    if (picture == Play && engine == Lex)
    {
        directions(c, s, kGlass.x + 4, 57, "TIME BETWEEN ECHOES", "HOW LONG THEY RING");
        c.fill({kEchoes.x, int(kEchoFoot), kEchoes.w, 2}, ui::mix(ui::black, s.accent, 90));
        const float step = float(value(kDelay)) * kEchoPerMs;
        double tall = 1;
        int i = 0;
        for (float x = kEchoes.x + 8; x < kEchoes.x + kEchoes.w - 6; x += step, tall *= value(kReturn), ++i)
        {
            const int h = std::max(3, int(kEchoTall * tall * tall));
            const Rect bar{int(x) - 5, int(kEchoFoot) - h, 11, h};
            c.plate(bar, 4, i ? ui::mix(s.accent, ui::black, 20) : s.light, i ? s.deep : ui::mix(s.accent, ui::black, 90));
        }
        ui::label(c, {kEchoes.x - 3, 71, 24, 9}, "YOU", 9, s.light);
        return grip(Echo);
    }
    if (picture == Play && now.live)
    {
        for (int side = 0; side < 2; ++side)
        {
            const Rect r = fieldAt(side);
            const Axes axis = fieldAxes(side, now.v, now.live);
            const auto at = [&](VocoderParam id) {
                const ParamInfo& p = v_.param(paramIndex(id));
                return float((value(id) - p.min) / (p.max - p.min));
            };
            const auto from = [](VocoderParam id) { return id == kFine || id == kTone ? .5f : 0; };
            const bool liveX = !reason(axis.x), liveY = !reason(axis.y);
            ui::field(c, r, s, {at(axis.x), at(axis.y), from(axis.x), from(axis.y), liveX, liveY});
            directions(c, s, r.x + 4, 57, directionOf(axis.x, false), directionOf(axis.y, true));
            // The light of the grip stays under the glass of its own pad.
            const Rect whole = c.clip();
            c.setClip(whole.intersect(ui::inset(r, 2, 2)));
            grip(side ? RightField : LeftField, liveX || liveY);
            c.setClip(whole);
        }
        for (int i = 0; i < kThrows; ++i)
        {
            const Throwing t = throwOf(i, now.v);
            ui::button(c, throwKey(i), s, t.name, now.thrown == i + 1, !reason(t.id));
        }
        return;
    }
    if (picture == Chord && now.live)
    {
        caption(c, s, kGlass.x + 4, 57, 200, "ONE PAD PLAYS");
        if (now.held)
        {
            // The notes of the pad that was played last, as spreadKeys() has them.
            char text[32], *end = text;
            const auto add = [&](int note) {
                units::noteName(note > 96 ? note - 12 : note, end, size_t(text + sizeof text - end));
                end += std::strlen(end);
                std::snprintf(end, size_t(text + sizeof text - end), " ");
                end += std::strlen(end);
            };
            add(now.held);
            for (int above : kPadChords[int(value(kPadChord))])
                if (above && now.held + above != 108)
                    add(now.held + above);
            end[-1] = 0;
            ui::label(c, {kSounding.x, 57, kSounding.w - 4, 11}, text, 11, s.light, 1);
        }
        for (int i = 0; i < kPadChordCount; ++i)
        {
            const Rect r = chordPad(i);
            const bool on = int(value(kPadChord)) == i;
            char name[16];
            v_.param(paramIndex(kPadChord)).toText(i, name, sizeof name);
            capitals(name);
            ui::button(c, r, s, "", on);
            ui::label(c, {r.x + 5, r.y + 9, r.w - 10, 13}, name, 13, on ? ui::black : s.text);
            ui::chord(c, r.x + (r.w - ui::kChordWidth) / 2, r.y + 30, s, kPadChords[i]);
        }
        return;
    }
    if (picture == Play || picture == Chord)
    {
        const bool mono = engine == Droid;
        for (int side = 0; side < 2; ++side)
            ui::button(c, octave(side), s, side ? "OCT +" : "OCT -", false);
        if (mono)
            ui::title(c, kBetween, "DROID SINGS ONE NOTE", 13, s.quiet);
        else if (picture == Play)
        {
            const int shape = chordShape(now.v);
            for (int i = 0; i < 4; ++i)
                ui::button(c, chordKey(i), s, chordName[i], shape == i);
        }
        else
            for (int i = 0; i < 5; ++i)
            {
                char text[16], note[8] = "OFF";
                if (value(notes[i]) >= 13)
                    units::noteName(int(value(notes[i])), note, sizeof note);
                std::snprintf(text, sizeof text, "%d: %s", i + 1, note);
                ui::button(c, slotKey(i), s, text, now.slot == i);
            }
        ui::Keyboard k{};
        std::fill_n(k.slotOf, ui::kKeys, int8_t(-1));
        k.selected = picture == Chord ? now.slot : 0;
        for (int i = mono ? 0 : 4; i >= 0; --i)
        {
            const int at = int(value(notes[i])) - now.base;
            if (value(notes[i]) >= 13 && at >= 0 && at < ui::kKeys && (k.slotOf[at] < 0 || i == k.selected || k.slotOf[at] != k.selected))
                k.slotOf[at] = int8_t(i);
        }
        k.held = now.held ? now.held - now.base : -1;
        k.base = now.base;
        k.top = k.selected ? kTopHarmony : kTopRoot;
        k.numbered = picture == Chord;
        return ui::piano(c, kBed, s, k);
    }
    if (picture == Voice)
    {
        directions(c, s, kGlass.x + 4, 57, "GIANT TO TINY", exists(kSharp, now.v) ? "SMOOTH TO CRISP" : nullptr);
        drawBank(c, s, now.v, now.band);
        c.fill({int(gripOf(Formants, now.v).x), kBank.y, 1, kBank.h}, ui::mix(ui::black, s.light, 120));
        return grip(Formants);
    }
    if (picture == Speech)
    {
        c.fill({488, 60, 2, 160}, ui::mix(ui::black, s.accent, 60));
        if (notice.title)
            drawNotice(c, s, kWords, notice);
        else
        {
            directions(c, s, kWords.x + 4, 57, "FADE IN", nullptr);
            directions(c, s, kWords.x + 150, 57, "FADE OUT", nullptr);
            const float peak = attackX(value(kAttack)), hold = kWords.x + 140, end = releaseX(value(kRelease));
            float rows[kWords.w + 1];
            for (int i = 0; i <= kWords.w; ++i)
            {
                const float x = kWords.x + i;
                float h = 0;
                if (x >= kWords.x + 8 && x < peak)
                    h = 1 - std::pow((peak - x) / (peak - kWords.x - 8), 2.f);
                else if (x >= peak && x < hold)
                    h = 1;
                else if (x >= hold && x < end)
                    h = std::pow((end - x) / (end - hold), 2.f);
                rows[i] = kWordsFoot - h * (kWordsFoot - kWordsTop);
            }
            c.graph({kWords.x, int(kWordsTop) - 3, kWords.w, int(kWordsFoot - kWordsTop) + 6}, rows, s.accent, s.accent, 110, 2.8f);
            grip(AttackGrip);
            grip(ReleaseGrip, !reason(kRelease));
        }
        if (const Notice other = noticeOf(Speech, 1, now.v, now.live); other.title)
            return drawNotice(c, s, kNoise, other);
        constexpr const char* choices[] = {"BUZZ", "BOTH", "HISS"};
        for (int i = 0; i < 3; ++i)
            ui::button(c, noiseKey(i), s, choices[i], int(value(kHissMode)) == i, !reason(kHissMode));
        const bool on = !reason(kSibilance);
        const float knee = noiseX(value(kSibFreq)), top = noiseY(value(kSibilance)), foot = noiseY(0) + 6;
        float rows[kNoisePlot.w + 1];
        for (int i = 0; i <= kNoisePlot.w; ++i)
            rows[i] = foot - (foot - top) / (1 + std::exp((knee - 16 - kNoisePlot.x - i) / 5));
        c.graph(kNoisePlot, rows, on ? s.accent : s.off, on ? s.accent : s.off, on ? 110 : 40, 2.8f);
        ui::label(c, {kNoisePlot.x + 4, kNoisePlot.y + 4, 120, 10}, "S AND T SOUNDS", 10, on ? s.quiet : s.off, -1);
        return grip(Consonants, on);
    }
    if (picture == Synth)
    {
        caption(c, s, kWaves.x + 4, 57, 200, "THE ROBOT'S TONE");
        constexpr const char* names[] = {"SAW", "SQUARE", "TRIANGLE"};
        for (int i = 0; i < 3; ++i)
        {
            const Rect r = waveKey(i);
            const bool on = int(value(kWave)) == i;
            ui::button(c, r, s, "", on);
            drawWave(c, {r.x + 14, r.y + 34, r.w - 29, 50}, i, on ? ui::black : s.accent);
            ui::label(c, {r.x + 5, r.y + r.h - 34, r.w - 10, 12}, names[i], 12, on ? ui::black : s.text);
        }
        directions(c, s, kFilterPlot.x + 4, 57, "DARK TO BRIGHT", "RINGING EDGE");
        const float cut = kFilterLeft + kFilterSpan * float(value(kCutoff)), q = filterQ(value(kResonance));
        const float octave = kFilterSpan / std::log2(150.f);
        float rows[kFilterPlot.w + 1];
        for (int i = 0; i <= kFilterPlot.w; ++i)
        {
            const float r = std::exp2((kFilterPlot.x + i - cut) / octave), one = 1 - r * r;
            const float db = -10 * std::log10(one * one + r * r / (q * q));
            rows[i] = std::min(filterRow(db), float(kFilterPlot.y + kFilterPlot.h + 4));
        }
        c.graph(kFilterPlot, rows, s.accent, s.accent, 120, 2.8f);
        return grip(Filter);
    }

    // IN/OUT. The last source is another track, or the Aux input of a host that offers no tracks. No host is known to
    // feed that one, so it stays gray until chosen, and one button holds its three channels.
    if (now.pick)
        return drawTracks(c, now);
    const int mod = int(value(kModSrc)), carrier = int(value(kCarSrc));
    const int from[] = {mod >= 3 ? int(value(kVoiceTrack)) : -1, carrier >= 4 && exists(kCarSrc, now.v) ? int(value(kToneTrack)) : -1};
    constexpr const char* aux[] = {"AUX", "AUX L", "AUX R"};
    for (int line = 0; line < 2; ++line)
    {
        const VocoderParam id = line ? kCarSrc : kModSrc;
        const char* off = reason(id);
        const Rect r = routeRow(line);
        const int source = line ? carrier - 1 : mod; // 0..2 the inputs, 3..5 a track or aux, -1 the synth
        ui::title(c, {r.x + 4, r.y + (off ? 9 : 0), 96, off ? 18 : r.h}, line ? "TONE" : "VOICE", 13, off ? s.off : s.text, -1);
        if (off)
            ui::label(c, {r.x + 4, r.y + 29, 96, 11}, off, 10, s.off, -1);
        const auto choice = [&](int i, const char* name, bool on, bool usable) { ui::button(c, routeKey(line, i), s, name, on, usable && !off); };
        if (line)
            choice(0, "SYNTH", source < 0, true);
        else
            ui::label(c, routeKey(0, 0), "COMES FROM", 10, off ? s.off : s.quiet);
        choice(1, "IN L+R", source == 0, true);
        choice(2, "IN L", source == 1, true);
        choice(3, "IN R", source == 2, true);
        char track[12] = "TRACK";
        if (source >= 3 && value(line ? kToneTrack : kVoiceTrack) > 0)
            std::snprintf(track, sizeof track, "TRACK %d", int(value(line ? kToneTrack : kVoiceTrack)));
        choice(4, now.tracks ? track : aux[std::max(0, source - 3)], source >= 3, now.tracks || source >= 3);
    }
    const bool bank = exists(kCarSrc, now.v), split = bank && ((mod == 1 && carrier == 3) || (mod == 2 && carrier == 2));
    ui::title(c, {217 + 4, kSplit.y, 96, kSplit.h}, "STEREO", 13, bank ? s.text : s.off, -1);
    ui::button(c, kSplit, s, "SPLIT L / R", split, bank);
    ui::button(c, kSwap, s, "SWAP", false, split);

    // What to do next. Something that keeps the robot silent comes first.
    char first[40], second[40];
    bool alarm = true;
    const auto say = [&](const char* one, const char* two) {
        std::snprintf(first, sizeof first, "%s", one);
        std::snprintf(second, sizeof second, "%s", two);
    };
    const auto own = [&](int i) { return now.tracks && from[i] > 0 && from[i] == now.own; };
    if (!now.tracks && (from[0] >= 0 || from[1] >= 0))
        say("Nothing is plugged", "into AUX here");
    else if (from[0] == 0 || from[1] == 0)
        say("Press TRACK to choose", from[0] ? "where the tone is" : "where the voice is");
    else if (own(0) || own(1))
        say("Zilla is on that track.", "Choose another one");
    else if (alarm = false; from[0] > 0 || from[1] > 0)
    {
        say("", "to hear only the robot");
        if (from[0] > 0 && from[1] > 0 && from[0] != from[1])
            std::snprintf(first, sizeof first, "Fade out tracks %d and %d", from[0], from[1]);
        else
            std::snprintf(first, sizeof first, "Fade out track %d", std::max(from[0], from[1]));
    }
    else if (split)
        say(mod == 1 ? "Pan the voice left" : "Pan the voice right", mod == 1 ? "and the tone right" : "and the tone left");
    else if (now.live)
        say("Play the pads", "to open the voice");
    else if (!bank)
        say("This robot needs", "only your voice");
    else if (carrier)
        say("An input is the tone:", "feed it a synth or pad");
    else
        say("The synth speaks", "with your voice");
    ui::label(c, {kAdvice.x, kAdvice.y + 9, kAdvice.w, 15}, first, 13, alarm ? s.light : s.quiet);
    ui::label(c, {kAdvice.x, kAdvice.y + 27, kAdvice.w, 15}, second, 13, alarm ? s.light : s.quiet);
}

void VocoderScreen::drawTracks(Canvas& c, const View& now) const
{
    const auto& s = skin_;
    const bool tone = now.pick == 2;
    const int source = int(now.v[(tone ? kCarSrc : kModSrc) - 1]) - tone, chosen = int(now.v[(tone ? kToneTrack : kVoiceTrack) - 1]);
    const int other = now.v[(tone ? kModSrc : kCarSrc) - 1] >= (tone ? 3 : 4) ? int(now.v[(tone ? kVoiceTrack : kToneTrack) - 1]) : 0;
    ui::title(c, {221, 56, 400, 18}, tone ? "TONE COMES FROM TRACK" : "VOICE COMES FROM TRACK", 13, s.text, -1);
    for (int i = 0; i < now.tracks; ++i)
    {
        // Zilla cannot listen to itself. A track that feeds the other half says so.
        const bool own = i + 1 == now.own, on = source >= 3 && chosen == i + 1;
        const char* note = own ? "ZILLA" : other == i + 1 ? tone ? "VOICE" : "TONE" : nullptr;
        const Rect r = trackKey(i);
        char number[4];
        std::snprintf(number, sizeof number, "%d", i + 1);
        ui::button(c, r, s, note ? "" : number, on, !own);
        if (!note)
            continue;
        const ui::Ink ink = on ? ui::black : own ? s.off : s.text;
        ui::label(c, {r.x, r.y + 7, r.w, 16}, number, 16, ink);
        ui::label(c, {r.x, r.y + 27, r.w, 10}, note, 10, ink);
    }
    constexpr const char* side[] = {"BOTH", "LEFT", "RIGHT"};
    for (int i = 0; i < 3; ++i)
        ui::button(c, sideKey(i), s, side[i], source == 3 + i, source >= 3);
    ui::button(c, kPicked, s, "DONE", false);
}

void VocoderScreen::drawLineup(Canvas& c, const View& now) const
{
    c.fill(kPanel, ui::black);
    const int chosen = voiceOf(now.v);
    for (int i = 0; i < ui::VoiceCount; ++i)
    {
        const Rect r = card(i);
        if (r.intersect(c.clip()).empty())
            continue;
        const auto& robot = ui::robots[i];
        const bool on = i == chosen;
        const ui::Ink edge = on ? robot.accent : ui::mix(ui::black, robot.accent, 76);
        c.plate(r, 9, edge, on ? edge : ui::mix(edge, ui::black, 80));
        c.plate(ui::inset(r, 2, 2), 7, ui::black, ui::mix(ui::black, robot.accent, 24));
        c.image(r.x + 2, r.y + 2, art::card(i), art::kCardWidth, art::kCardHeight, 7);
        // The chosen one looks at you. A card shows the same face at 81 % of the window's size.
        ui::eyes(c, i, {.5f, .5f, false, on}, {r.x + 2 + 74 - 103 * .807f, r.y + 2 - 13.3f, .807f});
        if (on)
            c.plate({r.x + 2, r.y + 98, r.w - 4, r.h - 100}, 7, ui::mix(robot.accent, ui::white, 40), ui::mix(robot.accent, ui::black, 40));
        ui::title(c, {r.x + 6, r.y + 102, r.w - 12, 14}, robot.name, 13, on ? ui::black : ui::mix(robot.metal, ui::white, 100));
        ui::label(c, {r.x + 6, r.y + 120, r.w - 12, 13}, robot.character, 11, on ? ui::black : ui::mix(ui::black, robot.metal, 190));
    }
    const Rect r = card(ui::VoiceCount);
    ui::label(c, {r.x, r.y + 14, r.w, 14}, "Tap a robot", 13, skin_.text);
    ui::label(c, {r.x, r.y + 33, r.w, 14}, "to hear it", 13, skin_.text);
    ui::button(c, {r.x + 6, r.y + 66, r.w - 12, 64}, skin_, "", true);
    ui::title(c, {r.x + 6, r.y + 66, r.w - 12, 64}, "DONE", 18, ui::black);
}

namespace
{
bool usable(VocoderScreen::Section s, const double* values, bool live)
{
    const RemotePage& page = bankFor(s, engineOf(values), live);
    for (int i = 0; i < 6; ++i)
        if (!inactiveReason(VocoderParam(page.params[i]), values, live))
            return true;
    return false;
}
} // namespace

// What the robot says when its mouth has nothing to show.
const char* VocoderScreen::words(const View& now)
{
    if (now.v[paramIndex(kMix)] <= 0)
        return "MIX IS 0";
    if (!now.quiet)
        return nullptr;
    return now.live && !now.held && exists(kNote, now.v) ? "PLAY PADS" : "NO VOICE";
}

void VocoderScreen::draw(Canvas& c, const View& now) const
{
    const ui::Skin& s = skin_;
    const auto within = [&](Rect r) { return !r.intersect(c.clip()).empty(); };
    if (now.lineup)
        return drawLineup(c, now);
    // The picture of the robot covers all but the round corners of its window.
    const Rect face = ui::inset(ui::kWindow, 3, 3).intersect(c.clip());
    if (face.w < c.clip().w || face.h < c.clip().h)
        ui::console(c, s);
    const auto value = [&](clap_id p) { return now.v[paramIndex(VocoderParam(p))]; };
    const auto position = [&](VocoderParam p) {
        const auto& info = v_.param(paramIndex(p));
        return (value(p) - info.min) / (info.max - info.min);
    };
    const auto look = [&](clap_id id) {
        const ParamInfo& p = v_.param(paramIndex(VocoderParam(id)));
        ui::DialLook l{p.name, "", "", inactiveReason(VocoderParam(id), now.v, now.live), position(VocoderParam(id)),
                       p.min < 0 && p.min == -p.max ? .5 : id == kTone ? .5 : 0, choicesOf(p)};
        // The number goes on the cap of the dial and its unit below it.
        char text[32];
        if (id == kNote || (id >= kNote2 && id <= kNote5 && value(id) >= 13))
            units::noteName(int(value(id)), text, sizeof text);
        else
            p.toText(value(id), text, sizeof text);
        if (id == kHissMode)
            std::snprintf(text, sizeof text, "%s", value(id) == 1 ? "BOTH" : value(id) ? "HISS" : "BUZZ");
        else if (id == kWave)
            std::snprintf(text, sizeof text, "%s", value(id) == 1 ? "SQR" : value(id) ? "TRI" : "SAW");
        else if (id == kPadChord)
        {
            constexpr const char* brief[] = {"SOLO", "OCT", "5TH", "SUS4", "MIN", "MAJ", "MIN7", "MAJ7"};
            static_assert(sizeof brief / sizeof *brief == kPadChordCount);
            std::snprintf(text, sizeof text, "%s", brief[int(value(id))]);
        }
        else if (id == kBalance && value(id) > -.005 && value(id) < .005)
            std::snprintf(text, sizeof text, "EVEN");
        char* gap = std::strchr(text, ' ');
        if (gap)
            *gap = 0;
        std::snprintf(l.number, sizeof l.number, "%s", text);
        std::snprintf(l.unit, sizeof l.unit, "%s", gap ? gap + 1 : "");
        if (id == kPadChord)
            l.name = "Chord";
        capitals(l.number);
        if (id == kBalance)
            capitals(l.unit);
        return l;
    };

    if (within(ui::kWindow))
    {
        ui::robot(c, s);
        ui::title(c, {18, 17, 70, 13}, "ZILLA", 12, s.accent, -1);
        ui::label(c, {118, 18, 70, 10}, "XY", 12, s.quiet, 1);
        ui::eyes(c, s.voice, {now.gaze[0] / float(kGazeSteps), now.gaze[1] / float(kGazeSteps), value(kHold) >= .5, now.awake});
        ui::mouth(c, s, now.mouth, words(now));
    }
    if (within(ui::kPlate))
    {
        const Rect plate = ui::kPlate;
        c.plate(plate, 9, ui::mix(s.deep, s.accent, now.moving[0] || now.thrown ? 200 : 60), s.deep);
        c.plate(ui::inset(plate, 2, 2), 7, 0xff17191b, 0xff0b0c0e);
        if (now.thrown)
        {
            const Throwing t = throwOf(now.thrown - 1, now.v);
            ui::label(c, {plate.x + 6, plate.y + 5, plate.w - 12, 15}, t.name, 13, s.light);
            ui::label(c, {plate.x + 6, plate.y + 22, plate.w - 12, 11}, t.text, 11, s.quiet);
        }
        else if (now.moving[0] && !now.moving[1])
        {
            const auto l = look(now.moving[0]);
            char text[48];
            std::snprintf(text, sizeof text, "%s  %s %s", l.name, l.number, l.unit);
            capitals(text);
            ui::label(c, {plate.x + 6, plate.y + 5, plate.w - 12, 15}, text, 13, l.reason ? s.off : s.light);
            ui::label(c, {plate.x + 6, plate.y + 22, plate.w - 12, 11}, meaning[now.moving[0] - 1], 11, s.quiet);
        }
        else if (now.moving[0])
            for (int i = 0; i < 2; ++i)
            {
                const auto l = look(now.moving[i]);
                char name[24], text[32];
                std::snprintf(name, sizeof name, "%s", l.name);
                capitals(name);
                std::snprintf(text, sizeof text, "%s %s", l.number, l.unit);
                const Rect half{plate.x + 8 + i * 82, plate.y, 80, plate.h};
                ui::label(c, {half.x, half.y + 6, half.w, 9}, name, 9, l.reason ? s.off : s.quiet);
                ui::label(c, {half.x, half.y + 18, half.w, 15}, text, 14, l.reason ? s.off : s.light);
            }
        else
        {
            ui::arrow(c, kPlateBack.x + 18, plate.y + plate.h / 2, 11, false, s.accent);
            ui::arrow(c, kPlateNext.x + 23, plate.y + plate.h / 2, 11, true, s.accent);
            const Rect name{plate.x + 28, plate.y, plate.w - 56, plate.h};
            ui::title(c, {name.x, name.y + 6, name.w, 14}, ui::robots[s.voice].name, 13, s.text);
            ui::label(c, {name.x, name.y + 24, name.w, 9}, "SEE ALL 9", 9, s.accent);
        }
    }
    for (int i = 0; i < SectionCount; ++i)
        if (within(tabKey(i)))
            ui::key(c, tabKey(i), s, sectionName[i], i == now.section ? ui::Lamp::On : ui::Lamp::Off, usable(Section(i), now.v, now.live));
    if (within(kHoldKey))
        ui::key(c, kHoldKey, s, "HOLD", value(kHold) >= .5 ? ui::Lamp::Hot : ui::Lamp::Off, true);
    if (within(kStage))
    {
        const Rect whole = c.clip();
        c.setClip(whole.intersect(ui::inset(kStage, 4, 4))); // light stays behind the glass
        drawStage(c, now);
        c.setClip(whole);
    }
    const RemotePage& page = bankFor(now.section, engineOf(now.v), now.live);
    for (int i = 0; i < 6; ++i)
        if (within(dialColumn(i)))
        {
            auto l = look(page.params[i]);
            char name[20];
            std::snprintf(name, sizeof name, "%s", l.name);
            capitals(name);
            l.name = name;
            ui::dial(c, dialColumn(i), kKnobs[i], s, l);
        }
}

uint32_t VocoderScreen::paint(Canvas& host, bool full, sixteen_screen_rect_t* dirty, uint32_t maxDirty)
{
    v_.screenRendered();
    if (!dirty || maxDirty == 0)
    {
        if (full)
            valid_ = false;
        return 0;
    }
    if (host.width() != width_ || host.height() != height_)
        open(host.width(), host.height());
    reconcile();
    View now{};
    for (uint32_t i = 0; i < kParamCount; ++i)
        now.v[i] = v_.value(i);
    int loudest = 0;
    for (uint32_t i = 0; i < Vocoder::kBands; ++i)
    {
        const int level = v_.bandLevel(i);
        loudest = std::max(loudest, level);
        now.mouth[i] = uint8_t((level * ui::kMouthSteps + 127) / 255);
        now.band[i] = uint8_t((level * kBandSteps + 127) / 255);
    }
    now.awake = loudest > 12;
    // After a second without a voice the robot says what it is waiting for.
    if (loudest > 8)
        silence_ = 0;
    else if (silence_ < kSilentFrames && !full)
    {
        ++silence_;
        v_.screenChanged();
    }
    now.quiet = silence_ >= kSilentFrames;
    now.section = section_;
    now.live = v_.liveInput();
    now.lineup = lineup_;
    const Axes axis = faceAxes(now.v);
    for (int i = 0; i < 2; ++i)
    {
        const VocoderParam id = i ? axis.y : axis.x;
        const ParamInfo& p = v_.param(paramIndex(id));
        now.gaze[i] = uint8_t((now.v[paramIndex(id)] - p.min) / (p.max - p.min) * kGazeSteps + .5);
    }
    now.held = v_.heldNote();
    now.thrown = thrown_;
    // Your own voice would put the whole panel to sleep. It stays as it was while the finger is down.
    if (thrown_ && xParam_ == kMix)
        now.v[paramIndex(kMix)] = startValue_;
    // The plate explains what a finger holds, and for a moment what one of the six encoders just turned.
    if (now.thrown || shown_.thrown)
        movingFor_ = 0;
    else if (drag_ != Idle && drag_ != Button)
    {
        moving_[0] = xParam_;
        moving_[1] = yParam_;
        movingFor_ = kMovingFrames;
    }
    else
    {
        clap_id turned = 0;
        int many = 0;
        for (int i = 0; valid_ && i < 6; ++i)
            if (const clap_id id = bank().params[i]; now.v[id - 1] != shown_.v[id - 1])
                turned = id, ++many;
        if (many == 1 && drag_ != Button)
        {
            moving_[0] = turned;
            moving_[1] = 0;
            movingFor_ = kMovingFrames;
        }
        else if (movingFor_ > 0 && !full)
            --movingFor_;
        if (movingFor_ > 0 && !full)
            v_.screenChanged();
    }
    for (int i = 0; movingFor_ > 0 && i < 2; ++i)
        now.moving[i] = uint8_t(moving_[i]);
    // Follow the pads, but never page the keys under a finger.
    if (now.held != shown_.held && drag_ != Piano)
        showKey(now.held);
    now.slot = slot_;
    now.base = base_;
    now.tracks = uint8_t(v_.tracks());
    now.own = uint8_t(v_.ownTrack());
    if (section_ != InOut || !now.tracks || (pick_ == 2 && !exists(kCarSrc, now.v)))
        pick_ = 0;
    now.pick = pick_;

    const int voice = voiceOf(now.v);
    full = full || !valid_ || now.lineup != shown_.lineup || (!now.lineup && voice != skin_.voice);
    if (skin_.voice != voice)
        skin_.wear(voice);
    if (!now.lineup)
        skin_.forge();
    if (!full && !std::memcmp(&now, &shown_, sizeof now))
        return 0;

    const auto moved = [&](clap_id p) { return now.v[p - 1] != shown_.v[p - 1]; };
    // A reason is a literal, so a changed pointer is a changed state.
    const auto restated = [&](clap_id p) {
        return moved(p) || inactiveReason(VocoderParam(p), now.v, now.live) != inactiveReason(VocoderParam(p), shown_.v, shown_.live);
    };
    const auto any = [&](std::initializer_list<VocoderParam> ids) { return std::any_of(ids.begin(), ids.end(), restated); };

    Rect areas[32];
    int count = 0;
    const auto touch = [&](bool changed, Rect r) {
        if (changed && !r.empty())
            areas[count++] = r;
    };
    if (full)
        touch(true, kPanel);
    else if (now.lineup)
    {
        // DONE wears the colours of the chosen robot.
        const int last = voiceOf(shown_.v);
        for (int i : {last, voice, int(ui::VoiceCount)})
            touch(voice != last, card(i));
    }
    else
    {
        const bool turned = now.section != shown_.section || now.live != shown_.live;
        touch(now.gaze[0] != shown_.gaze[0] || now.gaze[1] != shown_.gaze[1] || moved(kHold) || now.awake != shown_.awake, ui::kEyes);
        if (words(now) != words(shown_))
            touch(true, ui::kMouth);
        else if (!words(now))
        {
            int first = ui::robots[voice].bands, last = -1;
            for (int i = 0; i < ui::robots[voice].bands; ++i)
                if (now.mouth[i] != shown_.mouth[i])
                    first = std::min(first, i), last = i;
            if (last >= 0)
                touch(true, ui::mouthBar(voice, first).unite(ui::mouthBar(voice, last)));
        }
        touch(now.moving[0] != shown_.moving[0] || now.moving[1] != shown_.moving[1] ||
                  (now.moving[0] && restated(now.moving[0])) || (now.moving[1] && restated(now.moving[1])) || now.thrown != shown_.thrown, ui::kPlate);
        for (int i = 0; i < SectionCount; ++i)
            touch((i == now.section) != (i == shown_.section) || usable(Section(i), now.v, now.live) != usable(Section(i), shown_.v, shown_.live), tabKey(i));
        touch(moved(kHold), kHoldKey);

        const Notice left = noticeOf(now.section, 0, now.v, now.live), right = noticeOf(now.section, 1, now.v, now.live);
        const bool restaged = turned || left.title != noticeOf(shown_.section, 0, shown_.v, shown_.live).title ||
                              right.title != noticeOf(shown_.section, 1, shown_.v, shown_.live).title;
        if (restaged)
            touch(true, kStage);
        else if (!left.title || !right.title)
            switch (now.section)
            {
            case Play:
                if (engineOf(now.v) == Lex)
                {
                    touch(any({kDelay, kReturn}), kStage);
                    break;
                }
                if (now.live)
                {
                    for (int side = 0; side < 2; ++side)
                    {
                        const Axes axis = fieldAxes(side, now.v, now.live);
                        touch(axis.x != fieldAxes(side, shown_.v, shown_.live).x, kStage); // the caption too
                        touch(any({axis.x, axis.y}), fieldAt(side));
                    }
                    for (int i = 0; i < kThrows; ++i)
                        touch((now.thrown == i + 1) != (shown_.thrown == i + 1) || any({throwOf(i, now.v).id}), throwKey(i));
                    break;
                }
                [[fallthrough]];
            case Chord: {
                if (now.live)
                {
                    touch(now.held != shown_.held || any({kPadChord}), kSounding);
                    for (int i = 0; i < kPadChordCount; ++i)
                        touch((int(now.v[kPadChord - 1]) == i) != (int(shown_.v[kPadChord - 1]) == i), chordPad(i));
                    break;
                }
                const bool played = any({kNote, kNote2, kNote3, kNote4, kNote5}) || now.slot != shown_.slot;
                touch(played, kKeyRow);
                touch(played || now.base != shown_.base || now.held != shown_.held, ui::inset(kBed, -2, -2));
                break;
            }
            case Voice:
                if (any({kShift, kSpread, kSharp}))
                    touch(true, kStage);
                else
                {
                    const Bands bands(now.v);
                    int first = bands.count, last = -1;
                    for (int i = 0; i < bands.count; ++i)
                        if (now.band[i] != shown_.band[i])
                            first = std::min(first, i), last = i;
                    if (last >= 0)
                        touch(true, bands.columns(first, last));
                }
                break;
            case Speech:
                touch(any({kAttack, kRelease}), {kStage.x, kStage.y, 280, kStage.h});
                touch(any({kSibilance, kSibFreq, kHissMode}), {490, kStage.y, 284, kStage.h});
                break;
            case Synth:
                touch(any({kWave}), kWaves);
                touch(any({kCutoff, kResonance}), {446, kStage.y, 328, kStage.h});
                break;
            default:
                touch(any({kModSrc, kCarSrc, kVoiceTrack, kToneTrack}) || now.pick != shown_.pick || now.tracks != shown_.tracks ||
                          now.own != shown_.own, kStage);
            }
        const RemotePage& page = bankFor(now.section, engineOf(now.v), now.live);
        const RemotePage& before = bankFor(shown_.section, engineOf(shown_.v), shown_.live);
        for (int i = 0; i < 6; ++i)
            touch(page.params[i] != before.params[i] || restated(page.params[i]), dialColumn(i));
    }

    // Another size gets the same panel, drawn in full and reduced.
    const bool native = width_ == kPanelW && height_ == kPanelH;
    Canvas scaled(panel_.data(), kPanelW, kPanelH, kPanelW);
    Canvas& c = native ? host : scaled;
    const auto reduced = [&](Rect r) {
        const int x0 = r.x * width_ / kPanelW, y0 = r.y * height_ / kPanelH;
        const int x1 = std::min(width_, ((r.x + r.w) * width_ + kPanelW - 1) / kPanelW + 1);
        const int y1 = std::min(height_, ((r.y + r.h) * height_ + kPanelH - 1) / kPanelH + 1);
        const Rect out{std::max(0, x0 - 1), std::max(0, y0 - 1), 0, 0};
        return Rect{out.x, out.y, x1 - out.x, y1 - out.y};
    };
    const auto reduce = [&](Rect r) {
        for (int y = r.y; y < r.y + r.h; ++y)
            for (int x = r.x; x < r.x + r.w; ++x)
            {
                const int x0 = x * kPanelW / width_, x1 = std::max(x0 + 1, (x + 1) * kPanelW / width_);
                const int y0 = y * kPanelH / height_, y1 = std::max(y0 + 1, (y + 1) * kPanelH / height_);
                uint32_t red = 0, green = 0, blue = 0, n = (x1 - x0) * (y1 - y0);
                for (int j = y0; j < y1; ++j)
                    for (int i = x0; i < x1; ++i)
                    {
                        const uint32_t p = panel_[j * kPanelW + i];
                        red += p >> 16 & 255, green += p >> 8 & 255, blue += p & 255;
                    }
                host.row(y)[x] = 0xff000000 | red / n << 16 | green / n << 8 | blue / n;
            }
    };
    Rect total;
    uint32_t listed = 0;
    for (int i = 0; i < count; ++i)
    {
        c.setClip(areas[i]);
        draw(c, now);
        const Rect r = native ? areas[i].intersect(kPanel) : reduced(areas[i]);
        if (!native)
            reduce(r);
        total = total.unite(r);
        if (listed < maxDirty)
            dirty[listed] = {int16_t(r.x), int16_t(r.y), uint16_t(r.w), uint16_t(r.h)};
        ++listed;
    }
    shown_ = now;
    valid_ = true;
    if (listed > maxDirty)
    {
        dirty[0] = {int16_t(total.x), int16_t(total.y), uint16_t(total.w), uint16_t(total.h)};
        return 1;
    }
    return listed;
}

// ---- Touch --------------------------------------------------------------------------------------------------------

bool VocoderScreen::pressed(int x, int y, const double* values)
{
    using G = PluginBase::Gesture;
    const auto value = [&](VocoderParam p) { return values[paramIndex(p)]; };
    const auto on = [&](Rect r) { return r.contains(x, y); };
    const auto set = [&](clap_id id, double next) {
        const uint32_t i = paramIndex(VocoderParam(id));
        if (v_.value(i) != next)
            v_.editFromScreen(i, next, G::Single);
        return true;
    };
    const auto show = [&](bool lineup) {
        lineup_ = lineup;
        return true;
    };
    const int voice = voiceOf(values);
    if (lineup_)
    {
        for (int i = 0; i < ui::VoiceCount; ++i)
            if (on(card(i)))
            {
                if (i == voice)
                    return show(false); // a second tap takes the robot
                setVoice(i);
                return true;
            }
        return show(!on(card(ui::VoiceCount)));
    }
    // The targets reach past what is drawn, because a finger on the unit lands up to a few millimetres away.
    if (y < 47 && x >= 204)
    {
        if (x >= 672)
            return set(kHold, value(kHold) >= .5 ? 0 : 1);
        const auto next = Section(std::clamp((x - 206) / 77, 0, SectionCount - 1));
        if ((next == Chord || next == Play) && next != section_)
            showKey(v_.heldNote() ? v_.heldNote() : int(value(notes[next == Chord ? slot_ : 0])));
        section_ = next;
        pick_ = 0;
        return true;
    }
    if (x < 204 && y >= ui::kPlate.y - 2 && y < kStrip)
    {
        if (x < kPlateBack.x + kPlateBack.w)
            setVoice((voice + ui::VoiceCount - 1) % ui::VoiceCount);
        else if (x >= kPlateNext.x)
            setVoice((voice + 1) % ui::VoiceCount);
        else
            return show(true);
        return true;
    }
    if (!on(kStage))
        return false;

    const bool live = v_.liveInput(), two = halves(section_, values, live);
    const int side = two && x >= 489;
    if (const Notice n = noticeOf(section_, side, values, live); n.title)
    {
        const Rect r = noticeKey(!two ? kGlass : side ? kNoise : kWords);
        if (n.fix && ui::inset(r, -8, -6).contains(x, y))
            return n.id ? set(n.id, n.value) : show(true);
        return true;
    }
    const Engine engine = engineOf(values);
    if (section_ == Chord && live)
        return y < chordPad(0).y - 6 || set(kPadChord, std::clamp((x - 214) / 139, 0, 3) + (y >= chordPad(4).y - 2 ? 4 : 0));
    if (section_ == Play && live)
        return false;
    if (section_ == Chord || (section_ == Play && engine != Lex))
    {
        if (y >= kBed.y - 2)
            return false;
        for (int i : {0, 1})
            if (x >= octave(i).x - 3 && x < octave(i).x + octave(i).w + 3)
            {
                base_ = int8_t(std::clamp(base_ + (i ? 12 : -12), 24, 72));
                return true;
            }
        if (engine == Droid)
            return true;
        if (section_ == Play)
        {
            for (int i = 0; i < 4; ++i)
                if (x < chordKey(i).x + chordKey(i).w + 3)
                {
                    setChord(i, value(kNote), G::Single);
                    return true;
                }
        }
        else
            for (int i = 0; i < 5; ++i)
                if (x < slotKey(i).x + slotKey(i).w + 3)
                {
                    slot_ = int8_t(i);
                    showKey(int(value(notes[i])));
                    return true;
                }
        return true;
    }
    if (section_ == Speech && side && y < kNoisePlot.y)
        return set(kHissMode, std::clamp((x - kNoise.x) * 3 / kNoise.w, 0, 2));
    if (section_ == Synth && x < kFilterPlot.x - 10)
        return set(kWave, std::clamp((x - kWaves.x) * 3 / kWaves.w, 0, 2));
    if (section_ == InOut && pick_)
    {
        const bool tone = pick_ == 2;
        const VocoderParam route = tone ? kCarSrc : kModSrc, track = tone ? kToneTrack : kVoiceTrack;
        const bool chosen = value(route) >= 3 + tone;
        if (y >= sideKey(0).y - 3)
        {
            if (x >= kPicked.x - 30)
                pick_ = 0;
            else if (chosen && x < sideKey(2).x + sideKey(2).w + 6)
                set(route, 3 + tone + std::clamp((x - 217) / 100, 0, 2));
            return true;
        }
        if (y < trackKey(0).y - 6)
            return true;
        const int next = 1 + std::clamp((x - 215) / 69, 0, 7) + (y >= trackKey(8).y - 3 ? 8 : 0);
        if (next > int(v_.tracks()) || next == int(v_.ownTrack()))
            return true;
        if (chosen && value(track) == next)
            pick_ = 0; // a second tap takes it, as in the line-up
        set(track, next);
        return chosen || set(route, 3 + tone);
    }
    if (section_ == InOut)
    {
        const int line = std::clamp((y - 52) / 58, 0, 2);
        if (line < 2)
        {
            const int i = x < 319 ? -1 : std::clamp((x - 319) / 89, 0, 4), source = int(value(line ? kCarSrc : kModSrc)) - line;
            if (i < (line ? 0 : 1))
                return true;
            if (i == 4 && v_.tracks())
            {
                if (!line || exists(kCarSrc, values))
                    pick_ = uint8_t(line + 1);
                return true;
            }
            // AUX steps through its three channels.
            const int next = i < 4 ? i - 1 : source < 3 ? 3 : 3 + (source - 2) % 3;
            return set(line ? kCarSrc : kModSrc, next + line);
        }
        const int mod = int(value(kModSrc)), carrier = int(value(kCarSrc));
        const bool split = exists(kCarSrc, values) && ((mod == 1 && carrier == 3) || (mod == 2 && carrier == 2));
        if (on(ui::inset(kSplit, -2, -4)))
        {
            // Once more puts the synth and both sides of the voice back.
            set(kModSrc, split ? 0 : 1);
            return set(kCarSrc, split ? 0 : 3);
        }
        if (on(ui::inset(kSwap, -3, -4)) && split)
        {
            set(kModSrc, 3 - mod);
            return set(kCarSrc, 5 - carrier);
        }
        return true;
    }
    return false;
}

void VocoderScreen::grab(int x, int y, const double* values)
{
    const auto take = [&](Drag drag, clap_id across, clap_id up = 0) {
        drag_ = drag;
        xParam_ = across;
        yParam_ = up && exists(up, values) ? up : 0;
    };
    if (y >= kStrip)
    {
        int i = 0;
        while (i < 5 && x >= dialColumn(i + 1).x)
            ++i;
        const auto id = VocoderParam(bank().params[i]);
        take(choicesOf(v_.param(paramIndex(id))) ? Choice : Dial, id);
        startValue_ = values[paramIndex(id)];
        return;
    }
    if (x < 204)
    {
        const Axes axis = faceAxes(values);
        return take(Face, axis.x, axis.y);
    }
    if (!kStage.contains(x, y))
        return;
    switch (section_)
    {
    case Play:
        if (engineOf(values) == Lex)
            return take(Echo, kDelay, kReturn);
        if (v_.liveInput())
        {
            if (y < throwKey(0).y - 3)
            {
                const int side = x >= fieldAt(1).x - 3;
                const Axes axis = fieldAxes(side, values, true);
                return take(side ? RightField : LeftField, axis.x, axis.y);
            }
            thrown_ = uint8_t(1 + std::clamp((x - 214) / 111, 0, kThrows - 1));
            const Throwing t = throwOf(thrown_ - 1, values);
            take(Throw, t.id);
            startValue_ = values[paramIndex(t.id)];
            thrownTo_ = t.value;
            return;
        }
        [[fallthrough]];
    case Chord:
        if (const int key = ui::hitKey(kBed, std::clamp(x, kBed.x, kBed.x + kBed.w - 1), std::clamp(y, kBed.y, kBed.y + kBed.h - 1)); key >= 0)
        {
            const int slot = section_ == Chord ? slot_ : 0;
            const double note = base_ + key;
            const VocoderParam id = notes[slot];
            // The key that already plays an added note takes it away again.
            if (slot && values[paramIndex(id)] == note)
            {
                v_.editFromScreen(paramIndex(id), 0, PluginBase::Gesture::Single);
                drag_ = Button;
            }
            else if (note >= (slot ? 13 : 24) && note <= (slot ? kTopHarmony : kTopRoot))
                take(Piano, id);
        }
        return;
    case Voice: return take(Formants, kShift, kSharp);
    case Speech:
        if (x >= 489)
            return take(Consonants, kSibFreq, kSibilance);
        if (x < (attackX(values[paramIndex(kAttack)]) + releaseX(values[paramIndex(kRelease)])) / 2)
            return take(AttackGrip, kAttack);
        return take(ReleaseGrip, kRelease);
    case Synth: return take(Filter, kCutoff, kResonance);
    default: return;
    }
}

void VocoderScreen::drag(int tx, int ty, PluginBase::Gesture g)
{
    using G = PluginBase::Gesture;
    const float x = tx + catch_.x, y = ty + catch_.y;
    const auto info = [&](clap_id id) -> const ParamInfo& { return v_.param(paramIndex(VocoderParam(id))); };
    const auto edit = [&](clap_id id, double value) {
        if (!id)
            return;
        const ParamInfo& p = info(id);
        if (g == G::Begin && caught_)
            value = v_.value(paramIndex(VocoderParam(id)));
        // A control that swings both ways catches softly at its middle.
        const double middle = (p.min + p.max) / 2;
        if ((p.min == -p.max || id == kTone) && std::fabs(value - middle) < .02 * (p.max - p.min))
            value = middle;
        v_.editFromScreen(paramIndex(VocoderParam(id)), std::clamp(value, p.min, p.max), g);
    };
    const auto place = [&](clap_id id, double position) {
        if (id)
            edit(id, info(id).min + position * (info(id).max - info(id).min));
    };
    switch (drag_)
    {
    case Dial: return edit(xParam_, startValue_ + (startY_ - y) / 90.0 * (info(xParam_).max - info(xParam_).min));
    case Choice: {
        // A tap steps to the next choice. A drag past the drift of a tap turns through them.
        const auto& p = info(xParam_);
        const int steps = (startY_ - ty) / 26;
        travelled_ = travelled_ || steps != 0;
        double next = std::clamp(startValue_ + steps, p.min, p.max);
        if (g == G::End && !travelled_)
            next = startValue_ >= p.max ? p.min : startValue_ + 1;
        return edit(xParam_, next);
    }
    case Piano: {
        const int key = ui::hitKey(kBed, std::clamp(tx, kBed.x, kBed.x + kBed.w - 1), std::clamp(ty, kBed.y, kBed.y + kBed.h - 1));
        const bool root = xParam_ == kNote;
        const double now = v_.value(paramIndex(VocoderParam(xParam_)));
        double next = key < 0 ? now : base_ + key;
        if (next < (root ? 24 : 13) || next > (root ? kTopRoot : kTopHarmony))
            next = now;
        if (g == G::None && next == now)
            return;
        if (root)
            return setRoot(next, g);
        return edit(xParam_, next);
    }
    case Face:
        place(xParam_, double(x - kPad.x) / kPad.w);
        return place(yParam_, 1 - double(y - kPad.y) / kPad.h);
    case Echo:
        edit(xParam_, (x - kEchoes.x - 8) / double(kEchoPerMs));
        return edit(yParam_, std::sqrt(std::max(0.f, (kEchoFoot - y) / kEchoTall)));
    case LeftField:
    case RightField: {
        const Rect r = ui::inset(fieldAt(drag_ == RightField), ui::kFieldEdge, ui::kFieldEdge);
        place(xParam_, double(x - r.x) / r.w);
        return place(yParam_, 1 - double(y - r.y) / r.h);
    }
    case Throw:
        if (g == G::Begin)
            v_.editFromScreen(paramIndex(VocoderParam(xParam_)), thrownTo_, g);
        return;
    case Formants:
        place(xParam_, (x - kBankLeft) / kBankSpan);
        return place(yParam_, 1 - (y - kBankTop) / kBankFall);
    case AttackGrip: return place(xParam_, (x - attackX(0)) / (attackX(1) - attackX(0)));
    case ReleaseGrip: return place(xParam_, (x - releaseX(0)) / (releaseX(1) - releaseX(0)));
    case Consonants:
        place(xParam_, (x - noiseX(0)) / (noiseX(1) - noiseX(0)));
        return place(yParam_, (y - noiseY(0)) / (noiseY(1) - noiseY(0)));
    case Filter:
        place(xParam_, (x - kFilterLeft) / kFilterSpan);
        return place(yParam_, (std::pow(10.f, (filterRow(0) - y) / kFilterPerDb / 20) - kFilterPeak) / kFilterRange);
    default: return;
    }
}

bool VocoderScreen::touch(int32_t phase, int32_t x, int32_t y)
{
    using G = PluginBase::Gesture;
    reconcile();
    if (width_ > 0 && height_ > 0)
    {
        x = x * kPanelW / width_;
        y = y * kPanelH / height_;
    }
    if (phase == SIXTEEN_TOUCH_DOWN)
    {
        // Everything answers to the point where the finger landed, however far it then drifts.
        endDrag();
        double values[kParamCount];
        for (uint32_t i = 0; i < kParamCount; ++i)
            values[i] = v_.value(i);
        travelled_ = false;
        startY_ = y;
        startBank_ = activeBank_;
        if (pressed(x, y, values))
        {
            drag_ = Button;
            movingFor_ = 0;
            reconcile();
            v_.screenChanged();
            return true;
        }
        grab(x, y, values);
        // A finger on the grip picks it up where it is. Anywhere else the grip comes to the finger.
        const Point g = gripOf(drag_, values);
        caught_ = std::fabs(g.x - x) < 30 && std::fabs(g.y - y) < 30;
        catch_ = caught_ ? Point{g.x - x, g.y - y} : Point{};
    }
    if (drag_ == Idle)
        return false;
    if (drag_ != Button)
    {
        // Keep the captured controls until release. An external change can replace the visible bank mid-gesture.
        if (activeBank_ != startBank_)
            endDrag();
        else
            drag(x, y, phase == SIXTEEN_TOUCH_DOWN ? G::Begin : phase == SIXTEEN_TOUCH_UP ? G::End : G::None);
    }
    if (phase == SIXTEEN_TOUCH_UP)
    {
        if (drag_ == Throw)
            endDrag();
        if (movingFor_ > 0)
            v_.screenChanged(); // the plate goes back to the robot's name
        drag_ = Idle;
        xParam_ = yParam_ = 0;
    }
    return true;
}

bool VocoderScreen::selectorTurn(int32_t delta)
{
    double values[kParamCount];
    for (uint32_t i = 0; i < kParamCount; ++i)
        values[i] = v_.value(i);
    if (lineup_ && delta)
    {
        // The selector walks along the line-up.
        const int next = voiceOf(values) + (delta > 0 ? 1 : -1);
        if (next < 0 || next >= ui::VoiceCount)
            return false;
        setVoice(next);
        return true;
    }
    const Engine engine = engineOf(values);
    const auto id = engine == Lex ? kDelay : engine == Daft && !v_.liveInput() ? kNote : kShift;
    const auto& p = v_.param(paramIndex(id));
    const double step = delta > 0 ? 1.0 : delta < 0 ? -1.0 : 0.0, now = values[paramIndex(id)];
    const double next = std::clamp(now + (id == kDelay ? step / 10 : step), p.min, p.max);
    if (next == now)
        return false;
    if (id == kNote)
        setRoot(next, PluginBase::Gesture::Single);
    else
        v_.editFromScreen(paramIndex(id), next, PluginBase::Gesture::Single);
    return true;
}

bool VocoderScreen::selectorPush()
{
    if (lineup_)
    {
        lineup_ = false;
        v_.screenChanged();
        return true;
    }
    const uint32_t i = paramIndex(kHold);
    v_.editFromScreen(i, v_.value(i) >= 0.5 ? 0.0 : 1.0, PluginBase::Gesture::Single);
    return true;
}

// ---- The two versions of the extension ------------------------------------------------------------------------

namespace
{
VocoderScreen& screenOf(const void* plugin)
{
    return static_cast<Vocoder*>(PluginBase::from(plugin))->screen();
}

// Version 2 (sixteen/screen.h).
bool preferredSize(const void*, uint16_t* w, uint16_t* h)
{
    *w = SIXTEEN_SCREEN_DEFAULT_WIDTH;
    *h = SIXTEEN_SCREEN_DEFAULT_HEIGHT;
    return true;
}
void open2(const void* p, uint16_t w, uint16_t h)
{
    screenOf(p).open(w, h);
}
void close2(const void* p)
{
    screenOf(p).close();
    PluginBase::from(p)->markScreenEdits();
}
uint32_t render2(const void* p, const sixteen_screen_surface_t* s, bool full, sixteen_screen_rect_t* dirty,
                 uint32_t max)
{
    Canvas c(s->pixels, s->width, s->height, s->stride);
    return screenOf(p).paint(c, full, dirty, max);
}
bool touch2(const void* p, int32_t phase, int32_t x, int32_t y)
{
    const bool used = screenOf(p).touch(phase, x, y);
    if (phase == SIXTEEN_TOUCH_UP)
        PluginBase::from(p)->markScreenEdits();
    return used;
}
bool turn2(const void* p, int32_t delta)
{
    const bool used = screenOf(p).selectorTurn(delta);
    PluginBase::from(p)->markScreenEdits();
    return used;
}
bool push2(const void* p)
{
    const bool used = screenOf(p).selectorPush();
    PluginBase::from(p)->markScreenEdits();
    return used;
}

// Version 1 (sixteen/screen-v1.h): a fixed 780 x 285 canvas, rendered at the host's frame rate; render says whether
// anything changed. The same painting, with the dirty list thrown away.
void open1(const void* p)
{
    screenOf(p).open(SIXTEEN_SCREEN_V1_WIDTH, SIXTEEN_SCREEN_V1_HEIGHT);
}
bool render1(const void* p, const sixteen_screen_surface_v1_t* s, bool full)
{
    Canvas c(s->pixels, s->width, s->height, s->stride);
    sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY];
    return screenOf(p).paint(c, full, dirty, SIXTEEN_SCREEN_MAX_DIRTY) > 0;
}
} // namespace

const sixteen_plugin_screen_t VocoderScreen::kVersion2 = {sizeof(sixteen_plugin_screen_t),
                                                         SIXTEEN_SCREEN_VERSION,
                                                         preferredSize,
                                                         open2,
                                                         close2,
                                                         render2,
                                                         touch2,
                                                         turn2,
                                                         push2};

static bool knobs1(const void* p, uint32_t* ids, char* tab)
{
    if (!screenOf(p).isOpen())
        return false;
    const auto& bank = screenOf(p).bank();
    std::copy_n(bank.params, SIXTEEN_SCREEN_V1_KNOB_COUNT, ids);
    std::snprintf(tab, SIXTEEN_SCREEN_V1_TAB_NAME_SIZE, "%s", bank.name);
    return true;
}

const sixteen_plugin_screen_v1_t VocoderScreen::kVersion1 = {open1, close2, render1, touch2, turn2, push2, knobs1};

} // namespace zilla
