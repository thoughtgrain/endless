#pragma once

// Tempo-synced stereo ping-pong delay (dotted eighth), with a darkening
// lowpass in the feedback path so repeats sit behind the dry sequence.
// Delay time glides when the tempo changes, which gives a short, tape-like
// pitch bend instead of a click.

#include "DspMath.h"

namespace loom
{

class SpaceDelay
{
  public:
    static constexpr int kSize = 131072; // per channel, 2.7 s, power of two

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
        pos = 0;
        lpL = lpR = 0.0f;
    }

    void setTimeSamples(float t) { targetTime = clampf(t, 64.0f, static_cast<float>(kSize - 4)); }

    // Mono send in, stereo wet out.
    void process(float send, float& outL, float& outR)
    {
        if (!bufL)
        {
            outL = outR = 0.0f;
            return;
        }
        time += kGlide * (targetTime - time);
        const float dl = read(bufL, time);
        const float dr = read(bufR, time);
        lpL += kDamp * (dl - lpL);
        lpR += kDamp * (dr - lpR);
        // Ping-pong: input enters left, each side feeds the other.
        bufL[pos] = send + lpR * kFeedback;
        bufR[pos] = lpL * kFeedback;
        pos = (pos + 1) & kMask;
        outL = dl;
        outR = dr;
    }

  private:
    float read(const float* buf, float delay) const
    {
        const float p = static_cast<float>(pos) - delay;
        const float fl = std::floor(p);
        const int i = static_cast<int>(fl);
        const float t = p - fl;
        const float a = buf[i & kMask];
        const float b = buf[(i + 1) & kMask];
        return a + t * (b - a);
    }

    static constexpr int kMask = kSize - 1;
    static constexpr float kFeedback = 0.42f;
    static constexpr float kDamp = 0.32f;                       // ~3 kHz one-pole
    static constexpr float kGlide = 1.0f / (0.15f * kSampleRate); // 150 ms time glide

    float* bufL = nullptr;
    float* bufR = nullptr;
    int pos = 0;
    float time = 18000.0f, targetTime = 18000.0f;
    float lpL = 0.0f, lpR = 0.0f;
};

} // namespace loom
