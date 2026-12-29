#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace NMSDK::MultiInput {

using Tick = std::int64_t;
enum class Availability { Observed, Missing, Absent };

struct Spike {
    Tick tick;                  // effective leading edge, never recomputed from seconds
    Tick width;
    double seconds;             // original delay relative to the encoding origin
};
struct Line {
    int address;
    Availability availability;
    std::vector<Spike> events;
};
struct Pattern {
    int hz;
    Tick window;                // half-open observation interval [0, window)
    std::vector<Line> lines;
};
struct Labelled {
    Pattern pattern;
    bool positive;
};

inline void require(bool ok,const char* why)
{
    if (!ok) throw std::invalid_argument(why);
}

// An empty event list denotes observed silence only on an Observed line.
// Unknown and absent lines cannot silently supply negative evidence.
inline std::vector<int> addresses(const Pattern& pattern)
{
    require(pattern.hz>0 && pattern.window>0 && !pattern.lines.empty(),"invalid pattern dimensions");
    std::vector<int> ids;
    for (const auto& line : pattern.lines) {
        require(line.address>=0 && line.availability==Availability::Observed,"unobserved input");
        ids.push_back(line.address);
        Tick end = -1;
        for (const auto& e : line.events) {
            require(e.tick>end && e.tick<pattern.window && e.width>0 &&
                    e.width<=pattern.window-e.tick,"overlapping, touching or truncated pulses");
            require(std::isfinite(e.seconds) && e.seconds>=0.,"invalid source delay");
            end=e.tick+e.width;
        }
    }
    std::sort(ids.begin(),ids.end());
    require(std::adjacent_find(ids.begin(),ids.end())==ids.end(),"duplicate address");
    return ids;
}

// Each learned path transmits every front of one line with a nonnegative delay.
// Matching is causal: at an incoming edge test the complete trailing interval,
// including silence on the other registered lines. No sample end or label is read.
using Path = std::pair<Tick,int>; // delay, physical address
using Branch = std::vector<Path>;
struct Structure {
    int hz=0;
    std::vector<int> ids;
    std::vector<Branch> branches;
    Tick span=0;

    static Structure learn(const std::vector<Pattern>& examples)
    {
        require(!examples.empty(),"missing examples");
        Structure result;
        result.hz=examples.front().hz;
        result.ids=addresses(examples.front());
        for (const auto& p : examples) {
            require(p.hz==result.hz && addresses(p)==result.ids,"incompatible training inputs");
            Tick last=-1;
            for (const auto& line : p.lines)
                if (!line.events.empty()) last=std::max(last,line.events.back().tick);
            require(last>=0,"silent target has no detection time");
            Branch branch;
            for (const auto& line : p.lines)
                for (const auto& e : line.events)
                    branch.emplace_back(last-e.tick,line.address);
            std::sort(branch.begin(),branch.end());
            result.span=std::max(result.span,branch.back().first);
            if (std::find(result.branches.begin(),result.branches.end(),branch)==result.branches.end())
                result.branches.push_back(std::move(branch));
        }
        return result;
    }
};

class Stream {
    Tick step_=0;
    std::vector<int> previous_;
    std::vector<int> binding_;
    std::deque<Path> edges_;    // absolute tick, address. Within each tick in descending address order.
public:
    void reset() { *this=Stream(); }

    bool advance(const Structure& graph,const std::vector<int>& ids,const std::vector<int>& levels)
    {
        require(!graph.branches.empty() && levels.size()==ids.size() &&
                std::all_of(levels.begin(),levels.end(),[](int v){return v==0 || v==1;}),
                "invalid signal");
        if (binding_.empty()) {
            auto sorted=ids;
            std::sort(sorted.begin(),sorted.end());
            require(sorted==graph.ids,"unknown input schema");
            binding_=ids;
            previous_.assign(ids.size(),0);
        }
        require(ids==binding_,"rewire only after reset");
        require(step_<std::numeric_limits<Tick>::max(),"tick overflow");
        const Tick now=step_++;
        while (!edges_.empty() && edges_.front().first<now-graph.span) edges_.pop_front();
        std::vector<int> fronts;
        for (size_t j=0;j<ids.size();++j)
            if (levels[j] && !previous_[j]) fronts.push_back(ids[j]);
        previous_=levels;
        if (fronts.empty()) return false;
        std::sort(fronts.rbegin(),fronts.rend());
        for (int id : fronts) edges_.emplace_back(now,id);
        for (const auto& branch : graph.branches) {
            if (branch.size()>edges_.size()) continue;
            auto edge=edges_.rbegin();
            bool match=true;
            for (const auto& path : branch) {
                if (now-edge->first!=path.first || edge->second!=path.second) {
                    match=false;
                    break;
                }
                ++edge;
            }
            if (match && (edge==edges_.rend() || now-edge->first>branch.back().first))
                return true;
        }
        return false;
    }
};

} // namespace NMSDK::MultiInput
