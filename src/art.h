// SPDX-License-Identifier: MIT
// The rendered artwork in art/panel.bin, baked by tools/art/bake.py and linked into the plug-in as it is.
#pragma once

#include <cstdint>

namespace zilla::art
{
constexpr int kVoices = 9;
constexpr int kWidth = 780, kHeight = 285; // the console, in two gray layers: neutral light, and the voice's glow
constexpr int kTubeWidth = 50, kTubeHeight = 50, kTubeCentre = 25; // the lit tube round one dial
constexpr int kRobotWidth = 186, kRobotHeight = 220;
constexpr int kCardWidth = 148, kCardHeight = 96;

const uint8_t* console();
const uint8_t* glow();
const uint8_t* tube();
const uint16_t* robot(int voice); // RGB565, as the SP-16 shows it
const uint16_t* card(int voice);
} // namespace zilla::art
