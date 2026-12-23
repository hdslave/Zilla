// SPDX-License-Identifier: MIT
//
// What the entry point (entry.cpp) needs from the plug-in in this file.
#pragma once

#include <clap/clap.h>

namespace zilla
{

inline constexpr char kDisplayName[] = "Zilla";
extern const clap_plugin_descriptor_t kVocoderDescriptor;
const clap_plugin_t* createVocoder(const clap_host_t* host);

// The bundled presets (presets.cpp), found by hosts through clap_entry.get_factory (SPEC 8, Presets).
extern const clap_preset_discovery_factory_t kPresetDiscoveryFactory;

} // namespace zilla
