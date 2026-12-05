#pragma once

// Chord freeze: a granular sustain of the last ~680 ms of chord output.
//
// While not frozen, the wet chord is written into a stereo capture buffer.
// On freeze, writing stops and four overlapping 200 ms grains loop random
// slices of what was captured. Random start points stop it sounding like a
// tape loop; the long Hann-like windows keep it a smooth pad.

#include "DspMath.h"

namespace strata
{

class Freeze
{
  public:
    static constexpr int kSize = 32768; // per channel, power of two

    void attach(float* left, float* right)
    {
        bufL = left;
        bufR = right;
        reset();
    }

    void reset()
    {
        if (bufL && bufR)
        {
            for (int i = 0; i < kSize; ++i)
            {
                bufL[i] = 0.0f;
                bufR[i] = 0.0f;
            }
        }
        writePos = 0;
        frozen = false;
        level = 0.0f;
        hopCount = 0;
        for (auto& g : grains)
        {
            g.active = false;
        }
    }

    void setFrozen(bool on)
    {
        if (on && !frozen)
        {
            hopCount = 0; // start the first grain immediately
        }
        frozen = on;
    }
    bool isFrozen() const { return frozen; }

    // 0..1 presence of the pad; the engine uses it to duck the live chord.
    float amount() const { return level; }

    void capture(float l, float r)
    {
        // Keep the buffer still while the pad is fading out too, otherwise
        // the tail would start reading brand-new audio mid-grain.
        if (!bufL || frozen || level > 0.0f)
        {
            return;
        }
        bufL[writePos] = l;
        bufR[writePos] = r;
        writePos = (writePos + 1) & kMask;
    }

    void process(float& outL, float& outR)
    {
        level += frozen ? kFadeIn * (1.0f - level) : -kFadeOut;
        if (level < 0.0f)
        {
            level = 0.0f;
        }
        if (!bufL || level <= 0.0f)
        {
            return;
        }

        if (--hopCount <= 0)
        {
            hopCount = kHop;
            for (auto& g : grains)
            {
                if (!g.active)
                {
                    g.active = true;
                    g.age = 0;
                    // Random slice of the capture, relative to the oldest sample.
                    const float u = 0.5f + 0.5f * noise.next();
                    g.start = (writePos + static_cast<int>(u * static_cast<float>(kSize - kGrain - 1))) & kMask;
                    break;
                }
            }
        }

        float l = 0.0f, r = 0.0f;
        for (auto& g : grains)
        {
            if (!g.active)
            {
                continue;
            }
            const float x = static_cast<float>(g.age) * (1.0f / static_cast<float>(kGrain));
            const float p = 4.0f * x * (1.0f - x);
            const float w = p * p;
            const int idx = (g.start + g.age) & kMask;
            l += w * bufL[idx];
            r += w * bufR[idx];
            if (++g.age >= kGrain)
            {
                g.active = false;
            }
        }
        outL += l * kGrainGain * level;
        outR += r * kGrainGain * level;
    }

  private:
    static constexpr int kMask = kSize - 1;
    static constexpr int kGrain = 9600; // 200 ms
    static constexpr int kHop = 2400;   // 4x overlap
    static constexpr float kGrainGain = 0.62f; // tuned so the pad matches the live chord level
    static constexpr float kFadeIn = 1.0f / (0.04f * kSampleRate);
    static constexpr float kFadeOut = 1.0f / (0.5f * kSampleRate);

    struct Grain
    {
        bool active = false;
        int start = 0;
        int age = 0;
    };

    float* bufL = nullptr;
    float* bufR = nullptr;
    int writePos = 0;
    bool frozen = false;
    float level = 0.0f;
    int hopCount = 0;
    Grain grains[5];
    Noise noise;
};

} // namespace strata
