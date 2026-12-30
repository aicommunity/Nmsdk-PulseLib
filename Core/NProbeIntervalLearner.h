#pragma once
#include "NToleranceThresholdLearner.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace NMSDK {
// Compare candidate thresholds to one immutable reference. The caller supplies
// only the protected probes, in the same order at every structural step.
class NProbeIntervalLearner {
public:
    using Cut=NToleranceThresholdLearner::Decision;
    struct Peak { double before, inside; };
    struct Interval {
        double low, high;
        Cut decision;  // lower and upper stay on the original calibration scale
    };

    NProbeIntervalLearner(Cut reference, std::vector<double> excess,
                          double tolerance=1.e-10):
        reference_(reference),excess_(std::move(excess)),tol_(tolerance) {
        if (!finite(reference) || !reference.admitted ||
            !(reference.lower<reference.threshold && reference.threshold<reference.upper) ||
            !std::isfinite(tolerance) || tolerance<0.)
            throw std::invalid_argument("invalid interval reference");
        for (double v:excess_)
            if (!std::isfinite(v) || v<0.) throw std::invalid_argument("invalid probe excess");
        required_=Margin(reference)+tol_;
        if (!std::isfinite(required_)) throw std::invalid_argument("invalid reference margin");
    }

    static double Margin(const Cut& c) {
        return std::min(c.threshold-c.lower,c.upper-c.threshold);
    }

    // Negative trials constrain the feasible interval, never the score.
    Interval Evaluate(double lower,double upper,const std::vector<Peak>& probes,
                      const std::vector<double>& negative={}) const {
        if (!std::isfinite(lower) || !std::isfinite(upper) || probes.size()!=excess_.size())
            throw std::invalid_argument("invalid trial schema");
        double a=lower+required_,b=upper-required_;
        for (size_t j=0;j<probes.size();++j) {
            const auto& p=probes[j];
            if (!std::isfinite(p.before) || !std::isfinite(p.inside))
                throw std::invalid_argument("invalid probe potential");
            a=std::max(a,p.before);
            b=std::min({b,p.inside,p.inside-excess_[j]+tol_});
        }
        for (double value:negative) {
            if (!std::isfinite(value)) throw std::invalid_argument("invalid negative peak");
            a=std::max(a,value);
        }
        if (!std::isfinite(a) || !std::isfinite(b))
            throw std::invalid_argument("interval overflow");
        const double mid=std::isfinite(a+b)?(a+b)/2.:a/2.+b/2.;
        const bool ok=a<mid && mid<b;
        return {a,b,{lower,upper,ok?mid:1.,ok}};
    }

    // The unedited paths stay available with their original threshold even if
    // the constraints leave no usable interval for the new calibration.
    Cut Initial(const Interval& e) const {
        if (reference_.lower!=e.decision.lower || reference_.upper!=e.decision.upper)
            throw std::invalid_argument("wrong reference bounds");
        return e.decision.admitted && Margin(e.decision)>required_ ? e.decision : reference_;
    }

private:
    Cut reference_;
    std::vector<double> excess_;
    double tol_,required_;
    static bool finite(const Cut& c) {
        return std::isfinite(c.lower) && std::isfinite(c.upper) && std::isfinite(c.threshold);
    }
};
} // namespace NMSDK
