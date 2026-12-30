#pragma once
#include "NIntervalRelayLearner.h"
#include "NOverlappingRelayLearner.h"
#include <optional>

namespace NMSDK {
// Separate control experiment. One extra stability flag per valid
// observation after the first. Recovery pays for resetting both geometry
// and clock, then uses Q. No guarantee about future observations.
class NGuardedIntervalRelayLearner {
public:
    using Window=NIntervalRelayLearner;
    using Band=NOverlappingRelayLearner;
    using State=Window::State;
    using Path=Window::Path;
    enum class Phase { LowerProbe, UpperProbe, Interval, BandCode, Rollback };

    NGuardedIntervalRelayLearner(std::vector<Path> paths,std::vector<int> reference,
                                 int lower,int upper,int budget=40):
            initial_(std::move(paths)),paths_(initial_),reference_(std::move(reference)),
            lower_(lower),upper_(upper),budget_(budget) {
        // Validate the same observation contract as the unguarded policy.
        window_.emplace(initial_,reference_,lower_,upper_,budget_);
    }

    State Observe(const std::vector<int>& arrivals) {
        MultiInput::require(state_==State::Running && arrivals.size()==paths_.size(),"presentation");
        ++steps_;
        signal_=changed_=-1;
        last_=phase_;
        // Compare locally, subtracting only the change in passive delay.
        // On each path the reference cancels between two presentations.
        std::vector<long long> current;
        for (size_t j=0;j<paths_.size();++j) {
            if (arrivals[j]<0) return state_=State::MissingEvent;
            current.push_back(static_cast<long long>(arrivals[j])-paths_[j].relays);
        }
        if (!previous_.empty()) changed_=int(current!=previous_);
        previous_.swap(current);
        if (phase_==Phase::Rollback) {
            if (steps_>=budget_) return state_=State::Budget;
            for (size_t j=0;j<paths_.size();++j) {
                auto& b=paths_[j].relays;
                const int start=initial_[j].relays;
                b+=int(b<start)-int(b>start);
            }
            if (shift_) --shift_;
            if (restored()) phase_=Phase::LowerProbe;
        } else if (changed_==1) {
            recover_=true;
            phase_=restored()?Phase::LowerProbe:Phase::Rollback;
        } else if (phase_==Phase::LowerProbe || phase_==Phase::UpperProbe) {
            signal_=0;
            for (size_t j=0;j<paths_.size();++j) {
                const long long spare=paths_[j].relays-1;
                const auto local=std::max(0LL,arrivals[j]-reference_[j]-spare);
                signal_|=int(phase_==Phase::LowerProbe?local>=lower_:local>upper_);
            }
            if (phase_==Phase::LowerProbe) {
                below_=!signal_;
                phase_=Phase::UpperProbe;
            } else if (steps_<budget_) {
                if (recover_ || below_ || signal_) {
                    phase_=Phase::BandCode;
                    band_.emplace(initial_,reference_,Band::Policy::DeficitBand,budget_-steps_);
                } else {
                    phase_=Phase::Interval;
                    window_.emplace(initial_,reference_,lower_,upper_,budget_-steps_);
                }
            }
        } else if (phase_==Phase::Interval) {
            state_=window_->Observe(arrivals);
            sync(*window_);
        } else {
            const auto code=band_->Observe(arrivals);
            sync(*band_);
            switch (code) {
            case Band::State::Running: break;
            case Band::State::Aligned: state_=State::Aligned; break;
            case Band::State::MissingEvent: state_=State::MissingEvent; break;
            case Band::State::Limit: state_=State::Limit; break;
            case Band::State::Budget: state_=State::Budget; break;
            }
        }
        if (steps_>=budget_ && state_==State::Running) state_=State::Budget;
        return state_;
    }

    State Status() const { return state_; }
    Phase LastPhase() const { return last_; }
    int Changed() const { return changed_; }
    int Signal() const { return signal_; }
    int Offset() const { return shift_; }
    int Presentations() const { return steps_; }
    const std::vector<Path>& Paths() const { return paths_; }

private:
    bool restored() const { return shift_==0 && paths_==initial_; }
    template<class Learner> void sync(const Learner& learner) {
        paths_=learner.Paths();
        shift_=learner.Offset();
        signal_=learner.Signal();
    }
    std::vector<Path> initial_,paths_;
    std::vector<int> reference_;
    std::vector<long long> previous_;
    std::optional<Window> window_;
    std::optional<Band> band_;
    int lower_,upper_,budget_,steps_=0,shift_=0,signal_=-1,changed_=-1;
    bool recover_=false,below_=false;
    State state_=State::Running;
    Phase phase_=Phase::LowerProbe,last_=Phase::LowerProbe;
};
} // namespace NMSDK
