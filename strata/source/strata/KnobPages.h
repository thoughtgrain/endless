#pragma once

// Two pages of three knobs on three physical pots, with "catch" pickup.
//
// After a page flip the physical knobs no longer match the stored values. A
// knob only takes over once it reaches (or sweeps across) the stored value,
// so flipping pages never makes a setting jump. Same idea as soft takeover on
// MIDI controllers.

#include "DspMath.h"

namespace strata
{

class KnobPages
{
  public:
    static constexpr int kKnobs = 3;
    static constexpr int kPages = 2;
    static constexpr int kValues = kKnobs * kPages;

    explicit KnobPages(const float (&defaults)[kValues])
    {
        for (int i = 0; i < kValues; ++i)
        {
            values[i] = defaults[i];
        }
        for (int k = 0; k < kKnobs; ++k)
        {
            caught[k] = true; // page A is live from power-up
            hasLast[k] = false;
        }
    }

    void setPhysical(int knob, float v)
    {
        if (knob < 0 || knob >= kKnobs || !isFiniteF(v))
        {
            return;
        }
        v = clampf(v, 0.0f, 1.0f);
        float& stored = values[page * kKnobs + knob];
        if (!caught[knob])
        {
            const bool close = std::fabs(v - stored) < kCatchWindow;
            const bool crossed = hasLast[knob] && (lastPhysical[knob] - stored) * (v - stored) <= 0.0f;
            if (close || crossed)
            {
                caught[knob] = true;
            }
        }
        if (caught[knob])
        {
            stored = v;
        }
        lastPhysical[knob] = v;
        hasLast[knob] = true;
    }

    void flip()
    {
        page ^= 1;
        for (int k = 0; k < kKnobs; ++k)
        {
            caught[k] = false;
            hasLast[k] = false;
        }
    }

    int currentPage() const { return page; }
    float value(int idx) const { return values[idx]; }
    bool isCaught(int knob) const { return caught[knob]; }

  private:
    static constexpr float kCatchWindow = 0.03f;

    float values[kValues] = {};
    float lastPhysical[kKnobs] = {};
    bool hasLast[kKnobs] = {};
    bool caught[kKnobs] = {};
    int page = 0;
};

// Maps a 0..1 knob onto `steps` positions with hysteresis, so a knob resting
// on a boundary doesn't flicker between two chords.
class SteppedKnob
{
  public:
    int update(float v, int steps)
    {
        if (steps < 1)
        {
            steps = 1;
        }
        const float pos = clampf(v, 0.0f, 1.0f) * static_cast<float>(steps);
        const float lo = static_cast<float>(current) - kHysteresis;
        const float hi = static_cast<float>(current + 1) + kHysteresis;
        if (current >= steps || pos < lo || pos > hi)
        {
            const int s = static_cast<int>(pos);
            current = s >= steps ? steps - 1 : s;
        }
        return current;
    }

  private:
    static constexpr float kHysteresis = 0.15f;
    int current = 0;
};

} // namespace strata
