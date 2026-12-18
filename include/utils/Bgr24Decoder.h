// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <cstddef>

namespace BGR24_DECODER
{
    // The V4L2 BGR3 memory layout is B,G,R in successive bytes, top row first.
    // Output is tightly packed RGB. Use the same RGB LUT index as the existing
    // RGB24 decoder; do not read/write a fourth byte past a 3-byte pixel.
    template<bool Quarter, bool ToneMapping, bool InputBgr = true>
    static inline void decode(
        const uint8_t* data, int lineLength,
        int cropLeft, int cropTop, int outputWidth, int outputHeight,
        const uint8_t* lut, uint8_t* dest)
    {
        constexpr int step = Quarter ? 2 : 1;
        for (int y = 0; y < outputHeight; ++y)
        {
            const auto* src = data + static_cast<std::size_t>(cropTop + y * step) * lineLength
                + static_cast<std::size_t>(cropLeft) * 3;
            for (int x = 0; x < outputWidth; ++x)
            {
                const uint8_t r = src[InputBgr ? 2 : 0], g = src[1], b = src[InputBgr ? 0 : 2];
                if constexpr (ToneMapping)
                {
                    const auto index = (static_cast<std::size_t>(r)
                        | (static_cast<std::size_t>(g) << 8)
                        | (static_cast<std::size_t>(b) << 16)) * 3;
                    dest[0] = lut[index];
                    dest[1] = lut[index + 1];
                    dest[2] = lut[index + 2];
                }
                else
                {
                    dest[0] = r;
                    dest[1] = g;
                    dest[2] = b;
                }
                dest += 3;
                src += 3 * step;
            }
        }
    }
}
