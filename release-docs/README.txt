hdslave Syllable 0.1.0
======================

A vintage-style 16-band vocoder effect for the SP-16 (CLAP id com.hdslave.syllable),
voiced after the 1979 Moog 16-channel vocoder: sixteen bands from 50 Hz to 5080 Hz,
smooth envelope followers with a fast attack and a long singing release, a DIRECT
high channel above the bands (Sibilance), and Hiss/Buzz mode.

  A modulator and a carrier, each routable. The modulator opens sixteen bands and
  the carrier is filtered into the same bands and shaped by them. A built-in
  monophonic carrier voice (one oscillator into a four-pole ladder low-pass filter)
  can supply the carrier when no other source is wired up.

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
  bands against the analysis bands), bottom-top for Sharp (band Q).

  RESPONSE pad: drag left-right for Attack (1..50 ms), bottom-top for Release
  (5 ms..1 s).

  BANDS: sixteen live meters of the band envelopes.

  The big knob turns Shift by one semitone; push it to toggle Hold (freezes the
  band envelopes so the last syllable sustains).

ENCODERS (four pages of six)

  Vocoder   Mod src, Carrier, Shift, Spread, Sharp, Mix
  Response  Attack, Release, Hold, Sibilance, Sib freq, Hiss/Buzz
  Voice     Wave, Note, Fine, Cutoff, Resonance, Glide
  Output    Level, Drive, Tone, Gain, Tolerance, -

  Spread sets the bank span: 3.8..7.1 octaves above 50 Hz (87% = 50..5080 Hz).
  Sharp sets band Q: 1.6..8.2 (45% = Q 3.2, broad overlapping bands). Sibilance is
  the level of the DIRECT high channel (the modulator above Sib freq, 2..12 kHz,
  default 5.08 kHz, rolled off at 10 kHz). Hiss/Buzz picks what reaches the
  output: Buzz (16 vocoded bands only), Hiss+Buzz (both, default), Hiss (the
  direct highs only). Tone is a 700 Hz tilt of +-6 dB. Tolerance adds fixed
  per-band analog-style pitch and level scatter. Drive is soft saturation with
  unity small-signal gain (off by default). The built-in voice is a saw, square
  or triangle through a 4-pole ladder low-pass (default note D2, cutoff 5.95 kHz,
  18% resonance, 25 ms glide, -9 dB level).

PRESETS

  Classic 16, Shortwave 77, Deep Oracle, Whisper Line, Tape Choir, Arcade Robot,
  Track Carrier (In L / Aux L+R), Send Split (In L / In R).

INSTALL

  Unzip at the root of the stick: Plugins/Syllable.clap and
  PluginDocs/Syllable-docs/. Choose the effect in a PLUGIN insert, send or
  master slot, or on a THRU track for an external input.

STATUS

  Passes sp16plugins-check 0.2.0 on the desktop (25 passed, 0 failed, 0 warnings,
  1 skipped: the notes group, which does not apply to an effect) and --unit on
  the ARM build under qemu-arm (34 passed, 0 failed, 0 warnings, 1 skipped). Not
  yet run on a physical SP-16 or in DriftOS, and not yet listened to by ear. The
  instruction count is an emulated Cortex-A9 figure (34,221 average per 64-frame
  callback).

MIT licence; notices in LICENSES.txt.
