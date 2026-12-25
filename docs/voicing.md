# Zilla voicing notes

Use this page when changing the sound or reviewing a new preset. Start with one dry phrase at a fixed input level. Listen at matched loudness and then check the raw output peaks. A brighter or louder patch can mask a lost consonant.

The targets below say what each voice should sound like. Centre frequencies, pitch and time settings are tuning decisions. None of these voices has been matched against a physical unit.

## Pitch bend

The DriftOS touch strip in PITCH mode and a MIDI pitch wheel bend the notes on a Zilla PLUGIN track. Classic 16, Future, Intergalactic and Clockwork bend their built-in carrier chords. Droid bends its lead and Daft bends the shifted voice or harmony. A MIDI wheel uses ±2 semitones. CLAP tuning values are in semitones, and DriftOS sends ±2. The wheel settles in about 3 ms independently of Glide.

## Daft · live pitch shifting

The target is an intimate, keyboard-shaped solo vocal. The keys give the pitches. The singer supplies the vowel, articulation and dynamics. Glide softens the steps between pitches.

Zilla locates recurring pulses in the voice and blends neighbouring cycles as the singer changes vowel shape. Two overlapping windows per note keep their timing when a new pitch estimate arrives. The detector can follow weaker pulses once it has a steady pitch. A bounded gain adjustment reduces level changes caused by shifting the voice while preserving the singer’s dynamics. High, unpitched consonants pass through once for the whole chord.

Glide sets how fast a continuing voice changes notes. Shift changes how much of each vowel cycle fits inside a window. With Glide at zero, jump up an octave while holding a vowel. The new note should start immediately without a short squeak.

Try Hold in the middle of a vowel. Keep playing the pads while you change the sound at the mic, then let go of Hold. Zilla blends the frozen cycle back into the live input over 3 ms. It finishes that blend before freezing again. Try the same move on an S sound to check the fade on unpitched consonants.

**After Hours** starts with A3, 20 ms Glide, −0.9 semitone Shift, +0.8 dB Tone, 22% Drive, zero Width and full wet Mix. For the solo line, sing close to the mic at a fairly steady pitch and play a connected melody near your register. Leave the dry monitor off. Try the same line with a third above it for a harmony. Check that the sung vowels hold their notes through vibrato, the S sounds stay clear and the first pad stays in tune when the second joins. Large shifts and breathy or layered inputs can still sound uneven.

## 0.4.5 listening checks

For a reference check start with Detail at zero. Use the same voice clip, note automation and starting phase on each build. Compare the unscaled stereo samples before matching playback levels. The two Future choir presets differ only in Future voice. Glass and Crystal also work with edited chords or external carriers.

For a second pass set Detail to 75%. It compares the current envelope in each speech band to a 24 ms average. The biggest lift goes to newly forming vowels. A held vowel settles back toward the bank’s sustained balance. The bass and top noise bands receive less emphasis. Classic 16 shapes the gain before synthesis. The other vocoder banks shape their targets before the attack and release stage. Test a quiet phrase followed by a loud one, stops between words, Hold and a mono fold.

The modular octave has a little more independent motion with Detail. Crystal mixes a second harmonic spectrum into its detuned oscillator and lets the ensemble spread during vowels. The stereo processing stays out of the mono sum. Droid has its own treatment, with smoother pulses and less direct treble when the unvoiced path opens. Planet and Circuit bypass the control.

## Retro · Intergalactic

**Target.** The words should land like short hits. Keep one hard saw audible under the vowels. The front of a T or S should cut through the beat and the spaces should fall quiet. A chord or a constant shushing layer loses the point of this patch.

**Layout.** Eleven filters sit at 100, 225, 330, 470, 700, 1030, 1500, 2200, 3300, 4700 and 9000 Hz. An internal saw, compression, a gate and a voiced/unvoiced detector that can substitute noise for the carrier complete the rack.

**Zilla.** Load **Eleven Bands** for the starting sound or **Orbital** for a slightly lower, harder attack. At centred Spread with Tolerance at zero each of those frequencies has its own matching analysis and synthesis filters. The voice path rides the analysis level, favours the vocal midrange and substitutes one filtered noise source on fricatives. Gate has no carrier offset. Use Buzz to check the saw in isolation. The defaults are A2, a single voice and zero Width. Try short, evenly stressed words. Check that a held vowel stays pitched and the noise dies between words.

**0.4.0 tuning.** Keep the rack dry and close. The unvoiced noise enters before the synthesis bank. The detector now needs less high-frequency energy to stay open than to start. Listen for one continuous S without a saw flickering through it. The compressor lets a little more of the first attack through. The asymmetric input stage runs at double the sample rate. A second, gentle asymmetry on the low part of the rack output adds even harmonics before the rumble filter. The direct consonant bypasses that stage.

**Across Retro.** Tolerance varies the rack and modular analysis and synthesis frequencies independently by up to 7.5% at maximum. It also changes band levels and envelope speeds by small, repeatable amounts. Try zero, then 30%, on the same held note. The upper chord notes drift differently. Classic 16 keeps its original filter layout and gets a little more body from the built-in oscillator. The input asymmetry and oscillator motion apply to the internal voice. The component variation also works with an external carrier.

## Retro · Clockwork

**Target.** An electronic choir. Tone should move through a chord as the mouth changes shape. Listen for rounded sustained vowels, a low foundation and an upper register that sings through the gaps. Preserve the pitch of the chord as Shift moves.

**Layout.** Ten follower and amplifier pairs: a low and a high end filter around eight middle channels. A bright pitched carrier drives them, and the unvoiced articulation has a path of its own.

**Zilla.** The **Clockwork** preset matches the Eleven Bands controls except for Mode, making a change of robot a direct listening test. The eight middle bands sit at 250, 350, 500, 700, 1000, 1400, 2000 and 2800 Hz at centred Spread. Our low and high ends turn over at 180 and 3900 Hz. In 0.4.0 the upper octave has an independent oscillator per note at 42% amplitude. Its tiny tuning offset changes slowly. Listen to the beating on a long vowel and watch for a clean end to the word. The vowel channels release slowly while the high channel closes sooner. Use **Modular Choir** for five-note movement, or feed a sustained string or brass chord to the carrier input. Check the tail after one short vowel against the rack setting. Keep Classic 16 available for old sessions.

## Future

**Target.** Smooth breakbeat phrasing. Aim for a bright, stable chord with a soft leading edge and consonants that stay on the beat. Upper vowels should move across the image while bass stays centred. Play syncopated sevenths and ninths with short slides.

**Layout.** Sixteen digital channels, a high-pass path for consonants, and a pan position for each channel above the lowest three, followed by a stereo ensemble.

**Glass Choir** preserves the 0.3.1 single oscillator per note, brighter carrier shelves, quick envelopes, consonant tracking, output saturation and two moving stereo taps. Its presence should stay up front. Listen for the short release on each word.

**Crystal Choir** preserves the sound called Glass Choir in 0.4.0. **Future 16** and **Night Express** also use Crystal. The main oscillator stays steady. In 0.4.0 a quieter, slightly detuned wavetable follows each active note with a prominent octave and a few bell-like overtones. Both pass through the same voice filter. This second oscillator stays out of external carriers.

Each channel measures power, attenuates leakage from neighbouring channels and feeds a broader synthesis band. A second, slower envelope in the vowel range keeps a little of the last mouth shape through a gap. It follows the next chord immediately. The higher bands close more quickly. The direct high-pass path has its own response to S and T sounds. Try short releases for broken rhythms and longer ones for a singing line.

Width brings in the pan pattern and two pairs of moving taps. The later pair moves twice as fast. A low-pass filter softens the ensemble and the taps have no feedback. The lowest three bands have no spectral pan. Verify that the wide patch folds back to the same centre and that a fast repeated word remains intelligible. The filter positions and the pan map are our own.

## Robo · Droid

**Target.** The flat, close-up talking robot. A question and an answer should come out on the same note while the speaker's vowels and breath remain distinct. Formant sweeps should make the speaker sound larger or smaller without moving that note.

**Zilla.** **Fixed Robot** holds A2. **Unit One** starts at C3. The plug-in estimates a 14th-order vocal tract and excites it with a fixed pulse train. The pulse has a short decay and the tract has its own synthesis clock. Unpredictable speech and split highs restore consonants. Check Note against two different input pitches, then change Shift by an octave. Keep the musical period fixed.

## Robo · Lex

**Target.** A tight delay with feedback on a spoken voice. Keep the original cadence and pitch movement. Each syllable should excite a short metallic ring. Repeated words must remain separate. A held vowel should have an audible resonant pitch without a distinct slap echo.

**Planet Rock** starts at 6.8 ms with 89% positive feedback. The ideal comb spacing is about 147 Hz before loop filtering. The Planet voice emphasizes the first reflection and leaves a little immediate speech in front. Keep the 0.3.0 performance as the reference for this patch.

**Short Circuit** uses the 0.2.0 performance from *Six new sounds* as its listening reference. The Circuit voice puts more direct speech in front of the 7.06 ms delay and takes the edge off each return. It uses 85.4% feedback and 115 Hz and 4.25 kHz filter corners. Preserve the phrasing and the quieter ring through the final syllable. The 4.85 ms, 83% version from 0.3.0 can be recalled by selecting Planet and dialing in those two settings on Short Circuit.

Slide Delay to tune the metal. Raise Return for a longer decay. Hold loops a single period. Check the first two returns with an impulse and listen for a quiet end to the tail. No carrier synth or pitch correction is needed.
