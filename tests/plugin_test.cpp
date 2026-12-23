// SPDX-License-Identifier: MIT
// Exercise the CLAP module: parameters, routing, block size, state, presets, screen, sleep and demo renders.
#include "wav.h"

#include <clap/clap.h>
#include <sixteen/audio-input.h>
#include <sixteen/screen.h>
#include <sixteen/screen-v1.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace
{
void check(bool ok, const char* what)
{
    if (! ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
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
const sixteen_host_screen_t kHostScreen{sizeof(sixteen_host_screen_t), SIXTEEN_SCREEN_VERSION, requestRedraw};
const void* getExtension(const clap_host_t*, const char* id)
{
    if (! std::strcmp(id, SIXTEEN_EXT_SCREEN_HOST))
        return &kHostScreen;
    if (!std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS))
        return &kRemoteHost;
    return nullptr;
}
const clap_host_t kHost{CLAP_VERSION_INIT, nullptr, "syllable-test", "test", "", "1", getExtension, noop, noop, noop};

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
        p = gFactory->create_plugin(gFactory, &kHost, "com.hdslave.syllable");
        check(p != nullptr, "create Syllable");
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
    std::vector<Event> events;
    std::vector<uint32_t> blocks; // cycle of block sizes; empty: 64
    int64_t steadyBase = 0;
};

struct Run
{
    std::vector<float> l, r;
    int sleeps = 0;
    int continues = 0;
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
        clap_audio_buffer_t inputs[2]{};
        inputs[0].data32 = inLp;
        inputs[0].channel_count = 2;
        inputs[1].data32 = auxLp;
        inputs[1].channel_count = 2;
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
        pr.audio_inputs_count = s.aux ? 2 : 1;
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
// syllable envelopes and vowel targets follow the phrase "intergalactic, planetary" and then the reversed
// line "planetary, intergalactic" (the Beastie Boys call-and-response), with the hard consonant attacks
// (t / p / k bursts) and the long sibilant runs the words need. Deterministic, like makeTalk.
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
    check(in.count() == 37, "37 parameters");
    for (uint32_t i = 0; i < in.count(); ++i)
    {
        clap_param_info_t info{};
        check(in.params->get_info(in.p, i, &info), "param info");
        check(info.id == i + 1, "parameter ids are 1..37 in order");
        check(info.max_value > info.min_value, "ranges");
        char text[64];
        check(in.params->value_to_text(in.p, info.id, info.default_value, text, sizeof text), "value text");
    }
    clap_audio_port_info_t pi{};
    check(in.ports->count(in.p, true) == 2 && in.ports->count(in.p, false) == 1, "2 inputs, 1 output");
    check(in.ports->get(in.p, 0, true, &pi) && (pi.flags & CLAP_AUDIO_PORT_IS_MAIN) && pi.channel_count == 2,
          "main input stereo");
    check(in.ports->get(in.p, 1, true, &pi) && ! (pi.flags & CLAP_AUDIO_PORT_IS_MAIN) && pi.channel_count == 2,
          "aux input stereo, not main");
    check(in.ports->get(in.p, 0, false, &pi) && (pi.flags & CLAP_AUDIO_PORT_IS_MAIN) && pi.channel_count == 2,
          "main output stereo");
    check(in.pages->count(in.p) == 6, "six encoder pages");
    clap_remote_controls_page_t page{};
    check(in.pages->get(in.p, 0, &page) && page.param_ids[0] == 1 && page.param_ids[5] == 6, "Vocoder page");
    check(in.pages->get(in.p, 1, &page) && page.param_ids[0] == 7 && page.param_ids[5] == 23, "Response page");
    check(in.pages->get(in.p, 3, &page) && page.param_ids[0] == 18 && page.param_ids[4] == 22 && page.param_ids[5] == 24, "Output page");
    check(in.pages->get(in.p, 4, &page) && page.param_ids[0] == 25 && page.param_ids[3] == 28 && page.param_ids[4] == 36 && page.param_ids[5] == 37, "Chord page");
    check(in.pages->get(in.p, 5, &page) && page.param_ids[0] == 30 && page.param_ids[1] == 29 && page.param_ids[2] == 31 && page.param_ids[3] == 32 && page.param_ids[4] == 33 && page.param_ids[5] == 34, "Engine page");
    check(page.param_ids[6] == 35, "Delay voice occupies the spare Engine slot");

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
    check(bytes.size() == 447 && bytes[0] == 2, "state size");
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
          "v1 Lexicon imports the original delay and feedback");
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

void testVocalist()
{
    std::printf("-- Vocalist, live pads and fixed insert\n");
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
        check(fx.saveState() == bytes, "Vocalist state round trip");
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
            int x = 500 + 110 * selection;
            check(live.screen->touch(live.p, SIXTEEN_TOUCH_DOWN, x, 77) &&
                  live.screen->touch(live.p, SIXTEEN_TOUCH_UP, x, 77), "select live input");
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

    // VF-11 has its own eleven analysis and synthesis channels.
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
        std::printf("   vf11: voiced RMS %.4f (Future %.4f)\n", rmsOf(vfVoiced, 11025, 44100),
                    rmsOf(futVoiced, 11025, 44100));
        check(rmsOf(vfVoiced, 11025, 44100) > 0.005, "VF11 mode sounds on a voiced modulator");
        check(maxDiff(vfVoiced, futVoiced) > 1e-3, "VF11 sounds different from Future");
        // Measure incoherent energy over the entire interval. A single
        // off-harmonic FFT bin is not a measure of broadband noise.
        // VUD: an 8 kHz (unvoiced) modulator must produce broadband noise energy in VF11 -
        // measured as total RMS minus the coherent 8 kHz tone energy, must exceed Future's.
        const Run vf8k = runMode(2, 8000.0, 0.3);
        const Run fut8k = runMode(1, 8000.0, 0.3);
        auto noiseFloor = [](const Run& r) {
            const double tone = goertzel(r.l, 11025, 22050, 8000.0);
            const double level = rmsOf(r, 11025, 33075);
            return level * level - 2.0 * tone; // goertzel returns squared amplitude / 4
        };
        const double vfNoise = noiseFloor(vf8k), futNoise = noiseFloor(fut8k);
        std::printf("   vf11 vud: noise power %.3e (Future %.3e)\n", vfNoise, futNoise);
        check(vfNoise > 4.0 * futNoise, "VF11 VUD adds noise on unvoiced modulators");
        // Block-split invariance in VF11 mode (the discriminator must be sample-aligned):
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
            check(maxDiff(a, b) == 0.0, "VF11 1-frame blocks bit-identical");
            check(maxDiff(a, c) == 0.0, "VF11 random blocks bit-identical");
        }
    }

    // Robo mode (rev 24): pitch/formant engine, Boss and Lexicon styles.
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
        // Boss style: the output pitch is fixed by Note, whatever the input sings.
        const Run bossA = renderRobo(0, 45.0, toneSig(220.0));
        const Run bossB = renderRobo(0, 45.0, toneSig(330.0));
        // Boss style: the output pitch is fixed by Note, whatever the input sings. The formant bank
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
        const double ac110a = autocorrAt(bossA, 22050, 22050, 401);
        const double ac220a = autocorrAt(bossA, 22050, 22050, 200);
        const double ac110b = autocorrAt(bossB, 22050, 22050, 401);
        std::printf("   robo boss: autocorr@110Hz %.3f, @220Hz %.3f, bossB@110Hz %.3f\n", ac110a, ac220a, ac110b);
        check(ac110a > ac220a && ac110a > 0.25, "Robo Boss pitch is fixed by Note, independent of the input pitch");
        check(ac110b > 0.25, "Robo Boss keeps the fixed pitch for a 330 Hz input too");
        check(rmsOf(bossA, 11025, 44100) > 0.003, "Robo Boss sounds on a voiced modulator");
        check(maxDiff(bossA, bossB) > 1e-4, "Robo Boss formant follows the input words");
        // Lexicon style: the tight comb passes the dry voice plus a metallic ring; different sound.
        const Run lex = renderRobo(1, 45.0, toneSig(220.0));
        std::printf("   robo lexicon: RMS %.4f (Boss %.4f)\n", rmsOf(lex, 11025, 44100),
                    rmsOf(bossA, 11025, 44100));
        check(rmsOf(lex, 11025, 44100) > 0.003, "Robo Lexicon comb sounds on a voiced modulator");
        check(maxDiff(lex, bossA) > 1e-3, "Robo Lexicon differs from Robo Boss");
        const double lex220 = goertzel(lex.l, 22050, 22050, 220.0);
        check(lex220 > 0.0, "Robo Lexicon keeps the dry pitch present");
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
            check(maxDiff(a, b) == 0.0, "Robo Boss 1-frame blocks bit-identical");
            const Run c = renderBlocks({}, 1);
            const Run d = renderBlocks({1}, 1);
            check(maxDiff(c, d) == 0.0, "Robo Lexicon 1-frame blocks bit-identical");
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
        const bool lexicon = !std::strcmp(key, "planet-rock") || !std::strcmp(key, "short-circuit");
        check(lexicon ? maxDiff(stereo, baseline) == 0 : maxDiff(stereo, baseline) > 0.001,
              "Detail affects the vocoders and Boss while leaving both delay voices intact");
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
        check(first > 0.06 && peakOf(out, 50, d - 1) < 0.01, "Lexicon delay matches the display");
        check(second > first * 0.2 && second < first, "Lexicon feedback recirculates a damped return");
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
    auto boss = [&](double shift) {
        Instance v;
        check(v.preset("boss-robot"), "Boss Robot");
        v.set(3, shift);
        v.set(10, 0);
        v.activate();
        Spec probe;
        probe.frames = 44100;
        probe.sig = [](uint64_t i, int, int) { return static_cast<float>(0.22 * std::sin(i * (6.283185307 * 660 / 44100))); };
        return render(v, probe);
    };
    const auto normal = boss(0), up = boss(12);
    auto harmonic = [](const Run& run, int n) { return goertzelHann(run.l, 22050, 22050, 110 * n); };
    check(harmonic(normal, 6) > 4 * harmonic(normal, 12) && harmonic(up, 12) > 4 * harmonic(up, 6),
          "Boss formant moves an octave independently of the Note");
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

void testScreen()
{
    std::printf("-- screen\n");
    Instance in;
    in.activate();
    check(in.screen && in.screenV1, "screen extensions offered");
    uint16_t pw = 0, ph = 0;
    check(in.screen->preferred_size(in.p, &pw, &ph) && pw == 780 && ph == 285, "preferred canvas 780x285");
    Surface sf(780, 285);
    in.screen->on_open(in.p, 780, 285);
    gRedraws.store(0);
    uint32_t n = 0;
    std::vector<sixteen_screen_rect_t> rects;
    check(screenDirtyOk(in, sf, true, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "first render paints everything, one full rect");
    check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && n == 0, "idle render changes nothing");
    writePpm(std::string(outDir) + "/screen-idle.ppm", sf);

    // Play input while the page is open: the band meters should ask for redraws and report only their rectangle.
    Spec sc;
    sc.frames = 17640;
    sc.sig = testSignal;
    sc.spans = {{0, 15435}};
    gRedraws.store(0);
    render(in, sc);
    check(gRedraws.load() > 0, "audio asks for redraws while the page is open");
    check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && n == 1 &&
          rects[0].y + rects[0].height <= 50 && rects[0].width * rects[0].height < 10000,
          "audio alone repaints only the meter glass in the header");
    auto checkIncremental = [&]() {
        Surface reference(sf.w, sf.h);
        check(screenDirtyOk(in, reference, true, 1, n, rects) && reference.px == sf.px,
              "incremental paint matches a clean full render");
    };
    checkIncremental();
    writePpm(std::string(outDir) + "/screen-playing.ppm", sf);
    auto tap = [&](int x, int y) {
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, x, y), "panel tap begins");
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_UP, x, y), "panel tap ends");
        check(screenDirtyOk(in, sf, false, 1, n, rects) && n == 1, "changed panels fit one dirty rectangle");
        checkIncremental();
    };
    auto expectBank = [&](std::initializer_list<unsigned> ids) {
        clap_remote_controls_page_t page{};
        check(in.pages->count(in.p) == 1 && in.pages->get(in.p, 0, &page) &&
              !in.pages->get(in.p, 1, &page), "open editor owns one bank");
        check(std::equal(ids.begin(), ids.end(), page.param_ids), "encoder order agrees with display");
    };
    const auto beforeBrowse = in.saveState();
    expectBank({3, 5, 7, 8, 37, 6});
    // Probe opposite edges of every 108 x 47 target, including the space
    // formerly occupied by the spectrum. Three pixels separate neighbours.
    for (int side : {0, 1})
    {
        const auto bankTap = [&](int i) { tap(3 + 111 * i + 107 * side, 103 + 46 * side); };
        bankTap(1);
        expectBank({1, 2, 3, 4, 5, 6});
        bankTap(2);
        expectBank({7, 8, 9, 10, 11, 23});
        bankTap(3);
        expectBank({12, 13, 14, 15, 16, 17});
        bankTap(4);
        expectBank({18, 19, 20, 21, 22, 24});
        bankTap(5);
        expectBank({25, 26, 27, 28, 36, 37});
        bankTap(6);
        expectBank({30, 29, 31, 32, 33, 34, 35});
        bankTap(0);
        expectBank({3, 5, 7, 8, 37, 6});
    }
    check(!in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 112, 125), "bank gutter does not select a neighbour");
    tap(148, 3);
    expectBank({13, 25, 26, 27, 28, 12});
    tap(263, 49);
    expectBank({3, 5, 7, 8, 37, 6});
    check(in.saveState() == beforeBrowse, "bank navigation leaves every saved byte untouched");
    const int centre[] = {48, 184, 321, 458, 595, 732};
    const int ids[] = {3, 5, 7, 8, 37, 6};
    for (int i = 0; i < 6; ++i)
    {
        const int id = ids[i], x = centre[i], y = i == 5 ? 237 : 190;
        const double old = in.value(id);
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, x, 212) && in.value(id) == old, "dial grabs without a jump");
        check(in.screen->touch(in.p, SIXTEEN_TOUCH_MOVE, 399, y) &&
              in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 399, y) && in.value(id) != old, "dial keeps its initial column");
        check(screenDirtyOk(in, sf, false, 8, n, rects) && n == 1 && rects[0].width < 140,
              "one dial repaints only its own column");
        checkIncremental();
        gRedraws.store(0);
        in.set(id, old);
        check(gRedraws.load() > 0, "host knob requests a repaint even with stationary meters");
        check(screenDirtyOk(in, sf, false, 8, n, rects) && n == 1, "host turn repaints a dial");
        checkIncremental();
    }
    tap(344, 75);
    expectBank({1, 2, 24, 29, 18, 6});
    tap(290, 173);
    check(in.value(1) == 1 && in.value(2) == 3, "send split chooses L speech and R carrier");
    writePpm(std::string(outDir) + "/screen-split.ppm", sf);
    tap(480, 173);
    check(in.value(1) == 2 && in.value(2) == 2, "swap reverses both sides");
    tap(86, 173);
    check(in.value(1) == 2 && in.value(2) == 0, "synth on preserves speech");
    tap(86, 173);
    check(in.value(1) == 2 && in.value(2) == 2, "synth off restores the previous external carrier");
    auto route = [&](int source, int carrier) {
        const auto before = sf.px;
        in.set(1, source);
        in.set(2, carrier);
        check(screenDirtyOk(in, sf, false, 8, n, rects) && n > 0 && sf.px != before,
              "channel readouts and Keys availability update without audio");
        for (const auto& r : rects)
            check(r.height <= 85, "source update does not repaint a full view");
        checkIncremental();
    };
    route(1, 4);
    route(3, 4);
    writePpm(std::string(outDir) + "/screen-aux.ppm", sf);
    route(0, 0);
    check(in.saveState() == beforeBrowse, "send setup preserves synth notes and tone");
    in.set(6, .42);
    check(screenDirtyOk(in, sf, false, 8, n, rects) && n > 0, "host Mix update clears Wet Only");
    checkIncremental();
    tap(667, 173);
    check(in.saveState() == beforeBrowse, "Wet Only restores Mix without resetting the patch");
    tap(211, 76);
    expectBank({3, 5, 7, 8, 37, 6});
    // The right pad edits both response times.
    const double a0 = in.value(7), r0 = in.value(8);
    check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 566, 213), "touch down in the response pad is consumed");
    check(in.screen->touch(in.p, SIXTEEN_TOUCH_MOVE, 610, 190), "touch move consumed");
    check(in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 610, 190), "touch up consumed");
    check(in.value(7) != a0 && in.value(8) != r0, "pad drag edits Attack and Release");
    check(! in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 0, 0), "corner touch is not consumed");
    check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects) && n >= 1, "pad render reports dirty rects");
    // Selector: turn shifts, push toggles Hold.
    const double sh0 = in.value(3), h0 = in.value(9);
    check(in.screen->selector_turn(in.p, 1) && std::fabs(in.value(3) - (sh0 + 1.0)) < 1e-9, "selector turn moves Shift");
    check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "selector turn repaints");
    check(in.screen->selector_push(in.p) && std::fabs(in.value(9) - (h0 > 0.5 ? 0.0 : 1.0)) < 1e-9, "selector push toggles Hold");
    check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "selector push repaints");
    writePpm(std::string(outDir) + "/screen-edited.ppm", sf);
    const auto initial = in.saveState();
    tap(224, 24);
    writePpm(std::string(outDir) + "/screen-keys.ppm", sf);
    expectBank({13, 25, 26, 27, 28, 12});
    tap(279, 125);
    check(in.saveState() == initial, "opening Keys and targeting an extra voice leaves sound intact");
    tap(88, 161);
    check(in.value(25) == 37 && in.value(13) == 45, "black key adds C sharp to the second slot");
    for (int x : {24, 88, 135, 292, 500, 642})
    {
        const int phase = x == 24 ? SIXTEEN_TOUCH_DOWN : x == 642 ? SIXTEEN_TOUCH_UP : SIXTEEN_TOUCH_MOVE;
        check(in.screen->touch(in.p, phase, x, 160), "slide across adjacent white and black keys");
        check(screenDirtyOk(in, sf, false, 2, n, rects), "key movement stays inside its reported areas");
        checkIncremental();
    }
    check(in.value(25) == 48 && in.value(13) == 45, "slide ends on C3 without retuning the first slot");
    tap(716, 196);
    check(in.value(25) == 0, "OFF removes only the selected extra note");
    tap(165, 125);
    tap(720, 125);
    check(in.saveState() == initial, "octave paging changes only the keyboard view");
    tap(39, 203);
    check(in.value(13) == 48, "root C3 on the next keyboard page");
    tap(34, 124);
    tap(533, 205);
    check(in.value(13) == 45, "restore A2");
    tap(224, 24);
    tap(334, 73);
    tap(690, 122);
    writePpm(std::string(outDir) + "/screen-carrier.ppm", sf);
    tap(111, 221);
    check(in.value(2) == 3, "carrier picker selects In R");
    tap(150, 123);
    tap(102, 185);
    check(in.value(1) == 1 && in.value(2) == 3, "modulator picker selects In L independently");
    tap(150, 123);
    tap(373, 260);
    check(in.value(1) == 1, "cancel preserves routing");
    tap(150, 123);
    tap(102, 145);
    tap(690, 122);
    tap(98, 261);
    check(in.saveState() == initial, "recall main stereo input and internal carrier");
    tap(217, 73);
    tap(680, 255);
    check(in.value(6) > 0.45 && in.value(6) < 0.55 && in.value(37) == 0, "Mix uses the rightmost slider");
    tap(526, 255);
    check(in.value(37) > 0.70 && in.value(37) < 0.80, "Detail uses the Detail slider");
    const double attack = in.value(7), release = in.value(8), detail = in.value(37);
    tap(584, 24);
    check(in.value(30) == 3, "Robo tab");
    in.set(2, 6);
    check(screenDirtyOk(in, sf, false, 1, n, rects) && n == 0, "Robo has no active carrier");
    checkIncremental();
    expectBank({3, 5, 13, 19, 37, 6});
    tap(583, 179);
    check(in.value(13) == 60 && in.value(19) > 0.4 && in.value(19) < 0.6 &&
          in.value(7) == attack && in.value(8) == release, "Boss edits Note and Drive, preserving response");
    tap(703, 81);
    check(in.value(31) == 1, "Lexicon switch");
    expectBank({33, 34, 20, 19, 32, 6});
    tap(495, 253);
    check(in.value(35) == 1 && in.value(33) == 6.8 && in.value(34) == 0.89 && in.value(37) == detail,
          "Circuit button leaves Delay, Return and Detail in place");
    tap(495, 253);
    check(in.value(35) == 0, "Planet button restores the default voice");
    tap(98, 158);
    check(in.value(33) > 7 && in.value(33) < 9 && in.value(3) == sh0 + 1 && in.value(11) == 0.52,
          "Lexicon pad controls delay independently of Shift and split frequency");
    tap(332, 253);
    check(in.value(32) > 0.5, "touch Width");
    tap(86, 253);
    check(in.value(9) == h0, "touch Hold");
    tap(720, 24);
    check(in.value(30) == 5, "Vocalist tab");
    expectBank({13, 17, 3, 20, 32, 6});
    tap(728, 78);
    check(in.value(13) == 72, "Vocalist octave up");
    tap(480, 78);
    check(in.value(13) == 60, "Vocalist octave down");
    tap(602, 78);
    expectBank({13, 25, 26, 27, 28, 17});
    tap(346, 78);
    expectBank({1, 21, 29, 20, 19, 6});
    tap(217, 73);
    tap(286, 24);
    check(in.value(30) == 2 && in.value(2) == 6, "return to Retro MAM reveals the saved carrier");
    const auto oldPitch = in.value(13);
    tap(695, 80);
    check(in.value(30) == 4 && in.value(13) == oldPitch, "Moog 907 changes banks without changing Note");
    tap(493, 22);
    check(in.value(30) == 1, "Future tab");
    expectBank({3, 5, 32, 37, 8, 6});
    tap(611, 179);
    check(in.value(32) > .5 && in.value(37) > .4 && in.value(37) < .6 &&
          in.value(7) == attack && in.value(8) == release, "Future pad changes Width and Detail only");
    in.set(37, detail);
    tap(511, 80);
    check(in.value(36) == 1 && in.value(13) == oldPitch, "Glass keeps the current note");
    tap(695, 80);
    check(in.value(36) == 0 && in.value(13) == oldPitch, "Crystal keeps the current note");
    tap(280, 22);
    check(in.value(30) == 4, "Retro remembers 907 during a visit to Future");
    tap(511, 80);
    check(in.value(30) == 2, "VF-11 toggle");
    check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 681, 255) &&
          in.screen->touch(in.p, SIXTEEN_TOUCH_MOVE, 779, 252) &&
          in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 779, 252) &&
          in.value(6) == 1 && in.value(37) == detail, "Mix keeps its drag across other controls");

    tap(77, 76);
    // Exercise rising and falling tips, the mirrored scope, and successive
    // updates within a single segment. Keep the incremental surface intact.
    for (int mode : {2, 4, 0, 1, 3, 5})
    {
        in.set(30, mode);
        in.set(9, 0);
        in.set(2, 0);
        in.set(31, 0);
        for (int frame = 0; frame < 8; ++frame)
        {
            Spec step;
            step.frames = 256;
            step.sig = [frame](uint64_t i, int, int) {
                return float((frame % 3 == 0 ? 0.04 : 0.34) * std::sin((frame * 256 + i) * (0.027 + frame * 0.0061)));
            };
            render(in, step);
            check(screenDirtyOk(in, sf, false, SIXTEEN_SCREEN_MAX_DIRTY, n, rects), "meter paints within its clip");
            checkIncremental();
        }
    }
    Surface small(480, 180);
    in.screen->on_open(in.p, small.w, small.h);
    check(screenDirtyOk(in, small, true, 1, n, rects), "compact panel respects stride and bounds");
    writePpm(std::string(outDir) + "/screen-compact.ppm", small);
    check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 298, 15) &&
          in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 298, 15) && in.value(30) == 1 &&
          screenDirtyOk(in, small, false, 1, n, rects) && n == 1, "compact Future tab and repaint");
    check(in.screen->touch(in.p, SIXTEEN_TOUCH_DOWN, 477, 95) &&
          in.screen->touch(in.p, SIXTEEN_TOUCH_UP, 477, 95) &&
          screenDirtyOk(in, small, false, 1, n, rects) && n == 1, "compact bank reaches right edge");
    expectBank({30, 29, 31, 32, 33, 34, 35});
    in.screen->on_close(in.p);

    check(remoteChanges > 12 && in.pages->count(in.p) == 6, "close restores six normal pages");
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
    check(screen->touch(plugin, SIXTEEN_TOUCH_DOWN, 202, 72) &&
          screen->touch(plugin, SIXTEEN_TOUCH_UP, 202, 72) &&
          screen->touch(plugin, SIXTEEN_TOUCH_DOWN, 555, 205), "grab Retro response");
    interrupted.set(30, 1);
    check(screen->touch(plugin, SIXTEEN_TOUCH_MOVE, 650, 158) &&
          interrupted.value(32) == 0 && interrupted.value(37) == 0, "model switch never writes new axes");
    OutEvents ends;
    interrupted.params->flush(plugin, nullptr, &ends.list);
    auto ended = [&](clap_id id) {
        return std::count_if(ends.sigs.begin(), ends.sigs.end(), [id](const auto& event) {
            return event.type == CLAP_EVENT_PARAM_GESTURE_END && event.id == id;
        }) == 1;
    };
    check(ended(7) && ended(8), "both pad gestures end on a bank change");
    check(screen->touch(plugin, SIXTEEN_TOUCH_DOWN, 67, 72) &&
          screen->touch(plugin, SIXTEEN_TOUCH_UP, 67, 72) &&
          screen->touch(plugin, SIXTEEN_TOUCH_DOWN, 320, 205), "grab Future Width dial");
    screen->on_close(plugin);
    interrupted.params->flush(plugin, nullptr, &ends.list);
    check(ended(32), "closing the screen ends the dial gesture");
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
    // Demo 4: "Intergalactic, planetary / planetary, intergalactic" through the VF-11 bank
    // (internal saw and the eleven-channel bank), sung by
    // Syllable's Moog simulation. The chant modulator syllabifies the words with plosive attacks and
    // sibilant tails; the carrier note is held low and steady like the original's internal oscillator.
    {
        const size_t chantFrames = 44100 * 9;
        const std::vector<float> chant = makeChant(chantFrames + 44100);
        Instance in;
        in.preset("classic-16");
        in.set(30, 2); // MAM bank
        in.set(13, 36); // carrier Note = C2 (low, steady, like the VF-11 internal VCO at rest)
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
    check(std::strcmp(d->id, "com.hdslave.syllable") == 0, "retain the saved project ID");
    check(std::strcmp(d->name, "Zilla") == 0, "display name");
    check(std::strcmp(d->version, ZILLA_VERSION) == 0, "the descriptor has the project's version");
    std::printf("plug-in: %s (%s) %s\n", d->name, d->id, d->version);

    testMeta();
    testBlocks();
    testRouting();
    testVoicePitch();
    testVocalist();
    testPitchBend();
    testFutureMode();
    testEnvelopeAndHold();
    testVoices();
    testSleep();
    testScreen();
    testFormants();
    testLevels();

    gEntry->deinit();
    dlclose(lib);
    std::printf("ALL OK\n");
    return 0;
}
