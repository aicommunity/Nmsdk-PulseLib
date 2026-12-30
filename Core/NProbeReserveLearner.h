#pragma once
#include "NPathAcceptanceLearner.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace NMSDK {
// Keep the reference probes fixed during both exploratory path changes.
// Values are window peaks minus the current calibrated threshold.
class NProbeReserveLearner {
public:
    using Search=NPathAcceptanceLearner;
    using Paths=Search::Paths;
    using Cut=Search::Cut;
    using Mask=Search::Mask;
    using State=Search::State;
    enum class Rule { Minimum, PerProbe };

    NProbeReserveLearner(Paths start,std::vector<size_t> branches,Search::Direction direction,
                         Rule rule,double tolerance=1.e-10):
        search_(std::move(start),std::move(branches),direction,Search::Criterion::Preserve,tolerance),
        rule_(rule),tol_(tolerance) {
        MultiInput::require(rule==Rule::Minimum || rule==Rule::PerProbe,"reserve criterion");
    }

    void Observe(const Cut& c,Mask timely,Mask distinct,const std::vector<double>& excess) {
        using MultiInput::require;
        require(Status()==State::Measuring,"reserve observation out of sequence");
        const auto count=excess.size();
        constexpr auto bits=std::numeric_limits<Mask>::digits;
        require(count<=bits && (count==bits || ((timely|distinct)>>count)==0),"probe mask");
        require(!c.admitted || (c.lower<c.threshold && c.threshold<c.upper),"reserve threshold");
        for (size_t j=0;j<count;++j) {
            require(std::isfinite(excess[j]),"nonfinite probe value");
            require(!(timely & (Mask(1)<<j)) || excess[j]>=0.,"response below threshold");
        }
        if (Step()==0) {
            search_.Observe(c,timely,distinct);
            distinct_=distinct;
            reference_=excess;
            return;
        }
        require(distinct==distinct_ && count==reference_.size(),"changed probe schema");
        const auto mask=Protected();
        bool pass=true;
        if (mask) {
            double prior=std::numeric_limits<double>::infinity(),current=prior;
            for (size_t j=0;j<count;++j) if (mask & (Mask(1)<<j)) {
                prior=std::min(prior,reference_[j]);
                current=std::min(current,excess[j]);
                if (rule_==Rule::PerProbe && excess[j]<reference_[j]-tol_) pass=false;
            }
            if (rule_==Rule::Minimum) pass=current>=prior-tol_;
        }
        // Eligibility is local to this rule. Leave the measured decision intact.
        Cut eligible=c;
        eligible.admitted=c.admitted && pass;
        search_.Observe(eligible,timely);
        reserveMet_=pass;
    }
    void UndoStep() { search_.UndoStep(); }
    const Paths& Current() const { return search_.Current(); }
    int Step() const { return search_.Step(); }
    int Best() const { return search_.Best(); }
    size_t Edits() const { return search_.Edits(); }
    Mask Protected() const { return search_.Protected(); }
    Mask Lost() const { return search_.Lost(); }
    bool ReserveMet() const { return reserveMet_; }
    State Status() const { return search_.Status(); }
    Cut Choice() const { return search_.Choice(); }

private:
    Search search_;
    Rule rule_;
    double tol_;
    std::vector<double> reference_;
    Mask distinct_=0;
    bool reserveMet_=true;
};
} // namespace NMSDK
