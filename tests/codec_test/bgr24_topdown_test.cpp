// SPDX-License-Identifier: MIT
// Standalone regression test for the BGR3 decoder, no Qt or capture card needed.
#include <utils/Bgr24Decoder.h>
#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <vector>

int main()
{
    constexpr int w = 4, h = 4, stride = 16;
    // Last row has no padding, to check that the decoder never overreads pixels.
    std::vector<uint8_t> input((h - 1) * stride + w * 3, 0xee);
    std::array<uint8_t, w * h * 3> expected{};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const uint8_t r = static_cast<uint8_t>(20 + y * 40 + x);
            const uint8_t g = static_cast<uint8_t>(70 + x * 10);
            const uint8_t b = static_cast<uint8_t>(240 - y * 30 - x * 2);
            input[y * stride + 3*x] = b;
            input[y * stride + 3*x + 1] = g;
            input[y * stride + 3*x + 2] = r;
            expected[(y*w+x)*3] = r;
            expected[(y*w+x)*3+1] = g;
            expected[(y*w+x)*3+2] = b;
        }

    std::array<uint8_t, w*h*3> output{};
    BGR24_DECODER::decode<false, false>(input.data(), stride, 0, 0, w, h, nullptr, output.data());
    assert(output == expected);

    std::array<uint8_t, 12> quarter{};
    BGR24_DECODER::decode<true, false>(input.data(), stride, 0, 0, 2, 2, nullptr, quarter.data());
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
            for (int c = 0; c < 3; ++c)
                assert(quarter[(y*2+x)*3+c] == expected[((y*2)*w+x*2)*3+c]);

    std::array<uint8_t, 12> cropped{};
    BGR24_DECODER::decode<false, false>(input.data(), stride, 2, 1, 2, 2, nullptr, cropped.data());
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
            for (int c = 0; c < 3; ++c)
                assert(cropped[(y*2+x)*3+c] == expected[((y+1)*w+x+2)*3+c]);

    std::vector<uint8_t> lut(256u*256u*256u*3u);
    auto index = [](uint8_t r,uint8_t g,uint8_t b){
        return (std::size_t(r) | (std::size_t(g)<<8) | (std::size_t(b)<<16))*3;
    };
    for (std::size_t i=0; i<expected.size(); i+=3)
    {
        auto at = index(expected[i],expected[i+1],expected[i+2]);
        lut[at] = expected[i] ^ 0xff;
        lut[at+1] = expected[i+1] ^ 0xff;
        lut[at+2] = expected[i+2] ^ 0xff;
    }
    BGR24_DECODER::decode<false, true>(input.data(), stride, 0, 0, w, h, lut.data(), output.data());
    for (std::size_t i=0; i<expected.size(); ++i) assert(output[i] == (expected[i]^0xff));
    BGR24_DECODER::decode<true, true>(input.data(), stride, 0, 0, 2, 2, lut.data(), quarter.data());
    for (int y=0; y<2; ++y)
        for(int x=0; x<2; ++x)
            for(int c=0; c<3; ++c) assert(quarter[(y*2+x)*3+c] == (expected[((y*2)*w+x*2)*3+c]^0xff));

    // V4L2 RGB3, unlike legacy bottom-up RGB24, is R,G,B and top-down.
    std::vector<uint8_t> nativeRgb=input;
    for (int y=0;y<h;++y) for (int x=0;x<w;++x)
        std::swap(nativeRgb[y*stride+x*3],nativeRgb[y*stride+x*3+2]);
    BGR24_DECODER::decode<false,false,false>(nativeRgb.data(),stride,0,0,w,h,nullptr,output.data());
    assert(output==expected);
    BGR24_DECODER::decode<false,true,false>(nativeRgb.data(),stride,0,0,w,h,lut.data(),output.data());
    for (std::size_t i=0;i<expected.size();++i) assert(output[i]==(expected[i]^0xff));

    // Tight, one-pixel row (last byte must not be overread).
    std::array<uint8_t,3> one{255,0,0}, rgb{};
    BGR24_DECODER::decode<false,false>(one.data(), 3, 0, 0, 1, 1, nullptr, rgb.data());
    assert((rgb == std::array<uint8_t,3>{0,0,255}));
    std::cout << "PASS: BGR24 top-down order, RGB conversion, padded strides, crop, quarter mode and LUT\n";
}
