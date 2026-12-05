#pragma once

// One chord voice: a two-grain, pitch-synchronous delay-line pitch shifter.
//
// How it works
// ------------
// Reading a delay line whose delay changes by `a` samples per sample plays the
// input back at ratio r = 1 - a. A single read tap eventually runs out of
// room, so it has to jump back (a "splice"). Two overlapping grains with
// smooth windows hide each jump.
//
// The trick that keeps synths and bass clean: the two overlapping grains are
// always span/2 apart, and span/2 is snapped to a whole number of input
// periods (from PitchTracker). So the grains being crossfaded are in phase:
// no comb filtering, no warble, and no pitch drift from the crossfade sliding
// the phase. Unvoiced input falls back to a fixed 20 ms span.
//
// Latency: a shifted voice reads somewhere between `base` and `base + span`
// behind the input, so on average it lags by about span/2. With aligned
// splices the span is usually two input cycles, so ~1 cycle of lag (9 ms at
// 110 Hz, 24 ms at 41 Hz).
//
// Grain length is span / |a|, never shorter than 12 ms (that caps the splice
// rate on big shifts like +24, which widens the span instead). Tiny detunes,
// where an aligned grain would run longer than 480 ms, use a small unaligned
// span instead, which sounds like gentle chorus. A voice with no shift at all
// sits at a fixed delay and never jumps.
//
// The voice's base delay (strum + humanise offset + minimum latency) is only
// adopted when a new grain starts. That makes per-note offsets and strum
// changes click-free: they slide in behind a crossfade.

#include "DspMath.h"
#include "RingBuffer.h"

namespace strata
{

class ShifterVoice
{
  public:
    static constexpr float kMinDelay = 3.0f;      // samples, keeps Hermite reads valid
    static constexpr float kTargetSpan = 960.0f;  // W for unvoiced input: 20 ms
    static constexpr float kKappa = 0.25f;        // Doppler / small-shift boundary
    static constexpr float kMinGrain = 576.0f;    // 12 ms, caps splice rate on big shifts
    static constexpr float kMaxGrain = 4.0f * kTargetSpan / kKappa; // 480 ms

    void reset()
    {
        for (auto& g : grains)
        {
            g.active = false;
        }
        newest = 0;
        ratio = ratioTarget;
    }

    void setMaxDelay(float d) { maxDelay = d; }

    // Semitones plus a detune in cents.
    void setPitch(float semitones, float cents)
    {
        ratioTarget = std::exp2((semitones + 0.01f * cents) * (1.0f / 12.0f));
    }

    // Glide straight to the target (used on reset so voices don't sweep in).
    void snapPitch() { ratio = ratioTarget; }

    void setBaseDelay(float samples) { pendingBase = samples < kMinDelay ? kMinDelay : samples; }

    // periodSamples: current input period, or 0 when unvoiced.
    float process(const RingBuffer& ring, float periodSamples)
    {
        ratio += kRatioSmooth * (ratioTarget - ratio);
        const float a = 1.0f - ratio;

        Grain& cur = grains[newest];
        if (!cur.active || cur.age * 2.0f >= cur.length)
        {
            newest ^= 1;
            startGrain(grains[newest], a, periodSamples);
        }

        float sum = 0.0f;
        float wsum = 0.0f;
        for (auto& g : grains)
        {
            if (!g.active)
            {
                continue;
            }
            const float x = g.age / g.length;
            const float p = 4.0f * x * (1.0f - x);
            const float w = p * p; // Hann-like, smooth at both ends
            sum += w * ring.read(g.delay);
            wsum += w;

            g.delay += a;
            g.age += 1.0f;
            if (g.age >= g.length)
            {
                g.active = false;
            }
        }
        // Normalising by the window sum keeps unity gain even when
        // consecutive grains have different lengths (pitch or shift changed).
        return sum / (wsum > 0.1f ? wsum : 0.1f);
    }

  private:
    struct Grain
    {
        bool active = false;
        float delay = 0.0f;
        float age = 0.0f;
        float length = 1.0f;
    };

    void startGrain(Grain& g, float a, float period)
    {
        const float absA = std::fabs(a);
        // Don't splice faster than every kMinGrain samples on big shifts.
        const float minSpan = absA * kMinGrain;
        float span;

        // Pitch-synchronous: the two overlapping grains always sit span/2
        // apart, so span/2 has to be a whole number of periods for the
        // crossfade to be in phase. (Aligning the full span isn't enough: an
        // odd multiple puts the overlap exactly half a cycle out of phase.)
        // Aligned splices are clean, so use the smallest aligned span: it
        // splices more often but keeps the voice's latency down to about one
        // input cycle.
        const float aligned = 2.0f * period;
        if (period > 1.0f && absA > 1.0e-5f && aligned / absA <= kMaxGrain)
        {
            const float n = std::ceil(minSpan / aligned);
            span = aligned * (n < 1.0f ? 1.0f : n);
        }
        else
        {
            // Unvoiced, or a tiny detune where an aligned grain would be
            // absurdly long: plain fixed-size splicing.
            span = kTargetSpan * (absA < kKappa ? absA / kKappa : 1.0f);
            span = span > minSpan ? span : minSpan;
        }

        float length = absA > 1.0e-5f ? span / absA : kTargetSpan / kKappa;
        length = clampf(length, kMinGrain, kMaxGrain);

        const float base = pendingBase;
        float start = a > 0.0f ? base : base + span;
        // Keep the whole grain inside the ring buffer.
        const float end = start + a * length;
        const float hi = start > end ? start : end;
        if (hi > maxDelay)
        {
            start -= hi - maxDelay;
        }
        const float end2 = start + a * length;
        const float lo = start < end2 ? start : end2;
        if (lo < kMinDelay)
        {
            start += kMinDelay - lo;
        }

        g.active = true;
        g.delay = start;
        g.age = 0.0f;
        g.length = length;
    }

    static constexpr float kRatioSmooth = 1.0f / (0.012f * kSampleRate); // ~12 ms glide

    Grain grains[2];
    int newest = 0;
    float ratio = 1.0f;
    float ratioTarget = 1.0f;
    float pendingBase = kMinDelay;
    float maxDelay = 30000.0f;
};

} // namespace strata
