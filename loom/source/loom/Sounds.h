#pragma once

// The eight sounds on the SOUND knob, and how the knob morphs between them.
//
// Every sound is the same voice with different settings: a 2-op FM pair and a
// virtual-analog pair (two detuned saw/pulse oscillators), blended by vaMix,
// through one resonant lowpass with its own envelope, plus a short noise
// burst for hammer and pick attacks. Turning SOUND interpolates every number
// between the two nearest sounds, so the knob is a continuous morph rather
// than a preset switch.
//
// Each sound also has a *role*, and each role writes its own part over one
// shared groove and chord progression (see Sequencer.h): bass grooves on the
// kick positions, keys comp in between, pluck arpeggiates, bells ring out a
// few long notes, the pad holds chords, the lead sings a melody. Switching
// sound switches the part, but the key, chords and groove carry straight on,
// so the new part fits with what came before.
//
// CHARACTER picks one of eight variants of the current sound. Variant 0 is
// the sound as designed; 1-7 are procedurally generated, deliberately far
// apart (FM-led, analog-led, hybrid; different ratios, filters, envelopes),
// but each stays inside its role's envelope class so a bass stays punchy and
// a pad stays slow.

#include "DspMath.h"

namespace loom
{

enum class Role : int
{
    kBass = 0,  // groove on the kick positions: roots, octaves, fifths, approach notes
    kArp = 1,   // arpeggiates the chord over two octaves
    kKeys = 2,  // comping: chord stabs between the bass hits
    kBells = 3, // a few long, high notes per bar
    kPad = 4,   // long held chords
    kLead = 5,  // stepwise melody, chord tones on the beats
    kCount = 6,
};

constexpr const char* kRoleNames[static_cast<int>(Role::kCount)] = { "bass", "arp", "keys", "bells", "pad", "lead" };

struct SoundParams
{
    // Oscillators
    float vaMix;      // 0 = pure FM, 1 = pure virtual analog
    float vaShape;    // 0 = saw, 1 = pulse
    float pulseWidth; // 0.5 = square
    float vaDetune;   // cents between the two VA oscillators
    float fmRatio;    // modulator : carrier frequency ratio
    float fmIndex;    // peak modulation index (radians)
    float fmDecay;    // index envelope decay, seconds
    float fmSustain;  // index sustain, fraction of peak
    float noise;      // attack noise burst level
    float noiseDecay; // seconds

    // Filter (applies to both oscillator families)
    float cutoffHz;
    float resonance;  // 0..1
    float filterEnv;  // octaves of envelope sweep
    float filterDecay;
    float keyTrack;   // 0..1, how much cutoff follows the note

    // Amplitude envelope
    float attack, decay, sustain, release;

    // Register and space
    float octave;     // added to the sequence's middle register, in octaves
    float space;      // tempo-synced delay send
    float gain;       // level-matching trim

    Role role;
};

constexpr int kSoundCount = 8;

// clang-format off
constexpr SoundParams kSounds[kSoundCount] = {
    // vaMix shape  pw    det   ratio  index decay sus   noise nDec   cutoff res   fEnv fDec  kTrk  att    dec   sus   rel   oct    space gain  role
    { 0.95f, 0.35f, 0.5f, 4.0f, 1.0f,  0.4f, 0.20f, 0.0f, 0.00f, 0.01f, 180.0f, 0.25f, 3.2f, 0.25f, 0.3f, 0.002f, 0.6f, 0.7f, 0.08f, -2.0f, 0.00f, 1.19f, Role::kBass },  // Sub Bass
    { 0.10f, 0.0f,  0.5f, 0.0f, 1.0f,  3.2f, 0.18f, 0.2f, 0.05f, 0.01f, 2400.0f, 0.1f, 1.0f, 0.20f, 0.5f, 0.001f, 0.5f, 0.5f, 0.06f, -2.0f, 0.00f, 1.00f, Role::kBass },  // FM Bass
    { 0.90f, 0.0f,  0.5f, 7.0f, 2.0f,  0.6f, 0.10f, 0.0f, 0.10f, 0.01f, 400.0f, 0.45f, 4.5f, 0.12f, 0.6f, 0.001f, 0.25f, 0.0f, 0.15f, 0.0f, 0.22f, 2.81f, Role::kArp },    // Pluck
    { 0.05f, 0.0f,  0.5f, 0.0f, 1.0f,  2.2f, 0.45f, 0.15f, 0.04f, 0.01f, 6000.0f, 0.0f, 0.5f, 0.6f, 0.4f, 0.002f, 1.6f, 0.0f, 0.35f, 0.0f, 0.18f, 0.75f, Role::kKeys },  // E.Piano
    { 0.20f, 0.0f,  0.5f, 3.0f, 1.003f, 1.8f, 0.30f, 0.1f, 0.25f, 0.012f, 3200.0f, 0.0f, 1.8f, 0.7f, 0.5f, 0.001f, 2.4f, 0.0f, 0.45f, 0.0f, 0.12f, 0.72f, Role::kKeys },  // Piano
    { 0.00f, 0.0f,  0.5f, 0.0f, 3.5f,  2.8f, 0.9f,  0.0f, 0.03f, 0.005f, 9000.0f, 0.0f, 0.0f, 1.0f, 0.3f, 0.001f, 2.8f, 0.0f, 1.20f, 1.0f, 0.30f, 0.49f, Role::kBells }, // Bell
    { 0.85f, 0.15f, 0.5f, 12.0f, 2.0f, 0.5f, 2.0f,  0.6f, 0.00f, 0.01f, 900.0f, 0.2f, 1.2f, 1.8f, 0.3f, 0.60f,  1.5f, 0.8f, 1.60f, 0.0f, 0.30f, 1.11f, Role::kPad },   // Pad
    { 0.80f, 0.6f,  0.35f, 6.0f, 1.0f, 1.0f, 0.3f,  0.3f, 0.02f, 0.01f, 1600.0f, 0.5f, 1.5f, 0.35f, 0.5f, 0.004f, 0.4f, 0.75f, 0.18f, 0.0f, 0.25f, 0.92f, Role::kLead },  // Lead
};
// clang-format on

constexpr const char* kSoundNames[kSoundCount] = { "Sub Bass", "FM Bass", "Pluck", "E.Piano",
                                                   "Piano",    "Bell",    "Pad",   "Lead" };

// Blend every parameter of two sounds. Frequencies and times blend
// geometrically so the middle sounds halfway. The FM ratio doesn't blend:
// in-between ratios are inharmonic and sweep audibly, so it switches at the
// midpoint (and a sounding note keeps the ratio it started with).
inline SoundParams blendParams(const SoundParams& a, const SoundParams& b, float t)
{
    auto mix = [t](float x, float y) { return x + (y - x) * t; };
    auto gmix = [t](float x, float y) { return x * std::exp2(t * std::log2(y / x)); };
    SoundParams p;
    p.vaMix = mix(a.vaMix, b.vaMix);
    p.vaShape = mix(a.vaShape, b.vaShape);
    p.pulseWidth = mix(a.pulseWidth, b.pulseWidth);
    p.vaDetune = mix(a.vaDetune, b.vaDetune);
    p.fmRatio = t < 0.5f ? a.fmRatio : b.fmRatio;
    p.fmIndex = mix(a.fmIndex, b.fmIndex);
    p.fmDecay = gmix(a.fmDecay, b.fmDecay);
    p.fmSustain = mix(a.fmSustain, b.fmSustain);
    p.noise = mix(a.noise, b.noise);
    p.noiseDecay = gmix(a.noiseDecay, b.noiseDecay);
    p.cutoffHz = gmix(a.cutoffHz, b.cutoffHz);
    p.resonance = mix(a.resonance, b.resonance);
    p.filterEnv = mix(a.filterEnv, b.filterEnv);
    p.filterDecay = gmix(a.filterDecay, b.filterDecay);
    p.keyTrack = mix(a.keyTrack, b.keyTrack);
    p.attack = gmix(a.attack, b.attack);
    p.decay = gmix(a.decay, b.decay);
    p.sustain = mix(a.sustain, b.sustain);
    p.release = gmix(a.release, b.release);
    p.octave = mix(a.octave, b.octave);
    p.space = mix(a.space, b.space);
    p.gain = gmix(a.gain, b.gain);
    p.role = t < 0.5f ? a.role : b.role;
    return p;
}

// SOUND knob (0..1) to a blend of two neighbouring sounds. Each sound owns a
// flat "plateau" in the middle of its slot so it's easy to land exactly on
// it; the morph happens in the gaps between plateaus.
inline SoundParams characterVariant(int soundIdx, int variant);

inline SoundParams morphSound(float knob, int* nearestOut = nullptr, int variant = 0, float variantNext = 0.0f)
{
    const float pos = clampf(knob, 0.0f, 1.0f) * static_cast<float>(kSoundCount - 1);
    const int i0 = static_cast<int>(pos) < kSoundCount - 1 ? static_cast<int>(pos) : kSoundCount - 2;
    float t = pos - static_cast<float>(i0);
    // Plateau: the first and last 25 % of each gap snap to the sound.
    t = clampf((t - 0.25f) / 0.5f, 0.0f, 1.0f);
    t = t * t * (3.0f - 2.0f * t);

    // Each neighbour at the current CHARACTER (itself a blend of two variants).
    auto atCharacter = [variant, variantNext](int idx) {
        const SoundParams v0 = characterVariant(idx, variant);
        if (variantNext <= 0.0f || variant >= 7)
        {
            return v0;
        }
        const SoundParams v1 = characterVariant(idx, variant + 1);
        return blendParams(v0, v1, variantNext);
    };
    const SoundParams a = atCharacter(i0);
    const SoundParams b = atCharacter(i0 + 1);
    SoundParams p = blendParams(a, b, t);

    const int nearest = t < 0.5f ? i0 : i0 + 1;
    if (nearestOut)
    {
        *nearestOut = nearest;
    }
    return p;
}

constexpr int kCharacterCount = 8;

// Variant `variant` (0..7) of sound `soundIdx`. 0 is the sound as designed;
// the rest come from a fixed seed per sound and variant, so a position on
// the CHARACTER knob always gives the same sound.
inline SoundParams characterVariant(int soundIdx, int variant)
{
    SoundParams p = kSounds[soundIdx];
    if (variant <= 0)
    {
        return p;
    }
    Noise rng;
    rng.state = 0x2545F491u * static_cast<uint32_t>(soundIdx * 16 + variant) + 0x9E3779B9u;
    auto r = [&rng]() { return 0.5f + 0.5f * rng.next(); };
    auto span = [&r](float lo, float hi) { return lo + (hi - lo) * r(); };
    auto gspan = [&r](float lo, float hi) { return lo * std::exp2(r() * std::log2(hi / lo)); };

    // Engine family: variants are spread across FM-led, analog-led and
    // hybrid, so neighbouring CHARACTER positions sound genuinely different.
    switch (variant % 3)
    {
        case 0: p.vaMix = span(0.0f, 0.1f); break;   // FM-led
        case 1: p.vaMix = span(0.85f, 1.0f); break;  // analog-led
        default: p.vaMix = span(0.35f, 0.65f); break; // hybrid
    }

    // FM: harmonic ratios for pitched parts, inharmonic ones for bells.
    static constexpr float kHarmonic[] = { 0.5f, 1.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f };
    static constexpr float kInharmonic[] = { 1.41f, 2.76f, 3.5f, 4.2f, 5.19f };
    if (p.role == Role::kBells)
    {
        p.fmRatio = kInharmonic[static_cast<int>(r() * 4.999f)];
    }
    else
    {
        p.fmRatio = kHarmonic[static_cast<int>(r() * 7.999f)];
    }
    p.fmIndex = 0.3f + 4.5f * r() * r();
    p.fmDecay = gspan(0.06f, 2.0f);
    p.fmSustain = span(0.0f, 0.6f);

    // Analog: saw to pulse, width, detune.
    p.vaShape = r();
    p.pulseWidth = span(0.15f, 0.5f);
    p.vaDetune = span(0.0f, 22.0f);
    p.noise = r() < 0.3f ? span(0.05f, 0.3f) : 0.0f;
    p.noiseDecay = gspan(0.004f, 0.03f);

    // Filter.
    p.cutoffHz = gspan(150.0f, 6000.0f);
    p.resonance = span(0.0f, 0.75f);
    p.filterEnv = span(0.0f, 5.0f);
    p.filterDecay = gspan(0.05f, 1.5f);
    p.keyTrack = span(0.2f, 0.8f);

    // Cutoff floor per role, so a variant can't filter its own register away
    // (a bell at 1 kHz behind a 150 Hz lowpass is just quiet, not a sound).
    static constexpr float kCutoffFloor[static_cast<int>(Role::kCount)] = { 120.0f, 300.0f, 600.0f, 1500.0f, 300.0f, 400.0f };
    p.cutoffHz = std::fmax(p.cutoffHz, kCutoffFloor[static_cast<int>(p.role)]);

    // Envelope class stays with the role, so the part still works.
    switch (p.role)
    {
        case Role::kBass:
            p.attack = gspan(0.001f, 0.006f);
            p.decay = gspan(0.1f, 0.8f);
            p.sustain = span(0.0f, 0.8f);
            p.release = gspan(0.03f, 0.15f);
            p.octave = r() < 0.75f ? -2.0f : -1.0f;
            p.vaDetune *= 0.35f; // wide detune smears a bass
            p.space = 0.0f;
            break;
        case Role::kArp:
            p.attack = gspan(0.001f, 0.004f);
            p.decay = gspan(0.1f, 0.5f);
            p.sustain = span(0.0f, 0.2f);
            p.release = gspan(0.08f, 0.3f);
            p.space = span(0.15f, 0.35f);
            break;
        case Role::kKeys:
            p.attack = gspan(0.001f, 0.006f);
            p.decay = gspan(0.8f, 3.0f);
            p.sustain = span(0.0f, 0.3f);
            p.release = gspan(0.2f, 0.6f);
            p.space = span(0.05f, 0.25f);
            break;
        case Role::kBells:
            p.attack = 0.001f;
            p.decay = gspan(1.5f, 4.0f);
            p.sustain = 0.0f;
            p.release = gspan(0.8f, 2.0f);
            p.space = span(0.2f, 0.4f);
            break;
        case Role::kPad:
            p.attack = gspan(0.2f, 1.2f);
            p.decay = gspan(1.0f, 2.0f);
            p.sustain = span(0.6f, 0.9f);
            p.release = gspan(0.8f, 2.5f);
            p.filterEnv *= 0.4f; // pads breathe, they don't zap
            p.space = span(0.2f, 0.4f);
            break;
        case Role::kLead:
        case Role::kCount:
            p.attack = gspan(0.002f, 0.03f);
            p.decay = gspan(0.2f, 0.8f);
            p.sustain = span(0.5f, 0.9f);
            p.release = gspan(0.1f, 0.3f);
            p.space = span(0.15f, 0.35f);
            break;
    }
    // Loudness is evened out by the engine's slow auto-level, so variants
    // keep the base sound's gain here.
    return p;
}

} // namespace loom
