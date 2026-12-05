// Loom: a generative synth for the Polyend Endless.
// Endless-facing glue only: knob pages, footswitch, LED. All DSP lives in
// source/loom/ and is host-independent.
//
//   Page A (sound)  left SOUND   mid CHARACTER  right EVOLVE
//   Page B (song)   left KEY     mid DENSITY    right LEVEL
//   Press           a lone press regenerates the patterns at the next bar;
//                   two or more presses in a row are tap tempo
//   Hold            flip page (knobs catch their stored value, nothing jumps)

#include "Patch.h"
#include "loom/LoomEngine.h"

class PatchImpl : public Patch
{
  public:
    void init() override { engine.reset(); }

    void setWorkingBuffer(std::span<float, kWorkingBufferSize> buffer) override
    {
        static_assert(loom::LoomEngine::kMemoryFloats <= kWorkingBufferSize,
                      "Loom needs more working memory than the Endless provides");
        engine.attachMemory(buffer.data(), static_cast<int>(buffer.size()));
        engine.reset();
    }

    void processAudio(std::span<float> audioBufferLeft, std::span<float> audioBufferRight) override
    {
        const size_t frames = audioBufferLeft.size() < audioBufferRight.size() ? audioBufferLeft.size()
                                                                               : audioBufferRight.size();
        engine.process(audioBufferLeft.data(), audioBufferRight.data(), static_cast<int>(frames));
    }

    ParameterMetadata getParameterMetadata(int paramIdx) override
    {
        if (paramIdx < 0 || paramIdx >= loom::KnobPages::kKnobs)
        {
            return ParameterMetadata{ 0.0f, 1.0f, 0.5f };
        }
        return ParameterMetadata{ 0.0f, 1.0f, loom::LoomEngine::kDefaults[paramIdx] };
    }

    void setParamValue(int idx, float value) override { engine.setKnob(idx, value); }

    void handleAction(int actionIdx) override
    {
        switch (static_cast<endless::ActionId>(actionIdx))
        {
            case endless::ActionId::kLeftFootSwitchPress:
                engine.press();
                break;

            case endless::ActionId::kLeftFootSwitchHold:
                engine.hold();
                break;

            default:
                break;
        }
    }

    Color getStateLedColor() override
    {
        // Magenta while a regenerate is waiting for the bar line. Otherwise it
        // blinks on every beat in the page colour; the bar's downbeat is white.
        if (engine.regeneratePending())
        {
            return engine.onBeat() ? Color::kMagenta : Color::kDarkRed;
        }
        if (engine.onDownbeat())
        {
            return Color::kDimWhite;
        }
        if (engine.page() == 0)
        {
            return engine.onBeat() ? Color::kLightBlueColor : Color::kDarkCobalt;
        }
        return engine.onBeat() ? Color::kLightYellow : Color::kDimYellow;
    }

  private:
    loom::LoomEngine engine;
};

static PatchImpl patch;

Patch* Patch::getInstance()
{
    return &patch;
}
