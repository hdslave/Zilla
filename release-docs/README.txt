hdslave Syllable 0.1.1
======================

A vintage-style 16-channel vocoder effect for the SP-16 (CLAP id com.hdslave.syllable),
built around the channel layout of the 1979 Moog 16-channel vocoder (Model 327A / MBVO):
a 50..159 Hz low channel (a 2-pole low-pass, as in the Bode 7702 circuit), then fifteen
four-semitone (major-third) bands from 159 Hz to 5080 Hz, each a pair of stagger-tuned
2-pole band-pass stages at the Bode/Moog stage Q of 7.8; synthesis filters that exactly
correspond to the analysis filters, with a VCA before each synthesis filter (the Bode 7702
order) and alternating band polarity for a smooth sum; a Hiss/Buzz discriminator that
replaces the carrier with internal pink noise on unvoiced sounds and gates the DIRECT
highs (the manual "switched" bypass); 45 Hz rumble high-passes on the modulator and wet
output; a DIRECT high channel above 5080 Hz (4th-order Butterworth split, Sibilance,
5080..15000 Hz); the Hiss / Buzz selector and Balance (acting on the VCA inputs); smooth envelope
followers (two ripple-trimming poles) with a fast attack and 20 ms release default (the
Moog's fast analyzer response; up to 1 s for singing tails); analog tolerance.

  A modulator and a carrier, each routable. The modulator opens sixteen bands and
  the carrier is filtered into the same bands and shaped by them. A built-in
  five-voice carrier synth (Note plus Note 2..5 into one four-pole ladder low-pass filter, with
  division-free input-stage saturation, analog pitch drift and its own brightness shelves,
  all oversampled 2x with a 16-tap windowed-sinc decimator) can supply the carrier when
  no other source is wired up.

ROUTING

  Mod src chooses the modulator: In L+R, In L, In R, Aux L+R, Aux L, Aux R.
  Carrier chooses the carrier: Voice (built-in), or the same six inputs.

  Mic pre on the external input as modulator, built-in voice as carrier:
    Put Syllable on a THRU track whose SOURCE is LINE IN L (or LINE IN L/R).
    Set Mod src to In L (or In L+R) and Carrier to Voice.

  Mic pre as modulator, another track as carrier (DriftOS SEND FX):
    Put Syllable in a SEND FX slot. Pan the THRU track holding the mic hard left
    and the carrier track hard right, and send both tracks to that send (the
    send taps after pan). Load the Send Split preset: Mod src = In L,
    Carrier = In R.

  A second audio input port (Aux) is offered for hosts that route another track
  to it; hosts that do not feed it send silence. DriftOS feeds silence to ports
  other than the main one, so use the SEND FX split there.

THE PAGE

  FORMANT pad: drag left-right for Shift (-12..+12 semitones, moves the synthesis
  bands against the analysis bands), bottom-top for Sharp (channel selectivity).

  RESPONSE pad: drag left-right for Attack (1..50 ms), bottom-top for Release
  (5 ms..1 s; default 20 ms, the Moog's fast analyzer response).

  BANDS: sixteen live meters of the band envelopes.

  The big knob turns Shift by one semitone; push it to toggle Hold (freezes the
  band envelopes so the last syllable sustains).

ENCODERS (four pages of six)

  Vocoder   Mod src, Carrier, Shift, Spread, Sharp, Mix
  Response  Attack, Release, Hold, Sibilance, Sib freq, Hiss/Buzz
  Voice     Wave, Note, Fine, Cutoff, Resonance, Glide
  Output    Level, Drive, Tone, Gain, Tolerance, Balance

  Spread stretches the Moog spacing about 159 Hz (x0.8..x1.2): 50% (default) is the
  exact Moog layout (50..159 Hz low-pass channel, 159..5080 Hz in fifteen
  four-semitone bands); 0% ends near 2.5 kHz, 100% near 10 kHz. Sharp scales the
  band-pass stage Q by x0.5..x2 about the Moog widths (50% = 1/3-octave bands,
  stage Q 7.8; the low channel stays the Moog low-pass). Sibilance is the level of the DIRECT high channel (the modulator
  above Sib freq, 2..12 kHz, default 5.08 kHz, 15 kHz roof), gated by the Hiss/Buzz
  discriminator (opens on unvoiced sibilants, shut on voiced vowels). Hiss/Buzz picks
  what reaches the output: Buzz (16 vocoded bands only), Hiss+Buzz (both, default),
  Hiss (synthesized pink-noise bands plus DIRECT highs, a whisper vocoder); Balance
  (-100% Buzz .. 0 Balanced .. +100% Hiss) scales the external carrier and the
  noise/direct signals entering the synthesis VCAs in Hiss+Buzz mode. A Hiss/Buzz
  discriminator (upper bands 1.8..5.08 kHz plus the DIRECT-high envelope against all
  16 bands) replaces the carrier input of the synthesis VCAs with internal pink noise
  on unvoiced sounds (sibilants, breath) and opens the DIRECT highs; Buzz mode
  suppresses all hiss. Tone is a 700 Hz tilt
  of +-6 dB. Tolerance adds fixed per-band analog-style pitch and level scatter.
  Drive is soft saturation with unity small-signal gain on an always-on gentle output-stage floor (0% = the floor alone). The
  built-in voice is a saw, square or triangle through a 4-pole ladder low-pass
  (default note A1, 55 Hz, whose harmonics fill all sixteen channels; cutoff
  5.95 kHz, 18% resonance, 25 ms glide, -9 dB level), oversampled 2x for clean highs.

PRESETS

  Classic 16, Shortwave 77, Deep Oracle, Whisper Line, Tape Choir, Arcade Robot, Chorale 5, Future 16, VF11 Eleven,
  Boss Robot, Planet Rock, Track Carrier (In L / Aux L+R), Send Split (In L / In R).

MODES

  Mode (Engine page) chooses the engine. Retro is the Bode/Moog analog simulation above, voiced with the
  MAM VF-11 family's warm per-band balance. Future is a digital Radias/Vocodex-style engine (single-stage
  constant-Q bands, subtractive Gate). VF11 is the MAM VF-11 11-band crossover voicing. Robo is a
  pitch/formant processor, not a filter-bank vocoder: its Robo switch (Engine page) picks Boss (VT-1 Robot:
  fixed pitch from Note, free formant from Shift) or Lexicon (the Planet Rock PCM 41 tight feedback comb).

INSTALL

  Unzip at the root of the stick: Plugins/Syllable.clap and
  PluginDocs/Syllable-docs/. Choose the effect in a PLUGIN insert, send or
  master slot, or on a THRU track for an external input.

STATUS

  Passes sp16plugins-check 0.2.0 on the desktop (25 passed, 0 failed, 0 warnings,
  1 skipped: the notes group, which does not apply to an effect) and --unit on
  the ARM build under qemu-arm (34 passed, 0 failed, 0 warnings, 1 skipped). Not
  yet run on a physical SP-16 or in DriftOS, and not yet listened to by ear. The
  instruction count is an emulated Cortex-A9 figure (59,198.7 average (Retro), 59,207 max;
  Future 61,342.0, VF11 64,730.0, Robo 74,657.7 Boss / 67,873.0 Lexicon per 64-frame callback).

MIT licence; notices in LICENSES.txt.
