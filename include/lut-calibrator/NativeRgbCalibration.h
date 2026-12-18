// SPDX-License-Identifier: MIT
#pragma once
// Experimental native 8-bit RGB HDR10 calibration for HyperHDR's 17^3
// reference board. No Qt or YUV conversion dependency.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <limits>
#include <cstddef>
#include <lut-calibrator/NativeRgbRefinement.h>

namespace NativeRgbCalibration {
using RGB = std::array<double,3>;
using ByteRGB = std::array<uint8_t,3>;
constexpr double ReferenceWhiteNits = 200.0;
constexpr std::size_t PlaneBytes = 256u*256u*3u;
constexpr std::size_t LutBytes = 256u*PlaneBytes;
struct Sample { RGB captured; RGB reference; }; // normalized RGB bytes, reference sRGB
struct Model {
    std::array<std::array<double,4>,3> affine{};
    double pqRmse = 0, pqMax = 0, sdrRmse = 0;
    double rgbRmse = 0, rgbMax = 0, baselineRgbRmse = 0;
    std::shared_ptr<const RgbResidualModel> refinement;
    double affineByteRmse = 0, refinedByteRmse = 0, affineByteMax = 0, refinedByteMax = 0;
    bool naturalAccepted = false, naturalEvaluated = false;
    double v2PerceptualRmse=0,naturalPerceptualRmse=0,v2PerceptualMax=0,naturalPerceptualMax=0;
    double v2NeutralRmse=0,naturalNeutralRmse=0,naturalByteRmse=0,naturalByteMax=0;

};
inline double clip(double x) { return std::clamp(x,0.0,1.0); }
inline double srgbDecode(double x) { x=clip(x); return x<=0.04045 ? x/12.92 : std::pow((x+0.055)/1.055,2.4); }
inline double srgbEncode(double x) { x=clip(x); return x<=0.0031308 ? 12.92*x : 1.055*std::pow(x,1.0/2.4)-0.055; }
inline double pqEncode(double nits) {
    constexpr double m1=2610.0/16384,m2=2523.0/32,c1=3424.0/4096,c2=2413.0/128,c3=2392.0/128;
    double t=std::pow(clip(nits/10000.0),m1);
    return std::pow((c1+c2*t)/(1+c3*t),m2);
}
inline double pqDecode(double x) {
    constexpr double m1=2610.0/16384,m2=2523.0/32,c1=3424.0/4096,c2=2413.0/128,c3=2392.0/128;
    double t=std::pow(clip(x),1/m2);
    return 10000.0*std::pow(std::max(t-c1,0.0)/(c2-c3*t),1/m1);
}
// BT.709/sRGB and BT.2020 linear RGB, both D65.
inline RGB to2020(const RGB& v) {
    return {0.627404*v[0]+0.329283*v[1]+0.043313*v[2],
            0.069097*v[0]+0.919540*v[1]+0.011363*v[2],
            0.016391*v[0]+0.088013*v[1]+0.895596*v[2]};
}
inline RGB to709(const RGB& v) {
    return {1.660491*v[0]-0.587641*v[1]-0.072850*v[2],
            -0.124550*v[0]+1.132900*v[1]-0.008350*v[2],
            -0.018151*v[0]-0.100579*v[1]+1.118730*v[2]};
}
inline RGB expectedPq(const RGB& reference) {
    auto v=to2020({srgbDecode(reference[0]),srgbDecode(reference[1]),srgbDecode(reference[2])});
    for(auto& c:v) c=pqEncode(c*ReferenceWhiteNits);
    return v;
}
inline RGB transform(const Model& m, const RGB& x) {
    RGB out{};
    for (int c=0;c<3;++c) out[c]=m.affine[c][0]*x[0]+m.affine[c][1]*x[1]+m.affine[c][2]*x[2]+m.affine[c][3];
    return out;
}
inline RGB mapPq(RGB p) {
    for(auto& x:p) x=pqDecode(x)/ReferenceWhiteNits;
    auto out=to709(p);
    // Simple ambient-light rendering: keep reference white at full output,
    // preserve positive channel ratios above white; no claim of display-grade HDR roll-off.
    double peak=std::max({1.0,out[0],out[1],out[2]});
    for(auto& x:out) x=srgbEncode(x/peak);
    return out;
}
inline ByteRGB mapByte(const Model& m, uint8_t r,uint8_t g,uint8_t b) {
    RGB input{r/255.0,g/255.0,b/255.0};
    auto rgb=mapPq(transform(m,input));
    if(m.refinement) rgb=m.refinement->correct(input,rgb);
    return {uint8_t(std::lround(rgb[0]*255)),uint8_t(std::lround(rgb[1]*255)),uint8_t(std::lround(rgb[2]*255))};
}
// Fit an affine correction in code space from *measured* RGB to known
// PQ/BT.2020 values. Reserve every fifth sample for out-of-fit validation.
inline bool fitAffine(const std::vector<Sample>& samples,bool pq,Model& model) {
    double a[4][7]{};
    for(std::size_t i=0;i<samples.size();++i) {
        if(i%5==0) continue;
        const auto& s=samples[i]; auto t=pq?expectedPq(s.reference):s.reference;
        double x[4]={s.captured[0],s.captured[1],s.captured[2],1.0};
        for(int row=0;row<4;++row) {
            for(int col=0;col<4;++col) a[row][col]+=x[row]*x[col];
            for(int c=0;c<3;++c) a[row][4+c]+=x[row]*t[c];
        }
    }
    for(int col=0;col<4;++col) {
        int pivot=col;
        for(int row=col+1;row<4;++row) if(std::abs(a[row][col])>std::abs(a[pivot][col])) pivot=row;
        if(!std::isfinite(a[pivot][col]) || std::abs(a[pivot][col])<1e-9) return false;
        for(int j=0;j<7;++j) std::swap(a[pivot][j],a[col][j]);
        const double div=a[col][col];
        for(int j=col;j<7;++j) a[col][j]/=div;
        for(int row=0;row<4;++row) if(row!=col) {
            const double f=a[row][col];
            for(int j=col;j<7;++j) a[row][j]-=f*a[col][j];
        }
    }
    for(int c=0;c<3;++c) for(int j=0;j<4;++j) {
        model.affine[c][j]=a[j][4+c];
        if(!std::isfinite(model.affine[c][j])) return false;
    }
    return true;
}
inline bool fit(const std::vector<Sample>& samples,Model& model) {
    model=Model{};
    if(samples.size()!=17u*17u*17u) return false;
    for(const auto& s:samples) for(double c:s.captured) if(!std::isfinite(c)||c<0||c>1) return false;
    for(const auto& s:samples) for(double c:s.reference) if(!std::isfinite(c)||c<0||c>1) return false;
    Model sdr;
    if(!fitAffine(samples,true,model)||!fitAffine(samples,false,sdr)) return false;
    double pqSq=0,sdrSq=0,rgbSq=0,baselineSq=0,maxPq=0,maxRgb=0; std::size_t n=0;
    for(std::size_t i=0;i<samples.size();i+=5) {
        const auto& s=samples[i]; auto expected=expectedPq(s.reference);
        auto p=transform(model,s.captured), d=transform(sdr,s.captured);
        auto mapped=mapPq(p), baseline=mapPq(s.captured);
        for(int c=0;c<3;++c) {
            double e=(p[c]-expected[c])*255, se=(d[c]-s.reference[c])*255;
            double re=(mapped[c]-s.reference[c])*255, be=(baseline[c]-s.reference[c])*255;
            pqSq+=e*e; sdrSq+=se*se; rgbSq+=re*re; baselineSq+=be*be;
            maxPq=std::max(maxPq,std::abs(e)); maxRgb=std::max(maxRgb,std::abs(re)); ++n;
        }
    }
    model.pqRmse=std::sqrt(pqSq/n); model.sdrRmse=std::sqrt(sdrSq/n);
    model.rgbRmse=std::sqrt(rgbSq/n); model.baselineRgbRmse=std::sqrt(baselineSq/n);
    model.pqMax=maxPq; model.rgbMax=maxRgb;
    // Refuse unknown transfer functions, SDR video, clipping/strongly distorted
    // captures, swapped channels, or implausible extrapolation. Do not replace an
    // existing LUT on failure. This is deliberately conservative for testing.
    for(int c=0;c<3;++c) {
        if(model.affine[c][c]<0.65||model.affine[c][c]>1.55||std::abs(model.affine[c][3])>0.15) return false;
        for(int j=0;j<3;++j) if(j!=c&&std::abs(model.affine[c][j])>0.30) return false;
    }
    return model.pqRmse<=3.0 && model.pqMax<=12.0 && model.pqRmse+0.5<model.sdrRmse
        && model.rgbRmse<=12.0 && model.rgbMax<=65.0
        && model.rgbRmse<=model.baselineRgbRmse+0.5;
}
// OKLab reference conversion: https://bottosson.github.io/posts/oklab/
// Evaluate emitted SDR code values in a perceptual space (not a display measurement).
inline RGB toOklab(const RGB& v) {
    const double r=srgbDecode(v[0]),g=srgbDecode(v[1]),b=srgbDecode(v[2]);
    const double l=std::cbrt(.4122214708*r+.5363325363*g+.0514459929*b);
    const double m=std::cbrt(.2119034982*r+.6806995451*g+.1073969566*b);
    const double s=std::cbrt(.0883024619*r+.2817188376*g+.6299787005*b);
    return {.2104542553*l+.7936177850*m-.0040720468*s,
            1.9779984951*l-2.4285922050*m+.4505937099*s,
            .0259040371*l+.7827717662*m-.8086757660*s};
}
inline double perceptualError(const RGB& a,const RGB& b) {
    auto x=toOklab(a),y=toOklab(b);
    double d=0;for(int c=0;c<3;++c){double e=(x[c]-y[c])*100;d+=e*e;}
    return std::sqrt(d);
}
inline RGB quantize(const RGB& v) {
    return {std::lround(clip(v[0])*255)/255.,std::lround(clip(v[1])*255)/255.,std::lround(clip(v[2])*255)/255.};
}
// After the original PQ/SDR validation, learn bounded local sRGB residuals from
// the same 80% training partition. Never use held-out target colours to fit.
inline bool fitRefinement(const std::vector<Sample>& samples,Model& model) {
    model.refinement.reset();
    model.affineByteRmse=model.refinedByteRmse=model.affineByteMax=model.refinedByteMax=0;
    if(samples.size()!=17u*17u*17u) return false;
    std::vector<RGB> capture,mapped,residual;
    for(std::size_t i=0;i<samples.size();++i) if(i%5!=0) {
        const auto& s=samples[i];
        RGB code{},error{}; auto base=mapPq(transform(model,s.captured));
        for(int c=0;c<3;++c) {code[c]=s.captured[c]*255; error[c]=s.reference[c]-base[c];}
        capture.push_back(code); mapped.push_back(base); residual.push_back(error);
    }
    auto candidate=std::make_shared<RgbResidualModel>(std::move(capture),std::move(mapped),std::move(residual));
    // Measure actual byte-LUT output (including quantisation), not continuous model output.
    double oldSq=0,newSq=0,oldMax=0,newMax=0;
    double darkOld=0,darkNew=0,neutralOld=0,neutralNew=0;
    std::size_t n=0,darkCount=0,neutralCount=0;
    for(std::size_t i=0;i<samples.size();i+=5) {
        const auto& s=samples[i]; RGB input{};
        for(int c=0;c<3;++c) input[c]=std::lround(clip(s.captured[c])*255)/255.0;
        auto base=mapPq(transform(model,input)); auto refined=candidate->correct(input,base);
        const auto mm=std::minmax_element(s.reference.begin(),s.reference.end());
        for(int c=0;c<3;++c) {
            const double e=std::lround(base[c]*255)-s.reference[c]*255;
            const double f=std::lround(refined[c]*255)-s.reference[c]*255;
            oldSq+=e*e;newSq+=f*f;oldMax=std::max(oldMax,std::abs(e));newMax=std::max(newMax,std::abs(f));++n;
            if(*mm.second<0.25) {darkOld+=e*e;darkNew+=f*f;++darkCount;}
            if(*mm.second-*mm.first<0.15) {neutralOld+=e*e;neutralNew+=f*f;++neutralCount;}
        }
    }
    model.affineByteRmse=std::sqrt(oldSq/n);model.refinedByteRmse=std::sqrt(newSq/n);
    model.affineByteMax=oldMax;model.refinedByteMax=newMax;
    // Require meaningful improvement; avoid worsening worst error or protected dark/neutral groups.
    const auto groupOkay=[](double old,double now,std::size_t count) {
        return !count || std::sqrt(now/count)<=std::sqrt(old/count)+0.10;
    };
    if(!std::isfinite(model.refinedByteRmse) ||
       model.refinedByteRmse+0.05>model.affineByteRmse ||
       model.refinedByteRmse>0.99*model.affineByteRmse ||
       newMax>oldMax || !groupOkay(darkOld,darkNew,darkCount) ||
       !groupOkay(neutralOld,neutralNew,neutralCount)) return false;
    model.refinement=std::move(candidate);
    return true;
}

// V3 candidate. Preserve the accepted V2 unless the new perceptual/neutral
// validation passes; the LUT is still the only artifact used while streaming.
inline bool fitNaturalRefinement(const std::vector<Sample>& samples,Model& model) {
    model.naturalAccepted=false;model.naturalEvaluated=false;
    if(!model.refinement || samples.size()!=17u*17u*17u) return false;
    std::vector<RGB> capture,mapped,residual;
    for(std::size_t i=0;i<samples.size();++i) if(i%5!=0) {
        const auto& s=samples[i];RGB code{},error{};auto base=mapPq(transform(model,s.captured));
        for(int c=0;c<3;++c){code[c]=s.captured[c]*255;error[c]=s.reference[c]-base[c];}
        capture.push_back(code);mapped.push_back(base);residual.push_back(error);
    }
    auto candidate=std::make_shared<RgbResidualModel>(std::move(capture),std::move(mapped),std::move(residual),true);
    std::vector<NeutralAnchor> anchors;
    for(std::size_t i=0;i<samples.size();++i) if(i%5!=0) {
        const auto& s=samples[i];
        if(s.reference[0]!=s.reference[1]||s.reference[1]!=s.reference[2]) continue;
        auto base=mapPq(transform(model,s.captured));
        auto corrected=candidate->localCorrect(s.captured,base);
        RGB code{},error{};double level=0;
        for(int c=0;c<3;++c){code[c]=s.captured[c]*255;error[c]=s.reference[c]-corrected[c];level+=code[c]/3;}
        anchors.push_back({level,code,error});
    }
    if(!candidate->setNeutralAnchors(std::move(anchors))) return false;
    double oldPercept=0,newPercept=0,oldMax=0,newMax=0,newSq=0,newByteMax=0;
    double neutralOld=0,neutralNew=0,darkOld=0,darkNew=0,nearOld=0,nearNew=0;
    std::size_t n=0,neutralCount=0,darkCount=0,nearCount=0;
    for(std::size_t i=0;i<samples.size();i+=5) {
        const auto& s=samples[i];auto input=quantize(s.captured);
        auto base=mapPq(transform(model,input));
        auto old=quantize(model.refinement->correct(input,base)),now=quantize(candidate->correct(input,base));
        const double oe=perceptualError(old,s.reference),ne=perceptualError(now,s.reference);
        oldPercept+=oe*oe;newPercept+=ne*ne;oldMax=std::max(oldMax,oe);newMax=std::max(newMax,ne);
        const auto mm=std::minmax_element(s.reference.begin(),s.reference.end());
        for(int c=0;c<3;++c) {
            const double a=(old[c]-s.reference[c])*255,b=(now[c]-s.reference[c])*255;
            newSq+=b*b;newByteMax=std::max(newByteMax,std::abs(b));
            if(*mm.second==*mm.first){neutralOld+=a*a;neutralNew+=b*b;++neutralCount;}
            if(*mm.second<.25){darkOld+=a*a;darkNew+=b*b;++darkCount;}
            if(*mm.second-*mm.first<.15){nearOld+=a*a;nearNew+=b*b;++nearCount;}
        }
        ++n;
    }
    model.v2PerceptualRmse=std::sqrt(oldPercept/n);model.naturalPerceptualRmse=std::sqrt(newPercept/n);
    model.v2PerceptualMax=oldMax;model.naturalPerceptualMax=newMax;
    model.naturalByteRmse=std::sqrt(newSq/(3*n));model.naturalByteMax=newByteMax;
    if(!neutralCount) return false;
    model.naturalEvaluated=true;
    model.v2NeutralRmse=std::sqrt(neutralOld/neutralCount);model.naturalNeutralRmse=std::sqrt(neutralNew/neutralCount);
    const auto groupOkay=[](double old,double now,std::size_t count){
        return !count||std::sqrt(now/count)<=std::sqrt(old/count)+.10;
    };
    // Small code-RMS tolerance permits smoother, more neutral colour rather than chasing
    // the last code value. Also bound perceptual RMS, require lower gray error and
    // non-increasing worst perceptual and channel errors.
    if(!std::isfinite(model.naturalPerceptualRmse)||
       model.naturalByteRmse>model.refinedByteRmse+.025||
       model.naturalByteMax>model.refinedByteMax+1e-9||
       model.naturalPerceptualRmse>model.v2PerceptualRmse+.003||
       model.naturalPerceptualMax>model.v2PerceptualMax+1e-9||
       model.naturalNeutralRmse>model.v2NeutralRmse*.90||
       !groupOkay(darkOld,darkNew,darkCount)||!groupOkay(nearOld,nearNew,nearCount)) return false;
    model.refinement=std::move(candidate);model.naturalAccepted=true;
    return true;
}

inline void fillPlane(const Model& model,uint8_t b,uint8_t* dest) {
    // R fastest, then G, then B, packed RGB output matches HyperHDR LUT_INDEX.
    for(int g=0;g<256;++g) for(int r=0;r<256;++r) {
        auto out=mapByte(model,uint8_t(r),uint8_t(g),b);
        const std::size_t idx=(std::size_t(g)*256+r)*3;
        std::copy(out.begin(),out.end(),dest+idx);
    }
}
}
