// Host-side test bench for Loom.
//   make host-test   (system g++, writes WAVs to build/host/)
//
// Checks: per-sound tuning and aliasing, voice-steal clicks; music theory
// for all six parts (every note in key, bass on roots/fifths/approaches,
// pad on chord tones); that each part behaves like its role and that the
// parts differ (bass on the kicks, keys between them, pad long, lead
// stepwise, bells sparse); evolve and density; harmony continuity across a
// sound switch; key changes on the bar line; the regenerate gesture vs tap
// tempo; CHARACTER variants (distinct, level-matched); abuse; CPU; renders.

#include "../source/loom/LoomEngine.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

using namespace loom;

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

std::vector<float> memory(LoomEngine::kMemoryFloats);

float soundKnob(int idx) { return static_cast<float>(idx) / static_cast<float>(kSoundCount - 1); }
float charKnob(int v) { return static_cast<float>(v) / static_cast<float>(kCharacterCount - 1); }
float keyKnob(int key) { return (static_cast<float>(key) + 0.5f) / static_cast<float>(Sequencer::kKeyCount); }

// One sound per role, in Role order.
constexpr int kSoundForRole[6] = { 0, 2, 4, 5, 6, 7 }; // Sub Bass, Pluck, Piano, Bell, Pad, Lead

struct Rig
{
    LoomEngine e;

    Rig(float sound, float character, float evolve, float key, float density, float level, bool withMemory = true)
    {
        if (withMemory)
        {
            e.attachMemory(memory.data(), static_cast<int>(memory.size()));
        }
        set(0, sound);
        set(1, character);
        set(2, evolve);
        e.flipPage();
        set(0, key);
        set(1, density);
        set(2, level);
        e.flipPage();
        e.reset();
    }

    void set(int knob, float v)
    {
        e.setKnob(knob, 0.0f);
        e.setKnob(knob, 1.0f);
        e.setKnob(knob, v);
    }
    void turn(int knob, float v) { set(knob, v); }

    void run(std::vector<float>& l, std::vector<float>& r)
    {
        for (size_t i = 0; i < l.size(); i += kBlock)
        {
            const int n = static_cast<int>(l.size() - i < kBlock ? l.size() - i : kBlock);
            e.process(&l[i], &r[i], n);
        }
    }
    void idle(float seconds)
    {
        std::vector<float> l(kBlock), r(kBlock);
        for (int i = 0; i < static_cast<int>(seconds * kFs); i += kBlock)
        {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e.process(l.data(), r.data(), kBlock);
        }
    }
};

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

double binPower(const std::vector<float>& x, size_t from, size_t n, double hz)
{
    double re = 0.0, im = 0.0;
    const double k = 2.0 * M_PI * hz / kFs;
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * static_cast<double>(i) / static_cast<double>(n));
        const double v = w * static_cast<double>(x[from + i]);
        re += v * std::cos(k * static_cast<double>(i));
        im -= v * std::sin(k * static_cast<double>(i));
    }
    return re * re + im * im;
}

std::vector<float> renderNote(int soundIdx, float midi, float seconds)
{
    SineTable::init();
    const SoundParams p = morphSound(soundKnob(soundIdx));
    Voice v;
    v.start(midi, 0.9f, static_cast<int>(seconds * kFs), p, 1234u);
    std::vector<float> out(static_cast<size_t>(seconds * kFs));
    for (auto& s : out)
    {
        s = v.process();
    }
    return out;
}

void tuning()
{
    std::printf("\nTuning: fundamental of each sound (peak search +/-50 cents)\n  %-9s", "sound");
    const float notes[] = { 33.0f, 45.0f, 57.0f, 69.0f, 81.0f };
    for (float n : notes) std::printf(" %7.0f", static_cast<double>(n));
    std::printf("   (MIDI note; cents error)\n");
    for (int s = 0; s < kSoundCount; ++s)
    {
        std::printf("  %-9s", kSoundNames[s]);
        for (float n : notes)
        {
            // 1.5 s window: at 55 Hz one bin of a short window is ~30 cents
            // wide, too coarse to judge a few cents.
            const std::vector<float> x = renderNote(s, n, 1.7f);
            const double f0 = static_cast<double>(midiToHz(n));
            double bestHz = f0, bestP = 0.0;
            for (double c = -25.0; c <= 25.0; c += 0.5)
            {
                const double hz = f0 * std::exp2(c / 1200.0);
                const double p = binPower(x, kFs / 10, kFs * 3 / 2, hz);
                if (p > bestP)
                {
                    bestP = p;
                    bestHz = hz;
                }
            }
            const double cents = 1200.0 * std::log2(bestHz / f0);
            std::printf(" %+7.1f", cents);
            // VA sounds are a deliberately detuned pair (+/- half the detune),
            // and the peak finder lands on one of them: allow for that.
            const double allowed = 3.0 + 0.5 * static_cast<double>(kSounds[s].vaDetune) * static_cast<double>(kSounds[s].vaMix);
            check(std::fabs(cents) <= allowed, "sound should be in tune (within its own detune)");
        }
        std::printf("\n");
    }
}

void aliasing()
{
    std::printf("\nAliasing at the highest note each sound can play (energy off the harmonic series)\n");
    const int sounds[] = { 2, 7, 3, 5 }; // Pluck (VA saw), Lead (VA pulse), E.Piano (FM), Bell (FM, inharmonic)
    for (int s : sounds)
    {
        const float midi = static_cast<float>(Sequencer::highestNote(kSounds[s].octave));
        // Detune and noise off: a detuned pair is two harmonic series, which
        // this measurement would otherwise count as aliasing.
        // Also frozen at its brightest moment: full sustain, filter parked
        // where its envelope peaks. A fast decay or filter sweep smears every
        // harmonic sideways, which this measurement would count as aliasing.
        SoundParams p = morphSound(soundKnob(s));
        p.vaDetune = 0.0f;
        p.noise = 0.0f;
        p.sustain = 1.0f;
        p.cutoffHz = clampf(p.cutoffHz * std::exp2(p.filterEnv), 20.0f, 21000.0f);
        p.filterEnv = 0.0f;
        p.fmSustain = 1.0f;
        Voice v;
        v.start(midi, 0.9f, kFs, p, 99u);
        std::vector<float> x(static_cast<size_t>(kFs / 2));
        for (auto& smp : x) smp = v.process();
        const double f0 = static_cast<double>(midiToHz(midi));
        const size_t n = 16384, from = 2400;
        double harm = 0.0, total = 0.0;
        const double bin = static_cast<double>(kFs) / static_cast<double>(n);
        for (double hz = bin; hz < 24000.0; hz += bin)
        {
            const double p = binPower(x, from, n, hz);
            total += p;
            const double k = std::round(hz / f0);
            if (k >= 1.0 && std::fabs(hz - k * f0) < 3.0 * bin)
            {
                harm += p;
            }
        }
        const double offDb = 10.0 * std::log10((total - harm) / harm + 1e-20);
        if (s == 5)
        {
            // The bell's 3.5 ratio is inharmonic by design; just report it.
            std::printf("  %-9s MIDI %.0f: (inharmonic by design, not checked)\n", kSoundNames[s], static_cast<double>(midi));
            continue;
        }
        std::printf("  %-9s MIDI %.0f (%.0f Hz): %6.1f dB\n", kSoundNames[s], static_cast<double>(midi),
                    static_cast<double>(midiToHz(midi)), offDb);
        check(offDb < -30.0, "aliasing should stay 30 dB under the tone");
    }
}

void voiceSteal()
{
    std::printf("\nVoice steal: restart a loud, bright voice mid-note\n");
    SineTable::init();
    const SoundParams p = morphSound(soundKnob(0)); // Sub Bass, loud sustained saw
    Voice v;
    v.start(40.0f, 1.0f, kFs, p, 7u);
    std::vector<float> x(static_cast<size_t>(kFs / 2));
    float typical = 0.0f, atSteal = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (i == static_cast<size_t>(kFs / 4))
        {
            v.start(52.0f, 1.0f, kFs, p, 8u);
        }
        x[i] = v.process();
        if (i > 0)
        {
            const float d = std::fabs(x[i] - x[i - 1]);
            if (i > 2000 && i < static_cast<size_t>(kFs / 4) - 10) typical = std::fmax(typical, d);
            if (i >= static_cast<size_t>(kFs / 4) && i < static_cast<size_t>(kFs / 4) + 10) atSteal = std::fmax(atSteal, d);
        }
    }
    std::printf("  biggest sample-to-sample jump: while playing %.4f, at the steal %.4f\n", static_cast<double>(typical),
                static_cast<double>(atSteal));
    check(atSteal <= typical * 1.05f, "stealing a voice shouldn't jump more than the waveform itself does");
}

// ------------------------------------------------------------------ capture
struct Note
{
    NoteEvent ev;
    Role role;
    int step;
    int bar;
    bool kick;
    int chordPc[4];
    int nextRootPc;
    bool inKey;
};

struct Captured
{
    std::vector<Note> notes;
    const LoomEngine* e = nullptr;
    int bar = 0;
    int lastStep = -1;
};

void spy(void* ctx, const NoteEvent& ev, Role r)
{
    auto* c = static_cast<Captured*>(ctx);
    const Sequencer& s = c->e->sequencer();
    c->bar = s.renderedBar();
    Note n;
    n.ev = ev;
    n.role = r;
    n.step = s.renderedStep();
    n.bar = c->bar;
    n.kick = s.renderedStepIsKick();
    for (int t = 0; t < 4; ++t) n.chordPc[t] = s.renderedChordPitchClass(t);
    n.nextRootPc = s.renderedNextChordRootPc();
    n.inKey = s.inKey(static_cast<int>(ev.midi));
    c->notes.push_back(n);
}

void attach(Rig& rig, Captured& c)
{
    c.e = &rig.e;
    rig.e.noteSpy = spy;
    rig.e.noteSpyCtx = &c;
}

void capture(Rig& rig, Captured& c, int bars)
{
    attach(rig, c);
    rig.idle(static_cast<float>(bars) * 240.0f / rig.e.bpm() + 0.05f);
}

void tapTo120(Rig& rig)
{
    for (int t = 0; t < 4; ++t)
    {
        rig.e.press();
        rig.idle(0.5f);
    }
}

int pcOf(const Note& n) { return static_cast<int>(n.ev.midi) % 12; }

// ---------------------------------------------------------------- theory
void theory()
{
    std::printf("\nMusic theory (every 5th key, all six parts, 64 bars each, evolve and density at full)\n");
    int outOfKey = 0, total = 0, badBass = 0, bassNotes = 0, approaches = 0, badPad = 0, padNotes = 0;
    for (int key = 0; key < Sequencer::kKeyCount; key += 5)
    {
        for (int role = 0; role < 6; ++role)
        {
            Rig rig(soundKnob(kSoundForRole[role]), 0.0f, 1.0f, keyKnob(key), 1.0f, 0.7f);
            Captured c;
            capture(rig, c, 64);
            for (const Note& n : c.notes)
            {
                ++total;
                outOfKey += !n.inKey;
                const int p = pcOf(n);
                if (n.role == Role::kBass)
                {
                    ++bassNotes;
                    const bool chordal = p == n.chordPc[0] || p == n.chordPc[2];
                    // Approach: one scale step either side of the next chord's
                    // root, only late in the bar, always in key.
                    const int d = ((p - n.nextRootPc) % 12 + 12) % 12;
                    const bool approach = n.step >= 13 && n.inKey && (d == 1 || d == 2 || d == 10 || d == 11);
                    approaches += !chordal && approach;
                    badBass += !chordal && !approach;
                }
                if (n.role == Role::kPad)
                {
                    ++padNotes;
                    // The suspension style uses a 4th (or a 2nd where the scale's 4th is a tritone).
                    const int above = ((p - n.chordPc[0]) % 12 + 12) % 12;
                    bool ok = n.inKey && (above == 5 || above == 2);
                    for (int t = 0; t < 4; ++t) ok = ok || p == n.chordPc[t];
                    badPad += !ok;
                }
            }
        }
    }
    std::printf("  notes outside the key: %d of %d\n", outOfKey, total);
    std::printf("  bass notes that aren't root, fifth or an approach into the next chord: %d of %d (%d approaches)\n",
                badBass, bassNotes, approaches);
    std::printf("  pad notes that aren't chord tones (or the suspension): %d of %d\n", badPad, padNotes);
    check(outOfKey == 0, "every note in key");
    check(badBass == 0, "bass on roots, fifths and approach notes");
    check(badPad == 0, "pad on chord tones");
}

// ------------------------------------------------------------------- roles
std::set<int> onsetSteps(const Captured& c)
{
    std::set<int> s;
    for (const Note& n : c.notes) s.insert(n.bar * 16 + n.step);
    return s;
}

void roles()
{
    std::printf("\nEach part plays like its role (same seed and settings, density 0.5, 8 bars, A minor)\n");
    std::printf("  %-6s %6s %8s %10s %10s %11s %8s\n", "part", "notes", "on kicks", "avg length", "pitch (avg)", "avg leap", "per bar");
    Captured caps[6];
    for (int role = 0; role < 6; ++role)
    {
        Rig rig(soundKnob(kSoundForRole[role]), 0.0f, 0.0f, keyKnob(21), 0.5f, 0.7f);
        capture(rig, caps[role], 8);
        const auto& ns = caps[role].notes;
        int onKick = 0, nonDownbeat = 0;
        double len = 0.0, pitch = 0.0, leap = 0.0;
        int leaps = 0;
        std::set<int> onsets;
        for (size_t i = 0; i < ns.size(); ++i)
        {
            len += ns[i].ev.lengthSteps;
            pitch += static_cast<double>(ns[i].ev.midi);
            onsets.insert(ns[i].bar * 16 + ns[i].step);
            if (ns[i].step != 0)
            {
                ++nonDownbeat;
                onKick += ns[i].kick;
            }
            if (i > 0 && ns[i].bar * 16 + ns[i].step != ns[i - 1].bar * 16 + ns[i - 1].step)
            {
                leap += std::fabs(static_cast<double>(ns[i].ev.midi - ns[i - 1].ev.midi));
                ++leaps;
            }
        }
        const double n = static_cast<double>(ns.size());
        const double kickShare = nonDownbeat ? static_cast<double>(onKick) / nonDownbeat : 0.0;
        std::printf("  %-6s %6zu %7.0f%% %10.1f %11.1f %11.1f %8.1f\n", kRoleNames[role], ns.size(), 100.0 * kickShare,
                    len / n, pitch / n, leaps ? leap / leaps : 0.0, static_cast<double>(onsets.size()) / 8.0);

        switch (static_cast<Role>(role))
        {
            case Role::kBass:
                check(kickShare > 0.5, "bass should sit mostly on the groove's kicks");
                check(len / n <= 2.0, "bass notes should be short and punchy");
                check(pitch / n < 50.0, "bass should be low");
                break;
            case Role::kKeys:
                check(kickShare < 0.25, "keys should comp between the kicks");
                break;
            case Role::kPad:
            {
                bool longOnly = true;
                for (const Note& x : ns) longOnly = longOnly && x.ev.lengthSteps >= 8 && (x.step == 0 || x.step == 8);
                check(longOnly, "pad should only play long notes on the bar or half bar");
                break;
            }
            case Role::kLead:
                check(leaps && leap / leaps < 4.5, "lead should move mostly by step");
                break;
            case Role::kBells:
                check(static_cast<double>(onsets.size()) / 8.0 <= 3.5, "bells should be sparse (two or three a bar)");
                check(len / n >= 6.0, "bells should ring long");
                break;
            default:
                break;
        }
    }
    // Do the parts actually differ? Rhythm overlap (Jaccard) between parts.
    std::printf("  rhythm overlap between parts (shared onsets / all onsets):\n");
    double worst = 0.0;
    const char* worstPair = "";
    static std::string pairName;
    for (int a = 0; a < 6; ++a)
    {
        for (int b = a + 1; b < 6; ++b)
        {
            const auto sa = onsetSteps(caps[a]), sb = onsetSteps(caps[b]);
            int inter = 0;
            for (int x : sa) inter += sb.count(x) > 0;
            const double jac = static_cast<double>(inter) / static_cast<double>(sa.size() + sb.size() - static_cast<size_t>(inter));
            if (jac > worst && !(a == static_cast<int>(Role::kPad) || b == static_cast<int>(Role::kPad)))
            {
                worst = jac;
                pairName = std::string(kRoleNames[a]) + " / " + kRoleNames[b];
                worstPair = pairName.c_str();
            }
        }
    }
    const auto bassOn = onsetSteps(caps[0]), keysOn = onsetSteps(caps[2]);
    int both = 0;
    for (int x : keysOn) both += bassOn.count(x) > 0 && (x % 16) != 0;
    std::printf("    most similar pair (pads aside): %s at %.0f%%\n", worstPair, 100.0 * worst);
    std::printf("    keys stabs landing on a bass hit (beat 1 aside): %d of %zu\n", both, keysOn.size());
    check(worst < 0.6, "no two parts should share most of their rhythm");
}

// -------------------------------------------------------- evolve, density
std::vector<std::vector<int>> barGrid(const Captured& c, int bars)
{
    std::vector<std::vector<int>> g(static_cast<size_t>(bars), std::vector<int>(16, -1));
    for (const Note& n : c.notes)
    {
        if (n.bar < bars) g[static_cast<size_t>(n.bar)][static_cast<size_t>(n.step)] = static_cast<int>(n.ev.midi);
    }
    return g;
}

void evolveAndDensity()
{
    std::printf("\nEvolve (lead, 32 bars): step slots that differ from one 4-bar cycle earlier\n");
    int changed[3] = {};
    const float evolves[] = { 0.0f, 0.5f, 1.0f };
    for (int k = 0; k < 3; ++k)
    {
        Rig rig(soundKnob(2), 0.0f, evolves[k], keyKnob(0), 0.6f, 0.7f); // arp: no melodic memory
        Captured c;
        capture(rig, c, 32);
        const auto g = barGrid(c, 32);
        for (size_t b = 4; b < g.size(); ++b)
            for (size_t st = 0; st < 16; ++st)
                changed[k] += g[b][st] != g[b - 4][st];
        std::printf("  evolve %.1f: %3d of %d\n", static_cast<double>(evolves[k]), changed[k], 28 * 16);
    }
    check(changed[0] == 0, "evolve 0 should be a fixed loop");
    check(changed[1] > 0 && changed[2] > changed[1], "more evolve should change more");

    std::printf("\nDensity (16 bars, evolve 0): onsets per part\n");
    for (int role = 0; role < 6; ++role)
    {
        std::printf("  %-6s", kRoleNames[role]);
        int prev = -1;
        bool monotonic = true;
        for (float d = 0.0f; d <= 1.0001f; d += 0.25f)
        {
            Rig rig(soundKnob(kSoundForRole[role]), 0.0f, 0.0f, keyKnob(0), d, 0.7f);
            Captured c;
            capture(rig, c, 16);
            const int n = static_cast<int>(onsetSteps(c).size());
            std::printf(" %5d", n);
            monotonic = monotonic && n >= prev;
            prev = n;
        }
        std::printf("\n");
        check(monotonic, "more density should never mean fewer notes");
    }
}

// ------------------------------------------------------------- continuity
void harmonyContinuity()
{
    std::printf("\nSwitching sound: piano for 6 bars, then Sub Bass\n");
    auto run = [](bool switchToBass, std::vector<int>& roots, int& bassOk, int& bassTotal, int& keysBefore, int& bassAfter) {
        Rig rig(soundKnob(4), 0.0f, 0.6f, keyKnob(9), 0.6f, 0.7f);
        Captured c;
        attach(rig, c);
        std::vector<float> l(kBlock), r(kBlock);
        const float barSec = 240.0f / rig.e.bpm();
        const size_t switchAt = static_cast<size_t>(6.0f * barSec * kFs) / kBlock * kBlock;
        const size_t total = static_cast<size_t>(16.0f * barSec * kFs);
        int lastBar = -1;
        for (size_t i = 0; i < total; i += kBlock)
        {
            if (switchToBass && i == switchAt) rig.turn(0, soundKnob(0));
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            rig.e.process(l.data(), r.data(), kBlock);
            const int bar = static_cast<int>(static_cast<float>(i) / (barSec * kFs));
            if (bar != lastBar)
            {
                lastBar = bar;
                roots.push_back(rig.e.sequencer().chordPitchClass(0));
            }
        }
        for (const Note& n : c.notes)
        {
            keysBefore += n.role == Role::kKeys;
            if (n.role == Role::kBass)
            {
                ++bassTotal;
                ++bassAfter;
                const int p = pcOf(n);
                const int d = ((p - n.nextRootPc) % 12 + 12) % 12;
                bassOk += p == n.chordPc[0] || p == n.chordPc[2] || (n.step >= 13 && (d == 1 || d == 2 || d == 10 || d == 11));
            }
        }
    };
    std::vector<int> refRoots, swRoots;
    int a = 0, b = 0, c = 0, d = 0, bassOk = 0, bassTotal = 0, keys = 0, bassAfter = 0;
    run(false, refRoots, a, b, c, d);
    run(true, swRoots, bassOk, bassTotal, keys, bassAfter);
    std::printf("  chord roots per bar, piano only : ");
    for (int r : refRoots) std::printf("%d ", r);
    std::printf("\n  chord roots per bar, with switch: ");
    for (int r : swRoots) std::printf("%d ", r);
    std::printf("\n  before the switch %d keys notes, after it %d bass notes (%d on the chords)\n", keys, bassAfter, bassOk);
    check(refRoots == swRoots, "switching sound must not change the progression");
    check(bassTotal > 0 && bassOk == bassTotal, "bass after the switch follows the chords");
}

void keyChange()
{
    std::printf("\nKey change mid-bar waits for the bar line\n");
    Rig rig(soundKnob(7), 0.0f, 0.0f, keyKnob(0), 1.0f, 0.7f);
    Captured c;
    attach(rig, c);
    const float barSec = 240.0f / rig.e.bpm();
    rig.idle(1.5f * barSec);
    rig.e.flipPage();
    rig.set(0, keyKnob(6)); // F# major
    rig.e.flipPage();
    const size_t mark = c.notes.size();
    const int markBar = c.notes.empty() ? 0 : c.notes.back().bar;
    rig.idle(2.0f * barSec);
    int restOfBarWrong = 0, after = 0, afterRight = 0;
    auto inMajor = [](int midi, int root) {
        const int rel = ((midi - root) % 12 + 12) % 12;
        return rel == 0 || rel == 2 || rel == 4 || rel == 5 || rel == 7 || rel == 9 || rel == 11;
    };
    for (size_t i = mark; i < c.notes.size(); ++i)
    {
        const Note& n = c.notes[i];
        if (n.bar == markBar) restOfBarWrong += !inMajor(static_cast<int>(n.ev.midi), 0);
        else
        {
            ++after;
            afterRight += inMajor(static_cast<int>(n.ev.midi), 6);
        }
    }
    std::printf("  rest of the bar out of C major: %d; after the bar line in F# major: %d of %d\n", restOfBarWrong, afterRight, after);
    check(restOfBarWrong == 0, "key change should wait for the bar line");
    check(after > 0 && afterRight == after, "after the bar line, everything in the new key");
}

// --------------------------------------------------- footswitch gestures
void footswitch()
{
    std::printf("\nFootswitch: lone press regenerates, repeated presses tap tempo, hold flips pages\n");
    {
        Rig rig(soundKnob(7), 0.0f, 0.0f, keyKnob(0), 0.6f, 0.7f);
        Captured c;
        attach(rig, c);
        const float barSec = 240.0f / rig.e.bpm();
        rig.idle(2.25f * barSec);                 // into bar 3
        const uint32_t g0 = rig.e.generation();
        rig.e.press();
        rig.idle(1.0f);
        const bool waitingAfter1s = rig.e.regeneratePending() && rig.e.generation() == g0;
        rig.idle(2.0f * barSec);
        const bool regenerated = rig.e.generation() == g0 + 1 && !rig.e.regeneratePending();
        // It landed on a bar line: the first note after the change is on step 0.
        const auto g = barGrid(c, 8);
        int barsDiffer = 0;
        for (int st = 0; st < 16; ++st) barsDiffer += g[1][static_cast<size_t>(st)] != g[5][static_cast<size_t>(st)];
        std::printf("  lone press: waiting for the bar line after 1 s: %s, regenerated: %s, bar 6 vs bar 2 differs in %d steps\n",
                    waitingAfter1s ? "yes" : "NO", regenerated ? "yes" : "NO", barsDiffer);
        check(waitingAfter1s && regenerated, "a lone press should regenerate at the next bar line");
        check(barsDiffer > 0, "regenerating should change the part");
        check(std::fabs(rig.e.bpm() - 100.0f) < 0.01f, "a lone press shouldn't change tempo");
    }
    {
        Rig rig(soundKnob(7), 0.0f, 0.0f, keyKnob(0), 0.6f, 0.7f);
        tapTo120(rig);
        rig.idle(4.0f);
        std::printf("  four presses 0.5 s apart: %.1f BPM, regenerations: %u\n", static_cast<double>(rig.e.bpm()), rig.e.generation());
        check(std::fabs(rig.e.bpm() - 120.0f) < 0.1f && rig.e.generation() == 0, "tapping sets tempo and doesn't regenerate");
    }
    {
        Rig rig(soundKnob(7), 0.0f, 0.0f, keyKnob(0), 0.6f, 0.7f);
        rig.e.press(); // SDK may send a press at the start of a hold
        rig.idle(0.6f);
        rig.e.hold();
        rig.idle(4.0f);
        std::printf("  press then hold: page %d, %.1f BPM, regenerations: %u\n", rig.e.page(), static_cast<double>(rig.e.bpm()), rig.e.generation());
        check(rig.e.page() == 1 && rig.e.generation() == 0 && std::fabs(rig.e.bpm() - 100.0f) < 0.01f,
              "a hold flips the page and nothing else");
    }
    {
        TapTempo t;
        auto at = [](double s) { return static_cast<uint64_t>(s * kFs); };
        t.tap(at(0.0)); t.tap(at(0.5)); t.tap(at(1.0)); t.tap(at(1.5));
        t.tap(at(1.9));
        t.cancelLastTap();
        const float afterHold = t.bpm();
        t.tap(at(10.0)); t.tap(at(10.4));
        const float afterReset = t.bpm();
        t.tap(at(10.45));
        std::printf("  tap tempo: cancelled tap restores %.1f, fresh count %.1f, bounce ignored %.1f\n",
                    static_cast<double>(afterHold), static_cast<double>(afterReset), static_cast<double>(t.bpm()));
        check(std::fabs(afterHold - 120.0f) < 0.1f && std::fabs(afterReset - 150.0f) < 0.1f && std::fabs(t.bpm() - 150.0f) < 0.1f,
              "tap tempo edge cases");
    }
}

// ---------------------------------------------------------------- character
float rmsDb(const std::vector<float>& x, size_t from = 0)
{
    double a = 0.0;
    for (size_t i = from; i < x.size(); ++i) a += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    return static_cast<float>(10.0 * std::log10(a / static_cast<double>(x.size() - from) + 1e-20));
}

void character()
{
    std::printf("\nCHARACTER: eight variants per sound (how different, and how loud after auto-level)\n");
    std::printf("  %-9s %-28s %s\n", "sound", "FM ratio / VA mix per variant", "level spread (dB, bars 5-8)");
    for (int s = 0; s < kSoundCount; ++s)
    {
        std::printf("  %-9s ", kSoundNames[s]);
        std::set<std::string> fingerprints;
        for (int v = 0; v < kCharacterCount; ++v)
        {
            const SoundParams p = characterVariant(s, v);
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.2f/%.2f/%.0f/%.2f", static_cast<double>(p.fmRatio), static_cast<double>(p.vaMix),
                          static_cast<double>(p.cutoffHz), static_cast<double>(p.attack));
            fingerprints.insert(buf);
            std::printf("%s%.1f/%.1f", v ? " " : "", static_cast<double>(p.fmRatio), static_cast<double>(p.vaMix));
        }
        float lo = 1e9f, hi = -1e9f;
        for (int v = 0; v < kCharacterCount; ++v)
        {
            Rig rig(soundKnob(s), charKnob(v), 0.2f, keyKnob(21), 0.55f, 0.8f);
            tapTo120(rig);
            std::vector<float> l(static_cast<size_t>(16 * kFs), 0.0f), r = l;
            rig.run(l, r);
            const float db = rmsDb(l, static_cast<size_t>(8 * kFs));
            lo = std::fmin(lo, db);
            hi = std::fmax(hi, db);
        }
        std::printf("  %5.1f\n", static_cast<double>(hi - lo));
        check(fingerprints.size() == kCharacterCount, "every CHARACTER position should be a different sound");
        check(hi - lo < 6.5f, "auto-level should keep variants within ~6 dB");
    }
}

void abuse()
{
    std::printf("\nAbuse (NaN/huge input, knob slams, page flips, wild presses, no working memory)\n");
    Noise nz;
    float worst = 0.0f;
    bool finite = true;
    for (int trial = 0; trial < 24; ++trial)
    {
        Rig rig(0.5f + 0.5f * nz.next(), 0.5f + 0.5f * nz.next(), 0.5f + 0.5f * nz.next(), 0.5f + 0.5f * nz.next(),
                0.5f + 0.5f * nz.next(), 1.0f, trial % 4 != 0);
        const size_t n = 3 * kFs;
        std::vector<float> l(n), r(n);
        for (size_t i = 0; i < n; ++i)
        {
            l[i] = (i % 777 == 0) ? NAN : ((i / 9000) % 2 ? 0.9f * nz.next() : 0.0f);
            r[i] = (i % 5003 == 0) ? INFINITY : l[i];
        }
        for (size_t i = 0; i < n; i += kBlock)
        {
            const size_t blk = i / kBlock;
            if (blk % 53 == 0) rig.e.setKnob(static_cast<int>(blk % 3), 0.5f + 0.5f * nz.next());
            if (blk % 211 == 0) rig.e.hold();
            if (blk % 37 == 0) rig.e.press();
            rig.e.process(&l[i], &r[i], kBlock);
        }
        for (size_t i = 0; i < n; ++i)
        {
            finite = finite && std::isfinite(l[i]) && std::isfinite(r[i]);
            worst = std::fmax(worst, std::fmax(std::fabs(l[i]), std::fabs(r[i])));
        }
    }
    std::printf("  worst |out| %.4f, all finite: %s\n", static_cast<double>(worst), finite ? "yes" : "NO");
    check(finite, "output finite");
    check(worst < 1.0f, "output inside (-1, 1)");
}

// ----------------------------------------------------------------- renders
void renders()
{
    std::printf("\nRenders (120 BPM, A minor, density 0.55, evolve 0.3) -> build/host/*.wav\n");
    const float d = 0.55f, ev = 0.3f;
    for (int s = 0; s < kSoundCount; ++s)
    {
        Rig rig(soundKnob(s), 0.0f, ev, keyKnob(21), d, 0.8f);
        tapTo120(rig);
        std::vector<float> l(static_cast<size_t>(8 * 2 * kFs), 0.0f), r = l;
        rig.run(l, r);
        std::string name = kSoundNames[s];
        for (char& ch : name) if (ch == ' ' || ch == '.') ch = '_';
        char path[96];
        std::snprintf(path, sizeof path, "build/host/%02d_%s.wav", s + 1, name.c_str());
        writeWav(path, l, r);
        float peak = 0.0f;
        for (float v : l) peak = std::fmax(peak, std::fabs(v));
        std::printf("  %-9s rms %6.1f dB  peak %.3f  auto-level %+.1f dB\n", kSoundNames[s], static_cast<double>(rmsDb(l)),
                    static_cast<double>(peak), static_cast<double>(rig.e.autoLevelDb()));
    }
    // A band: four Looms on the same settings, one per part.
    {
        const int parts[] = { 0, 4, 2, 6 }; // sub bass, piano, pluck, pad
        const float mixGain[] = { 0.55f, 0.45f, 0.35f, 0.35f };
        std::vector<float> L(static_cast<size_t>(16 * 2 * kFs), 0.0f), R = L;
        for (int k = 0; k < 4; ++k)
        {
            Rig rig(soundKnob(parts[k]), 0.0f, ev, keyKnob(21), d, 0.8f);
            tapTo120(rig);
            std::vector<float> l(L.size(), 0.0f), r = l;
            rig.run(l, r);
            for (size_t i = 0; i < L.size(); ++i)
            {
                L[i] += mixGain[k] * l[i];
                R[i] += mixGain[k] * r[i];
            }
        }
        writeWav("build/host/09_band_bass_piano_pluck_pad.wav", L, R);
    }
    // One Loom switching parts every 4 bars: piano, sub bass, pad, lead.
    {
        Rig rig(soundKnob(4), 0.0f, ev, keyKnob(21), d, 0.8f);
        tapTo120(rig);
        std::vector<float> l(static_cast<size_t>(16 * 2 * kFs), 0.0f), r = l;
        const int order[] = { 4, 0, 6, 7 };
        for (size_t i = 0; i < l.size(); i += kBlock)
        {
            if (i % static_cast<size_t>(8 * kFs) == 0) rig.turn(0, soundKnob(order[i / static_cast<size_t>(8 * kFs)]));
            rig.e.process(&l[i], &r[i], kBlock);
        }
        writeWav("build/host/10_switching_parts.wav", l, r);
    }
    // CHARACTER tour on the sub bass: two bars per variant.
    {
        Rig rig(soundKnob(0), 0.0f, ev, keyKnob(21), d, 0.8f);
        tapTo120(rig);
        std::vector<float> l(static_cast<size_t>(16 * 2 * kFs), 0.0f), r = l;
        for (size_t i = 0; i < l.size(); i += kBlock)
        {
            if (i % static_cast<size_t>(4 * kFs) == 0) rig.turn(1, charKnob(static_cast<int>(i / static_cast<size_t>(4 * kFs))));
            rig.e.process(&l[i], &r[i], kBlock);
        }
        writeWav("build/host/11_bass_character_tour.wav", l, r);
    }
    // Regenerate every 4 bars on the arp.
    {
        Rig rig(soundKnob(2), 0.0f, 0.0f, keyKnob(21), 0.65f, 0.8f);
        tapTo120(rig);
        rig.idle(4.0f); // let the tap window close
        std::vector<float> l(static_cast<size_t>(16 * 2 * kFs), 0.0f), r = l;
        for (size_t i = 0; i < l.size(); i += kBlock)
        {
            if (i % static_cast<size_t>(8 * kFs) == static_cast<size_t>(4 * kFs)) rig.e.press();
            rig.e.process(&l[i], &r[i], kBlock);
        }
        writeWav("build/host/12_arp_regenerating.wav", l, r);
    }
}

void timing()
{
    Rig rig(soundKnob(6), charKnob(5), 1.0f, keyKnob(0), 1.0f, 0.8f);
    std::vector<float> l(static_cast<size_t>(20 * kFs), 0.0f), r = l;
    const auto t0 = std::chrono::steady_clock::now();
    rig.run(l, r);
    const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("\nHost speed (pad, full density, 6 voices): %.0fx realtime\n", 20.0 / sec);
}
} // namespace

int main()
{
    std::printf("Loom host test bench\n");
    tuning();
    aliasing();
    voiceSteal();
    theory();
    roles();
    evolveAndDensity();
    harmonyContinuity();
    keyChange();
    footswitch();
    character();
    abuse();
    renders();
    timing();
    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
