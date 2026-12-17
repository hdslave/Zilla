hdslave Syllable 0.1.0
======================

A vintage-style 16-band vocoder effect for the SP-16 (CLAP id com.hdslave.syllable).

  A modulator and a carrier, each routable. The modulator opens sixteen bands and
  the carrier is filtered into the same bands and shaped by them. Unvoiced
  consonants go through a separate sibilance noise path, and a built-in
  monophonic carrier voice (one oscillator and a low-pass filter) can supply the
  carrier when no other source is wired up.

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
  bands against the analysis bands), bottom-top for Sharp (band resonance).

  RESPONSE pad: drag left-right for Attack (0.5..30 ms), bottom-top for Release
  (5..400 ms).

  BANDS: sixteen live meters of the band envelopes.

  The big knob turns Shift by one semitone; push it to toggle Hold (freezes the
  band envelopes so the last syllable sustains).

ENCODERS (four pages of six)

  Vocoder   Mod src, Carrier, Shift, Spread, Sharp, Mix
  Response  Attack, Release, Hold, Sibilance, Sib freq, -
  Voice     Wave, Note, Fine, Cutoff, Resonance, Glide
  Output    Level, Drive, Tone, Gain, Tolerance, -

  Shift shifts the synthesis bands. Spread sets the bank span (3..6.5 octaves
  from 140 Hz). Sharp sets band Q (2.5..13.2). Sibilance is the level of the
  high-passed noise path (Sib freq sets its corner, 2..12 kHz). Tolerance adds
  fixed per-band analog-style pitch and level scatter. Drive is soft saturation
  with unity small-signal gain; Tone is a 700 Hz tilt of +-6 dB.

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
  instruction count is an emulated Cortex-A9 figure.

MIT licence; notices in LICENSES.txt.
