#pragma once

// Strata: turns one incoming note into a 2-6 note chord.
//
//   in (L+R)/2 ─► RingBuffer ─┬─► voice 0 ─┐
//        │                    ├─► voice 1 ─┤   each voice: pitch shift + its own
//        │                    ├─►   ...   ─┼─► delay (strum + humanise), gain, pan
//        │                    └─► voice 5 ─┘            │
//        ├─► PitchTracker ── period (splice alignment), note changes,
//        │                    note number ─► KeyDetector (in-key chords)
//        └─► onset detector ─ new note → re-roll humanise offsets
//                                                       ▼
//   out = dry·cos(mix) + chord·sin(mix) + Freeze pad ──► limiter ──► out
//
// Knob values come from KnobPages (two pages of three). Everything derived
// from them is recomputed every kControlInterval samples.

#include "Chords.h"
#include "DspMath.h"
#include "Freeze.h"
#include "KeyDetector.h"
#include "KnobPages.h"
#include "PitchTracker.h"
#include "RingBuffer.h"
#include "ShifterVoice.h"

namespace strata
{

class StrataEngine
{
  public:
    // Page A: knobs 0-2, page B: knobs 3-5.
    enum Param : int
    {
        kChord = 0,
        kInversion = 1,
        kStrum = 2,
        kVoices = 3,
        kOffset = 4,
        kMix = 5,
        kParamCount = 6,
    };

    // Major triad, root position, no strum, light humanise, all chord.
    static constexpr float kDefaults[kParamCount] = {
        1.5f / static_cast<float>(kChordCount), // Major
        0.0f,                                    // root position
        0.5f,                                    // noon = no strum
        1.5f / 5.0f,                             // 3 voices
        0.15f,                                   // a touch of offset
        1.0f,                                    // 100 % chord
    };

    static constexpr int kRingSize = 32768;
    static constexpr int kMemoryFloats = kRingSize + 2 * Freeze::kSize;

    StrataEngine() : pages(kDefaults) {}

    // Big buffers live in the Endless working buffer. Without it Strata
    // passes audio through dry.
    void attachMemory(float* memory, int floats)
    {
        if (memory && floats >= kMemoryFloats)
        {
            ring.attach(memory, kRingSize);
            freeze.attach(memory + kRingSize, memory + kRingSize + Freeze::kSize);
            for (auto& v : voices)
            {
                v.setMaxDelay(static_cast<float>(kRingSize - 8));
            }
        }
    }

    void reset()
    {
        ring.clear();
        freeze.reset();
        pitch.reset();
        key.reset();
        noteNumber = -1;
        lastKeyChanges = 0;
        keyFlash = 0;
        fastEnv = slowEnv = 0.0f;
        holdoff = 0;
        limGain = 1.0f;
        for (int i = 0; i < kMaxVoices; ++i)
        {
            voiceGain[i] = 0.0f;
            rollHumanise(i);
        }
        controlCountdown = 0;
        updateControls();
        for (auto& v : voices)
        {
            v.snapPitch();
            v.reset();
        }
    }

    // --- controls -----------------------------------------------------------
    void setKnob(int knob, float v) { pages.setPhysical(knob, v); }
    void flipPage() { pages.flip(); }
    int page() const { return pages.currentPage(); }
    void toggleFreeze() { freeze.setFrozen(!freeze.isFrozen()); }
    bool isFrozen() const { return freeze.isFrozen(); }
    bool hasSignal() const { return slowEnv > kSignalFloor; }

    // For tests and the README: what the knobs currently resolve to.
    int chordIndex() const { return chordIdx; }
    int voiceCount() const { return voicing.count; }
    int inversion() const { return inversionIdx; }
    const Voicing& currentVoicing() const { return voicing; }
    float trackedPeriod() const { return pitch.period(); }
    bool inKeyChordSelected() const { return kChords[chordIdx].inKey; }
    bool keyLocked() const { return key.isLocked(); }
    int keyTonic() const { return key.tonic(); }
    int currentNote() const { return noteNumber; }
    bool keyJustChanged() const { return keyFlash > 0; }

    // --- audio --------------------------------------------------------------
    void process(float* left, float* right, int frames)
    {
        if (!ring.isAttached())
        {
            return; // dry pass-through until we have memory
        }
        for (int n = 0; n < frames; ++n)
        {
            if (controlCountdown-- <= 0)
            {
                controlCountdown = kControlInterval - 1;
                updateControls();
            }

            float inL = left[n], inR = right[n];
            if (!isFiniteF(inL) || !isFiniteF(inR))
            {
                inL = inR = 0.0f;
            }
            const float mono = 0.5f * (inL + inR);
            ring.write(mono);
            pitch.push(mono);
            if (pitch.consumeFrame())
            {
                trackNote();
            }
            if (keyFlash > 0)
            {
                --keyFlash;
            }

            if (detectOnset(mono) | pitch.consumeNoteChange())
            {
                for (int i = 0; i < kMaxVoices; ++i)
                {
                    rollHumanise(i);
                }
            }

            // Chord voices.
            const float period = pitch.period();
            float wetL = 0.0f, wetR = 0.0f;
            for (int i = 0; i < kMaxVoices; ++i)
            {
                voiceGain[i] += kGainSmooth * (voiceGainTarget[i] - voiceGain[i]);
                if (voiceGain[i] < 1.0e-4f && voiceGainTarget[i] == 0.0f)
                {
                    continue; // silent and staying silent: skip the work
                }
                const float s = voices[i].process(ring, period) * voiceGain[i];
                wetL += s * panL[i];
                wetR += s * panR[i];
            }
            wetL *= wetNorm;
            wetR *= wetNorm;

            // Freeze: capture the live chord, play the pad on top. While
            // frozen the live path is the dry signal so you can play over it.
            freeze.capture(wetL, wetR);
            const float f = freeze.amount();
            const float dryG = dryGain + (1.0f - dryGain) * f;
            const float wetG = wetGain * (1.0f - f);
            float outL = inL * dryG + wetL * wetG;
            float outR = inR * dryG + wetR * wetG;
            float padL = 0.0f, padR = 0.0f;
            freeze.process(padL, padR);
            outL += padL * wetGain;
            outR += padR * wetGain;

            limit(outL, outR);
            if (!isFiniteF(outL) || !isFiniteF(outR))
            {
                reset();
                outL = outR = 0.0f;
            }
            left[n] = outL;
            right[n] = outR;
        }
    }

  private:
    static constexpr int kControlInterval = 16;
    static constexpr float kMaxStrumMs = 70.0f;  // per voice step
    static constexpr float kMaxOffsetMs = 25.0f; // humanise timing
    static constexpr float kMaxDetuneCents = 12.0f;
    static constexpr float kMaxLevelDb = 3.0f;
    static constexpr float kStrumDeadZone = 0.06f;
    static constexpr float kStereoSpread = 0.7f;
    static constexpr float kSignalFloor = 0.003f; // ~ -50 dBFS
    static constexpr float kGainSmooth = 1.0f / (0.02f * kSampleRate);
    static constexpr float kCeiling = 0.89f;
    static constexpr float kLimRelease = 1.0f / (0.08f * kSampleRate);
    static constexpr float kFastRelease = 0.99896f; // ~20 ms
    static constexpr float kSlowCoef = 1.0f / (0.12f * kSampleRate);
    static constexpr int kOnsetHoldoff = static_cast<int>(0.08f * kSampleRate);
    static constexpr float kNoteHysteresis = 0.65f; // semitones
    static constexpr int kKeyFlashSamples = static_cast<int>(0.4f * kSampleRate);

    // Turn the tracked period into a MIDI note, with hysteresis so vibrato or
    // a slightly flat synth doesn't flicker between two notes, then feed the
    // key detector with that note's pitch class.
    void trackNote()
    {
        const float period = pitch.period();
        const bool voiced = period > 0.0f;
        if (voiced)
        {
            const float midi = 69.0f + 12.0f * std::log2(kSampleRate / (period * 440.0f));
            if (noteNumber < 0 || std::fabs(midi - static_cast<float>(noteNumber)) > kNoteHysteresis)
            {
                noteNumber = static_cast<int>(std::lround(midi));
            }
        }
        key.addFrame(voiced && noteNumber >= 0, noteNumber >= 0 ? noteNumber % 12 : -1, PitchTracker::kFrameSeconds);
        if (key.changeCount() != lastKeyChanges)
        {
            lastKeyChanges = key.changeCount();
            keyFlash = kKeyFlashSamples;
        }
    }

    void rollHumanise(int i)
    {
        humDelay[i] = 0.5f + 0.5f * noise.next(); // 0..1
        humDetune[i] = noise.next();              // -1..1
        humLevel[i] = 0.5f + 0.5f * noise.next(); // 0..1
    }

    // Fast-vs-slow envelope onset detector, for plucky and gated sounds.
    // (Legato pitch changes come from the PitchTracker instead.)
    bool detectOnset(float x)
    {
        const float a = std::fabs(x);
        fastEnv = a > fastEnv ? a : fastEnv * kFastRelease;
        slowEnv += kSlowCoef * (a - slowEnv);
        if (holdoff > 0)
        {
            --holdoff;
            return false;
        }
        if (fastEnv > kSignalFloor && fastEnv > 2.5f * slowEnv + 0.001f)
        {
            holdoff = kOnsetHoldoff;
            return true;
        }
        return false;
    }

    void updateControls()
    {
        chordIdx = chordStep.update(pages.value(kChord), kChordCount);
        const int count = kMinVoices + voiceStep.update(pages.value(kVoices), kMaxVoices - kMinVoices + 1);
        inversionIdx = inversionStep.update(pages.value(kInversion), count);
        if (kChords[chordIdx].inKey)
        {
            // Until a key is detected, treat the note you're playing as the
            // tonic (so Key Triad behaves like a major triad).
            const int notePc = noteNumber >= 0 ? noteNumber % 12 : 0;
            const int tonic = key.isLocked() ? key.tonic() : notePc;
            voicing = buildInKeyVoicing(chordIdx, tonic, notePc, count, inversionIdx);
        }
        else
        {
            voicing = buildVoicing(chordIdx, count, inversionIdx);
        }

        // Strum is bipolar: noon = off, clockwise = down-strum (low string
        // first), counter-clockwise = up-strum (high string first).
        const float t = pages.value(kStrum) * 2.0f - 1.0f;
        const float mag = clampf((std::fabs(t) - kStrumDeadZone) / (1.0f - kStrumDeadZone), 0.0f, 1.0f);
        const float strumSamples = mag * mag * kMaxStrumMs * 0.001f * kSampleRate;
        const bool down = t >= 0.0f;

        const float off = pages.value(kOffset);
        const float m = pages.value(kMix);
        dryGain = std::cos(0.5f * kPi * m);
        wetGain = std::sin(0.5f * kPi * m);
        wetNorm = 0.9f / std::sqrt(static_cast<float>(count));

        for (int i = 0; i < kMaxVoices; ++i)
        {
            if (i >= count)
            {
                voiceGainTarget[i] = 0.0f;
                continue;
            }
            const bool wasSilent = voiceGainTarget[i] == 0.0f && voiceGain[i] < 1.0e-3f;

            const float cents = humDetune[i] * off * kMaxDetuneCents;
            voices[i].setPitch(static_cast<float>(voicing.semis[i]), cents);
            if (wasSilent)
            {
                voices[i].snapPitch();
            }

            const int strumIdx = down ? i : count - 1 - i;
            const float humanDelay = humDelay[i] * off * kMaxOffsetMs * 0.001f * kSampleRate;
            voices[i].setBaseDelay(static_cast<float>(strumIdx) * strumSamples + humanDelay);

            voiceGainTarget[i] = dbToLin(-humLevel[i] * off * kMaxLevelDb);

            // Equal-power pan, low voices left, high voices right.
            const float pos = count > 1 ? (static_cast<float>(i) / static_cast<float>(count - 1)) * 2.0f - 1.0f : 0.0f;
            const float angle = (pos * kStereoSpread + 1.0f) * 0.25f * kPi;
            panL[i] = std::cos(angle) * 1.41421356f;
            panR[i] = std::sin(angle) * 1.41421356f;
        }
    }

    void limit(float& l, float& r)
    {
        const float al = std::fabs(l), ar = std::fabs(r);
        const float peak = al > ar ? al : ar;
        const float target = peak > kCeiling ? kCeiling / peak : 1.0f;
        limGain = target < limGain ? target : limGain + kLimRelease * (target - limGain);
        l = safety(l * limGain);
        r = safety(r * limGain);
    }

    static float safety(float x)
    {
        constexpr float kKnee = 0.9f, kHard = 0.98f;
        const float a = std::fabs(x);
        if (a <= kKnee)
        {
            return x;
        }
        const float t = clampf((a - kKnee) / (1.0f - kKnee), 0.0f, 1.0f);
        const float shaped = kKnee + (kHard - kKnee) * (t * (1.5f - 0.5f * t * t));
        return x > 0.0f ? shaped : -shaped;
    }

    KnobPages pages;
    SteppedKnob chordStep, voiceStep, inversionStep;
    RingBuffer ring;
    Freeze freeze;
    PitchTracker pitch;
    KeyDetector key;
    int noteNumber = -1;
    uint32_t lastKeyChanges = 0;
    int keyFlash = 0;
    ShifterVoice voices[kMaxVoices];
    Noise noise;

    Voicing voicing{};
    int chordIdx = 1;
    int inversionIdx = 0;

    float voiceGain[kMaxVoices] = {};
    float voiceGainTarget[kMaxVoices] = {};
    float panL[kMaxVoices] = {}, panR[kMaxVoices] = {};
    float humDelay[kMaxVoices] = {}, humDetune[kMaxVoices] = {}, humLevel[kMaxVoices] = {};

    float dryGain = 0.0f, wetGain = 1.0f, wetNorm = 0.5f;
    float fastEnv = 0.0f, slowEnv = 0.0f;
    int holdoff = 0;
    float limGain = 1.0f;
    int controlCountdown = 0;
};

} // namespace strata
