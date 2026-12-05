#pragma once

// Monophonic pitch tracker (YIN) for splice alignment and note detection.
//
// Runs at 12 kHz (4x decimation) and covers 37.5 Hz to 1.2 kHz, which is the
// range where the fundamental of a synth or bass synth lives. The analysis is
// spread evenly over time: a frame is snapshotted every 128 decimated samples
// (~10.7 ms) and its difference function is filled in three lags per
// decimated sample. So the CPU cost is flat (~190 multiply-adds per audio
// sample) with no spikes that could overrun a small audio block. The short hop
// matters: until the tracker locks onto a new note, the shifted voices can't
// splice in phase and sound smeared.

#include "DspMath.h"

namespace strata
{

class PitchTracker
{
  public:
    void reset()
    {
        for (float& h : hist)
        {
            h = 0.0f;
        }
        histPos = 0;
        hopCount = 0;
        decimPhase = 0;
        lp1 = lp2 = 0.0f;
        analysing = false;
        lag = 1;
        periodSamples = 0.0f;
        voiced = false;
        changed = false;
        frameReady = false;
    }

    void push(float x)
    {
        // Two one-poles at ~2 kHz: enough anti-aliasing for YIN at 12 kHz.
        lp1 += kLpCoef * (x - lp1);
        lp2 += kLpCoef * (lp1 - lp2);
        if (++decimPhase < kDecim)
        {
            return;
        }
        decimPhase = 0;

        hist[histPos] = lp2;
        histPos = (histPos + 1) & kHistMask;

        if (++hopCount >= kHop)
        {
            hopCount = 0;
            for (int i = 0; i < kFrame; ++i)
            {
                frame[i] = hist[(histPos - kFrame + i) & kHistMask];
            }
            lag = 1;
            analysing = true;
        }

        if (analysing)
        {
            for (int k = 0; k < kLagsPerTick && lag <= kMaxLag; ++k, ++lag)
            {
                // The window is the newest kWin samples, compared against
                // copies `lag` samples older. Anchoring on the newest audio
                // (not the oldest) means a new note is recognised as soon as
                // one window plus one cycle of it has arrived.
                float d = 0.0f;
                for (int j = kMaxLag; j < kFrame; ++j)
                {
                    const float e = frame[j] - frame[j - lag];
                    d += e * e;
                }
                diff[lag] = d;
            }
            if (lag > kMaxLag)
            {
                analysing = false;
                finish();
            }
        }
    }

    // Input period in 48 kHz samples, or 0 if the input isn't clearly pitched.
    float period() const { return voiced ? periodSamples : 0.0f; }
    bool isVoiced() const { return voiced; }

    // True once after the tracker sees a new note (pitch jump or unvoiced to
    // voiced). Lets legato synth lines count as new notes for humanising.
    bool consumeNoteChange()
    {
        const bool c = changed;
        changed = false;
        return c;
    }

    // True once per finished analysis frame (voiced or not). The key
    // detector counts note time in these frames.
    bool consumeFrame()
    {
        const bool f = frameReady;
        frameReady = false;
        return f;
    }

    static constexpr float kFrameSeconds = 128.0f * 4.0f / kSampleRate; // kHop * kDecim

  private:
    void finish()
    {
        // Cumulative mean normalised difference, then the first dip under the
        // threshold, walked down to its local minimum.
        float running = 0.0f;
        int best = -1;
        float bestVal = 1.0e9f;
        for (int t = 1; t <= kMaxLag; ++t)
        {
            running += diff[t];
            cmnd[t] = running > 1.0e-12f ? diff[t] * static_cast<float>(t) / running : 1.0f;
        }
        for (int t = kMinLag; t <= kMaxLag; ++t)
        {
            if (cmnd[t] < kThreshold)
            {
                while (t + 1 <= kMaxLag && cmnd[t + 1] < cmnd[t])
                {
                    ++t;
                }
                best = t;
                bestVal = cmnd[t];
                break;
            }
            if (cmnd[t] < bestVal)
            {
                bestVal = cmnd[t];
                best = t;
            }
        }

        frameReady = true;
        const bool wasVoiced = voiced;
        const float prevPeriod = periodSamples;

        // Silence gives a flat-zero difference function; treat as unvoiced.
        voiced = best > 0 && bestVal < kVoicedLimit && running > kSilence;
        if (!voiced)
        {
            return;
        }

        // Parabolic interpolation around the minimum for sub-sample accuracy.
        float tau = static_cast<float>(best);
        if (best > kMinLag && best < kMaxLag)
        {
            const float y0 = cmnd[best - 1], y1 = cmnd[best], y2 = cmnd[best + 1];
            const float denom = y0 - 2.0f * y1 + y2;
            if (std::fabs(denom) > 1.0e-9f)
            {
                tau += clampf(0.5f * (y0 - y2) / denom, -0.5f, 0.5f);
            }
        }
        periodSamples = tau * static_cast<float>(kDecim);

        if (!wasVoiced)
        {
            changed = true;
        }
        else if (prevPeriod > 0.0f)
        {
            const float jump = 12.0f * std::log2(periodSamples / prevPeriod);
            if (std::fabs(jump) > kNoteChangeSemis)
            {
                changed = true;
            }
        }
    }

    static constexpr int kDecim = 4;
    static constexpr int kWin = 256;
    static constexpr int kMinLag = 10;  // 1.2 kHz
    static constexpr int kMaxLag = 320; // 37.5 Hz
    static constexpr int kFrame = kWin + kMaxLag;
    static constexpr int kHop = 128;       // new estimate every ~10.7 ms
    static constexpr int kLagsPerTick = 3; // kMaxLag / kHop, rounded up
    static constexpr int kHistSize = 1024;
    static constexpr int kHistMask = kHistSize - 1;
    static constexpr float kThreshold = 0.15f;
    static constexpr float kVoicedLimit = 0.3f;
    static constexpr float kSilence = 1.0e-4f;
    static constexpr float kNoteChangeSemis = 0.6f;
    static constexpr float kLpCoef = 0.23f; // ~2 kHz one-pole at 48 kHz

    static_assert(kLagsPerTick * kHop >= kMaxLag, "analysis must finish before the next frame");

    float hist[kHistSize] = {};
    float frame[kFrame] = {};
    float diff[kMaxLag + 1] = {};
    float cmnd[kMaxLag + 1] = {};
    int histPos = 0, hopCount = 0, decimPhase = 0, lag = 1;
    float lp1 = 0.0f, lp2 = 0.0f;
    bool analysing = false;
    float periodSamples = 0.0f;
    bool voiced = false;
    bool changed = false;
    bool frameReady = false;
};

} // namespace strata
