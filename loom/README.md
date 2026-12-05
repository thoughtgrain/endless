# Loom

Loom is a generative synth for the Polyend Endless. It writes short, evolving, harmonic sequences and plays them with whichever sound you pick: sub bass, FM bass, pluck, e-piano, piano, bell, pad or lead. One knob morphs between all eight, from 2-op FM through to virtual analog. A second knob, CHARACTER, gives each sound eight radically different versions. A single footswitch press writes new patterns.

The Endless has no MIDI or note input, so Loom is its own sequencer. Whatever you plug into the pedal passes through dry, and Loom plays on top.

## The idea: one song, a different part per sound

The sequencer owns everything the parts share: the key, a four-bar chord progression, and a groove (a kick-style pattern of strong positions). Each kind of sound writes **its own part** on top of that:

| Part | Sounds | What it plays |
|---|---|---|
| **Bass** | Sub Bass, FM Bass | A drum-like groove on the kick positions: short, punchy roots, octaves and fifths, accented on the kicks with ghost notes in between, plus an approach note into each chord change |
| **Keys** | E.Piano, Piano | Comping *between* the bass hits: chord stabs, plus a moving top note |
| **Arp** | Pluck | Arpeggiates the chord over two octaves: up, down, up-down, zig-zag or a fixed shuffle. 8ths first, 16ths as density rises |
| **Bells** | Bell | Two or three long, high notes per bar, answering the groove rather than doubling it |
| **Pad** | Pad | Long held chords: whole bar, or two bars when sparse. Sometimes it opens on a suspension that resolves halfway. Voice-led from chord to chord |
| **Lead** | Lead | A melody: stepwise through the scale, chord tones on the beats, leaning away from the bass's kicks, with a breath every second bar |

So switching from piano to bass doesn't just change the tone. The piano's comping stops, a bass groove starts, and it's in the same key, on the same chords, at the same place in the bar. Run several Looms on the same settings, each on a different sound, and they play one arrangement. The demo has bass, piano, pluck and pad layered that way.

Measured on one seed (density 0.5, 8 bars):

| Part | Notes per bar | Average length (16ths) | On a kick position | Average leap (semitones) | Average pitch (MIDI) |
|---|---|---|---|---|---|
| bass | 4.1 | 1.3 | 100 % | 7.1 | 35 |
| arp | 10.1 | 1.0 | 33 % | 5.5 | 72 |
| keys | 8.1 | 1.9 | 0 % | 6.2 | 63 |
| bells | 3.1 | 9.0 | 0 % | 2.5 | 86 |
| pad | 1.1 | 16.0 | 0 % | 1.5 | 60 |
| lead | 4.6 | 2.4 | 57 % | 1.6 | 61 |

In that run, none of the 65 keys stabs landed on a bass hit. No two parts share most of their rhythm: the closest pair, bass and lead, overlap 56 %.

## Controls

There are two pages of three knobs. **Hold** the footswitch to flip pages. Knobs "catch" their stored value after a flip, so nothing jumps.

| | Left | Mid | Right |
|---|---|---|---|
| **Page A: sound** (LED blue) | **SOUND**: Sub Bass → FM Bass → Pluck → E.Piano → Piano → Bell → Pad → Lead. This also picks the part | **CHARACTER**: eight versions of the current sound (below) | **EVOLVE**: fully counter-clockwise is a fixed loop; turning up adds more mutation per bar |
| **Page B: song** (LED yellow) | **KEY**: 24 steps, C major … B major, then C minor … B minor | **DENSITY**: sparse to busy, for every part | **LEVEL**: synth volume (your input always passes through at unity) |

**Footswitch press:**

- **One press on its own** (no other press within 2 s before it or about 1.5 s after) **regenerates**. Every part, the groove and the chord progression are rewritten at the next bar line. The LED blinks magenta while it's waiting.
- **Two or more presses** are **tap tempo**. Up to the last four are averaged. A gap of over 2 s starts a fresh count. The range is 30–240 BPM, and the default is 100.
- **Hold** flips the page. If the Endless sends a press at the start of a hold, Loom takes that tap back and doesn't count it as a lone press.

**LED:** it blinks on every beat in the page colour, white on each bar's downbeat, and magenta while a regenerate is queued.

## CHARACTER

Each of the eight sounds has eight versions. Version 0 is the sound as designed. Versions 1–7 are generated from a fixed seed per sound, so a knob position always gives the same sound. They're deliberately far apart:

- **Engine family.** Versions rotate through FM-led, analog-led and hybrid blends.
- **FM.** The ratio is chosen from harmonic ratios (½, 1, 2, 3, 4, 5, 7), or from inharmonic ones for bells (1.41, 2.76, 3.5, 4.2, 5.19). The index runs 0.3–4.8, with a new index envelope.
- **Analog.** Saw ↔ pulse, pulse width, up to 22 cents of detune, an optional noise attack.
- **Filter.** Cutoff, resonance up to 0.75, envelope depth and decay, key tracking.

What stays fixed is the role's **envelope class** and register, so the part still works: a bass stays punchy and low, a pad stays slow, bells keep ringing. Each role also has a cutoff floor so a version can't filter its own register away. My first pass let bell versions put a 150 Hz lowpass in front of notes around 1 kHz.

Between versions, CHARACTER blends the neighbours, using the same plateau-and-morph knob behaviour as SOUND. The FM ratio never slides: in-between ratios are inharmonic and sweep audibly, so new notes take the nearer version's ratio, and a sounding note keeps the ratio it started with.

**Auto-level.** Versions differ a lot in loudness, so a slow, gated RMS follower sits on the synth bus. It only measures while notes are sounding, so density and rests don't push it around. It nudges the level toward the base sounds' level, within ±8 dB. Across each sound's eight versions, the loudest and quietest end up within 2 dB of each other for six of the eight sounds. The exceptions are Bell (2.2 dB) and FM Bass (5.3 dB).

## The sequencer

**Key and progression.** 12 roots, major or natural minor, each with six four-bar progressions built from the key's own scale degrees: I–V–vi–IV, I–vi–IV–V, ii–V–I–I, vi–IV–I–V and others for major, and i–VI–III–VII, i–iv–v–i and others for minor. A key change waits for the next bar line.

**Groove.** One of five kick templates: four on the floor, a push into beats 3 and 1, a syncopated 3-3-4-3-3, half-time, or a broken pattern. Bass plays on it, keys and bells avoid it, and the lead leans away from it. That's what makes the parts interlock rather than stack.

**Density** is a threshold on each part's step weights. The weights belong to the pattern, so turning DENSITY up adds notes in a stable order (beat 1, then strong positions, then 8ths, then 16ths) instead of rerolling the rhythm.

**Evolve** re-rolls about evolve² × 6 small details per bar, spread across every part: a bass note choice, a comp position, an arp direction, a melody step. At the end of each four-bar cycle there's a chance (up to 50 %) of a new progression. Every part evolves in the background, even the ones you're not hearing, so switching sounds lands on a part that has been evolving along with the song.

**Regenerate** rewrites everything at the next bar line: groove template, all six parts and the progression.

None of the parts use random numbers while playing; only at generation and at bar ends. So which sound you've selected never changes what the others would have played.

## The voice

```
carrier sine ◄── modulator sine × index envelope      (2-op FM)
saw/pulse A + saw/pulse B, detuned, PolyBLEP           (virtual analog)
        └──── vaMix blend ────┘ + noise burst (hammer / pick)
                    ▼
     resonant TPT lowpass: cutoff envelope, key tracking
                    ▼
              amp envelope × velocity
```

There are six voices. When all are busy, a new note takes over the quietest, oldest one, and that voice's last output fades out over about 1 ms so the takeover doesn't click. On high notes the FM index is scaled down to keep sidebands under about 16 kHz, and the VA oscillators use PolyBLEP. Aliasing at the highest note any part can play is -37 dB (Pluck), -42 dB (Lead) and -40 dB (E.Piano). A tempo-synced ping-pong delay (dotted eighth) adds space, with each sound having its own send.

## What the tests check

`make host-test`:

- **Tuning.** Every base sound at MIDI 33–81 is within its own deliberate VA detune, and the FM sounds are within 0.5 cents.
- **Theory.** Across every 5th key and all six parts (64 bars each, evolve and density at full):
  - 0 of 34,890 notes outside the key.
  - 0 of 5,090 bass notes off the chord's root or fifth, apart from 449 approach notes, all in key and leading into the next chord.
  - 0 of 2,160 pad notes off a chord tone or the suspension.
- **Roles.** Bass mostly on kicks and short; keys between the kicks; pad only long notes on the bar or half bar; lead stepwise; bells sparse and long. No two parts share most of their rhythm.
- **Evolve.** At 0, nothing changed in 28 bars. At 0.5, 116 of 448 step slots changed; at full, 192.
- **Density.** More density never means fewer notes, for every part.
- **Switching sound.** Piano for 6 bars, then Sub Bass: the chord root for each of the 16 bars is identical to a piano-only run, and all 60 bass notes after the switch are on the chords.
- **Key change.** Nothing changes until the bar line, then everything is in the new key.
- **Footswitch.**
  - A lone press waits for the bar line, then regenerates (the part changed in 9 of 16 steps).
  - Four presses 0.5 s apart give 120.0 BPM and no regeneration.
  - Press-then-hold flips the page and does nothing else.
- **CHARACTER.** All eight versions of each sound are distinct, and level-matched as above.
- **Voice steal.** The takeover jumps 0.008 between samples, against the waveform's own 0.021.
- **Abuse.** NaN and infinite input, knob slams, page flips, wild presses and missing working memory: the output stayed finite and under 0.89.

## Things to know

- **No MIDI, no clock in.** Tempo is tap only.
- **Regenerate needs a moment.** A lone press is only recognised once ~1.5 s pass with no second press, then it waits for the bar line. At 100 BPM that's 1.5–4 s from press to new patterns. The magenta LED shows it's queued.
- **CPU.** This is the heaviest of my patches. The worst case on my desktop runs about 45× realtime, roughly half Strata's speed. I haven't measured it on the Endless. If it struggles, try `kVoices` in `LoomEngine.h` (4 still covers the pad's chords).
- **Seed.** Power-up always starts from the same patterns. Press once to get new ones.

## Build

```sh
make TOOLCHAIN=arm-none-eabi-   # → build/loom_<timestamp>.endl
make host-test                   # desktop test bench + WAV renders in build/host/
```

The firmware is 35 KB with about 10.5 KB of static state (an 8 KB sine table included). It makes no heap allocations and has no double-precision maths, since the Cortex-M7's FPU is single precision only. It uses 1 MB of the Endless working buffer for the stereo delay.

## Files

```
source/PatchImpl.cpp        Endless glue: knob pages, footswitch, LED
source/loom/LoomEngine.h    Clock, press router (regenerate vs tap), voices, auto-level, delay, limiter
source/loom/Sequencer.h     Key, progressions, groove, the six parts, evolve, density, regenerate
source/loom/Sounds.h        The eight sounds, their roles, CHARACTER variants, the morph
source/loom/Voice.h         FM + VA voice, filter, envelopes, steal declick
source/loom/TapTempo.h      Tap tempo with hold cancel
source/loom/SpaceDelay.h    Tempo-synced ping-pong delay
source/loom/KnobPages.h     Two pages of three knobs with catch, stepped knobs
source/loom/DspMath.h       Shared helpers, sine table
test/host_render.cpp        All of the above checks, plus renders
```
