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
public:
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

class RgbResidualModel {
    RgbSampleIndex _capture, _mapped;
    std::vector<RGB> _residual;
    RGB _minimum, _maximum;
    static double smooth(double x) { x=std::clamp(x,0.0,1.0); return x*x*(3-2*x); }
public:
    RgbResidualModel(std::vector<RGB> capture, std::vector<RGB> mapped, std::vector<RGB> residual)
        : _capture(capture), _mapped(std::move(mapped)), _residual(std::move(residual)),
          _minimum{255,255,255}, _maximum{0,0,0} {
        for(const auto& p:capture) for(int c=0;c<3;++c) {
            _minimum[c]=std::min(_minimum[c],p[c]);
            _maximum[c]=std::max(_maximum[c],p[c]);
        }
    }
    RGB correct(const RGB& input, const RGB& base) const {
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
        auto correction=_mapped.weightedResidual(base,_residual);
        double mean=0;
        for(double& v:correction) {v=std::clamp(v,-Limit,Limit)*weight; mean+=v/3;}
        const double chroma=smooth((hi-lo)/0.10);
        RGB out{};
        for(int c=0;c<3;++c) out[c]=std::clamp(base[c]+mean+(correction[c]-mean)*chroma,0.0,1.0);
        return out;
    }
};
}
