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
// A warm, late-1970s bench look: dark brown ground, cream ink and one amber accent.
constexpr uint32_t kGround = 0xFF15120F, kPanel = 0xFF211B16, kGrid = 0xFF3A2F24, kInk = 0xFFF2E8D5,
                   kDim = 0xFFA8967B, kAccent = 0xFFF0A53C, kHot = 0xFFFFD27A, kUnlit = 0xFF2B231B;
constexpr int kText = 2; // the font's base scale at the full 780 x 285 canvas

Rect padArea(const Rect& r)
{
    return {r.x + 10, r.y + 26, std::max(4, r.w - 20), std::max(4, r.h - 26 - 24)};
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
    width_ = width;
    height_ = height;
    const int gap = std::max(4, std::min(10, std::min(width, height) / 28));
    const int leftW = std::max(8, (width - 3 * gap) * 54 / 100);
    const int xR = 2 * gap + leftW;
    const int rightW = std::max(8, width - gap - xR);
    const int formH = std::max(8, (height - 3 * gap) * 48 / 100);
    rect_[kFormant] = {gap, gap, leftW, formH};
    const int respY = 2 * gap + formH;
    rect_[kResponse] = {gap, respY, leftW, std::max(8, height - gap - respY)};
    const int bandsH = std::max(8, (height - 3 * gap) * 72 / 100);
    rect_[kBands] = {xR, gap, rightW, bandsH};
    const int infoY = 2 * gap + bandsH;
    rect_[kInfo] = {xR, infoY, rightW, std::max(8, height - gap - infoY)};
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
    if (drag_ == kFormantDrag)
    {
        v_.editFromScreen(paramIndex(kShift), v_.value(paramIndex(kShift)), G::End);
        v_.editFromScreen(paramIndex(kSharp), v_.value(paramIndex(kSharp)), G::End);
    }
    else if (drag_ == kResponseDrag)
    {
        v_.editFromScreen(paramIndex(kAttack), v_.value(paramIndex(kAttack)), G::End);
        v_.editFromScreen(paramIndex(kRelease), v_.value(paramIndex(kRelease)), G::End);
    }
    drag_ = kNoDrag;
}

bool VocoderScreen::differs(Panel panel, const View& a, const View& b) const
{
    auto same = [&](VocoderParam id) { return a.v[paramIndex(id)] == b.v[paramIndex(id)]; };
    switch (panel)
    {
    case kFormant: return ! same(kShift) || ! same(kSharp) || a.dragFormant != b.dragFormant;
    case kResponse: return ! same(kAttack) || ! same(kRelease) || a.dragResponse != b.dragResponse;
    case kBands: return std::memcmp(a.level, b.level, sizeof a.level) != 0;
    case kInfo:
        return ! same(kModSrc) || ! same(kCarSrc) || ! same(kHold) ||
               percentInt(a.v[paramIndex(kMix)]) != percentInt(b.v[paramIndex(kMix)]) ||
               percentInt(a.v[paramIndex(kTolerance)]) != percentInt(b.v[paramIndex(kTolerance)]);
    default: return false;
    }
}

uint32_t VocoderScreen::paint(Canvas& c, bool full, sixteen_screen_rect_t* dirty, uint32_t maxDirty)
{
    v_.screenRendered(); // from here on, a change asks for a new render
    if (maxDirty == 0)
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
    const int ts = c.width() >= 620 ? kText : 1;
    char a[40], b[40], line[96], line2[48];
    c.fill(r, kPanel);
    switch (panel)
    {
    case kFormant:
    case kResponse:
    {
        const bool formant = panel == kFormant;
        const Rect area = padArea(r);
        c.text(r.x + 10, r.y + 8, formant ? "FORMANT" : "RESPONSE", ts, kDim);
        for (int k = 1; k < 4; ++k)
        {
            c.fill({area.x + area.w * k / 4, area.y, 1, area.h}, kGrid);
            c.fill({area.x, area.y + area.h * k / 4, area.w, 1}, kGrid);
        }
        c.outline(area, kGrid, 1);
        const double xv = formant ? (v.v[paramIndex(kShift)] + 12.0) / 24.0 : v.v[paramIndex(kAttack)];
        const double yv = formant ? v.v[paramIndex(kSharp)] : v.v[paramIndex(kRelease)];
        const int px = area.x + static_cast<int>(std::min(1.0, std::max(0.0, xv)) * (area.w - 1));
        const int py = area.y + static_cast<int>((1.0 - std::min(1.0, std::max(0.0, yv))) * (area.h - 1));
        if ((formant && v.dragFormant) || (! formant && v.dragResponse))
            c.disc(px, py, 14, kInk);
        c.disc(px, py, 9, kAccent);
        paramText(v_, paramIndex(formant ? kShift : kAttack), a, sizeof a);
        paramText(v_, paramIndex(formant ? kSharp : kRelease), b, sizeof b);
        std::snprintf(line, sizeof line, formant ? "SHIFT %s   SHARP %s" : "ATT %s   REL %s", a, b);
        c.text(r.x + 10, r.y + r.h - (7 * ts + 8), line, ts, kInk);
        break;
    }
    case kBands:
    {
        c.text(r.x + 10, r.y + 8, "BANDS", ts, kDim);
        const Rect inner = {r.x + 10, r.y + 26, std::max(4, r.w - 20), std::max(4, r.h - 26 - 10)};
        const int slot = inner.w / 16;
        const int barW = std::max(1, slot - 2);
        for (int i = 0; i < 16; ++i)
        {
            const int x = inner.x + i * slot;
            c.fill({x, inner.y, barW, inner.h}, kUnlit);
            const int lv = v.level[i];
            const int litH = (lv * inner.h + 127) / 255;
            if (litH > 0)
                c.fill({x, inner.y + inner.h - litH, barW, litH}, lv > 205 ? kHot : kAccent);
        }
        break;
    }
    case kInfo:
    {
        paramText(v_, paramIndex(kModSrc), a, sizeof a);
        paramText(v_, paramIndex(kCarSrc), b, sizeof b);
        std::snprintf(line, sizeof line, "MOD %s  CAR %s", a, b);
        c.text(r.x + 10, r.y + 8, line, ts, kInk);
        paramText(v_, paramIndex(kHold), b, sizeof b);
        std::snprintf(line, sizeof line, "MIX %d%% HOLD %s TOL %d%%", percentInt(v.v[paramIndex(kMix)]), b,
                      percentInt(v.v[paramIndex(kTolerance)]));
        c.text(r.x + 10, r.y + 8 + 7 * ts + 6, line, ts, kDim);
        paramText(v_, paramIndex(kMode), a, sizeof a);
        paramText(v_, paramIndex(kRoboStyle), b, sizeof b);
        const bool robo = v.v[paramIndex(kMode)] > 2.5;
        std::snprintf(line2, sizeof line2, robo ? "MODE ROBO - %s" : "MODE %s", robo ? b : a);
        c.text(r.x + 10, r.y + 8 + 2 * (7 * ts + 6), line2, ts, kDim);
        c.text(r.x + 10, r.y + 8 + 3 * (7 * ts + 6), "KNOB SHIFT - PUSH HOLD", ts, kDim);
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
    if (phase == SIXTEEN_TOUCH_DOWN)
    {
        if (rect_[kFormant].contains(x, y))
            drag_ = kFormantDrag;
        else if (rect_[kResponse].contains(x, y))
            drag_ = kResponseDrag;
        else
            return false;
    }
    else if (drag_ == kNoDrag)
        return false;
    double xv, yv;
    padValues(x, y, xv, yv);
    const G g = phase == SIXTEEN_TOUCH_DOWN ? G::Begin : phase == SIXTEEN_TOUCH_UP ? G::End : G::None;
    if (drag_ == kFormantDrag)
    {
        v_.editFromScreen(paramIndex(kShift), -12.0 + 24.0 * xv, g);
        v_.editFromScreen(paramIndex(kSharp), yv, g);
    }
    else
    {
        v_.editFromScreen(paramIndex(kAttack), xv, g);
        v_.editFromScreen(paramIndex(kRelease), yv, g);
    }
    if (phase == SIXTEEN_TOUCH_UP)
        drag_ = kNoDrag;
    return true;
}

bool VocoderScreen::selectorTurn(int32_t delta)
{
    const uint32_t i = paramIndex(kShift);
    const double now = v_.value(i);
    const double step = delta > 0 ? 1.0 : delta < 0 ? -1.0 : 0.0;
    const double next = std::min(12.0, std::max(-12.0, now + step));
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
