// SPDX-License-Identifier: MIT
// The two screen extensions share one set of drawing and touch coordinates.
#include "vocoder.h"
#include "panel_art.h"
#include "units.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace zilla
{
namespace ui = panel;
namespace
{
const ui::Finish& finish(int mode)
{
    if (mode == kVocalistMode)
        return ui::style[ui::Vocalist];
    return ui::style[mode == 1 ? ui::Future : mode == 3 ? ui::Robo : ui::Retro];
}

constexpr VocoderParam notes[] = {kNote, kNote2, kNote3, kNote4, kNote5};

bool playable(int mode, bool delay, double carrier)
{
    return mode == kVocalistMode || (mode == 3 ? !delay : carrier == 0);
}

// Slots 1+2 and 3+4 are the same parameters, in the same order, as the two pads.
// IDs 0..5 remain the original remote pages when the editor is closed.
constexpr clap_id empty = CLAP_INVALID_ID;
enum { LiveRetro = 6, LiveFuture, LiveBoss, LiveLexicon, Inputs, RoboInput, Keyboard, LiveVocalist, VocalistKeys, VocalistInput, VocalistPads };
constexpr RemotePage performance[] = {
    {"Retro", {kShift, kSharp, kAttack, kRelease, kDetail, kMix, empty, empty}},
    {"Future", {kShift, kSharp, kWidth, kDetail, kRelease, kMix, empty, empty}},
    {"Boss", {kShift, kSharp, kNote, kDrive, kDetail, kMix, empty, empty}},
    {"Lexicon", {kDelay, kReturn, kTone, kDrive, kWidth, kMix, empty, empty}},
    {"Routing", {kModSrc, kCarSrc, kBalance, kGate, kLevel, kMix, empty, empty}},
    {"Robo input", {kModSrc, kGain, kGate, kTone, kDrive, kMix, empty, empty}},
    {"Keys", {kNote, kNote2, kNote3, kNote4, kNote5, kWave, empty, empty}},
    {"Vocalist", {kNote, kGlide, kShift, kTone, kWidth, kMix, empty, empty}},
    {"Keys", {kNote, kNote2, kNote3, kNote4, kNote5, kGlide, empty, empty}},
    {"Vocalist input", {kModSrc, kGain, kGate, kTone, kDrive, kMix, empty, empty}},
    {"Vocalist pads", {kFine, kGlide, kShift, kTone, kWidth, kMix, empty, empty}},
};
constexpr const char* banks[] = {"Live", "Vocoder", "Response", "Voice", "Output", "Chord", "Engine"};
constexpr const char* pages[] = {"Knobs", "XY Pads", "Routing"};

VocoderParam control(const RemotePage& bank, int i)
{
    return static_cast<VocoderParam>(bank.params[i]);
}

VocoderParam stripParam(int mode, int i)
{
    if (i == 3)
        return kMix;
    if (mode == 1)
        return i == 1 ? kAttack : kRelease;
    if (mode == kVocalistMode)
        return i == 1 ? kWidth : kGlide;
    return i == 1 ? kWidth : kDetail;
}

Rect cell(Rect r, int i, int count, int gap)
{
    const int a = (r.w + gap) * i / count;
    const int b = (r.w + gap) * (i + 1) / count;
    return {r.x + a, r.y, b - a - gap, r.h};
}

// Classic spreads the outer readouts. Offset by the editor's origin, then
// convert logical coordinates to native pixels, rounding only once.
int centre(int i, int width)
{
    return ((92 + 219 * i - 16) * width + 624) / 1248;
}

struct Layout
{
    int width, gap;
    Rect header, brand, keys, modes, navigation, models, body, bankRow, knobs, pads, footer, sources, switches, glass;

    Layout(int w, int h) : width(w), gap(std::clamp(h / 90, 2, 3))
    {
        const int row = std::clamp(h / 6, 8, 47);
        const int split = (w - 3 * gap) * 57 / 100;
        header = {gap, gap, w - 2 * gap, row};
        brand = {gap, gap, header.w * 7 / 80, row};
        const int modeWidth = header.w * 66 / 100;
        modes = {w - gap - modeWidth, gap, modeWidth, row};
        const int keyWidth = header.w * 15 / 100;
        keys = {modes.x - gap - keyWidth, gap, keyWidth, row};
        navigation = {gap, row + 2 * gap, split, row};
        models = {2 * gap + split, navigation.y, w - 3 * gap - split, row};
        body = {gap, row * 2 + 3 * gap, header.w, h - row * 2 - 4 * gap};
        bankRow = {gap, body.y, body.w, row};
        knobs = {gap, body.y + bankRow.h + gap, body.w, body.h - bankRow.h - gap};
        pads = {gap, body.y, body.w, body.h - row - gap};
        footer = {gap, h - gap - row, body.w, row};
        sources = {gap, body.y, body.w, row};
        switches = {gap, body.y + row + gap, body.w, row};
        glass = {gap, body.y + 2 * (row + gap), body.w, body.h - 2 * (row + gap)};
    }
    Rect meter(bool playable) const
    {
        const int x = brand.x + brand.w + gap;
        return {x, header.y, (playable ? keys.x : modes.x) - gap - x, header.h};
    }
    Rect mode(int i) const { return cell(modes, i, ui::FamilyCount, gap); }
    Rect tab(int i) const { return cell(navigation, i, 3, gap); }
    Rect bank(int i) const { return cell(bankRow, i, 7, gap); }
    Rect dial(int i) const
    {
        const auto divider = [&](int n) { return (centre(n - 1, width) + centre(n, width)) / 2; };
        const int a = i ? divider(i) + 2 : knobs.x;
        const int b = i < 5 ? divider(i + 1) - 2 : knobs.x + knobs.w;
        return {a, knobs.y, b - a, knobs.h};
    }
    // The finger owns the whole column. The dynamic paint area only needs
    // the dial face and readout, leaving the physical wiring undisturbed.
    Rect face(int i) const
    {
        const int x = centre(i, width);
        const int half = std::min({width * 45 / 780, x - knobs.x, knobs.x + knobs.w - x});
        return {x - half, knobs.y, 2 * half, knobs.h};
    }
    Rect action(int i) const { return cell(switches, i, 4, gap); }
    Rect strip(int i) const { return cell(footer, i, 4, gap); }
    Rect badge() const { return {glass.x, glass.y, glass.h >= 76 ? 88 : 0, glass.h}; }
    Rect guide() const
    {
        const int x = badge().w + 10;
        return {glass.x + x, glass.y + 4, glass.w - x - 10, glass.h - 8};
    }
};

bool split(int mod, int car)
{
    return (mod == 1 && car == 3) || (mod == 2 && car == 2);
}

} // namespace

int VocoderScreen::bankId() const
{
    const int mode = int(v_.value(paramIndex(kMode)));
    const bool robo = mode == 3;
    if (slot_ >= 0)
        return robo ? LiveBoss : mode == kVocalistMode ? VocalistKeys : Keyboard;
    if (page_ == Routing)
        return robo ? RoboInput : mode == kVocalistMode ? VocalistInput : Inputs;
    if (page_ == Knobs && bank_)
        return bank_ - 1;
    if (robo)
        return v_.value(paramIndex(kRoboStyle)) > 0 ? LiveLexicon : LiveBoss;
    if (mode == kVocalistMode)
        return v_.liveInput() ? VocalistPads : LiveVocalist;
    return mode == 1 ? LiveFuture : LiveRetro;
}

const RemotePage& VocoderScreen::bankForId(int id) const
{
    return id < LiveRetro ? v_.page(id) : performance[id - LiveRetro];
}

const RemotePage& VocoderScreen::bank() const
{
    return bankForId(activeBank_ < 0 ? bankId() : activeBank_);
}

void VocoderScreen::reconcile()
{
    const int mode = int(v_.value(paramIndex(kMode)));
    const bool delay = mode == 3 && v_.value(paramIndex(kRoboStyle)) > 0;
    const int carrier = int(v_.value(paramIndex(kCarSrc)));
    if (v_.liveInput() || !playable(mode, delay, carrier) || (mode == 3 && slot_ > 0))
        slot_ = -1;
    if ((mode == 3 || mode == kVocalistMode) && picker_ == 1)
        picker_ = -1;
    if (mode == 2 || mode == 4)
        retroChoice_ = mode;
    if (carrier)
        external_ = carrier;
    const int id = bankId();
    if (id != activeBank_)
    {
        activeBank_ = id;
        v_.setScreenBank(&bank(), id);
    }
}

void VocoderScreen::open(int width, int height)
{
    endDrag();
    width_ = width;
    height_ = height;
    picker_ = slot_ = -1;
    valid_ = false;
    v_.screenOpened();
    reconcile();
}

void VocoderScreen::close()
{
    endDrag();
    width_ = height_ = 0;
    activeBank_ = -1;
    v_.setScreenBank(nullptr);
    v_.screenClosed();
}

void VocoderScreen::endDrag()
{
    using G = PluginBase::Gesture;
    if (drag_ != Idle && drag_ != Button)
    {
        v_.editFromScreen(paramIndex(xParam_), v_.value(paramIndex(xParam_)), G::End);
        if (drag_ == PadA || drag_ == PadB)
            v_.editFromScreen(paramIndex(yParam_), v_.value(paramIndex(yParam_)), G::End);
    }
    drag_ = Idle;
}

uint32_t VocoderScreen::paint(Canvas& c, bool full, sixteen_screen_rect_t* dirty, uint32_t maxDirty)
{
    v_.screenRendered();
    if (!dirty || maxDirty == 0)
    {
        if (full)
            valid_ = false;
        return 0;
    }
    if (c.width() != width_ || c.height() != height_)
        open(c.width(), c.height());
    reconcile();
    View now{};
    for (uint32_t i = 0; i < kParamCount; ++i)
        now.v[i] = v_.value(i);
    for (uint32_t i = 0; i < Vocoder::kBands; ++i)
        now.level[i] = v_.bandLevel(i);
    now.page = page_;
    now.drag = drag_;
    now.bank = bank_;
    now.slot = slot_;
    now.base = base_;
    now.picker = picker_;
    const auto value = [&](VocoderParam p) { return now.v[paramIndex(p)]; };
    const auto moved = [&](VocoderParam p) { return value(p) != shown_.v[paramIndex(p)]; };
    const int mode = int(value(kMode));
    const bool robo = mode == 3, delay = robo && value(kRoboStyle) > 0;
    const bool vocal = mode == kVocalistMode, voiceOnly = robo || vocal;
    const int carrier = int(value(kCarSrc)), mod = int(value(kModSrc));
    const auto& f = finish(mode);
    full = full || !valid_ || moved(kMode) || (robo && moved(kRoboStyle)) ||
           now.page != shown_.page || now.bank != shown_.bank || now.picker != shown_.picker ||
           (now.slot < 0) != (shown_.slot < 0);
    const bool levels = std::memcmp(now.level, shown_.level, sizeof now.level) != 0;
    if (!full && !levels && now.slot == shown_.slot && now.base == shown_.base &&
        now.drag == shown_.drag && !std::memcmp(now.v, shown_.v, sizeof now.v))
        return 0;

    const Layout l(width_, height_);
    const Rect canvas{0, 0, width_, height_};
    Rect total;
    uint32_t count = 0;
    const auto out = [](Rect r) {
        return sixteen_screen_rect_t{static_cast<int16_t>(r.x), static_cast<int16_t>(r.y),
                                     static_cast<uint16_t>(r.w), static_cast<uint16_t>(r.h)};
    };
    // Record the exact clip of each painter. Collapse to their union on small host buffers.
    const auto paint = [&](Rect r, bool changed, auto render) {
        if (!full && !changed)
            return;
        r = r.intersect(canvas);
        if (r.empty())
            return;
        c.setClip(r);
        render(r);
        total = total.unite(r);
        if (count < maxDirty)
            dirty[count] = out(r);
        ++count;
    };
    const auto normal = [&](VocoderParam id) {
        const ParamInfo& p = v_.param(paramIndex(id));
        return (value(id) - p.min) / (p.max - p.min);
    };
    const auto format = [&](VocoderParam id, auto& buf) {
        if (id == kNote || ((id >= kNote2 && id <= kNote5) && value(id) >= 13))
            units::noteName(int(value(id)), buf, sizeof buf);
        else if (id == kReturn)
            std::snprintf(buf, sizeof buf, "%.1f%%", 100 * value(id));
        else
            v_.param(paramIndex(id)).toText(value(id), buf, sizeof buf);
    };
    if (full)
    {
        c.setClip(canvas);
        ui::cabinet(c, canvas, l.navigation.y, f);
        ui::label(c, l.brand, "ZILLA", 15, f.text);
        for (int i = 0; i < ui::FamilyCount; ++i)
            ui::modeButton(c, l.mode(i), f, i);
        for (int i = 0; i < 3; ++i)
            ui::pageButton(c, l.tab(i), f, i, pages[i], slot_ < 0 && page_ == i);
    }
    // Give all seven bank buttons the full width. The meter fills the Keys
    // position too when this voice has no playable internal carrier.
    const bool hasKeys = !v_.liveInput() && playable(mode, delay, carrier);
    const bool resized = full || hasKeys != (!v_.liveInput() && playable(mode, delay, int(shown_.v[paramIndex(kCarSrc)])));
    const Rect meter = l.meter(hasKeys);
    const Rect leds = ui::inset(meter, 4, 4);
    paint(resized ? l.meter(false) : leds, resized || levels, [&](Rect r) {
        if (resized)
        {
            c.fill(r, f.base);
            ui::display(c, meter, {}, f);
            if (hasKeys)
                ui::keysLabel(c, l.keys, f, slot_ >= 0);
        }
        ui::spectrum(c, leds, f, now.level, mode == 2 ? 11 : mode == 4 ? 10 : 16,
                     resized ? nullptr : shown_.level);
    });
    paint(l.models, vocal ? moved(v_.liveInput() ? kModSrc : kNote) : mode == 1 && moved(kFutureVoice), [&](Rect r) {
        if (vocal && v_.liveInput())
        {
            const char* labels[] = {"Line L+R", "Line L", "Line R"};
            for (int i = 0; i < 3; ++i)
                ui::key(c, cell(r, i, 3, l.gap), labels[i], mod == i, f);
            return;
        }
        if (vocal)
        {
            char pitch[16];
            format(kNote, pitch);
            ui::key(c, cell(r, 0, 3, l.gap), "- Oct", false, f);
            ui::key(c, cell(r, 1, 3, l.gap), pitch, true, f);
            ui::key(c, cell(r, 2, 3, l.gap), "+ Oct", false, f);
            return;
        }
        constexpr const char* names[][2] = {{"MAM VF-11", "Moog 907"}, {"Glass", "Crystal"},
                                           {"BOSS VT-1", "Lexicon 41"}};
        for (int i = 0; i < 2; ++i)
        {
            const bool selected = robo ? int(delay) == i : mode == 1 ? int(value(kFutureVoice)) == 1 - i :
                                  mode == (i ? 4 : 2);
            ui::key(c, ui::half(r, i), names[f.family][i], selected, f);
        }
    });
    c.setClip(l.body);
    const auto& active = bank();
    const bool notesMoved = moved(kNote) || moved(kNote2) || moved(kNote3) || moved(kNote4) || moved(kNote5);
    if (slot_ >= 0 || page_ == Pads)
    {
        if (slot_ >= 0)
        {
            const bool reset = full || slot_ != shown_.slot || base_ != shown_.base;
            paint(l.pads, reset || notesMoved, [&](Rect r) {
                int pitches[5], previous[5];
                for (int i = 0; i < 5; ++i)
                {
                    pitches[i] = int(value(notes[i]));
                    previous[i] = int(shown_.v[paramIndex(notes[i])]);
                }
                if (reset)
                    c.fill(r, f.base);
                ui::keyboard(c, r, f, pitches, slot_, base_, reset ? nullptr : previous);
            });
        }
        else
            for (int i = 0; i < 2; ++i)
            {
                const auto x = control(active, 2 * i), y = control(active, 2 * i + 1);
                const auto drag = i ? PadB : PadA;
                const bool down = drag_ == drag;
                paint(ui::half(l.pads, i), moved(x) || moved(y) || down != (shown_.drag == drag), [&](Rect r) {
                    char a[32], b[32];
                    format(x, a);
                    format(y, b);
                    const char* names[] = {v_.param(paramIndex(x)).name, v_.param(paramIndex(y)).name};
                    const char* values[] = {a, b};
                    ui::pad(c, r, f, names, values, normal(x), normal(y), down, x == kNote, !i);
                });
            }
        paint(l.strip(0), moved(kHold), [&](Rect r) { ui::key(c, r, "Hold", value(kHold) > 0, f, true); });
        for (int i = 1; i < 4; ++i)
        {
            const auto id = delay && i == 2 ? kDelayVoice : stripParam(mode, i);
            paint(l.strip(i), moved(id), [&](Rect r) {
                if (id == kDelayVoice)
                    ui::key(c, r, value(id) > 0 ? "Circuit <>" : "Planet <>", true, f);
                else
                {
                    char buf[32];
                    format(id, buf);
                    ui::slider(c, r, f, v_.param(paramIndex(id)).name, buf, value(id));
                }
            });
        }
    }
    else if (page_ == Knobs)
    {
        if (full)
        {
            for (int i = 0; i < 7; ++i)
                ui::bankKey(c, l.bank(i), f, i == 2 && l.bank(i).w < 65 ? "Resp" : banks[i], i == bank_);
            ui::deck(c, l.knobs, f);
            for (int i = 0; i < 5; ++i)
            {
                const int start = l.face(i).x + l.face(i).w;
                ui::harness(c, {start, l.knobs.y, l.face(i + 1).x - start, l.knobs.h}, f, i);
            }
        }
        for (int i = 0; i < 6; ++i)
        {
            const auto id = control(active, i);
            paint(l.face(i), moved(id), [&](Rect r) {
                char buf[32];
                format(id, buf);
                ui::dial(c, r, centre(i, width_), f, v_.param(paramIndex(id)).name, buf, normal(id));
            });
        }
    }
    else if (picker_ >= 0)
    {
        const auto id = picker_ ? kCarSrc : kModSrc;
        paint(l.body, moved(id), [&](Rect r) {
            char text[7][16];
            const char* labels[7]{};
            const auto& source = v_.param(paramIndex(id));
            for (int i = 0; i <= int(source.max); ++i)
            {
                source.toText(i, text[i], sizeof text[i]);
                labels[i] = text[i];
            }
            ui::picker(c, r, f, picker_ == 1, int(value(id)), labels);
        });
    }
    else
    {
        const bool changed = moved(kModSrc) || (!voiceOnly && moved(kCarSrc));
        for (int i = 0; i < 2; ++i)
            paint(ui::half(l.sources, i), moved(i ? kCarSrc : kModSrc) && !(i && voiceOnly), [&](Rect r) {
                char buf[32];
                format(i ? kCarSrc : kModSrc, buf);
                ui::source(c, r, f, i ? "Carrier" : "Modulator", i && voiceOnly ? "Off" :
                           i && !carrier ? "Synth" : buf, !i || !voiceOnly);
            });
        const bool stereo = !voiceOnly && split(mod, carrier);
        if (!voiceOnly)
        {
            paint(l.action(0), moved(kCarSrc), [&](Rect r) {
                ui::key(c, r, carrier ? "Synth off" : "Synth on", !carrier, f);
            });
            paint(l.action(1), changed, [&](Rect r) { ui::key(c, r, "Send split", stereo, f); });
            paint(l.action(2), false, [&](Rect r) { ui::key(c, r, "Swap L/R", false, f); });
        }
        else
            paint(l.action(0).unite(l.action(2)), false, [&](Rect r) {
                ui::label(c, r, vocal ? "VOCALIST   /   LIVE PITCH" :
                          delay ? "LEXICON   /   VOICE DELAY" : "BOSS   /   PULSE EXCITER", 15, f.backlight);
            });
        paint(l.action(3), moved(kMix), [&](Rect r) { ui::key(c, r, "Wet only", value(kMix) == 1, f); });

        paint(l.glass, false, [&](Rect r) { ui::display(c, r, l.badge(), f); });
        paint(l.guide(), changed || moved(kMix) || (!voiceOnly && !carrier && (notesMoved || moved(kWave))), [&](Rect r) {
            c.fill(r, f.glass);
            const bool aux = mod >= 3 || (!voiceOnly && carrier >= 4);
            const char* title = aux ? "AUX INPUT" : v_.liveInput() ? "LINE IN   /   PLAY PADS" : stereo ? "SEND FX   /   TWO TRACKS" :
                                voiceOnly ? "SPEECH INPUT" : carrier ? "EXTERNAL CARRIER" : "INTERNAL CARRIER";
            char info[64];
            if (aux)
                std::snprintf(info, sizeof info, "Aux is silent in DriftOS");
            else if (v_.liveInput() && !stereo)
                std::snprintf(info, sizeof info, "Hold pads or send MIDI notes");
            else if (stereo)
                std::snprintf(info, sizeof info, "PAN MOD %s   /   CAR %s", mod == 1 ? "LEFT" : "RIGHT",
                              mod == 1 ? "RIGHT" : "LEFT");
            else if (vocal)
                std::snprintf(info, sizeof info, "Sing one line and play Keys");
            else if (robo || carrier)
                std::snprintf(info, sizeof info, "%s", robo ? "Robo uses only the modulator" : "Send split for two tracks");
            else
            {
                format(kWave, info);
                for (auto id : notes)
                    if (value(id) > 0)
                    {
                        char note[8];
                        units::noteName(int(value(id)), note, sizeof note);
                        const auto used = std::strlen(info);
                        std::snprintf(info + used, sizeof info - used, " %s", note);
                    }
            }
            const int row = r.h / 3;
            const int cap = std::max(7, row - 3);
            ui::label(c, {r.x, r.y, r.w, row}, title, std::min(cap, 13), f.accent, -1);
            ui::label(c, {r.x, r.y + row, r.w, row}, info, std::min(cap, 15), f.backlight, -1);
            const char* hint = stereo ? (value(kMix) == 1 ? "Send both tracks to the same FX" : "Tap Wet only to remove dry audio") :
                               "Tap a source to change input";
            ui::label(c, {r.x, r.y + 2 * row, r.w, row}, hint, std::min(cap, 11), f.light, -1);
        });
    }
    shown_ = now;
    valid_ = true;
    if (full || count > maxDirty)
    {
        dirty[0] = out(full ? canvas : total);
        return 1;
    }
    return count;
}

bool VocoderScreen::touch(int32_t phase, int32_t x, int32_t y)
{
    using G = PluginBase::Gesture;
    reconcile();
    const Layout l(width_, height_);
    const auto value = [&](VocoderParam p) { return v_.value(paramIndex(p)); };
    const int mode = int(value(kMode)), carrier = int(value(kCarSrc)), mod = int(value(kModSrc));
    const bool robo = mode == 3, delay = robo && value(kRoboStyle) > 0;
    const bool vocal = mode == kVocalistMode, voiceOnly = robo || vocal;
    const auto change = [&](VocoderParam id, double val) {
        if (value(id) != val)
            v_.editFromScreen(paramIndex(id), val, G::Single);
    };
    if (phase == SIXTEEN_TOUCH_DOWN)
    {
        endDrag();
        const auto navigate = [&]() {
            drag_ = Button;
            reconcile();
            v_.screenChanged();
            return true;
        };
        const auto press = [&](VocoderParam id, double val) {
            change(id, val);
            return navigate();
        };
        const auto selectSlot = [&](int slot) {
            slot_ = slot;
            if (slot >= 0)
            {
                const int note = value(notes[slot]) ? int(value(notes[slot])) : int(value(kNote));
                base_ = std::clamp(note / 12 * 12, 24, slot ? 72 : 84);
            }
            return navigate();
        };
        for (int i = 0; i < 3; ++i)
        {
            if (l.tab(i).contains(x, y))
            {
                picker_ = slot_ = -1;
                page_ = static_cast<Page>(i);
                return navigate();
            }
        }
        for (int i = 0; i < ui::FamilyCount; ++i)
            if (l.mode(i).contains(x, y))
            {
                picker_ = -1;
                const int modes[] = {retroChoice_, 1, 3, kVocalistMode};
                return press(kMode, modes[i]);
            }
        if (vocal && l.models.contains(x, y))
        {
            if (v_.liveInput())
            {
                picker_ = -1;
                for (int i = 0; i < 3; ++i)
                    if (cell(l.models, i, 3, l.gap).contains(x, y))
                        return press(kModSrc, i);
                return navigate();
            }
            const int root = int(value(kNote));
            if (cell(l.models, 1, 3, l.gap).contains(x, y))
            {
                picker_ = -1;
                return selectSlot(0);
            }
            const int next = root + (x < l.models.x + l.models.w / 2 ? -12 : 12);
            if (next < 24 || next > 96)
                return navigate();
            if (slot_ == 0)
                base_ = std::clamp(next / 12 * 12, 24, 84);
            return press(kNote, next);
        }
        for (int i = 0; i < 2; ++i)
            if (ui::half(l.models, i).contains(x, y))
            {
                if (mode == 1)
                    return press(kFutureVoice, 1 - i);
                if (robo)
                    return press(kRoboStyle, i);
                return press(kMode, i ? 4 : 2);
            }
        if (!v_.liveInput() && playable(mode, delay, carrier) && l.keys.contains(x, y))
        {
            picker_ = -1;
            return selectSlot(slot_ < 0 ? 0 : -1);
        }
        startBank_ = activeBank_;
        if (slot_ >= 0 && l.pads.contains(x, y))
        {
            if (ui::keySlot(l.pads, 0).contains(x, y) || ui::keySlot(l.pads, 6).contains(x, y))
            {
                const int delta = ui::keySlot(l.pads, 0).contains(x, y) ? -12 : 12;
                base_ = std::clamp(base_ + delta, 24, slot_ ? 72 : 84);
                return navigate();
            }
            if (!robo)
                for (int i = 0; i < 5; ++i)
                    if (ui::keySlot(l.pads, i + 1).contains(x, y))
                        return selectSlot(i);
            if (slot_ && ui::muteNote(l.pads).contains(x, y))
                return press(notes[slot_], 0);
            const int offset = ui::hitKey(ui::piano(l.pads, slot_), x, y);
            if (offset < 0)
                return navigate();
            drag_ = Piano;
            xParam_ = notes[slot_];
            v_.editFromScreen(paramIndex(xParam_), base_ + offset, G::Begin);
            return true;
        }
        if (slot_ >= 0 || page_ == Pads)
        {
            if (l.strip(0).contains(x, y))
                return press(kHold, value(kHold) ? 0 : 1);
            if (delay && l.strip(2).contains(x, y))
                return press(kDelayVoice, value(kDelayVoice) ? 0 : 1);
            for (int i = 1; i < 4; ++i)
                if (l.strip(i).contains(x, y))
                {
                    drag_ = Slider;
                    xParam_ = stripParam(mode, i);
                }
            for (int i = 0; i < 2; ++i)
                if (ui::half(l.pads, i).contains(x, y))
                {
                    drag_ = i ? PadB : PadA;
                    xParam_ = control(bank(), 2 * i);
                    yParam_ = control(bank(), 2 * i + 1);
                }
        }
        else if (page_ == Knobs)
        {
            for (int i = 0; i < 7; ++i)
                if (l.bank(i).contains(x, y))
                {
                    bank_ = i;
                    return navigate();
                }
            for (int i = 0; i < 6; ++i)
                if (l.dial(i).contains(x, y))
                {
                    xParam_ = control(bank(), i);
                    startY_ = y;
                    startValue_ = value(xParam_);
                    drag_ = Dial;
                    break;
                }
        }
        else if (picker_ >= 0)
        {
            const bool car = picker_ == 1;
            picker_ = -1;
            for (int i = 0; i < 7; ++i)
                if (ui::choice(l.body, i, car).contains(x, y))
                    return press(car ? kCarSrc : kModSrc, i == 6 ? 0 : i + int(car));
            return navigate();
        }
        else
        {
            for (int i = 0; i < (voiceOnly ? 1 : 2); ++i)
                if (ui::half(l.sources, i).contains(x, y))
                {
                    picker_ = i;
                    return navigate();
                }
            if (l.action(3).contains(x, y))
                return press(kMix, 1);
            if (!voiceOnly)
            {
                if (l.action(0).contains(x, y))
                    return press(kCarSrc, carrier ? 0 : external_);
                if (l.action(1).contains(x, y))
                {
                    change(kModSrc, 1);
                    return press(kCarSrc, 3);
                }
                if (l.action(2).contains(x, y))
                {
                    const auto swap = [](int source) {
                        constexpr int opposite[] = {0, 2, 1, 3, 5, 4};
                        return opposite[source];
                    };
                    change(kModSrc, swap(mod));
                    if (carrier)
                        change(kCarSrc, swap(carrier - 1) + 1);
                    return navigate();
                }
            }
        }
    }
    if (drag_ == Idle)
        return false;
    const G g = phase == SIXTEEN_TOUCH_DOWN ? G::Begin : phase == SIXTEEN_TOUCH_UP ? G::End : G::None;
    const auto edit = [&](VocoderParam id, double position) {
        const ParamInfo& p = v_.param(paramIndex(id));
        v_.editFromScreen(paramIndex(id), p.min + std::clamp(position, 0.0, 1.0) * (p.max - p.min), g);
    };
    // Keep the captured IDs until release. An external change can replace the visible bank mid-gesture.
    if (drag_ != Button && activeBank_ != startBank_)
        endDrag();
    else if (drag_ == Dial)
    {
        const auto& p = v_.param(paramIndex(xParam_));
        const double distance = (double(startY_) - y) / std::max(1, l.knobs.h - 24);
        v_.editFromScreen(paramIndex(xParam_), startValue_ + distance * (p.max - p.min), g);
    }
    else if (drag_ == Piano)
    {
        const int offset = ui::hitKey(ui::piano(l.pads, slot_), x, y);
        if (slot_ < 0 || notes[slot_] != xParam_)
            endDrag();
        else
        {
            const double next = offset < 0 ? value(xParam_) : base_ + offset;
            if (g == G::End || next != value(xParam_))
                v_.editFromScreen(paramIndex(xParam_), next, g);
        }
    }
    else if (drag_ == Slider)
    {
        const auto bar = ui::rail(l.strip(xParam_ == kMix ? 3 : xParam_ == stripParam(mode, 1) ? 1 : 2));
        edit(xParam_, (double(x) - bar.x) / std::max(1, bar.w - 1));
    }
    else if (drag_ == PadA || drag_ == PadB)
    {
        const auto area = ui::padArea(ui::half(l.pads, drag_ == PadB));
        edit(xParam_, (double(x) - area.x) / (area.w - 1));
        edit(yParam_, 1.0 - (double(y) - area.y) / (area.h - 1));
    }
    if (phase == SIXTEEN_TOUCH_UP)
        drag_ = Idle;
    return true;
}

bool VocoderScreen::selectorTurn(int32_t delta)
{
    if (picker_ >= 0)
        return false;
    const bool delay = v_.value(paramIndex(kMode)) == 3 && v_.value(paramIndex(kRoboStyle)) == 1;
    const bool vocal = v_.value(paramIndex(kMode)) == kVocalistMode;
    const uint32_t i = paramIndex(vocal && !v_.liveInput() ? kNote : delay ? kDelay : kShift);
    const double now = v_.value(i);
    const double step = delta > 0 ? 1.0 : delta < 0 ? -1.0 : 0.0;
    const auto& p = v_.param(i);
    const double next = std::clamp(now + (delay ? step / 10 : step), p.min, p.max);
    if (next == now)
        return false;
    v_.editFromScreen(i, next, PluginBase::Gesture::Single);
    return true;
}

bool VocoderScreen::selectorPush()
{
    if (picker_ >= 0)
    {
        picker_ = -1;
        v_.screenChanged();
        return true;
    }
    const uint32_t i = paramIndex(kHold);
    const double next = v_.value(i) >= 0.5 ? 0.0 : 1.0;
    v_.editFromScreen(i, next, PluginBase::Gesture::Single);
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
}
uint32_t render2(const void* p, const sixteen_screen_surface_t* s, bool full, sixteen_screen_rect_t* dirty,
                 uint32_t max)
{
    Canvas c(s->pixels, s->width, s->height, s->stride);
    return screenOf(p).paint(c, full, dirty, max);
}
bool touch2(const void* p, int32_t phase, int32_t x, int32_t y)
{
    return screenOf(p).touch(phase, x, y);
}
bool turn2(const void* p, int32_t delta)
{
    return screenOf(p).selectorTurn(delta);
}
bool push2(const void* p)
{
    return screenOf(p).selectorPush();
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
