# Syllable 0.1 engineering archive

These original design notes and measurements describe the earlier builds. Some tunings and test methods changed in 0.2. See the [current guide](../README.md) for the new signal path, controls and validation.

## Sound design: what is vintage here

- **The Moog 16-channel vocoder (Model 327A / MBVO, 1979) channel layout**: Moog's analyzer/synthesizer channels
  are separated at 159, 200, 252, 317, 400, 504, 635, 800, 1008, 1270, 1600, 2016, 2540/2504, 3200, 4032 and
  5080 Hz, with the spectrum starting at 50 Hz; from D#3 to D#8 the separators are an equal-tempered major third
  (four semitones, ×2^(1/3)) apart. That makes a very wide bass channel (50–159 Hz, 1.67 octaves) plus fifteen
  1/3-octave bands. This is the default bank (`Spread` 50 %); the published lists differ between 2504 and 2540 Hz
  for the one off-grid separator, and the clean 2540 Hz value is used here.
- **Bode/Moog stagger-tuned channels with a phase-aligned synthesis sum**: the fifteen band-pass channels are
  two cascaded 2-pole TPT state-variable stages at stage Q 7.8, detuned by d = 1.180814 about the band centre so
  the pair's −3 dB points sit on the Moog crossover edges. Compared with two identical lower-Q stages, the
  stagger gives 5 dB more rejection of the neighbouring band at a band centre (−13.5 dB vs −8.5 dB), which is the
  sharper formant detail here. The synthesis filters are exact counterparts of the analysis filters (same Q,
  stagger and low-pass band 0); neighbouring synthesis bands alternate polarity because two same-polarity
  4-pole band-passes are 180° apart at a shared crossover and cancel there (the polarity fix is a chosen digital
  sum fix, not from the Moog). A coherent sweep (the same sine on modulator and carrier at all 16 band centres
  and 15 internal edges) now spans −2.6 .. +1.0 dB across the 15 mid and high bands (3.6 dB; the full 31-point
  sweep including the trimmed low-pass band is −10.1 .. +1.0 dB, 11.1 dB); before the polarity fix the same sweep
  spanned 15.2 dB.
- **Bode/Moog VCA-before-filter synthesis**: the Bode 7702 manual puts the 16 VCAs *before* the 16 synthesizer
  band-passes, not after them. Syllable multiplies the carrier by the band envelope (and constant band gain)
  at the input of the synthesis filters, so after a syllable closes the high-Q filters ring naturally instead of
  being cut off at the VCA. The attack half-rise moves from 12.5 ms to 15.0 ms (slow 39.9 → 42.4 ms) because the
  filters build up their ringing as they do in the analog unit; the steady-state coherent sweep is unchanged.
- **Moog filter geometry and trim**: band 0 is a 2-pole Butterworth low-pass at 159 Hz (its second vector stage is
  parked at maxF as a unity pass-through, a zero-cost way to keep all 16 lanes in one vector loop). The filters
  run unnormalised and each band's gain absorbs its `kv⁴` peak normalisation, so no per-stage scaling multiplies
  are needed; a fixed per-octave band trim `kBankTilt = −0.05` above 159 Hz with `kBand0Trim = 0.40` on the
  low-pass channel keeps the speech-plus-voice balance warm but even with a little more presence in the top
  bands (measurements below). No per-note regulation is needed; a single low saw at A1 (55 Hz) has harmonics in
  every channel.
- **DIRECT highs 5080–15000 Hz, switched**: the modulator above 5.08 kHz goes through a true 4th-order
  Butterworth high-pass (Q 0.5412 and 1.3066, −3 dB on the split) and a 15 kHz one-pole roof (Moog's published
  DIRECT channel range), then through the discriminator gate (the Bode manual's "switched" bypass) and the
  `Sibilance` level: it opens on unvoiced sibilants and stays shut on voiced vowels, so it adds natural
  consonants without a constant high-frequency hiss path. The Bode 7702's synthesized hiss adds the bands' own
  noise-carrier "s" on top.
- **Hiss/Buzz discriminator and pink-noise carrier**: the Bode 7702 manual's voice-activated switching. The
  analyzer's upper bands (11–15, 1.8–5.08 kHz) are summed against all sixteen, together with a control-rate
  envelope of the DIRECT channel's own 5.08–15 kHz output (so 8 kHz+ content opens it too), every fourth control
  tick (about 1.45 ms at 44.1 kHz). A ratio from 0.30 to 0.45 opens a 4 ms / 35 ms gate that replaces the
  carrier input of the synthesis VCAs with an internal pink-noise generator (xorshift32 white noise into a
  three-term Kellet pink filter) and opens the DIRECT highs. Voiced vowels stay low-band heavy and keep the
  external carrier; unvoiced talk syllables are upper-band heavy and get synthesized pink-noise bands: on the
  synthetic talk signal the Hiss+Buzz upper-band energy is 2.32× Buzz mode with Sibilance 0, and a voiced 200 Hz
  modulator measures 1.0000× between the two modes. Talk+voice top-band levels rise from −31.1 to −22.1 dB
  relative to the mean (sibilant presence), and the white-noise carrier balance flattens to −7.8 .. +4.0 dB as
  pink noise replaces white noise on unvoiced syllables. The gate runs in Hiss+Buzz and Hiss modes (`Buzz`
  suppresses all hiss, synthesized and bypassed); it snaps to zero below −40 dB so voiced passages and the idle
  path pay nothing for it.
- **Hiss / Buzz selector and Balance**: Moog's mode switch and balance control. `Buzz` sends the 16 vocoded
  bands only; `Hiss` zeroes the external carrier and sends the synthesized pink-noise bands plus the gated
  DIRECT highs (a true whisper vocoder); `Hiss+Buzz` sends both. In `Hiss+Buzz`, Balance acts at the synthesis
  VCA inputs as on the Moog: the external carrier gets 1 − 0.65·b and the pink-noise carrier plus DIRECT highs
  get 1 + b for b −1 .. +1. With a white-noise modulator, 8–9.5 kHz energy is 1.08e-22 at Buzz and 5.90e-6 at
  Hiss; with a voiced 200 Hz modulator the carrier-band RMS falls from 0.268 at Buzz to 0.057 at Hiss.
- **Fast, smooth envelope followers**: asymmetric one-pole attack/release (6 ms / about 16 ms by default, matching the
  Moog's "ultra fast response time" for fast vocal and percussive transients; the Release control reaches 1 s
  for singing tails) followed by a fixed 2 ms ripple pole and a second fixed 1 ms pole (the extra pole costs one
  vector multiply-add per band and cuts the low bands' rectifier ripple roughly in half). The band gain glides
  instead of chattering; the synthetic talk signal tracks its envelope at correlation 0.94 with the fast default
  (the VCA-before-filter synthesis lets the high-Q filters ring, slightly loosening the raw envelope match).
- **Warm, anti-aliased carrier**: a Moog-style 24 dB/oct ladder low-pass (four TPT one-poles in their
  one-multiply integrator form, solved zero-delay with feedback) with mild input-pair saturation and subtle
  analog drift, defaulting to a low, harmonic-rich A1 note. Because a plain saw through the Moog channeliser is naturally dark at the top, the built-in voice carries
  its own brightness shelves (about `(f / 159 Hz)^0.65`, two first-order sections); with chord notes set, the
  five oscillators sum into the same single ladder (one filter, so a chord costs oscillators, not filters) and
  are normalised by the sounding count; external carriers are left
  with the neutral bank voicing, so a neutral carrier (such as white noise) still lands where its own spectrum
  says. The oscillator, ladder and shelves run oversampled 2× and pass a 16-tap windowed-sinc decimator, so the
  boosted highs and the ladder's saturation stay clean: a high saw note (C6) measured against the 3rd harmonic
  shows its worst 1×-fold alias (2992.5 Hz, from the 45th harmonic) at −59.0 dB, with the alias measurement
  Hann-windowed so strong-tone leakage cannot mask it.
- **Analog tolerance**: `Tolerance` adds fixed, identical-every-time pitch and gain scatter to each band, like the
  trimmer and capacitor tolerances of an analog bank; it thickens the sound without changing on every note.
- **Clean by default**: `Drive` defaults to 0, which still runs the wet signal through the always-on ×1.15 output-stage saturation floor (a gentle analog rounding);
  the pink-noise carrier is gated only during unvoiced sounds, so it adds no constant hiss.

## Efficiency

The SP-16's i.MX 6Quad runs four Cortex-A9 cores at 996 MHz: 32 KiB L1 caches with 32-byte lines, no fused
multiply-add (VFPv4 is not legal). A 64-frame callback at 44.1 kHz is 1.45 ms.

- **The 16-band bank runs four bands per NEON vector, four vectors per sample.** Each group runs its analysis
  filter pass over the segment, then a separate envelope-follower pass, then its synthesis pass; a tiny 16 × 16
  scratch carries the band signals and envelopes between the passes. Splitting the followers out keeps the
  filter loops to coefficients and filter states only, which removes the register spills the combined loop had.
  Group 0's lane 0 is the band-0 low-pass (output v2 selected with a lane mask) while groups 1..3 are all
  band-pass and use a specialised loop without the mask or gain registers. The filters run unnormalised and the
  band gain carries the `kv⁴` normalisation, which removes every per-stage scaling multiply (four vector
  multiplies per sample per group) and the stage-gain register; the synthesis pass uses the exact counterpart
  coefficients and the same VCA-before-filter order.
- **The control rate is 16 frames, and coefficients are cached.** `tanf`/`exp2f` calls and the edge and Q
  maths run only while a shaping control (Shift, Spread, Sharp, Tolerance, Attack, Release, Sib freq, Cutoff,
  Resonance, Tone, pitch) is actually moving. In steady state `controlTick` is a handful of comparisons.
- **No libm calls and no divides on the hot path.** The ladder and Drive saturate through a division-free
  polynomial, the ladder runs four one-multiply TPT integrators, the 2× voice's 16-tap decimator shifts its
  history and takes its dot product in NEON, the 16 synthesis band contributions are reduced once per frame
  rather than once per band group, the NEON path no longer pre-clears the wet scratch it overwrites, the two
  analog-drift LFOs advance once per 16-frame control tick instead of every sample (their step is far finer than
  the 0.37 Hz / 5.3 Hz LFOs need), and the follower pass is separate from the filter loops to avoid register
  spills. The Hiss/Buzz gate is computed every fourth control tick in its own function (one division per 64
  frames), and the pink-noise loop is a separate noinline function that is skipped entirely whenever the gate is
  closed. Per-sample work is multiplies and adds plus the DIRECT high and 45 Hz high-pass filters; the only
  square roots are 16 display-level conversions once per process call.
- **Sleep**: when the input is silent and the envelopes are down the plug-in clears its filters and returns
  `CLAP_PROCESS_SLEEP`; the built-in oscillator phase is frozen with the rest, so a wake is bit-identical to a host
  that kept calling process (checked against the conformance kit's sleep modes).
- **Measured**: with the default `Classic 16` patch and the conformance kit's test signal, after warm-up, a 64-frame
  `process` call costs **62,201.7 guest instructions average, 62,210 max** in Retro mode (GCC 11.4, `qemu-arm -cpu cortex-a9`,
  AArch32 NEON path; Future mode 64,673.0, VF11 mode 68,045.0, Robo mode 75,426.7 (Boss) / 68,578.0
  (Lexicon), rev 25). Rev 25 is a sound-locked optimisation (per-sample ramp reads skip the settled
  countdown; demo WAVs bit-identical): measured against its own baseline on the SAME count plugin
  (Retro 62,900.7, Future 65,585.0, VF11 68,957.0, Robo 75,746.7 / 68,898.0) it saves 320-912
  instructions per call per mode. Absolute counts differ from rev 24's table (59,198.7 Retro) because
  the count plugin build changed between sessions (+3,702 on an identical binary) - only same-plugin
  deltas are comparable; Robo pays for the Retro analysis bank it shares plus its own core; 58,998.7 in revision 15, 58,289.7 in revision 13, 58,019.7 in revision 12, 57,575.7 in revisions 10 and 11, 57,110.7 in revision 9, 59,407.8 in revision 8, 59,600.6 in revision 7, 61,041.3 in
  revision 6, 61,272.5 in revision 5, 64,432.8 in revision 4, 47,291.5 with the 4-pole bank before the 2× voice
  and high-passes, 34,221 with the earlier 2-pole banks). The switched DIRECT gate, Hiss-mode synthesized hiss
  and VCA-input Balance add about 0.8 % over revision 9; the wet output-stage saturation adds about 1.3 % over
  revision 11, more than offset by the `kv⁴` gain fold keeping the bank below revision 8.
  The cost is per call regardless of block size. No allocation, locking or file access happens in
  `process`. Reproduce: build `build-unit` with the toolchain file, read the addresses of `bench_begin` / `bench_end`
  with `arm-linux-gnueabi-nm build-unit/syllable-bench`, and run
  `qemu-arm -cpu cortex-a9 -L /opt/sp16/sysroot -plugin <qemu-callback-count.so>,begin=<addr>,end=<addr> ./build-unit/syllable-bench ./build-unit/Syllable.clap 64`
  (`tests/bench.cpp` is the marker harness).
- This is an emulator instruction count, not a measurement on a physical SP-16. On the unit, real-time headroom
  also depends on caches, the bus and the other threads; that timing has not been measured.

### What was run, and the results

On this Mac (2026-12-18, revision 25), with `sp16plugins` at `7e9603d` and `sp16plugins-check 0.2.0`:

- Desktop build (Apple clang, arm64): `sp16plugins-check -j 3 build/Syllable.clap` —
  **25 passed, 0 failed, 0 warnings, 1 skipped** (the skipped group is `notes`, which applies to instruments;
  a vocoder effect has no note port). Block sizes 1, 37, random and 1..64 against 64 are **bit-identical**. The
  kit's sleep modes (SLEEP, CONTINUE_IF_NOT_QUIET, TAIL, CONTINUE) wake with **bit-identical** output. Both screen
  versions pass, state round-trips bit-identically (375 bytes, 31 parameters; old 363-byte states still load - the new Robo-style parameter takes its default), and all thirteen presets load.
- Unit build (GCC 11.4, arm-linux-gnueabi, softfp): `--elf-only` — **9 passed, 0 failed, 0 warnings**: 32-bit ARM
  ELF, EABI 5, softfp, ARMv7-A/VFPv3/NEON attributes, glibc symbol versions ≤ 2.13 (newest needed: `GLIBC_2.4`),
  only `clap_entry` exported, only `libc`, `libm` and `ld-linux.so.3` needed.
- Unit build under `qemu-arm -cpu cortex-a9`: `sp16plugins-check --unit` — **34 passed, 0 failed, 0 warnings,
  1 skipped**, including the binary checks above and the same bit-identical block and sleep results.
- `syllable-plugin-test` (this repo's test host) passes on the desktop and, cross-built, under `qemu-arm` (ALL OK,
  40 s): metadata and parameter text (including `NN% Buzz` / `Balanced` / `NN% Hiss`), state and presets,
  block-size invariance, all six modulator and seven carrier routings differing pairwise, aux input driving the
  vocoder, note tracking (C3 vs D#3 on 130.8/155.6 Hz: 0.0000/0.0000 and 0.0001/0.0000), five-voice chord (weakest chord tone 1.154e-6 vs monophonic E4 1.786e-9; RMS mono 0.0767, chord 0.0646), Future mode (gate-open RMS 0.3221 vs gate-closed 0.0993; band separation 70,886x; dynamics: -20 dB input -> 0.21x output; highs follow unvoiced content; Attack fast/slow 2.5/15.0 ms; Release tail short 0.0000 vs long 0.1063; Sharp leakage 8.4x lower at 100 %), VF11 mode (voiced RMS 0.3753 vs Future 0.3608; VUD noise power 37x Future on an 8 kHz modulator; 1-frame and random blocks bit-identical; preset vf11-11 rms 0.124 peak 0.847), Robo mode (Boss: normalised autocorrelation at the 110 Hz robot period 1.000 for both 220 Hz and 330 Hz inputs, vs -0.167 at the 220 Hz input period - the pitch is fixed by Note; Lexicon: RMS 0.418 with the dry pitch intact; 1-frame blocks bit-identical in both styles), Attack (half-rise 15.0 ms
  fast vs 42.4 ms slow), Release tails (1.0–1.2 s: short 0.0000, long 0.1138), Hold sustaining (0.1539), sleep/wake,
  screen dirty rectangles and both screen versions, formant tracking with 600/1800 Hz tones (600 Hz modulator:
  600 Hz 2.70e-5 vs 1800 Hz 1.64e-9; 1800 Hz modulator: 1800 Hz 1.01e-5 vs 600 Hz 3.36e-9), coherent bank sweep
  (same sine on modulator and carrier across all 16 band centres and 15 internal edges: bands 1..15 span
  −1.8 .. +0.8 dB, range 2.6 dB; all 31 points −7.8 .. +0.8 dB, range 8.5 dB with the trimmed low-pass band),
  sub-bass high-pass (30 Hz vs 80 Hz: 7.20e-4 vs 1.81e-2, −14.0 dB), saw aliasing (C6 note through band 13,
  Hann-windowed: 3rd harmonic 5.29e-5, 2992.5 Hz alias 1.98e-10, −54.3 dB), Sibilance opening the 8–9.5 kHz DIRECT
  path (off 1.91e-10, full 1.45e-6), Balance acting at the VCA inputs (8–9.5 kHz energy at Buzz 3.42e-22, at Hiss
  5.58e-6; voiced carrier-band RMS at Buzz 0.270, at Hiss 0.061), Hiss/Buzz modes (200 Hz modulator:
  Buzz 0.201, Hiss+Buzz 0.201, Hiss 0.000; 8 kHz modulator: 0.003 / 0.190 / 0.190), Hiss mode's synthesized
  noise bands (white-noise modulator, Sibilance 0: RMS 0.1015), the Hiss/Buzz discriminator (upper-band energy
  Hiss+Buzz/Buzz **2.43×** on talk with Sibilance 0; voiced 200 Hz modulator Hiss+Buzz/Buzz power ratio
  **1.0000**), envelope-tracking correlation 0.94 on the synthetic talk signal, and the band balances below.
  (The voice note tracking, tone-follow, coherent sweep and aliasing tests select Buzz mode so the
  discriminator's noise carrier cannot replace their test carrier; the aliasing test's Wave parameter was also
  corrected from id 11, which is Sib freq, to id 12.)
- Levels with the kit's test signal at default settings: RMS 0.161, peak 0.588. Synthetic talk through
  the default patch (voice carrier, A1 saw): RMS 0.060, peak 0.437; the `Classic 16` preset adds +3 dB wet
  gain (RMS 0.091, peak 0.608). Per-band balances (Welch PSD, dB relative to the
  16-band mean, bands: 50–159 Hz, then fifteen four-semitone bands from 159 to 5080 Hz):
  - talk + default voice: `+8.3 -0.0 +2.6 +1.2 +2.1 +1.7 -0.2 -1.8 -7.5 -11.2 -15.2 -18.1 -20.5 -21.6 -21.4 -23.4`
  - talk + white-noise carrier: `-1.0 -5.8 +1.7 +2.7 +3.0 +5.2 +4.1 +2.4 -2.9 -4.9 -7.3 -7.1 -7.5 -7.4 -5.7 -7.3`
  - white noise modulator + white-noise carrier: `-6.8 -7.3 -4.6 -5.0 -4.9 -3.7 -2.7 -1.6 -2.4 -0.5 +1.2 +1.9 +2.7 +3.5 +4.0 +3.1` (the synthesized pink-noise hiss replaces the white-noise carrier on unvoiced syllables; the shot-noise tilt of a constant-Q bank remains on voiced ones)
  - the narrow talk-signal spectrum itself (no vocoder): `+9.3 -18.1 +4.5 -9.1 +1.5 +1.5 -0.6 -2.1 -10.7 -11.5 -17.9 -19.0 -23.0 -24.5 -26.8 -27.9`
  The default voice tracks the talk spectrum within a few dB across the mid bands and now carries the
  synthesized hiss up to −23.4 dB at the top band (was −31.1 dB before the discriminator/pink-noise carrier);
  band 1 (159–200 Hz) sits near the mean because the A1 saw's third harmonic (165 Hz) lands there.

### What was not run

- **No physical SP-16 and no DriftOS session**: the plug-in has not been loaded on the unit or in DriftOS, its panel
  has not been drawn by a host, and no audio has been listened to by ear. The demo files in `docs/demo/` (AAC
  copies of WAVs written by `syllable-plugin-test` into `build/`: a synthetic talk-like modulator with a pitch
  contour and light aspiration through `Classic 16` as a chorale (five voices holding C – Am – F – G chords,
  gliding between them, ending in a pitch-bent C hold), the same
  modulator through the `Send Split` routing with a saw melody as carrier, 1.6 s of each preset plus a
  chorale section, and "Intergalactic, planetary / planetary, intergalactic" chanted through the default
  Retro patch on a low steady carrier) are for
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
- The Bode Vocoder 16-channel Model 7702 user manual (Harald Bode, 1977; the design Moog licensed as the 327A /
  MBVO; PDF copy at wavemakers-synth.com): the analyzer's lowest filter is a low-pass covering 50–159 Hz and the
  remaining fifteen are 1/3-octave band-pass filters; the synthesizer's 16 VCAs precede 16 band-pass filters
  that "exactly correspond" to the analyzer's (the analyzer takes its envelope before the VCA); the manual also
  describes a built-in pink-noise generator and a voice-activated Hiss/Buzz discriminator (unvoiced "s" sounds
  gate noise into the carrier input and open the 5080–15000 Hz bypass in switched mode; voiced sounds gate the
  external carrier). Syllable implements the VCA-before-filter order, the pink-noise carrier gate and the
  switched 5080–15000 Hz bypass (gated by the same discriminator, at the manual `Sibilance` level); `Hiss`
  sums the synthesized noise bands and the gated bypass, `Hiss+Buzz` both with Balance acting on the carrier
  and noise/direct gains entering the VCAs, and `Buzz` suppresses all hiss.
- The boochow.com teardown of the Bode 7702 schematic (`blog.boochow.com/article/vocoder-3.html`): the lowest
  channel is a low-pass, and the other fifteen are two cascaded op-amp band-pass filters with each stage's Q
  set to about 7.8 (narrower than the Roland VP-330 / Korg VC-10 stages).
- Published Moog-modelled vocoder practice (not code): the Cycling '74 classic-vocoder patch / cmtext doubles the
  band-pass filters per channel (two cascaded 2-pole sections) for narrower bands and better separation.
- Chosen here: the edge-based channeliser and the 2540 Hz off-grid separator; Spread mapping 0.8 + 0.4·Spread;
  the Bode/Moog stage Q 7.8 for bands 1–15, with stagger detune d = 1.180814 solved numerically against the exact
  TPT state-variable response so the pair's −3 dB points sit on the 1/3-octave Moog edges; Sharp scaling the
  band-pass stage Q by ×0.5..×2; band 0 as a 2-pole Butterworth low-pass at 159 Hz with its second vector stage
  parked at maxF (0.42 fs) as a unity pass-through; the raw filters left unnormalised and the `kv⁴` unit-peak
  factor (kv = 1/sqrt(Q²/(1+(Q·x)²)), x = sqrt(d) − 1/sqrt(d)) folded into each band's gain; the synthesis
  filters exactly corresponding to the analysis filters with alternating synthesis-band polarity (the polarity
  fix is chosen here, not from the Moog) and the VCA before the first synthesis stage (Bode order);
  `kBankTilt = −0.05` and `kBand0Trim = 0.40`; attack 1 .. 50 ms, release 5 ms .. 1 s (default about 16 ms = value
  0.23, chosen to match the Moog's fast analyzer response with a shade tighter consonants), the 2 ms + 1 ms post-follower smoothing poles; the
  4th-order Butterworth DIRECT high-pass (Q 0.5412 / 1.3066) with its 15 kHz roof, gated by the discriminator
  in Hiss and Hiss+Buzz modes (the manual "switched" wiring, chosen as the default); Balance gains 1 − 0.65·b
  on the external carrier and 1 + b on the pink-noise carrier and DIRECT highs at the VCA inputs (Hiss+Buzz
  only; Buzz and Hiss unaffected); the Hiss/Buzz discriminator using upper bands 11–15 (1.8–5.08 kHz) plus a
  control-rate DIRECT-high envelope (0.35 per gate update) against all sixteen bands plus that envelope, a
  0.30–0.45 smoothstep ratio window, 4 ms / 35 ms gate smoothing, gate updates every fourth control tick
  (1.45 ms) and a snap to zero below −40 dB; Hiss mode zeroing the external carrier and summing the
  synthesized noise bands with the gated DIRECT highs; the xorshift32 seed 0x9E3779B9 and three-term Kellet
  pink filter (output ×0.35);
  ladder feedback 3.2 × Resonance, input gain 1 + 0.75 k, cutoff mapping 80 × 150^v, the ladder input's
  division-free degree-11 polynomial soft saturation for the rational-`tanh` curve (max error 0.003, sat at
  ±1.25, unity small-signal gain at z = 0.8·x); the ladder input runs at ×1.30 with the inverse scale after the
  saturation (a firmer 1970s input-pair operating point); the two drift LFOs (0.37 Hz at ±0.31 %, 5.3 Hz at ±0.09 %,
  advanced once per 16-frame control tick); the two brightness shelves (260 Hz / 1.23 kHz and 2.37 kHz /
  7.62 kHz, fitted to `(f/159)^0.65`); the 2× oversampled voice with a 16-tap Blackman-windowed-sinc decimator
  (cutoff 0.42 fs); the 45 Hz 2-pole Butterworth high-passes on the modulator and the wet output; the A1
  default note; voice level −9 dB; the overall wet constant `kMakeup` 17; all preset values and the choice
  names. These are voicings tuned against the synthetic talk signal and the conformance kit's test signal, not
  measured values from a particular instrument.

