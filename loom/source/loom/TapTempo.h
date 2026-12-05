#pragma once

// Tap tempo: averages up to the last four intervals between taps. A gap of
// more than 2 s starts a fresh count, so a single stray press never changes
// the tempo; it takes two taps.

#include "DspMath.h"

namespace loom
{

class TapTempo
{
  public:
    static constexpr float kDefaultBpm = 100.0f;
    static constexpr float kMinInterval = 0.25f; // 240 BPM
    static constexpr float kMaxInterval = 2.0f;  // 30 BPM

    // Timestamps are whole sample counts: exact, and no double maths on an
    // FPU that only does single precision.
    void tap(uint64_t nowSamples)
    {
        if (haveLast)
        {
            const uint64_t gapSamples = nowSamples - lastTap;
            const float gap = gapSamples > kMaxGapSamples ? kMaxInterval + 1.0f
                                                          : static_cast<float>(gapSamples) / kSampleRate;
            if (gap > kMaxInterval)
            {
                count = 0; // too long ago: this tap starts a new count
            }
            else if (gap >= kMinInterval)
            {
                pushInterval(gap);
                lastAddedInterval = true;
            }
            else
            {
                lastAddedInterval = false; // bounce or double-trigger: ignore
                return;
            }
        }
        prevTap = lastTap;
        prevHaveLast = haveLast;
        lastTap = nowSamples;
        haveLast = true;
    }

    // Forget the most recent tap (it was the start of a footswitch hold).
    void cancelLastTap()
    {
        if (!haveLast)
        {
            return;
        }
        if (lastAddedInterval && count > 0)
        {
            // Undo pushInterval: shift the history back and, if the push had
            // pushed the oldest interval out, put it back.
            for (int i = 0; i < kHistory - 1; ++i)
            {
                intervals[i] = intervals[i + 1];
            }
            if (pushWasFull)
            {
                intervals[kHistory - 1] = droppedInterval;
            }
            else
            {
                --count;
            }
            recompute();
        }
        lastAddedInterval = false;
        lastTap = prevTap;
        haveLast = prevHaveLast;
    }

    float bpm() const { return currentBpm; }

  private:
    void pushInterval(float s)
    {
        pushWasFull = count == kHistory;
        droppedInterval = intervals[kHistory - 1];
        for (int i = kHistory - 1; i > 0; --i)
        {
            intervals[i] = intervals[i - 1];
        }
        intervals[0] = s;
        if (count < kHistory)
        {
            ++count;
        }
        recompute();
    }

    void recompute()
    {
        if (count == 0)
        {
            return;
        }
        float sum = 0.0f;
        for (int i = 0; i < count; ++i)
        {
            sum += intervals[i];
        }
        currentBpm = 60.0f * static_cast<float>(count) / sum;
    }

    static constexpr int kHistory = 4;
    float intervals[kHistory] = {};
    int count = 0;
    static constexpr uint64_t kMaxGapSamples = 10u * 48000u;
    uint64_t lastTap = 0, prevTap = 0;
    bool haveLast = false, prevHaveLast = false;
    bool lastAddedInterval = false;
    bool pushWasFull = false;
    float droppedInterval = 0.0f;
    float currentBpm = kDefaultBpm;
};

} // namespace loom
