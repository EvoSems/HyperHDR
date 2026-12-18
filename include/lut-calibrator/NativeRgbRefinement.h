// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <vector>
#include <utility>

namespace NativeRgbCalibration {
using RGB = std::array<double,3>;

// Immutable spatial index. All searches use stack-local state; no allocation per LUT entry.
class RgbSampleIndex {
    static constexpr std::size_t None = std::numeric_limits<std::size_t>::max();
    struct Node { std::size_t sample, left = None, right = None; unsigned axis; };
    struct Hit {
        double distance;
        std::size_t sample;
        bool operator<(const Hit& other) const {
            return distance < other.distance || (distance == other.distance && sample < other.sample);
        }
    };
    std::vector<RGB> _points;
    std::vector<Node> _nodes;
    std::size_t _root = None;
    std::size_t build(std::vector<std::size_t>& ids, std::size_t first, std::size_t last, unsigned axis) {
        if (first == last) return None;
        const std::size_t mid = first + (last-first)/2;
        std::nth_element(ids.begin()+first, ids.begin()+mid, ids.begin()+last,
            [&](std::size_t a, std::size_t b) {
                return _points[a][axis] < _points[b][axis] ||
                    (_points[a][axis] == _points[b][axis] && a < b);
            });
        const std::size_t node = _nodes.size();
        _nodes.push_back({ids[mid], None, None, axis});
        auto left = build(ids, first, mid, (axis+1)%3);
        auto right = build(ids, mid+1, last, (axis+1)%3);
        _nodes[node].left = left; _nodes[node].right = right;
        return node;
    }
    static double distanceSquared(const RGB& a, const RGB& b) {
        double d = 0;
        for (int c=0;c<3;++c) { double v=a[c]-b[c]; d+=v*v; }
        return d;
    }
    void nearest(std::size_t node, const RGB& point, double& best) const {
        if (node==None) return;
        const auto& n = _nodes[node]; const auto& p = _points[n.sample];
        best = std::min(best,distanceSquared(p,point));
        const double diff=point[n.axis]-p[n.axis];
        nearest(diff<0?n.left:n.right, point, best);
        if (diff*diff < best) nearest(diff<0?n.right:n.left, point, best);
    }
    template<std::size_t K>
    void nearestK(std::size_t node, const RGB& point, std::array<Hit,K>& heap, std::size_t& count) const {
        if(node==None) return;
        const auto& n=_nodes[node]; const auto& p=_points[n.sample];
        const Hit hit{distanceSquared(p,point),n.sample};
        if(count<K) { heap[count++]=hit; std::push_heap(heap.begin(),heap.begin()+count); }
        else if(hit<heap[0]) {
            std::pop_heap(heap.begin(),heap.end()); heap[K-1]=hit;
            std::push_heap(heap.begin(),heap.end());
        }
        const double diff=point[n.axis]-p[n.axis];
        nearestK(diff<0?n.left:n.right,point,heap,count);
        if(count<K || diff*diff<=heap[0].distance)
            nearestK(diff<0?n.right:n.left,point,heap,count);
    }
    void accumulateRadius(std::size_t node,const RGB& point,const std::vector<RGB>& residual,
                          RGB& total,double& weights) const {
        if(node==None) return;
        constexpr double Radius=0.20, Sigma=0.06;
        const auto& n=_nodes[node]; const auto& at=_points[n.sample];
        const double d2=distanceSquared(at,point);
        if(d2<Radius*Radius) {
            const double t=std::clamp((std::sqrt(d2)/Radius-0.75)/0.25,0.0,1.0);
            // Smooth compact support, including a taper to zero at the boundary.
            const double w=std::exp(-0.5*d2/(Sigma*Sigma))*(1-t*t*(3-2*t));
            weights+=w;
            for(int c=0;c<3;++c) total[c]+=w*residual[n.sample][c];
        }
        const double diff=point[n.axis]-at[n.axis];
        accumulateRadius(diff<0?n.left:n.right,point,residual,total,weights);
        if(diff*diff<Radius*Radius)
            accumulateRadius(diff<0?n.right:n.left,point,residual,total,weights);
    }
public:
    RGB smoothResidual(const RGB& point,const std::vector<RGB>& residual) const {
        RGB total{};double weights=0;
        accumulateRadius(_root,point,residual,total,weights);
        // Zero prior prevents a discontinuity where the last supported sample disappears.
        const double denominator=std::max(weights,0.05);
        for(double& v:total) v/=denominator;
        return total;
    }
    explicit RgbSampleIndex(std::vector<RGB> points) : _points(std::move(points)) {
        std::vector<std::size_t> ids(_points.size());
        for(std::size_t i=0;i<ids.size();++i) ids[i]=i;
        _nodes.reserve(ids.size()); _root=build(ids,0,ids.size(),0);
    }
    double nearestDistance(const RGB& point, double limit) const {
        double best=limit*limit;
        nearest(_root,point,best);
        return std::sqrt(best);
    }
    RGB weightedResidual(const RGB& point, const std::vector<RGB>& residual) const {
        constexpr std::size_t K=64;
        constexpr double Sigma=0.08;
        std::array<Hit,K> heap{}; std::size_t count=0;
        nearestK(_root,point,heap,count);
        if(!count) return {};
        // Stable order, and subtract the smallest distance before exp for numerical stability.
        std::sort(heap.begin(),heap.begin()+count);
        RGB sum{}; double weights=0;
        for(std::size_t i=0;i<count;++i) {
            const double w=std::exp(-0.5*(heap[i].distance-heap[0].distance)/(Sigma*Sigma));
            weights+=w;
            for(int c=0;c<3;++c) sum[c]+=w*residual[heap[i].sample][c];
        }
        for(double& v:sum) v/=weights;
        return sum;
    }
};

struct NeutralAnchor {
    double level;
    RGB code, residual;
};
class RgbResidualModel {
    RgbSampleIndex _capture, _mapped;
    std::vector<RGB> _residual;
    RGB _minimum, _maximum;
    double _smoothWeight, _neutralStrength;
    std::vector<NeutralAnchor> _neutral;
    static double smooth(double x) { x=std::clamp(x,0.0,1.0); return x*x*(3-2*x); }
public:
    RgbResidualModel(std::vector<RGB> capture, std::vector<RGB> mapped, std::vector<RGB> residual,double smoothWeight=0.0,double neutralStrength=1.0)
        : _capture(capture), _mapped(std::move(mapped)), _residual(std::move(residual)),
          _minimum{255,255,255}, _maximum{0,0,0}, _smoothWeight(std::clamp(smoothWeight,0.0,1.0)), _neutralStrength(std::clamp(neutralStrength,0.0,1.0)) {
        for(const auto& p:capture) for(int c=0;c<3;++c) {
            _minimum[c]=std::min(_minimum[c],p[c]);
            _maximum[c]=std::max(_maximum[c],p[c]);
        }
    }
    bool setNeutralAnchors(std::vector<NeutralAnchor> anchors) {
        if(anchors.size()<8) return false;
        // The reference ramp is provided in increasing gray order. Reject a folded/clipped ramp.
        for(std::size_t i=1;i<anchors.size();++i)
            if(anchors[i].level<=anchors[i-1].level+0.01) return false;
        _neutral=std::move(anchors);
        return true;
    }
    RGB localCorrect(const RGB& input, const RGB& base) const {
        constexpr double Limit=16.0/255.0;
        const auto mm=std::minmax_element(base.begin(),base.end());
        const double lo=*mm.first, hi=*mm.second;
        // Do not alter shadows/white or extrapolate far from measured capture values.
        if(hi<=0.20 || lo>=1.0) return base;
        RGB code{};
        for(int c=0;c<3;++c) {
            code[c]=input[c]*255.0;
            if(code[c]<=_minimum[c]-8 || code[c]>=_maximum[c]+8) return base;
        }
        const double distance=_capture.nearestDistance(code,8);
        if(distance>=8) return base;
        const double weight=(1-smooth((distance-3)/5))*smooth((hi-0.20)/0.10)*smooth((1-lo)/0.05);
        if(weight<=0) return base;
        auto correction=_smoothWeight==1.0?_mapped.smoothResidual(base,_residual):_mapped.weightedResidual(base,_residual);
        if(_smoothWeight>0.0 && _smoothWeight<1.0) {
            const auto tapered=_mapped.smoothResidual(base,_residual);
            for(int c=0;c<3;++c) correction[c]+=_smoothWeight*(tapered[c]-correction[c]);
        }
        double mean=0;
        for(double& v:correction) {v=std::clamp(v,-Limit,Limit)*weight; mean+=v/3;}
        const double chroma=smooth((hi-lo)/0.10);
        RGB out{};
        for(int c=0;c<3;++c) out[c]=std::clamp(base[c]+mean+(correction[c]-mean)*chroma,0.0,1.0);
        return out;
    }
    RGB correct(const RGB& input,const RGB& base) const {
        auto out=localCorrect(input,base);
        if(_neutral.empty()) return out;
        constexpr double Limit=16.0/255.0;
        RGB code{input[0]*255,input[1]*255,input[2]*255};
        const double level=(code[0]+code[1]+code[2])/3;
        const double edge=smooth((level-_neutral.front().level+4)/4)*
                          smooth((_neutral.back().level+4-level)/4);
        if(edge<=0) return out;
        auto high=std::lower_bound(_neutral.begin(),_neutral.end(),level,
            [](const NeutralAnchor& a,double v){return a.level<v;});
        if(high==_neutral.end()) --high;
        auto low=high==_neutral.begin()?high:high-1;
        const double t=high==low?0:std::clamp((level-low->level)/(high->level-low->level),0.0,1.0);
        RGB residual{};double distance=0;
        for(int c=0;c<3;++c) {
            const double neutralCode=low->code[c]+t*(high->code[c]-low->code[c]);
            distance=std::max(distance,std::abs(code[c]-neutralCode));
            residual[c]=low->residual[c]+t*(high->residual[c]-low->residual[c]);
        }
        // Three capture-code values is deliberately narrow: do not desaturate near-neutral content.
        const double weight=_neutralStrength*edge*(1-smooth(distance/3));
        if(weight<=0) return out;
        for(int c=0;c<3;++c)
            out[c]=std::clamp(out[c]+weight*residual[c],std::max(0.0,base[c]-Limit),std::min(1.0,base[c]+Limit));
        return out;
    }
};
}
