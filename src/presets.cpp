// SPDX-License-Identifier: MIT
//
// The bundled presets (SPEC 8, Presets). They live inside the .clap, so the preset-discovery provider declares one
// location of kind PLUGIN (no path), lists each preset with a load key, and names the plug-in it belongs to. The host
// passes the load key back to clap.preset-load (Vocoder::loadPreset). User presets are the host's business.
#include "plugins.h"
#include "vocoder.h"

#include <cstring>
#include <new>

namespace zilla
{

// Values in parameter-id order: Mod src, Carrier, Shift, Spread, Sharp, Mix, Attack, Release, Hold, Sibilance,
// Sib freq, Wave, Note, Fine, Cutoff, Resonance, Glide, Level, Drive, Tone, Gain, Tolerance, Hiss/Buzz,
// Balance, Note2, Note3, Note4, Note5 (0 = voice off; a MIDI note when set), Gate, Mode, Robo, Width, Delay (ms), Return,
// Delay voice (0 Planet, 1 Circuit), Future voice (0 Crystal, 1 Glass), Detail. Omitted values are zero.
// The tracks that feed the inputs (38 and 39) belong to the song, so no preset sets them.
// Keys are stored by hosts: keep them once released, even if you rename a preset.
const VocoderPreset kVocoderPresets[] = {
    {"vf11-11", "Eleven Bands",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 45, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 0, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 2, 0, 0, 6.8, 0.89}},
    {"clockwork", "Clockwork",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 45, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 0, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 4, 0, 0, 6.8, 0.89}},
    {"future-16", "Future 16",
     {0, 0, 0, 0.5, 0.5, 1, 0.38, 0.36, 0, 0.33, 0.52, 0, 43, 0, 0.95, 0.09, 0.05, -9, 0, 0.5, -2, 0, 1, 0, 0, 0, 0, 0, 0.18, 1, 0, 0.68, 6.8, 0.89}},
    {"boss-robot", "Fixed Robot",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 45, 0, 0.86, 0.18, 0.02, -9, 0, 0.5, 3, 0, 1, 0, 0, 0, 0, 0, 0.18, 3, 0, 0, 6.8, 0.89}},
    {"planet-rock", "Planet Rock",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.4, 0, 0.25, 0.52, 0, 45, 0, 0.86, 0.18, 0.02, -9, 0.05, 0.5, 1.5, 0, 1, 0, 0, 0, 0, 0, 0.18, 3, 1, 0, 6.8, 0.89}},
    {"orbital", "Orbital",
     {0, 0, 0, 0.5, 0.5, 1, 0.25, 0.24, 0, 0.25, 0.52, 0, 43, 4, 0.9, 0.16, 0.05, -9, 0.14, 0.45, 1, 0.08, 1, 0, 0, 0, 0, 0, 0.26, 2, 0, 0, 6.8, 0.89}},
    {"modular-choir", "Modular Choir",
     {0, 0, 0, 0.5, 0.5, 1, 0.45, 0.36, 0, 0.26, 0.52, 0, 46, 0, 0.84, 0.21, 0.13, -9, 0.14, 0.53, -1, 0.33, 1, 0, 53, 58, 62, 65, 0.18, 4, 0, 0.37, 6.8, 0.89}},
    {"night-express", "Night Express",
     {0, 0, 1, 0.5, 0.53, 1, 0.36, 0.33, 0, 0.31, 0.51, 0, 43, 0, 0.94, 0.1, 0.11, -11, 0, 0.5, 0, 0.19, 1, 0, 50, 53, 58, 62, 0.17, 1, 0, 0.84, 6.8, 0.89}},
    {"unit-one", "Unit One",
     {0, 0, -1, 0.5, 0.74, 1, 0.18, 0.17, 0, 0.32, 0.52, 0, 48, 0, 0.86, 0.18, 0.02, -9, 0.1, 0.5, 2, 0, 1, 0, 0, 0, 0, 0, 0.2, 3, 0, 0, 6.8, 0.89}},
    {"short-circuit", "Short Circuit",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.85, 0, 0.25, 0.17, 0, 45, 0, 0.86, 0.18, 0.02, -9, 0.08, 0.48, 2, 0, 1, 0, 0, 0, 0, 0, 0.18, 3, 1, 0.4, 7.06, 0.854, 1}},
    {"classic-16", "Classic 16",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 33, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 3, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"shortwave-77", "Shortwave 77",
     {0, 0, -0.5, 0.2, 0.66, 1, 0.28, 0.56, 0, 0.35, 0.5, 1, 38, -8, 0.82, 0.3, 0.04, -6, 0.2, 0.44, 2, 0.4, 1, -0.25, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"deep-oracle", "Deep Oracle",
     {0, 0, -4.5, 0.5, 0.46, 1, 0.5, 0.86, 0, 0.12, 0.52, 0, 31, 0, 0.78, 0.22, 0.08, -8, 0.06, 0.46, 1.5, 0.2, 1, -0.45, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"whisper-line", "Whisper Line",
     {0, 0, 0, 0.5, 0.42, 1, 0.55, 0.66, 0, 0.85, 0.45, 2, 38, 0, 0.82, 0.12, 0.05, -5, 0, 0.54, 4, 0.28, 1, 0.55, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"tape-choir", "Tape Choir",
     {0, 0, 2.5, 0.68, 0.45, 1, 0.52, 0.8, 0, 0.3, 0.54, 2, 33, 4, 0.86, 0.16, 0.1, -5, 0.08, 0.52, 2, 0.5, 1, 0.1, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"arcade-robot", "Arcade Robot",
     {0, 0, 0, 0.35, 0.62, 1, 0.22, 0.55, 0, 0.08, 0.52, 1, 36, 0, 0.8, 0.42, 0.02, -6, 0.15, 0.54, 2.5, 0.1, 1, 0.15, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"track-carrier", "Track Carrier",
     {1, 4, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 33, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 3, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"send-split", "Send Split",
     {1, 3, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 33, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 3, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"chorale-5", "Chorale 5",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.4, 0, 0.2, 0.52, 0, 48, 0, 0.86, 0.18, 0.12, -9, 0, 0.5, 3, 0.12, 1, 0, 52, 55, 60, 64, 0.18, 0, 0, 0, 6.8, 0.89}},
    {"low-circuit", "Low Circuit",
     {0, 0, -1, 0.52, 0.47, 1, 0.28, 0.27, 0, 0.28, 0.44, 0, 40, 0, 0.82, 0.22, 0.18, -9, 0.12, 0.49, 2, 0.18, 1, -0.15, 0, 0, 0, 0, 0.18, 0, 0, 0.26, 6.8, 0.89}},
    {"copper-choir", "Copper Choir",
     {0, 0, -0.5, 0.54, 0.43, 1, 0.37, 0.42, 0, 0.32, 0.48, 0, 41, -4, 0.87, 0.16, 0.22, -10, 0.08, 0.52, 3, 0.29, 1, -0.12, 48, 51, 55, 60, 0.18, 0, 0, 0.78, 6.8, 0.89}},
    {"glass-choir", "Glass Choir",
     {0, 0, 1.2, 0.59, 0.58, 1, 0.32, 0.43, 0, 0.42, 0.51, 0, 45, 0, 0.94, 0.11, 0.20, -10, 0, 0.48, 1, 0.19, 1, 0, 52, 55, 60, 64, 0.1, 1, 0, 0.9, 6.8, 0.89, 0, 1}},
    {"satellite", "Satellite",
     {0, 0, 0, 0.55, 0.56, 1, 0.18, 0.16, 0, 0.4, 0.48, 0, 43, 0, 0.92, 0.10, 0.12, -10, 0.02, 0.5, 0, 0.1, 1, 0, 50, 0, 0, 0, 0.14, 1, 0, 0.46, 6.8, 0.89}},
    {"servo", "Servo",
     {0, 0, -2.2, 0.5, 0.61, 1, 0.25, 0.15, 0, 0.35, 0.45, 0, 40, 0, 0.86, 0.18, 0.15, -9, 0.10, 0.48, 3, 0, 1, 0, 0, 0, 0, 0, 0.18, 3, 0, 0.32, 6.8, 0.89}},
    {"crystal-choir", "Crystal Choir",
     {0, 0, 1.2, 0.59, 0.58, 1, 0.32, 0.43, 0, 0.42, 0.51, 0, 45, 0, 0.94, 0.11, 0.20, -10, 0, 0.48, 1, 0.19, 1, 0, 52, 55, 60, 64, 0.1, 1, 0, 0.9, 6.8, 0.89}},
    {"after-hours", "After Hours",
     {0, 0, -0.9, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 57, 0, 0.86, 0.18, 0.040, -9, 0.22, 0.57, 0, 0, 1, 0, 0, 0, 0, 0, 0.16, 5, 0, 0, 6.8, 0.89}},
};
const uint32_t kVocoderPresetCount = sizeof kVocoderPresets / sizeof kVocoderPresets[0];

namespace
{
const clap_preset_discovery_provider_descriptor_t kProvider = {CLAP_VERSION_INIT, "com.hdslave.syllable-presets",
                                                               kDisplayName, "hdslave"};

struct Provider
{
    clap_preset_discovery_provider_t clap;
    const clap_preset_discovery_indexer_t* indexer;
};

bool providerInit(const clap_preset_discovery_provider_t* p)
{
    const auto* indexer = static_cast<Provider*>(p->provider_data)->indexer;
    const clap_preset_discovery_location_t location = {CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, kDisplayName,
                                                       CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr};
    return indexer->declare_location(indexer, &location);
}

void providerDestroy(const clap_preset_discovery_provider_t* p)
{
    delete static_cast<Provider*>(p->provider_data);
}

bool providerMetadata(const clap_preset_discovery_provider_t*, uint32_t kind, const char* location,
                      const clap_preset_discovery_metadata_receiver_t* receiver)
{
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN || location != nullptr)
        return false;
    const clap_universal_plugin_id_t plugin = {"clap", kVocoderDescriptor.id};
    for (uint32_t i = 0; i < kVocoderPresetCount; ++i)
    {
        if (! receiver->begin_preset(receiver, kVocoderPresets[i].name, kVocoderPresets[i].key))
            break; // the host wants no more
        receiver->add_plugin_id(receiver, &plugin);
        receiver->set_flags(receiver, CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT);
    }
    return true;
}

const void* providerExtension(const clap_preset_discovery_provider_t*, const char*)
{
    return nullptr;
}

uint32_t factoryCount(const clap_preset_discovery_factory_t*)
{
    return 1;
}

const clap_preset_discovery_provider_descriptor_t* factoryDescriptor(const clap_preset_discovery_factory_t*,
                                                                     uint32_t index)
{
    return index == 0 ? &kProvider : nullptr;
}

const clap_preset_discovery_provider_t* factoryCreate(const clap_preset_discovery_factory_t*,
                                                      const clap_preset_discovery_indexer_t* indexer, const char* id)
{
    if (! indexer || std::strcmp(id, kProvider.id) != 0)
        return nullptr;
    auto* p = new (std::nothrow) Provider{};
    if (! p)
        return nullptr;
    p->indexer = indexer;
    p->clap = {&kProvider, p, providerInit, providerDestroy, providerMetadata, providerExtension};
    return &p->clap;
}
} // namespace

const clap_preset_discovery_factory_t kPresetDiscoveryFactory = {factoryCount, factoryDescriptor, factoryCreate};

} // namespace zilla
