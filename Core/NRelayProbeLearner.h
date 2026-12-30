#pragma once
#include "NRelayDeadlineLearner.h"

namespace NMSDK {
// A query is a separate first-spike observation at the original threshold.
// The caller chooses its stimulus by ProbeIndex(), in a fixed order. Only
// the two unmodified stability observations are held while queries are open.
class NRelayProbeLearner {
public:
    using Learner=NRelayDeadlineLearner;
    using Path=Learner::Path;
    using Rule=Learner::Rule;
    using State=Learner::State;

    NRelayProbeLearner(std::vector<int> reference,std::vector<Path> paths,int offset,
                       Rule rule,int deadline,int guard=0,int probeCount=5,int cap=20,
                       int budget=40,int ticks=1600,int left=520,int right=1020):
        reference_(std::move(reference)),rule_(rule),deadline_(deadline),guard_(guard),
        count_(probeCount),upper_(cap),budget_(budget),ticks_(ticks),left_(left),right_(right),
        learner_(reference_,std::move(paths),offset,rule,cap,budget,ticks) {
        MultiInput::require(probeCount>0 && guard>=0 && left>=0 && left<=deadline &&
                            deadline<=right && right<ticks,"probe schema");
    }

    State Observe(const std::vector<int>& arrivals) {
        MultiInput::require(!pending_,"unanswered relay probe");
        const auto state=learner_.Observe(arrivals);
        if (state==State::Running && learner_.Presentations()==2) {
            // Both observations are identical: no edits were made, and
            // NRelayDeadlineLearner rejects changes of the incoming times.
            stable_=arrivals;
            earliest_=preview(0);
            pending_=earliest_!=preview(upper_);
        }
        return state;
    }

    // Zero-based ordinal, or -1 if a growth observation (or stop) is due.
    int ProbeIndex() const { return pending_ ? probes_ : -1; }
    void ObserveProbe(int first) {
        MultiInput::require(pending_,"unexpected relay probe");
        upper_=Learner::Estimate(deadline_,{first},guard_,upper_,left_,right_);
        ++probes_;
        // All remaining responses can only decrease this upper bound. The
        // feasible integer intervals are nested and the lexicographic cost
        // (including the earliest tie break) does not depend on the bound.
        // Hence equal endpoint choices certify every intervening choice.
        pending_=probes_<count_ && earliest_!=preview(upper_);
        if (!pending_) {
            // Reuse the two recorded observations, without a new stimulus.
            Learner selected(reference_,learner_.Paths(),learner_.Offset(),rule_,
                             upper_,budget_,ticks_);
            selected.Observe(stable_);
            selected.Observe(stable_);
            learner_=std::move(selected);
        }
    }

    int Probes() const { return probes_; }
    int SlackUpper() const { return upper_; } // not necessarily the full estimate
    const Learner& Growth() const { return learner_; }

private:
    int preview(int slack) const {
        // Pure conditional vote: assume the same arrivals on the next step.
        // A three-step budget suppresses edits even in this temporary copy.
        // The real learner checks stability again before its first edit.
        Learner vote(reference_,learner_.Paths(),learner_.Offset(),rule_,slack,3,ticks_);
        for (int step=0;step<3;++step) vote.Observe(stable_);
        return vote.Target();
    }

    std::vector<int> reference_,stable_;
    Rule rule_;
    int deadline_,guard_,count_,upper_,budget_,ticks_,left_,right_;
    Learner learner_;
    int earliest_=-1,probes_=0;
    bool pending_=false;
};
} // namespace NMSDK
