# hdslave Syllable 0.1.0

A vintage-style vocoder effect for the Pioneer DJ TORAIZ SP-16, built to
[sp16plugins](https://github.com/hdslave/sp16plugins) SPEC 0.2. The CLAP id is `com.hdslave.syllable` and the file
is `Syllable.clap`. Both are permanent once a project has saved them. Syllable is a working name.

![Syllable's page on the 780 x 285 SP-16 screen with the band meters playing](docs/screen.png)

## What it does

A 16-band analysis/synthesis vocoder. The **modulator** (usually a voice) opens the bands; the **carrier** (usually
a synth) is filtered into the same bands and shaped by them. Both are routable:

- **Modulator**: the main input's left, right or mono sum, or the optional aux input's left, right or mono sum.
- **Carrier**: the built-in Kerf-style monophonic voice (one oscillator and a resonant low-pass), or any of the same
  six input choices.

That covers the three ways a vocoder is used on the SP-16:

| Use | Where Syllable goes | Settings |
| --- | --- | --- |
| Mic pre on the external input is the modulator; the built-in voice is the carrier | An effect on a **THRU** track whose SOURCE is LINE IN L (or LINE IN L/R) | Mod src = `In L` (or `In L+R`), Carrier = `Voice` |
| Mic pre is the modulator; **another track** is the carrier | An effect in a **SEND FX** slot. Pan the THRU track holding the mic hard left, pan the carrier track hard right, send both to that send (DriftOS pans a track before its send tap) | `Send Split` preset: Mod src = `In L`, Carrier = `In R` |
| Mic on one channel of a stereo external source, carrier on the other | A THRU track with SOURCE = LINE IN L/R; or the same split on a mixer/synth wired into both line inputs | Mod src = `In L`, Carrier = `In R` (or the swap) |

- On hosts that route a **second audio input** to a plug-in (the aux port, SPEC 3.3), `Aux L`, `Aux R` and `Aux L+R`
  pick the other track or bus there. DriftOS feeds silence to input ports other than the main one, so on DriftOS use
  the SEND FX split above; the aux choices stay silent until a host routes them.
- The built-in voice is monophonic: one oscillator (saw, square or triangle) through a low-pass filter, with a
  note, fine tune and glide. DriftOS does not send notes to effects, so its pitch is the `Note` control; turn it
  with the encoder or a sequencer step lock.

## Signal path

```
  Modulator (In / Aux) ──► 16 analysis band-pass filters ──► diode-style envelope followers ─┐
        │                                                        (Attack, Release, Hold)    │
        └──► high-pass ──► follower ──► filtered noise ──► Sibilance                       │
                                                                                           ▼
  Carrier (Voice / In / Aux) ──► 16 synthesis band-pass filters ──► × envelopes ──► sum ──► + sibilance
                                                                                           │
        ──► Drive (soft saturation) ──► Tone (tilt EQ) ──► Gain ──► Mix with the dry input ──► Out
```

Every stage runs frame by frame on a fixed 16-frame control tick, so the output does not depend on how the host
splits blocks. The whole bank is band-limited at both ends and level-trimmed (`-0.33` power-of-two slope across the
bank), so white noise in gives a flat response and speech keeps its formants; the carrier and Tone control set the
final colour.

## Controls

Twenty-two parameters on four encoder pages. All parameters are automatable; choices are stepped.

### Page 1 — Vocoder

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 1 | Mod src | In L+R, In L, In R, Aux L+R, Aux L, Aux R | In L+R | Where the modulator comes from |
| 2 | Carrier | Voice, In L+R, In L, In R, Aux L+R, Aux L, Aux R | Voice | Where the carrier comes from |
| 3 | Shift | −12 .. +12 st | 0 | Moves the synthesis bands against the analysis bands: formant shift (positive: smaller, brighter voice; negative: deeper) |
| 4 | Spread | 0 .. 100 % | 71 % | Total bank span: 3.0 .. 6.5 octaves from 140 Hz (71 % ≈ 5.5 octaves, 140 Hz .. 6.3 kHz) |
| 5 | Sharp | 0 .. 100 % | 50 % | Band resonance: Q 2.5 .. 13.2 (50 % ≈ Q 5.7) |
| 6 | Mix | 0 .. 100 % | 100 % | Dry/wet, linear; the host's own slot MIX still applies |

### Page 2 — Response

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 7 | Attack | 0.5 .. 30 ms | 2.6 ms | Envelope follower attack (how fast a band opens) |
| 8 | Release | 5 .. 400 ms | 45 ms | Envelope follower release (how long a band rings after the modulator stops) |
| 9 | Hold | Off, On | Off | Freezes the band and sibilance envelopes: the last syllable sustains |
| 10 | Sibilance | 0 .. 100 % | 30 % | Level of the unvoiced noise path (the "s" and "t" sounds) |
| 11 | Sib freq | 2 .. 12 kHz | 5.86 kHz | High-pass corner of the sibilance detector and noise filter |

### Page 3 — Voice

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 12 | Wave | Saw, Square, Triangle | Saw | Built-in carrier oscillator waveform |
| 13 | Note | C1 .. C7 (MIDI 24 .. 96) | C3 (130.8 Hz) | Voice pitch |
| 14 | Fine | −50 .. +50 ct | 0 | Voice detune in cents |
| 15 | Cutoff | 80 Hz .. 12 kHz | 2.66 kHz | Voice low-pass cutoff |
| 16 | Resonance | 0 .. 100 % | 15 % | Voice low-pass resonance (never self-oscillates) |
| 17 | Glide | 0 .. 500 ms | 25 ms | Time for a Note/Fine change to slide to the new pitch |

### Page 4 — Output

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 18 | Level | −24 .. +12 dB | −6 dB | Built-in voice level into the vocoder |
| 19 | Drive | 0 .. 100 % | 15 % | Soft saturation on the wet signal (unity small-signal gain; up to 4× pre-gain into the curve) |
| 20 | Tone | −6 .. +6 dB (tilt) | 0 dB | Output tilt around 700 Hz: negative darker, positive brighter |
| 21 | Gain | −24 .. +12 dB | 0 dB | Wet output gain (before Mix) |
| 22 | Tolerance | 0 .. 100 % | 25 % | Analog component tolerance: fixed per-band pitch scatter up to ±1.8 st and level scatter up to ±1.5 dB |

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
| `classic-16` | Classic 16 | The default: 16 bands, saw voice at C3, 30 % sibilance |
| `shortwave-77` | Shortwave 77 | Narrower, more resonant bank, square voice, more Drive and Tolerance, darker Tone |
| `deep-oracle` | Deep Oracle | Shift −4.5 st, voice at C2, slow release |
| `whisper-line` | Whisper Line | 85 % sibilance, high sibilance corner, triangle voice, longer release |
| `tape-choir` | Tape Choir | Shift +2.5 st, voice at G3 with wide Spread and high Tolerance |
| `arcade-robot` | Arcade Robot | Square voice, resonant bank, short envelopes, high Drive |
| `track-carrier` | Track Carrier | Modulator from `In L`, carrier from `Aux L+R` (for hosts with a routed aux input) |
| `send-split` | Send Split | Modulator from `In L`, carrier from `In R` (the SEND FX / dual-mono routing) |

## Sound design: what is vintage here

- **Analog-style filter bank**: 16 second-order state-variable band-pass filters for analysis and 16 for synthesis,
  with continuously variable band Q (2.5 .. 13.2) and an overall span (3 .. 6.5 octaves). The TPT form stays stable
  at any cutoff and retunes without clicks; synthesis bands can be shifted against analysis bands (formant shift),
  the spectral trick that makes a vocoder say "tiny" or "giant".
- **Diode-style envelope followers**: full-wave rectification into an asymmetric one-pole follower (0.5 .. 30 ms
  attack, 5 .. 400 ms release), linear like an RC detector, with a `Hold` freeze exactly where a 1970s vocoder had
  its hold switch.
- **Sibilance / unvoiced path**: a separate high-passed detection channel with its own fast follower opens filtered
  noise, so consonants survive even though the bands above 4 kHz are thin.
- **Component tolerance**: `Tolerance` adds fixed, identical-every-time pitch and gain scatter to each band, like
  the trimmer and capacitor tolerances of an analog bank; it thickens the sound without changing on every note.
- **Warmth**: `Drive` is a rational `tanh` saturation with unity small-signal gain (input × up to 4 into the curve,
  divided back), and `Tone` is a gentle one-pole tilt (±6 dB, 700 Hz) for dulling or brightening the result.
- **Kerf carrier voice**: the built-in carrier borrows the oscillator approach of hdslave Kerf (MIT): PolyBLEP saw
  and square, triangle, one SVF low-pass with Kerf's resonance map `k = 2 − 1.9·resonance`, 10 ms control ramps and
  a pitch glide. It is intentionally one oscillator and one filter, nothing more.

## Efficiency

The SP-16's i.MX 6Quad runs four Cortex-A9 cores at 996 MHz: 32 KiB L1 caches with 32-byte lines, no fused
multiply-add (VFPv4 is not legal). A 64-frame callback at 44.1 kHz is 1.45 ms.

- **The 16-band bank runs four bands per NEON vector, four vectors per sample.** Within each 16-sample control
  segment the analysis coefficients, states and envelope followers stay in registers; a tiny 16 × 16 gain scratch
  carries envelopes from the analysis pass to the synthesis pass (which keeps its own coefficients and states in
  registers the same way).
- **The control rate is 16 frames, and coefficients are cached.** `tanf`/`exp2f` run only while a shaping control
  (Shift, Spread, Sharp, Tolerance, Attack, Release, Sib freq, Cutoff, Resonance, Tone, pitch) is actually moving.
  In steady state `controlTick` is a handful of comparisons.
- **No libm calls on the hot path.** Per-sample work is multiplies, adds, a rational saturation and the sibilance
  follower; the only square roots are 16 display-level conversions once per process call.
- **Sleep**: when the input is silent and the envelopes are down the plug-in clears its filters and returns
  `CLAP_PROCESS_SLEEP`; the built-in oscillator phase is frozen with the rest, so a wake is bit-identical to a host
  that kept calling process (checked against the conformance kit's sleep modes).
- **Measured**: with the default `Classic 16` patch and the conformance kit's test signal, after warm-up, a 64-frame
  `process` call costs **33,528 guest instructions average, 33,535 max** (GCC 11.4, `qemu-arm -cpu cortex-a9`,
  AArch32 NEON path). The cost is per call regardless of block size. No filtering occurs without input, and no
  allocation, locking or file access happens in `process`.
- This is an emulator instruction count, not a measurement on a physical SP-16. On the unit, real-time headroom
  also depends on caches, the bus and the other threads; that timing has not been measured. To reproduce the
  count: build `build-unit` with the toolchain file, read the addresses of `bench_begin` / `bench_end` with
  `arm-linux-gnueabi-nm build-unit/syllable-bench`, and run
  `qemu-arm -cpu cortex-a9 -L /opt/sp16/sysroot -plugin <qemu-callback-count.so>,begin=<addr>,end=<addr> ./build-unit/syllable-bench ./build-unit/Syllable.clap 64`
  (`tests/bench.cpp` is the marker harness; the QEMU plugin is the one used for the owner's other SP-16
  plug-ins).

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

On this Mac (2026-12-16), with `sp16plugins` at `7e9603d` and `sp16plugins-check 0.2.0`:

- Desktop build (Apple clang, arm64): `sp16plugins-check -j 3 build/Syllable.clap` —
  **25 passed, 0 failed, 0 warnings, 1 skipped** (the skipped group is `notes`, which applies to instruments;
  a vocoder effect has no note port). Block sizes 1, 37, random and 1..64 against 64 are **bit-identical**. The
  kit's sleep modes (SLEEP, CONTINUE_IF_NOT_QUIET, TAIL, CONTINUE) wake with **bit-identical** output. Both screen
  versions pass, state round-trips bit-identically, and all eight presets load.
- Unit build (GCC 11.4, arm-linux-gnueabi, softfp): `--elf-only` — **9 passed, 0 failed, 0 warnings**: 32-bit ARM
  ELF, EABI 5, softfp, ARMv7-A/VFPv3/NEON attributes, glibc symbol versions ≤ 2.13 (newest needed: `GLIBC_2.4`),
  only `clap_entry` exported, only `libc`, `libm` and `ld-linux.so.3` needed.
- Unit build under `qemu-arm -cpu cortex-a9`: `sp16plugins-check --unit` — **34 passed, 0 failed, 0 warnings,
  1 skipped**, including the binary checks above and the same bit-identical block and sleep results.
- `syllable-plugin-test` (this repo's test host) passes on the desktop and, cross-built, under `qemu-arm`: metadata
  and parameter text, state and presets, block-size invariance (1, 37, random, cycling), all six modulator and seven
  carrier routings differing pairwise, aux input driving the vocoder, pitch tracking at C3/C4, Attack/Release/Glide
  behaviour, Hold sustaining with no input, sleep/wake, screen dirty rectangles and both screen versions, formant
  tracking with two modulator tones, sibilance switching, envelope-tracking correlation 0.90 on a synthetic talk
  signal, and the level measurements below.
- Levels with the kit's test signal at default settings: RMS 0.203, peak 0.433 (−13.9 dBFS RMS). Synthetic talk
  through the default patch: RMS 0.075, peak 0.450.

### What was not run

- **No physical SP-16 and no DriftOS session**: the plug-in has not been loaded on the unit or in DriftOS, its panel
  has not been drawn by a host, and no audio has been listened to by ear. The demo files in `docs/demo/` (AAC
  copies of WAVs written by `syllable-plugin-test` into `build/`: a synthetic talk-like modulator through
  `Classic 16`, the same modulator through the `Send Split` routing with a saw melody as carrier, and 1.6 s of each
  preset) are for listening on the Mac; they use a synthetic modulator, not a recorded voice.
- No hardware timing: the instruction count is an emulated Cortex-A9 figure.
- DriftOS's host feeds silence to the aux input port, so the `Aux` routing choices are only exercised by this
  repo's test host (which routes them), not by DriftOS.

## Where the numbers come from

- Documented by the standard or copied from the sp16plugins template: CLAP plumbing, `params-v1:`-compatible
  state layout (version byte, count, id/value pairs), block rules, encoder pages, preset discovery and
  preset-load, the screen extension versions, the 10 ms parameter glide, the 5 × 7 pixel font and the canvas
  helpers, and the TPT state-variable filter equations with the resonance map `k = 2 − 1.9·resonance` (also used
  in hdslave Kerf).
- Chosen here: 16 bands; 140 Hz lowest band; 3.0 .. 6.5 octave span; Q curve 2.5 × 2^(2.4·Sharp); the −0.33
  band-trim slope; 16-frame control rate; envelope follower attack/release curves; sibilance high-pass and noise
  follower times; tolerance scatter tables (±1.8 st, ±1.5 dB); Drive's 1 + 3·Drive pre-gain and 27/9 rational tanh;
  700 Hz tone split and ±6 dB tilt; voice gain trims 0.72/0.42/0.78; default `Level` −6 dB; balance constant 0.45;
  sibilance gain 2.0; all presets and the choice names. These are voicings, not measured values from a particular
  instrument.

## Licence

MIT. `release-docs/LICENSES.txt` carries the notices for this code, the CLAP 1.2 headers, the `sixteen/screen`
headers (technopop and the freesp16 contributors) and the sp16plugins template's font and canvas helpers. The
carrier voice follows the oscillator and filter design of hdslave Kerf (MIT, same author).
