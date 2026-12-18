#include <utils/NativeRgbToneMapping.h>

#include <cassert>
#include <iostream>
#include <vector>

using namespace NativeRgbToneMapping;

static bool exceeds(const Scan& result)
{
	return result.maximum.y > 180 || result.maximum.u > 175 || result.maximum.v > 160;
}

int main()
{
	// Neutral preservation and expected SDR threshold crossings.
	for (int c = 0; c < 256; ++c)
	{
		const auto s = fromRgb(c, c, c);
		assert(s.y == c && s.u == 128 && s.v == 128);
	}
	assert(fromRgb(16, 16, 235).u > 175);
	assert(fromRgb(235, 16, 16).v > 160);
	assert(fromRgb(16, 235, 16).y > 150);
	assert(fromRgb(255, 255, 255).y == 255);

	// Use a padded odd-sized image: last row has no trailing padding.
	constexpr int w = 17, h = 11, stride = 56, len = (h - 1) * stride + w * 3;
	std::vector<uint8_t> rgb(len, 255), bgr(len, 255);
	auto fill = [&](uint8_t r, uint8_t g, uint8_t b) {
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
			{
				const int i = y * stride + x * 3;
				rgb[i] = bgr[i + 2] = r;
				rgb[i + 1] = bgr[i + 1] = g;
				rgb[i + 2] = bgr[i] = b;
			}
	};

	for (const auto value : {0, 16, 24, 140, 180, 181, 235, 255})
	{
		fill(value, value, value);
		for (uint64_t phase = 0; phase < 16; ++phase)
		{
			const auto a = scan(rgb.data(), len, w, h, stride, false, phase);
			const auto b = scan(bgr.data(), len, w, h, stride, true, phase);
			assert(a.maximum.y == value && a.maximum.u == 128 && a.maximum.v == 128);
			assert(a.maximum.y == b.maximum.y && a.maximum.u == b.maximum.u && a.maximum.v == b.maximum.v);
			assert(a.hasSignal == (value > 24) && a.hasSignal == b.hasSignal);
			assert(exceeds(a) == (value > 180));
		}
	}

	// Cross each chroma threshold independently; byte ordering must be correct.
	for (const bool blue : {false, true})
	{
		fill(blue ? 16 : 235, 16, blue ? 235 : 16);
		const auto a = scan(rgb.data(), len, w, h, stride, false, 0);
		const auto b = scan(bgr.data(), len, w, h, stride, true, 0);
		assert(a.maximum.y == b.maximum.y && a.maximum.u == b.maximum.u && a.maximum.v == b.maximum.v);
		assert(blue ? a.maximum.u > 175 : a.maximum.v > 160);
		assert(exceeds(a) && a.maximum.y < 180);
	}

	// A sparse highlight is picked up by the rotating grid within 16 phases.
	fill(100, 100, 100);
	const int offset = 9 * stride + 7 * 3;
	rgb[offset] = rgb[offset + 1] = rgb[offset + 2] = 235;
	int hits = 0;
	for (uint64_t phase = 0; phase < 16; ++phase)
		hits += exceeds(scan(rgb.data(), len, w, h, stride, false, phase));
	assert(hits == 1);

	// Invalid/truncated images cannot produce HDR or SDR evidence.
	assert(!scan(rgb.data(), len - 1, w, h, stride, false, 0).hasSignal);
	assert(!scan(rgb.data(), len, w, h, w * 3 - 1, false, 0).hasSignal);
	assert(!scan(rgb.data(), len, 0, h, stride, false, 0).hasSignal);
	assert(!scan(nullptr, len, w, h, stride, false, 0).hasSignal);

	std::cout << "Native RGB auto-tone-mapping scan tests passed\n";
}
