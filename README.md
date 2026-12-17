# hdslave Syllable 0.1.0

A vintage-style vocoder effect for the Pioneer DJ TORAIZ SP-16, built to
[sp16plugins](https://github.com/hdslave/sp16plugins) SPEC 0.2. The CLAP id is `com.hdslave.syllable` and the file
is `Syllable.clap`. Both are permanent once a project has saved them. Syllable is a working name.

![Syllable's page on the 780 x 285 SP-16 screen with the band meters playing](docs/screen.png)

## What it does

A 16-band analysis/synthesis vocoder voiced after the 1979 Moog 16-channel vocoder (Model 327A): sixteen
exponentially spaced bands from 50 Hz to 5080 Hz, diode-style envelope followers with a fast attack and a long,
singing release, a DIRECT high channel above the bands (its sibilance control), and the Hiss / Buzz voice balance.
The **modulator** (usually a voice) opens the bands; the **carrier** (usually a synth) is filtered into the same
bands and shaped by them. Both are routable:

- **Modulator**: the main input's left, right or mono sum, or the optional aux input's left, right or mono sum.
- **Carrier**: the built-in monophonic voice (one oscillator and a four-pole Moog-style ladder low-pass), or any
  of the same six input choices.

That covers the three ways a vocoder is used on the SP-16:

| Use | Where Syllable goes | Settings |
| --- | --- | --- |
| Mic pre on the external input is the modulator; the built-in voice is the carrier | An effect on a **THRU** track whose SOURCE is LINE IN L (or LINE IN L/R) | Mod src = `In L` (or `In L+R`), Carrier = `Voice` |
| Mic pre is the modulator; **another track** is the carrier | An effect in a **SEND FX** slot. Pan the THRU track holding the mic hard left, pan the carrier track hard right, send both to that send (DriftOS pans a track before its send tap) | `Send Split` preset: Mod src = `In L`, Carrier = `In R` |
| Mic on one channel of a stereo external source, carrier on the other | A THRU track with SOURCE = LINE IN L/R; or the same split on a mixer/synth wired into both line inputs | Mod src = `In L`, Carrier = `In R` (or the swap) |

- On hosts that route a **second audio input** to a plug-in (the aux port, SPEC 3.3), `Aux L`, `Aux R` and
  `Aux L+R` pick the other track or bus there. DriftOS feeds silence to input ports other than the main one, so on
  DriftOS use the SEND FX split above; the aux choices stay silent until a host routes them.
- The built-in voice is monophonic: one oscillator (saw, square or triangle) through a four-pole ladder low-pass,
  with a note, fine tune and glide. DriftOS does not send notes to effects, so its pitch is the `Note` control;
  turn it with the encoder or a sequencer step lock.

## Signal path

```
  Modulator (In / Aux) ──► 16 analysis band-pass filters ──► diode-style envelope followers ─┐
        │                                                        (Attack, Release, Hold)    │
        │                                                         + 2 ms ripple trim        │
        └──► high-pass x2 ──► low-pass 10 kHz ──► Sibilance ──► DIRECT high channel        │
                                                                                           ▼
  Carrier (Voice / In / Aux) ──► 16 synthesis band-pass filters ──► × envelopes ──► sum ──► + direct highs
                                                                                           │
        ──► Hiss/Buzz mode ──► Drive (soft saturation) ──► Tone (tilt EQ) ──► Gain ──► Mix with the dry input ──► Out
```

Every stage runs frame by frame on a fixed 16-frame control tick, so the output does not depend on how the host
splits blocks.

- **Analysis / synthesis bank**: sixteen topology-preserving state-variable band-pass filters per side, Q 1.6 .. 8.2
  (about 3.2 at the default Sharp) so bands overlap smoothly; 50 Hz to 5080 Hz at the default Spread (3.8 .. 7.1
  octaves total). `Shift` moves the synthesis bands against the analysis bands (formant shift).
- **Followers**: full-wave rectification into an asymmetric attack/release follower (default 6 ms / 180 ms), then
  one fixed 2 ms smoothing pole that removes the rectifier's pitch-rate ripple so the band gain moves smoothly.
  `Hold` freezes them exactly (a 1970s vocoder's hold switch).
- **DIRECT high channel**: what Moog called the Hiss side of the vocoder: the modulator above 5.08 kHz (two
  Butterworth high-passes then a 10 kHz roof) is added straight to the output at the `Sibilance` level, so "s" and
  "t" consonants are natural and no noise generator is needed. `Sib freq` sets the split.
- **Hiss/Buzz mode**: the Moog front-panel selector: `Buzz` sends only the 16 vocoded bands, `Hiss+Buzz` (default)
  adds the DIRECT highs, `Hiss` sends only the DIRECT highs (a whisper-like effect).
- **Carrier voice**: one oscillator (PolyBLEP saw/square, triangle) into a four-pole zero-delay-feedback ladder
  low-pass (`k = 3.2 × Resonance` feedback, input gain trimmed for the ladder's bass loss, never self-oscillates).
  The default Note is D2 (73.4 Hz), a low note rich in harmonics that fills the 16 bands evenly; the ladder cutoff
  default is 5.95 kHz (displayed) with 18 % resonance.

## Controls

Twenty-three parameters on four encoder pages. All parameters are automatable; choices are stepped.

### Page 1 — Vocoder

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 1 | Mod src | In L+R, In L, In R, Aux L+R, Aux L, Aux R | In L+R | Where the modulator comes from |
| 2 | Carrier | Voice, In L+R, In L, In R, Aux L+R, Aux L, Aux R | Voice | Where the carrier comes from |
| 3 | Shift | −12 .. +12 st | 0 | Moves the synthesis bands against the analysis bands: formant shift (positive: smaller, brighter voice; negative: deeper) |
| 4 | Spread | 0 .. 100 % | 87 % | Total bank span: 3.8 .. 7.1 octaves above 50 Hz; 87 % is 50 Hz .. 5080 Hz (the Moog bank) |
| 5 | Sharp | 0 .. 100 % | 45 % | Band Q: 1.6 .. 8.2 (45 % ≈ Q 3.2, broad overlapping bands) |
| 6 | Mix | 0 .. 100 % | 100 % | Dry/wet, linear; the host's own slot MIX still applies |

### Page 2 — Response

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 7 | Attack | 1 .. 50 ms | 6.0 ms | Envelope follower attack (how fast a band opens) |
| 8 | Release | 5 ms .. 1 s | 180 ms | Envelope follower release (the long, singing Moog decay) |
| 9 | Hold | Off, On | Off | Freezes the band envelopes: the last syllable sustains |
| 10 | Sibilance | 0 .. 100 % | 25 % | Level of the DIRECT high channel (the Hiss blend) |
| 11 | Sib freq | 2 .. 12 kHz | 5.08 kHz | High-pass split of the DIRECT channel |
| 23 | Hiss/Buzz | Buzz, Hiss+Buzz, Hiss | Hiss+Buzz | Which voice sides reach the output: bands only, bands plus direct highs, or direct highs only |

### Page 3 — Voice

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 12 | Wave | Saw, Square, Triangle | Saw | Built-in carrier oscillator waveform |
| 13 | Note | C1 .. C7 (MIDI 24 .. 96) | D2 (MIDI 38, 73.4 Hz) | Voice pitch |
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
| `classic-16` | Classic 16 | The default Moog-voiced patch: 50 Hz–5080 Hz, D2 saw voice, 6 ms / 180 ms followers, 25 % direct highs |
| `shortwave-77` | Shortwave 77 | Narrower, more resonant bank, square voice at G2, more Drive and Tolerance, darker Tone |
| `deep-oracle` | Deep Oracle | Shift −4.5 st, sub carrier note A1, slow 477 ms release, light Drive |
| `whisper-line` | Whisper Line | 85 % sibilance at 4.5 kHz, triangle voice, long release, low voice level |
| `tape-choir` | Tape Choir | Shift +2.5 st, triangle voice at D3 with wide Spread and high Tolerance |
| `arcade-robot` | Arcade Robot | Square voice at F2, resonant bank, short envelopes, light Drive |
| `track-carrier` | Track Carrier | Modulator from `In L`, carrier from `Aux L+R` (for hosts with a routed aux input) |
| `send-split` | Send Split | Modulator from `In L`, carrier from `In R` (the SEND FX / dual-mono routing) |

## Sound design: what is vintage here

- **The Moog 16-channel vocoder (Model 327A, 1979) geometry**: sixteen bands spaced exponentially from 50 Hz to
  5080 Hz, spaced about 0.44 octave apart. Its published description also names the DIRECT high channel above
  5080 Hz for intelligibility ("sibilance"), the Hiss / Buzz balance and a fast (few-millisecond) analyzer response;
  those are the three shapes of this plug-in's voicing. `Spread` can narrow the bank to 3.8 octaves, `Shift` slides
  the synthesis bank against the analysis bank (formant shift, the trick that makes a vocoder say "tiny" or
  "giant").
- **Broad, overlapping bands**: Q ≈ 3.2 at the default Sharp (instead of a narrow, ringing bank) keeps the
  analysis/synthesis comb gentle and lets a single-oscillator carrier fill the bands smoothly.
- **Smooth envelope followers**: asymmetric one-pole attack/release (6 ms / 180 ms by default) followed by a fixed
  2 ms ripple pole. The rectifier's pitch-rate ripple is trimmed so the band gain glides instead of chattering;
  that, with the long release, is where the lush "singing" sustain comes from.
- **10 kHz DIRECT highs**: the modulator above 5.08 kHz is added straight to the output, band-limited to 10 kHz so
  it reads as sibilant air, not hiss.
- **Warm carrier**: a Moog-style 24 dB/oct ladder low-pass (four TPT one-poles solved zero-delay with feedback),
  not a thin 12 dB filter, defaulting to a low, harmonic-rich D2 note whose harmonics land in every low band.
- **Analog tolerance**: `Tolerance` adds fixed, identical-every-time pitch and gain scatter to each band, like the
  trimmer and capacitor tolerances of an analog bank; it thickens the sound without changing on every note.
- **Clean by default**: `Drive` (rational `tanh`, unity small-signal gain) defaults to 0, and the earlier
  noise-generator sibilance (which added a constant hiss) is gone; both changes remove edge roughness.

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
- **No libm calls on the hot path.** Per-sample work is multiplies, adds, a rational saturation and the DIRECT
  high channel's filters; the only square roots are 16 display-level conversions once per process call.
- **Sleep**: when the input is silent and the envelopes are down the plug-in clears its filters and returns
  `CLAP_PROCESS_SLEEP`; the built-in oscillator phase is frozen with the rest, so a wake is bit-identical to a host
  that kept calling process (checked against the conformance kit's sleep modes).
- **Measured**: with the default `Classic 16` patch and the conformance kit's test signal, after warm-up, a 64-frame
  `process` call costs **34,220.7 guest instructions average, 34,230 max** (GCC 11.4, `qemu-arm -cpu cortex-a9`,
  AArch32 NEON path). The cost is per call regardless of block size. No allocation, locking or file access happens
  in `process`. Reproduce: build `build-unit` with the toolchain file, read the addresses of `bench_begin` /
  `bench_end` with `arm-linux-gnueabi-nm build-unit/syllable-bench`, and run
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

On this Mac (2026-12-17), with `sp16plugins` at `7e9603d` and `sp16plugins-check 0.2.0`:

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
- `syllable-plugin-test` (this repo's test host) passes on the desktop and, cross-built, under `qemu-arm` (17 s):
  metadata and parameter text, state and presets, block-size invariance, all six modulator and seven carrier
  routings differing pairwise, aux input driving the vocoder, note tracking (C3 vs D#3), Attack (half-rise 5.0 ms
  fast vs 47.4 ms slow), Release tails, Hold sustaining, sleep/wake, screen dirty rectangles and both screen
  versions, formant tracking with 600/1800 Hz tones (both open their bands well above the off bands), Sibilance
  opening the 8–9.5 kHz DIRECT path (off 8.1e-12, full 9.8e-7), Hiss/Buzz modes (200 Hz modulator: Buzz 0.178,
  Hiss+Buzz 0.178, Hiss 0.000; 8 kHz modulator: 0.013 / 0.156 / 0.155), envelope-tracking correlation 0.86 on a
  synthetic talk signal, and the band balances below.
- Levels with the kit's test signal at default settings: RMS 0.150, peak 0.491 (−16.5 dBFS RMS). Synthetic talk
  through `Classic 16` (voice carrier): RMS 0.097; with the D2 saw voice, per-band balance (Welch PSD, dB relative
  to the 16-band mean, bands 50 Hz → 5080 Hz):
  `-19.0 +9.3 -0.6 +0.8 +2.7 +1.8 -0.3 -4.4 -4.3 -8.6 -10.8 -14.7 -17.7 -21.1 -25.1 -31.6`; with a white-noise
  carrier: `-8.2 -8.8 -3.4 -1.0 -3.8 +0.8 +1.2 +1.7 +3.4 +2.4 +1.6 +0.8 +0.5 -0.4 -1.1 -1.8`. The low +9.3 dB is the
  carrier fundamental in the 68 Hz band; the speech formants across 1–3 kHz stay within 15 dB of the mean.

### What was not run

- **No physical SP-16 and no DriftOS session**: the plug-in has not been loaded on the unit or in DriftOS, its panel
  has not been drawn by a host, and no audio has been listened to by ear. The demo files in `docs/demo/` (AAC
  copies of WAVs written by `syllable-plugin-test` into `build/`: a synthetic talk-like modulator through
  `Classic 16` with a small voice melody (D2 A2 F2 C3 A2 D2), the same modulator through the `Send Split` routing
  with a saw melody as carrier, and 1.6 s of each preset) are for listening on the Mac; they use a synthetic
  modulator, not a recorded voice.
- No hardware timing: the instruction count is an emulated Cortex-A9 figure.
- DriftOS's host feeds silence to the aux input port, so the `Aux` routing choices are only exercised by this
  repo's test host (which routes them), not by DriftOS.

## Where the numbers come from

- Documented by the standard or copied from the sp16plugins template: CLAP plumbing, `params-v1:`-compatible
  state layout (version byte, count, id/value pairs), block rules, encoder pages, preset discovery and
  preset-load, the screen extension versions, the 10 ms parameter glide, the 5 × 7 pixel font and the canvas
  helpers, and the TPT state-variable filter equations with the resonance map `k = 2 − 1.9·resonance` (also used
  in hdslave Kerf).
- Published Moog 16-channel vocoder facts used as the design reference (not code): 16 bands from 50 Hz to
  5080 Hz with exponential spacing; a DIRECT high channel above 5080 Hz for sibilance; the Hiss / Buzz balance;
  analyzer response times of a few milliseconds (the manual's "6 ms").
- Chosen here: 50 Hz lowest band and 3.8 .. 7.1 octave span; Q curve 1.6 × 2^(2.2·Sharp); Q ≈ 3.2 default;
  attack 1 .. 50 ms, release 5 ms .. 1 s; the 2 ms post-follower smoothing pole; the 10 kHz roof on the DIRECT
  channel; the per-octave band trim (`kBankTilt` 0); ladder feedback 3.2 × Resonance, input gain 1 + 0.75 k, cutoff
  mapping 80 × 150^v; the note D2 default; voice level −9 dB; the balance constant `kMakeup` 0.9; all preset
  values and the choice names. These are voicings tuned against the synthetic talk signal and the conformance
  kit's test signal, not measured values from a particular instrument.

## Licence

MIT. `release-docs/LICENSES.txt` carries the notices for this code, the CLAP 1.2 headers, the `sixteen/screen`
headers (technopop and the freesp16 contributors) and the sp16plugins template's font and canvas helpers. The
carrier voice follows the oscillator and filter approach of hdslave Kerf (MIT, same author), now a four-pole
ladder low-pass.
