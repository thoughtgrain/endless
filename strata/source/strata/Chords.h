#pragma once

// Chord tables and voicing.
//
// Each chord lists six tones in semitones above the note you play. The order
// is deliberate: the first N tones are the best N-note voicing of that chord,
// so the VOICES knob always gives you something musical, not just a truncated
// list. For example, the 7th chords put the 7th before the 5th, so 3 voices
// gives a jazz "shell" voicing (root, 3rd, 7th).
//
// Two kinds of chord:
//   Parallel (the first 14): tones are fixed semitones. The chord keeps its
//     shape on every note, like a chord memory or a parallel harmonizer.
//   In-key ("Key ..."): tones are *scale steps* in the detected key (see
//     KeyDetector.h). The chord quality follows the key, so in C major a C
//     gets C-E-G, a D gets D-F-A, a B gets B-D-F. Same ordering rule: the
//     first N steps are the best N-note voicing.

#include <cstdint>

namespace strata
{

constexpr int kMaxVoices = 6;
constexpr int kMinVoices = 2;

// Highest / lowest shift any voice is allowed after inversion. Two octaves up
// is about where a splice shifter stops sounding like an instrument.
constexpr int kMaxShift = 24;
constexpr int kMinShift = -12;

struct ChordDef
{
    const char* name;
    int8_t tones[kMaxVoices]; // semitones, or scale steps when inKey
    bool inKey = false;
};

constexpr ChordDef kChords[] = {
    { "Power", { 0, 7, 12, 19, 24, -12 } },
    { "Major", { 0, 4, 7, 12, 16, 19 } },
    { "Minor", { 0, 3, 7, 12, 15, 19 } },
    { "Sus2", { 0, 2, 7, 12, 14, 19 } },
    { "Sus4", { 0, 5, 7, 12, 17, 19 } },
    { "Add9", { 0, 4, 7, 14, 12, 19 } },
    { "Dom7", { 0, 4, 10, 7, 12, 16 } },
    { "Maj7", { 0, 4, 11, 7, 12, 16 } },
    { "Min7", { 0, 3, 10, 7, 12, 15 } },
    { "Min9", { 0, 3, 10, 14, 7, 12 } },
    { "Min7b5", { 0, 3, 6, 10, 12, 15 } },
    { "Dim7", { 0, 3, 6, 9, 12, 15 } },
    { "Aug", { 0, 4, 8, 12, 16, 20 } },
    { "Quartal", { 0, 5, 10, 15, 20, -7 } },
    // In-key: scale steps above the played degree (7 steps = 1 octave).
    { "Key Triad", { 0, 2, 4, 7, 9, 11 }, true },
    { "Key 7th", { 0, 2, 6, 4, 7, 9 }, true },  // shell first: root, 3rd, 7th
    { "Key 9th", { 0, 2, 6, 8, 4, 7 }, true },  // root, 3rd, 7th, 9th
    { "Key Sus2", { 0, 1, 4, 7, 8, 11 }, true },
    { "Key Sus4", { 0, 3, 4, 7, 10, 11 }, true },
    { "Key 4ths", { 0, 3, 6, 9, 12, 15 }, true }, // stacked diatonic 4ths
};

constexpr int kChordCount = static_cast<int>(sizeof(kChords) / sizeof(kChords[0]));

struct Voicing
{
    int count = 3;
    int8_t semis[kMaxVoices] = {}; // ascending, lowest first
};

// Major scale in semitones. The minor keys share these note sets (A minor is
// C major's notes), and in-key chords only depend on the note set, so twelve
// major scales cover every major and natural-minor key.
constexpr int kMajorScale[7] = { 0, 2, 4, 5, 7, 9, 11 };

// Semitone offsets for an in-key chord on `notePc`, in the major key whose
// tonic is `keyTonicPc`. A note outside the key borrows the shape of the
// scale degree just below it, so the chord slides with you through a
// chromatic passing note instead of jumping somewhere odd.
inline void inKeyTones(int chordIdx, int keyTonicPc, int notePc, int out[kMaxVoices])
{
    const int rel = ((notePc - keyTonicPc) % 12 + 12) % 12;
    int degree = 0;
    for (int d = 0; d < 7; ++d)
    {
        if (kMajorScale[d] <= rel)
        {
            degree = d;
        }
    }
    const int degreeSemis = kMajorScale[degree];
    for (int i = 0; i < kMaxVoices; ++i)
    {
        const int step = degree + kChords[chordIdx].tones[i];
        const int semis = 12 * (step / 7) + kMajorScale[step % 7];
        out[i] = semis - degreeSemis;
    }
}

// Build a voicing: take the first `count` tones of the chord, sort them, then
// apply `inversion` by repeatedly lifting the lowest tone an octave. If the
// lifted tone would land on a note that's already there (6-voice chords
// contain octave doublings), it keeps going up so no voice is wasted on a
// unison. Finally drop the whole chord by octaves if anything went above
// kMaxShift.
inline Voicing buildVoicingFromTones(const int (&tones)[kMaxVoices], int count, int inversion)
{
    Voicing v;
    count = count < kMinVoices ? kMinVoices : (count > kMaxVoices ? kMaxVoices : count);
    v.count = count;

    int t[kMaxVoices];
    for (int i = 0; i < count; ++i)
    {
        t[i] = tones[i];
    }

    auto sortAsc = [&]() {
        for (int i = 1; i < count; ++i)
        {
            const int key = t[i];
            int j = i - 1;
            while (j >= 0 && t[j] > key)
            {
                t[j + 1] = t[j];
                --j;
            }
            t[j + 1] = key;
        }
    };

    sortAsc();
    const int inv = inversion < 0 ? 0 : inversion % count;
    auto taken = [&](int value) {
        for (int i = 1; i < count; ++i)
        {
            if (t[i] == value)
            {
                return true;
            }
        }
        return false;
    };
    for (int k = 0; k < inv; ++k)
    {
        t[0] += 12;
        while (taken(t[0]))
        {
            t[0] += 12;
        }
        sortAsc();
    }
    while (t[count - 1] > kMaxShift && t[0] - 12 >= kMinShift)
    {
        for (int i = 0; i < count; ++i)
        {
            t[i] -= 12;
        }
    }
    // Fold anything still out of range back in by octaves, then move any
    // remaining duplicate (only possible on doubling-heavy chords like a
    // 6-voice power chord) to the nearest free octave inside the range.
    for (int i = 0; i < count; ++i)
    {
        while (t[i] > kMaxShift)
        {
            t[i] -= 12;
        }
        while (t[i] < kMinShift)
        {
            t[i] += 12;
        }
    }
    auto usedElsewhere = [&](int idx, int value) {
        for (int i = 0; i < count; ++i)
        {
            if (i != idx && t[i] == value)
            {
                return true;
            }
        }
        return false;
    };
    for (int i = 0; i < count; ++i)
    {
        if (!usedElsewhere(i, t[i]))
        {
            continue;
        }
        for (int step = 12; step <= kMaxShift - kMinShift; step += 12)
        {
            if (t[i] - step >= kMinShift && !usedElsewhere(i, t[i] - step))
            {
                t[i] -= step;
                break;
            }
            if (t[i] + step <= kMaxShift && !usedElsewhere(i, t[i] + step))
            {
                t[i] += step;
                break;
            }
        }
    }
    sortAsc();
    for (int i = 0; i < count; ++i)
    {
        v.semis[i] = static_cast<int8_t>(t[i]);
    }
    return v;
}

inline int clampChord(int chordIdx)
{
    return chordIdx < 0 ? 0 : (chordIdx >= kChordCount ? kChordCount - 1 : chordIdx);
}

// Parallel chord: fixed semitones.
inline Voicing buildVoicing(int chordIdx, int count, int inversion)
{
    chordIdx = clampChord(chordIdx);
    int tones[kMaxVoices];
    for (int i = 0; i < kMaxVoices; ++i)
    {
        tones[i] = kChords[chordIdx].tones[i];
    }
    return buildVoicingFromTones(tones, count, inversion);
}

// In-key chord on a specific note in a specific key.
inline Voicing buildInKeyVoicing(int chordIdx, int keyTonicPc, int notePc, int count, int inversion)
{
    int tones[kMaxVoices];
    inKeyTones(clampChord(chordIdx), keyTonicPc, notePc, tones);
    return buildVoicingFromTones(tones, count, inversion);
}

} // namespace strata
