#pragma once

#include <algorithm>
#include <cstdint>

namespace NativeRgbToneMapping
{
	// Approximate SDR BT.709 Y'CbCr code values. Keep the captured RGB code
	// range (e.g. 16..235) instead of expanding or clipping it. This conversion
	// is used only for detection, never for decoding or applying the LUT.
	struct Sample
	{
		uint8_t y = 0, u = 0, v = 0;
	};

	constexpr int round256(int value)
	{
		return (value + (value >= 0 ? 128 : -128)) / 256;
	}

	constexpr Sample fromRgb(int r, int g, int b)
	{
		const int y = round256(54 * r + 183 * g + 19 * b);
		return {static_cast<uint8_t>(y),
			static_cast<uint8_t>(std::clamp(128 + round256(138 * (b - y)), 0, 255)),
			static_cast<uint8_t>(std::clamp(128 + round256(163 * (r - y)), 0, 255))};
	}

	struct Scan
	{
		Sample maximum{};
		bool hasSignal = false;
	};

	// Scan only active pixels in top-down RGB3/BGR3. Sample one row in eight
	// and every other pixel; rotate the sampling grid across captured frames.
	// Reject truncated frames and ignore row padding, including on the last row.
	inline Scan scan(const uint8_t* data, int size, int width, int height,
		int stride, bool bgr, uint64_t phase)
	{
		Scan result;
		if (!data || size <= 0 || width <= 0 || height <= 0 || stride <= 0 ||
			static_cast<int64_t>(width) * 3 > stride ||
			static_cast<int64_t>(height - 1) * stride + static_cast<int64_t>(width) * 3 > size)
			return result;

		const int startY = static_cast<int>(phase % 8) % height;
		const int startX = static_cast<int>((phase / 8) % 2) % width;
		for (int y = startY; y < height; y += 8)
		{
			const uint8_t* row = data + static_cast<int64_t>(y) * stride;
			for (int x = startX; x < width; x += 2)
			{
				const uint8_t* p = row + static_cast<int64_t>(x) * 3;
				const int r = p[bgr ? 2 : 0], g = p[1], b = p[bgr ? 0 : 2];
				// Do not treat a black/no-picture frame as evidence of HDR.
				if (std::max({r, g, b}) > 24)
					result.hasSignal = true;
				const auto sample = fromRgb(r, g, b);
				result.maximum.y = std::max(result.maximum.y, sample.y);
				result.maximum.u = std::max(result.maximum.u, sample.u);
				result.maximum.v = std::max(result.maximum.v, sample.v);
			}
		}
		return result;
	}
}
