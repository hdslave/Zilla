// SPDX-License-Identifier: MIT
// Exercise the CLAP module: parameters, routing, block size, state, presets, screen, sleep and demo renders.
#include "control_state.h"
#include "panel_art.h"
#include "wav.h"

#include <clap/clap.h>
#include <sixteen/audio-input.h>
#include <sixteen/screen.h>
#include <sixteen/screen-v1.h>
#include <sixteen/track-input.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <future>
#include <string>
#include <utility>
#include <vector>

namespace
{
void check(bool ok, const char* what, int line = __builtin_LINE())
{
    if (! ok)
    {
        std::fprintf(stderr, "FAIL: %s (line %d)\n", what, line);
        std::exit(1);
    }
}

// ---- A minimal CLAP host ---------------------------------------------------------------------------------------

std::atomic<int> gRedraws{0};
void requestRedraw(const void*)
{
    gRedraws.fetch_add(1, std::memory_order_relaxed);
}
void noop(const clap_host_t*) {}
int remoteChanges = 0;
const clap_host_remote_controls_t kRemoteHost{[](const clap_host_t*) { ++remoteChanges; }, nullptr};
int stateMarks = 0;
const clap_host_state_t kStateHost{[](const clap_host_t*) { ++stateMarks; }};
const clap_host_state_t* stateHost = &kStateHost; // null: a host without clap.state
const sixteen_host_screen_t kHostScreen{sizeof(sixteen_host_screen_t), SIXTEEN_SCREEN_VERSION, requestRedraw};
const void* getExtension(const clap_host_t*, const char* id)
{
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN_HOST))
        return &kHostScreen;
    if (!std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS))
        return &kRemoteHost;
    if (!std::strcmp(id, CLAP_EXT_STATE))
        return stateHost;
    return nullptr;
}
const clap_host_t kHost{CLAP_VERSION_INIT, nullptr, "zilla-test", "test", "", "1", getExtension, noop, noop, noop};

const clap_plugin_entry_t* gEntry = nullptr;
const clap_plugin_factory_t* gFactory = nullptr;

struct OutEvents
{
    clap_output_events_t list;
    struct Sig
    {
        uint16_t type;
        clap_id id;
        double value;
    };
    std::vector<Sig> sigs;
    static bool push(const clap_output_events_t* l, const clap_event_header_t* e)
    {
        auto* o = static_cast<OutEvents*>(l->ctx);
        if (e->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* v = reinterpret_cast<const clap_event_param_value_t*>(e);
            o->sigs.push_back({e->type, v->param_id, v->value});
        }
        else if (e->type == CLAP_EVENT_PARAM_GESTURE_BEGIN || e->type == CLAP_EVENT_PARAM_GESTURE_END)
        {
            const auto* g = reinterpret_cast<const clap_event_param_gesture_t*>(e);
            o->sigs.push_back({e->type, g->param_id, 0});
        }
        return true;
    }
    OutEvents() : list{this, &OutEvents::push} {}
};

struct InEvents
{
    clap_input_events_t list;
    const clap_event_param_value_t* ev;
    uint32_t count;
    static uint32_t size(const clap_input_events_t* l) { return static_cast<const InEvents*>(l->ctx)->count; }
    static const clap_event_header_t* get(const clap_input_events_t* l, uint32_t i)
    {
        return reinterpret_cast<const clap_event_header_t*>(&static_cast<const InEvents*>(l->ctx)->ev[i]);
    }
};

struct Instance
{
    const clap_plugin_t* p = nullptr;
    const clap_plugin_params_t* params = nullptr;
    const clap_plugin_state_t* state = nullptr;
    const clap_plugin_audio_ports_t* ports = nullptr;
    const clap_plugin_remote_controls_t* pages = nullptr;
    const clap_plugin_preset_load_t* presetLoad = nullptr;
    const sixteen_plugin_screen_t* screen = nullptr;
    const sixteen_plugin_screen_v1_t* screenV1 = nullptr;
    bool active = false;
    bool processing = false;

    Instance()
    {
        p = gFactory->create_plugin(gFactory, &kHost, "com.hdslave.zilla");
        check(p != nullptr, "create Zilla");
        check(p->init(p), "init");
        params = static_cast<const clap_plugin_params_t*>(p->get_extension(p, CLAP_EXT_PARAMS));
        state = static_cast<const clap_plugin_state_t*>(p->get_extension(p, CLAP_EXT_STATE));
        ports = static_cast<const clap_plugin_audio_ports_t*>(p->get_extension(p, CLAP_EXT_AUDIO_PORTS));
        pages = static_cast<const clap_plugin_remote_controls_t*>(p->get_extension(p, CLAP_EXT_REMOTE_CONTROLS));
        presetLoad = static_cast<const clap_plugin_preset_load_t*>(p->get_extension(p, CLAP_EXT_PRESET_LOAD));
        screen = static_cast<const sixteen_plugin_screen_t*>(p->get_extension(p, SIXTEEN_EXT_SCREEN));
        screenV1 = static_cast<const sixteen_plugin_screen_v1_t*>(p->get_extension(p, SIXTEEN_EXT_SCREEN_V1));
        check(params && state && ports && pages && presetLoad && screen && screenV1, "extensions");
    }
    ~Instance()
    {
        if (! p)
            return;
        if (processing)
            p->stop_processing(p);
        if (active)
            p->deactivate(p);
        p->destroy(p);
    }
    void activate(double rate = 44100.0)
    {
        check(! active, "already active");
        check(p->activate(p, rate, 1, 64), "activate");
        active = true;
    }
    void deactivate()
    {
        if (! active)
            return;
        if (processing)
        {
            p->stop_processing(p);
            processing = false;
        }
        p->deactivate(p);
        active = false;
    }
    uint32_t count() const { return params->count(p); }
    double value(clap_id id) const
    {
        double v = 0;
        check(params->get_value(p, id, &v), "get_value");
        return v;
    }
    void set(clap_id id, double v)
    {
        clap_event_param_value_t e{};
        e.header.size = sizeof e;
        e.header.time = 0;
        e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        e.header.type = CLAP_EVENT_PARAM_VALUE;
        e.param_id = id;
        e.value = v;
        InEvents in{{nullptr, &InEvents::size, &InEvents::get}, &e, 1};
        in.list.ctx = &in;
        OutEvents out;
        params->flush(p, &in.list, &out.list);
    }
    bool preset(const char* key)
    {
        return presetLoad->from_location(p, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key);
    }
    std::vector<uint8_t> saveState() const
    {
        struct Stream
        {
            clap_ostream_t s;
            std::vector<uint8_t>* out;
            static int64_t write(const clap_ostream_t* st, const void* data, uint64_t n)
            {
                auto* d = static_cast<const uint8_t*>(data);
                static_cast<Stream*>(st->ctx)->out->insert(static_cast<Stream*>(st->ctx)->out->end(), d, d + n);
                return static_cast<int64_t>(n);
            }
        } st{{nullptr, &Stream::write}, nullptr};
        std::vector<uint8_t> bytes;
        st.out = &bytes;
        st.s.ctx = &st;
        check(state->save(p, &st.s), "state save");
        return bytes;
    }
    void loadState(const std::vector<uint8_t>& bytes)
    {
        struct Stream
        {
            clap_istream_t s;
            const std::vector<uint8_t>* in;
            size_t at = 0;
            static int64_t read(const clap_istream_t* st, void* data, uint64_t n)
            {
                auto* x = static_cast<Stream*>(st->ctx);
                const size_t count = std::min<size_t>(n, x->in->size() - x->at);
                std::memcpy(data, x->in->data() + x->at, count);
                x->at += count;
                return static_cast<int64_t>(count);
            }
        } st{{nullptr, &Stream::read}, &bytes, 0};
        st.s.ctx = &st;
        check(state->load(p, &st.s), "state load");
    }
};

struct Event
{
    uint64_t frame;
    clap_id id;
    double value;
};

struct Spec
{
    uint64_t frames = 0;
    std::function<float(uint64_t, int, int)> sig; // (frame, channel 0/1, port 0 main / 1 aux)
    std::vector<std::pair<uint64_t, uint64_t>> spans; // empty: sound everywhere
    bool aux = true;
    std::function<float(uint32_t, uint64_t, int)> track = nullptr; // (track, frame, channel) of a host that feeds tracks
    std::vector<Event> events;
    std::vector<uint32_t> blocks; // cycle of block sizes; empty: 64
    int64_t steadyBase = 0;
};

struct Run
{
    std::vector<float> l, r;
    int sleeps = 0;
    int continues = 0;
    struct Ask
    {
        uint64_t frame;
        uint32_t voice, tone;
    };
    std::vector<Ask> wanted; // block by block, from a host that feeds tracks
};

float signalAt(const Spec& s, uint64_t f, int ch, int port)
{
    if (! s.sig)
        return 0.0f;
    if (s.spans.empty())
        return s.sig(f, ch, port);
    for (const auto& sp : s.spans)
        if (f >= sp.first && f < sp.second)
            return s.sig(f, ch, port);
    return 0.0f;
}

Run render(Instance& in, const Spec& s, const clap_event_header_t* first = nullptr)
{
    check(in.active, "render needs an active instance");
    Run run;
    run.l.assign(s.frames, 0.0f);
    run.r.assign(s.frames, 0.0f);
    std::vector<Event> events = s.events;
    std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.frame < b.frame; });
    size_t evAt = 0;
    uint64_t pos = 0;
    size_t blockAt = 0;
    OutEvents out;
    while (pos < s.frames)
    {
        uint32_t n = 64;
        if (! s.blocks.empty())
        {
            n = s.blocks[blockAt++ % s.blocks.size()];
            n = std::max<uint32_t>(1, std::min<uint32_t>(64, n));
        }
        n = static_cast<uint32_t>(std::min<uint64_t>(n, s.frames - pos));
        if (! in.processing)
        {
            check(in.p->start_processing(in.p), "start_processing");
            in.processing = true;
        }
        alignas(16) float inL[64], inR[64], auxL[64], auxR[64], outL[64], outR[64];
        for (uint32_t i = 0; i < n; ++i)
        {
            inL[i] = signalAt(s, pos + i, 0, 0);
            inR[i] = signalAt(s, pos + i, 1, 0);
            auxL[i] = s.aux ? signalAt(s, pos + i, 0, 1) : 0.0f;
            auxR[i] = s.aux ? signalAt(s, pos + i, 1, 1) : 0.0f;
            outL[i] = outR[i] = 0.0f;
        }
        float* inLp[2] = {inL, inR};
        float* auxLp[2] = {auxL, auxR};
        float* outLp[2] = {outL, outR};
        alignas(16) float toneL[64]{}, toneR[64]{};
        if (s.track)
        {
            const auto* feed = static_cast<const sixteen_plugin_track_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_TRACK_INPUT));
            const uint32_t wanted[] = {feed->wanted(in.p, 1), feed->wanted(in.p, 2)};
            for (uint32_t i = 0; i < n; ++i)
            {
                auxL[i] = wanted[0] ? s.track(wanted[0], pos + i, 0) : 0;
                auxR[i] = wanted[0] ? s.track(wanted[0], pos + i, 1) : 0;
                toneL[i] = wanted[1] ? s.track(wanted[1], pos + i, 0) : 0;
                toneR[i] = wanted[1] ? s.track(wanted[1], pos + i, 1) : 0;
            }
            run.wanted.push_back({pos, wanted[0], wanted[1]});
        }
        float* toneLp[2] = {toneL, toneR};
        clap_audio_buffer_t inputs[3]{};
        inputs[0].data32 = inLp;
        inputs[0].channel_count = 2;
        inputs[1].data32 = auxLp;
        inputs[1].channel_count = 2;
        inputs[2].data32 = toneLp;
        inputs[2].channel_count = 2;
        clap_audio_buffer_t outputs[1]{};
        outputs[0].data32 = outLp;
        outputs[0].channel_count = 2;
        std::vector<clap_event_param_value_t> evs;
        while (evAt < events.size() && events[evAt].frame < pos + n)
        {
            const Event& e = events[evAt++];
            clap_event_param_value_t pe{};
            pe.header.size = sizeof pe;
            pe.header.time = static_cast<uint32_t>(e.frame - pos);
            pe.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            pe.header.type = CLAP_EVENT_PARAM_VALUE;
            pe.param_id = e.id;
            pe.value = e.value;
            evs.push_back(pe);
        }
        InEvents ie{{nullptr, &InEvents::size, &InEvents::get}, evs.data(), static_cast<uint32_t>(evs.size())};
        ie.list.ctx = &ie;
        clap_event_transport_t tr{};
        tr.header.size = sizeof tr;
        tr.header.type = CLAP_EVENT_TRANSPORT;
        tr.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
        tr.tempo = 120.0;
        tr.tsig_num = 4;
        tr.tsig_denom = 4;
        clap_process_t pr{};
        pr.steady_time = s.steadyBase + static_cast<int64_t>(pos);
        pr.frames_count = n;
        pr.transport = &tr;
        pr.audio_inputs = inputs;
        pr.audio_inputs_count = s.track ? 3 : s.aux ? 2 : 1;
        pr.audio_outputs = outputs;
        pr.audio_outputs_count = 1;
        pr.in_events = &ie.list;
        clap_input_events_t single{const_cast<clap_event_header_t*>(first),
            [](const clap_input_events_t*) -> uint32_t { return 1; },
            [](const clap_input_events_t* l, uint32_t) { return static_cast<const clap_event_header_t*>(l->ctx); }};
        if (first && !pos)
        {
            check(evs.empty() && first->time < n, "note fits the first block");
            pr.in_events = &single;
        }
        pr.out_events = &out.list;
        out.sigs.clear();
        const clap_process_status st = in.p->process(in.p, &pr);
        check(st != CLAP_PROCESS_ERROR, "process returned ERROR");
        if (st == CLAP_PROCESS_SLEEP)
        {
            ++run.sleeps;
            in.p->stop_processing(in.p);
            in.processing = false;
        }
        else
            ++run.continues;
        for (uint32_t i = 0; i < n; ++i)
        {
            run.l[pos + i] = outL[i];
            run.r[pos + i] = outR[i];
        }
        pos += n;
    }
    return run;
}

// ---- Measurements ----------------------------------------------------------------------------------------------

double peakOf(const std::vector<float>& x, size_t from = 0, size_t to = SIZE_MAX)
{
    double p = 0;
    for (size_t i = from; i < std::min(to, x.size()); ++i)
        p = std::max(p, static_cast<double>(std::fabs(x[i])));
    return p;
}
double peakOf(const Run& r, size_t from = 0, size_t to = SIZE_MAX)
{
    return std::max(peakOf(r.l, from, to), peakOf(r.r, from, to));
}
double rmsOf(const Run& r, size_t from, size_t to)
{
    to = std::min(to, r.l.size());
    if (to <= from)
        return 0;
    double s = 0;
    for (size_t i = from; i < to; ++i)
        s += static_cast<double>(r.l[i]) * r.l[i];
    return std::sqrt(s / static_cast<double>(to - from));
}
double maxDiff(const Run& a, const Run& b)
{
    double d = 0;
    for (size_t i = 0; i < std::min(a.l.size(), b.l.size()); ++i)
    {
        d = std::max(d, static_cast<double>(std::fabs(a.l[i] - b.l[i])));
        d = std::max(d, static_cast<double>(std::fabs(a.r[i] - b.r[i])));
    }
    return d;
}
double goertzel(const std::vector<float>& x, size_t from, size_t len, double freq, double fs = 44100.0)
{
    if (from + len > x.size())
        return 0;
    const double w = 2.0 * 3.141592653589793 * freq / fs;
    const double c = 2.0 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (size_t i = 0; i < len; ++i)
    {
        const double s0 = x[from + i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return (s1 * s1 + s2 * s2 - c * s1 * s2) / (static_cast<double>(len) * len);
}
// Hann-windowed single-frequency power (mean square of a coherent sine): sidelobes far below the
// rectangular window's, so weak components near strong ones (aliases, rumble) read true.
double goertzelHann(const std::vector<float>& x, size_t from, size_t len, double freq, double fs = 44100.0)
{
    if (from + len > x.size())
        return 0;
    const double w = 2.0 * 3.141592653589793 * freq / fs;
    double sr = 0, si = 0, ws = 0;
    for (size_t i = 0; i < len; ++i)
    {
        const double win = 0.5 - 0.5 * std::cos(2.0 * 3.141592653589793 * i / static_cast<double>(len - 1));
        const double v = static_cast<double>(x[from + i]) * win;
        sr += v * std::cos(w * i);
        si -= v * std::sin(w * i);
        ws += win;
    }
    const double amp = 2.0 * (sr * sr + si * si) / (ws * ws);
    return 0.5 * amp; // power of the sine
}


float testSignal(uint64_t f, int ch, int port)
{
    if (port != 0)
        return 0.0f;
    uint64_t x = f * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(ch) * 0xBF58476D1CE4E5B9ull;
    x ^= x >> 31;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 29;
    const double noise = static_cast<double>(x >> 11) / 9007199254740992.0 * 2 - 1;
    const double t = static_cast<double>(f) / 44100.0;
    return static_cast<float>(0.25 * std::sin(6.283185307179586 * 220.5 * t + ch * 0.7) +
                              0.15 * std::sin(6.283185307179586 * 1375.0 * t) + 0.08 * noise);
}

// A synthetic "talking" modulator: a pulse train through moving formant resonators with syllable envelopes and
// occasional sibilance noise. Deterministic, so the demo renders are repeatable.
void fftRadix2(std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * 3.141592653589793 / static_cast<double>(len);
        const std::complex<double> wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

// Welch PSD band balance: 4096-sample Hann windows, 50 % overlap; 10*log10 of each bank band's power relative
// to the 16-band mean. (Needed for harmonic carriers: a few Goertzel points can sit between the harmonics.)
void bandBalance(const std::vector<float>& x, size_t from, size_t len, double* db)
{
    const size_t N = 4096;
    std::vector<double> hann(N);
    for (size_t i = 0; i < N; ++i)
        hann[i] = 0.5 - 0.5 * std::cos(2.0 * 3.141592653589793 * static_cast<double>(i) / static_cast<double>(N));
    std::vector<double> psd(N / 2 + 1, 0.0);
    for (size_t s = from; s + N <= from + len; s += N / 2)
    {
        std::vector<std::complex<double>> buf(N);
        for (size_t i = 0; i < N; ++i)
            buf[i] = std::complex<double>(x[s + i] * hann[i], 0.0);
        fftRadix2(buf);
        for (size_t k = 0; k <= N / 2; ++k)
            psd[k] += std::norm(buf[k]);
    }
    // The Moog channeliser edges at Spread 50 %: 50..159 Hz, then fifteen four-semitone bands to 5080 Hz.
    const double edges[17] = {50, 159, 200, 252, 317, 400, 504, 635, 800, 1008, 1270, 1600, 2016, 2540, 3200, 4032, 5080};
    double pw[16], tot = 0;
    for (int b = 0; b < 16; ++b)
    {
        double v = 0;
        for (size_t k = 0; k <= N / 2; ++k)
        {
            const double f = static_cast<double>(k) * 44100.0 / static_cast<double>(N);
            if (f >= edges[b] && f < edges[b + 1])
                v += psd[k];
        }
        pw[b] = v;
        tot += v;
    }
    const double mean = tot / 16.0;
    for (int b = 0; b < 16; ++b)
        db[b] = 10.0 * std::log10(std::max(1e-30, pw[b] / mean));
}

std::vector<float> makeTalk(size_t frames)
{
    std::vector<float> out(frames);
    // A synthetic "voice" modulator: a band-limited sawtooth (glottal-ish 1/n harmonic source) through four
    // formant resonators whose centres glide between three vowels, with a 300 ms syllable envelope. Every fifth
    // syllable is a breathy, noise-only "s"/"h". It is not a recorded voice, but it has speech's harmonic richness
    // up to 3.5 kHz so formant tracking, sibilance and the band balance can be judged.
    double f1[4] = {700, 1200, 2600, 3400};
    double st1[4] = {0, 0, 0, 0}, st2[4] = {0, 0, 0, 0};
    const double vowels[3][4] = {{730, 1090, 2440, 3400}, {270, 2290, 3010, 3600}, {530, 1840, 2480, 3500}};
    const double gains[4] = {1.0, 0.85, 0.7, 0.45};
    const size_t syl = 13230; // 300 ms syllables
    double phase = 0.0;
    const double pi = 3.141592653589793;
    for (size_t i = 0; i < frames; ++i)
    {
        const double t = static_cast<double>(i) / 44100.0;
        const size_t si = i / syl;
        const double sp = static_cast<double>(i % syl) / syl; // 0..1 within syllable
        const int vi = static_cast<int>(si % 3);
        const bool voiced = (si % 5) != 4; // every fifth syllable is unvoiced
        const double env = voiced ? std::min(1.0, sp * 16.0) * std::exp(-2.0 * sp) : 0.0;
        // sawtooth around 118 Hz with a speaking pitch contour and vibrato, so the harmonics sweep across the bands
        const double f0 = 118.0 * (1.0 + 0.09 * std::sin(2.0 * pi * 0.83 * t) + 0.03 * std::sin(2.0 * pi * 4.7 * t));
        const double dt = f0 / 44100.0;
        phase += dt;
        if (phase >= 1.0)
            phase -= 1.0;
        double blep = 0.0;
        if (phase < dt)
        {
            const double u = phase / dt;
            blep = u + u - u * u - 1.0;
        }
        else if (phase > 1.0 - dt)
        {
            const double u = (phase - 1.0) / dt;
            blep = u * u + u + u + 1.0;
        }
        const double src = (2.0 * phase - 1.0) - blep;
        for (int k = 0; k < 4; ++k)
            f1[k] += (vowels[vi][k] - f1[k]) * 0.0025;
        double y = 0;
        for (int k = 0; k < 4; ++k)
        {
            const double g = 2.0 * pi * f1[k] / 44100.0;
            const double r = 0.985;
            const double yk = (1.0 - r) * src + 2.0 * r * std::cos(g) * st1[k] - r * r * st2[k];
            st2[k] = st1[k];
            st1[k] = yk;
            y += yk * gains[k];
        }
        // Noise: a breathy burst on the unvoiced syllable, plus a little aspiration under the voiced ones
        uint64_t x = static_cast<uint64_t>(i) * 0x9E3779B97F4A7C15ull + 77;
        x ^= x >> 29;
        x *= 0xBF58476D1CE4E5B9ull;
        x ^= x >> 32;
        const double nz = static_cast<double>(x >> 11) / 9007199254740992.0 * 2.0 - 1.0;
        const double sib = voiced ? 0.0 : nz * std::sin(pi * sp) * 0.45;
        const double asp = nz * env * 0.06;
        // formant mix with a little direct glottal buzz, aspiration and the breath noise
        out[i] = static_cast<float>(1.1 * y * env + 0.05 * src * env + 0.3 * sib + asp);
    }
    double pk = 0;
    for (float v : out)
        pk = std::max(pk, static_cast<double>(std::fabs(v)));
    if (pk > 0)
        for (float& v : out)
            v = static_cast<float>(v / pk * 0.6);
    return out;
}

// A synthetic chant modulator for the "Intergalactic" demo: the same formant voice as makeTalk, but the
// syllable envelopes and vowel targets follow an eighteen-syllable phrase, with the hard consonant attacks
// (t / p / k bursts) and the long sibilant runs its words need. Deterministic, like makeTalk.
std::vector<float> makeChant(size_t frames)
{
    std::vector<float> out(frames, 0.0f);
    // Vowel tracts (F1,F2,F3,F4) per syllable: ih, er, a, lc-ah, ih(sib), a, eh, ar, ee, a, eh, ar, ee, ih, er, a, lc-ah, ih(sib)
    static const double V[18][4] = {
        {530, 1840, 2480, 3500}, // in  (ih)
        {450, 1350, 2600, 3400}, // ter (er)
        {730, 1090, 2440, 3400}, // ga  (a)
        {640, 1190, 2550, 3400}, // lac (ah, darker)
        {530, 1840, 2480, 3500}, // tic (ih, sibilant tail)
        {730, 1090, 2440, 3400}, // plan (a)
        {510, 1900, 2550, 3500}, // e   (eh)
        {500, 1400, 2600, 3400}, // tar (ar)
        {270, 2290, 3010, 3600}, // y   (ee)
        {730, 1090, 2440, 3400}, // plan
        {510, 1900, 2550, 3500}, // e
        {500, 1400, 2600, 3400}, // tar
        {270, 2290, 3010, 3600}, // y
        {530, 1840, 2480, 3500}, // in
        {450, 1350, 2600, 3400}, // ter
        {730, 1090, 2440, 3400}, // ga
        {640, 1190, 2550, 3400}, // lac
        {530, 1840, 2480, 3500}  // tic
    };
    // Syllable timings: [start, end) seconds; gaps are breaths (silence) so the gate can close between words.
    static const double T[18][2] = {
        {0.05, 0.38}, {0.40, 0.72}, {0.74, 1.12}, {1.14, 1.62}, {1.64, 2.18},
        {2.45, 2.85}, {2.87, 3.12}, {3.14, 3.52}, {3.54, 3.95},
        {4.35, 4.75}, {4.77, 5.02}, {5.04, 5.42}, {5.44, 5.85},
        {6.15, 6.48}, {6.50, 6.82}, {6.84, 7.22}, {7.24, 7.72}, {7.74, 8.45}
    };
    static const bool sib[18] = {false, false, false, false, true, false, false, false, false,
                                 false, false, false, false, false, false, false, false, true};
    static const double sAmp[18] = {0.9, 0.85, 1.0, 0.95, 0.8, 1.0, 0.7, 0.9, 0.85,
                                    1.0, 0.7, 0.9, 0.85, 0.9, 0.85, 1.0, 0.95, 0.8};
    // Plosive bursts (t/p/k attacks) at each syllable start, 12 ms shaped noise clicks.
    static const bool plosive[18] = {false, true, false, true, false, true, false, true, false,
                                    true, false, true, false, false, true, false, true, false};
    double f1[4] = {530, 1840, 2480, 3500};
    double st1[4] = {0, 0, 0, 0}, st2[4] = {0, 0, 0, 0};
    const double gains[4] = {1.0, 0.85, 0.7, 0.45};
    double phase = 0.0;
    const double pi = 3.141592653589793;
    int cur = -1;
    for (size_t i = 0; i < frames; ++i)
    {
        const double t = static_cast<double>(i) / 44100.0;
        int idx = -1;
        for (int k = 0; k < 18; ++k)
            if (t >= T[k][0] && t < T[k][1]) { idx = k; break; }
        if (idx < 0)
        {
            // breath gap: let filter states ring down naturally, emit nothing
            cur = -1;
            continue;
        }
        if (idx != cur)
            cur = idx;
        const double sp = (t - T[idx][0]) / (T[idx][1] - T[idx][0]); // 0..1 in syllable
        const double env = std::min(1.0, sp * 14.0) * std::exp(-1.6 * sp) * sAmp[idx];
        if (sib[idx] && sp > 0.55)
        {
            // sibilant tail: mostly noise with the formant buzz ducked (the "tic" hiss)
        }
        const double f0 = 118.0 * (1.0 + 0.07 * std::sin(2.0 * pi * 0.7 * t));
        const double dt = f0 / 44100.0;
        phase += dt;
        if (phase >= 1.0)
            phase -= 1.0;
        double blep = 0.0;
        if (phase < dt)
        {
            const double u = phase / dt;
            blep = u + u - u * u - 1.0;
        }
        else if (phase > 1.0 - dt)
        {
            const double u = (phase - 1.0) / dt;
            blep = u * u + u + u + 1.0;
        }
        const double src = (2.0 * phase - 1.0) - blep;
        for (int k = 0; k < 4; ++k)
            f1[k] += (V[idx][k] - f1[k]) * 0.01; // fast tract moves: consonant-to-vowel snap
        double y = 0;
        for (int k = 0; k < 4; ++k)
        {
            const double g = 2.0 * pi * f1[k] / 44100.0;
            const double r = 0.985;
            const double yk = (1.0 - r) * src + 2.0 * r * std::cos(g) * st1[k] - r * r * st2[k];
            st2[k] = st1[k];
            st1[k] = yk;
            y += yk * gains[k];
        }
        uint64_t x = static_cast<uint64_t>(i) * 0x9E3779B97F4A7C15ull + 4242;
        x ^= x >> 29;
        x *= 0xBF58476D1CE4E5B9ull;
        x ^= x >> 32;
        const double nz = static_cast<double>(x >> 11) / 9007199254740992.0 * 2.0 - 1.0;
        const double duck = (sib[idx] && sp > 0.55) ? 0.25 : 1.0;
        double v = 1.1 * y * env * duck + 0.05 * src * env * duck + nz * env * 0.06;
        if (sib[idx])
            v += nz * std::sin(pi * std::min(1.0, sp * 1.15)) * 0.5 * sAmp[idx];
        if (plosive[idx] && sp < 0.03)
            v += nz * (1.0 - sp / 0.03) * 0.6;
        out[i] = static_cast<float>(v);
    }
    double pk = 0;
    for (float v : out)
        pk = std::max(pk, static_cast<double>(std::fabs(v)));
    if (pk > 0)
        for (float& v : out)
            v = static_cast<float>(v / pk * 0.6);
    return out;
}

// ---- Screen test helpers --------------------------------------------------------------------------------------

struct Surface
{
    int w, h, stride;
    std::vector<uint32_t> px;
    static constexpr uint32_t kCanary = 0xDEADBEEFu;
    Surface(int width, int height) : w(width), h(height), stride(width + 20), px(static_cast<size_t>(stride) * height, kCanary) {}
};

bool screenDirtyOk(Instance& in, Surface& sf, bool full, uint32_t expectMax, uint32_t& countOut,
                   std::vector<sixteen_screen_rect_t>& rectsOut)
{
    std::vector<uint32_t> before = sf.px;
    sixteen_screen_surface_t s{sizeof s, SIXTEEN_SCREEN_VERSION, sf.px.data(), static_cast<uint16_t>(sf.w),
                               static_cast<uint16_t>(sf.h), static_cast<uint16_t>(sf.stride), 0, 0};
    sixteen_screen_rect_t dirty[SIXTEEN_SCREEN_MAX_DIRTY]{};
    const uint32_t n = in.screen->render(in.p, &s, full, dirty, expectMax);
    countOut = n;
    rectsOut.assign(dirty, dirty + std::min<uint32_t>(n, expectMax));
    bool ok = n <= expectMax;
    for (uint32_t i = 0; i < std::min<uint32_t>(n, expectMax) && ok; ++i)
        ok = dirty[i].x >= 0 && dirty[i].y >= 0 && dirty[i].x + dirty[i].width <= sf.w &&
             dirty[i].y + dirty[i].height <= sf.h;
    if (full)
    {
        ok = ok && n == 1 && dirty[0].x == 0 && dirty[0].y == 0 && dirty[0].width == sf.w && dirty[0].height == sf.h;
        for (int y = 0; y < sf.h && ok; ++y)
            for (int x = 0; x < sf.w && ok; ++x)
            {
                const uint32_t p = sf.px[static_cast<size_t>(y) * sf.stride + x];
                ok = p != Surface::kCanary && (p >> 24) == 0xFF;
            }
    }
    else
    {
        for (int y = 0; y < sf.h && ok; ++y)
            for (int x = 0; x < sf.w && ok; ++x)
            {
                const size_t i = static_cast<size_t>(y) * sf.stride + x;
                if (sf.px[i] == before[i])
                    continue;
                bool covered = false;
                for (uint32_t k = 0; k < n && ! covered; ++k)
                    covered = x >= dirty[k].x && y >= dirty[k].y && x < dirty[k].x + dirty[k].width &&
                              y < dirty[k].y + dirty[k].height;
                ok = covered;
            }
    }
    // nothing written into the row padding
    for (int y = 0; y < sf.h && ok; ++y)
        for (int x = sf.w; x < sf.stride && ok; ++x)
            ok = sf.px[static_cast<size_t>(y) * sf.stride + x] == Surface::kCanary;
    return ok;
}

void writePpm(const std::string& path, const Surface& sf)
{
    std::FILE* f = std::fopen(path.c_str(), "wb");
    check(f != nullptr, "write ppm");
    std::fprintf(f, "P6\n%d %d\n255\n", sf.w, sf.h);
    for (int y = 0; y < sf.h; ++y)
        for (int x = 0; x < sf.w; ++x)
        {
            const uint32_t p = sf.px[static_cast<size_t>(y) * sf.stride + x];
            const unsigned char rgb[3] = {static_cast<unsigned char>((p >> 16) & 0xff),
                                          static_cast<unsigned char>((p >> 8) & 0xff),
                                          static_cast<unsigned char>(p & 0xff)};
            std::fwrite(rgb, 1, 3, f);
        }
    std::fclose(f);
}

// ---- Tests -----------------------------------------------------------------------------------------------------

const char* outDir = "build";

void testMeta()
{
    std::printf("-- metadata, parameters, state, presets\n");
    Instance in;
    check(in.count() == 40, "40 parameters");
    for (uint32_t i = 0; i < in.count(); ++i)
    {
        clap_param_info_t info{};
        check(in.params->get_info(in.p, i, &info), "param info");
        check(info.id == i + 1, "parameter ids are 1..40 in order");
        check(info.max_value > info.min_value, "ranges");
        char text[64];
        check(in.params->value_to_text(in.p, info.id, info.default_value, text, sizeof text), "value text");
    }
    clap_audio_port_info_t pi{};
    check(in.ports->count(in.p, true) == 3 && in.ports->count(in.p, false) == 1, "3 inputs, 1 output");
    check(in.ports->get(in.p, 0, true, &pi) && (pi.flags & CLAP_AUDIO_PORT_IS_MAIN) && pi.channel_count == 2,
          "main input stereo");
    for (uint32_t i : {1u, 2u})
        check(in.ports->get(in.p, i, true, &pi) && ! (pi.flags & CLAP_AUDIO_PORT_IS_MAIN) && pi.channel_count == 2 &&
              !std::strcmp(pi.name, i == 1 ? "Aux input" : "Tone input"), "aux inputs stereo, not main");
    check(!in.ports->get(in.p, 3, true, &pi) && !in.ports->get(in.p, 1, false, &pi), "no other ports");
    check(in.ports->get(in.p, 0, false, &pi) && (pi.flags & CLAP_AUDIO_PORT_IS_MAIN) && pi.channel_count == 2,
          "main output stereo");
    check(in.pages->count(in.p) == 7, "seven encoder pages");
    clap_remote_controls_page_t page{};
    const struct { const char* name; clap_id ids[8]; } pages[] = {
        {"Voice", {3, 4, 5, 37, 22, 29, CLAP_INVALID_ID, CLAP_INVALID_ID}},
        {"Speech", {7, 8, 10, 11, 23, 24, CLAP_INVALID_ID, CLAP_INVALID_ID}},
        {"Synth", {12, 14, 15, 16, 17, 18, CLAP_INVALID_ID, CLAP_INVALID_ID}},
        {"Chord", {13, 25, 26, 27, 28, 17, 40, CLAP_INVALID_ID}},
        {"In/Out", {19, 20, 32, 9, 21, 6, CLAP_INVALID_ID, CLAP_INVALID_ID}},
        {"Engine", {30, 31, 36, 35, 33, 34, 1, 2}},
        {"Tracks", {1, 38, 2, 39, CLAP_INVALID_ID, CLAP_INVALID_ID, CLAP_INVALID_ID, CLAP_INVALID_ID}}};
    for (uint32_t i = 0; i < 7; ++i)
        check(in.pages->get(in.p, i, &page) && !std::strcmp(page.page_name, pages[i].name) &&
              std::equal(page.param_ids, page.param_ids + 8, pages[i].ids), "encoder pages follow the panel's tabs");

    // The voices' names in the value texts.
    const struct { clap_id id; double v; const char* name; } voices[] = {
        {30, 0, "Classic 16"}, {30, 1, "Future"}, {30, 2, "Intergalactic"}, {30, 3, "Robo"}, {30, 4, "Clockwork"},
        {30, 5, "Daft"}, {31, 0, "Droid"}, {31, 1, "Lex"}};
    for (const auto& c : voices)
    {
        char text[64] = "";
        check(in.params->value_to_text(in.p, c.id, c.v, text, sizeof text) && !std::strcmp(text, c.name), c.name);
    }

    // Text round trips on the choice, note and time parameters.
    struct Case
    {
        clap_id id;
        double v;
    };
    for (const Case& c : {Case{1, 3}, Case{2, 6}, Case{9, 1}, Case{12, 2}, Case{13, 69}, Case{7, 0.7}, Case{15, 0.3}, Case{23, 2}, Case{24, -0.6}, Case{24, 0.6}, Case{25, 0}, Case{25, 45}, Case{28, 60}, Case{29, 0.5}, Case{30, 1}, Case{30, 0}, Case{30, 3}, Case{30, 2}, Case{30, 4}, Case{30, 5}, Case{33, 6.8}, Case{34, 0.89}, Case{31, 1}, Case{31, 0}, Case{36, 0}, Case{36, 1}, Case{37, 0.75}})
    {
        char text[64];
        double back = -1;
        check(in.params->value_to_text(in.p, c.id, c.v, text, sizeof text), "to text");
        check(in.params->text_to_value(in.p, c.id, text, &back), "from text");
        check(std::fabs(back - c.v) < 5e-3, "text round trip");
    }

    // State round trip gives the same bytes and the same sound.
    in.set(3, 3.0);
    in.set(4, 0.5);
    in.set(9, 1.0);
    auto bytes = in.saveState();
    check(bytes.size() == 483 && bytes[0] == 2, "state size");
    auto legacy = bytes;
    legacy.resize(375);
    legacy[0] = 1;
    legacy[1] = 31;
    Instance old;
    old.set(32, 1);
    old.loadState(legacy);
    check(old.value(32) == 0 && old.saveState() == bytes, "31-control state loads with stereo width off");
    Instance delay;
    delay.set(30, 3);
    delay.set(31, 1);
    delay.set(11, 0.17);
    delay.set(8, 0.85);
    auto v1 = delay.saveState();
    v1.resize(387);
    v1[0] = 1;
    v1[1] = 32;
    old.loadState(v1);
    check(std::fabs(old.value(33) - 7.06) < 1e-6 && std::fabs(old.value(34) - 0.854) < 1e-6,
          "v1 Lex imports the original delay and feedback");
    check(delay.preset("short-circuit") && delay.value(30) == 3 && delay.value(31) == 1 &&
          delay.value(33) == 7.06 && delay.value(34) == 0.854 && delay.value(35) == 1,
          "Short Circuit restores the 0.2.0 voice, timing and return");
    delay.set(33, 11.5);
    delay.set(34, 0.78);
    old.loadState(delay.saveState());
    check(old.value(35) == 1 && old.value(33) == 11.5 && old.value(34) == 0.78,
          "Circuit voice survives delay edits and a save and load");
    check(delay.preset("planet-rock") && delay.value(35) == 0, "Planet Rock resets the delay voice");
    auto v2 = delay.saveState();
    v2.resize(411);
    v2[1] = 34;
    old.loadState(v2);
    check(old.saveState() == delay.saveState(), "0.3.0 state defaults to Planet even after Circuit");
    Instance glass, crystal;
    check(glass.preset("glass-choir") && crystal.preset("crystal-choir"), "both Future choirs load");
    check(glass.value(36) == 1 && crystal.value(36) == 0 && glass.value(37) == 0, "choir engines and neutral Detail");
    for (uint32_t i = 1; i <= glass.count(); ++i)
        if (i != 36)
            check(glass.value(i) == crystal.value(i), "choir patches differ only in their Future voice");
    auto previous = crystal.saveState();
    previous.resize(423);
    previous[1] = 35;
    glass.set(37, 0.75);
    old.loadState(glass.saveState());
    check(old.saveState() == glass.saveState(), "Glass and Detail survive recall");
    old.loadState(previous);
    check(old.saveState() == crystal.saveState(), "35-control states use Crystal and zero Detail");
    auto trackless = bytes;
    trackless.resize(447);
    trackless[1] = 37;
    old.set(38, 5);
    old.set(39, 6);
    old.loadState(trackless);
    check(old.saveState() == bytes, "37-control states use no track");
    auto solo = bytes;
    solo.resize(471);
    solo[1] = 39;
    old.set(40, 5);
    old.loadState(solo);
    check(old.saveState() == bytes, "in 39-control states a pad plays its own note");
    Instance b;
    b.loadState(bytes);
    check(b.saveState() == bytes, "state bytes stable");
    in.activate();
    b.activate();
    Spec sc;
    sc.frames = 22050;
    sc.sig = testSignal;
    const Run ra = render(in, sc);
    const Run rb = render(b, sc);
    check(maxDiff(ra, rb) == 0.0, "state load gives the same sound");
    in.deactivate();
    b.deactivate();

    // Presets: all keys load, an unknown key is refused.
    for (const char* key : {"classic-16", "shortwave-77", "deep-oracle", "whisper-line", "tape-choir", "arcade-robot",
                            "track-carrier", "send-split", "chorale-5", "future-16", "vf11-11", "boss-robot",
                            "planet-rock", "low-circuit", "copper-choir", "glass-choir", "crystal-choir", "satellite", "servo", "short-circuit",
                            "clockwork", "modular-choir", "orbital", "night-express", "unit-one"})
        check(in.preset(key), key);
    check(! in.preset("no-such-preset"), "unknown preset refused");

    // The names a player sees may change. Projects find a preset by its key, so the keys stay.
    std::vector<std::pair<std::string, std::string>> listed;
    const auto* found = static_cast<const clap_preset_discovery_factory_t*>(gEntry->get_factory(CLAP_PRESET_DISCOVERY_FACTORY_ID));
    clap_preset_discovery_indexer_t indexer{CLAP_VERSION_INIT, "test", "test", "", "1", nullptr,
        [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_filetype_t*) { return true; },
        [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_location_t*) { return true; },
        [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_soundpack_t*) { return true; },
        [](const clap_preset_discovery_indexer_t*, const char*) -> const void* { return nullptr; }};
    clap_preset_discovery_metadata_receiver_t receiver{};
    receiver.receiver_data = &listed;
    receiver.begin_preset = [](const clap_preset_discovery_metadata_receiver_t* r, const char* name, const char* key) {
        static_cast<decltype(listed)*>(r->receiver_data)->emplace_back(key, name);
        return true;
    };
    receiver.add_plugin_id = [](const clap_preset_discovery_metadata_receiver_t*, const clap_universal_plugin_id_t*) {};
    receiver.set_flags = [](const clap_preset_discovery_metadata_receiver_t*, uint32_t) {};
    const auto* provider = found->create(found, &indexer, found->get_descriptor(found, 0)->id);
    check(provider && provider->init(provider) &&
          provider->get_metadata(provider, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, &receiver), "presets are listed");
    provider->destroy(provider);
    const auto named = [&](const char* key, const char* name) {
        return std::count(listed.begin(), listed.end(), std::pair<std::string, std::string>(key, name)) == 1;
    };
    check(listed.size() == 26 && named("vf11-11", "Eleven Bands") && named("boss-robot", "Fixed Robot"),
          "the renamed presets keep their keys");
    check(in.preset("classic-16") && std::fabs(in.value(3) - 0.0) < 1e-9, "preset resets Shift");
}

void testBlocks()
{
    std::printf("-- block size invariance\n");
    Spec sc;
    sc.frames = 44100;
    sc.sig = testSignal;
    sc.events.push_back({10000, 3, 4.0});
    sc.events.push_back({15000, 10, 0.7});
    auto one_ = [&](std::vector<uint32_t> blocks) {
        Instance in;
        in.activate();
        Spec s = sc;
        s.blocks = std::move(blocks);
        const Run r = render(in, s);
        in.deactivate();
        return r;
    };
    const Run ref = one_({});
    check(maxDiff(ref, one_({1})) == 0.0, "1-frame blocks bit-identical");
    check(maxDiff(ref, one_({37})) == 0.0, "37-frame blocks bit-identical");
    check(maxDiff(ref, one_({13, 64, 7, 41, 1, 29, 64, 3})) == 0.0, "random blocks bit-identical");
    check(maxDiff(ref, one_({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 32, 48, 63, 64})) == 0.0,
          "cycling blocks bit-identical");
}

void testRouting()
{
    std::printf("-- routing\n");
    // Main L 220, main R 330, aux L 440, aux R 550 Hz, all distinct.
    auto sig = [](uint64_t n, int ch, int port) {
        const double f = port == 0 ? (ch == 0 ? 220.0 : 330.0) : (ch == 0 ? 440.0 : 550.0);
        return static_cast<float>(0.3 * std::sin(6.283185307179586 * f * static_cast<double>(n) / 44100.0));
    };

    // Modulator choices 0..5 with the built-in voice; every pair must differ.
    std::vector<Run> modRuns;
    for (int src = 0; src <= 5; ++src)
    {
        Instance in;
        in.set(1, src);
        in.activate();
        Spec sc;
        sc.frames = 26460;
        sc.sig = sig;
        modRuns.push_back(render(in, sc));
        check(peakOf(modRuns.back()) > 0.005, "modulator routing produces sound");
        in.deactivate();
    }
    for (size_t i = 0; i < modRuns.size(); ++i)
        for (size_t j = i + 1; j < modRuns.size(); ++j)
            check(maxDiff(modRuns[i], modRuns[j]) > 1e-4, "each modulator source differs");

    // Carrier choices 0..6 with Mod In L+R.
    std::vector<Run> carRuns;
    for (int src = 0; src <= 6; ++src)
    {
        Instance in;
        in.set(2, src);
        in.activate();
        Spec sc;
        sc.frames = 26460;
        sc.sig = sig;
        carRuns.push_back(render(in, sc));
        check(peakOf(carRuns.back()) > 0.002, "carrier routing produces sound");
        in.deactivate();
    }
    for (size_t i = 0; i < carRuns.size(); ++i)
        for (size_t j = i + 1; j < carRuns.size(); ++j)
            check(maxDiff(carRuns[i], carRuns[j]) > 1e-4, "each carrier source differs");

    // Aux input alone (main silent) works as modulator.
    Instance in;
    in.set(1, 3); // Aux L+R
    in.activate();
    Spec sc;
    sc.frames = 26460;
    sc.sig = [](uint64_t n, int ch, int port) {
        if (port != 1)
            return 0.0f;
        return static_cast<float>(0.3 * std::sin(6.283185307179586 * (ch == 0 ? 660.0 : 880.0) * n / 44100.0));
    };
    const Run aux = render(in, sc);
    check(peakOf(aux) > 0.005, "aux input alone drives the vocoder");
    in.deactivate();

    // Hosts that feed no aux port at all (one input) still render the default routing.
    Instance one;
    one.activate();
    Spec sc2;
    sc2.frames = 22050;
    sc2.sig = sig;
    sc2.aux = false;
    const Run oneIn = render(one, sc2);
    check(peakOf(oneIn) > 0.005, "renders with a single input port");
    one.deactivate();

    // Simulate two panned sends on a single host port. Flip both channels and source
    // selections together. No internal oscillator setting may reach the output.
    auto splitRun = [&](bool reverse, int note, int mute) {
        Instance two;
        two.set(1, reverse ? 2 : 1);
        two.set(2, reverse ? 2 : 3);
        two.set(13, note);
        two.set(10, 0); // isolate the carrier from direct consonants and unvoiced noise
        two.set(23, 0);
        two.activate();
        Spec split;
        split.frames = 11025;
        split.aux = false;
        split.sig = [&](uint64_t frame, int ch, int port) {
            const int track = ch ^ int(reverse);
            return track == mute ? 0.f : sig(frame, track, port);
        };
        return render(two, split);
    };
    const Run stereo = splitRun(false, 45, -1);
    check(peakOf(stereo) > .001, "two-track SEND FX signal reaches output");
    Run reversed = splitRun(true, 45, -1);
    // Each output blends against its own dry input, including rounding at 100% Mix.
    std::swap(reversed.l, reversed.r);
    check(maxDiff(stereo, reversed) == 0, "swapped tracks with swapped inputs follow the same wet path");
    check(maxDiff(stereo, splitRun(false, 72, -1)) == 0, "external carrier ignores synth tuning");
    check(peakOf(splitRun(false, 45, 0)) < .00001 && peakOf(splitRun(false, 45, 1)) < .00001,
          "both modulator and external carrier are needed for voiced output");
}

void testDaft()
{
    std::printf("-- Daft, live pads and fixed insert\n");
    const auto route = [](Instance& v, uint32_t source) {
        const auto* ext = static_cast<const sixteen_plugin_audio_input_t*>(v.p->get_extension(v.p, SIXTEEN_EXT_AUDIO_INPUT));
        check(ext && ext->struct_size >= sizeof(*ext) && ext->version == SIXTEEN_AUDIO_INPUT_VERSION && ext->set_source,
              "optional instrument audio input");
        ext->set_source(v.p, source);
        const auto* np = static_cast<const clap_plugin_note_ports_t*>(v.p->get_extension(v.p, CLAP_EXT_NOTE_PORTS));
        clap_note_port_info_t info{};
        check(np && np->count(v.p, true) == 1 && np->get(v.p, 0, true, &info) &&
              (info.supported_dialects & CLAP_NOTE_DIALECT_CLAP) && (info.supported_dialects & CLAP_NOTE_DIALECT_MIDI),
              "one CLAP and MIDI input");
        check(v.preset("after-hours") && v.value(30) == 5 && v.value(13) == 57, "load After Hours");
    };
    const auto vowel = [](double hz, double rate) {
        return [=](uint64_t i, int ch, int port) {
            const double t = 6.283185307179586 * hz * i / rate;
            return ch || port ? 0.0f : float(.23 * std::sin(t) + .11 * std::sin(3 * t) + .07 * std::sin(6 * t));
        };
    };
    const auto pitch = [](const Run& r, double hz, double original, double rate) {
        auto power = [&](double f) { return goertzelHann(r.l, size_t(rate / 8), size_t(rate / 5), f, rate); };
        return power(hz) > 0.00003 && power(hz) > 80 * power(original);
    };
    for (double rate : {44100., 48000., 96000., 192000.})
    {
        Instance fx;
        route(fx, SIXTEEN_INPUT_TRACK);
        const auto bytes = fx.saveState();
        fx.set(30, 1);
        fx.loadState(bytes);
        check(fx.saveState() == bytes, "Daft state round trip");
        fx.activate(rate);
        Spec s;
        s.frames = size_t(rate * 0.34);
        s.aux = false;
        s.sig = vowel(143, rate);
        check(pitch(render(fx, s), 220, 143, rate), "lock a low voice to A3");
        fx.p->reset(fx.p);
        s.sig = vowel(59, rate);
        check(pitch(render(fx, s), 220, 59, rate), "lock a low phrase ending to A3");
        fx.p->reset(fx.p);
        s.sig = vowel(349, rate);
        check(pitch(render(fx, s), 220, 349, rate), "lock a high voice to A3");
    }

    // A changing glottal pulse excites three fixed vowel resonances.
    // Locking a stationary sine alone misses pitch flutter on real syllables.
    {
        Instance voice;
        route(voice, SIXTEEN_INPUT_TRACK);
        voice.activate();
        Spec moving;
        moving.frames = 44100;
        moving.aux = false;
        std::vector<float> samples(moving.frames);
        constexpr double tau = 6.283185307179586;
        double phase = 0;
        struct Formant
        {
            double a, b, gain, y = 0, z = 0;
            Formant(double hz, double width, double g) : gain(g)
            {
                const double decay = std::exp(-0.5 * tau * width / 44100);
                a = 2 * decay * std::cos(tau * hz / 44100);
                b = decay * decay;
            }
            double run(double pulse)
            {
                const double out = a * y - b * z + gain * pulse;
                z = y;
                return y = out;
            }
        } low(690, 94, .020), mid(1180, 110, .018), high(2530, 150, .014);
        for (size_t i = 0; i < samples.size(); ++i)
        {
            const double t = tau * i / 44100;
            phase += (158 + 52 * std::sin(1.25 * t) + 12 * std::sin(5.7 * t)) / 44100;
            const double pulse = phase >= 1 ? 1 : 0;
            phase -= pulse;
            samples[i] = float(low.run(pulse) + mid.run(pulse) + high.run(pulse));
        }
        moving.sig = [&](uint64_t f, int, int) { return samples[f]; };
        const auto out = render(voice, moving);
        // Compare adjacent periods at the requested A3, with fractional lag.
        constexpr double period = 44100.0 / 220;
        double cross = 0, energy = 0;
        for (size_t i = 4410; i < out.l.size(); ++i)
        {
            const size_t j = i - size_t(period);
            const double a = out.l[i];
            const double b = out.l[j] + (period - size_t(period)) * (out.l[j - 1] - out.l[j]);
            cross += 2 * a * b;
            energy += a * a + b * b;
        }
        std::printf("  moving vowel correlation %.4f\n", cross / energy);
        check(energy > 10 && cross > 0.92 * energy, "hold A3 through a changing vowel pitch");
    }
    // A fixed-level glissando goes through unison and up beyond an
    // octave of correction. Small slices of the input must not make
    // the held note pump. Check tracking of a deliberate level change too.
    {
        Instance voice;
        route(voice, SIXTEEN_INPUT_TRACK);
        voice.activate();
        Spec sweep;
        sweep.aux = false;
        sweep.frames = 88200;
        sweep.sig = [](uint64_t f, int, int) {
            const double t = 6.283185307179586 * f / 44100;
            const double p = 158 * t - 52 / 1.25 * std::cos(1.25 * t) - 12 / 5.7 * std::cos(5.7 * t) + 5.0 / 3 * std::sin(3 * t);
            const double scale = f < 61740 ? 1 : 0.25;
            return float(scale * (0.20 * std::sin(p) + 0.11 * std::sin(3 * p) + 0.07 * std::sin(6 * p)));
        };
        const auto lock = render(voice, sweep);
        std::vector<double> levels;
        for (size_t f = 5292; f + 2005 < 61740; f += 441)
            levels.push_back(rmsOf(lock, f, f + 2005)); // ten cycles at A3
        std::sort(levels.begin(), levels.end());
        const auto quiet = levels[levels.size() / 10], loud = levels[levels.size() * 9 / 10];
        const auto tail = rmsOf(lock, 70560, 85995);
        std::printf("  constant-input A3 spread %.2f dB, quiet phrase %.3f rms\n", 20 * std::log10(loud / quiet), tail);
        check(quiet > .07 && loud < 1.23 * quiet, "steady level through a wide sustained pitch bend");
        check(tail > 0.16 * quiet && tail < 0.40 * quiet, "vowel compensation preserves the singer's dynamics");
    }
    // Listen for a cut in the delayed vowel as well as at the button
    // edge. The worst splice can be a full analysis window later.
    {
        for (int test = 0; test < 4; ++test)
        {
            Instance voice;
            route(voice, SIXTEEN_INPUT_TRACK);
            voice.set(17, 0);
            if (test == 1)
            {
                voice.set(13, 38);
                voice.set(3, 12);
            }
            voice.activate();
            Spec jumps;
            jumps.aux = false;
            jumps.frames = 44100;
            jumps.sig = vowel(test == 1 ? 103 : test == 2 ? 165 : 143, 44100);
            if (test == 3)
                jumps.sig = [](uint64_t i, int, int) { return float(.26 * std::sin(6.283185307179586 * i * 2800 / 44100)); };
            for (unsigned i = 6097, n = 0; i < jumps.frames - 4000; i += 3331, ++n)
                jumps.events.push_back(test == 2 ? Event{i, 13, n % 2 ? 75. : 37.} : Event{i, 9, n % 2 ? 0. : 1.});
            jumps.events.push_back({40997, 9, 0});
            const auto out = render(voice, jumps);
            double jump = 0;
            for (size_t i = 5000; i < out.l.size(); ++i)
                jump = std::max(jump, std::fabs(double(out.l[i]) - out.l[i - 1]));
            std::printf("  largest sample step %d %.5f\n", test, jump);
            check(peakOf(out) > .1 && jump < (test == 3 ? .12 : .05), "no hard cut on Hold or fast changes");
            if (test == 1)
            {
                voice.p->reset(voice.p);
                jumps.blocks = {1, 31, 7, 64, 15};
                check(maxDiff(out, render(voice, jumps)) < 1e-6, "Hold crossfade survives irregular blocks");
            }
        }
    }

    // A held key keeps its pitch as a new harmony joins. Even a long
    // glide must never pull the first live note up from the saved A3.
    {
        Instance pads;
        route(pads, SIXTEEN_INPUT_EXTERNAL);
        pads.set(17, 1);
        pads.activate();
        Spec warm;
        warm.frames = 11025;
        warm.sig = vowel(153, 44100);
        render(pads, warm);
        clap_event_midi_t press{{sizeof press, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0}, 0, {0x90, 60, 127}};
        const auto first = render(pads, warm, &press.header);
        press.data[1] = 67;
        const auto both = render(pads, warm, &press.header);
        auto tone = [](const Run& r, double hz) { return goertzelHann(r.l, 1100, 4400, hz); };
        check(tone(first, 261.625565) > 0.0001 && tone(first, 261.625565) > 80 * tone(first, 220),
              "live note attacks on the played pitch");
        check(tone(both, 261.625565) > 0.00003 && tone(both, 391.995436) > 0.00003,
              "second pad joins the first without stealing its pitch");
    }

    Instance live, fx;
    route(live, SIXTEEN_INPUT_EXTERNAL);
    route(fx, SIXTEEN_INPUT_TRACK);
    const auto bytes = live.saveState();
    live.activate();
    fx.activate();
    const auto uiTest = [&] {
        Surface surface(780, 285);
        live.screen->on_open(live.p, 780, 285);
        std::vector<sixteen_screen_rect_t> rects;
        uint32_t n;
        check(screenDirtyOk(live, surface, true, 1, n, rects), "live input panel");
        clap_remote_controls_page_t bank{};
        check(live.pages->get(live.p, 0, &bank) && bank.param_ids[0] == 14 && bank.param_ids[1] == 17,
              "pads provide pitch, first knobs give fine tune and glide");
        for (int selection : {1, 2, 0})
        {
            const int x = 454 + 89 * selection; // L+R, L, R on the IN/OUT page
            check(live.screen->touch(live.p, SIXTEEN_TOUCH_DOWN, 630, 24) && live.screen->touch(live.p, SIXTEEN_TOUCH_UP, 630, 24) &&
                  live.screen->touch(live.p, SIXTEEN_TOUCH_DOWN, x, 74) && live.screen->touch(live.p, SIXTEEN_TOUCH_UP, x, 74),
                  "select live input");
            check(live.value(1) == selection && live.value(13) == 57, "input selection leaves saved pitch alone");
            check(screenDirtyOk(live, surface, false, 1, n, rects) && n == 1, "repaint live selector");
        }
        live.screen->on_close(live.p);
    };
    uiTest();

    Spec s;
    s.frames = 16000;
    s.sig = vowel(160, 44100);
    check(peakOf(render(live, s)) == 0, "closed pads do not monitor the microphone");
    clap_event_note_t note{};
    note.header = {sizeof note, 7, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0};
    note.note_id = 8;
    note.key = 60;
    note.velocity = 1;
    check(pitch(render(fx, s, &note.header), 220, 160, 44100), "insert stays on its saved note");
    auto c = render(live, s, &note.header);
    check(peakOf(c, 0, 7) == 0 && pitch(c, 261.625565, 160, 44100), "pad at frame seven opens C4");
    note.note_id = 9;
    note.key = 64;
    const auto chord = render(live, s, &note.header);
    check(pitch(chord, 261.625565, 160, 44100) && pitch(chord, 329.627557, 160, 44100), "two pads shift one voice");
    note.header.type = CLAP_EVENT_NOTE_OFF;
    check(pitch(render(live, s, &note.header), 261.625565, 160, 44100), "release E4, keep C4");
    note.header.type = CLAP_EVENT_NOTE_CHOKE;
    note.note_id = note.port_index = note.key = note.channel = -1;
    check(peakOf(render(live, s, &note.header), 256) == 0, "choke shuts the live gate");
    clap_event_midi_t midi{{sizeof midi, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0}, 0, {0x93, 62, 127}};
    Spec gap;
    gap.frames = 8192;
    render(live, gap, &midi.header);
    check(pitch(render(live, s), 293.664768, 160, 44100), "MIDI note survives silence between words");
    midi.data[2] = 0;
    check(peakOf(render(live, s, &midi.header), 256) == 0, "velocity zero releases MIDI note");
    check(live.saveState() == bytes, "playing never rewrites the patch");

    fx.p->reset(fx.p);
    s.events = {{5013, 13, 60}, {7503, 25, 67}, {9927, 3, 2}, {10543, 25, 0}};
    auto reference = render(fx, s);
    fx.loadState(bytes);
    fx.p->reset(fx.p);
    s.blocks = {1, 13, 7, 64, 19};
    auto irregular = render(fx, s);
    check(maxDiff(reference, irregular) < 1e-6, "pitch, chord and colour changes survive block splits");
    fx.loadState(bytes);
    fx.p->reset(fx.p);
    s.events = {{5100, 9, 1}, {10600, 9, 0}};
    s.spans = {{0, 5500}};
    auto hold = render(fx, s);
    check(rmsOf(hold, 8000, 10200) > 0.02 && hold.sleeps > 0, "hold sustains a vowel then releases to sleep");
    fx.p->reset(fx.p);
    s.spans.clear();
    s.events.clear();
    s.sig = [](uint64_t f, int, int) { return float(0.18 * std::sin(6.283185307179586 * f * 7300 / 44100)); };
    auto hiss = render(fx, s);
    check(goertzelHann(hiss.l, 5000, 10000, 7300) > 0.001 && goertzelHann(hiss.l, 5000, 10000, 220) < 1e-6,
          "unvoiced highs stay unshifted");
}

void testPedal()
{
    std::printf("-- sustain pedal in every keyed mode\n");
    // As DriftOS sends them: pads and steps on channel 1, a keyboard and its pedal on the track's own channel.
    struct Event
    {
        clap_event_note_t note{};
        clap_event_midi_t midi{};
        bool isMidi = false, none = false;
        const clap_event_header_t* header() const { return none ? nullptr : isMidi ? &midi.header : &note.header; }
    };
    const auto note = [](uint16_t type, int key, int id, int channel = 0) {
        Event e;
        const auto at = int16_t(id < 0 ? -1 : 0);
        e.note = {{sizeof e.note, 0, CLAP_CORE_EVENT_SPACE_ID, type, 0}, id, at, int16_t(id < 0 ? -1 : channel), int16_t(key), 1};
        return e;
    };
    const auto on = [&](int key, int channel = 0) { return note(CLAP_EVENT_NOTE_ON, key, key, channel); };
    const auto off = [&](int key, int channel = 0) { return note(CLAP_EVENT_NOTE_OFF, key, key, channel); };
    const auto cc = [](int number, int value, int status = 0xb3) {
        Event e;
        e.isMidi = true;
        e.midi = {{sizeof e.midi, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0}, 0, {uint8_t(status), uint8_t(number), uint8_t(value)}};
        return e;
    };
    const Event down = cc(64, 127), up = cc(64, 0), wait = [] { Event e; e.none = true; return e; }();
    constexpr uint64_t step = 2048;
    const auto talk = makeTalk(88200);
    const auto play = [&](double mode, const std::vector<Event>& events) {
        Instance in;
        in.set(30, mode);
        static_cast<const sixteen_plugin_audio_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_AUDIO_INPUT))->set_source(in.p, SIXTEEN_INPUT_EXTERNAL);
        in.activate();
        Spec s;
        s.frames = step;
        Run all;
        uint64_t at = 0;
        s.sig = [&](uint64_t f, int, int) { return talk[(f + at + 41000) % talk.size()]; };
        for (const auto& e : events)
        {
            const Run part = render(in, s, e.header());
            all.l.insert(all.l.end(), part.l.begin(), part.l.end());
            all.r.insert(all.r.end(), part.r.begin(), part.r.end());
            at += step;
        }
        return all;
    };
    const auto same = [&](double mode, const std::vector<Event>& a, const std::vector<Event>& b, const char* what, int line = __builtin_LINE()) {
        const Run x = play(mode, a), y = play(mode, b);
        check(rmsOf(x, step, 3 * step) > 1e-4, "the notes sound", line);
        check(x.l == y.l && x.r == y.r, what, line);
    };
    for (double mode : {0, 1, 2, 3, 4, 5})
    {
        same(mode, {on(48), wait, down, off(48), wait, up, wait}, {on(48), wait, wait, wait, wait, off(48), wait}, "the pedal stands in for the key");
        same(mode, {down, on(48, 3), off(48, 3), on(55), off(55), up, wait},
             {wait, on(48, 3), wait, on(55), wait, note(CLAP_EVENT_NOTE_OFF, -1, -1), wait}, "a keyboard and the pads both ring until it lifts");
        const Run ends = play(mode, {down, on(48), off(48), wait, up, wait, wait, wait, wait, wait, wait, wait, wait, wait, wait, wait, wait});
        check(peakOf(ends, 16 * step, 17 * step) == 0, "and nothing rings on");
    }
    same(0, {down, on(48), on(55), off(48), up, wait}, {wait, on(48), on(55), wait, off(48), wait}, "a key still down outlasts the pedal");
    same(0, {cc(64, 64), on(48), off(48), wait}, {wait, on(48), wait, wait}, "64 is down");
    same(0, {cc(64, 63), on(48), off(48), wait}, {wait, on(48), off(48), wait}, "63 is up");
    same(0, {down, on(48), off(48), cc(121, 0), wait}, {wait, on(48), wait, off(48), wait}, "a controller reset lifts it");
    same(0, {down, cc(48, 90, 0x93), cc(48, 0, 0x93), wait, up}, {wait, cc(48, 90, 0x93), wait, wait, cc(48, 64, 0x83)}, "plain MIDI notes ring too");
    // What a host stops with ends the notes, pedal or not. The foot is still down for the next ones.
    for (const Event& stop : {note(CLAP_EVENT_NOTE_OFF, -1, -1), note(CLAP_EVENT_NOTE_CHOKE, -1, -1)})
        same(0, {down, on(48), off(48), stop, on(52), off(52), wait}, {wait, on(48), wait, stop, on(52), wait, wait}, "a stop ends what the pedal holds");
    same(0, {down, on(48), note(CLAP_EVENT_NOTE_CHOKE, 48, 48), wait}, {wait, on(48), off(48), wait}, "a note cut off by itself does not ring");
    same(0, {down, on(48), off(48), cc(123, 0, 0xb0), wait}, {wait, on(48), wait, off(48), wait}, "and so does all notes off");
    // Played again under the pedal a key is one note, not two.
    same(0, {down, on(48), off(48), on(48), off(48), up, wait}, {wait, on(48), wait, wait, wait, off(48), wait}, "a key played again is one note");
    // Five voices: the pedal's oldest note makes way, and the bass under the finger stays.
    std::vector<Event> run{down, on(36), on(48), off(48), on(52), off(52), on(55), off(55), on(59), off(59), on(64), wait, wait, wait, wait, up, wait, wait, wait, wait, wait};
    const Run bass = play(0, run);
    run[1] = wait;
    const Run none = play(0, run);
    const auto level = [](const Run& r, uint64_t from, int key) { return goertzelHann(r.l, from * step, 4 * step, 440 * std::exp2((key - 69) / 12.)); };
    std::printf("  bass under the pedal %.1e (without it %.1e), after it lifts %.1e (%.1e)\n", level(bass, 11, 36), level(none, 11, 36), level(bass, 17, 36), level(none, 17, 36));
    check(level(bass, 11, 36) > 10 * level(none, 11, 36) && level(bass, 17, 36) > 10 * level(none, 17, 36), "a held bass outlives the pedal's notes");
    check(level(bass, 11, 52) > 10 * level(bass, 17, 52), "which end as it lifts");
    // A second 48 in the chord would be a fourth voice and turn the others down (Clockwork shows it best).
    const Run chord = play(4, {down, on(48), off(48), on(55), off(55), wait, wait, on(64), wait, wait, wait, wait});
    const Run again = play(4, {down, on(48), off(48), on(55), off(55), on(48), off(48), on(64), wait, wait, wait, wait});
    const double ratio = level(again, 8, 64) / level(chord, 8, 64);
    std::printf("  a chord with a key played again: %.2f of its level\n", ratio);
    check(ratio > .9 && ratio < 1.1, "nor does it thin out the chord");
}

void testPadChord()
{
    std::printf("-- one pad plays a chord\n");
    const auto talk = makeTalk(88200);
    struct Pad
    {
        int key;
        double bend = 0;
    };
    constexpr uint64_t settle = 22050, frames = 66150;
    using Patch = std::vector<std::pair<clap_id, double>>;
    const auto play = [&](const Patch& patch, int chord, const std::vector<Pad>& pads, std::vector<Event> events = {}, bool live = true) {
        Instance project, in;
        project.set(17, 0);
        project.set(18, 0);
        project.set(40, chord);
        for (auto [id, v] : patch)
            project.set(id, v);
        in.loadState(project.saveState());
        if (live)
            static_cast<const sixteen_plugin_audio_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_AUDIO_INPUT))->set_source(in.p, SIXTEEN_INPUT_EXTERNAL);
        in.activate();
        Spec s;
        s.frames = 64;
        s.sig = [](uint64_t, int, int) { return 0.f; };
        for (const Pad& pad : pads)
        {
            const clap_event_note_t on{{sizeof on, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0}, pad.key, 0, 0, int16_t(pad.key), 1};
            render(in, s, &on.header);
            const clap_event_note_expression_t bend{{sizeof bend, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_EXPRESSION, 0},
                                                    CLAP_NOTE_EXPRESSION_TUNING, pad.key, 0, 0, int16_t(pad.key), pad.bend};
            if (pad.bend)
                render(in, s, &bend.header);
        }
        s.frames = frames;
        s.sig = [&](uint64_t f, int, int) { return talk[(f + 41000) % talk.size()]; };
        s.events = std::move(events);
        return render(in, s);
    };
    const auto levelIn = [](const Run& r, double key, uint64_t from, uint64_t length) {
        return goertzelHann(r.l, from, length, 440 * std::exp2((key - 69) / 12.));
    };
    const auto level = [&](const Run& r, double key) { return levelIn(r, key, settle, frames - settle); };
    // The notes that sound within an octave of the pad. The harmonics of a chord stay out of the first octave.
    const auto sounds = [&](const Run& r, int root, std::vector<int> notes, const char* what, double tuning = 0, int line = __builtin_LINE()) {
        double least = 1e9, most = 0;
        for (int i = 0; i < 12; ++i)
        {
            const bool in = std::count(notes.begin(), notes.end(), root + i);
            double& side = in ? least : most;
            side = in ? std::min(side, level(r, root + i + tuning)) : std::max(side, level(r, root + i + tuning));
        }
        if (least < 4 * most)
            std::printf("  %s: a note of the chord at %.1e, another at %.1e\n", what, least, most);
        check(least > 4 * most, what, line);
    };
    const Patch intergalactic{{30, 2}};
    const struct { const char* name; std::vector<int> notes; } chords[] = {
        {"Solo", {48}}, {"Octave", {48, 60}}, {"Fifth", {48, 55}}, {"Sus 4", {48, 53, 55}}, {"Minor", {48, 51, 55}},
        {"Major", {48, 52, 55}}, {"Minor 7", {48, 51, 55, 58}}, {"Major 7", {48, 52, 55, 59}}};
    Instance names;
    for (int i = 0; i < 8; ++i)
    {
        char text[32];
        check(names.params->value_to_text(names.p, 40, i, text, sizeof text) && !std::strcmp(text, chords[i].name), "the chord's name");
        sounds(play(intergalactic, i, {{48}}), 48, chords[i].notes, chords[i].name);
    }
    const Run one = play(intergalactic, 1, {{48}}), solo = play(intergalactic, 0, {{48}});
    const auto even = [&](const Run& r) { return level(r, 60) / level(r, 48); };
    std::printf("  the second harmonic against the first: %.2f, with the octave %.2f\n", even(solo), even(one));
    check(even(one) > 1.5 * even(solo), "an octave above the pad");
    const struct { const char* name; Patch patch; } robots[] = {
        {"Classic", {{30, 0}}}, {"Clockwork", {{30, 4}}}, {"Crystal", {{30, 1}}}, {"Glass", {{30, 1}, {36, 1}}}, {"Daft", {{30, 5}}}};
    for (const auto& robot : robots)
    {
        const Run chord = play(robot.patch, 5, {{48}}), keys = play(robot.patch, 0, {{55}, {52}, {48}});
        sounds(chord, 48, {48, 52, 55}, robot.name);
        const double ratio = rmsOf(chord, settle, frames) / rmsOf(keys, settle, frames);
        std::printf("  %s: %.2f of the level of three pads\n", robot.name, ratio);
        check(ratio > .8 && ratio < 1.25, "one pad is as loud as three");
    }
    // The pad that was played last brings the chord. The others keep the voices that are left, and no note sounds twice.
    sounds(play(intergalactic, 5, {{50}, {48}}), 48, {48, 50, 52, 55}, "a second pad adds its own note");
    sounds(play(intergalactic, 7, {{49}, {51}, {48}}), 48, {48, 51, 52, 55, 59}, "the oldest pad makes way");
    const Run twice = play(intergalactic, 5, {{52}, {48}}), once = play(intergalactic, 5, {{48}});
    const double thin = level(twice, 48) / level(once, 48);
    check(thin > .9 && thin < 1.1, "a pad inside the chord is no second voice");
    // Above the highest note of the synth the chord folds down.
    const Run high = play(intergalactic, 5, {{94}}), alone = play(intergalactic, 0, {{94}});
    check(level(high, 86) > 10 * level(alone, 86) && level(high, 89) > 10 * level(alone, 89) && level(high, 98) < .2 * level(high, 86),
          "a chord stays within the synth's notes");
    // A bend belongs to its pad, and takes the chord with it.
    sounds(play(intergalactic, 5, {{48, .5}}), 48, {48, 52, 55}, "the whole chord bends", .5);
    const Run bent = play(intergalactic, 5, {{50, .5}, {48}});
    check(level(bent, 50.5) > 4 * level(bent, 50) && level(bent, 52) > 4 * level(bent, 52.5), "but not with another pad's bend");
    // The chord changes under a held pad.
    const Run changed = play(intergalactic, 0, {{48}}, {{settle, 40, 4}});
    check(levelIn(changed, 51, settle + 4410, 39690) > 10 * levelIn(changed, 51, 0, settle), "a new chord is heard at once");
    // With Glide the chord slides to the next pad as one.
    const auto slide = [&](double glide, int chord, double key) {
        Instance in;
        in.set(30, 2);
        in.set(17, glide);
        in.set(18, 0);
        in.set(40, chord);
        static_cast<const sixteen_plugin_audio_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_AUDIO_INPUT))->set_source(in.p, SIXTEEN_INPUT_EXTERNAL);
        in.activate();
        Run r;
        for (int pad : {48, 60})
        {
            const clap_event_note_t on{{sizeof on, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0}, pad, 0, 0, int16_t(pad), 1};
            Spec s;
            s.frames = 22016;
            s.sig = [&](uint64_t f, int, int) { return talk[(f + 41000) % talk.size()]; };
            r = render(in, s, &on.header);
        }
        return levelIn(r, key, 0, 6000);
    };
    const double jump = slide(0, 2, 67), glide = slide(1, 2, 67);
    std::printf("  the fifth of the next pad, at once: %.1e, with Glide %.1e\n", jump, glide);
    check(glide < .25 * jump, "a chord slides with its pad");
    // On any other track the keyboard's own chord is the one that counts.
    check(play(intergalactic, 5, {{48}}, {}, false).l == play(intergalactic, 0, {{48}}, {}, false).l, "and needs a track that the pads play");
    // Droid sings the pad's own note.
    const Run droid = play({{30, 3}}, 5, {{48}}), plain = play({{30, 3}}, 0, {{48}});
    check(droid.l == plain.l, "Droid has no chord");
}

void testPitchBend()
{
    std::printf("-- pitch bend in every keyed mode\n");
    using Bend = clap_event_note_expression_t;
    const auto tuning = [](double semitones, int channel, int id = -1) {
        return Bend{{sizeof(Bend), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_EXPRESSION, 0},
                    CLAP_NOTE_EXPRESSION_TUNING, id, 0, static_cast<int16_t>(channel), -1, semitones};
    };
    const auto wheel = [](int value, uint8_t channel) {
        return clap_event_midi_t{{sizeof(clap_event_midi_t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0},
                                0, {uint8_t(0xe0 | channel), uint8_t(value & 127), uint8_t(value >> 7)}};
    };
    const auto press = [](int key, int id, int channel) {
        return clap_event_note_t{{sizeof(clap_event_note_t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0},
                                 id, 0, static_cast<int16_t>(channel), static_cast<int16_t>(key), 1};
    };
    const auto hz = [](double pitch) { return 440 * std::exp2((pitch - 69) / 12); };
    const auto power = [&](const Run& out, double pitch) { return goertzelHann(out.l, 4096, 8192, hz(pitch)); };
    const auto expect = [&](const Run& out, double pitch, double other, const char* label) {
        const double want = power(out, pitch), unwanted = power(out, other);
        std::printf("  %s at %.2f Hz %.3g, alternative %.3g\n", label, hz(pitch), want, unwanted);
        check(want > 1e-7 && want > 5 * unwanted, label);
    };
    for (int mode = 0; mode <= 6; ++mode)
    {
        Instance in;
        check(in.preset("after-hours"), "load source test patch");
        const auto* ext = static_cast<const sixteen_plugin_audio_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_AUDIO_INPUT));
        ext->set_source(in.p, SIXTEEN_INPUT_EXTERNAL);
        in.set(30, mode == 6 ? 1 : mode);
        in.set(36, mode == 6 ? 1 : 0); // Future Crystal
        in.set(10, 0);
        in.set(17, 1); // long note glide must not slow bend
        in.set(23, 0); // Buzz
        const auto bytes = in.saveState();
        in.activate();
        Spec s;
        s.aux = false;
        s.frames = 16384;
        s.sig = [mode, &s](uint64_t frame, int, int) {
            const uint64_t f = frame + s.steadyBase;
            const double p = 6.283185307179586 * 143 * f / 44100;
            float x = float(.23 * std::sin(p) + .11 * std::sin(3 * p) + .07 * std::sin(6 * p));
            if (mode != 5)
            {
                uint64_t r = f * 0x9e3779b97f4a7c15ull;
                r = (r ^ (r >> 31)) * 0x94d049bb133111ebull;
                x += float(.16 * (double(r >> 11) / 9007199254740992.0 - 0.5));
            }
            return x;
        };
        const auto play = [&](const clap_event_header_t* e) {
            auto out = render(in, s, e);
            s.steadyBase += s.frames;
            return out;
        };
        std::printf("  mode %d\n", mode);
        const auto lead = press(60, 1, 0);
        const auto down = tuning(-2, 0);
        const auto up = wheel(13825, 0); // 14-bit bend, including the low byte
        const auto center = wheel(8192, 0);
        const auto otherChannel = tuning(2, 3);
        {
            Spec silent;
            silent.frames = 64;
            check(render(in, silent, &down.header).sleeps > 0, "wheel state received while idle");
        }
        expect(play(&lead.header), 58, 60, "held bend applies to a new pad");
        expect(play(&up.header), 60 + (13825 - 8192) / 4096.0, 60, "MIDI wheel bends held note");
        expect(play(&center.header), 60, 62, "MIDI wheel returns to center");
        expect(play(&otherChannel.header), 60, 62, "other channel leaves pad in tune");
        if (mode != 3)
        {
            const auto harmony = press(67, 2, 0);
            play(&harmony.header);
            const auto strip = tuning(2, 0);
            const auto chord = play(&strip.header);
            expect(chord, 62, 60, "CLAP strip bends the first chord note");
            expect(chord, 69, 67, "CLAP strip bends the second chord note");
            if (mode == 5)
            {
                const auto perNote = tuning(-2, 0, 1);
                const auto partial = play(&perNote.header);
                expect(partial, 58, 62, "CLAP tuning addresses the specified note ID");
                expect(partial, 69, 67, "per-note tuning leaves the other harmony in tune");
            }
            const auto release = tuning(0, 0);
            const auto straight = play(&release.header);
            expect(straight, 60, 62, "CLAP strip release centers the chord");
            expect(straight, 67, 69, "CLAP strip release centers the second note");
        }
        expect(play(&down.header), 58, 60, "CLAP strip bends a held pad down");
        check(in.saveState() == bytes, "bend is transient");
        in.p->reset(in.p);
        const auto reset = play(&lead.header);
        expect(reset, 60, 58, "reset clears performance tuning");
    }
}

void testVoicePitch()
{
    std::printf("-- built-in carrier voice\n");
    auto signal = [](uint64_t n, int, int port) {
        if (port != 0)
            return 0.0f;
        uint64_t x = n * 0x9E3779B97F4A7C15ull + 99;
        x ^= x >> 31;
        x *= 0x94D049BB133111EBull;
        x ^= x >> 29;
        return static_cast<float>(0.2 * (static_cast<double>(x >> 11) / 9007199254740992.0 * 2 - 1));
    };
    auto atNote = [&](double note, double freq) {
        Instance in;
        in.set(13, note);
        in.set(10, 0.0);  // no sibilance
        in.set(22, 0.0);  // no tolerance scatter
        in.set(15, 1.0);  // carrier LPF wide open (12 kHz)
        in.set(16, 0.0);  // no resonance
        in.set(23, 0);    // Buzz mode: voice note tracking without the hiss noise carrier
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = signal;
        const Run r = render(in, sc);
        in.deactivate();
        return goertzel(r.l, 11025, 22050, freq);
    };
    const double c3 = atNote(48, 130.8128);   // C3
    const double ds3 = atNote(51, 130.8128);  // D#3 measured at C3's frequency
    const double c3atDs3 = atNote(48, 155.5635);
    const double ds3atDs3 = atNote(51, 155.5635);
    std::printf("   note tracking: C3 note 130.8 Hz %.4f vs D#3 note 130.8 Hz %.4f; D#3 note 155.6 Hz %.4f vs C3 note 155.6 Hz %.4f\n",
                c3, ds3, ds3atDs3, c3atDs3);
    check(c3 > 4.0 * ds3, "C3 note sounds at 130.8 Hz, not D#3");
    check(ds3atDs3 > 4.0 * c3atDs3, "D#3 note sounds at 155.6 Hz, not C3");

    // Polyphony: Note2..Note5 add sounding voices. A C-major stack (C3 E3 G3 C4 E4) must put energy at every
    // chord tone, and clearing them (Off) must give the monophonic sound back.
    auto atChord = [&](bool chord, double freq) {
        Instance in;
        in.set(13, 48); // C3
        if (chord)
        {
            in.set(25, 52); // E3
            in.set(26, 55); // G3
            in.set(27, 60); // C4
            in.set(28, 64); // E4
        }
        in.set(10, 0.0);
        in.set(22, 0.0);
        in.set(15, 1.0);
        in.set(16, 0.0);
        in.set(23, 0); // Buzz mode
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = signal;
        const Run r = render(in, sc);
        in.deactivate();
        return goertzel(r.l, 11025, 22050, freq);
    };
    const double chordFreqs[5] = {130.8128, 164.8138, 195.9977, 261.6256, 329.6276};
    double chordMin = 1e30;
    for (double f : chordFreqs)
        chordMin = std::min(chordMin, atChord(true, f));
    const double monoE4 = atChord(false, 329.6276);
    std::printf("   poly chord: weakest chord tone %.3e, monophonic E4 %.3e\n", chordMin, monoE4);
    check(chordMin > 3.0 * monoE4, "five voices sound together (chord tones present, mono lacks them)");
    {
        // Level: the five-voice sum is normalised by the sounding count, so the overall RMS stays comparable
        // to the monophonic patch (within a factor of two either way).
        auto renderChord = [&](bool chord) {
            Instance in;
            in.set(13, 48);
            if (chord)
            {
                in.set(25, 52);
                in.set(26, 55);
                in.set(27, 60);
                in.set(28, 64);
            }
            in.set(10, 0.0);
            in.set(22, 0.0);
            in.set(15, 1.0);
            in.set(16, 0.0);
            in.set(23, 0);
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = signal;
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        const Run rm = renderChord(false), rc = renderChord(true);
        const double rmsM = rmsOf(rm, 11025, 44100), rmsC = rmsOf(rc, 11025, 44100);
        std::printf("   poly level: RMS mono %.4f, chord %.4f\n", rmsM, rmsC);
        check(maxDiff(rm, rc) > 1e-3, "chord voices change the sound");
        check(rmsC > 0.5 * rmsM && rmsC < 2.0 * rmsM, "chord level stays comparable to monophonic");
    }
}

void testFutureMode()
{
    std::printf("-- Future (digital) mode\n");
    // Talk modulator, voice carrier: Future must sound (levels sane), and its per-band Gate must shut the
    // bands on silence while Gate 0 keeps them open.
    auto sigTalk = [](uint64_t n, int, int port) {
        if (port != 0)
            return 0.0f;
        uint64_t x = n * 0x9E3779B97F4A7C15ull + 7;
        x ^= x >> 31;
        x *= 0x94D049BB133111EBull;
        x ^= x >> 29;
        const double t = static_cast<double>(n) / 44100.0;
        return static_cast<float>(0.25 * std::sin(6.283185307179586 * 220.0 * t) +
                                  0.08 * (static_cast<double>(x >> 11) / 9007199254740992.0 * 2 - 1));
    };
    auto runFuture = [&](double gate, double shift) {
        Instance in;
        in.set(30, 1); // Future
        in.set(29, gate);
        in.set(3, shift);
        in.set(22, 0.0);
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = sigTalk;
        const Run r = render(in, sc);
        in.deactivate();
        return r;
    };
    const Run open = runFuture(0.0, 0.0);
    const Run gated = runFuture(1.0, 0.0);
    const double rmsOpen = rmsOf(open, 11025, 44100), rmsGated = rmsOf(gated, 11025, 44100);
    std::printf("   future: gate-open RMS %.4f, gate-closed RMS %.4f\n", rmsOpen, rmsGated);
    check(rmsOpen > 0.005, "Future mode sounds with the gate open");
    // With Gate=1 the strong bands of this signal legitimately exceed thr=0.25 power and pass;
    // the quiet bands and the noise floor are shut. 0.75x proves the denoise without demanding
    // the old follower's exact trajectory (the attack/release poles now hold peaks longer).
    check(rmsGated < 0.75 * rmsOpen, "the Future gate shuts quiet bands (denoising)");
    // Formant shift: synthesis edges move by Shift; +5 st must change the sound audibly and keep it sounding.
    const Run shifted = runFuture(0.0, 5.0);
    const double rmsShifted = rmsOf(shifted, 11025, 44100);
    std::printf("   future: formant +5 st RMS %.4f, differs from unshifted\n", rmsShifted);
    check(rmsShifted > 0.005 && maxDiff(open, shifted) > 1e-3, "Future formant shift changes the sound");

    // Expressiveness pass (rev 17): band separation and dynamics.
    // (a) A 600 Hz modulator must open the matching carrier partial more strongly than 1800 Hz.
    // (b) A quiet modulator must come out quiet: the subtractive gate preserves the envelope's own
    //     level instead of normalising every band to unity.
    // (c) DIRECT highs follow the sound: an 8 kHz modulator (unvoiced) gets far more 8-9.5 kHz output
    //     than a 220 Hz voiced modulator at the same Sibilance.
    {
        auto toneRun = [&](double freq, double amp, double sib) {
            Instance in;
            in.set(30, 1);
            in.set(29, 0.0);
            in.set(10, sib);
            in.set(22, 0.0);
            in.set(15, 1.0);
            in.set(16, 0.0);
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = [=](uint64_t n, int, int port) {
                if (port != 0)
                    return 0.0f;
                const double t = static_cast<double>(n) / 44100.0;
                return static_cast<float>(amp * std::sin(6.283185307179586 * freq * t));
            };
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        const Run loud = toneRun(220.0, 0.3, 0.0);
        const Run quiet = toneRun(220.0, 0.03, 0.0);
        const double rmsLoud = rmsOf(loud, 11025, 44100), rmsQuiet = rmsOf(quiet, 11025, 44100);
        std::printf("   future dynamics: loud RMS %.4f, quiet(-20dB) RMS %.4f\n", rmsLoud, rmsQuiet);
        check(rmsQuiet < 0.25 * rmsLoud, "Future preserves envelope dynamics (no unity clamp)");
         const Run hi8k = toneRun(8000.0, 0.3, 1.0);
        const Run voiced = toneRun(220.0, 0.3, 1.0);
        const double hiE = goertzel(hi8k.l, 11025, 22050, 8000.0) + goertzel(hi8k.l, 11025, 22050, 9500.0);
        const double voE = goertzel(voiced.l, 11025, 22050, 8000.0) + goertzel(voiced.l, 11025, 22050, 9500.0);
        std::printf("   future highs: 8kHz mod %.3e vs voiced mod %.3e\n", hiE, voE);
        check(hiE > 4.0 * voE, "Future DIRECT highs follow unvoiced content, tucked under vowels");

        // Attack/Release reach the Future follower (rev 18): with Release pinned long, a slow
        // Attack must rise slower than a fast one, and a long Release must tail longer.
        auto envRun = [&](double attackV, double releaseV) {
            Instance in;
            in.set(30, 1);
            in.set(29, 0.0);
            in.set(7, attackV);
            in.set(8, releaseV);
            in.set(2, 4); // Carrier = Aux L+R (noise: output level follows the envelope directly)
            in.set(10, 0.0);
            in.set(22, 0.0);
            in.activate();
            Spec sc;
            sc.frames = 66150;
            // No spans: the modulator alone is gated to 0.10..0.80 s inside sig, so the noise
            // carrier keeps sounding through the release tail (a span would silence it too).
            sc.sig = [&](uint64_t n, int ch, int port) {
                if (port == 0)
                {
                    if (n < 4410 || n >= 35280)
                        return 0.0f;
                    const double t = static_cast<double>(n) / 44100.0 - 0.1;
                    return static_cast<float>(0.3 * std::sin(6.283185307179586 * 440.0 * t));
                }
                uint64_t x = n * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(ch + 5) * 0xBF58476D1CE4E5B9ull;
                x ^= x >> 31;
                x *= 0x94D049BB133111EBull;
                x ^= x >> 29;
                return static_cast<float>(0.25 * (static_cast<double>(x >> 11) / 9007199254740992.0 * 2.0 - 1.0));
            };
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        const Run fastA = envRun(0.05, 1.0);
        const Run slowA = envRun(1.0, 1.0);
        auto attackMs = [&](const Run& r) {
            const double steady = rmsOf(r, 26460, 30870);
            for (size_t a = 4410; a + 220 <= 35280; a += 110)
                if (rmsOf(r, a, a + 220) > 0.5 * steady)
                    return static_cast<double>(a - 4410) / 44.1;
            return 999.0;
        };
        const double faMs = attackMs(fastA), saMs = attackMs(slowA);
        std::printf("   future attack: fast %.1f ms, slow %.1f ms\n", faMs, saMs);
        check(saMs > faMs + 8.0, "Future Attack control changes the envelope rise");
        const Run shortR = envRun(0.05, 0.05);
        const Run longR = envRun(0.05, 1.0);
        const double tailS = rmsOf(shortR, 44100, 52920), tailL = rmsOf(longR, 44100, 52920);
        std::printf("   future release tail: short %.4f, long %.4f\n", tailS, tailL);
        check(tailL > 5.0 * tailS && tailL > 1e-3, "Future Release control changes the tail");

        // The A2 saw has neither measured frequency. Put both
        // measured frequencies in the carrier and test leakage relative to
        // the wanted band, so a quieter patch cannot pass by gain alone.
        auto sharpRun = [&](double sharpV) {
            Instance in;
            in.set(30, 1);
            in.set(29, 0.0);
            in.set(5, sharpV);
            in.set(10, 0.0);
            in.set(22, 0.0);
            in.set(1, 1); // speech on L
            in.set(2, 3); // test carrier on R
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = [&](uint64_t n, int ch, int port) {
                if (port != 0)
                    return 0.0f;
                const double t = static_cast<double>(n) / 44100.0;
                const double phase = 6.283185307179586 * t;
                return static_cast<float>(ch ? 0.03 * (std::sin(600 * phase) + std::sin(1800 * phase))
                                             : 0.15 * std::sin(600 * phase));
            };
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        const auto focused = sharpRun(0.5);
        const double at600 = goertzel(focused.l, 11025, 22050, 600.0);
        const double at1800 = goertzel(focused.l, 11025, 22050, 1800.0);
        std::printf("   Future dual tone: %.5g wanted, %.5g leakage\n", at600, at1800);
        check(at600 > 1e-5 && at600 > 10 * at1800, "Future isolates the matching carrier partial");
        const Run blunt = sharpRun(0.0);
        const Run sharpest = sharpRun(1.0);
        const double leakBlunt = goertzel(blunt.l, 11025, 22050, 1800.0) / goertzel(blunt.l, 11025, 22050, 600.0);
        const double leakSharp = goertzel(sharpest.l, 11025, 22050, 1800.0) / goertzel(sharpest.l, 11025, 22050, 600.0);
        std::printf("   future sharp: 1800 Hz leakage Sharp0 %.3e, Sharp100 %.3e\n", leakBlunt, leakSharp);
        check(leakSharp < 0.25 * leakBlunt, "Future Sharp control changes band selectivity");
    }
    // Retro is untouched: with Mode 0 the same render must match the pre-Future behaviour measurably
    // (it must at least differ from Future, and its hiss discriminator still opens on unvoiced sounds).
    {
        Instance in;
        in.set(30, 0);
        in.set(22, 0.0);
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = sigTalk;
        const Run r = render(in, sc);
        in.deactivate();
        check(maxDiff(r, open) > 1e-3, "Retro and Future sound different");
    }

    // Intergalactic has its own eleven analysis and synthesis channels.
    {
        auto runMode = [&](int mode, double freq, double amp) {
            Instance in;
            in.set(30, mode);
            in.set(29, 0.35);
            in.set(10, 0.4);
            in.set(22, 0.0);
            in.set(15, 1.0);
            in.set(16, 0.0);
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = [=](uint64_t n, int, int port) {
                if (port != 0)
                    return 0.0f;
                const double t = static_cast<double>(n) / 44100.0;
                return static_cast<float>(amp * std::sin(6.283185307179586 * freq * t));
            };
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        const Run vfVoiced = runMode(2, 220.0, 0.3);
        const Run futVoiced = runMode(1, 220.0, 0.3);
        std::printf("   intergalactic: voiced RMS %.4f (Future %.4f)\n", rmsOf(vfVoiced, 11025, 44100),
                    rmsOf(futVoiced, 11025, 44100));
        check(rmsOf(vfVoiced, 11025, 44100) > 0.005, "Intergalactic mode sounds on a voiced modulator");
        check(maxDiff(vfVoiced, futVoiced) > 1e-3, "Intergalactic sounds different from Future");
        // Measure incoherent energy over the entire interval. A single
        // off-harmonic FFT bin is not a measure of broadband noise.
        // VUD: an 8 kHz (unvoiced) modulator must produce broadband noise energy in Intergalactic -
        // measured as total RMS minus the coherent 8 kHz tone energy, must exceed Future's.
        const Run vf8k = runMode(2, 8000.0, 0.3);
        const Run fut8k = runMode(1, 8000.0, 0.3);
        auto noiseFloor = [](const Run& r) {
            const double tone = goertzel(r.l, 11025, 22050, 8000.0);
            const double level = rmsOf(r, 11025, 33075);
            return level * level - 2.0 * tone; // goertzel returns squared amplitude / 4
        };
        const double vfNoise = noiseFloor(vf8k), futNoise = noiseFloor(fut8k);
        std::printf("   intergalactic vud: noise power %.3e (Future %.3e)\n", vfNoise, futNoise);
        check(vfNoise > 4.0 * futNoise, "Intergalactic VUD adds noise on unvoiced modulators");
        // Block-split invariance in Intergalactic mode (the discriminator must be sample-aligned):
        // 1-frame and 64-frame renders of the same patch must be bit-identical.
        {
            auto renderBlocks = [&](std::vector<uint32_t> blocks) {
                Instance in;
                in.set(30, 2);
                in.set(29, 0.35);
                in.set(10, 0.4);
                in.set(22, 0.0);
                in.activate();
                Spec sc;
                sc.frames = 22050;
                sc.blocks = std::move(blocks);
                sc.sig = [](uint64_t n, int, int port) {
                    if (port != 0)
                        return 0.0f;
                    const double t = static_cast<double>(n) / 44100.0;
                    uint64_t x = n * 0x9E3779B97F4A7C15ull + 7;
                    x ^= x >> 31;
                    x *= 0x94D049BB133111EBull;
                    x ^= x >> 29;
                    return static_cast<float>(0.25 * std::sin(6.283185307179586 * 220.0 * t) +
                                              0.08 * (static_cast<double>(x >> 11) / 9007199254740992.0 * 2 - 1));
                };
                const Run r = render(in, sc);
                in.deactivate();
                return r;
            };
            const Run a = renderBlocks({});
            const Run b = renderBlocks({1});
            const Run c = renderBlocks({13, 64, 7, 41, 1, 29, 64, 3});
            check(maxDiff(a, b) == 0.0, "Intergalactic 1-frame blocks bit-identical");
            check(maxDiff(a, c) == 0.0, "Intergalactic random blocks bit-identical");
        }
    }

    // Robo mode (rev 24): pitch/formant engine, Droid and Lex styles.
    {
        auto renderRobo = [&](int style, double note, const std::function<float(uint64_t, int, int)>& sig) {
            Instance in;
            in.set(30, 3);
            in.set(31, style);
            in.set(13, note);
            in.set(10, 0.25);
            in.set(22, 0.0);
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = sig;
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        auto toneSig = [](double freq) {
            return [=](uint64_t n, int, int port) {
                if (port != 0)
                    return 0.0f;
                const double t = static_cast<double>(n) / 44100.0;
                return static_cast<float>(0.3 * std::sin(6.283185307179586 * freq * t));
            };
        };
        // Droid style: the output pitch is fixed by Note, whatever the input sings.
        const Run droidA = renderRobo(0, 45.0, toneSig(220.0));
        const Run droidB = renderRobo(0, 45.0, toneSig(330.0));
        // Droid style: the output pitch is fixed by Note, whatever the input sings. The formant bank
        // rejects the 110 Hz fundamental itself (it rings at its resonances), so pitch is judged by
        // periodicity: normalised autocorrelation at the robot period (401 samples = 110 Hz at
        // 44.1 kHz) must beat the input periods (200 samples = 220 Hz) for both inputs.
        auto autocorrAt = [](const Run& r, size_t from, size_t len, uint32_t lag) {
            double num = 0.0, den = 0.0;
            for (size_t i = from; i + lag < from + len; ++i)
            {
                num += static_cast<double>(r.l[i]) * r.l[i + lag];
                den += static_cast<double>(r.l[i]) * r.l[i];
            }
            return den > 0.0 ? num / den : 0.0;
        };
        const double ac110a = autocorrAt(droidA, 22050, 22050, 401);
        const double ac220a = autocorrAt(droidA, 22050, 22050, 200);
        const double ac110b = autocorrAt(droidB, 22050, 22050, 401);
        std::printf("   robo droid: autocorr@110Hz %.3f, @220Hz %.3f, droidB@110Hz %.3f\n", ac110a, ac220a, ac110b);
        check(ac110a > ac220a && ac110a > 0.25, "Robo Droid pitch is fixed by Note, independent of the input pitch");
        check(ac110b > 0.25, "Robo Droid keeps the fixed pitch for a 330 Hz input too");
        check(rmsOf(droidA, 11025, 44100) > 0.003, "Robo Droid sounds on a voiced modulator");
        check(maxDiff(droidA, droidB) > 1e-4, "Robo Droid formant follows the input words");
        // Lex style: the tight comb passes the dry voice plus a metallic ring; different sound.
        const Run lex = renderRobo(1, 45.0, toneSig(220.0));
        std::printf("   robo lex: RMS %.4f (Droid %.4f)\n", rmsOf(lex, 11025, 44100),
                    rmsOf(droidA, 11025, 44100));
        check(rmsOf(lex, 11025, 44100) > 0.003, "Robo Lex comb sounds on a voiced modulator");
        check(maxDiff(lex, droidA) > 1e-3, "Robo Lex differs from Robo Droid");
        const double lex220 = goertzel(lex.l, 22050, 22050, 220.0);
        check(lex220 > 0.0, "Robo Lex keeps the dry pitch present");
        // Block-split invariance in Robo mode (the comb index and formant states are per-sample).
        {
            auto renderBlocks = [&](std::vector<uint32_t> blocks, int style) {
                Instance in;
                in.set(30, 3);
                in.set(31, style);
                in.set(13, 45.0);
                in.set(22, 0.0);
                in.activate();
                Spec sc;
                sc.frames = 22050;
                sc.blocks = std::move(blocks);
                sc.sig = [](uint64_t n, int, int port) {
                    if (port != 0)
                        return 0.0f;
                    const double t = static_cast<double>(n) / 44100.0;
                    uint64_t x = n * 0x9E3779B97F4A7C15ull + 7;
                    x ^= x >> 31;
                    x *= 0x94D049BB133111EBull;
                    x ^= x >> 29;
                    // A noise floor keeps frame 0 non-silent (a pure sine starts at exactly 0.0,
                    // which the idle path would sleep through in 1-frame blocks).
                    return static_cast<float>(0.25 * std::sin(6.283185307179586 * 220.0 * t) +
                                              0.08 * (static_cast<double>(x >> 11) / 9007199254740992.0 * 2 - 1));
                };
                const Run r = render(in, sc);
                in.deactivate();
                return r;
            };
            const Run a = renderBlocks({}, 0);
            const Run b = renderBlocks({1}, 0);
            check(maxDiff(a, b) == 0.0, "Robo Droid 1-frame blocks bit-identical");
            const Run c = renderBlocks({}, 1);
            const Run d = renderBlocks({1}, 1);
            check(maxDiff(c, d) == 0.0, "Robo Lex 1-frame blocks bit-identical");
        }
    }
}

void testEnvelopeAndHold()
{
    std::printf("-- envelopes and Hold\n");
    auto tone = [](uint64_t n, int, int port) {
        if (port != 0)
            return 0.0f;
        const double t = static_cast<double>(n) / 44100.0 - 0.1; // zero phase where the span starts (0.10 s)
        return static_cast<float>(0.3 * std::sin(6.283185307179586 * 440.0 * t));
    };
    auto attackTime = [&](double attackV) {
        // The envelope follower response is measured against a white-noise carrier on the aux input, so the
        // output amplitude follows the band envelopes without the carrier waveform's own swing getting in the way.
        Instance in;
        in.set(7, attackV);
        in.set(8, 1.0); // long release so the test isolates Attack
        in.set(2, 4); // Carrier = Aux L+R
        in.set(10, 0.0);
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.spans = {{4410, 35280}}; // 0.10 s .. 0.80 s
        sc.sig = [&](uint64_t n, int ch, int port) {
            if (port == 0)
                return tone(n, ch, port); // modulator: 440 Hz tone
            uint64_t x = n * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(ch + 5) * 0xBF58476D1CE4E5B9ull;
            x ^= x >> 31;
            x *= 0x94D049BB133111EBull;
            x ^= x >> 29;
            return static_cast<float>(0.25 * (static_cast<double>(x >> 11) / 9007199254740992.0 * 2.0 - 1.0));
        };
        const Run r = render(in, sc);
        in.deactivate();
        const size_t win = 220; // 5 ms RMS windows (with a 2.5 ms hop): enough carrier noise to average
        double mx = 0;
        size_t cnt = 0;
        for (size_t a = 4410 + 22050; a + win <= 4410 + 30870; a += win / 2) // 0.5 .. 0.7 s: steady level
        {
            mx += rmsOf(r, a, a + win);
            ++cnt;
        }
        mx /= static_cast<double>(cnt);
        size_t first = 4410;
        for (size_t a = 4410; a + win <= 35280; a += win / 2)
        {
            if (rmsOf(r, a, a + win) > 0.5 * mx)
            {
                first = a + win / 2; // centre of the window
                break;
            }
        }
        return static_cast<double>(first - 4410) / 44.1; // ms        return static_cast<double>(first - 4410) / 44.1; // ms
    };
    const double fast = attackTime(0.05), slow = attackTime(1.0);
    std::printf("   attack to half level: fast %.1f ms, slow %.1f ms\n", fast, slow);
    check(fast < 15.0 && slow > 28.0 && slow > fast + 10.0, "Attack changes the envelope rise time");

    auto tailRms = [&](double releaseV, std::vector<Event> evs) {
        Instance in;
        in.set(8, releaseV);
        in.activate();
        Spec sc;
        sc.frames = 66150;
        sc.sig = tone;
        sc.spans = {{4410, 22050}}; // 0.10 .. 0.50 s
        sc.events = std::move(evs);
        const Run r = render(in, sc);
        in.deactivate();
        return rmsOf(r, 44100, 52920); // 1.00 .. 1.20 s
    };
    const double shortTail = tailRms(0.05, {});
    const double longTail = tailRms(1.0, {});
    std::printf("   tail at 1.0-1.2 s: short %.4f, long %.4f\n", shortTail, longTail);
    check(shortTail < 1e-3 && longTail > 5 * shortTail && longTail > 1e-3, "Release changes the decay");

    // Hold freezes the envelopes: after the input stops the held sound persists.
    Instance in;
    in.activate();
    Spec sc;
    sc.frames = 66150;
    sc.sig = tone;
    sc.spans = {{4410, 22050}}; // 0.10 .. 0.50 s
    sc.events = {{19845, 9, 1.0}}; // Hold On at 0.45 s
    const Run held = render(in, sc);
    in.deactivate();
    const double heldTail = rmsOf(held, 44100, 52920);
    std::printf("   held tail at 1.0-1.2 s: %.4f\n", heldTail);
    check(heldTail > 0.01, "Hold sustains the vocoder sound with no input");
}

void testVoices()
{
    std::printf("-- voice changes, headroom and stereo\n");
    Spec s;
    s.sig = testSignal;
    s.frames = 34000;
    s.events = {{39, 25, 43}, {577, 26, 50}, {1301, 27, 55}, {1689, 28, 62}, {5003, 30, 1},
                {5307, 3, 6}, {5743, 37, 0.75}, {6213, 36, 1}, {7981, 36, 0},
                {9775, 30, 3}, {11234, 3, -9}, {12441, 13, 51}, {13675, 31, 1},
                {14863, 35, 1}, {15872, 33, 4.9}, {16587, 34, 0.92}, {18885, 9, 1}, {19672, 9, 0},
                {20587, 35, 0}, {21517, 31, 0},
                {23719, 30, 2}, {24783, 30, 4}, {26343, 30, 0}, {29077, 32, 0}, {31005, 37, 0},
                {31673, 32, 0.8}, {32617, 37, 1}};
    auto perform = [&](std::vector<uint32_t> blocks) {
        Instance v;
        v.set(32, 0.8);
        v.activate();
        s.blocks = std::move(blocks);
        return render(v, s);
    };
    const Run passage = perform({});
    check(maxDiff(passage, perform({1})) == 0 && maxDiff(passage, perform({7, 41, 16, 59, 2})) == 0,
          "mode, chord, delay, width, Future voice and Detail are independent of host blocks");

    s.events.clear();
    for (auto key : {"classic-16", "future-16", "boss-robot", "planet-rock", "short-circuit", "vf11-11",
                     "chorale-5", "clockwork", "night-express", "glass-choir", "crystal-choir"})
    {
        auto voice = [&](double width, double gain, double detail) {
            Instance v;
            check(v.preset(key), key);
            v.set(32, width);
            v.set(21, gain);
            v.set(37, detail);
            v.activate();
            return render(v, s);
        };
        const Run mono = voice(0, 0, 1), stereo = voice(1, 0, 1), hot = voice(1, 12, 1);
        const Run baseline = voice(1, 0, 0);
        const bool lex = !std::strcmp(key, "planet-rock") || !std::strcmp(key, "short-circuit");
        check(lex ? maxDiff(stereo, baseline) == 0 : maxDiff(stereo, baseline) > 0.001,
              "Detail affects the vocoders and Droid while leaving both delay voices intact");
        double side = 0;
        for (uint32_t i = 0; i < s.frames; ++i)
        {
            check(std::fabs((stereo.l[i] + stereo.r[i]) * 0.5f - mono.l[i]) < 2e-7f, "mono sum preserves voice");
            check(std::fabs(hot.l[i]) < 0.891 && std::fabs(hot.r[i]) < 0.891, "wet output finite with headroom");
            side += std::fabs(stereo.l[i] - stereo.r[i]);
        }
        check(side / s.frames > 0.001, "Width produces audible side energy");
    }

    // The two Retro reference patches differ only in their bank choice.
    // Exercise the same burst in both. Faster rack articulation must
    // leave room between words while the modular voice connects them.
    Instance rack, modular;
    check(rack.preset("vf11-11") && modular.preset("clockwork"), "Retro comparison patches");
    for (uint32_t i = 1; i <= rack.count(); ++i)
        if (i != 30)
            check(rack.value(i) == modular.value(i), "Retro comparison has identical controls");
    Spec vowel;
    vowel.frames = 20000;
    vowel.spans = {{0, 11025}};
    vowel.sig = [](uint64_t i, int, int) { return static_cast<float>(0.18 * std::sin(i * (6.283185307 * 350 / 44100))); };
    auto afterWord = [&](Instance& in) {
        in.activate();
        const Run take = render(in, vowel);
        const double body = rmsOf(take, 6615, 11025);
        check(body > 0.005, "Retro voice sounds on sustained vowel");
        return rmsOf(take, 12789, 13671) / body;
    };
    const double rackTail = afterWord(rack), choirTail = afterWord(modular);
    std::printf("   Retro tail, 40-60 ms relative to vowel: rack %.4f, modular %.4f\n", rackTail, choirTail);
    check(choirTail > 4 * rackTail && choirTail > 0.06, "modular legato and rack articulation stay distinct");

    // Use a constant external carrier to measure the banks independently
    // of the extra oscillators. Only the speech input stops at 250 ms.
    auto bandBurst = [](int mode, double tolerance, double hz) {
        Instance v;
        v.set(30, mode);
        v.set(1, 1);
        v.set(2, 3);
        v.set(10, 0);
        v.set(22, tolerance);
        v.set(23, 0);
        v.set(29, 0);
        v.set(8, 0.36);
        v.activate();
        Spec probe;
        probe.frames = 16538;
        probe.sig = [hz](uint64_t n, int ch, int) {
            const double amp = ch ? 0.055 : n < 11025 ? 0.13 : 0;
            return static_cast<float>(amp * std::sin(n * (6.283185307 * hz / 44100)));
        };
        return render(v, probe);
    };
    for (int mode : {2, 4})
    {
        const Run nominal = bandBurst(mode, 0, 700), varied = bandBurst(mode, 1, 700);
        check(maxDiff(nominal, varied) > 0.001, "Retro component tolerance affects external carriers");
        check(maxDiff(varied, bandBurst(mode, 1, 700)) == 0, "Retro component variation is repeatable");
    }
    const Run mid = bandBurst(1, 0, 770), high = bandBurst(1, 0, 4300);
    check(maxDiff(mid, bandBurst(1, 1, 770)) == 0, "Future filter tuning is independent of Tolerance");
    auto decay = [](const Run& r) {
        const double level = rmsOf(r, 6615, 11025);
        check(level > 0.001, "Future test band sounds");
        return rmsOf(r, 13671, 14553) / level;
    };
    const double vowelDecay = decay(mid), consonantDecay = decay(high);
    std::printf("   Future tail, 60-80 ms relative to burst: vowel %.4f, treble %.4f\n", vowelDecay, consonantDecay);
    check(vowelDecay > 2 * consonantDecay && vowelDecay > 0.1, "Future connects vowels and clears consonants");

    // Exercise wavetable wrap and the stereo delay limits, then verify
    // reset clears the secondary pitch, slow contours and ensemble.
    for (double rate : {32000.0, 44100.0, 48000.0, 96000.0, 192000.0})
    {
        Instance v;
        check(v.preset("crystal-choir"), "Future test chord");
        v.set(13, 96);
        v.set(14, 50);
        v.set(32, 1);
        v.set(37, 0.75);
        v.activate(rate);
        Spec chord;
        chord.frames = 8000;
        chord.sig = testSignal;
        const Run first = render(v, chord);
        check(rmsOf(first, 4000, 8000) > 0.001, "Future chord sounds at high pitch");
        v.p->reset(v.p);
        chord.blocks = {13, 63, 1, 17};
        check(maxDiff(first, render(v, chord)) == 0, "Future restarts exactly after reset at each sample rate");
    }

    // Impulse response locates the first delayed return independently
    // of the dry attack. The following echo should decay on the same grid.
    for (double ms : {4.0, 6.8, 13.5, 22.0})
    {
        Instance fx;
        check(fx.preset("planet-rock"), "delay reference");
        fx.set(33, ms);
        fx.set(34, 0.89);
        fx.activate();
        Spec pulse;
        pulse.frames = 4096;
        pulse.sig = [](uint64_t i, int, int) { return i == 0 ? 0.2f : 0.0f; };
        const Run out = render(fx, pulse);
        const int d = static_cast<int>(std::round(44.1 * ms));
        const auto first = peakOf(out, d - 1, d + 2);
        const auto second = peakOf(out, 2*d - 2, 2*d + 5);
        check(first > 0.06 && peakOf(out, 50, d - 1) < 0.01, "Lex delay matches the display");
        check(second > first * 0.2 && second < first, "Lex feedback recirculates a damped return");
    }

    // Dry attack, first return and filtered second return of a 0.2 impulse
    // at 44.1 kHz, measured from the respective ARM plug-ins.
    auto impulse = [](const char* key) {
        Instance v;
        check(v.preset(key), key);
        v.activate();
        Spec p;
        p.frames = 2048;
        p.sig = [](uint64_t i, int, int) { return i == 0 ? 0.2f : 0.0f; };
        return render(v, p);
    };
    const Run circuit = impulse("short-circuit"), planet = impulse("planet-rock");
    check(std::fabs(circuit.l[0] - 0.139409) < 1e-4 && std::fabs(circuit.l[311] - 0.105012) < 1e-4 &&
          std::fabs(circuit.l[623] - 0.041436) < 1e-4, "Short Circuit matches the 0.2.0 impulse response");
    check(std::fabs(planet.l[0] - 0.037670) < 1e-4 && std::fabs(planet.l[300] - 0.154532) < 1e-4 &&
          std::fabs(planet.l[600] - 0.082852) < 1e-4, "Planet Rock retains the 0.3.0 impulse response");

    // Fixed pitch with an independently transposed spectral envelope. A tone
    // in the speech input opens a different set of harmonics after Shift.
    auto droid = [&](double shift) {
        Instance v;
        check(v.preset("boss-robot"), "Fixed Robot");
        v.set(3, shift);
        v.set(10, 0);
        v.activate();
        Spec probe;
        probe.frames = 44100;
        probe.sig = [](uint64_t i, int, int) { return static_cast<float>(0.22 * std::sin(i * (6.283185307 * 660 / 44100))); };
        return render(v, probe);
    };
    const auto normal = droid(0), up = droid(12);
    auto harmonic = [](const Run& run, int n) { return goertzelHann(run.l, 22050, 22050, 110 * n); };
    check(harmonic(normal, 6) > 4 * harmonic(normal, 12) && harmonic(up, 12) > 4 * harmonic(up, 6),
          "Droid formant moves an octave independently of the Note");
    check(harmonic(up, 11) > 1e-7, "odd harmonics keep the original pitch after formant shift");

    auto tail = [&](const char* preset, bool freeze) {
        Instance v;
        check(v.preset(preset), preset);
        v.set(8, 0.72);
        v.set(34, 0.84);
        v.activate();
        Spec burst;
        burst.frames = 44100;
        burst.sig = testSignal;
        burst.spans = {{0, 11025}};
        if (freeze)
            burst.events = {{10975, 9, 1}};
        return render(v, burst);
    };
    const auto released = tail("future-16", false);
    check(rmsOf(released, 17000, 21000) > 0.003, "silent input does not truncate Future release");
    const auto echo = tail("planet-rock", false);
    const auto loop = tail("planet-rock", true);
    check(rmsOf(echo, 12100, 12800) > 0.002 && rmsOf(echo, 39000, 44100) < 0.001, "comb decays into silence");
    check(rmsOf(loop, 39000, 44100) > 0.005, "Hold sustains the short delay");
}

void testSleep()
{
    std::printf("-- sleep and wake\n");
    Instance in;
    in.activate();
    auto tone = [](uint64_t n, int, int port) {
        if (port != 0)
            return 0.0f;
        return static_cast<float>(0.3 * std::sin(6.283185307179586 * 440.0 * static_cast<double>(n) / 44100.0));
    };
    Spec quiet;
    quiet.frames = 8820;
    const Run q = render(in, quiet);
    check(q.sleeps > 0 && peakOf(q) == 0.0, "silent input at rest sleeps with zero output");
    Spec sound;
    sound.frames = 11025;
    sound.sig = tone;
    sound.spans = {{0, 8820}};
    const Run s1 = render(in, sound);
    check(s1.continues > 0 && peakOf(s1) > 0.005, "wakes and sounds on input");
    Spec settle;
    settle.frames = 176400; // 4 s of silence after the input stops (the release is 180 ms by default)
    settle.steadyBase = 11025;
    const Run s2 = render(in, settle);
    check(s2.sleeps > 0 && peakOf(s2, 132300, 176400) == 0.0, "returns to sleep after release");
    Spec wake;
    wake.frames = 11025;
    wake.steadyBase = 11025 + 176400;
    wake.sig = tone;
    const Run s3 = render(in, wake);
    check(peakOf(s3) > 0.005, "wakes again on new input");
    in.deactivate();
}

// Holds control_state.h to the audio: in every engine, and in every state that puts controls to sleep, a control the
// panel grays out must change nothing and one it leaves lit must change something.
// Other tracks as the voice and the tone, from a host with the track-input extension.
void testTracks()
{
    std::printf("-- other tracks as inputs\n");
    const auto talk = makeTalk(88200);
    const auto feedOf = [](Instance& in) {
        return static_cast<const sixteen_plugin_track_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_TRACK_INPUT));
    };
    const auto voice = [&](uint64_t f, int ch) { return (ch ? .7f : 1.f) * talk[(f + 41000 + 90 * ch) % talk.size()]; };
    const auto saw = [](uint64_t f, int ch) { return float(.4 * (2 * std::fmod(double(f) * (ch ? 111 : 110) / 44100, 1.0) - 1)); };
    using Patch = std::vector<std::pair<clap_id, double>>;
    {
        Instance in;
        const auto* feed = feedOf(in);
        check(feed && feed->struct_size == sizeof *feed && feed->version == SIXTEEN_TRACK_INPUT_VERSION, "track input offered");
        const auto wants = [&](const Patch& patch, uint32_t count = 16) {
            Instance one;
            for (auto [id, v] : patch)
                one.set(id, v);
            feedOf(one)->set_tracks(one.p, count, 1);
            one.activate();
            check(feedOf(one)->wanted(one.p, 0) == 0 && feedOf(one)->wanted(one.p, 3) == 0, "only the two aux inputs ask for tracks");
            return std::pair{feedOf(one)->wanted(one.p, 1), feedOf(one)->wanted(one.p, 2)};
        };
        check(wants({}) == std::pair{0u, 0u}, "a new Zilla asks for no track");
        check(wants({{38, 5}, {39, 7}}) == std::pair{0u, 0u}, "nor does one whose inputs are elsewhere");
        check(wants({{1, 3}, {2, 4}, {38, 5}, {39, 7}}) == std::pair{5u, 7u}, "the voice on aux 1, the tone on aux 2");
        check(wants({{1, 5}, {2, 6}, {38, 16}, {39, 16}}) == std::pair{16u, 16u}, "one track may feed both");
        check(wants({{1, 3}, {38, 12}}, 8) == std::pair{0u, 0u}, "a track the host lacks");
        check(wants({{1, 3}, {38, 5}}, 0) == std::pair{0u, 0u}, "a host without tracks");
        for (double mode : {3, 5})
            check(wants({{30, mode}, {1, 3}, {2, 4}, {38, 5}, {39, 7}}) == std::pair{5u, 0u}, "Droid and Daft make their own tone");
        char text[32];
        double v = 0;
        check(in.params->value_to_text(in.p, 38, 12, text, sizeof text) && !std::strcmp(text, "Track 12") &&
              in.params->text_to_value(in.p, 39, "track 7", &v) && v == 7 && in.params->text_to_value(in.p, 38, "Off", &v) && v == 0 &&
              !in.params->text_to_value(in.p, 38, "Track 17", &v), "track names read both ways");
    }

    // A track sounds as the same audio does through the main input, whole or one side, whatever the block sizes.
    struct Way
    {
        const char* name;
        Patch main, tracks;
        bool split;
    };
    const Way ways[] = {{"voice", {}, {{1, 3}, {38, 5}}, false},
                        {"left", {{1, 1}}, {{1, 4}, {38, 5}}, false},
                        {"right", {{1, 2}}, {{1, 5}, {38, 5}}, false},
                        {"voice and tone", {{1, 1}, {2, 3}}, {{1, 4}, {38, 5}, {2, 6}, {39, 7}}, true}};
    for (double mode : {2, 4, 0, 1})
        for (const auto& way : ways)
        {
            const auto play = [&](bool tracks, std::vector<uint32_t> blocks = {}) {
                Instance in;
                in.set(30, mode);
                for (auto [id, v] : tracks ? way.tracks : way.main)
                    in.set(id, v);
                Spec s;
                s.frames = 16384;
                s.blocks = std::move(blocks);
                s.sig = [&, tracks](uint64_t f, int ch, int port) {
                    return tracks || port ? 0.f : way.split && ch ? saw(f, 1) : voice(f, ch);
                };
                if (tracks)
                {
                    feedOf(in)->set_tracks(in.p, 16, 1);
                    s.track = [&](uint32_t t, uint64_t f, int ch) { return t == 5 ? voice(f, ch) : t == 7 ? saw(f, ch) : 1.f; };
                }
                in.activate();
                return render(in, s);
            };
            const Run direct = play(false), fed = play(true), cut = play(true, {1, 7, 64, 16, 33});
            check(rmsOf(direct, 4096, 16384) > 1e-4, "the reference sounds");
            check(maxDiff(direct, fed) < 1e-7, way.name); // Mix rounds once more against a dry signal
            check(cut.l == fed.l && cut.r == fed.r, "and in any block size");
        }

    // A new track comes in under a short fade. The old one is still asked for until it has faded out.
    {
        const auto jump = [&](bool fade) {
            Instance in;
            in.set(30, 0);
            in.set(1, 3);
            in.set(38, 5);
            feedOf(in)->set_tracks(in.p, 16, 1);
            in.activate();
            Spec s;
            s.frames = 16384;
            // The same step, taken by the plug-in between two tracks or by one track itself.
            s.track = [&, fade](uint32_t t, uint64_t f, int) { return fade ? t == 5 ? .5f : -.5f : f < 8192 ? .5f : -.5f; };
            if (fade)
                s.events = {{8192, 38, 6}};
            return render(in, s);
        };
        const Run faded = jump(true), hard = jump(false);
        size_t at = 0;
        while (at < faded.wanted.size() && faded.wanted[at].voice == 5)
            ++at;
        const double ms = at < faded.wanted.size() ? (double(faded.wanted[at].frame) - 8192) / 44.1 : -1;
        check(ms > 5 && ms < 15 && faded.wanted[at].voice == 6 && faded.wanted.back().voice == 6, "the old track fades out first");
        const double soft = peakOf(faded, 8192, 9500), loud = peakOf(hard, 8192, 9500);
        std::printf("  a change of track: %.1f ms, thump %.1f dB below a hard switch\n", ms, 20 * std::log10(loud / soft));
        check(soft < .2 * loud, "a change of track does not thump");
    }
    // A voice that moves back to the input keeps its track until it has faded out.
    {
        Instance in;
        in.set(1, 3);
        in.set(38, 5);
        feedOf(in)->set_tracks(in.p, 16, 1);
        in.activate();
        Spec s;
        s.frames = 8192;
        s.track = [&](uint32_t, uint64_t f, int ch) { return voice(f, ch); };
        s.events = {{4096, 1, 0}};
        const Run left = render(in, s);
        uint64_t last = 0;
        for (const auto& ask : left.wanted)
            if (ask.voice == 5)
                last = ask.frame;
        check(last > 4096 + 220 && last < 4096 + 1024 && left.wanted.back().voice == 0, "a track is let go once it has faded");
    }
    // Asleep, a change needs no fade, and the new track wakes the robot.
    {
        Instance in;
        in.set(1, 3);
        in.set(38, 5);
        feedOf(in)->set_tracks(in.p, 16, 1);
        in.activate();
        Spec s;
        s.frames = 44100;
        s.track = [&](uint32_t t, uint64_t f, int ch) { return t == 6 ? voice(f, ch) : 0.f; };
        const Run idle = render(in, s);
        check(idle.sleeps > 0 && peakOf(idle) == 0, "a silent track lets Zilla sleep");
        s.frames = 8192;
        s.events = {{0, 38, 6}};
        const Run awake = render(in, s);
        check(awake.wanted[0].voice == 5 && awake.wanted[1].voice == 6 && rmsOf(awake, 2048, 8192) > 1e-3, "and the next one wakes it");
    }
    // The tracks belong to the song, not to a factory preset.
    {
        Instance in;
        in.set(38, 5);
        in.set(39, 7);
        check(in.preset("night-express") && in.value(1) == 0 && in.value(38) == 5 && in.value(39) == 7, "a preset keeps the track numbers");
        in.set(1, 4);
        in.set(2, 4);
        check(in.preset("clockwork") && in.value(1) == 4 && in.value(2) == 0 && in.value(30) == 4, "and a voice that comes from a track");
        check(in.preset("track-carrier") && in.value(1) == 4 && in.value(2) == 4, "and brings its own kind of tone");
        in.set(38, 0);
        check(in.preset("clockwork") && in.value(1) == 0, "aux without a track is a preset's own business");
        Instance copy;
        in.set(38, 12);
        copy.loadState(in.saveState());
        check(copy.value(38) == 12 && copy.value(39) == 7, "a project keeps both tracks");
    }
}

void testControlState()
{
#ifndef SP16PLUGINS_UNIT // thousands of short renders: a desktop build proves the table for both
    std::printf("-- grayed controls against the sound\n");
    using Patch = std::vector<std::pair<clap_id, double>>;
    struct Case
    {
        const char* name;
        Patch patch;
    };
    // Every stage does something, so a control only stays silent when nothing listens to it.
    const Patch base{{22, .5}, {24, .3}, {29, .3}, {32, .4}, {37, .5}, {19, .3}, {17, .3}, {25, 52}, {10, .5}};
    const Case engines[] = {{"Classic", {{30, 0}}}, {"Intergalactic", {{30, 2}}}, {"Clockwork", {{30, 4}}},
                            {"Crystal", {{30, 1}}}, {"Glass", {{30, 1}, {36, 1}}}, {"Droid", {{30, 3}}},
                            {"Planet", {{30, 3}, {31, 1}}}, {"Circuit", {{30, 3}, {31, 1}, {35, 1}}}, {"Daft", {{30, 5}}}};
    const Case states[] = {{"as is", {}}, {"one note", {{25, 0}}}, {"external carrier", {{2, 1}}}, {"buzz", {{23, 0}}},
                           {"hiss", {{23, 2}}}, {"no balance", {{24, 0}}}, {"hold", {{9, 1}}}, {"dry", {{6, 0}}},
                           {"no sibilance", {{10, 0}}}, {"live input", {}},
                           {"tracks", {{1, 3}, {2, 4}, {38, 2}, {39, 3}}}, {"voice track", {{1, 3}, {38, 2}}}};
    constexpr uint64_t from = 8820, frames = 22050;
    const auto talk = makeTalk(88200);
    struct Tally
    {
        int grayed = 0, lit = 0, wrong = 0;
        double loudestGray = -999, quietestLit = 999;
    };
    const auto measure = [&](const Case& engine) {
        Tally tally;
        for (const auto& state : states)
        {
            const bool live = !std::strcmp(state.name, "live input");
            double values[zilla::kParamCount];
            const auto play = [&](clap_id id, double value) {
                Instance in;
                for (const Patch* patch : {&base, &engine.patch, &state.patch})
                    for (const auto& [param, v] : *patch)
                        in.set(param, v);
                for (uint32_t i = 0; i < zilla::kParamCount; ++i)
                    values[i] = in.value(i + 1);
                Spec s;
                s.frames = frames;
                s.sig = [&](uint64_t f, int ch, int port) -> float {
                    return port ? 0 : ch ? .8f * talk[(f + 41037) % talk.size()] : talk[(f + 41000) % talk.size()];
                };
                if (in.value(38) > 0) // a voice on every track, each at another point of the phrase
                {
                    static_cast<const sixteen_plugin_track_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_TRACK_INPUT))
                        ->set_tracks(in.p, 16, 1);
                    s.track = [&](uint32_t track, uint64_t f, int ch) {
                        return (ch ? .8f : 1.f) * talk[(f + 41000 + 37 * ch + 1000 * track) % talk.size()];
                    };
                }
                if (in.value(9) > .5) // Hold needs a sound to catch
                {
                    in.set(9, 0);
                    s.events.push_back({6300, 9, 1});
                }
                if (id)
                    s.events.push_back({from, id, value});
                clap_event_note_t pad{{sizeof pad, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0}, 1, 0, 0, 60, 1};
                Spec silence;
                silence.frames = 64;
                silence.sig = [](uint64_t, int, int) { return 0.f; };
                if (live)
                    static_cast<const sixteen_plugin_audio_input_t*>(in.p->get_extension(in.p, SIXTEEN_EXT_AUDIO_INPUT))
                        ->set_source(in.p, SIXTEEN_INPUT_EXTERNAL);
                else
                    s.events.push_back({9500, 13, 57}); // Glide needs a note to glide to
                in.activate();
                if (live) // two pads: a chord is what Tolerance works on
                    render(in, silence, &pad.header);
                pad.note_id = 2;
                pad.key = 64;
                return render(in, s, live ? &pad.header : nullptr);
            };
            const Run reference = play(0, 0);
            const double loud = rmsOf(reference, from, frames);
            check(loud > 1e-6, "every state sounds");
            Instance info;
            for (clap_id id = 1; id <= zilla::kParamCount; ++id)
            {
                // Pads replace the saved notes, and a glide between two of them is testPitchBend's business.
                if (live && id == zilla::kGlide)
                    continue;
                // The choice of engine and model stays lit at Mix 0%: it picks the voice that Mix brings in.
                if (values[zilla::kMix - 1] == 0 && (id == zilla::kMode || id == zilla::kRoboStyle ||
                                                     id == zilla::kFutureVoice || id == zilla::kDelayVoice))
                    continue;
                clap_param_info_t p{};
                info.params->get_info(info.p, id - 1, &p);
                const bool stepped = (p.flags & CLAP_PARAM_IS_STEPPED) != 0;
                const bool gray = zilla::inactiveReason(zilla::VocoderParam(id), values, live) != nullptr;
                double best = -999;
                for (double position : {0.0, 1.0, .4, .75})
                {
                    double v = p.min_value + position * (p.max_value - p.min_value);
                    v = stepped ? std::round(v) : v;
                    if ((id == zilla::kModSrc && v >= 3 && values[zilla::kVoiceTrack - 1] == 0) ||
                        (id == zilla::kCarSrc && v >= 4 && values[zilla::kToneTrack - 1] == 0))
                        continue; // nothing is plugged into the aux input
                    const Run moved = play(id, v);
                    double e = 0;
                    for (uint64_t i = from; i < frames; ++i)
                        e += (std::pow(moved.l[i] - reference.l[i], 2) + std::pow(moved.r[i] - reference.r[i], 2)) / 2;
                    if (e > 0)
                        best = std::max(best, 10 * std::log10(e / double(frames - from)) - 20 * std::log10(loud));
                    if (!gray && best > -100)
                        break;
                }
                if (gray ? best > -60 : best < -120)
                    std::printf("  %s, %s: %s is %s, but moving it changes %.0f dB\n", engine.name, state.name, p.name,
                                gray ? "gray" : "lit", best);
                tally.wrong += gray ? best > -60 : best < -120;
                ++(gray ? tally.grayed : tally.lit);
                if (gray)
                    tally.loudestGray = std::max(tally.loudestGray, best);
                else
                    tally.quietestLit = std::min(tally.quietestLit, best);
            }
        }
        return tally;
    };
    std::vector<std::future<Tally>> jobs;
    for (const auto& engine : engines)
        jobs.push_back(std::async(std::launch::async, measure, std::cref(engine)));
    Tally all;
    for (auto& job : jobs)
    {
        const Tally t = job.get();
        all = {all.grayed + t.grayed, all.lit + t.lit, all.wrong + t.wrong, std::max(all.loudestGray, t.loudestGray),
               std::min(all.quietestLit, t.quietestLit)};
    }
    std::printf("  %d gray (at most %.0f dB), %d lit (at least %.0f dB)\n", all.grayed, all.loudestGray, all.lit, all.quietestLit);
    check(all.wrong == 0 && all.grayed > 1000 && all.lit > 1000, "a control is gray exactly when it does nothing");
#endif
}

void testScreen()
{
    std::printf("-- screen\n");
    using namespace zilla;
    namespace ui = panel;
    // Where a finger goes on the unit's canvas.
    enum { Play, Voice, Speech, Synth, Chord, InOut };
    const auto tabX = [](int i) { return 245 + 77 * i; };
    constexpr int tabs = 24, holdX = 712, plate = 207, back = 35, names = 103, next = 171, dials = 260, fixX = 491, fixY = 172;
    constexpr int dialX[] = {58, 184, 321, 458, 595, 722}, knobs[] = {28, 143, 280, 417, 554, 687};
    const auto cardX = [](int i) { return 78 + 156 * (i % 5); };
    const auto cardY = [](int i) { return 70 + 142 * (i / 5); };
    constexpr Rect window{10, 10, 186, 220};

    Instance in;
    in.activate();
    check(in.screen && in.screenV1, "screen extensions offered");
    uint16_t pw = 0, ph = 0;
    check(in.screen->preferred_size(in.p, &pw, &ph) && pw == 780 && ph == 285, "preferred canvas 780x285");
    Surface sf(780, 285);
    in.screen->on_open(in.p, 780, 285);
    uint32_t n = 0;
    std::vector<sixteen_screen_rect_t> rects;
    check(screenDirtyOk(in, sf, true, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "first render paints everything, one full rect");
    gRedraws.store(0);
    check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && n == 0, "idle render changes nothing");
    check(gRedraws.load() == 0, "an idle panel lets the host rest");
    writePpm(std::string(outDir) + "/screen-idle.ppm", sf);

    const auto checkIncremental = [&](int line = __builtin_LINE()) {
        Surface reference(sf.w, sf.h);
        const bool painted = screenDirtyOk(in, reference, true, 1, n, rects);
        for (size_t i = 0; i < sf.px.size(); ++i)
            if (reference.px[i] != sf.px[i])
            {
                std::printf("  first stale pixel: %d, %d\n", int(i % sf.stride), int(i / sf.stride));
                break;
            }
        check(painted && reference.px == sf.px, "incremental paint matches a clean full render", line);
    };
    const auto update = [&](const char* what, int line = __builtin_LINE()) {
        check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), what, line);
    };
    const auto within = [&](std::initializer_list<Rect> areas) {
        return n > 0 && std::all_of(rects.begin(), rects.end(), [&](const auto& r) {
            return std::any_of(areas.begin(), areas.end(), [&](const Rect& a) {
                return r.x >= a.x && r.y >= a.y && r.x + r.width <= a.x + a.w && r.y + r.height <= a.y + a.h;
            });
        });
    };
    const auto count = [&](Rect r, auto&& wanted) {
        int found = 0;
        for (int y = r.y; y < r.y + r.h; ++y)
            for (int x = r.x; x < r.x + r.w; ++x)
                found += wanted(sf.px[size_t(y) * sf.stride + x]);
        return found;
    };
    const auto bright = [](uint32_t p) { return std::max({p >> 16 & 255, p >> 8 & 255, p & 255}) > 190; };
    // A finger lands on the target and lifts a neighbour away, as it does on a resistive panel.
    const auto tap = [&](int x, int y, int dx = 0, int dy = 0, int line = __builtin_LINE()) {
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, x, y), "panel tap begins", line);
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_UP, x + dx, y + dy), "panel tap ends", line);
        check(screenDirtyOk(in, sf, false, 1, n, rects) && n <= 1, "changed panels fit one dirty rectangle", line);
        checkIncremental(line);
    };
    const auto slide = [&](int x0, int y0, int x1, int y1, int line = __builtin_LINE()) {
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, x0, y0) && in.screen->touch(in.p, SIXTEEN_TOUCH_MOVE, x1, y1), "a finger slides", line);
        update("slide repaint", line);
        checkIncremental(line);
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_UP, x1, y1), "a finger lifts", line);
        update("slide repaint", line);
        checkIncremental(line);
    };
    const auto bank = [&] {
        clap_remote_controls_page_t page{};
        check(in.pages->count(in.p) == 1 && in.pages->get(in.p, 0, &page) && !in.pages->get(in.p, 1, &page), "open editor owns one bank");
        return page;
    };
    const auto expectBank = [&](std::initializer_list<unsigned> ids, int line = __builtin_LINE()) {
        const auto page = bank();
        check(std::equal(ids.begin(), ids.end(), page.param_ids), "encoder order agrees with display", line);
    };

    // Sound moves the mouth and wakes the eyes, and nothing else. Without sound the robot says so.
    constexpr Rect mouth{62, 130, 82, 25}, eyes{38, 66, 130, 44};
    const auto lamps = [&](Rect r) { return count(r, bright); };
    const int word = lamps(mouth), asleep = lamps(eyes);
    check(word > 60, "a silent robot says that no voice comes in");
    Spec sc;
    sc.frames = 8192;
    sc.sig = testSignal;
    gRedraws.store(0);
    render(in, sc);
    check(gRedraws.load() > 0, "audio asks for redraws while the page is open");
    update("audio repaint");
    check(within({window}), "audio alone repaints only the face");
    checkIncremental();
    const int wide = lamps(mouth);
    check(wide > 300, "the mouth lights with the voice");
    check(lamps(eyes) > asleep + 40, "a voice wakes the eyes");
    sc.frames = 1024;
    sc.sig = [](uint64_t f, int, int) { return float(.3 * std::sin(f * .05)); };
    render(in, sc);
    update("meter repaint");
    check(n == 1 && within({ui::kMouth}), "a waking robot repaints only its mouth");
    checkIncremental();
    check(lamps(mouth) > 0 && lamps(mouth) < wide, "a pure tone opens the mouth less than a wide sound");
    writePpm(std::string(outDir) + "/screen-playing.ppm", sf);
    Spec silence;
    silence.frames = 2048;
    silence.sig = [](uint64_t, int, int) { return 0.f; };
    for (int i = 0; i < 12; ++i)
    {
        render(in, silence);
        update("falling meter repaint");
        checkIncremental();
    }
    check(lamps(mouth) != word, "a pause between words is not silence");
    int frames = 0;
    for (gRedraws.store(0); frames < 200; ++frames)
    {
        update("waiting repaint");
        if (!gRedraws.exchange(0))
            break;
    }
    check(frames > 10 && frames < 60, "the panel counts about a second of silence and then rests");
    check(lamps(mouth) == word && lamps(eyes) == asleep, "after a second without a voice the robot says so");
    checkIncremental();

    // Tabs, from edge to edge. None of them is part of the sound.
    const auto fresh = in.saveState();
    const std::initializer_list<unsigned> banks[] = {{3, 5, 7, 8, 37, 6}, {3, 4, 5, 37, 22, 29}, {7, 8, 10, 11, 23, 24},
                                                     {12, 14, 15, 16, 17, 18}, {13, 25, 26, 27, 28, 17}, {19, 20, 32, 29, 21, 6}};
    expectBank(banks[Play]);
    for (int side : {-36, 36})
        for (int i : {1, 2, 3, 4, 5, 0})
        {
            tap(tabX(i) + side, tabs + side / 2, side < 0 ? 20 : -20, 20);
            expectBank(banks[i]);
        }
    check(!in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 776, 100), "the frame is not consumed");
    check(in.saveState() == fresh, "browsing leaves every saved byte untouched");

    // Dials.
    const int ids[] = {3, 5, 7, 8, 37, 6};
    for (int i = 0; i < 6; ++i)
    {
        const int id = ids[i], y = i == 5 ? 284 : 224;
        const double old = in.value(id);
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, dialX[i], dials) && in.value(id) == old, "dial grabs without a jump");
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_MOVE, 399, y) &&
              in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 399, y) && in.value(id) != old, "dial keeps its initial column");
        update("dial repaint");
        check(std::count_if(rects.begin(), rects.end(), [](const auto& r) { return r.y >= 230 && r.width <= 140; }) == 1 &&
              within({window, {0, 236, 780, 49}}), "one dial repaints only its own column, and the eyes that follow it");
        checkIncremental();
        gRedraws.store(0);
        in.set(id, old);
        check(gRedraws.load() > 0, "host knob requests a repaint even with stationary meters");
        update("host turn repaints a dial");
        check(n > 0, "host turn repaints a dial");
        checkIncremental();
    }
    check(in.saveState() == fresh, "host turns restore the patch");
    // A control that swings both ways is easy to put back in the middle.
    in.set(3, 4);
    slide(dialX[0], 240, dialX[0], 254);
    check(in.value(3) == 0, "Shift catches at 0");

    // Choices: a tap steps, a drag turns through them, and a drifting tap is still a tap.
    tap(tabX(Synth), tabs);
    tap(dialX[0], dials);
    check(in.value(12) == 1, "tapping a choice steps to the next");
    tap(dialX[0], dials, 18, -20);
    check(in.value(12) == 2, "a tap that drifts 20 pixels is still one step");
    tap(dialX[0], dials);
    check(in.value(12) == 0, "taps wrap round");
    slide(dialX[0], 270, dialX[0], 210);
    check(in.value(12) == 2, "a drag turns through the choices");
    for (int i : {1, 2, 0})
    {
        tap(254 + 75 * i, 130, 0, 20);
        check(in.value(12) == i, "the wave buttons");
    }
    check(in.saveState() == fresh, "the synth is back as it was");
    tap(tabX(Speech), tabs);
    for (int i : {0, 2, 1})
    {
        tap(543 + 89 * i, 72, 0, 15);
        check(in.value(23) == i, "the buzz and hiss buttons");
    }
    tap(dialX[4], dials);
    tap(dialX[4], dials);
    tap(dialX[4], dials);
    check(in.saveState() == fresh, "three steps of their dial come round");

    // Every picture answers to a finger, across and up, and rests on its limits.
    const auto rub = [&](int tab, Rect area, clap_id x, clap_id y, int line = __builtin_LINE()) {
        tap(tabX(tab), tabs);
        const double x0 = in.value(x), y0 = y ? in.value(y) : 0;
        slide(area.x + area.w / 5, area.y + area.h * 4 / 5, area.x + area.w * 4 / 5, area.y + area.h / 5, line);
        const double x1 = in.value(x), y1 = y ? in.value(y) : 1;
        slide(area.x + area.w * 4 / 5, area.y + area.h / 5, area.x + area.w / 5, area.y + area.h * 4 / 5, line);
        check(in.value(x) < x1 && (!y || in.value(y) < y1), "right and up is more", line);
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, area.x + area.w / 2, area.y + area.h / 2) &&
              in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 0, 284), "a drag leaves its picture", line);
        clap_param_info_t p{};
        in.params->get_info(in.p, x - 1, &p);
        check(in.value(x) == p.min_value, "a drag past the edge rests on the limit", line);
        in.set(x, x0);
        if (y)
            in.set(y, y0);
        update("picture repaint", line);
        checkIncremental(line);
    };
    constexpr Rect face{26, 44, 154, 126};
    for (int t = 0; t < 6; ++t)
        rub(t, face, 3, 5);
    rub(Voice, {233, 82, 516, 120}, 3, 5);
    rub(Speech, {230, 86, 110, 130}, 7, 0);
    rub(Speech, {372, 86, 90, 130}, 8, 0);
    rub(Speech, {559, 114, 180, 100}, 11, 10);
    rub(Synth, {481, 84, 238, 64}, 15, 16);
    check(in.saveState() == fresh, "the pictures touch nothing else");
    // A finger that lands on a grip picks it up where it is, and one that lands elsewhere calls it over.
    for (auto [tab, x, y] : {std::array{int(Voice), 491, 142}, {Speech, 280, 86}, {Speech, 652, 189}, {Synth, 680, 120}})
    {
        tap(tabX(tab), tabs);
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, x + 9, y - 6), "grab a grip");
        update("grab repaint");
        check(in.saveState() == fresh, "picking up a grip does not move it");
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_MOVE, x + 49, y - 6), "move a grip");
        update("grip repaint");
        checkIncremental();
        check(in.saveState() != fresh, "and then it follows");
        in.screen->touch(in.p, SIXTEEN_TOUCH_UP, x + 49, y - 6);
        in.loadState(fresh);
        update("grip repaint");
    }
    // The VOICE picture draws filters only for a robot that has them. Droid shows the last moments of the voice instead.
    for (const bool droid : {false, true})
    {
        if (droid)
            in.set(30, 3);
        tap(tabX(Voice), tabs);
        const auto outline = [&](double sharp) {
            in.set(5, sharp);
            update("the voice picture");
            std::vector<uint32_t> part;
            for (int y = 80; y < 206; ++y)
                part.insert(part.end(), &sf.px[size_t(y) * sf.stride + 225], &sf.px[size_t(y) * sf.stride + 400]);
            return part;
        };
        check((outline(.1) == outline(.9)) == droid, "Sharp narrows the filters of a robot that has them");
        checkIncremental();
        in.loadState(fresh);
        update("the voice picture");
    }
    // While a control moves, and for a moment after, the plate reads out what it does.
    const auto rest = [&](int line = __builtin_LINE()) {
        for (int i = 0; i < 80 && (i == 0 || n > 0 || gRedraws.exchange(0)); ++i)
            update("the panel comes to rest", line);
        checkIncremental(line);
    };
    tap(tabX(Play), tabs);
    rest();
    const auto resting = sf.px;
    const auto plateMoved = [&] {
        for (int y = ui::kPlate.y; y < ui::kPlate.y + ui::kPlate.h; ++y)
            if (!std::equal(&sf.px[size_t(y) * sf.stride + ui::kPlate.x], &sf.px[size_t(y) * sf.stride + ui::kPlate.x + ui::kPlate.w],
                            &resting[size_t(y) * sf.stride + ui::kPlate.x]))
                return true;
        return false;
    };
    for (int i = 0; i < 6; ++i)
    {
        const double old = in.value(ids[i]);
        in.set(ids[i], old * .5 + .1);
        update("an encoder turns");
        check(plateMoved(), "an encoder turn explains its control");
        checkIncremental();
        in.set(ids[i], old);
        rest();
        check(sf.px == resting, "the name returns after a turn");
    }
    in.loadState(fresh);
    in.set(3, 5);
    in.set(5, .9);
    update("a preset");
    check(!plateMoved(), "a preset is not a turn");
    in.set(3, 0);
    in.set(5, .5);
    rest();
    check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 103, 84), "hold the face");
    update("held face");
    check(std::any_of(rects.begin(), rects.end(), [](const auto& r) { return r.y == ui::kPlate.y; }), "the plate shows the values");
    check(plateMoved(), "the plate shows both");
    checkIncremental();
    in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 103, 84);
    in.set(3, 0);
    in.set(5, .5);
    rest();
    check(sf.px == resting, "the name returns to the plate");
    // The voice page shows each band where it is.
    tap(tabX(Voice), tabs);
    sc.frames = 4096;
    sc.sig = testSignal;
    render(in, sc);
    update("bands repaint");
    check(within({window, {217, 72, 548, 142}}), "sound repaints the face and the bands");
    checkIncremental();
    tap(tabX(Play), tabs);

    // Selector: turn shifts, push toggles Hold, which also has its own button.
    check(in.screen->selector_turn(in.p, 1) && std::fabs(in.value(3) - 1.0) < 1e-9, "selector turn moves Shift");
    update("selector turn repaints");
    checkIncremental();
    check(in.screen->selector_push(in.p) && in.value(9) == 1, "selector push toggles Hold");
    update("selector push repaints");
    checkIncremental();
    tap(holdX, tabs, 0, 20);
    check(in.value(9) == 0, "Hold button");
    in.set(3, 0);
    update("host edits repaint");

    // Keyboard. Whites are 36.3 pixels apart from x = 219, two octaves up from C2.
    writePpm(std::string(outDir) + "/screen-keys.ppm", sf);
    const auto white = [](int i) { return int(219 + 36.27 * i + 18); };
    const auto slot = [](int i) { return int(283 + 83.2 * (i + .5)); };
    const auto shape = [](int i) { return 335 + 104 * i; };
    constexpr int row = 73, low = 205, high = 130, octaveDown = 247, octaveUp = 735;
    constexpr Rect bed{217, 96, 548, 132};
    tap(white(2), low);
    check(in.value(13) == 40, "a key of the play page tunes the robot");
    tap(white(5), low);
    check(in.saveState() == fresh, "A2 is where it started");
    tap(tabX(Chord), tabs);
    tap(slot(1), row, 20);
    check(in.saveState() == fresh, "choosing a slot leaves the sound alone");
    tap(white(0) + 18, high);
    check(in.value(25) == 37 && in.value(13) == 45, "a black key adds C sharp to the second slot");
    tap(white(0) + 18, high);
    check(in.value(25) == 0, "the same key takes it away");
    for (int x : {white(0), white(0) + 18, white(1), white(4), white(5), white(7)})
    {
        const int phase = x == white(0) ? SIXTEEN_TOUCH_DOWN : x == white(7) ? SIXTEEN_TOUCH_UP : SIXTEEN_TOUCH_MOVE;
        check(in.screen->touch(in.p, phase, x, x == white(0) + 18 ? high : low), "slide across adjacent white and black keys");
        update("key movement stays inside its reported areas");
        checkIncremental();
    }
    check(in.value(25) == 48 && in.value(13) == 45, "slide ends on C3 without retuning the first slot");
    tap(dialX[1], dials, 0, 35);
    check(in.value(25) < 48, "a Chord dial turns its own slot");
    in.set(25, 0);
    tap(octaveUp, row);
    tap(octaveDown, row);
    check(in.saveState() == fresh, "octave paging changes only the keyboard view");
    tap(tabX(Play), tabs);
    tap(shape(3), row);
    check(in.value(13) == 45 && in.value(25) == 49 && in.value(26) == 52 && in.value(27) == 0, "Major builds A C# E");
    tap(white(0), low);
    check(in.value(13) == 36 && in.value(25) == 40 && in.value(26) == 43, "the chord follows its root");
    tap(shape(2), row);
    check(in.value(25) == 39 && in.value(26) == 43, "Minor lowers the third");
    writePpm(std::string(outDir) + "/screen-chord.ppm", sf);
    in.set(26, 44);
    tap(white(1), low);
    check(in.value(13) == 38 && in.value(25) == 39 && in.value(26) == 44, "a hand-made chord stays where it is");
    tap(shape(1), row);
    check(in.value(25) == 45 && in.value(26) == 0, "Fifth keeps two notes");
    in.set(13, 96);
    tap(shape(3), row);
    check(in.value(25) == 76 && in.value(26) == 79, "harmonies above C6 fold down an octave");
    tap(shape(0), row);
    check(in.value(25) == 0 && in.value(26) == 0, "Solo clears the harmony");
    in.set(13, 45);
    update("root restored");
    check(in.saveState() == fresh, "chords use only the five notes");

    // A held pad lights its key without touching the patch.
    clap_event_note_t pad{{sizeof pad, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0}, 1, 0, 0, 40, 1};
    Spec quiet = silence;
    quiet.frames = 256;
    for (int i = 0; i < 80; ++i)
    {
        render(in, quiet);
        update("silence");
    }
    gRedraws.store(0);
    render(in, quiet, &pad.header);
    check(gRedraws.load() > 0, "a pad asks for a redraw");
    update("held key repaint");
    check(n == 1 && within({bed}), "a pad repaints only the keyboard");
    checkIncremental();
    const auto litKeys = [&] { // counted along the feet of the white keys
        int lit = 0;
        for (int i = 0; i < 15; ++i)
            lit += count({white(i) - 14, 223, 6, 1}, [&](uint32_t p) { return (p >> 16 & 255) > (p & 255) + 60; }) > 3;
        return lit;
    };
    check(litKeys() == 2, "the pad's key lights beside the robot's own");
    in.set(13, 24);
    for (int key : {91, 24, 60})
    {
        pad.key = int16_t(key);
        render(in, quiet, &pad.header);
        update("the keyboard follows the pads");
        check(litKeys() == 1, "a pad outside the two octaves turns the page");
        checkIncremental();
        pad.header.type = CLAP_EVENT_NOTE_OFF;
        render(in, quiet, &pad.header);
        pad.header.type = CLAP_EVENT_NOTE_ON;
        update("released key repaint");
        checkIncremental();
    }
    in.set(13, 45);
    update("root restored");
    tap(tabX(Voice), tabs);
    tap(tabX(Play), tabs);
    check(in.saveState() == fresh, "pads never edit the patch");

    // The line-up. A tap auditions, a second one takes the robot, and nothing else in the patch moves.
    struct Look
    {
        int mode, style, future, delay;
        std::initializer_list<unsigned> play;
    };
    const Look robots[] = {{2, 0, 0, 0, {3, 5, 7, 8, 37, 6}},   {4, 0, 0, 0, {3, 5, 7, 8, 37, 6}},   {0, 0, 0, 0, {3, 5, 7, 8, 37, 6}},
                           {1, 0, 0, 0, {3, 5, 32, 37, 8, 6}},  {1, 0, 1, 0, {3, 5, 32, 37, 8, 6}},  {3, 0, 1, 0, {3, 5, 13, 19, 37, 6}},
                           {3, 1, 1, 0, {33, 34, 20, 19, 32, 6}}, {3, 1, 1, 1, {33, 34, 20, 19, 32, 6}}, {5, 1, 1, 1, {13, 17, 3, 20, 32, 6}}};
    const auto wears = [&](int i) {
        const Look& r = robots[i];
        return in.value(30) == r.mode && (r.mode != 3 || in.value(31) == r.style) && (r.mode != 1 || in.value(36) == r.future) &&
               (r.mode != 3 || r.style == 0 || in.value(35) == r.delay);
    };
    const auto robotTest = [&](int i) {
        check(wears(i), "the robot sets its engine and its model");
        expectBank(robots[i].play);
    };
    tap(names, plate);
    writePpm(std::string(outDir) + "/screen-lineup.ppm", sf);
    check(in.saveState() == fresh, "looking at the line-up changes nothing");
    for (int i = 1; i < 9; ++i)
    {
        tap(cardX(i), cardY(i), 20, 20);
        robotTest(i);
    }
    render(in, sc);
    update("the line-up is still");
    check(n == 0, "sound does not repaint the line-up");
    check(in.screen->selector_turn(in.p, -1), "the selector walks along the line-up");
    update("selector in the line-up");
    checkIncremental();
    robotTest(7);
    tap(cardX(7), cardY(7));
    robotTest(7);
    tap(tabX(Play), tabs);
    expectBank(robots[7].play);
    tap(names, plate);
    check(in.screen->selector_push(in.p) && in.value(9) == 0, "a push closes the line-up without touching Hold");
    update("line-up closes");
    checkIncremental();
    tap(names, plate);
    tap(cardX(9), 240);
    tap(next, plate);
    robotTest(8);
    tap(next, plate);
    robotTest(0);
    tap(back, plate);
    robotTest(8);
    // The metal above the dials takes the colours of the robot that is on now.
    const auto metal = [&] {
        const auto* row = &sf.px[size_t(235) * sf.stride];
        return std::vector<uint32_t>(row + 210, row + 770);
    };
    auto worn = metal();
    for (int i = 7; i >= 0; --i)
    {
        tap(back, plate, 20);
        robotTest(i);
        const auto now = metal();
        check(now != worn, "each robot has a metal of its own");
        worn = now;
    }
    check(in.saveState() == fresh, "a walk round all nine leaves every other setting alone");

    // What the selector and the face do follows the robot.
    for (int i = 0; i < 6; ++i)
        tap(next, plate); // Lex Planet
    rub(Play, face, 33, 34);
    rub(Play, {240, 94, 300, 110}, 33, 34);
    const double shift = in.value(3);
    check(in.screen->selector_turn(in.p, 1) && in.value(33) > 6.8 && in.value(3) == shift, "the selector turns Delay here");
    in.set(33, 6.8);
    tap(next, plate);
    tap(next, plate); // Daft
    rub(Play, face, 3, 20);
    rub(Voice, {233, 82, 516, 120}, 3, 0);
    tap(tabX(Play), tabs);
    check(in.screen->selector_turn(in.p, 1) && in.value(13) == 46, "and the note of Daft");
    in.set(13, 45);
    tap(next, plate);
    in.set(36, 0);
    in.set(31, 0);
    in.set(35, 0);
    update("models restored");
    check(in.saveState() == fresh, "every other setting is still where it was");

    // Routing.
    tap(tabX(InOut), tabs);
    const auto route = [](int i) { return int(321 + 88.8 * (i + .5)); };
    constexpr int voiceRow = 81, toneRow = 139, splitRow = 197;
    tap(390, splitRow);
    check(in.value(1) == 1 && in.value(2) == 3, "split sends L to the voice and R to the tone");
    writePpm(std::string(outDir) + "/screen-split.ppm", sf);
    tap(506, splitRow);
    check(in.value(1) == 2 && in.value(2) == 2, "swap reverses both sides");
    tap(route(0), toneRow);
    check(in.value(1) == 2 && in.value(2) == 0, "the synth takes the tone back and leaves the voice alone");
    tap(506, splitRow);
    check(in.value(1) == 2 && in.value(2) == 0, "swap waits for a split");
    tap(route(3), toneRow);
    check(in.value(1) == 2 && in.value(2) == 3, "In R is the tone");
    tap(route(2), voiceRow);
    check(in.value(1) == 1 && in.value(2) == 3, "In L is the voice");
    for (int aux : {3, 4, 5, 3})
    {
        tap(route(4), voiceRow);
        check(in.value(1) == aux, "one button steps through the voice's aux channels");
        tap(route(4), toneRow);
        check(in.value(2) == aux + 1, "and one through the tone's");
    }
    tap(route(0), voiceRow);
    check(in.value(1) == 3, "the voice cannot come from the synth");
    tap(route(1), voiceRow);
    tap(route(0), toneRow);
    tap(390, splitRow);
    tap(390, splitRow);
    check(in.saveState() == fresh, "a second tap on split puts both back");

    // A picture that sleeps says why, and its button wakes it.
    const auto wake = [&](clap_id id, double asleepAt, double awakeAt, int tab, int x, int line = __builtin_LINE()) {
        tap(tabX(tab), tabs);
        const double old = in.value(id);
        in.set(id, asleepAt);
        update("a picture goes to sleep", line);
        checkIncremental(line);
        tap(x, 84);
        check(in.value(id) == asleepAt, "reading the notice changes nothing", line);
        tap(x, fixY, 0, 0, line);
        check(in.value(id) == awakeAt, "the button wakes the picture", line);
        in.set(id, old);
        update("a picture is awake", line);
        checkIncremental(line);
    };
    for (int t = 0; t < 6; ++t)
        wake(6, 0, 1, t, fixX);
    for (int t : {Play, Synth, Chord})
    {
        wake(2, 1, 0, t, fixX);
        wake(23, 2, 1, t, fixX);
    }
    wake(9, 1, 0, Speech, 348);
    check(in.saveState() == fresh, "waking a picture sets one control");
    in.set(30, 3);
    in.set(31, 1);
    for (int t : {Voice, Speech, Synth, Chord})
    {
        tap(tabX(t), tabs);
        tap(fixX, fixY);
        check(count({0, 0, 1, 285}, [](uint32_t p) { return p == ui::black; }) == 285, "a picture the robot lacks leads to the others");
        tap(cardX(6), cardY(6));
    }
    in.set(30, 2);
    in.set(31, 0);
    tap(tabX(Play), tabs);
    check(in.saveState() == fresh, "and changes nothing by itself");

    // What is drawn gray is what control_state.h calls inactive, on every dial of every tab in every engine.
    const auto litDial = [&](int i) { return count({knobs[i] + 25, 254, 60, 22}, [](uint32_t p) { return p == ui::white; }) > 0; };
    int gray = 0, live = 0;
    std::vector<bool> reached(kParamCount + 1);
    for (int state = 0; state < 6; ++state)
        for (int mode = 0; mode < 7; ++mode)
        {
            in.set(30, mode == 6 ? 3 : mode);
            in.set(31, mode == 6 ? 1 : 0);
            in.set(2, state == 1 ? 1 : 0);
            in.set(23, state == 2 ? 0 : state == 3 ? 2 : 1);
            in.set(9, state == 4 ? 1 : 0);
            in.set(6, state == 5 ? 0 : 1);
            double values[kParamCount];
            for (uint32_t i = 0; i < kParamCount; ++i)
                values[i] = in.value(i + 1);
            for (int t = 0; t < 6; ++t)
            {
                tap(tabX(t), tabs);
                const auto page = bank();
                for (int i = 0; i < 6; ++i)
                {
                    const bool idle = inactiveReason(VocoderParam(page.param_ids[i]), values, false) != nullptr;
                    check(litDial(i) != idle, "a dial is gray exactly when its control does nothing");
                    ++(idle ? gray : live);
                    reached[page.param_ids[i]] = true;
                }
            }
        }
    std::printf("  dials drawn gray %d, lit %d\n", gray, live);
    // The other ten are the robots, the two sources with their tracks, Hold, and the chord of a pad.
    for (clap_id id : {1, 2, 9, 30, 31, 35, 36, 38, 39, 40})
    {
        check(!reached[id], "a control has one place");
        reached[id] = true;
    }
    check(std::count(reached.begin(), reached.end(), true) == kParamCount, "the open panel reaches every parameter");
    // Gray is a hint, not a lock: the encoder and the finger still set it up for later.
    in.set(6, 1);
    in.set(9, 0);
    in.set(30, 3);
    in.set(31, 1);
    tap(tabX(Synth), tabs);
    const double cutoff = in.value(15);
    tap(dialX[2], dials, 0, 30);
    check(in.value(15) < cutoff, "a grayed dial stays editable");
    in.loadState(fresh);
    tap(tabX(Play), tabs);

    // Rising and falling sound in every engine and on every tab, painted incrementally.
    for (int mode : {2, 4, 0, 1, 3, 5})
        for (int t = 0; t < 6; ++t)
        {
            in.set(30, mode);
            tap(tabX(t), tabs);
            for (int frame = 0; frame < 4; ++frame)
            {
                Spec step;
                step.frames = 256;
                step.sig = [&](uint64_t i, int, int) {
                    return float((frame % 3 == 0 ? 0.04 : 0.34) * std::sin((frame * 256 + i) * (0.027 + (frame + t) * 0.0061)));
                };
                render(in, step);
                update("meter paints within its clip");
                checkIncremental();
            }
        }
    in.loadState(fresh);
    update("back to the start");

    Surface small(480, 180);
    in.screen->on_open(in.p, small.w, small.h);
    check(screenDirtyOk(in, small, true, 1, n, rects), "compact panel respects stride and bounds");
    const auto smallMatches = [&] {
        Surface whole(480, 180);
        return screenDirtyOk(in, whole, true, 1, n, rects) && whole.px == small.px;
    };
    const auto tapSmall = [&](int x, int y) {
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, x * 480 / 780, y * 180 / 285) &&
              in.screen->touch(in.p, SIXTEEN_TOUCH_UP, x * 480 / 780, y * 180 / 285) &&
              screenDirtyOk(in, small, false, 1, n, rects) && n == 1, "compact tap and repaint");
        check(smallMatches(), "compact incremental paint matches a full render");
    };
    tapSmall(tabX(Voice), tabs);
    render(in, sc);
    check(screenDirtyOk(in, small, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && n > 0 && smallMatches(), "compact meters");
    tapSmall(names, plate);
    tapSmall(cardX(3), cardY(3));
    check(in.value(30) == 1, "compact line-up");
    tapSmall(cardX(3), cardY(3));
    writePpm(std::string(outDir) + "/screen-compact.ppm", small);
    tapSmall(tabX(InOut), tabs);
    expectBank(banks[InOut]);
    in.screen->on_close(in.p);
    check(remoteChanges > 12 && in.pages->count(in.p) == 7, "close restores seven normal pages");
    std::vector<bool> paged(kParamCount + 1);
    for (uint32_t i = 0; i < 7; ++i)
    {
        clap_remote_controls_page_t page{};
        check(in.pages->get(in.p, i, &page), "normal page");
        for (clap_id id : page.param_ids)
            if (id != CLAP_INVALID_ID)
                paged[id] = true;
    }
    check(std::count(paged.begin(), paged.end(), true) == kParamCount, "the normal pages reach every parameter");


    // While the pads play, the other hand has two XY pads, five buttons and a choice of chords.
    {
        struct Robot
        {
            const char* name;
            std::vector<std::pair<clap_id, double>> patch;
            clap_id axes[4]; // across and up on the left, across and up on the right
            clap_id third;   // what the middle button moves, and how far
            double to;
            std::vector<unsigned> play, chord;
        };
        const std::vector<unsigned> chordKnobs{40, 14, 17, 32, 19, 6}, retro{3, 5, 7, 8, 37, 6}, future{3, 5, 32, 37, 8, 6};
        const Robot players[] = {
            {"Classic", {{30, 0}}, {15, 16, 17, 19}, 8, .8, retro, chordKnobs},
            {"Intergalactic", {{30, 2}}, {15, 16, 17, 19}, 8, .8, retro, chordKnobs},
            {"Clockwork", {{30, 4}}, {15, 16, 17, 19}, 8, .8, retro, chordKnobs},
            {"Crystal", {{30, 1}}, {15, 16, 17, 19}, 8, .8, future, chordKnobs},
            {"Glass", {{30, 1}, {36, 1}}, {15, 16, 17, 19}, 8, .8, future, chordKnobs},
            {"Droid", {{30, 3}}, {8, 20, 17, 32}, 8, .8, {3, 5, 14, 19, 37, 6}, {}},
            {"Daft", {{30, 5}}, {14, 19, 17, 32}, 17, .6, {14, 17, 3, 20, 32, 6}, chordKnobs},
            {"an outside tone", {{30, 2}, {2, 1}}, {4, 32, 20, 19}, 8, .8, retro, {}}};
        for (const Robot& robot : players)
        {
            Instance on;
            for (auto [id, v] : robot.patch)
                on.set(id, v);
            static_cast<const sixteen_plugin_audio_input_t*>(on.p->get_extension(on.p, SIXTEEN_EXT_AUDIO_INPUT))->set_source(on.p, SIXTEEN_INPUT_EXTERNAL);
            on.activate();
            on.screen->on_open(on.p, 780, 285);
            Surface part(780, 285), whole(780, 285);
            check(screenDirtyOk(on, part, true, 1, n, rects), "a page for the pads");
            const auto paints = [&](int line) {
                check(screenDirtyOk(on, part, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "a pad page repaints within its clip", line);
                check(screenDirtyOk(on, whole, true, 1, n, rects) && whole.px == part.px, "and as a full render does", line);
            };
            const auto finger = [&](int32_t phase, int x, int y, int line = __builtin_LINE()) {
                check(on.screen->touch(on.p, phase, x, y), "a finger on the pad page", line);
                paints(line);
            };
            const auto range = [&](clap_id id) {
                clap_param_info_t p{};
                on.params->get_info(on.p, id - 1, &p);
                return std::pair{p.min_value, p.max_value};
            };
            const auto lights = [&](std::vector<unsigned> ids, int line = __builtin_LINE()) {
                double values[kParamCount];
                for (uint32_t i = 0; i < kParamCount; ++i)
                    values[i] = on.value(i + 1);
                clap_remote_controls_page_t page{};
                check(on.pages->get(on.p, 0, &page) && std::equal(ids.begin(), ids.end(), page.param_ids), robot.name, line);
                for (unsigned id : ids)
                    check(!inactiveReason(VocoderParam(id), values, true), "every knob beside the pads does something", line);
                return page;
            };
            const auto page = lights(robot.play);
            // Each corner of a field is an end of both its controls, and what they were is what the grip shows.
            for (int side = 0; side < 2; ++side)
            {
                const clap_id across = robot.axes[2 * side], up = robot.axes[2 * side + 1];
                const int left = side ? 494 : 217;
                check(!std::count(page.param_ids, page.param_ids + 6, across) || across == 17 || across == 14, "a field has controls of its own");
                finger(SIXTEEN_TOUCH_DOWN, left + 268, 75);
                check(on.value(across) == range(across).second && on.value(up) == range(up).second, "up and to the right is all of it");
                finger(SIXTEEN_TOUCH_MOVE, left + 2, 170);
                check(on.value(across) == range(across).first && on.value(up) == range(up).first, "down and to the left is none");
                finger(SIXTEEN_TOUCH_MOVE, left + 100, 110);
                const double x = on.value(across), y = on.value(up);
                finger(SIXTEEN_TOUCH_UP, left + 100, 110);
                check(on.value(across) == x && on.value(up) == y, "it stays where the finger leaves it");
                finger(SIXTEEN_TOUCH_DOWN, left + 112, 121);
                check(on.value(across) == x && on.value(up) == y, "a finger that lands on the grip picks it up");
                finger(SIXTEEN_TOUCH_UP, left + 112, 121);
                check(on.value(across) == x && on.value(up) == y, "and moves nothing");
            }
            OutEvents out;
            on.params->flush(on.p, nullptr, &out.list);
            for (int i = 0; i < 200; ++i)
                paints(__LINE__); // the plate goes back to the robot's name
            const std::pair<clap_id, double> thrown[] = {{3, -12}, {3, 12}, {robot.third, robot.to}, {9, 1}, {6, 0}};
            for (int i = 0; i < 5; ++i)
            {
                const auto [id, to] = thrown[i];
                const int x = 270 + 111 * i;
                const auto before = on.saveState();
                const auto resting = part.px;
                const double was = on.value(id);
                out.sigs.clear();
                finger(SIXTEEN_TOUCH_DOWN, x, 200);
                check(on.value(id) == to && part.px != resting, "a button acts at once");
                bool still = true;
                for (int y = 72; y < 173 && still && id == 6; ++y)
                    still = std::equal(&part.px[size_t(y) * part.stride + 217], &part.px[size_t(y) * part.stride + 765], &resting[size_t(y) * part.stride + 217]);
                check(still, "your own voice puts no part of the page to sleep");
                finger(SIXTEEN_TOUCH_MOVE, x + 60, 120);
                check(on.value(id) == to, "and for as long as the finger stays, wherever it slides");
                finger(SIXTEEN_TOUCH_UP, x + 60, 120);
                check(on.saveState() == before && part.px == resting, "and then everything is as it was");
                on.params->flush(on.p, nullptr, &out.list);
                check(out.sigs.size() == 4 && out.sigs[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN && out.sigs[1].value == to &&
                      out.sigs[2].value == was && out.sigs[3].type == CLAP_EVENT_PARAM_GESTURE_END &&
                      std::all_of(out.sigs.begin(), out.sigs.end(), [&, id = id](const auto& e) { return e.id == id; }),
                      "the host hears one gesture, there and back");
                // A lift that never comes.
                finger(SIXTEEN_TOUCH_DOWN, x, 200);
                finger(SIXTEEN_TOUCH_DOWN, tabX(Play), tabs);
                check(on.saveState() == before, "another touch lets go of the button");
                finger(SIXTEEN_TOUCH_UP, tabX(Play), tabs);
                finger(SIXTEEN_TOUCH_DOWN, x, 200);
                on.screen->on_close(on.p);
                check(on.saveState() == before, "and so does closing the panel");
                on.screen->on_open(on.p, 780, 285);
                check(screenDirtyOk(on, part, true, 1, n, rects) && part.px == resting, "which opens again as it was");
                on.params->flush(on.p, nullptr, &out.list);
            }
            finger(SIXTEEN_TOUCH_DOWN, 270, 200);
            on.set(3, 5);
            finger(SIXTEEN_TOUCH_UP, 270, 200);
            check(on.value(3) == 5, "a control that something else has moved stays there");
            on.set(6, 0);
            paints(__LINE__);
            finger(SIXTEEN_TOUCH_DOWN, fixX, fixY);
            finger(SIXTEEN_TOUCH_UP, fixX, fixY);
            check(on.value(6) == 1, "without the robot in the mix the page offers to bring it in");

            // Without its synth a vocoder gives the fields other controls, and their captions follow.
            const auto named = part.px;
            const double tone = on.value(2);
            on.set(2, tone ? 0 : 1);
            paints(__LINE__);
            const int caption = 60 * part.stride;
            check(std::equal(&part.px[caption + 230], &part.px[caption + 480], &named[caption + 230]) == (on.value(30) == 3 || on.value(30) == 5),
                  "a caption names what its field moves");
            on.set(2, tone);
            paints(__LINE__);
            // CHORD: what one pad plays.
            finger(SIXTEEN_TOUCH_DOWN, tabX(Chord), tabs);
            finger(SIXTEEN_TOUCH_UP, tabX(Chord), tabs);
            if (robot.chord.empty())
            {
                const auto fix = on.value(2) ? 0 : 1; // the tone comes back, or the robots to choose from
                const auto asleep = part.px;
                finger(SIXTEEN_TOUCH_DOWN, fixX, fixY);
                finger(SIXTEEN_TOUCH_UP, fixX, fixY);
                check(on.value(40) == 0 && part.px != asleep && (fix || on.value(2) == 0), "a page that does nothing says so, and how to wake it");
                continue;
            }
            lights(robot.chord);
            for (int i = 7; i >= 0; --i)
            {
                finger(SIXTEEN_TOUCH_DOWN, 283 + 139 * (i % 4), i < 4 ? 105 : 190);
                finger(SIXTEEN_TOUCH_UP, 283 + 139 * (i % 4), i < 4 ? 105 : 190);
                check(on.value(40) == i, "a button for each chord");
                finger(SIXTEEN_TOUCH_DOWN, 300, 60);
                finger(SIXTEEN_TOUCH_UP, 300, 60);
                check(on.value(40) == i, "and none above them");
            }
            const auto quiet = part.px;
            const clap_event_note_t pad{{sizeof pad, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0}, 1, 0, 0, 48, 1};
            Spec none;
            none.frames = 64;
            none.sig = [](uint64_t, int, int) { return 0.f; };
            render(on, none, &pad.header);
            paints(__LINE__);
            const auto lit = [&](const std::vector<uint32_t>& px) {
                int found = 0;
                for (int y = 55; y < 69; ++y)
                    for (int x = 420; x < 765; ++x)
                        found += bright(px[size_t(y) * part.stride + x]);
                return found;
            };
            const int single = lit(part.px);
            check(lit(quiet) == 0 && single > 5, "the page names the note of a held pad");
            on.set(40, 7);
            paints(__LINE__);
            check(lit(part.px) > 2 * single, "and those of its chord");
        }
        // Lex has no notes. Its page for the echoes stays with the pads as it is without them.
        Instance echo[2];
        Surface page[2]{{780, 285}, {780, 285}};
        for (int i = 0; i < 2; ++i)
        {
            echo[i].set(30, 3);
            echo[i].set(31, 1);
            if (i)
                static_cast<const sixteen_plugin_audio_input_t*>(echo[i].p->get_extension(echo[i].p, SIXTEEN_EXT_AUDIO_INPUT))
                    ->set_source(echo[i].p, SIXTEEN_INPUT_EXTERNAL);
            echo[i].activate();
            echo[i].screen->on_open(echo[i].p, 780, 285);
            check(screenDirtyOk(echo[i], page[i], true, 1, n, rects), "the echoes' page");
        }
        check(page[0].px == page[1].px, "the echoes are played as ever");
    }

    // The track picker, on track 1 of a host with sixteen.
    {
        Instance on;
        const auto* feed = static_cast<const sixteen_plugin_track_input_t*>(on.p->get_extension(on.p, SIXTEEN_EXT_TRACK_INPUT));
        feed->set_tracks(on.p, 16, 1);
        on.activate();
        on.screen->on_open(on.p, 780, 285);
        Surface part(780, 285), whole(780, 285);
        check(screenDirtyOk(on, part, true, 1, n, rects), "a page of a host with tracks");
        const auto press = [&](int x, int y, int line = __builtin_LINE()) {
            on.screen->touch(on.p, SIXTEEN_TOUCH_DOWN, x, y);
            on.screen->touch(on.p, SIXTEEN_TOUCH_UP, x + 6, y + 6);
            check(screenDirtyOk(on, part, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "picker repaint", line);
            check(screenDirtyOk(on, whole, true, 1, n, rects) && whole.px == part.px, "the picker paints as a full render does", line);
        };
        const auto track = [&](int t, int line = __builtin_LINE()) { press(248 + 69 * ((t - 1) % 8), t > 8 ? 148 : 100, line); };
        const auto is = [&](double source, double voiceTrack, double tone, double toneTrack) {
            return on.value(1) == source && on.value(38) == voiceTrack && on.value(2) == tone && on.value(39) == toneTrack;
        };
        press(tabX(InOut), tabs);
        const auto rows = part.px;
        press(route(4), voiceRow);
        check(part.px != rows && is(0, 0, 0, 0), "TRACK opens the picker and changes nothing yet");
        writePpm(std::string(outDir) + "/screen-tracks.ppm", part);
        track(1);
        check(is(0, 0, 0, 0), "Zilla's own track cannot be chosen");
        press(367, 200);
        check(is(0, 0, 0, 0), "there is no side to choose without a track");
        track(3);
        check(is(3, 3, 0, 0), "a track feeds the voice");
        track(16);
        check(is(3, 16, 0, 0), "another tap tries another track");
        press(467, 200);
        check(is(5, 16, 0, 0), "its right side only");
        press(700, 200);
        check(is(5, 16, 0, 0) && part.px != rows, "DONE returns to the page, which names the track");
        press(route(4), toneRow);
        track(9);
        check(is(5, 16, 4, 9), "a track feeds the tone");
        const auto picking = part.px;
        track(9);
        check(is(5, 16, 4, 9) && part.px != picking, "a second tap on a track takes it");
        press(route(0), toneRow);
        press(route(1), voiceRow);
        check(is(0, 16, 0, 9), "the other sources let go of the tracks and remember them");
        press(route(4), toneRow);
        const auto toneOpen = part.px;
        on.set(30, 5);
        check(screenDirtyOk(on, part, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && part.px != toneOpen, "Daft makes its own tone, so the picker closes");
        const auto daft = part.px;
        press(route(4), toneRow);
        check(part.px == daft && is(0, 16, 0, 9), "and stays closed");
        press(route(4), voiceRow);
        const auto sixteen = part.px;
        on.deactivate();
        feed->set_tracks(on.p, 8, 1);
        on.activate();
        check(screenDirtyOk(on, part, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && screenDirtyOk(on, whole, true, 1, n, rects) &&
              whole.px == part.px && part.px != sixteen, "a host with eight tracks offers eight");
        press(tabX(InOut), tabs);
        on.deactivate();
        feed->set_tracks(on.p, 16, 1);
        on.activate();
        check(screenDirtyOk(on, part, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && part.px == daft, "a tab leaves the picker");
        on.deactivate();
        feed->set_tracks(on.p, 0, 0);
        on.activate();
        check(screenDirtyOk(on, part, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && screenDirtyOk(on, whole, true, 1, n, rects) &&
              whole.px == part.px && part.px != daft, "without tracks the page offers AUX");
    }

    // Any size a host offers stays inside its canvas.
    for (const auto& size : {std::pair{240, 90}, {320, 285}, {780, 90}, {96, 32}, {1280, 468}})
    for (bool pads : {false, true})
    {
        Instance odd;
        Surface canvas(size.first, size.second);
        if (pads)
            static_cast<const sixteen_plugin_audio_input_t*>(odd.p->get_extension(odd.p, SIXTEEN_EXT_AUDIO_INPUT))->set_source(odd.p, SIXTEEN_INPUT_EXTERNAL);
        odd.screen->on_open(odd.p, canvas.w, canvas.h);
        for (int t = 0; t < 6; ++t)
        {
            odd.screen->touch(odd.p, SIXTEEN_TOUCH_DOWN, tabX(t) * canvas.w / 780, tabs * canvas.h / 285);
            odd.screen->touch(odd.p, SIXTEEN_TOUCH_UP, tabX(t) * canvas.w / 780, tabs * canvas.h / 285);
            check(screenDirtyOk(odd, canvas, t % 2 == 0, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "odd canvas sizes stay in bounds");
            odd.screen->touch(odd.p, SIXTEEN_TOUCH_DOWN, 400 * canvas.w / 780, 130 * canvas.h / 285);
            odd.screen->touch(odd.p, SIXTEEN_TOUCH_UP, 400 * canvas.w / 780, 130 * canvas.h / 285);
            check(screenDirtyOk(odd, canvas, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "nor does what a finger moves there");
        }
        odd.screen->on_close(odd.p);
    }

    // Version 1: a fresh forced render paints the whole 780 x 285 canvas and false means unchanged.
    Instance v1;
    v1.activate();
    Surface sf1(780, 285);
    sixteen_screen_surface_v1_t s1{sf1.px.data(), 780, 285, static_cast<uint16_t>(sf1.stride), 0};
    v1.screenV1->on_open(v1.p);
    check(v1.screenV1->render(v1.p, &s1, true), "v1 forced render returns true");
    bool opaque = true;
    for (int y = 0; y < 285 && opaque; ++y)
        for (int x = 0; x < 780 && opaque; ++x)
            opaque = sf1.px[static_cast<size_t>(y) * sf1.stride + x] != Surface::kCanary;
    check(opaque, "v1 forced render paints the whole canvas");
    check(! v1.screenV1->render(v1.p, &s1, false), "v1 idle frame returns false");
    uint32_t encoders[6];
    char title[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE];
    check(v1.screenV1->knobs && v1.screenV1->knobs(v1.p, encoders, title) &&
          encoders[0] == 3 && encoders[5] == 6 && !std::strcmp(title, "Retro"), "v1 encoder map");
    v1.screenV1->on_close(v1.p);
    check(!v1.screenV1->knobs(v1.p, encoders, title), "v1 releases the encoder bank on close");
    v1.deactivate();
    in.deactivate();

    // A remote model change while a finger is down must close both old gestures
    // without writing to the replacement axes, even if no UP will arrive.
    Instance interrupted;
    auto* screen = interrupted.screen;
    auto* plugin = interrupted.p;
    screen->on_open(plugin, 780, 285);
    check(screen->touch(plugin, SIXTEEN_TOUCH_DOWN, 100, 80), "grab the face");
    interrupted.set(30, 5);
    const double tone = interrupted.value(20), moved = interrupted.value(3);
    check(screen->touch(plugin, SIXTEEN_TOUCH_MOVE, 150, 60) &&
          interrupted.value(20) == tone && interrupted.value(3) == moved, "engine switch never writes new axes");
    OutEvents ends;
    interrupted.params->flush(plugin, nullptr, &ends.list);
    const auto ended = [&](clap_id id) {
        return std::count_if(ends.sigs.begin(), ends.sigs.end(), [id](const auto& event) {
            return event.type == CLAP_EVENT_PARAM_GESTURE_END && event.id == id;
        }) == 1;
    };
    check(ended(3) && ended(5), "both face gestures end on a bank change");
    interrupted.set(30, 1);
    check(screen->touch(plugin, SIXTEEN_TOUCH_DOWN, dialX[2], dials), "grab Future Width dial");
    screen->on_close(plugin);
    interrupted.params->flush(plugin, nullptr, &ends.list);
    check(ended(32), "closing the screen ends the dial gesture");
    // A chord drag brackets each note it moves, once.
    for (auto [id, v] : {std::pair{30, 2}, {25, 49}, {26, 52}})
        interrupted.set(id, v);
    screen->on_open(plugin, 780, 285);
    check(screen->touch(plugin, SIXTEEN_TOUCH_DOWN, white(0), low) && screen->touch(plugin, SIXTEEN_TOUCH_MOVE, white(1), low),
          "slide a chord");
    screen->on_close(plugin);
    OutEvents chord;
    interrupted.params->flush(plugin, nullptr, &chord.list);
    for (clap_id id : {13, 25, 26, 27, 28})
    {
        const auto times = [&](uint16_t type) {
            return std::count_if(chord.sigs.begin(), chord.sigs.end(),
                                 [&](const auto& e) { return e.type == type && e.id == id; });
        };
        const int expected = id < 27 ? 1 : 0;
        check(times(CLAP_EVENT_PARAM_GESTURE_BEGIN) == expected && times(CLAP_EVENT_PARAM_GESTURE_END) == expected,
              "a chord drag brackets only the notes it moves");
    }
    check(interrupted.value(13) == 38 && interrupted.value(25) == 42 && interrupted.value(26) == 45, "the chord slid to D");
}

// The host saves what the panel changed only when the plug-in says so.
void testPanelSaves()
{
    std::printf("-- panel edits are saved\n");
    Instance in;
    in.activate();
    Surface sf(780, 285);
    uint32_t n = 0;
    std::vector<sixteen_screen_rect_t> rects;
    in.screen->on_open(in.p, 780, 285);
    check(screenDirtyOk(in, sf, true, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "open the panel");
    auto last = in.saveState();
    int edits = 0, closed = 0, quiet = 0, needless = 0, loads = 0;
    // Taps, drags and drags that the closing panel cuts off, spread over the panel.
    for (int i = 0; i < 1200; ++i)
    {
        const int x = int(std::fmod(.5 + .7548776662466927 * i, 1) * 780), y = int(std::fmod(.5 + .5698402909980532 * i, 1) * 285);
        const int marks = stateMarks;
        const bool drags = i % 3 == 0, closes = i % 9 == 0 || i % 9 == 3;
        in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, x, y);
        if (drags)
            in.screen->touch(in.p, SIXTEEN_TOUCH_MOVE, std::min(x + 45, 779), std::max(y - 30, 0));
        if (i % 9 == 3 && in.saveState() != last)
        {
            in.loadState(last); // in the middle of the drag: what it had changed is gone, so nothing is left to save
            in.screen->on_close(in.p);
            check(stateMarks == marks && in.saveState() == last, "a load ends the drag's edit");
            ++loads;
        }
        else if (closes)
            in.screen->on_close(in.p);
        else
            in.screen->touch(in.p, SIXTEEN_TOUCH_UP, drags ? std::min(x + 45, 779) : x, drags ? std::max(y - 30, 0) : y);
        const auto now = in.saveState();
        check(stateMarks - marks <= 1, "a tap or a drag marks the state once");
        if (now != last)
        {
            check(stateMarks > marks, "an edit on the panel marks the state unsaved");
            ++edits;
            closed += closes;
            last = now;
        }
        else
        {
            ++quiet;
            needless += stateMarks - marks; // a throw that sprang back, or a drag that came back
        }
        if (closes)
            in.screen->on_open(in.p, 780, 285);
        screenDirtyOk(in, sf, closes, SIXTEEN_SCREEN_MAX_DIRTY, n, rects);
    }
    check(edits > 300 && closed > 20 && loads > 20, "enough edits to judge");
    check(quiet > 100 && needless * 10 < quiet, "a touch that changes nothing needs no mark");
    std::printf("  %d edits, %d of them cut off by closing the panel; %d of %d other touches marked\n", edits, closed,
                needless, quiet);
    {
        const int marks = stateMarks;
        in.screen->selector_turn(in.p, 1);
        const auto now = in.saveState();
        check(stateMarks - marks == (now != last), "a turn of the selector marks what it changed");
        last = now;
    }
    const int marks = stateMarks;
    in.set(zilla::kCutoff, .25);
    check(in.preset("short-circuit") && in.saveState() != last, "a knob and a preset change the state");
    in.loadState(last);
    check(stateMarks == marks, "what the host changes needs no mark");
    in.screen->on_close(in.p);
    const clap_host_state_t noMark{};
    for (const auto* offered : {static_cast<const clap_host_state_t*>(nullptr), &noMark})
    {
        stateHost = offered;
        Instance other;
        stateHost = &kStateHost;
        other.screen->on_open(other.p, 780, 285);
        const auto before = other.saveState();
        for (int i = 0; i < 40; ++i)
            for (const auto phase : {SIXTEEN_TOUCH_DOWN, SIXTEEN_TOUCH_UP})
                other.screen->touch(other.p, phase, (i * 97 + 20) % 780, (i * 61 + 15) % 285);
        check(other.saveState() != before && stateMarks == marks, "the panel works in a host without clap.state");
        other.screen->on_close(other.p);
    }
}

void testFormants()
{
    std::printf("-- formant tracking and sibilance\n");
    auto noise = [](uint64_t n, int ch) {
        uint64_t x = n * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(ch + 3) * 0xBF58476D1CE4E5B9ull + 12345;
        x ^= x >> 31;
        x *= 0x94D049BB133111EBull;
        x ^= x >> 29;
        return static_cast<float>((static_cast<double>(x >> 11) / 9007199254740992.0) * 2 - 1);
    };
    // Modulator tones at 600 Hz and 1800 Hz (separate runs, carrier = white noise on the aux input).
    {
        auto runTone = [&](double f) {
            Instance in;
            check(in.preset("classic-16"), "Classic 16 reference");
            in.set(1, 0);    // In L+R
            in.set(2, 4);    // Carrier = Aux L+R
            in.set(10, 0.0); // sibilance off
            in.set(22, 0.0); // tolerance off
            in.set(23, 0);   // Buzz mode: filter-bank tracking without the hiss noise carrier
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = [&](uint64_t n, int ch, int port) {
                const double t = static_cast<double>(n) / 44100.0;
                if (port == 1)
                    return static_cast<float>(0.3 * noise(n, ch));
                return static_cast<float>(0.25 * std::sin(6.283185307179586 * f * t));
            };
            const Run r = render(in, sc);
            in.deactivate();
            return std::make_pair(goertzel(r.l, 17640, 17640, 600.0), goertzel(r.l, 17640, 17640, 1800.0));
        };
        const auto a = runTone(600.0), b = runTone(1800.0);
        std::printf("   tone-follow: 600 Hz mod -> 600 Hz %.2e, 1800 Hz %.2e; 1800 Hz mod -> 600 Hz %.2e, 1800 Hz %.2e\n",
                    a.first, a.second, b.first, b.second);
        check(a.first > 4.0 * b.first, "600 Hz modulator tone opens the 600 Hz band, not 1800 Hz");
        check(b.second > 4.0 * a.second, "1800 Hz modulator tone opens the 1800 Hz band, not 600 Hz");
    }
    // Coherent bank response: the same sine on the modulator and the carrier, swept across every Moog band
    // centre and every internal crossover edge. A smooth bank recombines this with a small spread in level.
    {
        static const double sweep[] = {89.2, 159.0, 178.3, 200.0, 224.5, 252.0, 282.6, 317.0, 356.1, 400.0,
                                       449.0, 504.0, 565.6, 635.0, 712.7, 800.0, 898.0, 1008.0, 1131.5, 1270.0,
                                       1425.6, 1600.0, 1796.0, 2016.0, 2262.9, 2540.0, 2850.9, 3200.0, 3591.9, 4032.0,
                                       4526.3};
        std::vector<double> pw;
        for (double f : sweep)
        {
            Instance in;
            check(in.preset("classic-16"), "Classic 16 reference");
            in.set(1, 1);    // Mod src = In L
            in.set(2, 2);    // Carrier = In L (the same signal)
            in.set(10, 0.0); // sibilance off
            in.set(22, 0.0); // tolerance off
            in.set(23, 0);   // Buzz mode: coherent filter-bank response without the hiss noise carrier
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = [&](uint64_t n, int ch, int port) {
                const double t = static_cast<double>(n) / 44100.0;
                return port == 0 ? static_cast<float>(0.25 * std::sin(6.283185307179586 * f * t)) : 0.0f;
            };
            const Run r = render(in, sc);
            in.deactivate();
            pw.push_back(goertzel(r.l, 22050, 22050, f));
        }
        std::vector<double> sorted = pw;
        std::sort(sorted.begin(), sorted.end());
        const double med = sorted[sorted.size() / 2];
        double lo = 1e9, hi = -1e9, loMid = 1e9, hiMid = -1e9;
        for (size_t si = 0; si < pw.size(); ++si)
        {
            const double d = 10.0 * std::log10(pw[si] / med + 1e-30);
            lo = std::min(lo, d);
            hi = std::max(hi, d);
            if (si > 0) // skip the deliberately trimmed wide low band's centre
            {
                loMid = std::min(loMid, d);
                hiMid = std::max(hiMid, d);
            }
        }
        std::printf("   bank response sweep: all bands %.1f..%.1f dB (%.1f); bands 1..15 %.1f..%.1f dB (%.1f)\n",
                    lo, hi, hi - lo, loMid, hiMid, hiMid - loMid);
        check(hiMid - loMid < 5.0, "coherent bank response is flat across the 15 mid and high bands");
    }
    // Sub-bass rumble high-pass: a 30 Hz sine must sit well below an 80 Hz sine (the 45 Hz high-pass is above it).
    {
        auto lowPower = [&](double f) {
            Instance in;
            check(in.preset("classic-16"), "Classic 16 reference");
            in.set(1, 1);
            in.set(2, 2);
            in.set(10, 0.0);
            in.set(22, 0.0);
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = [&](uint64_t n, int ch, int port) {
                const double t = static_cast<double>(n) / 44100.0;
                return port == 0 ? static_cast<float>(0.25 * std::sin(6.283185307179586 * f * t)) : 0.0f;
            };
            const Run r = render(in, sc);
            in.deactivate();
            return goertzel(r.l, 22050, 22050, f);
        };
        const double p30 = lowPower(30.0), p80 = lowPower(80.0);
        std::printf("   sub-bass: 30 Hz %.2e vs 80 Hz %.2e (%.1f dB)\n", p30, p80, 10.0 * std::log10(p30 / p80));
        check(p30 < 0.08 * p80, "the 45 Hz high-pass removes sub-bass rumble");
    }
    // Aliasing: high saw note through one open band; measure the harmonic at 3x the note against the alias
    // that a 1x-sampled PolyBLEP saw produces at 2992 Hz from its 45th harmonic.
    {
        Instance in;
        check(in.preset("classic-16"), "Classic 16 reference");
        in.set(2, 0);    // Carrier = Voice
        in.set(12, 0);   // Wave = Saw
        in.set(13, 84);  // Note = C6 (1046.5 Hz)
        in.set(15, 1.0); // Cutoff max (12 kHz)
        in.set(16, 0.0); // Resonance 0
        in.set(10, 0.0); // sibilance off
        in.set(22, 0.0); // tolerance off
        in.set(23, 0);   // Buzz mode: voice aliasing test without the hiss noise carrier
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = [&](uint64_t n, int ch, int port) {
            const double t = static_cast<double>(n) / 44100.0;
            return port == 0 ? static_cast<float>(0.25 * std::sin(6.283185307179586 * 2851.0 * t)) : 0.0f;
        };
        const Run r = render(in, sc);
        in.deactivate();
        const double tone = goertzelHann(r.l, 22050, 22050, 3139.5);
        const double alias = goertzelHann(r.l, 22050, 22050, 2992.5);
        std::printf("   saw alias: 3rd harmonic %.2e, 2992.5 Hz alias %.2e (%.1f dB)\n", tone, alias,
                    10.0 * std::log10(alias / std::max(1e-30, tone)));
        check(alias < 0.002 * tone, "the oversampled voice keeps saw aliasing low");
    }
    // The DIRECT high channel (the Moog vocoder's above-5080 Hz path): white-noise modulator, Sibilance 0 vs 1.
    double sib[2] = {0, 0};
    for (int pass = 0; pass < 2; ++pass)
    {
        Instance in;
        check(in.preset("classic-16"), "Classic 16 reference");
        in.set(10, pass == 0 ? 0.0 : 1.0);
        in.set(22, 0.0);
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = [&](uint64_t n, int ch, int port) {
            return port == 0 ? static_cast<float>(0.25 * noise(n, ch)) : 0.0f;
        };
        const Run r = render(in, sc);
        in.deactivate();
        sib[pass] = goertzel(r.l, 17640, 17640, 8000.0) + goertzel(r.l, 17640, 17640, 9500.0);
    }
    std::printf("   sibilance at 8-9.5 kHz: off %.2e, full %.2e\n", sib[0], sib[1]);
    check(sib[1] > 4.0 * sib[0], "Sibilance adds the direct high channel");

    // Balance: -1 = Buzz (external carrier), +1 = Hiss (pink-noise carrier + DIRECT highs), applied to the
    // VCA inputs (Moog's Balance mixes carrier and noise into the synthesizer VCAs).
    double balHigh[2] = {0, 0}, balVoiced[2] = {0, 0};
    for (int pass = 0; pass < 2; ++pass)
    {
        Instance in;
        check(in.preset("classic-16"), "Classic 16 reference");
        in.set(24, pass == 0 ? -1.0 : 1.0);
        in.set(10, 1.0);
        in.set(22, 0.0);
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = [&](uint64_t n, int ch, int port) {
            return port == 0 ? static_cast<float>(0.25 * noise(n, ch)) : 0.0f;
        };
        const Run r = render(in, sc);
        in.deactivate();
        balHigh[pass] = goertzel(r.l, 17640, 17640, 8000.0) + goertzel(r.l, 17640, 17640, 9500.0);
    }
    for (int pass = 0; pass < 2; ++pass)
    {
        Instance in;
        check(in.preset("classic-16"), "Classic 16 reference");
        in.set(24, pass == 0 ? -1.0 : 1.0);
        in.set(10, 0.0); // direct highs off: only the voiced carrier bands differ
        in.set(22, 0.0);
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = [&](uint64_t n, int, int port) {
            const double t = static_cast<double>(n) / 44100.0;
            return port == 0 ? static_cast<float>(0.25 * std::sin(6.283185307179586 * 200.0 * t)) : 0.0f;
        };
        const Run r = render(in, sc);
        in.deactivate();
        balVoiced[pass] = rmsOf(r, 11025, 44100);
    }
    std::printf("   Balance: 8-9.5 kHz at Buzz %.2e, at Hiss %.2e; voiced bands RMS at Buzz %.3f, at Hiss %.3f\n",
                balHigh[0], balHigh[1], balVoiced[0], balVoiced[1]);
    check(balHigh[1] > 4.0 * balHigh[0], "Balance raises the hiss side (noise carrier and DIRECT highs)");
    check(balVoiced[0] > 1.5 * balVoiced[1], "Balance lowers the buzz side (external carrier bands)");

    // Hiss/Buzz mode (the Moog front-panel switch): a 200 Hz modulator is Buzz only, an 8 kHz modulator is Hiss only.
    double modeLow[3] = {0, 0, 0}, modeHigh[3] = {0, 0, 0};
    for (int m = 0; m < 3; ++m)
    {
        for (int pass = 0; pass < 2; ++pass)
        {
            Instance in;
            check(in.preset("classic-16"), "Classic 16 reference");
            in.set(23, m);
            in.set(10, 1.0);
            in.set(22, 0.0);
            in.activate();
            Spec sc;
            sc.frames = 44100 * 2;
            const double f = pass == 0 ? 200.0 : 8000.0;
            sc.sig = [&](uint64_t n, int, int port) {
                return port == 0 ? static_cast<float>(0.3 * std::sin(6.283185307179586 * f * static_cast<double>(n) / 44100.0))
                                 : 0.0f;
            };
            const Run r = render(in, sc);
            in.deactivate();
            (pass == 0 ? modeLow : modeHigh)[m] = rmsOf(r, 44100, 79400);
        }
    }
    std::printf("   Hiss/Buzz modes: 200 Hz mod buzz %.3f / %.3f / %.3f; 8 kHz mod hiss %.3f / %.3f / %.3f\n",
                modeLow[0], modeLow[1], modeLow[2], modeHigh[0], modeHigh[1], modeHigh[2]);
    check(modeLow[0] > 0.02, "Buzz mode voices a 200 Hz modulator");
    check(modeLow[2] < 0.02 * modeLow[0], "Hiss mode rejects a 200 Hz modulator");
    check(modeHigh[2] > 0.01, "Hiss mode passes an 8 kHz modulator");
    check(modeHigh[2] > 2.0 * modeHigh[0], "the direct channel gives Hiss mode its highs beyond Buzz");
    check(modeLow[1] > 0.95 * modeLow[0] && modeLow[1] < 1.1 * modeLow[0], "Hiss+Buzz keeps the voiced bands");

    // Hiss mode carries synthesized hiss (the gated pink-noise bands) as well as the DIRECT highs: with a
    // white-noise modulator and Sibilance 0, Hiss mode still outputs the synthesized noise bands.
    {
        auto noise = [](uint64_t n, int ch) {
            uint64_t x = n * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(ch + 9) * 0xBF58476D1CE4E5B9ull + 777;
            x ^= x >> 31;
            x *= 0x94D049BB133111EBull;
            x ^= x >> 29;
            return static_cast<float>((static_cast<double>(x >> 11) / 9007199254740992.0) * 2 - 1);
        };
        Instance in;
        check(in.preset("classic-16"), "Classic 16 reference");
        in.set(23, 2);   // Hiss only
        in.set(10, 0.0); // direct highs off: only synthesized hiss remains
        in.set(22, 0.0);
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = [&](uint64_t n, int ch, int port) {
            return port == 0 ? static_cast<float>(0.25 * noise(n, ch)) : 0.0f;
        };
        const Run r = render(in, sc);
        in.deactivate();
        const double synth = rmsOf(r, 11025, 44100);
        std::printf("   Hiss mode synthesized hiss (white-noise mod, Sibilance 0): RMS %.4f\n", synth);
        check(synth > 0.01, "Hiss mode includes the synthesized pink-noise bands");
    }

    // Hiss/Buzz discriminator (Bode 7702 voice-activated switching): voiced sounds keep the external carrier;
    // unvoiced talk syllables open the pink-noise carrier gate in Hiss+Buzz mode, adding upper-band energy
    // that Buzz mode (which suppresses all hiss) does not have.
    {
        const std::vector<float> talk = makeTalk(44100 * 2);
        auto runTalk = [&](int mode) {
            Instance in;
            check(in.preset("classic-16"), "Classic 16 reference");
            in.set(23, mode);
            in.set(10, 0.0); // sibilance off: only the synthesized noise carrier can differ
            in.set(22, 0.0);
            in.activate();
            Spec sc;
            sc.frames = talk.size();
            sc.sig = [&](uint64_t n, int, int port) { return port == 0 ? talk[n] : 0.0f; };
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        const Run buzz = runTalk(0), mix = runTalk(1);
        double pb[16], pm[16];
        bandBalance(buzz.l, 22050, 44100, pb);
        bandBalance(mix.l, 22050, 44100, pm);
        double hb = 0, hm = 0;
        for (int i = 12; i < 16; ++i)
        {
            hb += std::pow(10.0, pb[i] / 10.0);
            hm += std::pow(10.0, pm[i] / 10.0);
        }
        const double hissRatio = hm / std::max(1e-30, hb);
        auto runVoiced = [&](int mode) {
            Instance in;
            check(in.preset("classic-16"), "Classic 16 reference");
            in.set(23, mode);
            in.set(10, 0.0);
            in.set(22, 0.0);
            in.activate();
            Spec sc;
            sc.frames = 44100;
            sc.sig = [&](uint64_t n, int, int port) {
                const double t = static_cast<double>(n) / 44100.0;
                return port == 0 ? static_cast<float>(0.25 * std::sin(6.283185307179586 * 200.0 * t)) : 0.0f;
            };
            const Run r = render(in, sc);
            in.deactivate();
            return r;
        };
        const Run vb = runVoiced(0), vm = runVoiced(1);
        double db = 0, dm = 0;
        for (size_t i = 11025; i < 44100; ++i)
        {
            db += static_cast<double>(vb.l[i]) * vb.l[i];
            dm += static_cast<double>(vm.l[i]) * vm.l[i];
        }
        const double voicedRatio = dm / std::max(1e-30, db);
        std::printf("   hiss discriminator: upper-band Hiss+Buzz/Buzz %.2fx; voiced 200 Hz mod power ratio %.4f\n",
                    hissRatio, voicedRatio);
        check(hissRatio > 1.3, "the Hiss/Buzz discriminator adds synthesized pink-noise hiss on unvoiced sounds");
        check(voicedRatio > 0.98 && voicedRatio < 1.02, "the Hiss/Buzz discriminator keeps the carrier for voiced sounds");
    }

    // Band balance with the synthetic talk modulator and the default voice carrier, and white-noise balance.
    {
        auto noise = [](uint64_t n, int ch) {
            uint64_t x = n * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(ch + 9) * 0xBF58476D1CE4E5B9ull + 777;
            x ^= x >> 31;
            x *= 0x94D049BB133111EBull;
            x ^= x >> 29;
            return static_cast<float>((static_cast<double>(x >> 11) / 9007199254740992.0) * 2 - 1);
        };
        Instance own;
        check(own.preset("classic-16"), "Classic 16 reference");
        own.set(2, 4); // Carrier = Aux L+R (white noise)
        own.set(10, 0.0);
        own.set(22, 0.0);
        own.activate();
        Spec ownSc;
        ownSc.frames = 44100 * 2;
        ownSc.sig = [&](uint64_t n, int ch, int port) { return static_cast<float>(0.25 * noise(n, ch + port * 2)); };
        const Run ownRun = render(own, ownSc);
        own.deactivate();
        double pw[16];
        bandBalance(ownRun.l, 22050, 44100, pw);
        std::printf("   band balance (noise carrier) dB:");
        for (int i = 0; i < 16; ++i)
            std::printf(" %+.1f", pw[i]);
        std::printf("\n");

        // talk through the default patch
        const std::vector<float> talk = makeTalk(44100 * 2);
        {
            double bp[16];
            bandBalance(talk, 22050, 44100, bp);
            std::printf("   band balance (talk signal) dB:");
            for (int i = 0; i < 16; ++i)
                std::printf(" %+.1f", bp[i]);
            std::printf("\n");
        }
        {
            // talk + white-noise carrier on the aux input
            Instance n;
            check(n.preset("classic-16"), "Classic 16 reference");
            n.set(2, 4); // Carrier = Aux L+R
            n.set(10, 0.0);
            n.set(22, 0.0);
            n.activate();
            Spec nsc;
            nsc.frames = 44100 * 2;
            nsc.sig = [&](uint64_t k, int ch, int port) {
                if (port == 1)
                    return static_cast<float>(0.25 * noise(k, ch + 4));
                return talk[static_cast<size_t>(k) % talk.size()];
            };
            const Run nr = render(n, nsc);
            n.deactivate();
            double np[16];
            bandBalance(nr.l, 22050, 44100, np);
            std::printf("   band balance (talk + noise carrier) dB:");
            for (int i = 0; i < 16; ++i)
                std::printf(" %+.1f", np[i]);
            std::printf("\n");
        }
        Instance in;
        check(in.preset("classic-16"), "Classic 16 reference");
        in.activate();
        Spec sc;
        sc.frames = 44100 * 2;
        sc.sig = [&](uint64_t n, int, int port) {
            return port == 0 ? talk[static_cast<size_t>(n) % talk.size()] : 0.0f;
        };
        const Run r = render(in, sc);
        in.deactivate();
        double tp[16];
        bandBalance(r.l, 22050, 44100, tp);
        std::printf("   band balance (talk + voice) dB:");
        for (int i = 0; i < 16; ++i)
            std::printf(" %+.1f", tp[i]);
        std::printf("   rms %.3f peak %.3f\n", rmsOf(r, 0, r.l.size()), peakOf(r));
        // The output's envelope should follow the modulator's (50 ms RMS windows).
        {
            const size_t win = 2205, nwin = 88200 / win;
            double ax[64], ay[64], mx = 0, my = 0;
            for (size_t w = 0; w < nwin && w < 64; ++w)
            {
                double x = 0, y = 0;
                for (size_t k = 0; k < win; ++k)
                {
                    const double a = talk[w * win + k], b = r.l[w * win + k];
                    x += a * a;
                    y += b * b;
                }
                ax[w] = std::sqrt(x / win);
                ay[w] = std::sqrt(y / win);
                mx += ax[w];
                my += ay[w];
            }
            mx /= nwin;
            my /= nwin;
            double num = 0, dx = 0, dy = 0;
            for (size_t w = 0; w < nwin; ++w)
            {
                num += (ax[w] - mx) * (ay[w] - my);
                dx += (ax[w] - mx) * (ax[w] - mx);
                dy += (ay[w] - my) * (ay[w] - my);
            }
            const double corr = num / std::sqrt(std::max(1e-12, dx * dy));
            std::printf("   envelope tracking correlation %.2f\n", corr);
            check(corr > 0.7, "output envelope follows the modulator envelope");
        }

        // tonal balance experiments: (Sharp, Cutoff, Resonance, Tone, Note)
        const double cfg[][5] = {{0.5, 0.86, 0.18, 0.50, 33}, {0.5, 0.86, 0.18, 0.50, 35},
                                 {0.7, 0.86, 0.18, 0.50, 33}};
        for (const auto& c5 : cfg)
        {
            Instance c;
            check(c.preset("classic-16"), "Classic 16 reference");
            c.set(5, c5[0]);
            c.set(13, c5[4]);
            c.set(15, c5[1]);
            c.set(16, c5[2]);
            c.set(20, c5[3]);
            c.set(22, 0.0);
            c.activate();
            const Run cr = render(c, sc);
            c.deactivate();
            double cp[16];
            bandBalance(cr.l, 22050, 44100, cp);
            std::printf("   talk + voice sharp %.2f cut %.2f res %.2f tone %.2f note %.0f dB:", c5[0], c5[1], c5[2], c5[3], c5[4]);
            for (int i = 0; i < 16; ++i)
                std::printf(" %+.1f", cp[i]);
            std::printf("   rms %.3f\n", rmsOf(cr, 0, cr.l.size()));
        }
    }
}

void testLevels()
{
    std::printf("-- levels and demo renders\n");
    // Level with the kit's test signal and default parameters.
    {
        Instance in;
        in.activate();
        Spec sc;
        sc.frames = 44100;
        sc.sig = testSignal;
        const Run r = render(in, sc);
        std::printf("   test signal, defaults: rms %.3f, peak %.3f\n", rmsOf(r, 0, r.l.size()), peakOf(r));
        in.deactivate();
    }

    const size_t frames = 44100 * 4;
    const std::vector<float> talk = makeTalk(frames + 44100);
    // The demo WAVs are peak-normalised to 0.85 so every take is easy to audition on the Mac.
    auto writeNorm = [&](const char* name, const std::vector<float>& L, const std::vector<float>& R) {
        float pk = 0.0f;
        for (size_t i = 0; i < L.size(); ++i)
            pk = std::max(pk, std::max(std::fabs(L[i]), std::fabs(R[i])));
        const float g = pk > 0.0f ? 0.85f / pk : 1.0f;
        std::vector<float> ln(L.size()), rn(R.size());
        for (size_t i = 0; i < L.size(); ++i)
        {
            ln[i] = L[i] * g;
            rn[i] = R[i] * g;
        }
        check(wav::write(std::string(outDir) + "/" + name + ".wav", ln, rn), "demo wav");
    };

    // Demo 1: default Classic 16, external input as modulator, built-in voice as carrier.
    {
        Instance in;
        in.preset("classic-16");
        in.activate();
        Spec sc;
        sc.frames = frames;
        sc.sig = [&](uint64_t n, int, int port) {
            return port == 0 ? talk[static_cast<size_t>(n) % talk.size()] : 0.0f;
        };
        // Chorale: five voices (Note + Note2..Note5) hold a chord each second and glide between them:
        // C major -> A minor -> F major -> G major, then a final C hold with a pitch bend.
        // Stored note values are plain MIDI notes; 0 would mean Off.
        struct Chord { int n[5]; };
        const Chord chords[4] = {{{48, 52, 55, 60, 64}},   // C  (C3 E3 G3 C4 E4)
                                 {{45, 52, 57, 60, 64}},   // Am (A2 E3 A3 C4 E4) voiced in close position
                                 {{41, 48, 53, 57, 60}},   // F  (F2 C3 F3 A3 C4)
                                 {{43, 47, 50, 55, 59}}};  // G  (G2 B2 D3 G3 B3)
        for (int c = 0; c < 4; ++c)
        {
            const uint64_t at = static_cast<uint64_t>(c) * 44100;
            sc.events.push_back({at, 13, static_cast<double>(chords[c].n[0])});
            sc.events.push_back({at, 25, static_cast<double>(chords[c].n[1])});
            sc.events.push_back({at, 26, static_cast<double>(chords[c].n[2])});
            sc.events.push_back({at, 27, static_cast<double>(chords[c].n[3])});
            sc.events.push_back({at, 28, static_cast<double>(chords[c].n[4])});
        }
        // Final 1 s: back to C with a slow Fine bend, so the glide slope, drift wobble and ladder tracking
        // can be heard as a continuous analog-style bend, not note steps.
        sc.events.push_back({176400, 13, 48});
        sc.events.push_back({176400, 25, 52});
        sc.events.push_back({176400, 26, 55});
        sc.events.push_back({176400, 27, 60});
        sc.events.push_back({176400, 28, 64});
        for (uint64_t at = 176400; at < frames; at += 2205)
        {
            const double ph = static_cast<double>(at - 176400) / 22050.0;
            const double cents = 30.0 * std::sin(6.283185307179586 * 0.55 * ph);
            sc.events.push_back({at, 14, cents});
        }
        const Run r = render(in, sc);
        std::printf("   demo voice: rms %.3f, peak %.3f\n", rmsOf(r, 0, r.l.size()), peakOf(r));
        writeNorm("demo-1-voice-carrier", r.l, r.r);
        in.deactivate();
    }
    // Demo 2: modulator from the main input's left channel, carrier from its right (another track / dual-mono).
    {
        Instance in;
        in.preset("classic-16");
        in.set(1, 1); // Mod src = In L
        in.set(2, 3); // Carrier = In R
        in.activate();
        Spec sc;
        sc.frames = frames;
        sc.sig = [&](uint64_t n, int ch, int port) {
            if (port != 0)
                return 0.0f;
            if (ch == 0)
                return talk[static_cast<size_t>(n) % talk.size()];
            // a simple saw-ish melody on the carrier channel
            const double t = static_cast<double>(n) / 44100.0;
            const int step = static_cast<int>(t / 0.5) % 5;
            const double notes[5] = {130.81, 164.81, 196.0, 220.0, 164.81};
            const double f = notes[step];
            const double ph = std::fmod(t * f, 1.0);
            return static_cast<float>(0.35 * (2.0 * ph - 1.0) * (0.75 + 0.25 * std::sin(6.283185307179586 * 0.25 * t)));
        };
        const Run r = render(in, sc);
        std::printf("   demo track carrier: rms %.3f, peak %.3f\n", rmsOf(r, 0, r.l.size()), peakOf(r));
        writeNorm("demo-2-track-carrier", r.l, r.r);
        in.deactivate();
    }
    // Demo 3: every bundled preset, 1.6 s each.
    {
        const char* keys[] = {"classic-16", "shortwave-77", "deep-oracle", "whisper-line",
                              "tape-choir", "arcade-robot", "track-carrier", "send-split", "chorale-5", "future-16", "vf11-11"};
        std::vector<float> ml, mr;
        for (const char* key : keys)
        {
            Instance in;
            in.preset(key);
            const bool auxCarrier = std::strcmp(key, "track-carrier") == 0;
            const bool split = std::strcmp(key, "send-split") == 0;
            if (auxCarrier || split)
            {
                in.set(1, 1);                    // Mod src = In L
                in.set(2, auxCarrier ? 4 : 3);   // Carrier = Aux L+R or In R
            }
            in.activate();
            const size_t n = 44100 * 16 / 10;
            Spec sc;
            sc.frames = n;
            sc.sig = [&](uint64_t i, int ch, int port) {
                const double t = static_cast<double>(i) / 44100.0;
                const auto melody = [&]() {
                    // a pitch-bent phrase: base D3 with a slow wobble and an occasional bend up
                    const double bend = 1.0 + 0.018 * std::sin(6.283185307179586 * 0.9 * t) +
                                         0.030 * std::pow(0.5 + 0.5 * std::sin(6.283185307179586 * 0.31 * t + 1.0), 3.0);
                    const double ph = std::fmod(t * 146.83 * bend, 1.0);
                    return static_cast<float>(0.35 * (2.0 * ph - 1.0));
                };
                if (auxCarrier)
                    return port == 1 ? melody() : talk[static_cast<size_t>(i) % talk.size()];
                if (port != 0)
                    return 0.0f;
                if (split && ch == 1)
                    return melody();
                return talk[static_cast<size_t>(i) % talk.size()];
            };
            const Run r = render(in, sc);
            std::printf("   preset %-12s rms %.3f, peak %.3f\n", key, rmsOf(r, 0, r.l.size()), peakOf(r));
            ml.insert(ml.end(), r.l.begin(), r.l.end());
            mr.insert(mr.end(), r.r.begin(), r.r.end());
            in.deactivate();
        }
        // Chorale section: the Classic 16 patch with a five-voice carrier holding four chords in turn
        // (C - Am - F - G), each gliding into the next, over the same talk modulator.
        {
            Instance in;
            in.preset("classic-16");
            in.activate();
            const size_t n = 44100 * 4;
            Spec sc;
            sc.frames = n;
            sc.sig = [&](uint64_t i, int, int port) {
                return port == 0 ? talk[static_cast<size_t>(i) % talk.size()] : 0.0f;
            };
            const int chords[4][5] = {{48, 52, 55, 60, 64}, {45, 52, 57, 60, 64}, {41, 48, 53, 57, 60}, {43, 47, 50, 55, 59}};
            for (int c = 0; c < 4; ++c)
            {
                const uint64_t at = static_cast<uint64_t>(c) * 44100;
                sc.events.push_back({at, 13, static_cast<double>(chords[c][0])});
                sc.events.push_back({at, 25, static_cast<double>(chords[c][1])});
                sc.events.push_back({at, 26, static_cast<double>(chords[c][2])});
                sc.events.push_back({at, 27, static_cast<double>(chords[c][3])});
                sc.events.push_back({at, 28, static_cast<double>(chords[c][4])});
            }
            const Run r = render(in, sc);
            std::printf("   preset %-12s rms %.3f, peak %.3f\n", "chorale", rmsOf(r, 0, r.l.size()), peakOf(r));
            ml.insert(ml.end(), r.l.begin(), r.l.end());
            mr.insert(mr.end(), r.r.begin(), r.r.end());
            in.deactivate();
        }
        writeNorm("demo-3-presets", ml, mr);
    }
    // Demo 4: a spoken chant through Intergalactic (internal saw and the eleven-channel bank). The chant modulator
    // syllabifies the words with plosive attacks and sibilant tails; the carrier note is held low and steady.
    {
        const size_t chantFrames = 44100 * 9;
        const std::vector<float> chant = makeChant(chantFrames + 44100);
        Instance in;
        in.preset("classic-16");
        in.set(30, 2); // Intergalactic
        in.set(13, 36); // carrier Note = C2 (low, steady)
        in.set(15, 0.86);
        in.set(16, 0.18);
        in.activate();
        Spec sc;
        sc.frames = chantFrames;
        sc.sig = [&](uint64_t n, int, int port) {
            return port == 0 ? chant[static_cast<size_t>(n) % chant.size()] : 0.0f;
        };
        const Run r = render(in, sc);
        std::printf("   demo intergalactic: rms %.3f, peak %.3f\n", rmsOf(r, 0, r.l.size()), peakOf(r));
        check(rmsOf(r, 44100, r.l.size()) > 0.01, "intergalactic demo sounds");
        writeNorm("demo-4-intergalactic", r.l, r.r);
        in.deactivate();
    }
}
} // namespace

int main(int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : nullptr;
    if (! path)
    {
        std::fprintf(stderr, "usage: %s <Zilla.clap> [output-dir]\n", argv[0]);
        return 2;
    }
    if (argc > 2)
        outDir = argv[2];
    void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (! lib)
    {
        std::fprintf(stderr, "dlopen %s: %s\n", path, dlerror());
        return 1;
    }
    gEntry = static_cast<const clap_plugin_entry_t*>(dlsym(lib, "clap_entry"));
    check(gEntry != nullptr, "clap_entry");
    check(gEntry->init(path), "entry init");
    gFactory = static_cast<const clap_plugin_factory_t*>(gEntry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    check(gFactory != nullptr, "plugin factory");
    check(gFactory->get_plugin_count(gFactory) == 1, "one plug-in");
    const clap_plugin_descriptor_t* d = gFactory->get_plugin_descriptor(gFactory, 0);
    check(std::strcmp(d->id, "com.hdslave.zilla") == 0, "match the Zilla CLAP ID");
    check(std::strcmp(d->name, "Zilla") == 0, "display name");
    check(std::strcmp(d->version, ZILLA_VERSION) == 0, "the descriptor has the project's version");
    std::printf("plug-in: %s (%s) %s\n", d->name, d->id, d->version);

    testMeta();
    testBlocks();
    testRouting();
    testVoicePitch();
    testDaft();
    testPedal();
    testPadChord();
    testPitchBend();
    testFutureMode();
    testEnvelopeAndHold();
    testVoices();
    testSleep();
    testTracks();
    testControlState();
    testScreen();
    testPanelSaves();
    testFormants();
    testLevels();

    gEntry->deinit();
    dlclose(lib);
    std::printf("ALL OK\n");
    return 0;
}
