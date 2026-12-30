#pragma once
#include "NFixedTopologyLearner.h"
#include "NToleranceThresholdLearner.h"
#include <cstdint>
#include <set>
#include <utility>

namespace NMSDK {
// Fixed branches, two exploratory moves. Both criteria can share a measured
// geometry, but only Preserve consults the supplemental first-response tests.
class NPathAcceptanceLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    using Paths=std::vector<Path>;
    using Cut=NToleranceThresholdLearner::Decision;
    using Train=std::vector<std::vector<int>>;
    using Mask=std::uint64_t;
    enum class Direction { Axon, Dendrite, Joint };
    enum class Criterion { Margin, Preserve };
    enum class State { Measuring, Returning, Selected, Refused };

    // Complete rising-edge lists on the ordered inputs. Bit j labels probe j.
    static Mask Distinct(const std::vector<Train>& training,const std::vector<Train>& probes) {
        MultiInput::require(!training.empty() && !training[0].empty() && probes.size()<=64,
                            "probe schema");
        std::set<Train> seen;
        auto insert=[&](const Train& train) {
            MultiInput::require(train.size()==training[0].size(),"input count");
            for (const auto& channel:train) {
                int prev=-1;
                for (int tick:channel) {
                    MultiInput::require(tick>prev,"edge order");
                    prev=tick;
                }
            }
            return seen.insert(train).second;
        };
        for (const auto& train:training) insert(train);
        Mask result=0;
        for (size_t j=0;j<probes.size();++j)
            if (insert(probes[j])) result|=Mask(1)<<j;
        return result;
    }

    NPathAcceptanceLearner(Paths start,std::vector<size_t> branches,Direction dir,Criterion rule,
                           double tolerance=1.e-10):
        paths_(std::move(start)),indices_(std::move(branches)),dir_(dir),rule_(rule),tol_(tolerance) {
        using MultiInput::require;
        require(dir==Direction::Axon || dir==Direction::Dendrite || dir==Direction::Joint,"direction");
        require(rule==Criterion::Margin || rule==Criterion::Preserve,"criterion");
        require(!indices_.empty() && std::isfinite(tolerance) && tolerance>=0.,"search schema");
        std::set<size_t> used;
        for (auto j:indices_) {
            require(j<paths_.size() && used.insert(j).second,"modified branch");
            const auto& p=paths_[j];
            require(p.length>(dir==Direction::Dendrite?2:int(dir==Direction::Joint)) &&
                    p.relays>=1 && p.relays<=(dir==Direction::Dendrite?641:639),"move bounds");
        }
    }

    // A bit is set only for an on-time first response. The baseline, not
    // a temporarily preferred candidate, defines what must be preserved.
    void Observe(const Cut& c,Mask timely=0,Mask distinct=0) {
        MultiInput::require(state_==State::Measuring && std::isfinite(c.threshold) &&
            std::isfinite(c.lower) && std::isfinite(c.upper) &&
            (!c.admitted || (c.lower<c.threshold && c.threshold<c.upper)),"invalid score");
        if (step_==0) {
            if (!c.admitted) { state_=State::Refused; return; }
            protect_=rule_==Criterion::Preserve ? timely & distinct : 0;
        }
        lost_=protect_ & ~timely;
        const double value=std::min(c.threshold-c.lower,c.upper-c.threshold);
        if (c.admitted && !lost_ && (best_<0 || value>score_+tol_)) {
            score_=value;
            best_=step_;
            chosen_=c;
        }
        if (step_<2) {
            move(1);
        } else state_=best_==2 ? State::Selected : State::Returning;
    }
    void UndoStep() {
        MultiInput::require(state_==State::Returning,"no pending reversal");
        move(-1);
        if (step_==best_) state_=State::Selected;
    }
    const Paths& Current() const { return paths_; }
    int Step() const { return step_; }
    int Best() const { return best_; }
    size_t Edits() const { return edits_; }
    Mask Protected() const { return protect_; }
    Mask Lost() const { return lost_; }
    State Status() const { return state_; }
    Cut Choice() const {
        MultiInput::require(state_==State::Selected,"no final choice");
        return chosen_;
    }
private:
    void move(int delta) {
        const bool first=(delta>0 ? step_==0 : step_==1);
        for (auto j:indices_) {
            if (dir_!=Direction::Dendrite) { paths_[j].relays+=delta; ++edits_; }
            if (dir_==Direction::Dendrite || (dir_==Direction::Joint && first)) {
                paths_[j].length-=delta;
                ++edits_;
            }
        }
        step_+=delta;
    }
    Paths paths_;
    std::vector<size_t> indices_;
    Direction dir_;
    Criterion rule_;
    double tol_,score_=0.;
    size_t edits_=0;
    int step_=0,best_=-1;
    Mask protect_=0,lost_=0;
    State state_=State::Measuring;
    Cut chosen_{};
};
} // namespace NMSDK
