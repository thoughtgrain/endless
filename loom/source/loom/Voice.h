#pragma once

// One synth voice: 2-op FM + virtual analog, filter, envelopes.
//
//   carrier sine ◄── modulator sine × index env      (FM half)
//   saw/pulse A + saw/pulse B, detuned, PolyBLEP      (VA half)
//          └──── vaMix blend ────┘ + noise burst
//                     ▼
//          TPT lowpass (cutoff env, key tracking, TONE)
//                     ▼
//               amp ADSR × velocity

#include "DspMath.h"
#include "Sounds.h"

namespace loom
{

class Voice
{
  public:
    void start(float midiNote, float velocity, int lengthSamples, const SoundParams& p, uint32_t seed)
    {
        // Taking over a voice that's still sounding: hold its last output
        // and fade that out over ~1 ms, instead of jumping to zero (a click).
        declick = active ? lastOut : 0.0f;
        note = midiNote;
        vel = velocity;
        gateSamples = lengthSamples;
        stage = Stage::kAttack;
        amp = 0.0f;
        fmEnv = 1.0f;
        filtEnv = 1.0f;
        noiseEnv = 1.0f;
        noise.state = seed | 1u;
        // Random start phases on the VA pair so stacked voices don't phase.
        pA = 0.5f + 0.5f * noise.next();
        pB = 0.5f + 0.5f * noise.next();
        pc = 0.0f;
        pm = 0.0f;
        ic1 = ic2 = 0.0f;
        params = p;
        prepare();
        age = 0;
        active = true;
    }

    void release()
    {
        if (active && stage != Stage::kRelease)
        {
            stage = Stage::kRelease;
        }
    }

    // Change the sound mid-note (SOUND knob turning) without restarting.
    // The FM ratio stays what the note started with: changing it on a
    // sounding note sweeps the sidebands.
    void setParams(const SoundParams& p)
    {
        const float ratio = params.fmRatio;
        params = p;
        params.fmRatio = ratio;
        prepare();
    }

    bool isActive() const { return active; }
    int ageSamples() const { return age; }
    float level() const { return amp; }

    float process()
    {
        float tail = 0.0f;
        if (declick != 0.0f)
        {
            tail = declick;
            declick *= kDeclickMul;
            if (std::fabs(declick) < 1.0e-5f)
            {
                declick = 0.0f;
            }
        }
        if (!active)
        {
            return tail;
        }
        ++age;
        if (gateSamples > 0 && --gateSamples == 0)
        {
            release();
        }

        // --- envelopes ------------------------------------------------------
        switch (stage)
        {
            case Stage::kAttack:
                amp += attackRate;
                if (amp >= 1.0f)
                {
                    amp = 1.0f;
                    stage = Stage::kDecay;
                }
                break;
            case Stage::kDecay:
                amp = params.sustain + (amp - params.sustain) * decayMul;
                break;
            case Stage::kRelease:
                amp *= releaseMul;
                if (amp < 1.0e-4f)
                {
                    active = false;
                    lastOut = 0.0f;
                    return tail;
                }
                break;
        }
        fmEnv = params.fmSustain + (fmEnv - params.fmSustain) * fmDecayMul;
        filtEnv *= filtDecayMul;
        noiseEnv *= noiseDecayMul;

        // --- oscillators ----------------------------------------------------
        // FM: carrier phase-modulated by the modulator. Index scales down for
        // high notes so bright FM sounds don't alias.
        const float index = params.fmIndex * fmEnv * indexScale;
        const float mod = SineTable::lookup(pm) * index * (1.0f / (2.0f * kPi));
        const float fm = SineTable::lookup(pc + mod);
        pc += incC;
        pm += incM;
        pc -= std::floor(pc);
        pm -= std::floor(pm);

        float va = 0.0f;
        if (params.vaMix > 0.001f)
        {
            va = 0.5f * (vaOsc(pA, incA) + vaOsc(pB, incB));
        }

        float x = fm + params.vaMix * (va - fm) + params.noise * noiseEnv * noise.next();

        // --- filter (coefficients every 8 samples) --------------------------
        if ((age & 7) == 0)
        {
            updateFilter();
        }
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;

        lastOut = v2 * amp * vel * params.gain;
        return lastOut + tail;
    }

  private:
    enum class Stage
    {
        kAttack,
        kDecay,
        kRelease
    };

    void prepare()
    {
        const float hz = midiToHz(note);
        incC = hz / kSampleRate;
        incM = incC * params.fmRatio;
        const float det = std::exp2(params.vaDetune * (0.5f / 1200.0f));
        incA = incC * det;
        incB = incC / det;
        // Keep the FM sidebands (roughly (index+1) x modulator) under ~16 kHz.
        const float modHz = hz * params.fmRatio;
        const float maxIndex = 16000.0f / (modHz > 1.0f ? modHz : 1.0f) - 1.0f;
        indexScale = params.fmIndex > maxIndex && params.fmIndex > 0.0f ? clampf(maxIndex, 0.0f, 50.0f) / params.fmIndex : 1.0f;
        keyOct = params.keyTrack * (note - 60.0f) / 12.0f;

        attackRate = 1.0f / (params.attack * kSampleRate);
        decayMul = std::exp(-1.0f / (params.decay * kSampleRate * 0.25f));
        releaseMul = std::exp(-1.0f / (params.release * kSampleRate * 0.25f));
        fmDecayMul = std::exp(-1.0f / (params.fmDecay * kSampleRate * 0.25f));
        filtDecayMul = std::exp(-1.0f / (params.filterDecay * kSampleRate * 0.25f));
        noiseDecayMul = std::exp(-1.0f / (params.noiseDecay * kSampleRate));
        updateFilter();
    }

    void updateFilter()
    {
        const float oct = params.filterEnv * filtEnv + keyOct;
        const float fc = clampf(params.cutoffHz * std::exp2(oct), 20.0f, 0.45f * kSampleRate);
        g = std::tan(kPi * fc / kSampleRate);
        k = 2.0f - 1.9f * params.resonance;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    // PolyBLEP saw, optionally blended toward a pulse (difference of two
    // saws half a cycle apart, shifted by the pulse width).
    float vaOsc(float& phase, float inc)
    {
        const float saw = 2.0f * phase - 1.0f - blep(phase, inc);
        float out = saw;
        if (params.vaShape > 0.001f)
        {
            float p2 = phase + params.pulseWidth;
            p2 -= std::floor(p2);
            const float saw2 = 2.0f * p2 - 1.0f - blep(p2, inc);
            const float pulse = saw - saw2; // DC from the pulse width is removed at the master bus
            out = saw + params.vaShape * (pulse - saw);
        }
        phase += inc;
        phase -= std::floor(phase);
        return out;
    }

    static float blep(float t, float dt)
    {
        if (t < dt)
        {
            t /= dt;
            return t + t - t * t - 1.0f;
        }
        if (t > 1.0f - dt)
        {
            t = (t - 1.0f) / dt;
            return t * t + t + t + 1.0f;
        }
        return 0.0f;
    }

    static constexpr float kDeclickMul = 0.979f; // ~1 ms time constant

    SoundParams params{};
    Noise noise;
    float lastOut = 0.0f, declick = 0.0f;
    Stage stage = Stage::kRelease;
    bool active = false;
    int age = 0;
    int gateSamples = 0;
    float note = 60.0f, vel = 1.0f;
    float amp = 0.0f, fmEnv = 0.0f, filtEnv = 0.0f, noiseEnv = 0.0f;
    float pc = 0.0f, pm = 0.0f, pA = 0.0f, pB = 0.0f;
    float incC = 0.0f, incM = 0.0f, incA = 0.0f, incB = 0.0f;
    float indexScale = 1.0f, keyOct = 0.0f;
    float attackRate = 1.0f, decayMul = 0.0f, releaseMul = 0.0f;
    float fmDecayMul = 0.0f, filtDecayMul = 0.0f, noiseDecayMul = 0.0f;
    float g = 0.0f, k = 1.4f, a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, ic1 = 0.0f, ic2 = 0.0f;
};

} // namespace loom
