#pragma once
#include "NFixedTopologyLearner.h"
#include <algorithm>
#include <limits>
#include <locale>
#include <sstream>

namespace NMSDK {
// Fixed attachment, unit link and clock changes. The learner sees contact
// times only. The caller does not supply the new gain, delays or target.
class NRelayRecoveryLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    enum class Rule { Reset, Forward, Signed };
    enum class Phase { Probe, Rollback, Learn };
    enum class State { Running, Aligned, MissingEvent, Limit, Budget };

    NRelayRecoveryLearner(std::vector<Path> base,std::vector<int> reference,
                          std::vector<Path> current,int offset,Rule rule,int budget=40):
            base_(std::move(base)),paths_(std::move(current)),ref_(std::move(reference)),
            shift_(offset),rule_(rule),budget_(budget) {
        using MultiInput::require;
        require(rule==Rule::Reset || rule==Rule::Forward || rule==Rule::Signed,"recovery rule");
        require(!paths_.empty() && base_.size()==paths_.size() && ref_.size()==paths_.size() &&
                offset>=0 && budget>0 && offset<=std::numeric_limits<int>::max()-budget,"schema");
        for (size_t j=0;j<paths_.size();++j) {
            const auto& p=paths_[j];
            auto original=base_[j];
            require(original.relays>=1 && original.relays<=641 && p.relays>=1 && p.relays<=641,
                    "path limits");
            original.relays=p.relays;
            require(original==p && (!j || paths_[j-1].address<=p.address),"fixed attachment");
            if (!j || paths_[j-1].address!=p.address) addresses_.push_back(p.address);
            require(ref_[j]>=0 && ref_[j]<=std::numeric_limits<int>::max()-budget-offset,"reference");
        }
    }

    State Observe(const std::vector<int>& arrivals) {
        MultiInput::require(state_==State::Running && arrivals.size()==paths_.size(),"presentation");
        ++steps_;
        phase_=Phase::Probe;
        changed_=ack_=-1;
        signal_=0;
        std::vector<int> incoming;
        for (size_t j=0;j<paths_.size();++j) {
            if (arrivals[j]<0) return state_=State::MissingEvent;
            incoming.push_back(arrivals[j]-paths_[j].relays);
        }
        // Each branch compares consecutive measurements with its own
        // passive delay removed. A change starts the two probes again.
        if (!previous_.empty()) changed_=int(incoming!=previous_);
        previous_.swap(incoming);
        if (changed_!=0 || !ready_) {
            ready_=changed_==0;
            rollback_=ready_ && rule_==Rule::Reset && (shift_!=0 || paths_!=base_);
            if (steps_==budget_) state_=State::Budget;
            return state_;
        }
        if (rollback_) {
            phase_=Phase::Rollback;
            if (steps_==budget_) return state_=State::Budget;
            for (size_t j=0;j<paths_.size();++j) {
                auto& b=paths_[j].relays;
                b+=sign(base_[j].relays-b);
            }
            if (shift_>0) --shift_;
            rollback_=shift_!=0 || paths_!=base_;
            return state_;
        }
        phase_=Phase::Learn;
        // Largest signed shortfall. No inspection of the original path
        // lengths in this phase. Clamp only the forward-only comparator.
        long long command=rule_==Rule::Forward?0:-shift_;
        for (size_t j=0;j<paths_.size();++j) {
            const int error=arrivals[j]-(ref_[j]+shift_);
            command=std::max(command,1LL+error-paths_[j].relays);
        }
        signal_=int(command);
        if (!signal_) {
            ack_=1;
            for (size_t j=0;j<paths_.size();++j)
                if (arrivals[j]!=ref_[j]+shift_) ack_=0;
            if (ack_) return state_=State::Aligned;
        }
        if (steps_==budget_) return state_=State::Budget;
        auto next=paths_;
        for (size_t j=0;j<paths_.size();++j) {
            const int error=arrivals[j]-(ref_[j]+shift_);
            int& b=next[j].relays;
            b+=sign(command-error);
            if (b<1 || b>641) return state_=State::Limit;
        }
        paths_.swap(next);
        shift_+=sign(command);
        return state_;
    }

    Phase LastPhase() const { return phase_; }
    int Changed() const { return changed_; }
    int Ack() const { return ack_; }
    int Signal() const { return signal_; } // defined only in Phase::Learn
    State Status() const { return state_; }
    int Presentations() const { return steps_; }
    int Offset() const { return shift_; }
    const std::vector<Path>& Paths() const { return paths_; }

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
    static int sign(long long x) { return int(x>0)-int(x<0); }
    std::vector<Path> base_,paths_;
    std::vector<int> ref_,previous_,addresses_;
    int shift_;
    Rule rule_;
    int budget_,steps_=0,changed_=-1,ack_=-1,signal_=0;
    bool ready_=false,rollback_=false;
    State state_=State::Running;
    Phase phase_=Phase::Probe;
};
} // namespace NMSDK
