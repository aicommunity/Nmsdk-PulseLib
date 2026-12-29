#pragma once
#include "NFixedTopologyLearner.h"
#include <algorithm>
#include <limits>
#include <locale>
#include <sstream>

namespace NMSDK {
// One edit per branch between two complete, cold presentations.
// The teaching signal is the reference arrival at each contact. The only
// shared feedback during adaptation is a lower-bound flag and a clock shift.
class NIterativeRelayLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    enum class State { Running, Aligned, MissingEvent, Limit, Budget };

    NIterativeRelayLearner(std::vector<Path> paths,std::vector<int> reference,int budget=40):
            paths_(std::move(paths)),reference_(std::move(reference)),budget_(budget) {
        using MultiInput::require;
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
        bool aligned=true,blocked=false;
        for (size_t j=0;j<paths_.size();++j) {
            if (arrivals[j]<0) return state_=State::MissingEvent;
            const int goal=reference_[j]+shift_;
            if (arrivals[j]!=goal) aligned=false;
            if (arrivals[j]>goal && paths_[j].relays==1) blocked=true;
        }
        if (aligned) return state_=State::Aligned;
        if (steps_>=budget_) return state_=State::Budget;
        const int next=shift_+int(blocked);
        auto proposed=paths_;
        for (size_t j=0;j<paths_.size();++j) {
            const int goal=reference_[j]+next;
            auto& links=proposed[j].relays;
            if (arrivals[j]<goal) {
                if (links==641) return state_=State::Limit;
                ++links;
            } else if (arrivals[j]>goal && links>1) --links;
        }
        paths_.swap(proposed);
        shift_=next;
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
    int budget_,steps_=0,shift_=0;
    State state_=State::Running;
};
} // namespace NMSDK
