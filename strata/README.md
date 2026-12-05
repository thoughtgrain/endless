# Strata

Strata is a chord generator for the Polyend Endless. Play one note into it and it builds a 2 to 6 note chord on top of that note: you pick the chord, the inversion and how many voices, strum it down or up, and loosen the timing so it doesn't sound like a machine. Holding the footswitch freezes the chord into a pad you can play over.

I tuned it for synth and bass synth. It tracks the pitch you play down to about 37 Hz, and that tracking is what keeps the pitch shifting clean on low notes.

There are two kinds of chord on the CHORD knob:

- **Parallel** (the first 14): the chord keeps its shape on every note, like a chord memory. Major stays major wherever you play.
- **In-key** (the last 6): Strata works out what key you're playing in, and the chord follows it. In C major, a C gets C–E–G, a D gets D–F–A, a B gets B–D–F. That's the mix of major, minor and diminished chords that belongs to the key.

Feed it one note at a time. A chord going *into* it can't be tracked, and the shifted copies will sound smeared.

## Controls

There are two pages of three knobs. **Press** the footswitch to flip between them.

| | Left knob | Mid knob | Right knob |
|---|---|---|---|
| **Page A** (LED blue) | **CHORD**: 14 parallel + 6 in-key chord types, stepped | **INVERSION**: root position up to the highest inversion the voice count allows | **STRUM**: noon is off. Clockwise down-strums (low voice first), counter-clockwise up-strums (high voice first). Up to 70 ms between voices |
| **Page B** (LED green) | **VOICES**: 2 to 6 | **OFFSET**: per-note humanising, see below | **MIX**: dry to chord. Default is 100 % chord |

**Hold** the footswitch to freeze the chord. Hold again to release it.

### Knob catch

After a page flip, the physical knobs are almost never sitting where the other page's settings were left. So a knob doesn't do anything until you turn it to (or past) its stored value; then it picks up from there. Nothing jumps when you flip pages. It's the same idea as soft takeover on MIDI controllers.

### The LED

Colour shows the page and brightness shows whether signal is coming in.

| State | No signal | Signal |
|---|---|---|
| Page A | dim blue | blue |
| Page A, in-key chord, no key found yet | dim cyan | light blue |
| Page B | dark lime | light green |
| Frozen, page A | magenta | magenta |
| Frozen, page B | light yellow | light yellow |
| Key found or changed | 0.4 s white flash | 0.4 s white flash |

## Chords

Each chord lists its tones in a deliberate order: the first *N* tones are the best *N*-note voicing, so the VOICES knob always gives you something musical rather than a chopped-off list. The 7th chords, for example, put the 7th ahead of the 5th, so 3 voices gives a jazz shell voicing (root, 3rd, 7th).

| Chord | Tones (semitones above the note you play, in voice order) |
|---|---|
| Power | 0, 7, 12, 19, 24, -12 |
| Major | 0, 4, 7, 12, 16, 19 |
| Minor | 0, 3, 7, 12, 15, 19 |
| Sus2 | 0, 2, 7, 12, 14, 19 |
| Sus4 | 0, 5, 7, 12, 17, 19 |
| Add9 | 0, 4, 7, 14, 12, 19 |
| Dom7 | 0, 4, 10, 7, 12, 16 |
| Maj7 | 0, 4, 11, 7, 12, 16 |
| Min7 | 0, 3, 10, 7, 12, 15 |
| Min9 | 0, 3, 10, 14, 7, 12 |
| Min7b5 | 0, 3, 6, 10, 12, 15 |
| Dim7 | 0, 3, 6, 9, 12, 15 |
| Aug | 0, 4, 8, 12, 16, 20 |
| Quartal | 0, 5, 10, 15, 20, -7 |

In-key chords are written in **scale steps** rather than semitones (7 steps = one octave), and they're converted to semitones per note using the detected key:

| Chord | Scale steps, in voice order | In C major, on C / D / G / B |
|---|---|---|
| Key Triad | 0, 2, 4, 7, 9, 11 | C maj / D min / G maj / B dim |
| Key 7th | 0, 2, 6, 4, 7, 9 | Cmaj7 / Dm7 / G7 / Bm7b5 (3 voices = shell: root, 3rd, 7th) |
| Key 9th | 0, 2, 6, 8, 4, 7 | root, 3rd, 7th, 9th first |
| Key Sus2 | 0, 1, 4, 7, 8, 11 | |
| Key Sus4 | 0, 3, 4, 7, 10, 11 | |
| Key 4ths | 0, 3, 6, 9, 12, 15 | stacked fourths from the scale |

A note outside the key (a chromatic passing note) borrows the chord shape of the scale note just below it, so the chord slides along with you instead of jumping somewhere odd.

**Inversions** lift the lowest voice an octave, once per step. On 6-voice chords that already contain octave doublings, a lifted note would sometimes land on a note that's already there. When that happens it keeps going up an octave, so no voice is wasted on a unison. If anything ends up above +24 semitones, the whole chord drops an octave, and every voice stays between -12 and +24. The test bench checks all 14 chords × 2–6 voices × every inversion for both.

To hear the inversion change against the bass, keep MIX at 100 %. With dry signal mixed in, your original note always sits under the chord, which partly cancels out an inversion.

## Key detection

Detection runs all the time, whichever chord is selected. It needs no extra pitch analysis, because the pitch tracker already knows which note you're playing.

1. **Note.** Each pitch frame (every 10.7 ms) becomes a MIDI note number. There's 0.65 semitones of hysteresis, so vibrato or a slightly detuned synth doesn't flicker between two notes.
2. **Evidence.** Each voiced frame adds its time to a 12-bin pitch-class tally (how long you've played C, C#, ... B). The tally fades with an 8 s time constant, so long notes count more than passing ones, and an old key fades out.
3. **Scoring.** Ten times a second, the tally is correlated with the 24 Krumhansl-Kessler major and minor key profiles. A minor key votes for its relative major's notes, because in-key chords only depend on the set of seven notes: A minor and C major give identical chords, and so do D Dorian and C major. That leaves 12 candidates, which also removes the hardest ambiguity (major vs relative minor) from the problem.
4. **Guards.**
   - A key that leaves out notes you've actually played is penalised.
   - It won't lock until there's 1.5 s of playing with at least 4 distinct notes.
   - At least 80 % of what you played has to fit inside the winning key, so chromatic noodling never locks.
   - Once locked, it only moves when another key wins clearly for 1.5 s straight.

Until a key is found, an in-key chord treats the note you're playing as the tonic, so Key Triad acts like a plain major triad. The LED shows light blue / dim cyan while it's listening.

What the tests measured (notes fed straight to the detector):

| Material | Detected | Locked after |
|---|---|---|
| C major scale melody | C | 2.0 s |
| G major riff | G | 2.0 s |
| A minor line | C (same notes) | 2.0 s |
| Eb major arpeggios | Eb | 2.0 s |
| D Dorian vamp | C (same notes) | 2.0 s |
| C major pentatonic | G (C, F and G all contain it; any is right) | 2.0 s |
| All 12 notes evenly | stays unlocked | |
| C major with a chromatic passing note every 8 notes | C, never moved | |
| 12 s of C major, then E major | follows to E after 9.2 s of E | |

Through the whole engine, with real audio: a 6 s C major melody, then a held D, with Key Triad. The key was detected as C from the audio. The D got F and A, with F# 41.6 dB down, and the wrong 3rd never won at the note change.

**What it costs.** Processing is negligible: a 12-bin update per pitch frame and a 24 × 12 correlation ten times a second. The real costs are musical:

- **Settling time.** It needs about 2 s of playing to lock.
- **Following a key change.** It takes about 9 s to follow a real key change.
- **Note changes.** On each new note, the chord shape changes as soon as the tracker recognises the note, with a 12 ms glide.

## Strum and offset

**STRUM** delays each voice by a fixed step in pitch order. Clockwise from noon is a down-strum (low voice first) and counter-clockwise is an up-strum (high voice first). The knob curve is squared, so the first part of the travel gives fine control over short flams. At full travel it's 70 ms per voice, which spreads a 4-voice chord across about 210 ms. Because it's a delay rather than a gate, each voice plays your note's real attack, and the higher voices ring on a little after you let go, like strings would.

**OFFSET** re-rolls three small random values for each voice on every new note:

- a timing offset of up to 25 ms
- a detune of up to ±12 cents
- a level drop of up to 3 dB

At low settings it just keeps the chord from sounding quantised. Turned up, it's loose and chorusy. A "new note" is either a fresh attack (fast envelope rising well above the slow one) or a pitch change of more than 0.6 semitones on a legato line, so slurred synth lines get humanised too.

Both strum and offset only change a voice's delay when that voice starts a new grain. A change slides in behind a crossfade instead of clicking.

## Freeze

While nothing's frozen, the last ~680 ms of chord output is continuously captured in stereo. Holding the footswitch freezes that capture: five 200 ms grains with random start points loop through it, overlapping four deep. The random starts stop it sounding like a tape loop, and the long windows keep it smooth. The pad fades in over 40 ms. While it's frozen, the live path switches to your dry signal, so you play a melody over the held chord. Releasing fades the pad out over 500 ms, and capture resumes once it's gone.

The freeze test plays a chord, freezes it, then stops the input. The pad holds at -15.7 dB against the live chord's -13.7 dB, and after release the output is completely silent.

## How the pitch shifting works

Each voice is a two-grain delay-line pitch shifter reading from one shared mono buffer. Sweeping a read tap's delay by `a` samples per sample plays the input at ratio `1 - a`. The tap eventually has to jump back (a splice), so two overlapping grains with smooth windows hide each jump.

By itself that technique sounds warbly, and on synths it sounds awful, because the two grains being crossfaded are at unrelated points in the waveform. Strata fixes this with pitch-synchronous splicing:

- **A YIN pitch tracker** runs on the input at 12 kHz (4× decimated), covering 37.5 Hz to 1.2 kHz. It produces a new estimate every 10.7 ms. Its work is spread evenly across samples (three lags per decimated sample), so there's no CPU spike that could overrun a small audio block.
- **The two overlapping grains are always exactly span/2 apart.** I snap span/2 to a whole number of input periods, so the crossfade is always between two in-phase copies of the waveform.

This half-span detail is the bug I hit first. Snapping the *whole* span to the period is the obvious move, but an odd multiple puts the overlap exactly half a cycle out of phase. At 110 Hz +4 that cancelled the tone and dragged the pitch 115 cents sharp.

Measured with a sine in and one voice:

| Input | Shift | Pitch error | Splice noise, pitch-synchronous | Splice noise, fixed grain |
|---|---|---|---|---|
| 55 Hz | +7 | -0.1 cents | -77.7 dB | -2.8 dB |
| 55 Hz | -12 | 0.0 | -100 dB | +2.8 dB |
| 110 Hz | +4 | +0.1 | -68.6 dB | -27.7 dB |
| 110 Hz | +19 | -2.2 | -56.1 dB | -10.5 dB |
| 220 Hz | +24 | -0.4 | -64.5 dB | -37.0 dB |
| 440 Hz | -5 | +0.1 | -74.4 dB | -5.6 dB |

("Splice noise" is energy outside the shifted tone, relative to the tone.)

**Latency.** A shifted voice reads somewhere between its base delay and base + span behind the input. Since aligned splices are clean, I use the smallest aligned span, two input cycles, so a voice lags by about one cycle on average: ~9 ms at 110 Hz, ~24 ms at 41 Hz. The unshifted root voice has no lag at all. With strum off, all four voices of a 4-voice major chord on 110 Hz land within 7 ms of each other.

The pitch tracker compares the **newest** 21 ms of audio against older copies of itself. My first version anchored on the oldest part of its 48 ms frame, so it couldn't recognise a new note until 48 ms in. Until it locks, splices can't be phase-aligned and shifted voices smear. That delayed the octave voice by 46 ms. Anchoring on the newest audio brought that down to 18 ms.

Unpitched input (noise, a chord, silence) falls back to plain 20 ms fixed splices.

## Signal flow

```
in (L+R)/2 ─► RingBuffer ─┬─► voice 0 ─┐
     │                    ├─► voice 1 ─┤  each voice: pitch shift + its own delay
     │                    ├─►   ...   ─┼─► (strum + offset), level, stereo pan
     │                    └─► voice 5 ─┘                │
     ├─► PitchTracker ─── period for splice alignment, legato note changes,
     │                    note number ─► KeyDetector (in-key chords)
     └─► onset detector ─ new note → re-roll offsets    ▼
out = dry·cos(mix) + chord·sin(mix) + freeze pad ──► peak limiter ──► out
```

Voices are spread across the stereo field (low left, high right, 70 % width), equal-power panned and scaled by 0.9 / √voices. A peak limiter at -1 dBFS with a soft safety ceiling keeps the output inside the range the SDK accepts.

## What I'd check on the hardware

- **Press vs hold.** As with Minty, the SDK doesn't say whether a hold fires a press first. If a hold arrives within 1.2 s of a press, I undo that press's page flip. Tweak `kHoldUndoWindow` in `PatchImpl.cpp` if needed.
- **CPU.** Six voices, two grains each, Hermite interpolation, plus the pitch tracker. On my desktop it runs about 100× realtime, compared with Minty's 150×. The ring buffer lives in the Endless working buffer, which the SDK notes is slower external memory. I haven't measured it on the device; if it struggles, VOICES set lower is the first thing to try.
- **Polyphonic input.** It isn't designed for that (see the note at the top).
- **Key detection tuning.** If you play slow, sparse lines, it may take longer than 2 s to lock. The thresholds are all constants at the bottom of `KeyDetector.h`.

## Build

```sh
make TOOLCHAIN=arm-none-eabi-   # → build/strata_<timestamp>.endl
make host-test                   # desktop test bench + WAV renders in build/host/
```

The firmware is 31 KB with about 9.8 KB of static state, uses 392 bytes of stack in the audio callback, and makes no heap allocations. It uses 393 KB of the Endless working buffer: the 32k-sample input ring plus two 32k-sample freeze channels.

## Files

```
source/PatchImpl.cpp           Endless glue: knob pages, footswitch, LED
source/strata/StrataEngine.h   The full chain, host-independent
source/strata/ShifterVoice.h   Pitch-synchronous two-grain shifter (one per voice)
source/strata/PitchTracker.h   YIN at 12 kHz, spread evenly across samples
source/strata/Chords.h         Chord tables (parallel + in-key), voicing + inversion builder
source/strata/KeyDetector.h    Key detection: pitch-class tally, Krumhansl-Kessler profiles, hysteresis
source/strata/KnobPages.h      Two pages of three knobs with catch, stepped knobs with hysteresis
source/strata/Freeze.h         Granular pad freeze
source/strata/RingBuffer.h     Shared input history with Hermite reads
source/strata/DspMath.h        Shared helpers
test/host_render.cpp           Tracker, shifter, voicings, key detection, in-key engine test, knobs, strum, freeze, abuse, renders
```
