#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace NMSDK {
// Admission of a proposed group of paths from observed teaching responses.
// The caller owns the frozen graph, drives presentations and commits or
// rolls back a whole expansion. No control observations are needed here.
class NSequentialPatternLearner {
public:
    using Key=std::pair<int,int>; // source address and measured relay count
    using Keys=std::vector<Key>;
    static constexpr double guard=1.e-10;
    static Keys Pool(Keys paths) {
        for (auto k:paths)
            if (k.first<0 || k.second<1 || k.second>641)
                throw std::invalid_argument("invalid route");
        std::sort(paths.begin(),paths.end(),[](Key a,Key b) {
            return a.first==b.first ? a.second>b.second : a.first<b.first;
        });
        paths.erase(std::unique(paths.begin(),paths.end()),paths.end());
        for (std::size_t j=1;j<paths.size();++j)
            if (paths[j-1].first==paths[j].first && paths[j-1].second-paths[j].second<=20)
                throw std::invalid_argument("inseparable input on this profile");
        return paths;
    }
    void Present(bool positive,double peak,double forbidden) {
        if (!std::isfinite(peak) || !std::isfinite(forbidden) || peak<0. ||
            forbidden<0. || peak>1. || forbidden>1.)
            throw std::invalid_argument("invalid potential");
        if (positive) {
            upper_=std::min(upper_,peak);
            positive_=true;
        } else {
            lower_=std::max(lower_,peak);
            negative_=true;
        }
        lower_=std::max(lower_,forbidden);
    }
    double Lower() const {return lower_;}
    double Upper() const {return upper_;}
    double Threshold() const {
        if (!positive_ || !negative_) throw std::logic_error("incomplete demonstration");
        const double t=.5*lower_+.5*upper_;
        return lower_+guard<t && t+guard<upper_ ? t : 0.;
    }
private:
    double lower_=0.,upper_=1.;
    bool positive_=false,negative_=false;
};
} // namespace NMSDK
