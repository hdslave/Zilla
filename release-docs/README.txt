hdslave Zilla 0.4.7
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
  keep loading the old version. This build uses com.hdslave.zilla.
  Back up your projects and presets. Open a copy in DriftOS with
  project and preset migration. Saving edits to an older user preset
  keeps the original.
  Older releases kept this file in a folder of PluginDocs on the stick,
  which can go too.

  To remove Zilla, delete Zilla.clap and the Zilla folder.

Each of the nine voices is a robot with its own colours.

Daft / After Hours
  On a PLUGIN track, use a host with org.sixteen.audio-input/1.
  Load After Hours, choose IN L or IN R on IN/OUT, and sing one voice at
  line level while holding pads in SCALE mode. Play up to five notes, or
  let one pad play a whole chord (see With the pads).
  The last release silences the output. No THRU track is needed.
  A MIDI keyboard on the track's MIDI IN channel plays like the pads.
  Its sustain pedal holds keys and pads while your voice goes on
  shaping them.
  The PITCH strip or MIDI wheel bends the played notes in Daft,
  Classic 16, Future, Intergalactic, Clockwork and Droid. MIDI wheel
  range is two semitones up or down.

  For a fixed pitch, insert Zilla on a THRU track. Load After Hours.
  Play the keyboard on PLAY. The selector steps by semitone. Add
  harmony notes on CHORD. Use Glide for a smooth slide and Shift for
  vowel colour.
  For a solo, sing close to the mic and play around your own register.
  After Hours starts fully wet with 20 ms Glide and no stereo widening.
  Shift starts at -0.9 st. Try zero for a brighter vowel.
  Hold freezes a vowel. The consonant path adds 16 ms at 44.1 kHz.
  Vowel timing varies with your voice and the notes you play.
  In hosts without the live instrument extension, use this effect route.

Robo
  Load Short Circuit and slide across the robot's face on PLAY. Across
  sets the delay time, up sets the return.

Vocoder routing
Send line-level speech to a THRU track. For a preamp on the left input,
use LINE IN L and Mod src In L. Leave Carrier on Voice. For a synth on
the right and speech on the left of a stereo input, load Send Split.
Keep Mix fully wet. For Track Carrier, choose
a track for the tone on IN/OUT.

The panel
  The robot on the left is the voice you play. There are nine.
    It is an XY pad: slide a finger over it. The plate below shows both
    values.
    The arrows go to the robot before or after. Tap its name to see all
    nine: one tap lets you hear a robot, a second tap or DONE goes back.
    Its mouth shows the voice, or says what it is waiting for.
    Its eyes close on HOLD.

  Six pages share the rest. Each has a picture you can touch, over six
  small knobs that sit above the six encoders. Turn an encoder or drag
  its knob up and down. While it moves, the plate under the robot says
  what it does. A knob with separate lamps is a choice. Tap it for the
  next one.

  A GRAY control does nothing right now. The reason stands in place of its
  value, such as NOT IN DROID, SYNTH IS OFF or HOLD IS ON. When a whole
  picture sleeps, it offers a button that sets it right. You can still turn
  a gray control to prepare it.

  Turn the selector for Shift, Daft's note or the Lex Delay.
  Push it or tap HOLD to sustain. The compact chain keeps knob 6 for the
  host's slot mix, so expand Zilla for all six.

  Page      Picture               Knobs 1 to 6
  PLAY      keyboard and chords,  depends on the robot, see below
            two XY pads, or the
            echoes
  VOICE     the voice filters     Shift, Spread, Sharp, Detail, Tolerance,
                                  Gate
  SPEECH    how words fade,       Attack, Release, Sibilance, Sib freq,
            S and T sounds        Hiss/Buzz, Balance
  SYNTH     waves and filter      Wave, Fine, Cutoff, Resonance, Glide,
                                  Level
  CHORD     five notes            Notes 1 to 5, Glide
  IN/OUT    the sources           Drive, Tone, Width, Gate, Gain, Mix

  PLAY in   The face moves        Knobs 1 to 6
  Retro     Shift / Sharp         Shift, Sharp, Attack, Release, Detail,
                                  Mix
  Future    Shift / Sharp         Shift, Sharp, Width, Detail, Release, Mix
  Droid     Shift / Sharp         Shift, Sharp, Note, Drive, Detail, Mix
  Lex       Delay / Return        Delay, Return, Tone, Drive, Width, Mix
  Daft      Shift / Tone          Note, Glide, Shift, Tone, Width, Mix
  On live pads, Fine takes the place of Note in Droid and Daft.

Inputs
  Open IN/OUT and tap a source for VOICE and for TONE. SYNTH is the
  built-in voice and brings back your stored chord. Robo and Daft use
  only the voice, so their TONE row is gray.

Listen to another track
  This needs a host with org.sixteen.track-input/1. DriftOS 0.0.7
  and earlier do not have it. There the button reads AUX and is silent.
  Tap TRACK in the VOICE or TONE row and choose any of the 16 tracks.
  BOTH, LEFT and RIGHT choose the side Zilla hears. DONE goes back.
  Pull the fader of that track down to hear only the robot. Do not mute
  it: a muted track gives the robot nothing.
  On a PLUGIN track, the pads play the notes while another track speaks.
  Zilla cannot listen to its own track. Factory presets leave the track
  numbers alone.

Two tracks through one send, on every DriftOS
  Put Zilla on a SEND FX slot. Send both tracks to that same slot.
  Pan the modulator track hard left and the carrier track hard right.
  Choose Retro or Future. Tap IN/OUT, then SPLIT L / R. Keep Mix at 100%.
  SPLIT sets just the two inputs. Tap it again to put them back.
  SWAP reverses the sides. The mixer's pan also affects dry audio.

Notes
  PLAY has the keyboard. Touch or slide to play the robot. SOLO, FIFTH,
  MINOR and MAJOR build a chord on your note, and the chord then follows
  the keys. OCT- and OCT+ move the keyboard without changing pitch.
  CHORD sets each of the five notes by hand. Pick one above the keys,
  then a key. Tap the lit key of an added note again to remove it. Droid
  plays one note. Lex and an outside tone use none.

With the pads
  While the pads of a PLUGIN track play the notes, PLAY has two XY pads
  and five buttons for your other hand.
  The XY pads stay where you leave them. In Retro and Future the left
  one moves Cutoff and Resonance, the right one Glide and Drive. With an
  outside tone or on HISS they move Spread and Width, Tone and Drive. In
  Droid they move Release and Tone, Glide and Width. In Daft they move
  Fine and Drive, Glide and Width.
  The buttons act while you hold them. GIANT and TINY move Shift by an
  octave. BLUR runs the words together. FREEZE holds the vowel. HUMAN
  lets your own voice through while a pad is held. Daft has SLIDE in
  place of BLUR.
  CHORD chooses what one pad plays: its own note, an octave, a fifth or
  one of five chords. The pad you hit last brings the chord. Others you
  hold add their notes, up to five in all. Droid plays one note.
  A factory preset sets the chord back to SOLO.

Retro
  Start with Eleven Bands. Speak rhythmically over the A2 saw. Tap
  Clockwork for longer vowels on the same note. Use Orbital for punch or
  Modular Choir for five-part movement. Hold a vowel to hear its upper
  octave drift. Tolerance varies filter tuning, level and response across
  bands.
  Classic 16 is the third robot.

Future
  Glass Choir recalls the 0.3.1 voice. Crystal Choir recalls the 0.4.0
  sound formerly named Glass Choir. The arrows under the robot go
  from one to the other without changing the chord or width.

Detail
  Turn Detail on PLAY or VOICE. Try 75% for clearer vowel attacks
  and a softer Droid pulse. Crystal adds moving overtones. Both Lex
  voices bypass Detail.
  All presets start at 0% for the original sounds.

Robo
  Fixed Robot holds one note. Change Shift while speaking to move the
  formants. Lex uses just your speech and a ringing short delay.
  Planet Rock keeps the 0.3.0 sound at 6.8 ms with 89% return.
  Short Circuit recalls the 0.2.0 demo at 7.06 ms with 85.4% return.
  Go from LEX PLANET to LEX CIRCUIT to switch just the delay voice.

Knobs while the panel is closed
  Voice     Shift, Spread, Sharp, Detail, Tolerance, Gate
  Speech    Attack, Release, Sibilance, Sib freq, Hiss/Buzz, Balance
  Synth     Wave, Fine, Cutoff, Resonance, Glide, Level
  Chord     Note, Notes 2 to 5, Glide, Pad chord
  In/Out    Drive, Tone, Width, Hold, Gain, Mix
  Engine    Mode, Robo, Future voice, Delay voice, Delay, Return, and
            Mod src and Carrier in slots 7 and 8

Recall
  Since 0.4.5 four voices and two presets have new names. Projects that
  use them open as before.
  Older saved parameters load with Crystal and 0% Detail. For a 0.3.1
  Future patch select Glass, then save again. The Glass Choir factory
  key selects Glass and the new Crystal Choir key selects Crystal.
  Saved 0.3.0 patches keep the Planet voice. Reload Short Circuit from
  the factory bank for the restored sound. Circuit needs 0.3.1 or later.
  Active Lex states from 0.2.0 import delay and feedback from the
  old controls. Move old automation to Delay (33) and Return (34).

voicing.md in this folder says what to listen for in each voice and
gives the limitations. Physical SP-16 timing remains untested.
MIT licence. See LICENSES.txt for notices.
