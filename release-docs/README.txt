hdslave Zilla 0.4.6
===================

Installing
  Unzip this file on your computer. On the USB stick you start your
  host app from, open the Plugins folder (make it at the root of the
  stick if there is none) and drag these two into it:

    Zilla.clap
    Zilla   (a folder: this file is in its docs folder)

  If the computer asks, replace the older copies of these two. Eject
  the stick before you pull it out.

  Zilla was called Syllable before. Zilla.clap replaces Syllable.clap.
  Delete that file if it is still in the Plugins folder, or the host may
  keep loading the old version. Projects and presets are not affected.
  Older releases kept this file in a folder of PluginDocs on the stick,
  which can go too.

  To remove Zilla, delete Zilla.clap and the Zilla folder.

The panel lights are amber in Retro, cyan in Future, orange in Robo
and violet in Vocalist.

Vocalist / After Hours
  On a PLUGIN track, use a host with org.sixteen.audio-input/1.
  Load After Hours, select Line L or Line R, and sing one voice at
  line level while holding pads in SCALE mode. Play up to five notes.
  The last release silences the output. No THRU track is needed.
  The PITCH strip or MIDI wheel bends the played notes in Vocalist,
  Classic 16, Future, MAM VF-11, Moog 907 and Robo Boss. MIDI wheel
  range is two semitones up or down.

  For a fixed pitch, insert Zilla on a THRU track. Load After Hours.
  Set Note or tap Keys. The selector steps by semitone. Add harmony
  notes in Keys. Use Glide for a smooth slide and Shift for vowel colour.
  For a solo, sing close to the mic and play around your own register.
  After Hours starts fully wet with 20 ms Glide and no stereo widening.
  Shift starts at -0.9 st. Try zero for a brighter vowel.
  Hold freezes a vowel. The consonant path adds 16 ms at 44.1 kHz.
  Vowel timing varies with your voice and the notes you play.
  In hosts without the live instrument extension, use this effect route.

Robo
  Load Short Circuit and open XY Pads to play the delay. The left pad
  controls time and return. The right pad controls tone and drive.

Vocoder routing
Send line-level speech to a THRU track. For a preamp on the left input,
use LINE IN L and Mod src In L. Leave Carrier on Voice. For a synth on
the right and speech on the left of a stereo input, load Send Split.
Keep Mix fully wet. Track Carrier needs a host that routes the aux input.

Knobs
  The meter beside ZILLA stays visible on all pages. It takes up the
  Keys space too when the current voice has no playable keyboard.
  Expand Zilla to line up all six dials with the Classic encoder strip.
  Turn a knob or drag its dial up or down. Live follows the current
  voice. The other six buttons select the encoder pages listed below.
  The compact chain keeps knob 6 for the host's slot mix.

Routing
  Tap Modulator or Carrier to pick an input. Use knobs 1 and 2 in
  Retro and Future. Cancel or press the selector to exit the picker.
  A checkmark shows the current source. Underlined L and R show the
  channels each row uses. Tap the row to select it.
  Synth On uses the stored chord. Tap to switch to the previous external
  carrier (initially In R). Tap Synth Off to bring back the chord.
  Robo and Vocalist use only the modulator. Carrier is shown as Off.

Two tracks on DriftOS
  Put Zilla on a SEND FX slot. Send both tracks to that same slot.
  Pan the modulator track hard left and the carrier track hard right.
  Choose Retro or Future. Tap Routing, Send Split, then Wet Only.
  Send Split sets just the two inputs. Wet Only sets Mix to 100%.
  Swap L/R reverses the sides. The mixer's pan also affects dry audio.
  Zilla sees the channels on the bus. Set track assignments in DriftOS.
  Aux receives silence in DriftOS. Use it on hosts with a second input.

Keys
  Tap Keys beside Zilla. For an internal carrier, pick one of the five
  voice slots above the keys. Tap a + slot and play to add a note. Slide
  for pitch changes. Off removes the selected extra note. Oct changes
  the visible octave without changing pitch. Boss has one pulse pitch.
  Tap Back to return. Lexicon and external carriers have no keyboard.

Retro
  Start with VF11 Eleven. Speak rhythmically over the A2 saw. Tap Moog 907
  for longer vowels on the same note. Use Orbital for punch or Modular
  Choir for five-part movement. Hold a vowel to hear its upper octave
  drift. Tolerance varies filter tuning, level and response across bands.
  Classic 16 remains on the Mode encoder.

Future
  Glass Choir recalls the 0.3.1 voice. Crystal Choir recalls the 0.4.0
  sound formerly named Glass Choir. Tap GLASS or CRYSTAL in row two
  to change the sound without changing the chord or width.

Detail
  Drag Detail or turn Chord knob 6. Try 75% for clearer vowel attacks
  and a softer Boss pulse. Crystal adds moving overtones. Both Lexicon
  voices bypass Detail.
  All presets start at 0% for the original sounds.

Robo
  Boss Robot holds one note. Change Shift while speaking to move the
  formants. Lexicon uses just your speech and a ringing short delay.
  Planet Rock keeps the 0.3.0 sound at 6.8 ms with 89% return.
  Short Circuit recalls the 0.2.0 demo at 7.06 ms with 85.4% return.
  Tap PLANET or CIRCUIT on XY Pads to switch just the delay voice.

XY Pads
  Knobs 1 and 2 follow the left pad. Knobs 3 and 4 follow the right.
  Move right for more X and up for more Y. Knob 6 always controls Mix.

  Voice      Left X / Y        Right X / Y        Knob 5
  Retro      Shift / Sharp     Attack / Release   Detail
  Future     Shift / Sharp     Width / Detail     Release
  Boss       Shift / Sharp     Note / Drive       Detail
  Lexicon    Delay / Return    Tone / Drive       Width
  Vocalist   Fine / Glide      Shift / Tone       Width
  In the Vocalist effect, Note takes the place of Fine.

  Turn the selector for Shift or Lexicon Delay. Push or tap Hold to
  sustain. Future has Attack and Release below the pads. Boss has C4
  in the middle of the right pad. Lexicon offers Planet or Circuit.

Encoder pages
  Vocoder   Mod src, Carrier, Shift, Spread, Sharp, Mix
  Response  Attack, Release, Hold, Sibilance, Sib freq, Hiss/Buzz
  Voice     Wave, Note, Fine, Cutoff, Resonance, Glide
  Output    Level, Drive, Tone, Gain, Tolerance, Balance
  Chord     Notes 2 to 5, Future voice (36), Detail (37)
  Engine    Mode, Gate, Robo style, Width, Delay, Return
            Delay voice (35) is on the Lexicon panel and in slot 7.

Recall
  Older saved parameters load with Crystal and 0% Detail. For a 0.3.1
  Future patch select Glass, then save again. The Glass Choir factory
  key selects Glass and the new Crystal Choir key selects Crystal.
  Saved 0.3.0 patches keep the Planet voice. Reload Short Circuit from
  the factory bank for the restored sound. Circuit needs 0.3.1 or later.
  Active Lexicon states from 0.2.0 import delay and feedback from the
  old controls. Move old automation to Delay (33) and Return (34).

These are original interpretations. voicing.md in this folder gives the
references and limitations. Physical SP-16 timing remains untested.
MIT licence. See LICENSES.txt for notices.
