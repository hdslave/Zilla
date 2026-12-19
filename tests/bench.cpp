// SPDX-License-Identifier: MIT
// A small host that runs Syllable's process() in a loop between two marker functions, so the QEMU instruction
// counter (qemu-callback-count.c) can report the guest instructions one 64-frame callback costs on Cortex-A9.
#include <clap/clap.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>

extern "C" __attribute__((noinline)) void bench_begin()
{
    __asm__ volatile("" ::: "memory");
}
extern "C" __attribute__((noinline)) void bench_end()
{
    __asm__ volatile("" ::: "memory");
    __asm__ volatile("nop");
}

namespace
{
void noop(const clap_host_t*) {}
const void* noExt(const clap_host_t*, const char*) { return nullptr; }
const clap_host_t kHost{CLAP_VERSION_INIT, nullptr, "bench", "bench", "", "1", noExt, noop, noop, noop};

float testSignal(uint64_t f, int ch)
{
    uint64_t x = f * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(ch) * 0xBF58476D1CE4E5B9ull;
    x ^= x >> 31;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 29;
    const double noise = static_cast<double>(x >> 11) / 9007199254740992.0 * 2 - 1;
    const double t = static_cast<double>(f) / 44100.0;
    return static_cast<float>(0.25 * std::sin(6.283185307179586 * 220.5 * t + ch * 0.7) +
                              0.15 * std::sin(6.283185307179586 * 1375.0 * t) + 0.08 * noise);
}
} // namespace

int main(int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : nullptr;
    const int blocks = argc > 2 ? std::atoi(argv[2]) : 64;
    if (! path)
        return 2;
    void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (! lib)
    {
        std::fprintf(stderr, "dlopen: %s\n", dlerror());
        return 1;
    }
    const auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym(lib, "clap_entry"));
    if (! entry || ! entry->init(path))
        return 1;
    const auto* factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    const clap_plugin_t* p = factory ? factory->create_plugin(factory, &kHost, "com.hdslave.syllable") : nullptr;
    if (!p || !p->init(p))
        return 1;
    if (argc > 3)
    {
        const auto* loader = static_cast<const clap_plugin_preset_load_t*>(p->get_extension(p, CLAP_EXT_PRESET_LOAD));
        if (!loader || !loader->from_location(p, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, argv[3]))
            return 1;
    }
    bool detailOn = false, sweep = false, cold = false;
    unsigned spacing = 0;
    for (int arg = 4; arg < argc; ++arg)
    {
        if (!std::strcmp(argv[arg], "--detail"))
            detailOn = true;
        else if (!std::strcmp(argv[arg], "--sweep"))
            sweep = true;
        else if (!std::strcmp(argv[arg], "--cold"))
            cold = true;
        else if (!std::strncmp(argv[arg], "--split=", 8))
        {
            const int step = std::atoi(argv[arg] + 8);
            if (step < 1 || step > 64)
                return 2;
            spacing = step;
        }
        else
            return 2;
    }
    if (detailOn)
    {
        const auto* params = static_cast<const clap_plugin_params_t*>(p->get_extension(p, CLAP_EXT_PARAMS));
        clap_event_param_value_t detail{};
        detail.header = {sizeof detail, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        detail.param_id = 37;
        detail.note_id = detail.port_index = detail.channel = detail.key = -1;
        detail.value = 0.75;
        clap_input_events_t events{&detail, [](const clap_input_events_t*) { return 1u; },
            [](const clap_input_events_t* list, uint32_t) { return &static_cast<const clap_event_param_value_t*>(list->ctx)->header; }};
        if (!params)
            return 1;
        params->flush(p, &events, nullptr);
        double value = 0;
        if (!params->get_value(p, detail.param_id, &value) || value != detail.value)
            return 1;
    }
    if (!p->activate(p, 44100.0, 1, 64) || !p->start_processing(p))
        return 1;

    alignas(16) float inL[64], inR[64], auxL[64], auxR[64], outL[64], outR[64];
    float* inPtrs[2] = {inL, inR};
    float* auxPtrs[2] = {auxL, auxR};
    float* outPtrs[2] = {outL, outR};
    clap_audio_buffer_t inputs[2]{};
    inputs[0].data32 = inPtrs;
    inputs[0].channel_count = 2;
    inputs[1].data32 = auxPtrs;
    inputs[1].channel_count = 2;
    clap_audio_buffer_t outputs[1]{};
    outputs[0].data32 = outPtrs;
    outputs[0].channel_count = 2;
    clap_event_transport_t tr{};
    tr.header.size = sizeof tr;
    tr.header.type = CLAP_EVENT_TRANSPORT;
    tr.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
    tr.tempo = 120.0;
    tr.tsig_num = 4;
    tr.tsig_denom = 4;
    clap_process_t pr{};
    pr.transport = &tr;
    pr.frames_count = 64;
    pr.audio_inputs = inputs;
    pr.audio_inputs_count = 2;
    pr.audio_outputs = outputs;
    pr.audio_outputs_count = 1;

    // Re-send the current Mix to force short spans without changing the patch.
    // Alternately, sweep Shift with live note changes at offset 7.
    struct Events
    {
        clap_event_param_value_t values[64]{};
        uint32_t count = 0;
        void append(uint32_t at, clap_id id, double value)
        {
            auto& e = values[count++];
            e.header = {sizeof e, at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
            e.note_id = e.port_index = e.channel = e.key = -1;
            e.param_id = id;
            e.value = value;
        }
    } queue;
    clap_input_events_t events{&queue,
        [](const clap_input_events_t* in) { return static_cast<const Events*>(in->ctx)->count; },
        [](const clap_input_events_t* in, uint32_t i) {
            return &static_cast<const Events*>(in->ctx)->values[i].header;
        }};
    if (spacing)
    {
        const auto* params = static_cast<const clap_plugin_params_t*>(p->get_extension(p, CLAP_EXT_PARAMS));
        double mix = 0;
        if (sweep || !params || !params->get_value(p, 6, &mix))
            return 2;
        for (unsigned at = 0; at < 64; at += spacing)
            queue.append(at, 6, mix);
    }
    uint64_t hash = 14695981039346656037ull;
    // warm up (filters, followers and coefficients settled), then count
    uint64_t frame = 0;
    for (int warm = 0; warm < (cold ? 0 : 96); ++warm)
    {
        for (int i = 0; i < 64; ++i, ++frame)
        {
            inL[i] = testSignal(frame, 0);
            inR[i] = testSignal(frame, 1);
            auxL[i] = auxR[i] = 0.0f;
        }
        pr.steady_time = static_cast<int64_t>(frame - 64);
        p->process(p, &pr);
    }
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 64; ++i, ++frame)
        {
            inL[i] = testSignal(frame, 0);
            inR[i] = testSignal(frame, 1);
            auxL[i] = auxR[i] = 0.0f;
        }
        pr.steady_time = static_cast<int64_t>(frame - 64);
        if (sweep)
        {
            queue.count = 0;
            if ((b % 32) == 16)
            {
                queue.append(7, 3, (b & 32) ? -7.0 : 8.0);
                queue.append(7, 13, (b & 32) ? 38 : 49);
            }
        }
        pr.in_events = queue.count ? &events : nullptr;
        bench_begin();
        const auto status = p->process(p, &pr);
        bench_end();
        if (status == CLAP_PROCESS_ERROR)
            return 1;
        // Compare the stereo float bits, including signed zero, outside the timing markers.
        for (const float* channel : outPtrs)
            for (int i = 0; i < 64; ++i)
            {
                uint32_t bits;
                std::memcpy(&bits, channel + i, sizeof bits);
                hash = (hash ^ bits) * 1099511628211ull;
            }
    }
    p->stop_processing(p);
    p->deactivate(p);
    p->destroy(p);
    entry->deinit();
    dlclose(lib);
    std::printf("bench done: %d blocks, stereo %016llx\n", blocks, static_cast<unsigned long long>(hash));
    return 0;
}
