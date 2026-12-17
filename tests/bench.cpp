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
    if (! p || ! p->init(p) || ! p->activate(p, 44100.0, 1, 64) || ! p->start_processing(p))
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

    // warm up (filters, followers and coefficients settled), then count
    uint64_t frame = 0;
    for (int warm = 0; warm < 96; ++warm)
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
        bench_begin();
        p->process(p, &pr);
        bench_end();
    }
    p->stop_processing(p);
    p->deactivate(p);
    p->destroy(p);
    entry->deinit();
    dlclose(lib);
    std::printf("bench done: %d blocks\n", blocks);
    return 0;
}
