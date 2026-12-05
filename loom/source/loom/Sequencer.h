#pragma once

// Loom's generative sequencer.
//
// Shared by every sound (this is what makes parts fit together):
//   key       12 roots x major / natural minor; changes wait for the bar line
//   chords    a 4-bar diatonic progression from a small library
//   groove    a kick-style pattern of strong positions, from five templates
//
// Then each role writes its own part on top of that:
//   bass   hits on the groove's kick positions: roots, octaves, fifths, ghost
//          notes, and an approach note into each chord change. Short and
//          punchy, like a drummer's kick.
//   keys   comps *between* the bass hits: chord stabs plus a moving top note.
//   arp    up / down / up-down / zig-zag / fixed shuffle through the chord
//          over two octaves; 8ths first, 16ths as density rises.
//   bells  two or three long, high notes per bar.
//   pad    long held chords (whole bar, or two bars when sparse), with an
//          optional suspension that resolves halfway, voice-led between chords.
//   lead   a melody: stepwise through the scale, chord tones on the beats,
//          a breath at the end of every second bar.
//
// DENSITY is a threshold on each part's step weights, so turning it adds
// notes in a stable order instead of re-rolling the rhythm.
// EVOLVE re-rolls a few details per bar across all parts, and may change the
// progression at the end of each 4-bar cycle.
// requestRegenerate() rebuilds the groove, every part and the progression at
// the next bar line.
//
// None of the parts use random numbers while playing (only at generation and
// at bar ends), so which sound is selected never changes what the others
// would have played.

#include "DspMath.h"
#include "Sounds.h"

namespace loom
{

struct NoteEvent
{
    float midi;
    float velocity;
    int lengthSteps;
};

class Sequencer
{
  public:
    static constexpr int kSteps = 16;
    static constexpr int kBarsPerCycle = 4;
    static constexpr int kKeyCount = 24; // 12 roots x {major, minor}
    static constexpr int kMaxNotes = 4;

    void reset(uint32_t seed)
    {
        rng.state = seed | 1u;
        stepIdx = 0;
        bar = 0;
        keyIdx = pendingKey;
        progIdx = 0;
        regenPending = false;
        generations = 0;
        generateAll();
    }

    void setKey(int k) { pendingKey = k < 0 ? 0 : (k >= kKeyCount ? kKeyCount - 1 : k); }
    void setEvolve(float e) { evolve = clampf(e, 0.0f, 1.0f); }
    void setDensity(float d) { density = clampf(d, 0.0f, 1.0f); }
    void requestRegenerate() { regenPending = true; }
    bool regeneratePending() const { return regenPending; }
    uint32_t generation() const { return generations; }

    int keyRoot() const { return keyIdx % 12; }
    bool keyIsMinor() const { return keyIdx >= 12; }
    int stepInBar() const { return stepIdx; }
    int chordDegree() const { return progression()[bar % kBarsPerCycle]; }

    // Pitch classes of the current chord (root, 3rd, 5th, 7th).
    int chordPitchClass(int tone) const { return pc(chordDegree() + 2 * tone); }
    // The step and chord of the notes step() just returned (step() advances
    // the position afterwards, so tests need these to check what was played).
    int renderedStep() const { return lastStep; }
    int renderedBar() const { return lastBar; }
    int renderedChordPitchClass(int tone) const { return pc(lastChord + 2 * tone); }
    int renderedNextChordRootPc() const { return pc(lastNextChord); }
    bool renderedStepIsKick() const { return lastWasKick; }

    // Highest note any part can produce for a sound register (the arp and
    // bells reach two octaves above the register's root; the root itself
    // sits at most at F4 = 65).
    static int highestNote(float registerOct) { return 65 + static_cast<int>(std::lround(registerOct)) * 12 + 24; }

    bool inKey(int midi) const
    {
        const int rel = ((midi - keyRoot()) % 12 + 12) % 12;
        for (int s : scale())
        {
            if (s == rel)
            {
                return true;
            }
        }
        return false;
    }

    // Advance one sixteenth; writes the notes to start into `out`.
    int step(Role role, float registerOct, NoteEvent (&out)[kMaxNotes])
    {
        if (stepIdx == 0)
        {
            onBarStart();
        }
        lastStep = stepIdx;
        lastBar = bar;
        lastChord = chordDegree();
        lastNextChord = progression()[(bar + 1) % kBarsPerCycle];
        lastWasKick = groove[stepIdx].kick;

        const int reg = static_cast<int>(std::lround(registerOct)) * 12;
        int n = 0;
        switch (role)
        {
            case Role::kBass: n = renderBass(reg, out); break;
            case Role::kArp: n = renderArp(reg, out); break;
            case Role::kKeys: n = renderKeys(reg, out); break;
            case Role::kBells: n = renderBells(reg, out); break;
            case Role::kPad: n = renderPad(reg, out); break;
            case Role::kLead:
            case Role::kCount: n = renderLead(reg, out); break;
        }

        if (++stepIdx >= kSteps)
        {
            stepIdx = 0;
            onBarEnd();
            ++bar;
        }
        return n;
    }

  private:
    // ---------------------------------------------------------------- data
    struct GrooveStep
    {
        bool kick;    // part of the groove template
        float weight; // bass plays when weight < threshold
    };
    struct BassStep
    {
        int8_t choice; // 0 root, 1 octave up, 2 fifth
        int8_t length;
        bool approachFromAbove;
    };
    struct CompStep
    {
        float weight;
        bool fullChord;
        int8_t topTone; // for single notes: chord tone index
        int8_t length;
    };
    struct BellStep
    {
        float weight;
        int8_t tone; // 0 root+8va, 1 third, 2 fifth, 4 ninth
        int8_t length;
    };
    struct LeadStep
    {
        float weight;
        int8_t move; // scale steps from the previous note (off-beats)
        int8_t length;
        float velocity;
    };

    static constexpr int kMajor[7] = { 0, 2, 4, 5, 7, 9, 11 };
    static constexpr int kMinor[7] = { 0, 2, 3, 5, 7, 8, 10 };
    static constexpr int kMajorProgs[6][4] = { { 0, 4, 5, 3 }, { 0, 5, 3, 4 }, { 1, 4, 0, 0 },
                                               { 5, 3, 0, 4 }, { 0, 3, 0, 4 }, { 0, 2, 3, 4 } };
    static constexpr int kMinorProgs[6][4] = { { 0, 5, 2, 6 }, { 0, 3, 4, 0 }, { 0, 6, 5, 6 },
                                               { 0, 5, 3, 4 }, { 5, 6, 0, 0 }, { 0, 3, 6, 2 } };
    // Kick positions for the five groove templates.
    static constexpr int kGrooves[5][5] = {
        { 0, 4, 8, 12, -1 },  // four on the floor
        { 0, 6, 8, 14, -1 },  // push into beats 3 and 1
        { 0, 3, 6, 10, 13 },  // syncopated 3-3-4-3-3
        { 0, 7, 10, -1, -1 }, // half-time
        { 0, 2, 8, 11, -1 },  // broken
    };

    const int (&scale() const)[7] { return keyIsMinor() ? kMinor : kMajor; }
    const int (&progression() const)[4] { return keyIsMinor() ? kMinorProgs[progIdx] : kMajorProgs[progIdx]; }

    int degreeSemis(int degree) const
    {
        const int oct = degree >= 0 ? degree / 7 : -((6 - degree) / 7);
        return 12 * oct + scale()[degree - 7 * oct];
    }
    int pc(int degree) const { return ((keyRoot() + degreeSemis(degree)) % 12 + 12) % 12; }

    // The key's root placed between F#3 and F#4: the middle register.
    int baseMidi() const { return 54 + ((keyRoot() + 6) % 12); }
    int midiOf(int degree, int reg) const { return baseMidi() + reg + degreeSemis(degree); }
    static int fold(int m, int lo, int hi)
    {
        while (m > hi) m -= 12;
        while (m < lo) m += 12;
        return m;
    }

    float threshold() const { return 0.06f + 0.9f * density; }
    float rand01() { return 0.5f + 0.5f * rng.next(); }
    int randInt(int n)
    {
        const int r = static_cast<int>(rand01() * static_cast<float>(n));
        return r >= n ? n - 1 : r;
    }

    // ---------------------------------------------------------- generation
    bool isKick(int i) const
    {
        for (int k : kGrooves[grooveTemplate])
        {
            if (k == i)
            {
                return true;
            }
        }
        return false;
    }

    void genGrooveStep(int i)
    {
        GrooveStep& g = groove[i];
        g.kick = isKick(i);
        if (i == 0) g.weight = 0.0f;
        else if (g.kick) g.weight = 0.05f + 0.3f * rand01();
        else g.weight = (i % 2 == 0 ? 0.45f : 0.62f) + 0.4f * rand01();
    }
    void genBassStep(int i)
    {
        BassStep& b = bass[i];
        const float r = rand01();
        b.choice = static_cast<int8_t>(i == 0 || r < 0.5f ? 0 : (r < 0.72f ? 1 : 2));
        b.length = static_cast<int8_t>(i == 0 ? 2 + randInt(2) : (rand01() < 0.8f ? 1 : 2));
        b.approachFromAbove = rand01() < 0.3f;
    }
    void genCompStep(int i)
    {
        CompStep& c = comp[i];
        // Complement the groove: stabs avoid the kick positions.
        if (i == 0) c.weight = 0.12f;
        else if (isKick(i)) c.weight = 0.7f + 0.4f * rand01();
        else if (i % 2 == 0) c.weight = 0.1f + 0.4f * rand01();
        else c.weight = 0.4f + 0.5f * rand01();
        c.fullChord = i == 0 || rand01() < 0.65f;
        c.topTone = static_cast<int8_t>(1 + randInt(3));
        c.length = static_cast<int8_t>(1 + randInt(3));
    }
    float genArpWeight(int i)
    {
        // 8ths play first, 16ths fill in as density rises.
        return i == 0 ? 0.0f : (i % 2 == 0 ? 0.05f + 0.3f * rand01() : 0.45f + 0.5f * rand01());
    }
    void genBellStep(int i)
    {
        BellStep& b = bells[i];
        b.weight = 0.75f + 0.5f * rand01(); // mostly silent...
        const float t = rand01();
        b.tone = static_cast<int8_t>(t < 0.3f ? 2 : (t < 0.55f ? 1 : (t < 0.8f ? 0 : 4)));
        b.length = static_cast<int8_t>(6 + randInt(7));
    }
    void genBellHits()
    {
        // ...apart from two or three chosen positions. Beat 1 is fine, but
        // the others step off the kicks so bells answer the groove instead
        // of doubling the bass.
        auto offKick = [this](int i) {
            for (int tries = 0; tries < 4 && isKick(i); ++tries)
            {
                i = (i + 1) % kSteps;
            }
            return i;
        };
        bells[randInt(4) * 2].weight = 0.05f + 0.15f * rand01();
        bells[offKick(6 + randInt(5))].weight = 0.15f + 0.2f * rand01();
        bells[offKick(11 + randInt(4))].weight = 0.35f + 0.3f * rand01();
    }
    void genLeadStep(int i)
    {
        LeadStep& l = lead[i];
        // A singer, not a sequencer: fewer, longer notes, and more willing
        // than the arp to land on a syncopated 16th.
        if (i == 0) l.weight = 0.0f;
        else if (i % 4 == 0) l.weight = 0.1f + 0.35f * rand01();
        else if (i % 4 == 3) l.weight = 0.3f + 0.6f * rand01(); // the 16th before a beat: syncopation
        else l.weight = 0.45f + 0.55f * rand01();
        // Fill the space the groove leaves: the melody leans away from the
        // bass's kick positions (beat 1 aside), so the two interlock.
        if (i != 0 && isKick(i))
        {
            l.weight += 0.3f;
        }
        const float m = rand01();
        // Mostly steps, sometimes a skip, never a big leap.
        l.move = static_cast<int8_t>(m < 0.3f ? -1 : (m < 0.6f ? 1 : (m < 0.75f ? -2 : (m < 0.9f ? 2 : 0))));
        const float len = rand01();
        l.length = static_cast<int8_t>(len < 0.2f ? 1 : (len < 0.6f ? 2 : (len < 0.85f ? 3 : 4)));
        l.velocity = (i % 4 == 0 ? 0.85f : 0.62f) + 0.15f * rand01();
    }

    void generateAll()
    {
        grooveTemplate = randInt(5);
        for (int i = 0; i < kSteps; ++i)
        {
            genGrooveStep(i);
            genBassStep(i);
            genCompStep(i);
            genBellStep(i);
            genLeadStep(i);
            arpWeight[i] = genArpWeight(i);
        }
        genBellHits();
        arpOrder = randInt(5);
        for (int i = 0; i < 8; ++i)
        {
            arpShuffle[i] = static_cast<int8_t>(randInt(8));
        }
        padStyle = randInt(3);
        leadDegree = 7; // the root an octave up
        lastPad[0] = -1;
    }

    // ------------------------------------------------------------ bar logic
    void newProgression()
    {
        int next = randInt(6);
        if (next == progIdx)
        {
            next = (next + 1 + randInt(5)) % 6;
        }
        progIdx = next;
    }

    void onBarStart()
    {
        if (pendingKey != keyIdx)
        {
            const bool modeChanged = (pendingKey >= 12) != keyIsMinor();
            keyIdx = pendingKey;
            if (modeChanged)
            {
                progIdx = 0;
            }
        }
        if (regenPending)
        {
            regenPending = false;
            ++generations;
            newProgression();
            generateAll();
        }
        arpCount = 0;
    }

    void onBarEnd()
    {
        // About evolve^2 x 6 small changes per bar, spread across all parts.
        const float want = evolve * evolve * 6.0f;
        int mutations = static_cast<int>(want);
        if (rand01() < want - static_cast<float>(mutations))
        {
            ++mutations;
        }
        for (int m = 0; m < mutations; ++m)
        {
            const int i = 1 + randInt(kSteps - 1); // beat 1 stays put
            switch (randInt(7))
            {
                case 0: genGrooveStep(i); break;
                case 1: genBassStep(i); break;
                case 2: genCompStep(i); break;
                case 3: arpWeight[i] = genArpWeight(i); break;
                case 4: genBellStep(i); genBellHits(); break;
                case 5: genLeadStep(i); break;
                default:
                    if (rand01() < 0.5f) arpOrder = randInt(5);
                    else padStyle = randInt(3);
                    break;
            }
        }
        if (bar % kBarsPerCycle == kBarsPerCycle - 1 && rand01() < evolve * 0.5f)
        {
            newProgression();
        }
    }

    // -------------------------------------------------------------- parts
    int renderBass(int reg, NoteEvent (&out)[kMaxNotes]) const
    {
        const GrooveStep& g = groove[stepIdx];
        if (stepIdx != 0 && g.weight >= threshold())
        {
            return 0;
        }
        const BassStep& b = bass[stepIdx];
        const int root = chordDegree();
        const int nextRoot = progression()[(bar + 1) % kBarsPerCycle];
        const int lo = baseMidi() + reg - 5, hi = baseMidi() + reg + 6;

        int m;
        if (stepIdx >= 13 && nextRoot != root && !g.kick)
        {
            // Approach note: the scale step next to where the bass is going.
            const int target = fold(midiOf(nextRoot, reg), lo, hi);
            const int dir = b.approachFromAbove ? 1 : -1;
            m = target + (degreeSemis(nextRoot + dir) - degreeSemis(nextRoot));
        }
        else
        {
            const int rootMidi = fold(midiOf(root, reg), lo, hi);
            m = b.choice == 1 ? rootMidi + 12
                              : (b.choice == 2 ? fold(midiOf(root + 4, reg), rootMidi, rootMidi + 11) : rootMidi);
        }
        // Accents on the kicks, ghost notes in between: the drum feel.
        const float vel = stepIdx == 0 ? 1.0f : (g.kick ? 0.9f : 0.5f);
        out[0] = { static_cast<float>(m), vel, b.length };
        return 1;
    }

    int renderKeys(int reg, NoteEvent (&out)[kMaxNotes])
    {
        const CompStep& c = comp[stepIdx];
        if (c.weight >= threshold())
        {
            return 0;
        }
        const float vel = stepIdx == 0 ? 0.8f : 0.62f;
        if (c.fullChord)
        {
            return closeChord(density > 0.7f ? 4 : 3, reg, -1, vel, c.length, out);
        }
        const int m = fold(midiOf(chordDegree() + 2 * c.topTone, reg), baseMidi() + reg + 5, baseMidi() + reg + 19);
        out[0] = { static_cast<float>(m), vel, c.length };
        return 1;
    }

    int renderArp(int reg, NoteEvent (&out)[kMaxNotes])
    {
        if (arpWeight[stepIdx] >= threshold())
        {
            return 0;
        }
        // Chord tones over two octaves: triad (6 notes) or 7th chord (8).
        const int perOct = density > 0.6f ? 4 : 3;
        const int len = 2 * perOct;
        const int k = arpCount++;
        int idx;
        switch (arpOrder)
        {
            case 0: idx = k % len; break;                    // up
            case 1: idx = len - 1 - k % len; break;          // down
            case 2:                                          // up-down
            {
                const int p = k % (2 * len - 2);
                idx = p < len ? p : 2 * len - 2 - p;
                break;
            }
            case 3: idx = (k % 2 == 0) ? (k / 2) % len : len - 1 - (k / 2) % len; break; // zig-zag
            default: idx = arpShuffle[k % 8] % len; break;   // fixed shuffle
        }
        const int degree = chordDegree() + 2 * (idx % perOct) + 7 * (idx / perOct);
        const int m = fold(midiOf(degree, reg), baseMidi() + reg - 7, baseMidi() + reg + 24);
        out[0] = { static_cast<float>(m), k % perOct == 0 ? 0.85f : 0.65f, 1 };
        return 1;
    }

    int renderBells(int reg, NoteEvent (&out)[kMaxNotes]) const
    {
        const BellStep& b = bells[stepIdx];
        if (b.weight >= 0.25f + 0.75f * threshold())
        {
            return 0;
        }
        const int degree = chordDegree() + (b.tone == 4 ? 8 : 2 * b.tone) + (b.tone == 0 ? 7 : 0);
        const int m = fold(midiOf(degree, reg), baseMidi() + reg, baseMidi() + reg + 24);
        out[0] = { static_cast<float>(m), 0.7f, b.length };
        return 1;
    }

    int renderPad(int reg, NoteEvent (&out)[kMaxNotes])
    {
        const bool sparse = density < 0.25f;
        const int tones = density > 0.6f ? 4 : 3;
        if (stepIdx == 0)
        {
            if (sparse && bar % 2 == 1)
            {
                return 0; // two-bar chords when sparse
            }
            const int length = sparse ? 2 * kSteps : (padStyle == 0 ? kSteps : kSteps / 2);
            // Style 1 opens on a suspension (4th instead of 3rd), resolving at step 8.
            return closeChord(tones, reg, padStyle == 1 ? 1 : -1, 0.7f, length, out, true);
        }
        if (stepIdx == 8 && !sparse && padStyle != 0)
        {
            return closeChord(tones, reg, -1, 0.6f, kSteps / 2, out, true);
        }
        return 0;
    }

    int renderLead(int reg, NoteEvent (&out)[kMaxNotes])
    {
        const LeadStep& l = lead[stepIdx];
        // Breathe: leave the end of every second bar empty unless very dense.
        if (l.weight >= threshold() || (bar % 2 == 1 && stepIdx >= 12 && density < 0.85f))
        {
            return 0;
        }
        const int root = chordDegree();
        if (stepIdx % 4 == 0)
        {
            // On the beat: the chord tone nearest the last note.
            int best = leadDegree, bestDist = 99;
            for (int oct = -2; oct <= 3; ++oct)
            {
                for (int t = 0; t < 3; ++t)
                {
                    const int d = root + 2 * t + 7 * oct;
                    const int dist = std::abs(d - leadDegree);
                    if (dist < bestDist)
                    {
                        bestDist = dist;
                        best = d;
                    }
                }
            }
            leadDegree = best;
        }
        else
        {
            leadDegree += l.move;
        }
        // Keep the line inside its register by octaves.
        int m = midiOf(leadDegree, reg);
        const int lo = baseMidi() + reg - 5, hi = baseMidi() + reg + 22;
        while (m > hi)
        {
            leadDegree -= 7;
            m = midiOf(leadDegree, reg);
        }
        while (m < lo)
        {
            leadDegree += 7;
            m = midiOf(leadDegree, reg);
        }
        out[0] = { static_cast<float>(m), l.velocity, l.length };
        return 1;
    }

    // Chord voiced close around the register. `susTone`: replace that chord
    // tone index (1 = the 3rd) with the scale step above it (a sus4).
    // `voiceLead`: move each note to the octave nearest the previous chord's
    // notes, so pads glide between chords instead of jumping.
    int closeChord(int tones, int reg, int susTone, float vel, int length, NoteEvent (&out)[kMaxNotes],
                   bool voiceLead = false)
    {
        const int centre = baseMidi() + reg + 4;
        // A suspension wants a perfect 4th above the root. Where the scale
        // gives a tritone instead (the IV chord in major), use a sus2.
        const int root = chordDegree();
        const int susDegree = degreeSemis(root + 3) - degreeSemis(root) == 5 ? root + 3 : root + 1;
        for (int t = 0; t < tones; ++t)
        {
            const int degree = (t == susTone) ? susDegree : root + 2 * t;
            int m = fold(midiOf(degree, reg), centre - 6, centre + 6);
            if (voiceLead && lastPad[0] >= 0)
            {
                int best = m, bestDist = 99;
                for (int o = -12; o <= 12; o += 12)
                {
                    for (int p = 0; p < kMaxNotes && lastPad[p] >= 0; ++p)
                    {
                        const int dist = std::abs(m + o - lastPad[p]);
                        if (dist < bestDist && m + o >= centre - 9 && m + o <= centre + 12)
                        {
                            bestDist = dist;
                            best = m + o;
                        }
                    }
                }
                m = best;
            }
            out[t] = { static_cast<float>(m), vel, length };
        }
        if (voiceLead)
        {
            for (int p = 0; p < kMaxNotes; ++p)
            {
                lastPad[p] = p < tones ? static_cast<int>(out[p].midi) : -1;
            }
        }
        return tones;
    }

    // ------------------------------------------------------------- state
    GrooveStep groove[kSteps] = {};
    BassStep bass[kSteps] = {};
    CompStep comp[kSteps] = {};
    BellStep bells[kSteps] = {};
    LeadStep lead[kSteps] = {};
    float arpWeight[kSteps] = {};
    int8_t arpShuffle[8] = {};
    int grooveTemplate = 0, arpOrder = 0, padStyle = 0;
    int arpCount = 0;
    int leadDegree = 7;
    int lastPad[kMaxNotes] = { -1, -1, -1, -1 };

    Noise rng;
    int stepIdx = 0, bar = 0;
    int keyIdx = 0, pendingKey = 0, progIdx = 0;
    float evolve = 0.3f, density = 0.5f;
    bool regenPending = false;
    uint32_t generations = 0;
    int lastStep = 0, lastBar = 0, lastChord = 0, lastNextChord = 0;
    bool lastWasKick = false;
};

} // namespace loom
