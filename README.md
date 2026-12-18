# hdslave Syllable 0.1.0

A vintage-style vocoder effect for the Pioneer DJ TORAIZ SP-16, built to
[sp16plugins](https://github.com/hdslave/sp16plugins) SPEC 0.2. The CLAP id is `com.hdslave.syllable` and the file
is `Syllable.clap`. Both are permanent once a project has saved them. Syllable is a working name.

![Syllable's page on the 780 x 285 SP-16 screen with the band meters playing](docs/screen.png)

## What it does

A 16-channel analysis/synthesis vocoder built around the channel layout of the 1979 Moog 16-channel vocoder
(Model 327A / MBVO, designed by Harald Bode): a wide low band from 50 to 159 Hz, then **fifteen bands of four
semitones (a major third) from 159 Hz to 5080 Hz**, each split by a **4-pole** (two cascaded 2-pole) band-pass
filter whose combined −3 dB points sit on the Moog crossover frequencies. The synthesis bank alternates band
polarity and runs a little wider than the analysis bank so the sixteen bands recombine smoothly, and 45 Hz
high-passes on the modulator and wet output keep sub-bass rumble out of the low band and off the output. On top of
that sit Moog's DIRECT high channel above 5080 Hz ("sibilance" 5080–15000 Hz), the **Hiss / Buzz** selector and
**Balance** between them, Moog-fast diode-style envelope followers (6 ms attack, 20 ms release by default, up
to 1 s for long tails), and 1970s analog trimmer tolerance.
The **modulator** (usually a voice) opens the bands; the **carrier** (usually a synth) is filtered into the same
bands and shaped by them. Both are routable:

- **Modulator**: the main input's left, right or mono sum, or the optional aux input's left, right or mono sum.
- **Carrier**: the built-in monophonic voice (one oscillator, a four-pole Moog-style ladder low-pass with a touch
  of input-stage saturation and analog pitch drift, and two brightness shelves of its own), or any of the same
  six input choices.

That covers the three ways a vocoder is used on the SP-16:

| Use | Where Syllable goes | Settings |
| --- | --- | --- |
| Mic pre on the external input is the modulator; the built-in voice is the carrier | An effect on a **THRU** track whose SOURCE is LINE IN L (or LINE IN L/R) | Mod src = `In L` (or `In L+R`), Carrier = `Voice` |
| Mic pre is the modulator; **another track** is the carrier | An effect in a **SEND FX** slot. Pan the THRU track holding the mic hard left, pan the carrier track hard right, send both to that send (DriftOS pans a track before its send tap) | `Send Split` preset: Mod src = `In L`, Carrier = `In R` |
| Mic on one channel of a stereo external source, carrier on the other | A THRU track with SOURCE = LINE IN L/R; or the same split on a mixer/synth wired into both line inputs | Mod src = `In L`, Carrier = `In R` (or the swap) |

- On hosts that route a **second audio input** to a plug-in (the aux port, SPEC 3.3), `Aux L`, `Aux R` and
  `Aux L+R` pick the other track or bus there. DriftOS feeds silence to input ports other than the main one, so on
  DriftOS use the SEND FX split above; the aux choices stay silent until a host routes them.
- The built-in voice is monophonic: one oscillator (saw, square or triangle) through a four-pole ladder low-pass.
  DriftOS does not send notes to effects, so its pitch is the `Note` control; turn it with the encoder or a
  sequencer step lock. Its default note is a low A1 (55 Hz), whose harmonics land in every one of the sixteen
  Moog channels.

## Signal path

```
  Modulator (In / Aux) ──► 45 Hz high-pass ──► 16 analysis 4-pole band-pass filters ──► envelope followers ──┐
        │                                                                    (Attack, Release, Hold)           │
        │                                                                     + 2 ms + 1 ms ripple trim        │
        └──► high-pass x2 ──► low-pass 15 kHz ──► Sibilance ──► DIRECT high channel                            │
                                                                                                              ▼
  Carrier (Voice 2x oversampled / In / Aux) ──► 16 synthesis 4-pole band-pass filters ──► × envelopes ──► sum ──► + direct highs
                                                                                                              │
        ──► Hiss/Buzz mode + Balance ──► 45 Hz high-pass ──► Drive (soft saturation) ──► Tone (tilt EQ) ──► Gain ──► Mix ──► Out
```

Every stage runs frame by frame on a fixed 16-frame control tick, so the output does not depend on how the host
splits blocks.

- **Analysis / synthesis bank**: each of the 16 channels on each side is a 4-pole band-pass (two cascaded
  topology-preserving state-variable band-pass stages), with the stage Q solved so the combined −3 dB points land
  on the channel edges: stage Q 0.526 for the wide 50–159 Hz band and 2.780 for each 1/3-octave band at the
  default Sharp (50 %). Each stage's band-pass output is scaled by 1/Q, so peak gain is 1 for every band and a tone
  at a band centre keeps its level as Sharp changes. The synthesis bands are 0.8 × that Q (a little wider), and
  neighbouring synthesis bands alternate polarity: at a shared crossover two 4-pole band-passes are 180° apart,
  so flipping every other band puts them in phase and removes the comb notch a same-polarity sum would leave at
  every band edge. `Shift` moves the synthesis bands against the analysis bands (formant shift); `Spread`
  stretches their spacing about 159 Hz.
- **Followers**: full-wave rectification into an asymmetric attack/release follower (default 6 ms / 20 ms — the
  Moog's ultra-fast analyzer response; release reaches 1 s for long tails), then
  two fixed smoothing poles (2 ms, then 1 ms) that remove the rectifier's pitch-rate ripple so the band gain moves
  smoothly without slowing the few-millisecond analyzer response much. `Hold` freezes them exactly (a 1970s
  vocoder's hold switch).
- **DIRECT high channel**: what Moog called the Hiss side of the vocoder: the modulator above 5.08 kHz (a true
  4th-order Butterworth high-pass — two 2-pole sections with Q 0.5412 and 1.3066, −3 dB on the split — then a
  15 kHz one-pole roof, matching Moog's 5080–15000 Hz channel) is added straight to the output at the `Sibilance`
  level, so "s" and "t" consonants are natural and no noise generator is needed. `Sib freq` sets the split.
- **Hiss/Buzz mode and Balance**: the Moog front-panel controls. `Buzz` sends only the 16 vocoded bands, `Hiss`
  only the DIRECT highs (a whisper-like effect), and `Hiss+Buzz` (default) both; in that mode `Balance` tilts the
  mix from Buzz (left) to Hiss (right): Buzz gain 1 − 0.65·b, Hiss gain 1 + b for b −1 .. +1.
- **Carrier voice (2× oversampled)**: one PolyBLEP oscillator (saw / square / triangle) into a four-pole
  zero-delay-feedback ladder low-pass (`k = 3.2 × Resonance` feedback, input gain trimmed for the ladder's bass
  loss, never self-oscillates) with a mild, division-free soft saturation at the ladder input (a degree-11 odd
  polynomial for the rational tanh curve, max error 0.003, unity small-signal gain), and two tiny fixed
  pitch-drift LFOs (0.37 Hz and 5.3 Hz, about ±3 and ±1 cents). After the ladder it
  passes its own brightness shelves, which raise its spectrum by about `(f / 159 Hz)^0.65` (fitted as two
  first-order shelves, within about ±1 dB from 178 Hz to 4.5 kHz), so a low saw note fills all sixteen bands with
  the same warm, even balance a flat carrier has. The oscillator, ladder saturation and shelves all run at
  **twice the host rate** (88.2 kHz at 44.1 kHz), followed by a 16-tap Blackman-windowed-sinc decimator (cutoff
  0.42 fs) back to the host rate, which keeps the boosted saw's aliasing and saturation products out of the audio
  band. Defaults: A1 (MIDI 33, 55 Hz), ladder cutoff 5.95 kHz, 18 % resonance.
- **Sub-bass clean-up**: a 45 Hz 2-pole Butterworth high-pass on the modulator stops mic-pre rumble pumping the
  50–159 Hz low band, and the same high-pass on the wet output keeps the result above Moog's 50 Hz bottom. A
  45 Hz sine through the default bank lands 12 dB below an 80 Hz sine (coherent test).

## Controls

Twenty-four parameters on four encoder pages. All parameters are automatable; choices are stepped.

### Page 1 — Vocoder

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 1 | Mod src | In L+R, In L, In R, Aux L+R, Aux L, Aux R | In L+R | Where the modulator comes from |
| 2 | Carrier | Voice, In L+R, In L, In R, Aux L+R, Aux L, Aux R | Voice | Where the carrier comes from |
| 3 | Shift | −12 .. +12 st | 0 | Moves the synthesis bands against the analysis bands: formant shift (positive: smaller, brighter voice; negative: deeper) |
| 4 | Spread | 0 .. 100 % | 50 % | Stretches the Moog spacing about 159 Hz (×0.8 .. ×1.2): 50 % is the exact Moog layout (50–159 Hz low band, 159–5080 Hz in fifteen four-semitone bands); 0 % ends near 2.5 kHz, 100 % near 10 kHz |
| 5 | Sharp | 0 .. 100 % | 50 % | Channel selectivity: band Q ×0.5 .. ×2 about the Moog widths (50 %: 1/3-octave bands, stage Q 2.78; band 0 Q 0.53) |
| 6 | Mix | 0 .. 100 % | 100 % | Dry/wet, linear; the host's own slot MIX still applies |

### Page 2 — Response

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 7 | Attack | 1 .. 50 ms | 6.0 ms | Envelope follower attack (how fast a band opens) |
| 8 | Release | 5 ms .. 1 s | 20 ms | Envelope follower release (20 ms: the Moog's fast analyzer response; longer settings give singing tails) |
| 9 | Hold | Off, On | Off | Freezes the band envelopes: the last syllable sustains |
| 10 | Sibilance | 0 .. 100 % | 25 % | Level of the DIRECT high channel (the Hiss level) |
| 11 | Sib freq | 2 .. 12 kHz | 5.08 kHz | High-pass split of the DIRECT channel (5.08 kHz = Moog's crossover) |
| 23 | Hiss/Buzz | Buzz, Hiss+Buzz, Hiss | Hiss+Buzz | Which voice sides reach the output: bands only, bands plus direct highs, or direct highs only |

### Page 3 — Voice

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 12 | Wave | Saw, Square, Triangle | Saw | Built-in carrier oscillator waveform |
| 13 | Note | C1 .. C7 (MIDI 24 .. 96) | A1 (MIDI 33, 55 Hz) | Voice pitch |
| 14 | Fine | −50 .. +50 ct | 0 | Voice detune in cents |
| 15 | Cutoff | 80 Hz .. 12 kHz | 5.95 kHz | Ladder low-pass cutoff (the resonant peak's frequency) |
| 16 | Resonance | 0 .. 100 % | 18 % | Ladder feedback (never self-oscillates) |
| 17 | Glide | 0 .. 500 ms | 25 ms | Time for a Note/Fine change to slide to the new pitch |

### Page 4 — Output

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 18 | Level | −24 .. +12 dB | −9 dB | Built-in voice level into the vocoder |
| 19 | Drive | 0 .. 100 % | 0 % | Soft saturation on the wet signal (unity small-signal gain; up to 4× pre-gain into the curve). Off by default: cleaner and smoother |
| 20 | Tone | −6 .. +6 dB (tilt) | 0 dB | Output tilt around 700 Hz: negative darker, positive brighter |
| 21 | Gain | −24 .. +12 dB | 0 dB | Wet output gain (before Mix) |
| 22 | Tolerance | 0 .. 100 % | 12 % | Analog component tolerance: fixed per-band pitch scatter up to ±1.8 st and level scatter up to ±1.5 dB |
| 24 | Balance | −100 % Buzz .. +100 % Hiss | 0 (Balanced) | In Hiss+Buzz mode, tilts between the vocoded bands (left) and the DIRECT highs (right); read as `NN% Buzz`, `Balanced` or `NN% Hiss` |

## The page

The 780 × 285 canvas has four panels:

- **FORMANT** (touch pad): left-to-right is Shift (−12 .. +12 st), bottom-to-top is Sharp. Drag with one finger;
  the edit is reported to the host as parameter gestures.
- **RESPONSE** (touch pad): left-to-right is Attack, bottom-to-top is Release.
- **BANDS**: sixteen live meters of the band envelopes (the analysis bands after their followers).
- **Status**: modulator and carrier source, Mix, Hold and Tolerance; the big knob's two functions.

The big selector knob turns Shift by ±1 semitone and its press toggles Hold (the classic vocoder freeze switch). The
page uses `org.sixteen.screen/2` with dirty rectangles, and also implements `/1` for older hosts. Animations and
redraws only happen while the page is open; a sleeping plug-in does not cost anything.

## Presets

Eight bundled factory presets (load keys are permanent):

| Key | Name | Character |
| --- | --- | --- |
| `classic-16` | Classic 16 | The default Moog-voiced patch: Moog channel edges, A1 saw voice, 6 ms / 20 ms followers, 25 % DIRECT highs, Balanced, +3 dB wet gain |
| `shortwave-77` | Shortwave 77 | Narrower bank (Spread 20 %), sharper bands, square voice at D2, more Drive and Tolerance, darker Tone, Buzz-leaning Balance |
| `deep-oracle` | Deep Oracle | Shift −4.5 st, G1 sub carrier note, slow 477 ms release, Buzz-leaning Balance |
| `whisper-line` | Whisper Line | 85 % sibilance at 4.5 kHz, triangle voice at D2, long release, Hiss-leaning Balance |
| `tape-choir` | Tape Choir | Shift +2.5 st, A1 triangle voice, wide Spread (68 %), slow release, high Tolerance |
| `arcade-robot` | Arcade Robot | Square voice at C2, sharp bands, short envelopes, Drive and Hiss-leaning Balance |
| `track-carrier` | Track Carrier | Modulator from `In L`, carrier from `Aux L+R` (for hosts with a routed aux input) |
| `send-split` | Send Split | Modulator from `In L`, carrier from `In R` (the SEND FX / dual-mono routing) |

## Sound design: what is vintage here

- **The Moog 16-channel vocoder (Model 327A / MBVO, 1979) channel layout**: Moog's analyzer/synthesizer channels
  are separated at 159, 200, 252, 317, 400, 504, 635, 800, 1008, 1270, 1600, 2016, 2540/2504, 3200, 4032 and
  5080 Hz, with the spectrum starting at 50 Hz; from D#3 to D#8 the separators are an equal-tempered major third
  (four semitones, ×2^(1/3)) apart. That makes a very wide bass channel (50–159 Hz, 1.67 octaves) plus fifteen
  1/3-octave bands. This is the default bank (`Spread` 50 %); the published lists differ between 2504 and 2540 Hz
  for the one off-grid separator, and the clean 2540 Hz value is used here.
- **4-pole channels with a phase-aligned synthesis sum**: each band-pass is two cascaded 2-pole TPT state-variable
  stages with the stage Q solved so the combined −3 dB points sit on the Moog crossover edges. The classic
  Moog-modelled *classic vocoder* patches (Cycling '74's Max/MSP tutorial "Building a Vocoder" and its cmtext,
  "a classic Moog based vocoder") double the band-pass filters per channel exactly this way "to get narrower bands
  with better separation"; here the envelopes are taken from the second stage and the carrier is shaped by the
  same two-stage cascade. The gentler skirts cut cross-band crosstalk, but two same-polarity 4-pole band-passes
  are 180° apart at their shared crossover and cancel there; the synthesis bank therefore alternates the polarity
  of neighbouring bands and widens them slightly (synthesis Q 0.8 × analysis Q), which brings them in phase and
  gives a smooth recombined sum. A coherent sweep (the same sine on modulator and carrier at all 16 band centres
  and 15 internal edges) now spans −3.3 .. +1.6 dB across the 15 mid and high bands (4.9 dB; the full 31-point
  sweep including the deliberately trimmed low band is −12.7 .. +1.6 dB); before the polarity fix the same sweep
  spanned 15.2 dB.
- **Moog filter geometry and Constant-Q trim**: each stage output is scaled by 1/Q (unit peak gain), and a fixed
  per-octave band trim `kBankTilt = −0.05` above 159 Hz with `kBand0Trim = 0.2` on the wide low band keeps the
  speech-plus-voice balance warm but even with a little more presence in the top bands (measurements below). No
  per-note regulation is needed; a single low saw at A1 (55 Hz) has harmonics in every channel.
- **DIRECT highs 5080–15000 Hz**: the modulator above 5.08 kHz is added straight to the output through a true
  4th-order Butterworth high-pass (Q 0.5412 and 1.3066, −3 dB on the split) and a 15 kHz one-pole roof (Moog's
  published DIRECT channel range), balanced with the bands by `Balance`, giving natural consonants without a
  noise generator.
- **Hiss / Buzz selector and Balance**: Moog's mode switch and balance control, with `Buzz` (bands only), `Hiss`
  (direct highs only) and `Hiss+Buzz` with the Balance tilt.
- **Fast, smooth envelope followers**: asymmetric one-pole attack/release (6 ms / 20 ms by default, matching the
  Moog's "ultra fast response time" for fast vocal and percussive transients; the Release control reaches 1 s
  for singing tails) followed by a fixed 2 ms ripple pole and a second fixed 1 ms pole (the extra pole costs one
  vector multiply-add per band and cuts the low bands' rectifier ripple roughly in half). The band gain glides
  instead of chattering; the synthetic talk signal tracks its envelope at correlation 0.95 with the fast default.
- **Warm, anti-aliased carrier**: a Moog-style 24 dB/oct ladder low-pass (four TPT one-poles in their
  one-multiply integrator form, solved zero-delay with feedback) with mild input-pair saturation and subtle
  analog drift, defaulting to a low, harmonic-rich A1 note. Because a plain saw through the Moog channeliser is naturally dark at the top, the built-in voice carries
  its own brightness shelves (about `(f / 159 Hz)^0.65`, two first-order sections); external carriers are left
  with the neutral bank voicing, so a neutral carrier (such as white noise) still lands where its own spectrum
  says. The oscillator, ladder and shelves run oversampled 2× and pass a 16-tap windowed-sinc decimator, so the
  boosted highs and the ladder's saturation stay clean: a high saw note (C6) measured against the 3rd harmonic
  shows its worst 1×-fold alias (2992.5 Hz, from the 45th harmonic) at −59.1 dB, with the alias measurement
  Hann-windowed so strong-tone leakage cannot mask it.
- **Analog tolerance**: `Tolerance` adds fixed, identical-every-time pitch and gain scatter to each band, like the
  trimmer and capacitor tolerances of an analog bank; it thickens the sound without changing on every note.
- **Clean by default**: `Drive` (the same division-free soft saturation, unity small-signal gain) defaults to 0,
  and the earlier noise-generator sibilance (which added a constant hiss) is gone.

## Efficiency

The SP-16's i.MX 6Quad runs four Cortex-A9 cores at 996 MHz: 32 KiB L1 caches with 32-byte lines, no fused
multiply-add (VFPv4 is not legal). A 64-frame callback at 44.1 kHz is 1.45 ms.

- **The 16-band, 4-pole banks run four bands per NEON vector, four vectors per sample.** Each band group runs its
  analysis pass over the segment first (keeping coefficients, both stages' states and the two follower values in
  registers) and then its synthesis pass, which keeps its own coefficients and states in registers the same way;
  a tiny 16 × 16 gain scratch carries envelopes between the passes. The synthesis pass uses the separate,
  slightly wider synthesis Q and 1/Q scaling.
- **The control rate is 16 frames, and coefficients are cached.** `tanf`/`exp2f` calls and the edge and Q
  maths run only while a shaping control (Shift, Spread, Sharp, Tolerance, Attack, Release, Sib freq, Cutoff,
  Resonance, Tone, pitch) is actually moving. In steady state `controlTick` is a handful of comparisons.
- **No libm calls and no divides on the hot path.** The ladder and Drive saturate through a division-free
  polynomial, the ladder runs four one-multiply TPT integrators, the 2× voice's 16-tap decimator shifts its
  history and takes its dot product in NEON, the 16 synthesis band contributions are reduced once per frame
  rather than once per band group, the NEON path no longer pre-clears the wet scratch it overwrites, and the
  two analog-drift LFOs advance once per 16-frame control tick instead of every sample (their step is far finer
  than the 0.37 Hz / 5.3 Hz LFOs need). The plug-in target builds with `-funroll-loops` alongside `-O3`. Per-sample work is multiplies and adds plus the DIRECT high and 45 Hz
  high-pass filters; the only square roots are 16 display-level conversions once per process call.
- **Sleep**: when the input is silent and the envelopes are down the plug-in clears its filters and returns
  `CLAP_PROCESS_SLEEP`; the built-in oscillator phase is frozen with the rest, so a wake is bit-identical to a host
  that kept calling process (checked against the conformance kit's sleep modes).
- **Measured**: with the default `Classic 16` patch and the conformance kit's test signal, after warm-up, a 64-frame
  `process` call costs **59,600.6 guest instructions average, 59,616 max** (GCC 11.4, `qemu-arm -cpu cortex-a9`,
  AArch32 NEON path; 61,041.3 in the previous revision, 61,272.5 in revision 5, 64,432.8 in revision 4, 47,291.5
  with the 4-pole bank before the 2× voice and high-passes, 34,221 with the earlier 2-pole banks). The cost is per call regardless of block size. No allocation, locking or file access happens in
  `process`. Reproduce: build `build-unit` with the toolchain file, read the addresses of `bench_begin` / `bench_end`
  with `arm-linux-gnueabi-nm build-unit/syllable-bench`, and run
  `qemu-arm -cpu cortex-a9 -L /opt/sp16/sysroot -plugin <qemu-callback-count.so>,begin=<addr>,end=<addr> ./build-unit/syllable-bench ./build-unit/Syllable.clap 64`
  (`tests/bench.cpp` is the marker harness).
- This is an emulator instruction count, not a measurement on a physical SP-16. On the unit, real-time headroom
  also depends on caches, the bus and the other threads; that timing has not been measured.

## Build and test

Desktop (macOS or Linux), then the conformance kit's checker from a build of sp16plugins:

```sh
cmake -S . -B build && cmake --build build
ctest --test-dir build --output-on-failure
sp16plugins-check -j 3 build/Syllable.clap
```

The unit binary uses the `sp16-toolchain:gcc11-egl` image (GCC 11.4 cross compiler for `arm-linux-gnueabi`, softfp,
Cortex-A9, NEON, glibc 2.13):

```sh
docker run --rm -v "$PWD":/work -w /work --user "$(id -u):$(id -g)" \
  sp16-toolchain:gcc11-egl cmake -S . -B build-unit -DCMAKE_TOOLCHAIN_FILE=cmake/sp16plugins-unit.cmake
docker run --rm -v "$PWD":/work -w /work --user "$(id -u):$(id -g)" \
  sp16-toolchain:gcc11-egl cmake --build build-unit
sp16plugins-check --elf-only build-unit/Syllable.clap
```

For the full conformance run of the unit build under `qemu-arm -cpu cortex-a9`, cross-build `sp16plugins-check` with
the same toolchain file and run it with `--unit` (as the sp16plugins guide describes).

### What was run, and the results

On this Mac (2026-12-17, revision 7), with `sp16plugins` at `7e9603d` and `sp16plugins-check 0.2.0`:

- Desktop build (Apple clang, arm64): `sp16plugins-check -j 3 build/Syllable.clap` —
  **25 passed, 0 failed, 0 warnings, 1 skipped** (the skipped group is `notes`, which applies to instruments;
  a vocoder effect has no note port). Block sizes 1, 37, random and 1..64 against 64 are **bit-identical**. The
  kit's sleep modes (SLEEP, CONTINUE_IF_NOT_QUIET, TAIL, CONTINUE) wake with **bit-identical** output. Both screen
  versions pass, state round-trips bit-identically (291 bytes, 24 parameters), and all eight presets load.
- Unit build (GCC 11.4, arm-linux-gnueabi, softfp): `--elf-only` — **9 passed, 0 failed, 0 warnings**: 32-bit ARM
  ELF, EABI 5, softfp, ARMv7-A/VFPv3/NEON attributes, glibc symbol versions ≤ 2.13 (newest needed: `GLIBC_2.4`),
  only `clap_entry` exported, only `libc`, `libm` and `ld-linux.so.3` needed.
- Unit build under `qemu-arm -cpu cortex-a9`: `sp16plugins-check --unit` — **34 passed, 0 failed, 0 warnings,
  1 skipped**, including the binary checks above and the same bit-identical block and sleep results.
- `syllable-plugin-test` (this repo's test host) passes on the desktop and, cross-built, under `qemu-arm` (ALL OK,
  36 s): metadata and parameter text (including `NN% Buzz` / `Balanced` / `NN% Hiss`), state and presets,
  block-size invariance, all six modulator and seven carrier routings differing pairwise, aux input driving the
  vocoder, note tracking (C3 vs D#3 on 130.8/155.6 Hz: 0.0000/0.0000 and 0.0000/0.0000), Attack (half-rise 12.5 ms
  fast vs 39.9 ms slow), Release tails (1.0–1.2 s: short 0.0000, long 0.1198), Hold sustaining (0.1727), sleep/wake,
  screen dirty rectangles and both screen versions, formant tracking with 600/1800 Hz tones (600 Hz modulator:
  600 Hz 2.08e-5 vs 1800 Hz 6.81e-9; 1800 Hz modulator: 1800 Hz 1.32e-5 vs 600 Hz 1.58e-8), coherent bank sweep
  (same sine on modulator and carrier across all 16 band centres and 15 internal edges: bands 1..15 span
  −3.3 .. +1.6 dB, range 4.9 dB; all 31 points −12.7 .. +1.6 dB, range 14.3 dB with the trimmed 50–159 Hz low
  band), sub-bass high-pass (45 Hz vs 80 Hz: 4.92e-4 vs 7.62e-3, −11.9 dB), saw aliasing (C6 note through
  band 13, Hann-windowed: 3rd harmonic 4.06e-3, 2992.5 Hz alias 4.86e-9, −59.2 dB), Sibilance opening the
  8–9.5 kHz DIRECT path (off 1.53e-10, full 1.48e-6), Balance tilting high/low power from 2.85e-4 (Buzz) to
  8.96e+1 (Hiss), Hiss/Buzz modes (200 Hz modulator: Buzz 0.170, Hiss+Buzz 0.170, Hiss 0.000; 8 kHz modulator:
  0.009 / 0.194 / 0.194), envelope-tracking correlation 0.95 on the synthetic talk signal, and the band balances
  below.
- Levels with the kit's test signal at default settings: RMS 0.173, peak 0.634. Synthetic talk through
  the default patch (voice carrier, A1 saw): RMS 0.043, peak 0.437; the `Classic 16` preset adds +3 dB wet
  gain (RMS 0.062, peak 0.592). Per-band balances (Welch PSD, dB relative to the
  16-band mean, bands: 50–159 Hz, then fifteen four-semitone bands from 159 to 5080 Hz):
  - talk + default voice: `+5.7 -2.6 +5.8 +1.8 +3.2 +2.7 +0.5 -0.4 -6.5 -9.8 -12.9 -16.8 -20.2 -23.4 -25.2 -28.0`
  - talk + white-noise carrier: `-2.9 -4.6 +3.4 +1.8 +3.5 +5.4 +4.3 +3.0 -3.2 -6.1 -9.8 -11.1 -13.3 -15.1 -15.8 -15.5`
  - white noise modulator + white-noise carrier: `-22.3 -18.6 -17.1 -16.1 -13.8 -11.5 -10.0 -7.9 -6.8 -4.5 -1.7 -0.6 +2.0 +3.3 +6.2 +7.4` (the shot-noise tilt of a constant-Q bank; the voice shelves supply the same tilt for the built-in saw)
  - the narrow talk-signal spectrum itself (no vocoder): `+9.3 -18.1 +4.5 -9.1 +1.5 +1.5 -0.6 -2.1 -10.7 -11.5 -17.9 -19.0 -23.0 -24.5 -26.8 -27.9`
  The default voice tracks the talk spectrum within a few dB across the mid bands and rolls off gently to
  −30 dB at the top band; band 1 (159–200 Hz) sits near the mean because the A1 saw's third harmonic (165 Hz)
  lands there.

### What was not run

- **No physical SP-16 and no DriftOS session**: the plug-in has not been loaded on the unit or in DriftOS, its panel
  has not been drawn by a host, and no audio has been listened to by ear. The demo files in `docs/demo/` (AAC
  copies of WAVs written by `syllable-plugin-test` into `build/`: a synthetic talk-like modulator with a pitch
  contour and light aspiration through `Classic 16` with a small low voice melody (G1 B1 F#1 G1 A1), the same
  modulator through the `Send Split` routing with a saw melody as carrier, and 1.6 s of each preset) are for
  listening on the Mac; they use a synthetic modulator, not a recorded voice. The WAVs from the test are
  peak-normalised to 0.85 before conversion so each take is easy to audition; the RMS figures printed by the test
  are before that normalisation.
- No hardware timing: the instruction count is an emulated Cortex-A9 figure.
- DriftOS's host feeds silence to the aux input port, so the `Aux` routing choices are only exercised by this
  repo's test host (which routes them), not by DriftOS.

## Where the numbers come from

- Documented by the standard or copied from the sp16plugins template: CLAP plumbing, `params-v1:`-compatible
  state layout (version byte, count, id/value pairs), block rules, encoder pages, preset discovery and
  preset-load, the screen extension versions, the 10 ms parameter glide, the 5 × 7 pixel font and the canvas
  helpers, and the TPT state-variable filter equations with the resonance map `k = 2 − 1.9·resonance` (also used
  in hdslave Kerf).
- Published Moog 16-channel vocoder facts used as the design reference (not code): Model 327A / MBVO, designed by
  Harald Bode; the channel separator frequencies 159, 200, 252, 317, 400, 504, 635, 800, 1008, 1270, 1600, 2016,
  2540 (published as 2504 or 2540), 3200, 4032, 5080 Hz with a 50 Hz bottom; equal-tempered major-third spacing
  from D#3 to D#8 (equal to the frequency ratio of those published separators, about ×1.26); overall range
  50–15000 Hz; DIRECT high channel 5080–15000 Hz; the Hiss / Buzz switch and balance; analyzer response times of
  a few milliseconds ("6 ms"). Published descriptions disagree on whether the panel labels are channel centres or
  crossover edges; treating them as contiguous band edges fits both the listed separators and the 16-channel
  count and is the reading used here.
- Published Moog-modelled vocoder practice (not code): the Cycling '74 classic-vocoder patch / cmtext doubles the
  band-pass filters per channel (two cascaded 2-pole sections) for narrower bands and better separation, and gives
  its resynthesis filters a shared Q "for the resynthesis 4-pole filter channels".
- Chosen here: the edge-based channeliser and the stage-Q formula `Q = 0.6436·sqrt(R)/(R − 1)` (stage Q 0.526
  and 2.780 at Spread 50 %, Sharp 50 %); Spread mapping 0.8 + 0.4·Spread; the 50..159 Hz low band and the 2540 Hz
  off-grid separator; unit-peak 1/Q scaling of each band-pass stage; synthesis Q 0.8 × analysis Q with alternating
  synthesis-band polarity (the polarity fix and width factor are chosen here, not from the Moog); `kBankTilt =
  −0.05` and `kBand0Trim = 0.2`; attack 1 .. 50 ms, release 5 ms .. 1 s (default 20 ms = value 0.26, chosen to
  match the Moog's fast analyzer response), the 2 ms + 1 ms post-follower smoothing poles; the 4th-order Butterworth DIRECT high-pass (Q 0.5412 /
  1.3066) with its 15 kHz roof; Balance gains 1 − 0.65·b and 1 + b; ladder feedback 3.2 ×
  Resonance, input gain 1 + 0.75 k, cutoff mapping 80 × 150^v, the ladder input's division-free degree-11
  polynomial soft saturation for the rational-`tanh` curve (max error 0.003, sat at ±1.25, unity small-signal gain
  at z = 0.8·x); the two drift LFOs (0.37 Hz at ±0.18 %, 5.3 Hz at ±0.05 %, advanced once per 16-frame
  control tick); the two
  brightness shelves (260 Hz / 1.23 kHz and 2.37 kHz / 7.62 kHz, fitted to `(f/159)^0.65`); the 2× oversampled
  voice with a 16-tap Blackman-windowed-sinc decimator (cutoff 0.42 fs); the 45 Hz 2-pole Butterworth high-passes
  on the modulator and the wet output; the A1 default note; voice level −9 dB; the overall wet constant
  `kMakeup` 20; all preset values and the choice names. These are voicings tuned against the synthetic talk signal
  and the conformance kit's test signal, not measured values from a particular instrument.

## Licence

MIT. `release-docs/LICENSES.txt` carries the notices for this code, the CLAP 1.2 headers, the `sixteen/screen`
headers (technopop and the freesp16 contributors) and the sp16plugins template's font and canvas helpers. The
carrier voice follows the oscillator and filter approach of hdslave Kerf (MIT, same author), now a four-pole
ladder low-pass with brightness shelves.
