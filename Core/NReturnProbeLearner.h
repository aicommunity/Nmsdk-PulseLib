#pragma once
#include "NPathAcceptanceLearner.h"
#include <optional>

namespace NMSDK {
// Gate a two-step joint path search using a fixed calibration from another
// operating regime. All observations are from rest, before output feedback.
class NReturnProbeLearner {
public:
    using Search=NPathAcceptanceLearner;
    using Cut=Search::Cut;
    using Paths=Search::Paths;
    using State=Search::State;
    struct Peak { double before, inside; };
    enum class Rule { Timely, Reserve };

    NReturnProbeLearner(Paths initial,std::vector<size_t> branches,Cut previous,
                        Rule rule,double tolerance=1.e-10):
        paths_(std::move(initial)),previous_(previous),
        rule_(rule),tol_(tolerance) {
        MultiInput::require((rule==Rule::Timely || rule==Rule::Reserve) &&
            previous.admitted && valid(previous) && std::isfinite(tolerance) && tolerance>=0. &&
            std::isfinite(previous.upper-previous.lower),"return calibration");
        // Validate move bounds even if we will skip the search.
        search_.emplace(paths_,std::move(branches),Search::Direction::Joint,Search::Criterion::Margin,tol_);
    }

    // First call supplies the already selected operating cut on the unedited
    // paths. Subsequent cuts are interval candidates, possibly inadmissible.
    void Observe(Cut work,const std::vector<Peak>& probes) {
        MultiInput::require(Status()==State::Measuring && !probes.empty() &&
            (!count_ || probes.size()==count_) && valid(work),"return observation");
        bool risk=false;
        for (auto p:probes) {
            MultiInput::require(std::isfinite(p.before) && std::isfinite(p.inside),"return peak");
            if (p.before>=previous_.threshold || p.inside<previous_.threshold ||
                (rule_==Rule::Reserve && p.inside-previous_.threshold+tol_ <
                    (previous_.upper-previous_.lower)/32.)) risk=true;
        }
        if (!count_) {
            count_=probes.size();
            if (work.admitted && !risk) {
                retained_=work;
                search_.reset();
                return;
            }
            triggered_=work.admitted;
        } else if (risk) work.admitted=false;
        search_->Observe(work);
    }

    bool Triggered() const { return triggered_; }
    bool Unresolved() const { return Triggered() && Status()==State::Selected && Best()==0; }
    State Status() const { return search_?search_->Status():State::Selected; }
    const Paths& Current() const { return search_?search_->Current():paths_; }
    size_t Edits() const { return search_?search_->Edits():0; }
    int Step() const { return search_?search_->Step():0; }
    int Best() const { return search_?search_->Best():0; }
    Cut Choice() const { return search_?search_->Choice():retained_; }
    void UndoStep() {
        MultiInput::require(Status()==State::Returning,"no pending return step");
        search_->UndoStep();
    }

private:
    static bool valid(const Cut& c) {
        return std::isfinite(c.threshold) && std::isfinite(c.lower) && std::isfinite(c.upper) &&
            (!c.admitted || (c.lower<c.threshold && c.threshold<c.upper));
    }
    Paths paths_;
    Cut previous_,retained_{};
    Rule rule_;
    double tol_;
    std::optional<Search> search_;
    size_t count_=0;
    bool triggered_=false;
};
} // namespace NMSDK
