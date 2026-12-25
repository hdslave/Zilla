// SPDX-License-Identifier: MIT
#include "art.h"

#if defined(__APPLE__)
__asm__(".const\n.balign 16\n_zilla_panel_art:\n.incbin \"" ZILLA_ART "\"\n.text\n");
#else
__asm__(".pushsection .rodata\n.balign 16\nzilla_panel_art:\n.incbin \"" ZILLA_ART "\"\n.popsection\n");
#endif
extern "C" __attribute__((visibility("hidden"))) const unsigned char zilla_panel_art[];

namespace zilla::art
{
namespace
{
constexpr int kPlane = kWidth * kHeight, kRobots = 2 * kPlane + kTubeWidth * kTubeHeight;
constexpr int kRobotBytes = 2 * kRobotWidth * kRobotHeight, kCardBytes = 2 * kCardWidth * kCardHeight;
static_assert(kRobots % 2 == 0, "16-bit pixels start on an even byte");
const uint16_t* pixels(int offset)
{
    return reinterpret_cast<const uint16_t*>(zilla_panel_art + offset);
}
} // namespace

const uint8_t* console() { return zilla_panel_art; }
const uint8_t* glow() { return zilla_panel_art + kPlane; }
const uint8_t* tube() { return zilla_panel_art + 2 * kPlane; }
const uint16_t* robot(int voice) { return pixels(kRobots + voice * kRobotBytes); }
const uint16_t* card(int voice) { return pixels(kRobots + kVoices * kRobotBytes + voice * kCardBytes); }
} // namespace zilla::art
