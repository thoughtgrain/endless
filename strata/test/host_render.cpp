// Host-side test bench for the Strata engine.
//   make host-test   (system g++, writes WAVs to build/host/)
//
// Checks: pitch tracker accuracy, shifter pitch accuracy and splice purity
// (with and without pitch-synchronous splicing), chord/inversion tables,
// knob catch + stepping, strum timing, freeze sustain/release, abuse safety,
// and renders a synth phrase through a set of chords for listening.

#include "../source/strata/StrataEngine.h"

#include <chrono>
#include <complex>
#include <cstdio>
#include <vector>

using namespace strata;

namespace
{
constexpr int kFs = 48000;
constexpr int kBlock = 32;
int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok)
    {
        ++failures;
        std::printf("  FAIL: %s\n", what);
    }
}

std::vector<float> memory(StrataEngine::kMemoryFloats);

// Engine with memory attached and all six values set. Page B values are
// reached the way a player would: flip, then sweep each knob across.
struct Rig
{
    StrataEngine e;

    Rig(float chord, float inv, float strum, float voices, float offset, float mix)
    {
        e.attachMemory(memory.data(), static_cast<int>(memory.size()));
        set(0, chord);
        set(1, inv);
        set(2, strum);
        e.flipPage();
        set(0, voices);
        set(1, offset);
        set(2, mix);
        e.flipPage();
        e.reset();
    }

    // Sweep the knob from both ends so it always catches, then land on v.
    void set(int knob, float v)
    {
        e.setKnob(knob, 0.0f);
        e.setKnob(knob, 1.0f);
        e.setKnob(knob, v);
    }

    void run(std::vector<float>& l, std::vector<float>& r)
    {
        for (size_t i = 0; i < l.size(); i += kBlock)
        {
            const int n = static_cast<int>(l.size() - i < kBlock ? l.size() - i : kBlock);
            e.process(&l[i], &r[i], n);
        }
    }
};

float knobForChord(const char* name)
{
    for (int i = 0; i < kChordCount; ++i)
    {
        if (std::string_view(kChords[i].name) == name)
        {
            return (static_cast<float>(i) + 0.5f) / static_cast<float>(kChordCount);
        }
    }
    return 0.0f;
}
float knobForVoices(int n) { return (static_cast<float>(n - kMinVoices) + 0.5f) / 5.0f; }
float knobForInversion(int inv, int count) { return (static_cast<float>(inv) + 0.5f) / static_cast<float>(count); }

float saw(double phase) { return static_cast<float>(2.0 * (phase - std::floor(phase)) - 1.0); }

void writeWav(const char* path, const std::vector<float>& l, const std::vector<float>& r)
{
    FILE* f = std::fopen(path, "wb");
    if (!f)
    {
        return;
    }
    const uint32_t frames = static_cast<uint32_t>(l.size()), bytes = frames * 4;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36 + bytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(2); u32(kFs); u32(kFs * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f);
    u32(bytes);
    for (uint32_t i = 0; i < frames; ++i)
    {
        int16_t s[2] = { static_cast<int16_t>(clampf(l[i], -1.0f, 1.0f) * 32767.0f),
                         static_cast<int16_t>(clampf(r[i], -1.0f, 1.0f) * 32767.0f) };
        std::fwrite(s, 2, 2, f);
    }
    std::fclose(f);
}

// Peak frequency + share of energy outside +/-2 bins of it (splice "dirt").
struct Spectrum
{
    float peakHz;
    float impurityDb;
};

Spectrum analyse(const std::vector<float>& x, size_t from, size_t n)
{
    // Plain DFT on a Hann window over a coarse-then-fine grid. Slow but
    // dependency-free and plenty for a test.
    std::vector<double> w(n);
    double total = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double h = 0.5 - 0.5 * std::cos(2.0 * M_PI * static_cast<double>(i) / static_cast<double>(n));
        w[i] = h * static_cast<double>(x[from + i]);
        total += w[i] * w[i];
    }
    auto power = [&](double hz) {
        std::complex<double> acc = 0.0;
        const double k = 2.0 * M_PI * hz / kFs;
        for (size_t i = 0; i < n; ++i)
        {
            acc += w[i] * std::polar(1.0, -k * static_cast<double>(i));
        }
        return std::norm(acc);
    };
    double bestHz = 20.0, bestP = 0.0;
    for (double hz = 20.0; hz < 4000.0; hz += 2.0)
    {
        const double p = power(hz);
        if (p > bestP)
        {
            bestP = p;
            bestHz = hz;
        }
    }
    for (double hz = bestHz - 2.0; hz <= bestHz + 2.0; hz += 0.05)
    {
        const double p = power(hz);
        if (p > bestP)
        {
            bestP = p;
            bestHz = hz;
        }
    }
    // Energy in the main lobe (Parseval: sum |X|^2 = n * sum x^2).
    const double binHz = static_cast<double>(kFs) / static_cast<double>(n);
    double lobe = 0.0;
    for (int b = -2; b <= 2; ++b)
    {
        lobe += power(bestHz + b * binHz);
    }
    // One-sided: a real signal puts half its energy at negative frequencies.
    const double totalSpec = 0.5 * total * static_cast<double>(n);
    // Floor at -100 dB: below that it's just numerical noise in this DFT.
    const double rest = totalSpec - lobe > lobe * 1e-10 ? totalSpec - lobe : lobe * 1e-10;
    return { static_cast<float>(bestHz), static_cast<float>(10.0 * std::log10(rest / lobe)) };
}

void pitchTracker()
{
    std::printf("\nPitch tracker (saw input)\n  %8s %10s %8s\n", "true Hz", "tracked Hz", "cents");
    const float freqs[] = { 41.2f, 55.0f, 82.4f, 110.0f, 220.0f, 440.0f, 880.0f };
    for (float hz : freqs)
    {
        PitchTracker pt;
        pt.reset();
        double ph = 0.0;
        for (int i = 0; i < kFs / 2; ++i)
        {
            pt.push(0.5f * saw(ph));
            ph += static_cast<double>(hz) / kFs;
        }
        const float p = pt.period();
        const float tracked = p > 0.0f ? kFs / p : 0.0f;
        const float cents = p > 0.0f ? 1200.0f * std::log2(tracked / hz) : 9999.0f;
        std::printf("  %8.1f %10.2f %8.1f\n", static_cast<double>(hz), static_cast<double>(tracked), static_cast<double>(cents));
        check(std::fabs(cents) < 15.0f, "tracker within 15 cents");
    }
    PitchTracker pt;
    pt.reset();
    Noise n;
    for (int i = 0; i < kFs / 2; ++i)
    {
        pt.push(0.3f * n.next());
    }
    std::printf("  white noise -> %s\n", pt.isVoiced() ? "VOICED (wrong)" : "unvoiced");
    check(!pt.isVoiced(), "noise should be unvoiced");
}

void shifter()
{
    std::printf("\nShifter: sine in, one voice, pitch error and splice dirt (energy outside the tone)\n");
    std::printf("  %6s %6s | %9s %8s | %s\n", "in Hz", "semis", "out Hz", "cents", "dirt dB: pitch-sync / fixed grain");
    struct Case { float hz; int semis; };
    const Case cases[] = { { 55.0f, 7 }, { 55.0f, 12 }, { 55.0f, -12 }, { 110.0f, 4 }, { 110.0f, 19 },
                           { 220.0f, 3 }, { 220.0f, 24 }, { 440.0f, -5 } };
    for (const auto& c : cases)
    {
        float dirt[2] = {};
        float outHz = 0.0f;
        for (int mode = 0; mode < 2; ++mode)
        {
            std::vector<float> ringMem(32768);
            RingBuffer ring;
            ring.attach(ringMem.data(), 32768);
            PitchTracker pt;
            pt.reset();
            ShifterVoice v;
            v.setMaxDelay(32000.0f);
            v.setPitch(static_cast<float>(c.semis), 0.0f);
            v.snapPitch();
            v.reset();
            const size_t n = kFs * 2;
            std::vector<float> out(n);
            for (size_t i = 0; i < n; ++i)
            {
                const float x = 0.5f * std::sin(2.0f * kPi * c.hz * static_cast<float>(i) / kFs);
                ring.write(x);
                pt.push(x);
                out[i] = v.process(ring, mode == 0 ? pt.period() : 0.0f);
            }
            const Spectrum s = analyse(out, kFs, kFs / 2);
            dirt[mode] = s.impurityDb;
            if (mode == 0)
            {
                outHz = s.peakHz;
            }
        }
        const float want = c.hz * std::exp2(static_cast<float>(c.semis) / 12.0f);
        const float cents = 1200.0f * std::log2(outHz / want);
        std::printf("  %6.0f %+6d | %9.2f %8.1f | %7.1f / %6.1f\n", static_cast<double>(c.hz), c.semis,
                    static_cast<double>(outHz), static_cast<double>(cents), static_cast<double>(dirt[0]),
                    static_cast<double>(dirt[1]));
        check(std::fabs(cents) < 5.0f, "shifted pitch within 5 cents");
        check(dirt[0] < -30.0f, "pitch-synchronous splices should keep artefacts under -30 dB");
    }
}

void chordTables()
{
    std::printf("\nVoicings (semitones above the played note)\n");
    struct Case { const char* chord; int count; int inv; std::vector<int> want; };
    const Case cases[] = {
        { "Major", 3, 0, { 0, 4, 7 } },
        { "Major", 3, 1, { 4, 7, 12 } },
        { "Major", 3, 2, { 7, 12, 16 } },
        { "Min7", 3, 0, { 0, 3, 10 } },   // shell voicing
        { "Min7", 4, 0, { 0, 3, 7, 10 } },
        { "Min7", 4, 3, { 10, 12, 15, 19 } }, // 3rd inversion: the 7th is in the bass
        { "Power", 2, 0, { 0, 7 } },
        { "Sus4", 3, 2, { 7, 12, 17 } },
    };
    for (const auto& c : cases)
    {
        int idx = 0;
        while (idx < kChordCount && std::string_view(kChords[idx].name) != c.chord)
        {
            ++idx;
        }
        const Voicing v = buildVoicing(idx, c.count, c.inv);
        bool ok = v.count == c.count;
        std::printf("  %-7s n=%d inv=%d : ", c.chord, c.count, c.inv);
        for (int i = 0; i < v.count; ++i)
        {
            std::printf("%3d", v.semis[i]);
            ok = ok && i < static_cast<int>(c.want.size()) && v.semis[i] == c.want[static_cast<size_t>(i)];
        }
        std::printf("%s\n", ok ? "" : "   <- unexpected");
        check(ok, "voicing table");
    }
    // Every chord, every count, every inversion stays inside the shift range.
    bool inRange = true;
    int unisons = 0;
    for (int ch = 0; ch < kChordCount; ++ch)
        for (int n = kMinVoices; n <= kMaxVoices; ++n)
            for (int inv = 0; inv < n; ++inv)
            {
                const Voicing v = buildVoicing(ch, n, inv);
                for (int i = 0; i < n; ++i)
                {
                    inRange = inRange && v.semis[i] >= kMinShift && v.semis[i] <= kMaxShift;
                    if (i > 0 && v.semis[i] == v.semis[i - 1])
                    {
                        ++unisons;
                    }
                }
            }
    std::printf("  all %d chords x 2-6 voices x all inversions within [%d, %+d]: %s\n", kChordCount, kMinShift,
                kMaxShift, inRange ? "yes" : "NO");
    check(inRange, "voicings stay within shift range");
    std::printf("  unisons (two voices on the same note) across all of them: %d\n", unisons);
    check(unisons == 0, "no voicing should waste a voice on a unison");
}

float toneLevel(const std::vector<float>& x, size_t from, size_t n, float hz);

const char* kNoteNames[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

int chordIndex(const char* name)
{
    for (int i = 0; i < kChordCount; ++i)
    {
        if (std::string_view(kChords[i].name) == name)
        {
            return i;
        }
    }
    return 0;
}

void inKeyVoicings()
{
    std::printf("\nIn-key voicings in C major (semitones above the played note)\n");
    struct Case { const char* chord; int note; int count; std::vector<int> want; };
    const Case cases[] = {
        { "Key Triad", 0, 3, { 0, 4, 7 } },  // C  -> C E G   (major)
        { "Key Triad", 2, 3, { 0, 3, 7 } },  // D  -> D F A   (minor)
        { "Key Triad", 4, 3, { 0, 3, 7 } },  // E  -> E G B   (minor)
        { "Key Triad", 5, 3, { 0, 4, 7 } },  // F  -> F A C   (major)
        { "Key Triad", 7, 3, { 0, 4, 7 } },  // G  -> G B D   (major)
        { "Key Triad", 9, 3, { 0, 3, 7 } },  // A  -> A C E   (minor)
        { "Key Triad", 11, 3, { 0, 3, 6 } }, // B  -> B D F   (diminished)
        { "Key 7th", 0, 3, { 0, 4, 11 } },   // Cmaj7 shell
        { "Key 7th", 7, 3, { 0, 4, 10 } },   // G7 shell
        { "Key 7th", 2, 4, { 0, 3, 7, 10 } },// Dm7
        { "Key Triad", 1, 3, { 0, 4, 7 } },  // C# (outside the key) borrows C's shape
    };
    for (const auto& c : cases)
    {
        const Voicing v = buildInKeyVoicing(chordIndex(c.chord), 0, c.note, c.count, 0);
        bool ok = v.count == c.count;
        std::printf("  %-9s on %-2s :", c.chord, kNoteNames[c.note]);
        for (int i = 0; i < v.count; ++i)
        {
            std::printf("%3d", v.semis[i]);
            ok = ok && v.semis[i] == c.want[static_cast<size_t>(i)];
        }
        std::printf("%s\n", ok ? "" : "   <- unexpected");
        check(ok, "in-key voicing");
    }
    // Property: for every key, every in-scale note, every in-key chord, voice
    // count and inversion, every voice lands on a note of the key.
    int wrong = 0, total = 0;
    for (int keyPc = 0; keyPc < 12; ++keyPc)
        for (int d = 0; d < 7; ++d)
            for (int ch = 0; ch < kChordCount; ++ch)
            {
                if (!kChords[ch].inKey) continue;
                for (int n = kMinVoices; n <= kMaxVoices; ++n)
                    for (int inv = 0; inv < n; ++inv)
                    {
                        const int notePc = (keyPc + kMajorScale[d]) % 12;
                        const Voicing v = buildInKeyVoicing(ch, keyPc, notePc, n, inv);
                        for (int i = 0; i < n; ++i)
                        {
                            const int pc = ((notePc + v.semis[i]) % 12 + 12) % 12;
                            const int rel = (pc - keyPc + 12) % 12;
                            bool inScale = false;
                            for (int s2 : kMajorScale) inScale = inScale || s2 == rel;
                            wrong += !inScale;
                            ++total;
                        }
                    }
            }
    std::printf("  every in-key chord, all keys/degrees/voices/inversions: %d of %d voices outside the key\n", wrong, total);
    check(wrong == 0, "in-key chords stay in the key");
}

struct Melody { std::vector<int> notes; float noteSec; };

// Feed a melody straight into the detector. Returns seconds until the first
// lock (or -1), and leaves `kd` in its final state.
float feed(KeyDetector& kd, const Melody& m, float seconds, uint32_t& changesOut)
{
    const float frame = PitchTracker::kFrameSeconds;
    float t = 0.0f, firstLock = -1.0f;
    size_t idx = 0;
    float inNote = 0.0f;
    while (t < seconds)
    {
        const int pc = m.notes[idx % m.notes.size()];
        // 85 % of each note sounding, 15 % gap, like real phrasing.
        const bool sounding = inNote < 0.85f * m.noteSec;
        kd.addFrame(sounding, pc, frame);
        t += frame;
        inNote += frame;
        if (inNote >= m.noteSec)
        {
            inNote = 0.0f;
            ++idx;
        }
        if (firstLock < 0.0f && kd.isLocked())
        {
            firstLock = t;
        }
    }
    changesOut = kd.changeCount();
    return firstLock;
}

void keyDetection()
{
    std::printf("\nKey detection (melodies fed as notes; key named by its major note set)\n");
    struct Case { const char* name; Melody m; float sec; int wantTonic; };
    const Case cases[] = {
        { "C major scale melody", { { 0, 2, 4, 5, 7, 9, 11, 0, 7, 4 }, 0.3f }, 8.0f, 0 },
        { "G major riff", { { 7, 11, 2, 7, 6, 4, 2, 0, 11, 9 }, 0.25f }, 8.0f, 7 },
        { "A minor line (C's notes)", { { 9, 11, 0, 2, 4, 0, 9, 7, 5, 4, 9 }, 0.3f }, 8.0f, 0 },
        { "Eb major arpeggios", { { 3, 7, 10, 3, 5, 8, 0, 5, 10, 2, 5, 10 }, 0.2f }, 8.0f, 3 },
        { "D dorian vamp (C's notes)", { { 2, 5, 9, 0, 11, 9, 5, 2, 4, 2 }, 0.3f }, 8.0f, 0 },
    };
    for (const auto& c : cases)
    {
        KeyDetector kd;
        kd.reset();
        uint32_t changes = 0;
        const float lockAt = feed(kd, c.m, c.sec, changes);
        const bool ok = kd.isLocked() && kd.tonic() == c.wantTonic;
        std::printf("  %-28s -> %-2s set, locked after %.1f s, %u change%s%s\n", c.name, kNoteNames[kd.tonic()],
                    static_cast<double>(lockAt), changes, changes == 1 ? "" : "s", ok ? "" : "   <- wrong");
        check(ok, "key detection");
        check(changes == 1, "should lock once and stay");
        check(lockAt > 0.0f && lockAt < 4.0f, "should lock within 4 s");
    }

    // Pentatonic C D E G A fits C, F and G major equally: any of them is fine
    // as long as it contains every note played.
    {
        KeyDetector kd;
        kd.reset();
        uint32_t changes = 0;
        const float lockAt = feed(kd, { { 0, 2, 4, 7, 9, 7, 4, 2 }, 0.3f }, 10.0f, changes);
        const int t = kd.tonic();
        const bool ok = kd.isLocked() && (t == 0 || t == 5 || t == 7);
        std::printf("  %-28s -> %-2s set, locked after %.1f s (C, F or G all contain it)\n", "C major pentatonic",
                    kNoteNames[t], static_cast<double>(lockAt));
        check(ok, "pentatonic should lock to a key that contains it");
    }
    // Chromatic noodling: no key fits, so it shouldn't commit.
    {
        KeyDetector kd;
        kd.reset();
        uint32_t changes = 0;
        feed(kd, { { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 6, 1, 8, 3 }, 0.25f }, 10.0f, changes);
        std::printf("  %-28s -> %s\n", "all 12 notes evenly", kd.isLocked() ? "LOCKED (wrong)" : "stays unlocked");
        check(!kd.isLocked(), "chromatic input should not lock");
    }
    // Passing notes: C major melody with a chromatic note every 8 notes.
    {
        KeyDetector kd;
        kd.reset();
        uint32_t changes = 0;
        feed(kd, { { 0, 2, 4, 5, 7, 9, 11, 1, 0, 4, 7, 6, 5, 4, 2, 8 }, 0.25f }, 20.0f, changes);
        std::printf("  %-28s -> %-2s set, %u change%s\n", "C major + passing notes", kNoteNames[kd.tonic()], changes,
                    changes == 1 ? "" : "s");
        check(kd.tonic() == 0 && changes == 1, "passing notes shouldn't move the key");
    }
    // Modulation: 12 s in C, then E major. How long to follow?
    {
        KeyDetector kd;
        kd.reset();
        uint32_t changes = 0;
        feed(kd, { { 0, 2, 4, 5, 7, 9, 11, 0, 7, 4 }, 0.3f }, 12.0f, changes);
        // Play E major continuously (one melody, not restarted) and note when
        // the detector moves over.
        const int eMajor[] = { 4, 6, 8, 9, 11, 1, 3, 4, 11, 8 };
        const float frame = PitchTracker::kFrameSeconds;
        float t = 0.0f, inNote = 0.0f, movedAt = -1.0f;
        size_t idx = 0;
        while (t < 20.0f && movedAt < 0.0f)
        {
            kd.addFrame(inNote < 0.255f, eMajor[idx % 10], frame);
            t += frame;
            inNote += frame;
            if (inNote >= 0.3f)
            {
                inNote = 0.0f;
                ++idx;
            }
            if (kd.tonic() == 4)
            {
                movedAt = t;
            }
        }
        std::printf("  %-28s -> follows to E after %.1f s of E major\n", "C major then E major", static_cast<double>(movedAt));
        check(movedAt > 0.0f && movedAt < 12.0f, "should follow a modulation within 12 s");
    }
}

float midiHz(int midi) { return 440.0f * std::exp2(static_cast<float>(midi - 69) / 12.0f); }

// Sine melody: each entry is a MIDI note, `noteSec` apart, sounding 85 %.
void writeMelody(std::vector<float>& x, size_t start, const std::vector<int>& notes, float noteSec, float amp)
{
    for (size_t n = 0; n < notes.size(); ++n)
    {
        const size_t s0 = start + static_cast<size_t>(static_cast<float>(n) * noteSec * kFs);
        const size_t len = static_cast<size_t>(0.85f * noteSec * kFs);
        double ph = 0.0;
        for (size_t i = 0; i < len && s0 + i < x.size(); ++i)
        {
            const float t = static_cast<float>(i) / kFs;
            const float env = std::fmin(1.0f, t / 0.004f) * std::fmin(1.0f, (static_cast<float>(len - i)) / (0.01f * kFs));
            x[s0 + i] += amp * env * static_cast<float>(std::sin(2.0 * M_PI * ph));
            ph += static_cast<double>(midiHz(notes[n])) / kFs;
        }
    }
}

void inKeyEngine()
{
    std::printf("\nIn-key chords through the whole engine (C major melody, then a held D)\n");
    Rig rig(knobForChord("Key Triad"), 0.0f, 0.5f, knobForVoices(3), 0.0f, 1.0f);
    // 6 s of C major melody ending on G (whose triad has a major 3rd), then D.
    std::vector<int> mel = { 60, 62, 64, 65, 67, 69, 71, 72, 67, 64, 65, 62, 60, 64, 67, 69, 71, 67, 65, 64 };
    const float noteSec = 0.3f;
    const size_t dAt = static_cast<size_t>(static_cast<float>(mel.size()) * noteSec * kFs);
    const size_t n = dAt + kFs * 2;
    std::vector<float> l(n, 0.0f), r;
    writeMelody(l, 0, mel, noteSec, 0.4f);
    writeMelody(l, dAt, { 62 }, 2.0f, 0.4f); // D4, held
    r = l;

    bool lockedBeforeD = false;
    int tonicBeforeD = -1;
    for (size_t i = 0; i < n; i += kBlock)
    {
        if (i <= dAt && i + kBlock > dAt)
        {
            lockedBeforeD = rig.e.keyLocked();
            tonicBeforeD = rig.e.keyTonic();
        }
        rig.e.process(&l[i], &r[i], kBlock);
    }
    std::vector<float> mono(n);
    for (size_t i = 0; i < n; ++i)
    {
        mono[i] = 0.5f * (l[i] + r[i]);
    }
    const size_t win = kFs / 6; // 167 ms: separates F (349 Hz) from F# (370 Hz)
    const float f = toneLevel(mono, dAt + kFs / 2, win, midiHz(65));
    const float fs = toneLevel(mono, dAt + kFs / 2, win, midiHz(66));
    const float a = toneLevel(mono, dAt + kFs / 2, win, midiHz(69));
    std::printf("  key before the D: %s%s\n", lockedBeforeD ? kNoteNames[tonicBeforeD] : "not locked",
                lockedBeforeD ? " major set" : "");
    std::printf("  on the held D: F %.1f dB, F# %.1f dB, A %.1f dB (relative to F)\n", 0.0,
                static_cast<double>(20.0f * std::log10(fs / f)), static_cast<double>(20.0f * std::log10(a / f)));

    // How quickly the chord changes shape: F vs F# in short windows after the D starts.
    std::printf("  F minus F# (dB) after the D starts:");
    float switchMs = -1.0f;
    for (int ms = 0; ms <= 120; ms += 10)
    {
        const size_t w = kFs / 10; // 100 ms window, centred
        const size_t c = dAt + static_cast<size_t>(ms * kFs / 1000);
        const float lf = toneLevel(mono, c - w / 2, w, midiHz(65));
        const float lfs = toneLevel(mono, c - w / 2, w, midiHz(66));
        const float d = 20.0f * std::log10((lf + 1e-9f) / (lfs + 1e-9f));
        std::printf(" %d:%+.0f", ms, static_cast<double>(d));
        if (switchMs < 0.0f && d > 0.0f)
        {
            switchMs = static_cast<float>(ms);
        }
    }
    std::printf("\n  in-key 3rd (F) dominates from ~%.0f ms after the note\n", static_cast<double>(switchMs));
    check(lockedBeforeD && tonicBeforeD == 0, "engine should detect C major from the melody");
    check(f > 10.0f * fs, "held D in C major should get F (in key), not F#");
    check(a > 0.1f * f, "held D should also get its 5th, A");
    writeWav("build/host/09_in_key_melody.wav", l, r);
}

void knobs()
{
    std::printf("\nKnob pages + catch\n");
    const float defs[6] = { 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f };
    KnobPages kp(defs);
    kp.setPhysical(0, 0.9f);
    const bool pageALive = std::fabs(kp.value(0) - 0.9f) < 1e-6f;
    kp.flip();
    kp.setPhysical(0, 0.9f); // far from page B's stored 0.4
    const bool heldOff = std::fabs(kp.value(3) - 0.4f) < 1e-6f;
    kp.setPhysical(0, 0.7f);
    kp.setPhysical(0, 0.35f); // swept across 0.4: caught
    const bool caught = std::fabs(kp.value(3) - 0.35f) < 1e-6f;
    kp.flip();
    const bool pageAKept = std::fabs(kp.value(0) - 0.9f) < 1e-6f;
    std::printf("  page A live at power-up: %s, flip holds page B value: %s, catches on sweep: %s, page A kept: %s\n",
                pageALive ? "yes" : "NO", heldOff ? "yes" : "NO", caught ? "yes" : "NO", pageAKept ? "yes" : "NO");
    check(pageALive && heldOff && caught && pageAKept, "knob catch behaviour");

    SteppedKnob s;
    int flips = 0, last = s.update(0.5f, 4);
    for (int i = 0; i < 200; ++i)
    {
        const int now = s.update(0.5f + ((i & 1) ? 0.01f : -0.01f), 4); // jitter on a boundary
        flips += now != last;
        last = now;
    }
    std::printf("  stepped knob jitter on a boundary: %d step changes in 200 updates\n", flips);
    check(flips == 0, "hysteresis should hold a step");
}

// Magnitude of one frequency over a window (Goertzel).
float toneLevel(const std::vector<float>& x, size_t from, size_t n, float hz)
{
    const float k = 2.0f * std::cos(2.0f * kPi * hz / kFs);
    float s1 = 0.0f, s2 = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        const float h = 0.5f - 0.5f * std::cos(2.0f * kPi * static_cast<float>(i) / static_cast<float>(n));
        const float s0 = h * x[from + i] + k * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::sqrt(std::fmax(0.0f, s1 * s1 + s2 * s2 - k * s1 * s2));
}

void strum()
{
    // Sine in, so each chord voice is a single clean frequency and can be
    // timed on its own: Major, 4 voices on 110 Hz = 110, 138.6, 164.8, 220 Hz.
    std::printf("\nStrum: when each voice of a 4-voice Major chord arrives (ms after the note starts)\n");
    std::printf("  %-12s %7s %7s %7s %7s\n", "setting", "root", "3rd", "5th", "oct");
    const float freqs[4] = { 110.0f, 138.59f, 164.81f, 220.0f };
    const float settings[] = { 0.5f, 0.75f, 1.0f, 0.0f };
    const char* names[] = { "off (noon)", "down, 3/4", "down, full", "up, full" };
    float arrive[4][4] = {};
    for (int s = 0; s < 4; ++s)
    {
        Rig rig(knobForChord("Major"), 0.0f, settings[s], knobForVoices(4), 0.0f, 1.0f);
        const size_t n = kFs * 2, noteAt = kFs / 2;
        std::vector<float> l(n), r(n);
        for (size_t i = noteAt; i < n; ++i)
        {
            l[i] = r[i] = 0.4f * std::sin(2.0f * kPi * 110.0f * static_cast<float>(i - noteAt) / kFs);
        }
        rig.run(l, r);
        std::vector<float> mono(n);
        for (size_t i = 0; i < n; ++i)
        {
            mono[i] = 0.5f * (l[i] + r[i]);
        }
        const size_t win = kFs / 8; // 125 ms: main lobe +/-16 Hz, so 110 and 138.6 Hz don't leak
        std::printf("  %-12s", names[s]);
        for (int v = 0; v < 4; ++v)
        {
            const float final = toneLevel(mono, n - win - 1, win, freqs[v]);
            arrive[s][v] = -1.0f;
            for (size_t t = noteAt - win / 2; t + win < n; t += 48)
            {
                if (toneLevel(mono, t, win, freqs[v]) >= 0.5f * final)
                {
                    // Window centre = when the voice is half in.
                    arrive[s][v] = (static_cast<float>(t + win / 2) - static_cast<float>(noteAt)) * 1000.0f / kFs;
                    break;
                }
            }
            std::printf(" %7.1f", static_cast<double>(arrive[s][v]));
        }
        std::printf("\n");
    }
    // Full down-strum: 70 ms per step, low to high. Up-strum: high to low.
    bool downOrder = true, upOrder = true;
    for (int v = 1; v < 4; ++v)
    {
        downOrder = downOrder && arrive[2][v] > arrive[2][v - 1] + 40.0f;
        upOrder = upOrder && arrive[3][v] < arrive[3][v - 1] - 40.0f;
    }
    const float spreadOff = std::fabs(arrive[0][3] - arrive[0][0]);
    const float spreadFull = arrive[2][3] - arrive[2][0];
    const float spread34 = arrive[1][3] - arrive[1][0];
    std::printf("  root-to-top spread: off %.0f ms, 3/4 %.0f ms, full %.0f ms (expected ~0 / ~46 / 210)\n",
                static_cast<double>(spreadOff), static_cast<double>(spread34), static_cast<double>(spreadFull));
    check(downOrder, "down-strum should bring voices in low to high, ~70 ms apart");
    check(upOrder, "up-strum should bring voices in high to low");
    check(std::fabs(spreadFull - 210.0f) < 40.0f, "full strum should spread ~210 ms over 4 voices");
    check(spread34 > spreadOff && spread34 < spreadFull, "strum should grow with the knob");
}

void freezeTest()
{
    std::printf("\nFreeze (play 1 s, freeze, input goes silent, release at 3 s)\n");
    Rig rig(knobForChord("Min7"), 0.0f, 0.5f, knobForVoices(4), 0.1f, 1.0f);
    const size_t n = kFs * 5;
    std::vector<float> l(n), r(n);
    double ph = 0.0;
    for (size_t i = 0; i < static_cast<size_t>(kFs * 1.2); ++i)
    {
        l[i] = r[i] = 0.4f * saw(ph);
        ph += 146.8 / kFs;
    }
    auto rmsAt = [&](float t0, float t1) {
        double a = 0.0;
        const size_t s0 = static_cast<size_t>(t0 * kFs), s1 = static_cast<size_t>(t1 * kFs);
        for (size_t i = s0; i < s1; ++i)
        {
            a += static_cast<double>(l[i]) * static_cast<double>(l[i]);
        }
        return static_cast<float>(10.0 * std::log10(a / static_cast<double>(s1 - s0) + 1e-20));
    };
    for (size_t i = 0; i < n; i += kBlock)
    {
        if (i == static_cast<size_t>(kFs * 1.0))
        {
            rig.e.toggleFreeze();
        }
        if (i == static_cast<size_t>(kFs * 3.0))
        {
            rig.e.toggleFreeze();
        }
        rig.e.process(&l[i], &r[i], kBlock);
    }
    const float live = rmsAt(0.6f, 1.0f), held = rmsAt(2.0f, 2.9f), after = rmsAt(4.0f, 5.0f);
    std::printf("  live chord %.1f dB, frozen with no input %.1f dB, after release %.1f dB\n",
                static_cast<double>(live), static_cast<double>(held), static_cast<double>(after));
    check(std::fabs(held - live) < 4.0f, "frozen pad should sit within 4 dB of the live chord");
    check(after < -60.0f, "pad should be gone after release");
    writeWav("build/host/freeze_test.wav", l, r);
}

void abuse()
{
    std::printf("\nAbuse (NaN, DC, square, over-range noise, knob slams, page flips, freeze toggles)\n");
    Noise nz;
    float worst = 0.0f;
    bool finite = true;
    for (int trial = 0; trial < 40; ++trial)
    {
        Rig rig(0.5f + 0.5f * nz.next(), 0.5f + 0.5f * nz.next(), 0.5f + 0.5f * nz.next(), 0.5f + 0.5f * nz.next(),
                0.5f + 0.5f * nz.next(), 0.5f + 0.5f * nz.next());
        const size_t n = kFs;
        std::vector<float> l(n), r(n);
        for (size_t i = 0; i < n; ++i)
        {
            float v = 0.0f;
            switch ((i / (n / 6)) % 6)
            {
                case 0: v = (i / 40) % 2 ? 1.0f : -1.0f; break;
                case 1: v = nz.next() * 4.0f; break;
                case 2: v = 1.0f; break;
                case 3: v = (i % 991 == 0) ? NAN : 0.5f * std::sin(static_cast<float>(i) * 0.01f); break;
                case 4: v = (i % 4000 == 0) ? INFINITY : 0.0f; break;
                default: v = 1e-30f; break;
            }
            l[i] = v;
            r[i] = -v;
        }
        for (size_t i = 0; i < n; i += kBlock)
        {
            const size_t blk = i / kBlock;
            if (blk % 97 == 0) rig.e.setKnob(static_cast<int>(blk % 3), 0.5f + 0.5f * nz.next());
            if (blk % 301 == 0) rig.e.flipPage();
            if (blk % 557 == 0) rig.e.toggleFreeze();
            rig.e.process(&l[i], &r[i], kBlock);
        }
        for (size_t i = 0; i < n; ++i)
        {
            finite = finite && std::isfinite(l[i]) && std::isfinite(r[i]);
            worst = std::fmax(worst, std::fmax(std::fabs(l[i]), std::fabs(r[i])));
        }
    }
    // No working memory: must pass through untouched.
    StrataEngine bare;
    bare.reset();
    float l[4] = { 0.1f, -0.2f, 0.3f, -0.4f }, r[4] = { 0.5f, 0.6f, -0.7f, 0.8f };
    bare.process(l, r, 4);
    const bool passthrough = l[0] == 0.1f && r[3] == 0.8f;
    std::printf("  worst |out| %.4f, all finite: %s, no-memory passthrough: %s\n", static_cast<double>(worst),
                finite ? "yes" : "NO", passthrough ? "yes" : "NO");
    check(finite, "output finite");
    check(worst < 1.0f, "output inside (-1, 1)");
    check(passthrough, "pass-through without memory");
}

// A synth phrase: saw bass line then a lead line with gaps, ~8 s.
std::vector<float> synthPhrase()
{
    std::vector<float> x(static_cast<size_t>(kFs * 8), 0.0f);
    struct Note { float t, dur, hz, vel; };
    const Note notes[] = {
        { 0.0f, 0.9f, 110.0f, 0.8f }, { 1.0f, 0.9f, 98.0f, 0.7f }, { 2.0f, 0.9f, 87.3f, 0.9f },
        { 3.0f, 0.45f, 82.4f, 0.8f }, { 3.5f, 0.45f, 98.0f, 0.6f },
        { 4.2f, 0.3f, 220.0f, 0.7f }, { 4.6f, 0.3f, 261.6f, 0.6f }, { 5.0f, 0.3f, 293.7f, 0.8f },
        { 5.4f, 1.2f, 329.6f, 0.7f }, { 6.8f, 1.1f, 196.0f, 0.8f },
    };
    for (const auto& nt : notes)
    {
        float lp = 0.0f;
        double ph = 0.0;
        const size_t start = static_cast<size_t>(nt.t * kFs), len = static_cast<size_t>(nt.dur * kFs);
        for (size_t i = 0; i < len && start + i < x.size(); ++i)
        {
            const float t = static_cast<float>(i) / kFs;
            const float env = std::fmin(1.0f, t / 0.005f) * std::fmin(1.0f, (nt.dur - t) / 0.05f);
            lp += 0.15f * (saw(ph) - lp);
            ph += static_cast<double>(nt.hz) / kFs;
            x[start + i] += lp * env * nt.vel * 0.5f;
        }
    }
    return x;
}

void renders()
{
    std::printf("\nRendering synth phrase -> build/host/*.wav\n");
    const std::vector<float> dry = synthPhrase();
    writeWav("build/host/00_dry.wav", dry, dry);
    struct Setting { const char* file; const char* chord; int voices; int inv; float strum; float offset; float mix; };
    const Setting settings[] = {
        { "build/host/01_major_triad.wav", "Major", 3, 0, 0.5f, 0.1f, 1.0f },
        { "build/host/02_minor7_4v.wav", "Min7", 4, 0, 0.5f, 0.15f, 1.0f },
        { "build/host/03_major_1st_inv.wav", "Major", 3, 1, 0.5f, 0.1f, 1.0f },
        { "build/host/04_strum_down.wav", "Major", 4, 0, 0.85f, 0.2f, 1.0f },
        { "build/host/05_strum_up.wav", "Min7", 4, 0, 0.15f, 0.2f, 1.0f },
        { "build/host/06_power_bass.wav", "Power", 3, 0, 0.5f, 0.05f, 1.0f },
        { "build/host/07_six_voice_add9_wide_offset.wav", "Add9", 6, 0, 0.6f, 0.8f, 1.0f },
        { "build/host/08_quartal_half_mix.wav", "Quartal", 4, 0, 0.5f, 0.2f, 0.5f },
    };
    for (const auto& s : settings)
    {
        Rig rig(knobForChord(s.chord), knobForInversion(s.inv, s.voices), s.strum, knobForVoices(s.voices), s.offset,
                s.mix);
        std::vector<float> l = dry, r = dry;
        rig.run(l, r);
        float peak = 0.0f;
        for (size_t i = 0; i < l.size(); ++i)
        {
            peak = std::fmax(peak, std::fmax(std::fabs(l[i]), std::fabs(r[i])));
        }
        writeWav(s.file, l, r);
        std::printf("  %-44s peak %.3f\n", s.file + 11, static_cast<double>(peak));
    }
}

void timing()
{
    Rig rig(knobForChord("Dom7"), 0.4f, 0.9f, knobForVoices(6), 0.8f, 0.7f);
    std::vector<float> l = synthPhrase(), r = l;
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < 4; ++k)
    {
        rig.run(l, r);
    }
    const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("\nHost speed (6 voices, strum, offset): %.0fx realtime\n",
                static_cast<double>(4 * l.size()) / kFs / sec);
}
} // namespace

int main()
{
    std::printf("Strata host test bench\n");
    pitchTracker();
    shifter();
    chordTables();
    inKeyVoicings();
    keyDetection();
    inKeyEngine();
    knobs();
    strum();
    freezeTest();
    abuse();
    renders();
    timing();
    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
