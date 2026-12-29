# hdslave Zilla

Zilla is a playable vocal processor and track effect for the TORAIZ SP-16. It has four performance modes and 26 factory patches. Its CLAP ID is `com.hdslave.zilla`.

[**Download Zilla 0.4.7 for SP-16**](https://github.com/hdslave/Zilla/releases/download/v0.4.7/Zilla-0.4.7-SP-16.zip)

**Desktop 0.4.7** · Mac [CLAP](https://github.com/hdslave/Zilla/releases/download/desktop-v0.4.7/Zilla-0.4.7-macOS-arm64-CLAP.zip) (Apple Silicon development build). The editor uses the SP-16 screen extension.

**SP-16 0.4.7** uses `com.hdslave.zilla`. Back up projects and presets before upgrading. Open a copy in [DriftOS with project and preset migration](https://github.com/hdslave/DriftOS/commit/551c9fffe91e823f1a82366228bdad1638352390) or a later build. Your earlier user presets remain available. Saving an edit creates a copy under the new ID.

## Play Daft

![The Daft robot singing a note held on a pad](docs/daft.png)

**Live pads.** On a DriftOS build with `org.sixteen.audio-input/1`, set the track type to **PLUGIN**, choose **Zilla** and load **After Hours**. Connect a line-level voice, open **IN/OUT** and choose **IN L** or **IN R** for the voice, then hold a pad in SCALE mode while singing. Play a melody or hold up to five different pitches, or let one pad play a [whole chord](#with-the-pads). The sequencer and MIDI notes work too. Releasing the last key closes the output, including dry Mix. Keep a parallel THRU track muted to hear only Zilla.

**Fixed pitch.** Insert Zilla in the device chain of a **THRU** track set to the matching LINE IN. Load **After Hours** and use the keyboard on **PLAY**, **Note** or the selector to set the pitch. It starts on A3 and keeps playing between touches. Add up to four harmony notes on the **CHORD** page. This also works on hosts that supply audio only to effects.

**Sound.** Start with **After Hours** for a centred solo voice. Sing one sustained line close to the mic, with little room echo, and play the melody in your vocal range. Glide starts at 20 ms. Turn it down for precise steps or up for a longer slide. Shift changes the vowel colour. Start at −0.9 st for a darker sound or return it to zero to keep the original vowel shape. Keep Mix fully wet to hear only the pitched line. Hold freezes a voiced sound so you can play it across the pads.

The unpitched path is delayed by 16 ms at 44.1 kHz. Vowel timing varies with the input and played pitches, plus the host's audio path. Breath and consonants pass through once. Very wide intervals, a full mix or several people singing together can confuse pitch detection. See the [voicing notes](docs/voicing.md#daft--live-pitch-shifting) for what to listen for.

The live input connection is per instance. On a PLUGIN track, the PITCH strip and a MIDI wheel bend every played note. This applies to the built-in carriers in Classic 16, Future, Intergalactic and Clockwork, the pulse in Droid and the harmonies in Daft. MIDI wheel range is ±2 semitones. Glide sets the time between notes. Pitch bend has its own short smoothing. In a track insert, use the stored keyboard to set the pitch. To use one track as the carrier and another as the modulator, see [Send Split](#use-a-different-track-as-the-modulator).

## Vocoders and robot voices

![The Intergalactic robot speaking, with its keyboard and six knobs](docs/screen.png)

Each of the nine voices is a robot of its own, and the whole panel wears its colours. Load **Short Circuit** to try the Robo delay. Slide across the robot's face to change the delay time and up to make the echoes ring longer.

**Start on Retro.** Speak a few short words into Eleven Bands. Tap ▶ under the robot for Clockwork and repeat them on a long vowel. All knob settings stay in place. Both reference patches use an A2 saw. Try **Orbital** for a tighter attack or **Modular Choir** to hear all five notes.

| Mode | Character | Presets to try |
| --- | --- | --- |
| Retro · Intergalactic | A low saw, eleven bands and quick consonants | Eleven Bands, Orbital |
| Retro · Clockwork | A ten-channel modular bank, octave reinforcement and long vowels | Clockwork, Modular Choir |
| Future | A smooth 16-channel digital bank with stable pitch and stereo movement | Glass Choir, Crystal Choir, Night Express |
| Robo · Droid | A monotone robot with independent pitch and formants | Fixed Robot, Unit One |
| Robo · Lex | A short delay that follows the natural rhythm and pitch of speech | Planet Rock, Short Circuit |
| Daft | A live voice locked to the pitches you play | After Hours |

The [voice reference guide](docs/voicing.md) records the listening targets, model choices and tests for future revisions. The older Classic 16 sound is the third Retro model.

## The panel

![All nine robots in the line-up](docs/lineup.png)

**The robot on the left is the voice you play.** Each voice has its own.

- **It is an XY pad.** Slide a finger over it: its eyes follow the finger, and the plate below shows the two values as you move. Across is Shift and up is Sharp. Lex Planet and Lex Circuit move Delay and Return instead, and Daft moves Shift and Tone.
- **◀ and ▶** go to the robot before or after. **Tap its name** to see all nine: one tap lets you hear a robot, a second tap or DONE goes back to playing it. Your notes and settings stay as they are.
- **Its mouth** shows the voice in bands: eleven for Intergalactic, ten for Clockwork, sixteen for the others. When nothing comes in, it says what it is waiting for: NO VOICE, PLAY PADS or MIX IS 0.
- **Its eyes** light up with a voice and close on Hold.

**Six pages** share the rest of the panel. Each has one large picture you can touch, over six small knobs that sit above the six encoders. A knob has its name and value beside it.

| Page | The picture | Knobs 1–6 |
| --- | --- | --- |
| **PLAY** | A keyboard with chord buttons. While the pads play, [two XY pads and five buttons](#with-the-pads). For the two Lex robots, the echoes | The ones you play most, see below |
| **VOICE** | The voice filters, filled by what they let through. Drag the grip across from a giant to a tiny voice, and up from smooth to crisp words. Droid and Daft have no such filters, so theirs shows the last moments of your voice | Shift, Spread, Sharp, Detail, Tolerance, Gate |
| **SPEECH** | How words fade in and out, with a grip for each, and the S and T sounds. BUZZ, BOTH and HISS choose a tone, a whisper or both | Attack, Release, Sibilance, Sib freq, Hiss/Buzz, Balance |
| **SYNTH** | The three waves and the filter curve. Drag its grip for a dark or bright tone and a ringing edge | Wave, Fine, Cutoff, Resonance, Glide, Level |
| **CHORD** | The keyboard with five numbered notes. While the pads play, the chord of one pad | Notes 1–5, Glide. With pads Chord, Fine, Glide, Width, Drive, Mix |
| **IN/OUT** | Where the voice and the tone come from | Drive, Tone, Width, Gate, Gain, Mix |

| Robot | Knobs 1–6 on PLAY |
| --- | --- |
| Intergalactic, Clockwork, Classic 16 | Shift, Sharp, Attack, Release, Detail, Mix |
| Crystal, Glass | Shift, Sharp, Width, Detail, Release, Mix |
| Droid | Shift, Sharp, Note (Fine on pads), Drive, Detail, Mix |
| Lex Planet, Lex Circuit | Delay, Return, Tone, Drive, Width, Mix |
| Daft | Note (Fine on pads), Glide, Shift, Tone, Width, Mix |

**Turn an encoder or drag its knob up and down.** While it moves, the plate under the robot says in a few words what it does. A knob with separate lamps is a choice: tap it for the next one. A finger that lands on a grip picks it up without a jump. Shift, Tone, Fine and Balance catch softly at their middle.

**HOLD** in the top row, or a push of the selector, sustains the sound. Turning the selector moves Shift by a semitone, Daft's note, or the Lex robots' Delay by 0.1 ms.

The expanded editor offers one active bank to hosts that support CLAP remote-control updates. Closing it restores seven normal pages. In DriftOS's compact device chain, the host reserves the last encoder for its slot mix. Expand Zilla for all six controls. Hosts without bank updates keep their own parameter mapping.

### Lit and gray

![The picture says why it sleeps, with a button that wakes it](docs/carrier.png)

**A gray control does nothing right now.** The reason stands where its value was, for example NOT IN DROID, SYNTH IS OFF or HOLD IS ON. When a whole picture sleeps, it tells you the reason and offers a button that sets it right, such as TURN SYNTH ON, SET MIX TO 100% or RELEASE HOLD. A page's name turns gray when all six of its knobs do nothing.

You can still turn a gray control to prepare it. It keeps its value and lights up when a change of robot, source or Hold brings it back.

| Engine | Controls it never uses |
| --- | --- |
| Classic 16 | Gate |
| Intergalactic, Clockwork, Future | None |
| Robo · Droid | Carrier, Notes 2–5, Pad chord, Wave, Cutoff, Resonance, Level, Spread, Tolerance, Hiss/Buzz, Balance |
| Robo · Lex | Everything on VOICE, SPEECH, SYNTH and CHORD, and Carrier |
| Daft | Everything on SPEECH, Carrier, Wave, Cutoff, Resonance, Level, Spread, Sharp, Tolerance, Detail |

The model choices of the other engines (Robo, Future voice, Delay voice) and Lex's Delay and Return are left out of this table. These settings also turn controls gray:

| Setting | What it puts to sleep |
| --- | --- |
| An outside carrier | The built-in synth: Notes, Pad chord, Wave, Fine, Cutoff, Resonance, Glide and Level, plus Tolerance in Future |
| Hiss/Buzz on Buzz | Sibilance, Sib freq and Balance in Retro |
| Hiss/Buzz on Hiss | The carrier, synth and Balance in Retro. Clockwork then passes only its high channel, so the VOICE page, Attack, Release and Hold sleep too |
| Hiss/Buzz and Balance in Future | They work together. Balance needs Hiss+Buzz, and Hiss/Buzz needs Balance away from 0 |
| Sibilance at 0% | Sib freq, except in Classic 16 |
| Hold | Attack, Release and, by engine, Gate, Sharp, Detail, Mod src, Delay or Return |
| Pads on a PLUGIN track | Note and Notes 2–5, because the pads play the pitch |
| No pads: any other track, or a slot | Pad chord |
| One note in Future | Tolerance, which spreads a chord |
| Mix at 0% | Everything but Mix and the choice of engine |

## Glass and Crystal

![The Glass robot and its sixteen filters on the VOICE page](docs/future.png)

Load **Glass Choir** for the bright, focused 0.3.1 voice. Load **Crystal Choir** for the softer octave, longer vowels and wider ensemble from 0.4.0. Both start on the same five-note chord. The two robots stand next to each other: ◀ and ▶ change the processing and keep the notes, glide, width and other settings.

Turn **Detail** on PLAY or VOICE. Try 75%. It brings out the beginning of each vowel on the vocoders and softens the pulse and unpitched consonants in Droid. Crystal also gains a moving upper register. Both Lex voices bypass Detail. All factory presets load at zero to keep their original sound.

A project that saved parameter values in 0.4.0 loads with Crystal selected and Detail at zero. Older 35-control states have no voice tag. Select Glass and save again for a Future sound from 0.3.1. A host loading the factory key `glass-choir` recalls Glass. The new key is `crystal-choir`.

## Play the notes

![A minor chord on the CHORD page](docs/keys.png)

**PLAY** has the keyboard for a tune. Touch a key or slide across them while you speak. The robot holds the note after you lift your finger. A MIDI note you hold lights up here too.

- **SOLO, FIFTH, MINOR** and **MAJOR** build a chord on your note. While one of them is lit, the whole chord moves with the key you play. Notes above C6 fold down an octave. A chord you made by hand stays where you put it.
- **OCT−** and **OCT+** move the keyboard without retuning.
- **CHORD** sets each note by hand. Tap one of the five numbered notes, then a key. Tap the lit key of an added note again to remove it. The first note spans C1–C7. The others reach C6. The knobs also allow notes below C1.
- Droid plays one note. The Lex robots and an outside tone use none, and the keyboard says why.

### With the pads

![Two XY pads and five buttons on PLAY while the pads play the notes](docs/pads.png)

On a live PLUGIN track the pads play the robot. A MIDI keyboard on the track's MIDI IN channel plays it in the same way, with up to five notes, the pitch wheel and the sustain pedal. The pedal holds pads and keyboard notes alike, while your voice goes on shaping them.

**PLAY** then has no keyboard. It is there for your other hand:

- **Two XY pads** stay where you leave them. With the robot's face that makes three. A caption over each says what its two directions do.

| Robot | Left pad, across and up | Right pad, across and up |
| --- | --- | --- |
| The vocoders | Cutoff, Resonance | Glide, Drive |
| The vocoders with an outside tone or on HISS | Spread, Width | Tone, Drive |
| Droid | Release, Tone | Glide, Width |
| Daft | Fine, Drive | Glide, Width |

- **Five buttons** act while you hold them. When you lift your finger, the sound goes back to what it was. **GIANT** and **TINY** move Shift down or up by an octave. **BLUR** lets the words run into each other with a long Release. **FREEZE** holds the vowel, and you can go on playing it. **HUMAN** lets your own voice through while a pad is held. Daft has no Release, so its middle button is **SLIDE**, a long Glide.

![The eight chords one pad can play](docs/pad-chords.png)

**CHORD** chooses what one pad plays: **SOLO**, **OCTAVE**, **FIFTH**, **SUS 4**, **MINOR**, **MAJOR**, **MINOR 7** or **MAJOR 7**. The names of the notes stand in the corner. The pad you hit last brings the chord, and other pads you hold add their own notes, up to five in all. Notes above C7 fold down an octave. The chord bends and slides with its pad. Droid plays one note, so it has no chords. The choice is saved with the project as **Pad chord**, and a factory preset sets it back to SOLO.

## Input routing

The **IN/OUT** page shows both channels. **VOICE** (Mod src) is the voice, rhythm or other sound that shapes the effect. **TONE** (Carrier) is the pitched sound. Tap a source in either row. **SYNTH** is the built-in voice and brings back your stored chord. Robo and Daft use only the voice, so their TONE row is gray. They remember its setting for when you return.

### Listen to another track

![The track picker, with track 3 as the voice and track 5 as the tone](docs/tracks.png)

This needs a host with `org.sixteen.track-input/1`. DriftOS 0.0.7 and earlier do not have it.

1. Tap **TRACK** in the VOICE row and choose any of the 16 tracks. It can be a vocal sample, a drum loop or a THRU track. Tap other tracks to compare them.
2. **BOTH**, **LEFT** and **RIGHT** choose which side of that track Zilla hears. **DONE**, or a second tap on the lit track, goes back.
3. For a tone from a track, such as a pad or a chord, do the same in the TONE row. A track that already feeds the other row says so.
4. Pull the fader of that track down to hear only the robot. Zilla hears a track after its effects, pan and mute, and before its fader, so do not mute it: a muted track gives the robot nothing.

Zilla can sit on any track or slot for this. On a PLUGIN track, the pads then play the notes while another track speaks. Zilla cannot listen to its own track. The track numbers are saved with the project, and a factory preset leaves them alone, together with a voice that comes from a track.

On other hosts the button reads **AUX**. It uses the plug-in's second port where a host feeds it, and steps through both sides, left and right. A host that feeds nothing there gets silence, so the button is dim.

### Two tracks through one send

This works on every DriftOS.

1. Put Zilla in a **SEND FX** slot. Choose Retro or Future. Send two tracks to that same slot.
2. Pan the track you want as the modulator hard left. This could be a vocal sample, a drum loop or a THRU track. Pan the track carrying the chord or sustained tone hard right.
3. Tap **IN/OUT → SPLIT L / R**. Zilla uses In L for the modulator and In R for the carrier. This switches off the internal synth and leaves your patch settings and Mix intact. Tap it again to put both back.
4. Keep **Mix** at 100%. Adjust the track faders for the dry signals and the sends for the effect. **SWAP** reverses the input assignments inside Zilla.

![Split showing both input channels and the pan instructions](docs/split.png)

DriftOS takes its send after panning and before the track fader. Panning changes the dry stereo image too. The **Send Split** factory preset loads an entire patch. The **SPLIT L / R** button changes only the two sources.

For a single mic with the built-in voice, insert Zilla on a THRU track, choose the matching line input and set the carrier to **SYNTH**. For two sources already wired left and right, use a stereo THRU track with **SPLIT L / R**.

## Voices

The presets and the Mode parameter know the voices by their family. Retro has Intergalactic, Clockwork and Classic 16. Future has Crystal and Glass. Robo has Droid, Lex Planet and Lex Circuit. Daft stands alone. The mouth shows the bands in the current bank or recent peaks in Robo and Daft.

![The Lex Circuit robot and its echoes](docs/robo.png)

Lex plays the delay from the face, or from the grip on the first echo. Hold repeats one cycle. Changing the delay leaves the vocoder’s sibilance split and release time intact.

**Short Circuit** brings back the clearer speech and softer repeats from the 0.2.0 demo at 7.06 ms and 85.4% feedback. **Planet Rock** keeps its 0.3.0 sound at 6.8 ms and 89%. Go from **LEX CIRCUIT** to **LEX PLANET** to switch the feedback filter and voice balance while keeping your Delay and Return settings. Load a factory preset to recall its timing as well.

## Controls

Zilla has 40 automatable parameters. While the panel is closed, seven pages show them: the panel's six groups less PLAY, one for the engine and one for the tracks. A few controls stand on two of them. The CLAP ID is `com.hdslave.zilla`. Use DriftOS with project ID migration to open older projects. The first 37 parameter IDs and factory keys are unchanged. Four voices and two presets have new names since 0.4.5, and projects that use them open as before. Since 0.4.6 the file is `Zilla.clap`. Existing 0.3.0 states retain their delay settings and default to the Planet voice. Reload **Short Circuit** from the factory bank to hear the restored version. Version 0.3.0 ignores the new voice setting.

State version 2 imports version 1. Old states with fewer than 32 controls load with Width off, those with 37 load without tracks, and those with 39 load with one note for each pad. Old active Lex patches recover Delay and Return from the original split and release settings. Reassign old host automation of those two controls to IDs 33 and 34. Versions before 0.3.0 cannot read version 2 states.

### Formant

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 3 | Shift | −12 .. +12 st | 0 | Moves the synthesis bands against the analysis bands: formant shift (positive: smaller, brighter voice; negative: deeper) |
| 4 | Spread | 0 .. 100 % | 50 % | Stretches the spacing of channels around the lowest one. Centre it for the reference layout. |
| 5 | Sharp | 0 .. 100 % | 50 % | Focuses the filters or sharpens the vocal tract resonances in Droid. |
| 37 | Detail | 0 .. 100 % | 0 % | Tracks changing speech bands and shapes the carrier. |
| 22 | Tolerance | 0 .. 100 % | 12 % | Detunes extra notes. Sets Retro component variation and affects rack drift and modular octave beating. |
| 29 | Gate | 0 .. 100 % | 18 % | Threshold on the digital banks, Droid and Daft. The Intergalactic gate closes without carrier bleed. |

### Speech

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 7 | Attack | 1 .. 50 ms | 6.0 ms | Envelope follower attack (how fast a band opens) |
| 8 | Release | 5 ms .. 1 s | about 17 ms | Nominal envelope release. The rack closes quickly and the modular vowel channels sustain longer. |
| 10 | Sibilance | 0 .. 100 % | 25 % | Level of the DIRECT high channel (the Hiss level) |
| 11 | Sib freq | 2 .. 12 kHz | 5.08 kHz | High-pass split of the DIRECT channel (5.08 kHz is where the Classic 16 bank ends) |
| 23 | Hiss/Buzz | Buzz, Hiss+Buzz, Hiss | Hiss+Buzz | On Retro, select pitched output, blended articulation or unvoiced sound. The rack can substitute noise for the oscillator. |
| 24 | Balance | −100 % Buzz .. +100 % Hiss | 0 (Balanced) | In Hiss+Buzz mode, tilts between the vocoded bands (left) and the DIRECT highs (right); read as `NN% Buzz`, `Balanced` or `NN% Hiss` |

### Synth

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 12 | Wave | Saw, Square, Triangle | Saw | Built-in carrier oscillator waveform |
| 14 | Fine | −50 .. +50 ct | 0 | Voice detune in cents |
| 15 | Cutoff | 80 Hz .. 12 kHz | 5.95 kHz | Ladder low-pass cutoff (the resonant peak's frequency) |
| 16 | Resonance | 0 .. 100 % | 18 % | Ladder feedback (never self-oscillates) |
| 17 | Glide | 0 .. 500 ms | 25 ms | Time for a Note/Fine change to slide to the new pitch |
| 18 | Level | −24 .. +12 dB | −9 dB | Built-in voice level into the vocoder |

### Notes

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 13 | Note | C1 .. C7 (MIDI 24 .. 96) | A2 (MIDI 45, 110 Hz) | Voice pitch or the fixed pitch of Droid and Daft. |
| 25–28 | Note 2 – Note 5 | Off, C#0 .. C6 (MIDI 13 .. 84) | Off | Extra notes. They share the filter and glide time. Tolerance detunes them slightly. They also set harmony pitches in the Daft effect. |
| 40 | Pad chord | Solo, Octave, Fifth, Sus 4, Minor, Major, Minor 7, Major 7 | Solo | What one pad or MIDI note plays on a live PLUGIN track. |

Glide stands here again. Played pad notes replace the stored pitches on a live PLUGIN track.

### Output

| # | Parameter | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| 19 | Drive | 0 .. 100 % | 0 % | Rounds wet peaks. Also increases asymmetry in the built-in Retro oscillator path. |
| 20 | Tone | −6 .. +6 dB (tilt) | 0 dB | Output tilt around 700 Hz: positive favours lows, negative favours highs |
| 32 | Width | 0 .. 100 % | 0 % | Future spreads the upper channels across stereo. All modes preserve the mono sum. |
| 9 | Hold | Off, On | Off | Sustains the last vowel or freezes the current band envelopes or delay, depending on the mode |
| 21 | Gain | −24 .. +12 dB | 0 dB | Wet output gain (before Mix) |
| 6 | Mix | 0 .. 100 % | 100 % | Dry/wet, linear; the host's own slot MIX still applies |

### Engine

| # | Control | Use |
| --- | --- | --- |
| 30 | Mode | Classic 16 (0), Future (1), Intergalactic (2, default), Robo (3), Clockwork (4), Daft (5) |
| 31 | Robo | Droid or Lex |
| 36 | Future voice | Crystal (0, default) or Glass (1). Applies to Future only. |
| 35 | Delay voice | Planet or Circuit. Applies to Lex only. |
| 33 | Delay | Lex delay time, 4–22 ms. Default 6.8 ms. |
| 34 | Return | Lex feedback, 48–92%. Default 89%. |
| 1 | Mod src | In L+R (default), In L, In R, Aux L+R, Aux L, Aux R. Where the voice comes from. |
| 38 | Voice track | Off (default), Track 1–16. The track that feeds Mod src while it is on Aux. |
| 2 | Carrier | Voice (the built-in synth, default), In L+R, In L, In R, Aux L+R, Aux L, Aux R. |
| 39 | Tone track | Off (default), Track 1–16. The track that feeds Carrier while it is on Aux. |

See the [earlier engineering archive](docs/engineering-0.1.md) for the original Classic 16 work. The recordings in the repository's `docs/demo/` predate this version.

## Install

Use an ARM package for the SP-16. From 0.4.6, unzip it on your computer and drag `Zilla.clap` and the `Zilla` folder, which holds the guide and licence notices, into the `Plugins` folder at the root of the stick. From an earlier package, copy only the `.clap` file into that folder: its own `Plugins` folder would replace yours on a Mac and delete your other plug-ins. The macOS build is a separate desktop CLAP bundle.

**Zilla.clap replaces `Plugins/Syllable.clap`.** Delete that file if it is still there. Back up standalone user presets before upgrading.

## Build and test

The robots, the console and the Barlow and Audiowide lettering are built into the plug-in. Normal builds need no font, FreeType, Blender or Python. [The lettering generator](tools/panel_assets.cpp) gives the font checksums, and [the robots' script](tools/art/robots.py) says how to render and pack `art/panel.bin` again.

Desktop (macOS or Linux), then the conformance kit's checker from a build of sp16plugins:

```sh
cmake -S . -B build && cmake --build build
ctest --test-dir build --output-on-failure
sp16plugins-check -j 3 build/Zilla.clap
```

This development build uses the `sp16-toolchain:v2-gcc13` image (GCC 13.3 cross compiler for `arm-linux-gnueabi`, softfp,
Cortex-A9, NEON, glibc 2.13):

```sh
docker run --rm -v "$PWD":/work -w /work --user "$(id -u):$(id -g)" \
  sp16-toolchain:v2-gcc13 cmake -S . -B build-unit -DCMAKE_TOOLCHAIN_FILE=cmake/sp16plugins-unit.cmake
docker run --rm -v "$PWD":/work -w /work --user "$(id -u):$(id -g)" \
  sp16-toolchain:v2-gcc13 cmake --build build-unit
sp16plugins-check --elf-only build-unit/Zilla.clap
```

The release ZIP, `build-unit/Zilla-<version>-SP-16.zip`, takes its version from `CMakeLists.txt`:

```sh
docker run --rm -v "$PWD":/work -w /work --user "$(id -u):$(id -g)" \
  sp16-toolchain:v2-gcc13 cmake --build build-unit --target sp16-zip
sp16plugins-check --zip build-unit/Zilla-<version>-SP-16.zip
```

For the full conformance run of the unit build under `qemu-arm -cpu cortex-a9`, cross-build `sp16plugins-check` with
the same toolchain file and run it with `--unit` (as the sp16plugins guide describes).

The test host covers routing, control changes across irregular block boundaries, state recall, stereo fold-down, headroom, pitch and formants, delay tails, Hold, and both panel versions. The test signal and meter images are software fixtures. The optional bench takes a file name, callback count and preset key, for example `zilla-bench ./Zilla.clap 160 glass-choir`. Append `--detail` for 75% Detail.

### Sound lock and emulated cost

The optimized build keeps the 0.4.5 sound, control IDs, preset keys, panel and state format. The two Future voicings stay independent. Detail still defaults to zero. Oscillators now run in short spans bounded by control ticks and events. Shift keeps the existing analysis filters, and the centre frequencies are reused until the bank or Spread changes. A carrier crossfade advances the voice through its last contributing frame. The Cortex-A9 runs each oscillator across the span before moving to the next oscillator. Apple Silicon interleaves voices per sample and keeps analysis and synthesis filters together in one loop. Both preserve their platform's original arithmetic order.

Run the reference checks from the repository root. The SP-16 command runs inside the unit toolchain image with QEMU. The Apple Silicon command uses the Mac build.

```sh
python3 tests/check-audio.py sp16 build-unit/zilla-bench build-unit/Zilla.clap
python3 tests/check-audio.py mac-arm64 build/zilla-bench build/Zilla.clap
```

Each platform has 85 stereo references captured from the original 0.4.5 packages. The CLAP host hashes each float word outside the cost markers. The factory set covers the original 25 presets at both 0% and 75% Detail. Additional cases include `--cold` for the first active callback, `--sweep` for Shift and note changes seven frames into a block, and `--split=N` for unchanged Mix events N frames apart. The two platforms have separate reference columns because their filter sums use different arithmetic paths.

### The robot panel

This table compares the panel before the robots with the current one. It gives mean Cortex-A9 guest instructions per render in QEMU. The sound code is unchanged: all 85 stereo references match on both platforms.

| Render | Before | Robots |
| --- | ---: | ---: |
| Nothing moves | 1,103 | 1,613 |
| Speech, 30 times a second | 4,902 | 59,988 |
| Speech on the VOICE page, whose filters move too | – | 546,346 |
| Turn Attack | 213,362 | 531,317 |
| Turn Shift, which also moves the eyes | 207,501 | 952,418 |
| Drag the face | – | 1,217,267 |
| Drag the grip on the VOICE page | – | 2,151,374 |
| Change page | 3,063,814 | 3,253,469 |
| Open the keyboard | 2,130,820 | 3,247,673 |
| Open the line-up | – | 4,746,331 |
| Change robot, which paints a new console | 3,062,841 | 11,147,270 |

While the panel is open it keeps the console of the current robot in memory, about 0.9 MB. These counts are not SP-16 frame times. The panel has not run on an SP-16 yet.

### Earlier Zilla panel performance

These results predate the robot panel. The first Zilla ARM build was `28f16a318afc7fec940afd5c6192896c31e6c66c55f7b577364a0774f3b6922e`. Its optimized build was `0c00ea30f097d48df05dcfd13b8216ddfeef53745b05b8278696321b01da2248`. Both use the 0.4.5 sound. The optimized file is 4,064 bytes larger.

That build introduced partial updates to meter segments and piano keys. Letter widths are calculated at compile time. On ARMv7, NEON handles groups of four pixels, with scalar handling at the clip boundary. Each audio callback selects the level calculation once for the whole bank.

Across six presets, all 147 panel render checks matched the original pixel and dirty rectangle fingerprints. The table gives mean Cortex-A9 guest instructions per render in QEMU. These counts measure work in the render function. They do not measure SP-16 frame times or total audio CPU load.

| Render | First panel | Optimized | Reduction |
| --- | ---: | ---: | ---: |
| Live meters | 45,888 | 5,199 | 88.7% |
| Play a note | 1,089,906 | 277,005 | 74.6% |
| Open source picker | 3,283,645 | 874,171 | 73.4% |
| Open keyboard | 1,423,628 | 766,988 | 46.1% |
| Width | 216,142 | 110,618 | 48.8% |
| First render | 3,527,900 | 3,086,309 | 12.5% |

### SP-16 optimization pass 2

The instruction counts and binary hashes in this section describe the three builds before the panel redesign. The last of these is tagged `sound-lock-0.4.5-pass2`. The panel redesign used the same processing code. The screen and display name gave that build a different hash.

The 0.4.5 sound and version stay fixed. Pass 2 reads each event once and selects steady input routes once per span. The input and output filters keep their working state in local variables. Stereo delay targets update with the control clock and the read heads keep moving every sample.

On ARMv7 the oscillator advances two samples at a time. Sawtooth samples away from a discontinuity skip the zero PolyBLEP correction. The edge path keeps the original math. The 2× voice and the analysis bank reuse the same scratch space at different times. The 16-tap decimator shifts its history in NEON registers with the original accumulation order. The filter banks use ARMv7 multiply-accumulate instructions with separate rounding of the product and sum.

All three builds use 25 factory presets, including both choir voicings and the original Short Circuit character. At 44.1 kHz and 64 frames per call, the following values are mean Cortex-A9 guest instructions over 160 calls per preset after 96 warm-ups. The bank row gives equal weight to each preset. The savings use unrounded counts. QEMU estimates work per callback. Real SP-16 CPU load and playback still need a unit test.

#### Default Detail (0%)

| Preset | Original | Pass 1 | Pass 2 | Saved vs pass 1 | Saved vs original |
| --- | ---: | ---: | ---: | ---: | ---: |
| Eleven Bands | 66,678 | 57,655 | 50,980 | 11.6% | 23.5% |
| Clockwork | 68,302 | 58,551 | 51,194 | 12.6% | 25.1% |
| Future 16 | 91,062 | 80,330 | 71,292 | 11.2% | 21.7% |
| Fixed Robot | 39,525 | 36,118 | 32,954 | 8.8% | 16.6% |
| Planet Rock | 22,299 | 18,952 | 18,068 | 4.7% | 19.0% |
| Orbital | 66,676 | 57,652 | 50,977 | 11.6% | 23.5% |
| Modular Choir | 108,107 | 88,152 | 71,018 | 19.4% | 34.3% |
| Night Express | 121,540 | 99,416 | 84,391 | 15.1% | 30.6% |
| Unit One | 40,297 | 36,891 | 33,727 | 8.6% | 16.3% |
| Short Circuit | 29,011 | 25,664 | 23,916 | 6.8% | 17.6% |
| Classic 16 | 69,415 | 61,236 | 53,882 | 12.0% | 22.4% |
| Shortwave 77 | 73,097 | 65,346 | 59,746 | 8.6% | 18.3% |
| Deep Oracle | 69,435 | 61,256 | 54,302 | 11.3% | 21.8% |
| Whisper Line | 68,894 | 60,591 | 54,927 | 9.3% | 20.3% |
| Tape Choir | 68,894 | 60,591 | 54,927 | 9.3% | 20.3% |
| Arcade Robot | 70,810 | 63,061 | 57,460 | 8.9% | 18.9% |
| Track Carrier | 46,750 | 42,627 | 35,795 | 16.0% | 23.4% |
| Send Split | 46,952 | 42,433 | 35,785 | 15.7% | 23.8% |
| Chorale 5 | 87,866 | 72,889 | 61,154 | 16.1% | 30.4% |
| Low Circuit | 76,788 | 68,609 | 60,789 | 11.4% | 20.8% |
| Copper Choir | 95,225 | 80,249 | 68,034 | 15.2% | 28.6% |
| Glass Choir | 98,831 | 83,338 | 70,694 | 15.2% | 28.5% |
| Satellite | 105,308 | 86,100 | 75,529 | 12.3% | 28.3% |
| Servo | 47,426 | 44,019 | 39,991 | 9.2% | 15.7% |
| Crystal Choir | 121,575 | 99,450 | 84,430 | 15.1% | 30.6% |
| **Bank average** | 72,030 | 62,047 | 54,238 | **12.58%** | **24.70%** |

#### Detail at 75%

| Preset | Original | Pass 1 | Pass 2 | Saved vs pass 1 | Saved vs original |
| --- | ---: | ---: | ---: | ---: | ---: |
| Eleven Bands | 69,402 | 60,427 | 52,468 | 13.2% | 24.4% |
| Clockwork | 70,698 | 60,987 | 52,510 | 13.9% | 25.7% |
| Future 16 | 95,333 | 84,798 | 74,188 | 12.5% | 22.2% |
| Fixed Robot | 39,523 | 36,117 | 32,953 | 8.8% | 16.6% |
| Planet Rock | 22,299 | 18,952 | 18,068 | 4.7% | 19.0% |
| Orbital | 69,396 | 60,421 | 52,461 | 13.2% | 24.4% |
| Modular Choir | 110,491 | 90,576 | 72,320 | 20.2% | 34.5% |
| Night Express | 127,356 | 105,943 | 89,855 | 15.2% | 29.4% |
| Unit One | 40,297 | 36,891 | 33,727 | 8.6% | 16.3% |
| Short Circuit | 29,011 | 25,664 | 23,916 | 6.8% | 17.6% |
| Classic 16 | 71,206 | 63,027 | 55,673 | 11.7% | 21.8% |
| Shortwave 77 | 74,888 | 67,137 | 61,537 | 8.3% | 17.8% |
| Deep Oracle | 71,218 | 63,039 | 56,085 | 11.0% | 21.2% |
| Whisper Line | 70,666 | 62,363 | 56,699 | 9.1% | 19.8% |
| Tape Choir | 70,666 | 62,363 | 56,699 | 9.1% | 19.8% |
| Arcade Robot | 72,591 | 64,842 | 59,241 | 8.6% | 18.4% |
| Track Carrier | 48,522 | 44,399 | 37,567 | 15.4% | 22.6% |
| Send Split | 48,681 | 44,162 | 37,514 | 15.1% | 22.9% |
| Chorale 5 | 89,644 | 74,667 | 62,932 | 15.7% | 29.8% |
| Low Circuit | 78,576 | 70,396 | 62,577 | 11.1% | 20.4% |
| Copper Choir | 97,004 | 82,028 | 69,813 | 14.9% | 28.0% |
| Glass Choir | 102,254 | 86,825 | 73,005 | 15.9% | 28.6% |
| Satellite | 109,967 | 91,087 | 79,068 | 13.2% | 28.1% |
| Servo | 47,424 | 44,018 | 39,990 | 9.2% | 15.7% |
| Crystal Choir | 127,451 | 106,039 | 89,954 | 15.2% | 29.4% |
| **Bank average** | 74,183 | 64,287 | 56,033 | **12.84%** | **24.47%** |

#### Automation and cache checks

Pass 2 used fewer instructions on all 24,960 timed callbacks across 156 workload and stack combinations. All 85 original SP-16 stereo references matched. The Crystal Choir peak during note and Shift changes at 75% Detail was 539,203 → 189,159 → 173,060 across the original, pass 1 and pass 2 builds. With unchanged Mix events on every sample, the pass 1 and pass 2 peaks were 175,089 → 164,948.

The pairs below compare pass 1 with pass 2 using the same invocation, guest plug-in path and stack layout. Both binaries mapped at the same guest address. The L1 model has separate 32 KiB four-way caches with 32-byte lines. After 96 warm-ups, it tracks 80 more calls and reports the next one. Distinct data lines fell in every pair and modeled data misses never rose. The two automation sweeps had more instruction misses. All five steady workloads had zero instruction misses on the measured callback in pass 2. Hardware scheduling, prefetch and other tracks are outside the model.

| Case | Stack | Instructions | Distinct data lines | L1 data misses | L1 instruction misses | Peak over next 64 calls |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Classic 16 0% sweep | long | 207,601 → 200,355 | 290 → 284 | 0 → 0 | 3 → 15 | 260,823 → 253,467 |
| Classic 16 0% sweep | short | 207,601 → 200,355 | 288 → 283 | 0 → 0 | 3 → 15 | 260,823 → 253,467 |
| Copper Choir 75% | long | 82,094 → 69,883 | 282 → 279 | 0 → 0 | 10 → 0 | 82,349 → 70,138 |
| Copper Choir 75% | short | 82,094 → 69,883 | 282 → 279 | 1 → 0 | 10 → 0 | 82,349 → 70,138 |
| Crystal Choir 75% sweep | long | 166,841 → 150,955 | 411 → 404 | 2 → 1 | 54 → 65 | 189,020 → 172,921 |
| Crystal Choir 75% sweep | short | 166,841 → 150,955 | 412 → 405 | 0 → 0 | 54 → 65 | 189,020 → 172,921 |
| Crystal Choir 75% | long | 105,927 → 89,836 | 374 → 371 | 0 → 0 | 24 → 0 | 106,582 → 90,492 |
| Crystal Choir 75% | short | 105,927 → 89,836 | 377 → 374 | 0 → 0 | 24 → 0 | 106,582 → 90,492 |
| Glass Choir 0% | long | 83,374 → 70,723 | 282 → 280 | 0 → 0 | 47 → 0 | 83,561 → 70,931 |
| Glass Choir 0% | short | 83,374 → 70,723 | 279 → 278 | 0 → 0 | 47 → 0 | 83,561 → 70,931 |
| Modular Choir 75% | long | 90,584 → 72,298 | 277 → 271 | 0 → 0 | 25 → 0 | 90,602 → 72,428 |
| Modular Choir 75% | short | 90,584 → 72,298 | 280 → 273 | 0 → 0 | 25 → 0 | 90,602 → 72,428 |
| Eleven Bands 0% | long | 57,646 → 50,966 | 239 → 234 | 0 → 0 | 0 → 0 | 57,709 → 51,071 |
| Eleven Bands 0% | short | 57,646 → 50,966 | 236 → 231 | 0 → 0 | 0 → 0 | 57,709 → 51,071 |

| ARM binary | SHA-256 |
| --- | --- |
| Original 0.4.5 | `47a24da9427e5d8782c6efb2723b62135aa148ca25d9bab4f47f6c1459863e70` |
| Pass 1 | `198895067009526a2a810406153a6cec6dd04ddf1ee85787716edd148787f107` |
| Pass 2 | `73701b837bfab938097bfbd0b1fb0fb82fa6dec57c64bdbc8a4a0f113b405686` |

The tests cover the difference in Retro decay, the timing of the first two delay returns, state conversion, stereo fold-down, independent voice pitch and formants, and operation across varying host block sizes. Physical SP-16 timing and microphone playback remain unverified.

## Licence

The plug-in code is MIT licensed. The Barlow glyphs use the SIL Open Font License 1.1.
`release-docs/LICENSES.txt` carries both licences and the notices for the CLAP 1.2 headers, the `sixteen/screen`
headers (technopop and the freesp16 contributors) and the sp16plugins template's font and canvas helpers. The
carrier voice follows the oscillator and filter approach of hdslave Kerf (MIT, same author), now a four-pole
ladder low-pass with brightness shelves.
