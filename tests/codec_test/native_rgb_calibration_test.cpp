// SPDX-License-Identifier: MIT
#include <lut-calibrator/NativeRgbCalibration.h>
#include <cassert>
#include <iostream>
#include <iomanip>
using namespace NativeRgbCalibration;

static std::vector<Sample> generate(int mode) {
    std::vector<Sample> out;
    for(int r=0;r<=16;++r) for(int g=0;g<=16;++g) for(int b=0;b<=16;++b) {
        RGB ref{std::min(r*16,255)/255.0,std::min(g*16,255)/255.0,std::min(b*16,255)/255.0};
        RGB c=expectedPq(ref);
        if(mode==1) for(auto& x:c) x=(16+219*x)/255;
        if(mode==2) c=ref;
        if(mode==3) std::swap(c[0],c[2]);
        if(mode==4) c={0.3,0.3,0.3};
        if(mode==5) c={0.90*c[0]+0.015*c[1]+0.026,0.91*c[1]+0.02*c[2]+0.025,0.89*c[2]+0.02*c[0]+0.029};
        if(mode==6) for(auto& x:c) x=std::min(x,0.24);
        for(auto& x:c) x=std::round(clip(x)*255)/255;
        out.push_back({c,ref});
    }
    return out;
}
int main() {
    assert(std::abs(pqDecode(pqEncode(200))-200)<1e-7);
    assert(std::abs(pqDecode(pqEncode(1000))-1000)<1e-6);
    assert(std::abs(pqEncode(100)-0.5080784)<1e-6);
    for(int mode=0;mode<=6;++mode) {
        Model m; auto s=generate(mode); bool ok=fit(s,m);
        bool expected=mode==0||mode==1||mode==5;
        std::cout<<"case "<<mode<<": "<<(ok?"accepted":"rejected")
            <<", PQ RMSE "<<m.pqRmse<<", SDR RMSE "<<m.sdrRmse
            <<", RGB RMSE "<<m.rgbRmse<<", uncorrected "<<m.baselineRgbRmse<<std::endl;
        assert(ok==expected);
        if(ok) {
            auto black=mapByte(m,uint8_t(std::round(s.front().captured[0]*255)),uint8_t(std::round(s.front().captured[1]*255)),uint8_t(std::round(s.front().captured[2]*255)));
            assert(black[0]<3&&black[1]<3&&black[2]<3);
            auto gray=s.back();
            auto white=mapByte(m,uint8_t(std::round(gray.captured[0]*255)),uint8_t(std::round(gray.captured[1]*255)),uint8_t(std::round(gray.captured[2]*255)));
            assert(white[0]>=250&&white[1]>=250&&white[2]>=250);
            if(mode==1) assert(m.rgbRmse<m.baselineRgbRmse);
        }
    }
    Model m; assert(fit(generate(0),m));
    std::vector<uint8_t> lut(LutBytes);
    // Exercise complete LUT generation and verify byte order and boundaries.
    for(int b=0;b<256;++b) fillPlane(m,uint8_t(b),lut.data()+std::size_t(b)*PlaneBytes);
    for(int b: {0,16,140,255}) for(int g: {0,21,170,255}) for(int r: {0,40,190,255}) {
        auto result=mapByte(m,uint8_t(r),uint8_t(g),uint8_t(b));
        std::size_t i=(std::size_t(r)|(std::size_t(g)<<8)|(std::size_t(b)<<16))*3;
        for(int c=0;c<3;++c) assert(lut[i+c]==result[c]);
    }
    std::cout<<"PASS: native HDR10 fit, limited/full signal, validation rejection and whole 48 MiB LUT indexing"<<std::endl;
}
