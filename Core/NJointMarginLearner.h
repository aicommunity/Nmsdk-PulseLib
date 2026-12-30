#pragma once
#include "NFixedTopologyLearner.h"
#include "NToleranceThresholdLearner.h"

namespace NMSDK {
// Local search on a fixed set of paths. The caller measures a threshold
// interval at each step. Branches keep their addresses, lags and contacts.
class NJointMarginLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    using Decision=NToleranceThresholdLearner::Decision;
    enum class State { Measuring, Returning, Selected, Refused };

    NJointMarginLearner(const std::vector<Path>& paths, const std::vector<size_t>& indices,
                        int limit=5, double tolerance=1.e-10):
        paths_(paths), indices_(indices), limit_(limit), tolerance_(tolerance) {
        using MultiInput::require;
        require(!paths.empty() && !indices.empty() && limit>0 && limit<641 &&
                std::isfinite(tolerance) && tolerance>=0.,"margin search parameters");
        std::vector<bool> used(paths.size());
        for (auto j:indices_) {
            require(j<paths.size() && !used[j] && paths[j].length>1 &&
                    paths[j].relays>=1 && paths[j].relays<=641-limit,"invalid margin branch");
            used[j]=true;
        }
    }

    // One measurement for the current paths. A rejected candidate can be
    // followed by a feasible one. Keep the earlier setting on a tie.
    void Observe(const Decision& reading) {
        using MultiInput::require;
        require(state_==State::Measuring,"unexpected margin reading");
        require(std::isfinite(reading.lower) && std::isfinite(reading.upper) &&
                std::isfinite(reading.threshold),"nonfinite margin reading");
        if (reading.admitted) {
            require(reading.lower<reading.threshold && reading.threshold<reading.upper,
                    "threshold outside interval");
            const double reserve=std::min(reading.threshold-reading.lower,
                                          reading.upper-reading.threshold);
            if (best_<0 || reserve>margin_+tolerance_) {
                best_=step_;
                margin_=reserve;
                choice_=reading;
            }
        }
        if (step_<limit_) {
            for (auto j:indices_) {
                if (!step_) { --paths_[j].length; ++edits_; }
                ++paths_[j].relays;
                ++edits_;
            }
            ++step_;
        } else {
            state_=best_==step_ ? State::Selected : State::Returning;
        }
    }

    // Revert physically one unit at a time, including on refusal.
    void UndoStep() {
        MultiInput::require(state_==State::Returning,"no pending margin edits");
        for (auto j:indices_) {
            --paths_[j].relays;
            ++edits_;
            if (step_==1) { ++paths_[j].length; ++edits_; }
        }
        --step_;
        if (step_==std::max(0,best_)) state_=best_<0 ? State::Refused : State::Selected;
    }

    State Status() const { return state_; }
    int Step() const { return step_; }
    int Best() const { return best_; }
    size_t Edits() const { return edits_; }
    const std::vector<Path>& Paths() const { return paths_; }
    Decision Choice() const {
        MultiInput::require(state_==State::Selected,"no accepted margin decision");
        return choice_;
    }
private:
    std::vector<Path> paths_;
    std::vector<size_t> indices_;
    int limit_,step_=0,best_=-1;
    double tolerance_,margin_=0.;
    size_t edits_=0;
    Decision choice_{};
    State state_=State::Measuring;
};
} // namespace NMSDK
