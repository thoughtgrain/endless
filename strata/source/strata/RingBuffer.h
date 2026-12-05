#pragma once

// Mono input history that every shifter voice reads from. The memory comes
// from the Endless working buffer (setWorkingBuffer), so nothing big lives in
// the patch image.

#include "DspMath.h"

namespace strata
{

class RingBuffer
{
  public:
    // size must be a power of two.
    void attach(float* memory, int size)
    {
        data = memory;
        mask = size - 1;
        length = size;
        clear();
    }

    bool isAttached() const { return data != nullptr; }
    int size() const { return length; }

    void clear()
    {
        if (data)
        {
            for (int i = 0; i < length; ++i)
            {
                data[i] = 0.0f;
            }
        }
        writePos = 0;
    }

    void write(float x)
    {
        data[writePos] = x;
        writePos = (writePos + 1) & mask;
    }

    // Read `delay` samples back from the newest sample with 4-point Hermite
    // interpolation. Delay must be >= 2 so the interpolator never reads past
    // the newest sample.
    float read(float delay) const
    {
        const float pos = static_cast<float>(writePos - 1) - delay;
        const float fl = std::floor(pos);
        const float t = pos - fl;
        const int i = static_cast<int>(fl);

        const float ym1 = data[(i - 1) & mask];
        const float y0 = data[i & mask];
        const float y1 = data[(i + 1) & mask];
        const float y2 = data[(i + 2) & mask];

        const float c1 = 0.5f * (y1 - ym1);
        const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
        return ((c3 * t + c2) * t + c1) * t + y0;
    }

  private:
    float* data = nullptr;
    int mask = 0;
    int length = 0;
    int writePos = 0;
};

} // namespace strata
