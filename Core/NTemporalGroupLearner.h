#pragma once
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace NMSDK {
// Unsupervised grouping of already learned local sequences. A new pattern
// must match every member at one address, relative to its own first tick.
class NTemporalGroupLearner {
public:
    using Train=std::vector<int>;
    explicit NTemporalGroupLearner(int limit):limit_(limit) {
        if (limit<0) throw std::invalid_argument("negative tolerance");
    }
    int Add(int address,Train times) {
        if (address<0 || times.empty()) throw std::invalid_argument("empty or negative");
        int prev=-21;
        for (int tick:times) {
            if (tick<=prev+20 || tick>=1600) throw std::invalid_argument("invalid time");
            prev=tick;
        }
        const int offset=times.front();
        for (int& v:times) v-=offset;
        int choice=-1;
        for (std::size_t i=0;i<groups_.size();++i) {
            const auto& g=groups_[i];
            if (g.source!=address || times.size()!=g.low.size()) continue;
            bool match=true;
            for (std::size_t j=0;j<times.size();++j)
                if (times[j]-g.low[j]>limit_ || g.high[j]-times[j]>limit_) match=false;
            if (match) {
                if (choice!=-1) throw std::logic_error("ambiguous time group");
                choice=static_cast<int>(i);
            }
        }
        if (choice==-1) {
            groups_.push_back({address,times,times});
            return static_cast<int>(groups_.size());
        }
        auto& g=groups_[choice];
        for (std::size_t j=0;j<times.size();++j) {
            g.low[j]=std::min(g.low[j],times[j]);
            g.high[j]=std::max(g.high[j],times[j]);
        }
        return choice+1;
    }
private:
    struct Group {int source;Train low,high;};
    std::vector<Group> groups_;
    int limit_;
};
} // namespace NMSDK
