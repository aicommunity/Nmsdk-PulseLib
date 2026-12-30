#pragma once
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>
#include <vector>

namespace NMSDK {
// One output line of a class. A caller supplies the observed discharges of
// the proposed graph after each teaching trigger. No spike is injected at
// the desired output time. Only committed lengths are used for inference.
class NClassResponseLearner {
public:
    using Train=std::vector<int>;
    static constexpr int limit=641, step=32, attempts=24;
    explicit NClassResponseLearner(Train goal, int tolerance=2):
        goal_(std::move(goal)), tolerance_(tolerance) {
        if (tolerance<0 || tolerance>=1600) throw std::invalid_argument("tolerance");
        validate(goal_,true);
        if (!goal_.empty()) proposal_.push_back(1);
    }
    const Train& Proposal() const { return proposal_; }
    const Train& Committed() const { return accepted_; }
    bool Done() const { return goal_.size()==accepted_.size(); }
    bool Rejected() const { return refused_; }
    int Presentations() const { return count_; }

    void Observe(const Train& actual) {
        if (Done() || refused_) throw std::logic_error("finished");
        validate(actual,false);
        ++count_;
        ++trial_;
        const auto j=accepted_.size();
        const auto correct=[&](std::size_t i) {
            return std::abs(goal_[i]-actual[i])<=tolerance_;
        };
        bool intact=actual.size()>=j;
        for (std::size_t i=0;intact && i<j;++i) intact=correct(i);
        if (intact && actual.size()==j+1 && correct(j)) {
            accepted_=proposal_;
            trial_=0;
            if (!Done()) proposal_.push_back(1);
            return;
        }
        // Unresolved event or interference with the prefix: move the new
        // contact later. Otherwise correct only its measured timing error.
        int delta=step;
        if (intact && actual.size()==j+1)
            delta=std::clamp(goal_[j]-actual[j],-step,step);
        int next=std::clamp(proposal_.back()+delta,1,limit);
        if (next==proposal_.back() || trial_>=attempts) {
            refused_=true;
            proposal_=accepted_;
        } else {
            proposal_.back()=next;
        }
    }
private:
    static void validate(const Train& x,bool strict) {
        int prior=-1;
        for (int tick:x) {
            if (tick<0 || tick>=1600 || tick<prior || (strict && tick==prior))
                throw std::invalid_argument("unordered or invalid tick");
            prior=tick;
        }
    }
    Train goal_,proposal_,accepted_;
    int tolerance_,trial_=0,count_=0;
    bool refused_=false;
};
} // namespace NMSDK
