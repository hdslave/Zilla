// SPDX-License-Identifier: MIT
//
// Syllable's page on the SP-16 screen: two touch pads on the left (formant shift and sharpness; response times),
// the sixteen live band meters on the right, and a routing / status panel under them. render compares what each
// panel shows with the current values and repaints only the panels that changed, each clipped to its own rectangle,
// which it then reports as dirty (SPEC 9, The plug-in's screen).
#include "vocoder.h"
#include "units.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace syl
{

namespace
{
constexpr uint32_t kGround = 0xFF0D1013, kPanel = 0xFF1D2228, kGrid = 0xFF343C43,
                   kInk = 0xFFF9F4E7, kDim = 0xFFADB6BD;
constexpr uint32_t kColour[] = {0xFFFFAD46, 0xFF49E3DE, 0xFFF6CF51, 0xFFFF7D69, 0xFFFF994C};
constexpr const char* kModes[] = {"RETRO", "FUTURE", "ROBO"};

Rect padArea(const Rect& r)
{
    return {r.x + 9, r.y + 29, std::max(4, r.w - 18), std::max(4, r.h - 38)};
}

Rect tab(const Rect& r, int i)
{
    const int w = r.w * 74 / 300;
    return {r.x + r.w - (3 - i) * w + 2, r.y, w - 2, r.h};
}

Rect delayVoiceButton(const Rect& r)
{
    const int w = r.w * 2 / 5, h = std::clamp(r.h / 5, 19, 32);
    return {r.x + r.w - w - 7, r.y + r.h - h - 4, w, h};
}

void centre(Canvas& c, Rect r, const char* label, int size, uint32_t colour)
{
    const int width = (6 * static_cast<int>(std::strlen(label)) - 1) * size;
    c.text(r.x + (r.w - width) / 2, r.y + (r.h - 7 * size) / 2, label, size, colour);
}

void paramText(const Vocoder& v, uint32_t index, char* out, uint32_t size)
{
    const ParamInfo& p = v.param(index);
    if (p.toText)
        p.toText(v.value(index), out, size);
    else
        std::snprintf(out, size, "%g", v.value(index));
}

int percentInt(double v)
{
    int p = static_cast<int>(v * 100.0 + 0.5);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}
} // namespace

void VocoderScreen::open(int width, int height)
{
    endDrag();
    width_ = width;
    height_ = height;
    const int g = std::clamp(height / 35, 3, 8);
    const int h = std::max(8, height * 15 / 100);
    const int top = h + 2*g;
    const int split = (width - 3*g) * 54 / 100;
    const int right = split + 2*g, w = width - right - g;
    const int pad = (height - top - 2*g) / 2;
    rect_[kModeStrip] = {g, g, width - 2*g, h};
    rect_[kFormant] = {g, top, split, pad};
    rect_[kResponse] = {g, top + pad + g, split, height - top - pad - 2*g};
    rect_[kBands] = {right, top, w, height - top - h - 2*g};
    rect_[kInfo] = {right, height - h - g, w, h};
    valid_ = false;
    drag_ = kNoDrag; // a new canvas: the pads are somewhere else now
    v_.screenOpened(); // the first render after on_open is forced full, and requests are unblocked
}

void VocoderScreen::close()
{
    endDrag();
    v_.screenClosed();
}

void VocoderScreen::endDrag()
{
    // A drag ends with its gestures also when the page closes or the canvas changes under the finger: after
    // on_close no touch UP arrives (SPEC 9.7).
    if (drag_ == kNoDrag)
        return;
    using G = PluginBase::Gesture;
    if (drag_ == kWidthDrag || drag_ == kFormantDrag || drag_ == kResponseDrag)
    {
        v_.editFromScreen(paramIndex(xParam_), v_.value(paramIndex(xParam_)), G::End);
        if (drag_ != kWidthDrag)
            v_.editFromScreen(paramIndex(yParam_), v_.value(paramIndex(yParam_)), G::End);
    }
    drag_ = kNoDrag;
}

bool VocoderScreen::differs(Panel panel, const View& a, const View& b) const
{
    auto same = [&](VocoderParam id) { return a.v[paramIndex(id)] == b.v[paramIndex(id)]; };
    if (!same(kMode) || !same(kRoboStyle))
        return true;
    switch (panel)
    {
    case kModeStrip: return false;
    case kFormant: return !same(kShift) || !same(kSharp) || !same(kDelay) || !same(kReturn) ||
                          a.dragFormant != b.dragFormant;
    case kResponse: return !same(kAttack) || !same(kRelease) || !same(kTone) || !same(kDrive) ||
                           a.dragResponse != b.dragResponse;
    case kBands: return !same(kModSrc) || !same(kCarSrc) || !same(kNote) || !same(kMix) || !same(kDelayVoice) ||
                        !same(kFutureVoice) || std::memcmp(a.level, b.level, sizeof a.level) != 0;
    case kInfo: return !same(kHold) || !same(kWidth);
    default: return false;
    }
}

uint32_t VocoderScreen::paint(Canvas& c, bool full, sixteen_screen_rect_t* dirty, uint32_t maxDirty)
{
    v_.screenRendered(); // from here on, a change asks for a new render
    if (!dirty || maxDirty == 0)
    {
        // No room to report a rectangle: paint nothing, so that no pixel changes unreported.
        if (full)
            valid_ = false;
        return 0;
    }
    if (c.width() != width_ || c.height() != height_)
        open(c.width(), c.height());
    View now{};
    for (uint32_t i = 0; i < kParamCount; ++i)
        now.v[i] = v_.value(i);
    for (uint32_t i = 0; i < Vocoder::kBands; ++i)
        now.level[i] = v_.bandLevel(i);
    now.dragFormant = drag_ == kFormantDrag;
    now.dragResponse = drag_ == kResponseDrag;

    full = full || ! valid_;
    Rect painted[kPanels];
    uint32_t count = 0;
    if (full)
    {
        c.setClip({0, 0, c.width(), c.height()});
        c.fill({0, 0, c.width(), c.height()}, kGround);
    }
    for (int p = 0; p < kPanels; ++p)
    {
        const auto panel = static_cast<Panel>(p);
        if (! full && ! differs(panel, now, shown_))
            continue;
        const Rect r = rect_[p].intersect({0, 0, c.width(), c.height()});
        if (r.empty())
            continue;
        c.setClip(r); // this panel cannot paint outside its own rectangle
        draw(c, panel, now);
        painted[count++] = r;
    }
    shown_ = now;
    valid_ = true;

    auto out = [&](const Rect& r) {
        return sixteen_screen_rect_t{static_cast<int16_t>(r.x), static_cast<int16_t>(r.y),
                                     static_cast<uint16_t>(r.w), static_cast<uint16_t>(r.h)};
    };
    if (full)
    {
        dirty[0] = out({0, 0, c.width(), c.height()});
        return 1;
    }
    if (count > maxDirty)
    {
        Rect all;
        for (uint32_t i = 0; i < count; ++i)
            all = all.unite(painted[i]);
        dirty[0] = out(all);
        return 1;
    }
    for (uint32_t i = 0; i < count; ++i)
        dirty[i] = out(painted[i]);
    return count;
}

void VocoderScreen::draw(Canvas& c, Panel panel, const View& v)
{
    const Rect r = rect_[panel];
    const int ts = c.width() >= 670 && c.height() >= 205 ? 2 : 1;
    const auto value = [&](VocoderParam p) { return v.v[paramIndex(p)]; };
    const int mode = static_cast<int>(value(kMode));
    const uint32_t accent = kColour[mode];
    const bool retro = mode == 0 || mode == 2 || mode == 4;
    const int family = retro ? 0 : mode == 1 ? 1 : 2;
    if (mode == 2 || mode == 4)
        retroChoice_ = mode;
    const bool robo = mode == 3, delay = robo && value(kRoboStyle) > 0;
    char a[32], b[32], line[80];
    c.fill(r, kPanel);
    switch (panel)
    {
    case kModeStrip:
    {
        c.fill(r, kGround);
        const int mid = r.y + r.h / 2;
        for (int i = 0; i < 5; ++i)
        {
            constexpr int heights[] = {4, 10, 15, 8, 4};
            const int h = heights[i] * ts / 2;
            c.fill({r.x + 3 + i * 3 * ts, mid - h, ts * 2, h * 2}, accent);
        }
        const int size = r.w >= 710 ? 3 : (r.w >= 500 ? 2 : 1);
        c.text(r.x + 20 * ts, mid - 7 * size / 2, "SYLLABLE", size, kInk);
        for (int i = 0; i < 3; ++i)
        {
            const auto t = tab(r, i);
            c.fill(t, family == i ? accent : kPanel);
            centre(c, t, kModes[i], ts, family == i ? kGround : kDim);
        }
        break;
    }
    case kFormant:
    case kResponse:
    {
        const bool upper = panel == kFormant;
        const auto xId = delay ? (upper ? kDelay : kTone) : (upper ? kShift : kAttack);
        const auto yId = delay ? (upper ? kReturn : kDrive) : (upper ? kSharp : kRelease);
        const double xv = xId == kShift ? (value(xId) + 12) / 24 : xId == kDelay ? (value(xId) - 4) / 18 : value(xId);
        const double yv = yId == kReturn ? (value(yId) - 0.48) / 0.44 : value(yId);
        const char* xName = delay ? (upper ? "DELAY" : "TONE") : (upper ? "SHIFT" : "ATTACK");
        const char* yName = delay ? (upper ? "RETURN" : "DRIVE") : (upper ? "SHARP" : "RELEASE");
        paramText(v_, paramIndex(xId), a, sizeof a);
        paramText(v_, paramIndex(yId), b, sizeof b);
        if (delay && upper)
        {
            std::snprintf(a, sizeof a, "%.1f MS", 4 + 18 * xv);
            std::snprintf(b, sizeof b, "%.0f %%", 48 + 44 * yv);
        }
        int x = c.text(r.x + 10, r.y + 8, xName, ts, kDim);
        c.text(x + 6, r.y + 8, a, ts, kInk);
        x = c.text(r.x + r.w / 2, r.y + 8, yName, ts, kDim);
        c.text(x + 6, r.y + 8, b, ts, kInk);
        const Rect area = padArea(r);
        c.fill(area, kGround);
        const int px = area.x + static_cast<int>(xv * (area.w - 1));
        const int py = area.y + static_cast<int>((1 - yv) * (area.h - 1));
        c.setClip(area.intersect(r).intersect({0, 0, c.width(), c.height()}));
        for (int k = 1; k < 12; ++k)
            c.fill({area.x + area.w * k / 12, area.y, 1, area.h}, k % 3 ? kPanel : kGrid);
        for (int k = 1; k < 4; ++k)
            c.fill({area.x, area.y + area.h * k / 4, area.w, 1}, kGrid);
        c.line(px, area.y, px, area.y + area.h, accent, 1);
        c.line(area.x, py, area.x + area.w, py, accent, 1);
        c.setClip(r.intersect({0, 0, c.width(), c.height()}));
        c.disc(px, py, upper ? (v.dragFormant ? 12 : 9) : (v.dragResponse ? 12 : 9), kInk);
        c.disc(px, py, 7, kGround);
        c.disc(px, py, 4, accent);
        break;
    }
    case kBands:
    {
        int top = r.y + 9;
        for (int i = 0; i < 2; ++i)
        {
            const Rect t{r.x + 7 + i * (r.w - 12) / 2, top - 2, (r.w - 16) / 2, r.h / 4};
            const bool selected = retro ? mode == (i ? 4 : 2) : robo ? delay == (i == 1) :
                                  (value(kFutureVoice) > 0) == (i == 0);
            const char* label = retro ? (i ? "MOOG 907" : "MAM VF-11") :
                                robo ? (i ? "LEXICON 41" : "BOSS VT-1") : (i ? "CRYSTAL" : "GLASS");
            c.fill(t, selected ? accent : kGround);
            centre(c, t, label, ts, selected ? kGround : kInk);
        }
        top += r.h / 4 + 6;
        const Rect voiceButton = delayVoiceButton(r);
        const int bot = delay ? voiceButton.y - 3 : r.y + r.h - 7 * ts - 17;
        const int bands = mode == 2 ? 11 : mode == 4 ? 10 : 16;
        for (int i = 0; i < bands; ++i)
        {
            const int x = r.x + 10 + i * (r.w - 18) / bands;
            const int w = std::max(1, (r.w - 18) / bands - 3);
            const int count = std::max(1, (bot - top) / 6);
            const int lit = (v.level[i] * count + 127) / 255;
            for (int k = 0; k < count; ++k)
                c.fill({x, bot - (k + 1) * 6, w, 4}, k >= lit ? kGrid : (k + 1 == lit ? kInk : accent));
        }
        paramText(v_, paramIndex(kModSrc), a, sizeof a);
        if (delay)
        {
            c.text(r.x + 10, voiceButton.y + (voiceButton.h - 7 * ts) / 2, a, ts, kInk);
            c.fill(voiceButton, kGrid);
            centre(c, voiceButton, value(kDelayVoice) > 0 ? "CIRCUIT" : "PLANET", ts, accent);
            break;
        }
        paramText(v_, paramIndex(robo ? kNote : kCarSrc), b, sizeof b);
        std::snprintf(line, sizeof line, "%s  >  %s", a, b);
        c.text(r.x + 10, bot + 7, line, ts, kInk);
        if (mode == 0)
            c.text(r.x + r.w - 65 * ts, bot + 7, "CLASSIC 16", ts, accent);
        if (mode == 1)
        {
            const int used = 6 * ts * std::strlen(line);
            std::snprintf(line, sizeof line, "MIX %d%%", percentInt(value(kMix)));
            const int label = 6 * ts * std::strlen(line);
            if (r.w >= used + label + 26)
                c.text(r.x + r.w - 10 - label, bot + 7, line, ts, accent);
        }
        break;
    }
    case kInfo:
    {
        const bool hold = value(kHold) > 0;
        const Rect button{r.x, r.y, r.w / 3, r.h};
        c.fill(button, hold ? accent : kGrid);
        centre(c, button, "HOLD", ts, hold ? kGround : kInk);
        const Rect width{r.x + r.w/3 + 3, r.y, r.w - r.w/3 - 3, r.h};
        c.fill({width.x, width.y + width.h - 4, static_cast<int>(width.w * value(kWidth)), 4}, accent);
        std::snprintf(line, sizeof line, "WIDTH  %d%%", percentInt(value(kWidth)));
        centre(c, width, line, ts, kInk);
        break;
    }
    default: break;
    }
}

void VocoderScreen::padValues(int32_t x, int32_t y, double& xValue, double& yValue) const
{
    const Rect area = padArea(rect_[drag_ == kFormantDrag ? kFormant : kResponse]);
    xValue = std::min(1.0, std::max(0.0, double(x - area.x) / std::max(1, area.w - 1)));
    yValue = std::min(1.0, std::max(0.0, 1.0 - double(y - area.y) / std::max(1, area.h - 1)));
}

bool VocoderScreen::touch(int32_t phase, int32_t x, int32_t y)
{
    using G = PluginBase::Gesture;
    const bool delay = v_.value(paramIndex(kMode)) == 3 && v_.value(paramIndex(kRoboStyle)) == 1;
    const auto& info = rect_[kInfo];
    if (phase == SIXTEEN_TOUCH_DOWN)
    {
        endDrag();
        const auto& bands = rect_[kBands];
        const int mode = static_cast<int>(v_.value(paramIndex(kMode)));
        if (mode == 2 || mode == 4)
            retroChoice_ = mode;
        for (int i = 0; i < 3; ++i)
            if (tab(rect_[kModeStrip], i).contains(x, y))
            {
                v_.editFromScreen(paramIndex(kMode), i == 0 ? retroChoice_ : i == 1 ? 1 : 3, G::Single);
                drag_ = kButton;
                return true;
            }
        if (bands.contains(x, y) && y < bands.y + 10 + bands.h / 4)
        {
            const bool right = x >= bands.x + bands.w / 2;
            if (mode == 1)
                v_.editFromScreen(paramIndex(kFutureVoice), right ? 0 : 1, G::Single);
            else if (mode == 3)
                v_.editFromScreen(paramIndex(kRoboStyle), right ? 1 : 0, G::Single);
            else
            {
                retroChoice_ = right ? 4 : 2;
                v_.editFromScreen(paramIndex(kMode), retroChoice_, G::Single);
            }
            drag_ = kButton;
            return true;
        }
        if (delay && delayVoiceButton(bands).contains(x, y))
        {
            v_.editFromScreen(paramIndex(kDelayVoice), v_.value(paramIndex(kDelayVoice)) > 0 ? 0 : 1, G::Single);
            drag_ = kButton;
            return true;
        }
        if (info.contains(x, y))
        {
            if (x < info.x + info.w / 3)
            {
                drag_ = kButton;
                return selectorPush();
            }
            drag_ = kWidthDrag;
            xParam_ = kWidth;
        }
        else if (rect_[kFormant].contains(x, y))
        {
            drag_ = kFormantDrag;
            xParam_ = delay ? kDelay : kShift;
            yParam_ = delay ? kReturn : kSharp;
        }
        else if (rect_[kResponse].contains(x, y))
        {
            drag_ = kResponseDrag;
            xParam_ = delay ? kTone : kAttack;
            yParam_ = delay ? kDrive : kRelease;
        }
        else
            return false;
    }
    if (drag_ == kNoDrag)
        return false;
    const G g = phase == SIXTEEN_TOUCH_DOWN ? G::Begin : phase == SIXTEEN_TOUCH_UP ? G::End : G::None;
    if (drag_ == kWidthDrag)
    {
        const int start = info.x + info.w / 3 + 4;
        const double val = double(x - start) / std::max(1, info.x + info.w - 2 - start);
        v_.editFromScreen(paramIndex(kWidth), std::clamp(val, 0.0, 1.0), g);
    }
    else if (drag_ != kButton)
    {
        double xv, yv;
        padValues(x, y, xv, yv);
        v_.editFromScreen(paramIndex(xParam_), xParam_ == kShift ? -12 + 24*xv : xParam_ == kDelay ? 4 + 18*xv : xv, g);
        v_.editFromScreen(paramIndex(yParam_), yParam_ == kReturn ? 0.48 + 0.44*yv : yv, g);
    }
    if (phase == SIXTEEN_TOUCH_UP)
        drag_ = kNoDrag;
    return true;
}

bool VocoderScreen::selectorTurn(int32_t delta)
{
    const bool delay = v_.value(paramIndex(kMode)) == 3 && v_.value(paramIndex(kRoboStyle)) == 1;
    const uint32_t i = paramIndex(delay ? kDelay : kShift);
    const double now = v_.value(i);
    const double step = delta > 0 ? 1.0 : delta < 0 ? -1.0 : 0.0;
    const double next = delay ? std::clamp(now + step / 10, 4.0, 22.0) : std::clamp(now + step, -12.0, 12.0);
    if (next == now)
        return false;
    v_.editFromScreen(i, next, PluginBase::Gesture::Single);
    return true;
}

bool VocoderScreen::selectorPush()
{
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

// knobs is null: a version 1 host then pages through the parameters six at a time in their order (SPEC 6.3).
const sixteen_plugin_screen_v1_t VocoderScreen::kVersion1 = {open1, close2, render1, touch2, turn2, nullptr, nullptr};

} // namespace syl
