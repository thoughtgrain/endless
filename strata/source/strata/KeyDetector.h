#pragma once

// Works out what key you're playing in, from the notes the PitchTracker hears.
//
// Evidence: a pitch-class histogram (C, C#, ... B) that every voiced pitch
// frame adds its duration to, and that slowly forgets (8 s time constant),
// so long notes count more than passing ones and the key can follow a
// modulation.
//
// Scoring: the classic Krumhansl-Kessler method, Pearson correlation of the
// histogram against the 24 major and minor key profiles. A minor key scores
// for its relative major's note set, because in-key chords only depend on
// the set of seven notes (A minor and C major give identical chords). So the
// answer is one of 12 note sets, named by their major tonic.
//
// Two guards make it musical rather than jumpy:
//   * A note set that leaves out notes you've actually played is penalised,
//     so the detected key always contains your melody.
//   * Hysteresis: it won't commit until it has enough notes (1.5 s of
//     playing, 4+ distinct notes) and a clear winner, and once locked it only
//     moves when another key wins clearly for 1.5 s straight.
//
// Cost: a 12-bin update per pitch frame plus a 24 x 12 correlation ten times
// a second, a few operations per audio sample.

#include "DspMath.h"

namespace strata
{

class KeyDetector
{
  public:
    void reset()
    {
        for (float& h : hist)
        {
            h = 0.0f;
        }
        elapsed = 0.0f;
        locked = false;
        tonicPc = 0;
        challenger = -1;
        challengeSec = 0.0f;
        changes = 0;
        lastBestScore = 0.0f;
    }

    // Called once per pitch frame. seconds = how much audio the frame covers.
    void addFrame(bool voiced, int pitchClass, float seconds)
    {
        const float keep = std::exp(-seconds / kMemorySec);
        for (float& h : hist)
        {
            h *= keep;
        }
        if (voiced && pitchClass >= 0 && pitchClass < 12)
        {
            hist[pitchClass] += seconds;
        }
        elapsed += seconds;
        if (elapsed >= kScoreEverySec)
        {
            score(elapsed);
            elapsed = 0.0f;
        }
    }

    bool isLocked() const { return locked; }
    int tonic() const { return tonicPc; } // major tonic of the detected note set
    uint32_t changeCount() const { return changes; } // bumps on every lock / key change
    float confidence() const { return lastBestScore; }

  private:
    void score(float dt)
    {
        float total = 0.0f;
        for (float h : hist)
        {
            total += h;
        }
        if (total < 1.0e-6f)
        {
            return;
        }
        int distinct = 0;
        float mean = total / 12.0f;
        float var = 0.0f;
        for (float h : hist)
        {
            distinct += h > kDistinctShare * total;
            var += (h - mean) * (h - mean);
        }
        const float histNorm = std::sqrt(var);
        if (histNorm < 1.0e-9f)
        {
            return;
        }

        // Best correlation for each of the 12 note sets.
        float setScore[12];
        for (int k = 0; k < 12; ++k)
        {
            setScore[k] = -2.0f;
        }
        for (int k = 0; k < 12; ++k)
        {
            const float rMajor = correlate(kMajorProfile, k, mean, histNorm);
            const float rMinor = correlate(kMinorProfile, k, mean, histNorm);
            const int relMajor = (k + 3) % 12; // A minor -> C major's notes
            setScore[k] = rMajor > setScore[k] ? rMajor : setScore[k];
            setScore[relMajor] = rMinor > setScore[relMajor] ? rMinor : setScore[relMajor];
        }
        // Penalise sets that leave out notes you've played.
        float insideShare[12];
        for (int k = 0; k < 12; ++k)
        {
            float outside = 0.0f;
            for (int pc = 0; pc < 12; ++pc)
            {
                if (!inMajorSet(k, pc))
                {
                    outside += hist[pc];
                }
            }
            insideShare[k] = 1.0f - outside / total;
            setScore[k] -= kOutsidePenalty * outside / total;
        }

        int best = 0, second = -1;
        for (int k = 1; k < 12; ++k)
        {
            if (setScore[k] > setScore[best])
            {
                best = k;
            }
        }
        for (int k = 0; k < 12; ++k)
        {
            if (k != best && (second < 0 || setScore[k] > setScore[second]))
            {
                second = k;
            }
        }
        lastBestScore = setScore[best];
        // Correlation always crowns *some* key, even for chromatic noodling.
        // Only trust it when most of what you played actually fits the key.
        const bool fits = insideShare[best] >= kMinInsideShare;
        const float margin = setScore[best] - setScore[second];

        if (!locked)
        {
            const bool enoughNotes = total >= kMinEvidenceSec && distinct >= kMinDistinct;
            // A clear winner locks straight away. A tie (pentatonic riffs fit
            // three keys equally) locks to the best guess once there's lots
            // of evidence; in-key chords on those notes agree anyway.
            const bool clear = margin >= kLockMargin;
            const bool patient = total >= 2.0f * kMinEvidenceSec && distinct >= kMinDistinct + 1;
            if (enoughNotes && fits && setScore[best] >= kMinScore && (clear || patient))
            {
                locked = true;
                tonicPc = best;
                ++changes;
            }
            return;
        }

        if (best != tonicPc && fits && setScore[best] - setScore[tonicPc] >= kSwitchMargin)
        {
            if (best != challenger)
            {
                challenger = best;
                challengeSec = 0.0f;
            }
            challengeSec += dt;
            if (challengeSec >= kSwitchHoldSec)
            {
                tonicPc = best;
                challenger = -1;
                challengeSec = 0.0f;
                ++changes;
            }
        }
        else
        {
            challenger = -1;
            challengeSec = 0.0f;
        }
    }

    float correlate(const float (&profile)[12], int rotation, float histMean, float histNorm) const
    {
        // Profiles are pre-centred and unit-norm (see kMajorProfile below).
        float acc = 0.0f;
        for (int pc = 0; pc < 12; ++pc)
        {
            acc += (hist[pc] - histMean) * profile[(pc - rotation + 12) % 12];
        }
        return acc / histNorm;
    }

    static bool inMajorSet(int tonic, int pc)
    {
        const int rel = (pc - tonic + 12) % 12;
        return rel == 0 || rel == 2 || rel == 4 || rel == 5 || rel == 7 || rel == 9 || rel == 11;
    }

    // Krumhansl-Kessler key profiles, centred and scaled to unit norm so a
    // dot product with a centred histogram is the Pearson correlation.
    static constexpr float kMajorProfile[12] = { 0.6553f, -0.2862f, -0.0006f, -0.2634f, 0.2051f, 0.1388f, -0.2200f, 0.3902f, -0.2497f, 0.0406f, -0.2725f, -0.1377f };
    static constexpr float kMinorProfile[12] = { 0.6551f, -0.2572f, -0.0473f, 0.4176f, -0.2772f, -0.0448f, -0.2922f, 0.2602f, 0.0677f, -0.2547f, -0.0923f, -0.1348f };

    static constexpr float kMemorySec = 8.0f;
    static constexpr float kScoreEverySec = 0.1f;
    static constexpr float kDistinctShare = 0.04f;
    static constexpr int kMinDistinct = 4;
    static constexpr float kMinEvidenceSec = 1.5f;
    static constexpr float kMinScore = 0.35f;
    static constexpr float kLockMargin = 0.05f;
    static constexpr float kSwitchMargin = 0.12f;
    static constexpr float kSwitchHoldSec = 1.5f;
    static constexpr float kOutsidePenalty = 1.5f;
    static constexpr float kMinInsideShare = 0.8f;

    float hist[12] = {};
    float elapsed = 0.0f;
    bool locked = false;
    int tonicPc = 0;
    int challenger = -1;
    float challengeSec = 0.0f;
    uint32_t changes = 0;
    float lastBestScore = 0.0f;
};

} // namespace strata
