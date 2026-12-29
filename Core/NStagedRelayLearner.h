#pragma once
#include "NFixedTopologyLearner.h"
#include <algorithm>
#include <limits>
#include <locale>
#include <sstream>

namespace NMSDK {
// At each presentation adjust either the common offset or the private
// relay counts. A branch contributes one bit to the common OR signal.
class NStagedRelayLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    enum class Policy { AtBoundary, CheckReserve };
    enum class State { Running, Aligned, MissingEvent, Limit, Budget };

    NStagedRelayLearner(std::vector<Path> paths,std::vector<int> reference,
                          Policy policy,int budget=40):
            paths_(std::move(paths)),reference_(std::move(reference)),policy_(policy),budget_(budget) {
        using MultiInput::require;
        require(policy_==Policy::AtBoundary || policy_==Policy::CheckReserve,"clock policy");
        require(!paths_.empty() && reference_.size()==paths_.size() && budget>0,"training schema");
        for (size_t j=0;j<paths_.size();++j) {
            const auto& p=paths_[j];
            require(p.relays>=1 && p.relays<=641 && reference_[j]>=0 &&
                    reference_[j]<=std::numeric_limits<int>::max()-budget,"reference arrival");
            require(!j || paths_[j-1].address<=p.address,"address order");
            if (!j || paths_[j-1].address!=p.address) addresses_.push_back(p.address);
        }
    }

    // Negative times denote absent or unmatched events. No partial commit,
    // including the last step if no further presentation is available.
    State Observe(const std::vector<int>& arrivals) {
        using MultiInput::require;
        require(state_==State::Running && arrivals.size()==paths_.size(),"presentation");
        ++steps_;
        bool aligned=true,advanceClock=false;
        for (size_t j=0;j<paths_.size();++j) {
            if (arrivals[j]<0) return state_=State::MissingEvent;
            const int goal=reference_[j]+shift_;
            if (arrivals[j]!=goal) aligned=false;
            const int spare=paths_[j].relays-1;
            const int residual=arrivals[j]-goal;
            if (policy_==Policy::AtBoundary ? residual>0 && spare==0 : residual>spare)
                advanceClock=true;
        }
        if (aligned) return state_=State::Aligned;
        if (steps_>=budget_) return state_=State::Budget;
        if (advanceClock) {
            ++shift_;
            return state_;
        }
        auto proposed=paths_;
        for (size_t j=0;j<paths_.size();++j) {
            const int goal=reference_[j]+shift_;
            auto& links=proposed[j].relays;
            if (arrivals[j]<goal) {
                if (links==641) return state_=State::Limit;
                ++links;
            } else if (arrivals[j]>goal && links>1) --links;
        }
        paths_.swap(proposed);
        return state_;
    }

    State Status() const { return state_; }
    int Presentations() const { return steps_; }
    int Offset() const { return shift_; }
    const std::vector<Path>& Paths() const { return paths_; }

    // U05W1 keeps the frozen dendrites and contacts of the initial V20.
    std::string Design() const {
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s<<"U05W1 W "<<addresses_.size();
        for (int id:addresses_) s<<' '<<id;
        s<<' '<<paths_.size();
        for (const auto& p:paths_)
            s<<' '<<p.address<<' '<<p.lag<<' '<<p.length<<' '<<p.contacts<<' '<<p.relays;
        return s.str();
    }
private:
    std::vector<Path> paths_;
    std::vector<int> reference_,addresses_;
    Policy policy_;
    int budget_,steps_=0,shift_=0;
    State state_=State::Running;
};
} // namespace NMSDK
