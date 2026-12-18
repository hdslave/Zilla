// SPDX-License-Identifier: MIT
//
// The bundled presets (SPEC 8, Presets). They live inside the .clap, so the preset-discovery provider declares one
// location of kind PLUGIN (no path), lists each preset with a load key, and names the plug-in it belongs to. The host
// passes the load key back to clap.preset-load (Vocoder::loadPreset). User presets are the host's business.
#include "plugins.h"
#include "vocoder.h"

#include <cstring>
#include <new>

namespace syl
{

// Values in parameter-id order: Mod src, Carrier, Shift, Spread, Sharp, Mix, Attack, Release, Hold, Sibilance,
// Sib freq, Wave, Note, Fine, Cutoff, Resonance, Glide, Level, Drive, Tone, Gain, Tolerance, Hiss/Buzz,
// Balance, Note2, Note3, Note4, Note5 (0 = voice off; a MIDI note when set).
// Keys are stored by hosts: keep them once released, even if you rename a preset.
const VocoderPreset kVocoderPresets[] = {
    {"classic-16", "Classic 16",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 33, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 3, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 0, 0}},
    {"shortwave-77", "Shortwave 77",
     {0, 0, -0.5, 0.2, 0.66, 1, 0.28, 0.56, 0, 0.35, 0.5, 1, 38, -8, 0.82, 0.3, 0.04, -6, 0.2, 0.44, 2, 0.4, 1, -0.25, 0, 0, 0, 0, 0.18, 0, 0}},
    {"deep-oracle", "Deep Oracle",
     {0, 0, -4.5, 0.5, 0.46, 1, 0.5, 0.86, 0, 0.12, 0.52, 0, 31, 0, 0.78, 0.22, 0.08, -8, 0.06, 0.46, 1.5, 0.2, 1, -0.45, 0, 0, 0, 0, 0.18, 0, 0}},
    {"whisper-line", "Whisper Line",
     {0, 0, 0, 0.5, 0.42, 1, 0.55, 0.66, 0, 0.85, 0.45, 2, 38, 0, 0.82, 0.12, 0.05, -5, 0, 0.54, 4, 0.28, 1, 0.55, 0, 0, 0, 0, 0.18, 0, 0}},
    {"tape-choir", "Tape Choir",
     {0, 0, 2.5, 0.68, 0.45, 1, 0.52, 0.8, 0, 0.3, 0.54, 2, 33, 4, 0.86, 0.16, 0.1, -5, 0.08, 0.52, 2, 0.5, 1, 0.1, 0, 0, 0, 0, 0.18, 0, 0}},
    {"arcade-robot", "Arcade Robot",
     {0, 0, 0, 0.35, 0.62, 1, 0.22, 0.55, 0, 0.08, 0.52, 1, 36, 0, 0.8, 0.42, 0.02, -6, 0.15, 0.54, 2.5, 0.1, 1, 0.15, 0, 0, 0, 0, 0.18, 0, 0}},
    {"track-carrier", "Track Carrier",
     {1, 4, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 33, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 3, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 0, 0}},
    {"send-split", "Send Split",
     {1, 3, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 33, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 3, 0.12, 1, 0, 0, 0, 0, 0, 0.18, 0, 0}},
    {"future-16", "Future 16",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.4, 0.52, 0, 33, 0, 0.86, 0.18, 0.05, -9, 0, 0.5, 0, 0, 1, 0, 0, 0, 0, 0, 0.18, 1, 0}},
    {"vf11-11", "VF11 Eleven",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.4, 0.52, 0, 47, 0, 0.42, 0.05, 0.02, -9, 0, 0.30, 0, 0, 1, 0, 0, 0, 0, 0, 0.22, 2, 0}},
    {"boss-robot", "Boss Robot",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.23, 0, 0.25, 0.52, 0, 45, 0, 0.86, 0.18, 0.02, -9, 0, 0.5, 3, 0, 1, 0, 0, 0, 0, 0, 0.18, 3, 0}},
    {"planet-rock", "Planet Rock",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.4, 0, 0.25, 0.52, 0, 45, 0, 0.86, 0.18, 0.02, -9, 0, 0.5, 3, 0, 1, 0, 0, 0, 0, 0, 0.18, 3, 1}},
    {"chorale-5", "Chorale 5",
     {0, 0, 0, 0.5, 0.5, 1, 0.46, 0.4, 0, 0.2, 0.52, 0, 48, 0, 0.86, 0.18, 0.12, -9, 0, 0.5, 3, 0.12, 1, 0, 52, 55, 60, 64, 0.18, 0, 0}},
};
const uint32_t kVocoderPresetCount = sizeof kVocoderPresets / sizeof kVocoderPresets[0];

namespace
{
const clap_preset_discovery_provider_descriptor_t kProvider = {CLAP_VERSION_INIT, "com.hdslave.syllable-presets",
                                                               "Syllable presets", "hdslave"};

struct Provider
{
    clap_preset_discovery_provider_t clap;
    const clap_preset_discovery_indexer_t* indexer;
};

bool providerInit(const clap_preset_discovery_provider_t* p)
{
    const auto* indexer = static_cast<Provider*>(p->provider_data)->indexer;
    const clap_preset_discovery_location_t location = {CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Syllable",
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
    const clap_universal_plugin_id_t syl = {"clap", kVocoderDescriptor.id};
    for (uint32_t i = 0; i < kVocoderPresetCount; ++i)
    {
        if (! receiver->begin_preset(receiver, kVocoderPresets[i].name, kVocoderPresets[i].key))
            break; // the host wants no more
        receiver->add_plugin_id(receiver, &syl);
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

} // namespace syl
