#pragma once
#include "NFixedTopologyLearner.h"
#include <algorithm>
#include <limits>
#include <locale>
#include <sstream>

namespace NMSDK {
// Concurrent clock and link edits from the current contact arrivals.
// EarlyGrowth exchanges one bit. MaxDeficit broadcasts the largest
// local shortfall. DeficitBand exchanges only its binary width. All three
// policies advance the clock by at most one tick per presentation.
class NOverlappingRelayLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    enum class Policy { EarlyGrowth, MaxDeficit, DeficitBand };
    enum class State { Running, Aligned, MissingEvent, Limit, Budget };

    NOverlappingRelayLearner(std::vector<Path> paths,std::vector<int> reference,
                          Policy policy,int budget=40):
            paths_(std::move(paths)),reference_(std::move(reference)),policy_(policy),budget_(budget) {
        using MultiInput::require;
        require(policy_==Policy::EarlyGrowth || policy_==Policy::MaxDeficit ||
                policy_==Policy::DeficitBand,"clock policy");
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
        bool aligned=true;
        signal_=0;
        for (size_t j=0;j<paths_.size();++j) {
            if (arrivals[j]<0) {
                signal_=-1;
                return state_=State::MissingEvent;
            }
            const int error=arrivals[j]-(reference_[j]+shift_);
            if (error!=0) aligned=false;
            const int spare=paths_[j].relays-1;
            if (error>spare) {
                if (policy_==Policy::EarlyGrowth) signal_=1;
                else {
                    const int excess=error-spare;
                    signal_=std::max(signal_,policy_==Policy::MaxDeficit ? excess : Width(excess));
                }
            }
        }
        if (aligned) return state_=State::Aligned;
        if (steps_>=budget_) return state_=State::Budget;
        auto proposed=paths_;
        for (size_t j=0;j<paths_.size();++j) {
            const int error=arrivals[j]-(reference_[j]+shift_);
            auto& links=proposed[j].relays;
            // The one-bit and band policies use only the next offset for growth.
            const int advance=policy_==Policy::MaxDeficit ? signal_ : int(signal_>0);
            if (error<advance) {
                if (links==641) return state_=State::Limit;
                ++links;
            } else if (error>0 && (signal_==0 ||
                       (policy_==Policy::MaxDeficit && error>signal_) ||
                       (policy_==Policy::DeficitBand && Width(error)>signal_))) {
                // The local error exceeds the greatest possible remaining
                // shift. At least one link can be removed without reversal.
                --links;
            }
        }
        paths_.swap(proposed);
        if (signal_>0) ++shift_;
        return state_;
    }

    // Last signal (presence, magnitude or binary width), -1 for a missing event.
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
    static int Width(int positive) {
        int bits=0;
        for (;positive>0;positive/=2) ++bits;
        return bits;
    }
    std::vector<Path> paths_;
    std::vector<int> reference_,addresses_;
    Policy policy_;
    int budget_,steps_=0,shift_=0,signal_=0;
    State state_=State::Running;
};
} // namespace NMSDK
