// Strata: a chord generator for the Polyend Endless.
// Endless-facing glue only: knobs, footswitch, LED. All DSP lives in
// source/strata/ and is host-independent.
//
//   Page A (blue)    left CHORD      mid INVERSION   right STRUM (noon off, CW down, CCW up)
//                    CHORD's last six positions are in-key chords (key auto-detected)
//   Page B (green)   left VOICES 2-6 mid OFFSET      right MIX
//   Press            flip page (knobs catch their stored value, nothing jumps)
//   Hold             freeze / release the chord as a pad

#include "Patch.h"
#include "strata/StrataEngine.h"

class PatchImpl : public Patch
{
  public:
    void init() override
    {
        engine.reset();
        samplesSincePress = kHoldUndoWindow;
        pressFlippedPage = false;
    }

    void setWorkingBuffer(std::span<float, kWorkingBufferSize> buffer) override
    {
        static_assert(strata::StrataEngine::kMemoryFloats <= kWorkingBufferSize,
                      "Strata needs more working memory than the Endless provides");
        engine.attachMemory(buffer.data(), static_cast<int>(buffer.size()));
        engine.reset();
    }

    void processAudio(std::span<float> audioBufferLeft, std::span<float> audioBufferRight) override
    {
        const size_t frames = audioBufferLeft.size() < audioBufferRight.size() ? audioBufferLeft.size()
                                                                               : audioBufferRight.size();
        engine.process(audioBufferLeft.data(), audioBufferRight.data(), static_cast<int>(frames));
        if (samplesSincePress < kHoldUndoWindow)
        {
            samplesSincePress += static_cast<uint32_t>(frames);
        }
    }

    ParameterMetadata getParameterMetadata(int paramIdx) override
    {
        // The host only knows the three physical knobs, so it gets page A's defaults.
        if (paramIdx < 0 || paramIdx >= strata::KnobPages::kKnobs)
        {
            return ParameterMetadata{ 0.0f, 1.0f, 0.5f };
        }
        return ParameterMetadata{ 0.0f, 1.0f, strata::StrataEngine::kDefaults[paramIdx] };
    }

    void setParamValue(int idx, float value) override { engine.setKnob(idx, value); }

    void handleAction(int actionIdx) override
    {
        switch (static_cast<endless::ActionId>(actionIdx))
        {
            case endless::ActionId::kLeftFootSwitchPress:
                engine.flipPage();
                samplesSincePress = 0;
                pressFlippedPage = true;
                break;

            case endless::ActionId::kLeftFootSwitchHold:
                // The SDK doesn't say whether a hold is preceded by a press.
                // If one arrived just before, it was the start of this hold,
                // so put the page back.
                if (pressFlippedPage && samplesSincePress < kHoldUndoWindow)
                {
                    engine.flipPage();
                }
                pressFlippedPage = false;
                engine.toggleFreeze();
                break;

            default:
                break;
        }
    }

    Color getStateLedColor() override
    {
        // Colour = page (and freeze), brightness = signal present.
        const bool lit = engine.hasSignal();
        if (engine.isFrozen())
        {
            return engine.page() == 0 ? Color::kMagenta : Color::kLightYellow;
        }
        if (engine.keyJustChanged())
        {
            return Color::kDimWhite; // short flash when a key is found or changes
        }
        if (engine.page() == 0)
        {
            // In-key chord selected but no key yet: cyan means "listening".
            if (engine.inKeyChordSelected() && !engine.keyLocked())
            {
                return lit ? Color::kLightBlueColor : Color::kDimCyan;
            }
            return lit ? Color::kBlue : Color::kDimBlue;
        }
        return lit ? Color::kLightGreen : Color::kDarkLime;
    }

  private:
    static constexpr uint32_t kHoldUndoWindow = static_cast<uint32_t>(1.2f * kSampleRate);

    strata::StrataEngine engine;
    uint32_t samplesSincePress = kHoldUndoWindow;
    bool pressFlippedPage = false;
};

static PatchImpl patch;

Patch* Patch::getInstance()
{
    return &patch;
}
