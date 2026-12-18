// SPDX-License-Identifier: MIT
#include <lut-calibrator/NativeRgbCalibration.h>
#include <cassert>
#include <iostream>
#include <iomanip>
#include <fstream>
#include <sstream>
#include <string>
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
// Optional private real-device CSV replay, without committing hardware data to Git.
static int replay(const char* csv,const char* output) {
    std::ifstream f(csv); std::string line;
    if(!std::getline(f,line) || line!="reference_r,reference_g,reference_b,capture_r,capture_g,capture_b,samples") return 1;
    std::vector<Sample> samples;
    while(std::getline(f,line)) {
        std::replace(line.begin(),line.end(),',',' ');
        std::istringstream row(line);RGB ref{},raw{};int count=0;
        if(!(row>>ref[0]>>ref[1]>>ref[2]>>raw[0]>>raw[1]>>raw[2]>>count) || count<=0) return 2;
        for(double& v:ref) v/=255;
        for(double& v:raw) v/=255;
        samples.push_back({raw,ref});
    }
    Model m;
    if(!fit(samples,m)) return 3;
    const bool refined=fitRefinement(samples,m);
    std::cout<<"Refinement "<<(refined?"accepted":"rejected; affine fallback")
        <<": byte RMSE "<<m.affineByteRmse<<" -> "<<m.refinedByteRmse
        <<", max "<<m.affineByteMax<<" -> "<<m.refinedByteMax<<std::endl;
    if(refined) {
        bool natural=fitNaturalRefinement(samples,m);
        std::cout<<"Natural "<<(natural?"accepted":"fallback")<<": byte "<<m.refinedByteRmse<<" -> "<<m.naturalByteRmse
            <<", max "<<m.refinedByteMax<<" -> "<<m.naturalByteMax
            <<", neutral "<<m.v2NeutralRmse<<" -> "<<m.naturalNeutralRmse
            <<", OKLab x100 RMS "<<m.v2PerceptualRmse<<" -> "<<m.naturalPerceptualRmse
            <<", OKLab max "<<m.v2PerceptualMax<<" -> "<<m.naturalPerceptualMax<<std::endl;
        std::cout<<"V3.1 strength: smooth "<<m.naturalSmoothWeight<<", neutral "<<m.naturalNeutralStrength
            <<"; "<<m.naturalReason<<"\n"
            <<"Protected RMS: dark "<<m.v2DarkRmse<<" -> "<<m.naturalDarkRmse
            <<", near "<<m.v2NearRmse<<" -> "<<m.naturalNearRmse
            <<", warm "<<m.v2WarmRmse<<" -> "<<m.naturalWarmRmse<<std::endl;
    }
    if(refined) {
        const bool v32=fitV32(samples,m);
        std::cout<<"V3.2 "<<(v32?"accepted":"fallback")<<": "<<m.v32Reason
            <<"; strengths "<<m.v32BoundaryStrength<<", "<<m.v32PrimaryStrength<<std::endl;
        if(m.v32Evaluated) std::cout<<"V3.2 byte "<<m.v32OldRms<<" -> "<<m.v32Rms<<" max "<<m.v32OldMax<<" -> "<<m.v32Max
            <<"; neutral "<<m.v32OldNeutral<<" -> "<<m.v32Neutral<<"; OKLab "<<m.v32OldLab<<" -> "<<m.v32Lab
            <<" max "<<m.v32OldLabMax<<" -> "<<m.v32LabMax<<"\nprimary "<<m.v32OldPrimary<<" -> "<<m.v32Primary
            <<"; boundary "<<m.v32OldBoundary<<" -> "<<m.v32Boundary<<"\ndark "<<m.v32OldDark<<" -> "<<m.v32Dark
            <<"; near "<<m.v32OldNear<<" -> "<<m.v32Near<<"; warm "<<m.v32OldWarm<<" -> "<<m.v32Warm<<std::endl;
    }
    if(output) {
        std::ofstream o(output,std::ios::binary);std::vector<uint8_t> plane(PlaneBytes);
        for(int b=0;b<256;++b) {fillPlane(m,uint8_t(b),plane.data());o.write(reinterpret_cast<const char*>(plane.data()),plane.size());}
        if(!o.good()) return 4;
    }
    return 0;
}
int main(int argc,char** argv) {
    if(argc==2 || argc==3) return replay(argv[1],argc==3?argv[2]:nullptr);
    if(argc!=1) return 1;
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
            const bool refined=fitRefinement(s,m);
            // The third synthetic case reduces aggregate error but worsens its maximum;
            // it must fall back to the validated v1 model.
            assert(refined==(mode!=5));
            assert(bool(m.refinement)==refined);
            if(refined) {
                assert(m.refinedByteRmse<m.affineByteRmse && m.refinedByteMax<=m.affineByteMax);
                auto stillBlack=mapByte(m,uint8_t(std::round(s.front().captured[0]*255)),uint8_t(std::round(s.front().captured[1]*255)),uint8_t(std::round(s.front().captured[2]*255)));
                assert(stillBlack==black);
            }
            if(refined) {
                // The synthetic uniform/limited-range cases do not need a gray-axis model.
                // Reject it rather than worsening already-good neutral measurements.
                auto previous=m.refinement;
                assert(!fitNaturalRefinement(s,m));
                assert(m.refinement==previous && !m.naturalAccepted);
            }
            std::cout<<"  refinement "<<(refined?"accepted":"fallback")<<": "<<m.affineByteRmse<<" -> "<<m.refinedByteRmse<<std::endl;
        }
    }
    // Synthetic gray-axis bias, independent of the private real-device CSV.
    auto samples=generate(0);
    for(auto& sample:samples) {
        auto pq=expectedPq(sample.reference);
        RGB code{.84*pq[0]+.0627,.84*pq[1]+.0627,.84*pq[2]+.0627};
        auto mm=std::minmax_element(sample.reference.begin(),sample.reference.end());
        const double w=std::max(0.,1-(*mm.second-*mm.first)/.08);
        code[1]+=.01*w;code[0]-=.003*w;
        for(auto& v:code) v=std::round(clip(v)*255)/255;
        sample.captured=code;
    }
    Model m; assert(fit(samples,m));
    const Model affine=m;
    assert(fitRefinement(samples,m));
    const Model v2=m;
    assert(fitNaturalRefinement(samples,m));
    assert(m.naturalAccepted && m.naturalEvaluated && m.refinement!=v2.refinement);
    assert(m.naturalNeutralRmse<m.v2NeutralRmse);
    assert(m.naturalPerceptualMax<=m.v2PerceptualMax);
    assert(m.naturalByteMax<=m.refinedByteMax);
    assert(m.naturalSmoothWeight>=0 && m.naturalSmoothWeight<=1);
    assert(m.naturalNeutralStrength>=.5 && m.naturalNeutralStrength<=1);
    assert(m.naturalWarmRmse<=m.v2WarmRmse+.10);
    // Changing the outer holdout labels cannot change the chosen strength.
    // It may (and should) trigger final rejection, but it cannot tune the fit.
    auto perturbed=samples;
    for(std::size_t i=0;i<perturbed.size();i+=5)
        perturbed[i].reference={1-perturbed[i].reference[0],1-perturbed[i].reference[1],1-perturbed[i].reference[2]};
    Model check=v2;
    fitNaturalRefinement(perturbed,check);
    assert(check.naturalSmoothWeight==m.naturalSmoothWeight);
    assert(check.naturalNeutralStrength==m.naturalNeutralStrength);
    // Explicit guard regression: tiny worst-case perceptual increase is rejected.
    NaturalStats old{},now{};
    old.n=now.n=1;old.neutralCount=now.neutralCount=3;
    old.neutral=3;now.neutral=1;
    old.perceptualMax=2.05520;now.perceptualMax=2.05834;
    assert(naturalRejection(old,now).find("worst OKLab error")!=std::string::npos);
    now.perceptualMax=old.perceptualMax;
    assert(naturalRejection(old,now).empty());
    // OKLab sanity: identity, black/white, and channel sensitivity.
    assert(perceptualError({.3,.5,.7},{.3,.5,.7})==0);
    assert(std::abs(perceptualError({0,0,0},{1,1,1})-100)<.001);
    assert(perceptualError({.5,.5,.5},{.5,.4,.5})>0);
    std::cout<<"Synthetic tinted-gray V3.1 accepted: neutral "<<m.v2NeutralRmse<<" -> "<<m.naturalNeutralRmse<<std::endl;
    // Validate the bounded correction and the out-of-support fallback.
    for(int b: {0,16,80,140,200,255}) for(int g: {0,48,100,160,255}) for(int r: {0,40,90,140,250}) {
        const auto old=mapByte(affine,r,g,b), now=mapByte(m,r,g,b);
        for(int c=0;c<3;++c) assert(std::abs(int(old[c])-int(now[c]))<=16);
        if(r>=200||g>=200||b>=200) assert(old==now);
    }
    // V3.2 must preserve the validated model on failure and must not select
    // strengths using held-out labels. Its corrections are bounded and local.
    Model v32Model=m, v32Perturbed=m;
    const bool v32Accepted=fitV32(samples,v32Model);
    if(v32Accepted) {
        assert(v32Model.v32&&v32Model.v32Evaluated);
        assert(v32Model.v32Max<=v32Model.v32OldMax+1e-9);
        assert(v32Model.v32LabMax<=v32Model.v32OldLabMax+1e-9);
    } else assert(!v32Model.v32);
    fitV32(perturbed,v32Perturbed);
    assert(v32Model.v32BoundaryStrength==v32Perturbed.v32BoundaryStrength);
    assert(v32Model.v32PrimaryStrength==v32Perturbed.v32PrimaryStrength);
    // Explicitly test the correction model even if the synthetic data fails its acceptance gate.
    const auto candidate=makeV32(samples,m,-1,1.,.25);
    assert(candidate);
    Model forced=m; forced.v32=candidate;
    for(int b: {0,16,80,140,200,255}) for(int g: {0,48,100,160,255}) for(int r: {0,40,90,140,250}) {
        const auto base=mapByte(affine,r,g,b),previous=mapByte(m,r,g,b),now=mapByte(forced,r,g,b);
        for(int c=0;c<3;++c) assert(std::abs(int(base[c])-int(now[c]))<=16);
        if(r>=200||g>=200||b>=200) assert(previous==now);
    }
    V32Stats v32Old{},v32Now{};
    v32Old.n=v32Now.n=1;v32Old.neutrals=v32Now.neutrals=3;v32Old.primaries=v32Now.primaries=3;
    v32Old.boundaries=v32Now.boundaries=1;v32Old.max=10;v32Now.max=11;
    assert(v32Rejection(v32Old,v32Now).find("worst byte")!=std::string::npos);
    std::vector<uint8_t> lut(LutBytes);
    // Exercise complete LUT generation and verify byte order and boundaries.
    for(int b=0;b<256;++b) fillPlane(forced,uint8_t(b),lut.data()+std::size_t(b)*PlaneBytes);
    for(int b: {0,16,140,255}) for(int g: {0,21,170,255}) for(int r: {0,40,190,255}) {
        auto result=mapByte(forced,uint8_t(r),uint8_t(g),uint8_t(b));
        std::size_t i=(std::size_t(r)|(std::size_t(g)<<8)|(std::size_t(b)<<16))*3;
        for(int c=0;c<3;++c) assert(lut[i+c]==result[c]);
    }
    std::cout<<"PASS: HDR10 validation, V2/V3.1/V3.2 acceptance/fallback, outer holdout isolation, neutral and perceptual validation, bounded correction and full 48 MiB LUT indexing"<<std::endl;
}

