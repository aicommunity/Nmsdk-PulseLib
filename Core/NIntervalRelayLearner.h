#pragma once
#include "NFixedTopologyLearner.h"
#include <algorithm>
#include <limits>
#include <locale>
#include <sstream>

namespace NMSDK {
// Stable additive delays. The caller supplies bounds on the initial
// minimum feasible clock offset, not on the current arrival errors.
// One shared OR per valid presentation. No access to the exact offset.
class NIntervalRelayLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    enum class State { Running, Aligned, MissingEvent, Limit, Budget, Range };

    NIntervalRelayLearner(std::vector<Path> paths,std::vector<int> reference,
                          int lower,int upper,int budget=40):
            paths_(std::move(paths)),reference_(std::move(reference)),lower_(lower),upper_(upper),budget_(budget) {
        using MultiInput::require;
        require((lower==0 && upper==0) ||
                (lower>0 && lower<=upper && upper<4LL*lower),"initial offset bounds");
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
        const bool advance=lower_>0;
        signal_=0;
        for (size_t j=0;j<paths_.size();++j) {
            if (arrivals[j]<0) {
                signal_=-1;
                return state_=State::MissingEvent;
            }
            const int error=arrivals[j]-(reference_[j]+shift_);
            const long long spare=paths_[j].relays-1;
            signal_|=advance ? int(error-spare>=2LL*lower_) : int(error!=0);
        }
        if (!advance && !signal_) return state_=State::Aligned;
        if (steps_>=budget_) return state_=State::Budget;
        if (advance && signal_ && 2LL*lower_>upper_) return state_=State::Range;
        const int lo=advance && signal_ ? 2*lower_ : lower_;
        const int hi=advance && !signal_ ? int(std::min<long long>(upper_,2LL*lower_-1)) : upper_;
        auto proposed=paths_;
        for (size_t j=0;j<paths_.size();++j) {
            const int error=arrivals[j]-(reference_[j]+shift_);
            auto& links=proposed[j].relays;
            if (error<int(advance)) {
                if (links==641) return state_=State::Limit;
                ++links;
            } else if (error>hi) {
                if (links==1) return state_=State::Range;
                --links;
            }
        }
        paths_.swap(proposed);
        if (advance) {
            ++shift_;
            lower_=lo-1;
            upper_=hi-1;
        }
        return state_;
    }

    int Lower() const { return lower_; }
    int Upper() const { return upper_; }
    int Signal() const { return signal_; }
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
    int lower_,upper_;
    int budget_,steps_=0,shift_=0,signal_=0;
    State state_=State::Running;
};
} // namespace NMSDK
