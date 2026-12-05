#pragma once

// Loom: a generative synth for the Endless.
//
//   footswitch ─► press router ─┬─ 2+ presses: tap tempo ─► clock (16ths)
//                               └─ a lone press: regenerate at the next bar
//   clock ─► Sequencer (key, chords, groove, one part per role, evolve)
//                                      │ notes for the current sound's role
//                                      ▼
//   SOUND / CHARACTER ─► morph ─► 6 voices (FM + VA, filter, envelopes)
//                                      ▼
//      sum ─► DC block ─► auto-level ─┬────────────────► + ─► × LEVEL ─┐
//                             └► ping-pong delay (sound's send) ┘       ▼
//   instrument input ───────────────────────────────────────────► + ─► limiter ─► out
//
// The synth plays on top of whatever comes in; the input passes through dry.

#include "DspMath.h"
#include "KnobPages.h"
#include "Sequencer.h"
#include "Sounds.h"
#include "SpaceDelay.h"
#include "TapTempo.h"
#include "Voice.h"

namespace loom
{

class LoomEngine
{
  public:
    enum Param : int
    {
        kSound = 0,
        kCharacter = 1,
        kEvolve = 2,
        kKey = 3,
        kDensity = 4,
        kLevel = 5,
        kParamCount = 6,
    };

    static constexpr float kDefaults[kParamCount] = {
        4.0f / static_cast<float>(kSoundCount - 1),          // Piano
        0.0f,                                                // character: as designed
        0.3f,                                                // gentle evolution
        0.5f / static_cast<float>(Sequencer::kKeyCount),     // C major
        0.5f,                                                // medium density
        0.7f,                                                // level
    };

    static constexpr int kVoices = 6;
    static constexpr int kMemoryFloats = 2 * SpaceDelay::kSize;

    LoomEngine() : pages(kDefaults) {}

    void attachMemory(float* memory, int floats)
    {
        if (memory && floats >= kMemoryFloats)
        {
            delay.attach(memory, memory + SpaceDelay::kSize);
        }
    }

    void reset()
    {
        SineTable::init();
        seq.setKey(keyStep.update(pages.value(kKey), Sequencer::kKeyCount));
        seq.reset(0x5EEDu);
        delay.reset();
        stepCountdown = 0.0f;
        samplesElapsed = 0;
        dcState = 0.0f;
        limGain = 1.0f;
        beatFlash = 0;
        fastSq = 0.0f;
        slowSq = kTargetSq;
        agcGain = 1.0f;
        loneDeadline = 0;
        updateControls(true);
    }

    // --- controls -----------------------------------------------------------
    void setKnob(int knob, float v) { pages.setPhysical(knob, v); }
    void flipPage() { pages.flip(); }
    int page() const { return pages.currentPage(); }
    // Footswitch press. Every press is a tap (tap tempo needs two). A press
    // with no other press within 2 s before it and kLoneWindow after it is a
    // "lone press": it regenerates the patterns at the next bar line.
    void press()
    {
        tempo.tap(samplesElapsed);
        const bool recent = havePress && samplesElapsed - lastPress < kTapGapSamples;
        if (recent)
        {
            loneDeadline = 0; // it's tapping, not a lone press
        }
        else
        {
            loneDeadline = samplesElapsed + kLoneWindowSamples;
        }
        lastPress = samplesElapsed;
        havePress = true;
    }

    // Footswitch hold: flip pages. If the SDK sent a press at the start of
    // the hold, take back its tap and don't treat it as a lone press.
    void hold()
    {
        tempo.cancelLastTap();
        loneDeadline = 0;
        pages.flip();
    }

    void tap() { tempo.tap(samplesElapsed); }
    void cancelLastTap() { tempo.cancelLastTap(); }
    bool regeneratePending() const { return loneDeadline != 0 || seq.regeneratePending(); }
    uint32_t generation() const { return seq.generation(); }
    float autoLevelDb() const { return linToDb(agcGain); }

    float bpm() const { return tempo.bpm(); }
    bool onBeat() const { return beatFlash > 0; }
    bool onDownbeat() const { return beatFlash > 0 && downbeatFlash; }
    int soundIndex() const { return nearestSound; }
    int characterIndex() const { return characterIdx; }
    Role role() const { return sound.role; }
    const Sequencer& sequencer() const { return seq; }

    // Test hook: called with every note the sequencer starts.
    void (*noteSpy)(void* ctx, const NoteEvent& e, Role r) = nullptr;
    void* noteSpyCtx = nullptr;

    // --- audio --------------------------------------------------------------
    void process(float* left, float* right, int frames)
    {
        for (int n = 0; n < frames; ++n)
        {
            if (controlCountdown-- <= 0)
            {
                controlCountdown = kControlInterval - 1;
                updateControls(false);
            }

            // Clock: one sequencer step per sixteenth.
            stepCountdown -= 1.0f;
            if (stepCountdown <= 0.0f)
            {
                stepCountdown += stepSamples();
                runStep();
            }
            if (beatFlash > 0)
            {
                --beatFlash;
            }
            ++samplesElapsed;
            if (loneDeadline != 0 && samplesElapsed >= loneDeadline)
            {
                loneDeadline = 0;
                seq.requestRegenerate();
            }

            float synth = 0.0f;
            for (auto& v : voices)
            {
                synth += v.process();
            }
            synth *= kVoiceMix;

            // DC block (pulse-width DC, asymmetric FM).
            dcState += kDcCoef * (synth - dcState);
            synth -= dcState;

            // Auto-level: CHARACTER variants differ a lot in loudness. A slow,
            // gated RMS (only while notes are sounding, so density and rests
            // don't move it) nudges the bus toward the base sounds' level,
            // within +/-8 dB.
            const float sq = synth * synth;
            fastSq += kFastCoef * (sq - fastSq);
            if (fastSq > kGateSq)
            {
                slowSq += kSlowCoef * (sq - slowSq);
                const float want = clampf(std::sqrt(kTargetSq / (slowSq + 1.0e-12f)), kAgcMin, kAgcMax);
                agcGain += kAgcSmooth * (want - agcGain);
            }
            synth *= agcGain;

            float wetL = 0.0f, wetR = 0.0f;
            delay.process(synth * sound.space, wetL, wetR);

            const float lvl = levelGain;
            float inL = left[n], inR = right[n];
            if (!isFiniteF(inL) || !isFiniteF(inR))
            {
                inL = inR = 0.0f;
            }
            float outL = inL + (synth + wetL) * lvl;
            float outR = inR + (synth + wetR) * lvl;
            limit(outL, outR);
            if (!isFiniteF(outL) || !isFiniteF(outR))
            {
                for (auto& v : voices)
                {
                    v = Voice{};
                }
                delay.reset();
                outL = outR = 0.0f;
            }
            left[n] = outL;
            right[n] = outR;
        }
    }

  private:
    static constexpr int kControlInterval = 32;
    static constexpr float kVoiceMix = 0.3f;
    static constexpr float kDcCoef = 1.0f / (0.013f * kSampleRate); // ~12 Hz
    static constexpr float kCeiling = 0.89f;
    static constexpr float kLimRelease = 1.0f / (0.08f * kSampleRate);
    static constexpr int kBeatFlashSamples = static_cast<int>(0.07f * kSampleRate);
    static constexpr uint64_t kTapGapSamples = 2u * 48000u;               // presses closer than 2 s = tapping
    static constexpr uint64_t kLoneWindowSamples = 1600u * 48000u / 1000u; // wait 1.6 s for a second press
    // Auto-level. Target = the base sounds' bus level (they're matched).
    static constexpr float kTargetSq = 0.0115f;                // ~ -19.4 dB RMS on the synth bus
    static constexpr float kGateSq = 1.0e-5f;                  // ~ -50 dB: only measure while sounding
    static constexpr float kFastCoef = 1.0f / (0.02f * kSampleRate);
    static constexpr float kSlowCoef = 1.0f / (2.0f * kSampleRate);
    static constexpr float kAgcSmooth = 1.0f / (1.0f * kSampleRate);
    static constexpr float kAgcMin = 0.4f, kAgcMax = 2.5f;     // about +/-8 dB

    // Single precision on purpose: the M7's FPU has no double support.
    float stepSamples() const { return 15.0f * kSampleRate / tempo.bpm(); }

    void runStep()
    {
        const int stepInBar = seq.stepInBar();
        if (stepInBar % 4 == 0)
        {
            beatFlash = kBeatFlashSamples;
            downbeatFlash = stepInBar == 0;
        }

        NoteEvent notes[Sequencer::kMaxNotes];
        const int count = seq.step(sound.role, sound.octave, notes);
        const int stepLen = static_cast<int>(stepSamples());
        for (int i = 0; i < count; ++i)
        {
            Voice& v = allocate();
            v.start(notes[i].midi, notes[i].velocity, notes[i].lengthSteps * stepLen * 9 / 10, sound,
                    0x9E3779B9u * static_cast<uint32_t>(++noteCounter));
            if (noteSpy)
            {
                noteSpy(noteSpyCtx, notes[i], sound.role);
            }
        }
    }

    // Free voice first; otherwise steal the quietest, oldest one.
    Voice& allocate()
    {
        int best = 0;
        float bestScore = 1.0e9f;
        for (int i = 0; i < kVoices; ++i)
        {
            if (!voices[i].isActive())
            {
                return voices[i];
            }
            const float score = voices[i].level() - 1.0e-6f * static_cast<float>(voices[i].ageSamples());
            if (score < bestScore)
            {
                bestScore = score;
                best = i;
            }
        }
        return voices[best];
    }

    void updateControls(bool force)
    {
        const float soundKnob = pages.value(kSound);
        const float charKnob = pages.value(kCharacter);
        if (force || soundKnob != lastSoundKnob || charKnob != lastCharKnob)
        {
            lastSoundKnob = soundKnob;
            lastCharKnob = charKnob;
            // CHARACTER: eight variants, each on a plateau like SOUND, with
            // the gaps between them blending.
            const float pos = clampf(charKnob, 0.0f, 1.0f) * static_cast<float>(kCharacterCount - 1);
            const int v0 = static_cast<int>(pos) < kCharacterCount - 1 ? static_cast<int>(pos) : kCharacterCount - 2;
            float t = clampf((pos - static_cast<float>(v0) - 0.25f) / 0.5f, 0.0f, 1.0f);
            t = t * t * (3.0f - 2.0f * t);
            characterIdx = t < 0.5f ? v0 : v0 + 1;
            sound = morphSound(soundKnob, &nearestSound, v0, t);
            for (auto& v : voices)
            {
                if (v.isActive())
                {
                    v.setParams(sound);
                }
            }
        }
        seq.setEvolve(pages.value(kEvolve));
        seq.setDensity(pages.value(kDensity));
        seq.setKey(keyStep.update(pages.value(kKey), Sequencer::kKeyCount));
        const float l = pages.value(kLevel);
        levelGain = l * l * 1.4f; // squared: finer control at low levels
        // Dotted eighth = 3 sixteenths.
        delay.setTimeSamples(3.0f * stepSamples());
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
    SteppedKnob keyStep;
    Sequencer seq;
    TapTempo tempo;
    SpaceDelay delay;
    Voice voices[kVoices];
    SoundParams sound{};
    int nearestSound = 4;
    int characterIdx = 0;
    float lastSoundKnob = -1.0f, lastCharKnob = -1.0f;
    uint64_t lastPress = 0, loneDeadline = 0;
    bool havePress = false;
    float fastSq = 0.0f, slowSq = 0.0115f, agcGain = 1.0f;
    float levelGain = 0.7f;
    float stepCountdown = 0.0f;
    uint64_t samplesElapsed = 0;
    uint32_t noteCounter = 0;
    int controlCountdown = 0;
    int beatFlash = 0;
    bool downbeatFlash = false;
    float dcState = 0.0f;
    float limGain = 1.0f;
};

} // namespace loom
