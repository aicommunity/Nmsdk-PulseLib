#pragma once
#include "NOmissionThresholdLearner.h"

namespace NMSDK {

// Fixed-geometry calibration. The caller supplies one in-window peak and
// one off-window maximum per distinct positive training perturbation.
// Perturbation indices are zero-based, in the caller's predetermined order.
class NToleranceThresholdLearner {
public:
    using Decision = NOmissionThresholdLearner::Decision;
    struct Result {
        Decision original;
        Decision capped;
        Decision midpoint;
    };

    NToleranceThresholdLearner(std::size_t count, double omissionLower, double originalPeak)
        : original_(NOmissionThresholdLearner::Midpoint(omissionLower, originalPeak)),
          lower_(omissionLower), upper_(originalPeak), seen_(count, false), remaining_(count) {
        if (!count) throw std::invalid_argument("empty tolerance series");
    }

    void ObservePositive(std::size_t index, double insidePeak, double outsidePeak) {
        if (index >= seen_.size() || seen_[index] ||
            !std::isfinite(insidePeak) || !std::isfinite(outsidePeak))
            throw std::invalid_argument("invalid or duplicate perturbation");
        lower_ = std::max(lower_, outsidePeak);
        upper_ = std::min(upper_, insidePeak);
        seen_[index] = true;
        --remaining_;
    }

    Result Finish() const {
        if (remaining_) throw std::logic_error("incomplete tolerance series");
        const auto mid = NOmissionThresholdLearner::Midpoint(lower_, upper_);
        // The small reserve below the weakest accepted response is fixed
        // before evaluation. Scale separately if the span would overflow.
        const double span = upper_ - lower_;
        const double reserve = std::isfinite(span) ? span / 32. : upper_ / 32. - lower_ / 32.;
        const double value = std::min(original_.threshold, upper_ - reserve);
        const bool ok = original_.admitted && lower_ < value && value < upper_;
        return {original_, {lower_, upper_, value, ok}, mid};
    }

private:
    Decision original_;
    double lower_, upper_;
    std::vector<bool> seen_;
    std::size_t remaining_;
};

} // namespace NMSDK
