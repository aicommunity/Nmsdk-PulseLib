#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace NMSDK {

// Calibration from one demonstration of arbitrary size. Feed the original
// lower bound (off-window and background controls) and in-window maximum.
// Only the training series is accepted; the classifier stays frozen at test.
class NOmissionThresholdLearner {
public:
    struct Decision {
        double lower, upper, threshold;
        bool admitted;
    };

    NOmissionThresholdLearner(std::size_t events, double lower, double upper)
        : lower_(lower), upper_(upper), observed_(events, false), remaining_(events) {
        if (!events || !std::isfinite(lower) || !std::isfinite(upper))
            throw std::invalid_argument("invalid calibration bounds or event count");
    }

    void ObserveOmission(std::size_t event, double fullPeak) {
        if (event >= observed_.size() || observed_[event] || !std::isfinite(fullPeak))
            throw std::invalid_argument("invalid or duplicate omission");
        lower_ = std::max(lower_, fullPeak);
        observed_[event] = true;
        --remaining_;
    }

    Decision Finish() const {
        if (remaining_) throw std::logic_error("incomplete omission series");
        return Midpoint(lower_, upper_);
    }

    static Decision Midpoint(double lower, double upper) {
        if (!std::isfinite(lower) || !std::isfinite(upper))
            throw std::invalid_argument("nonfinite calibration bound");
        const double value = 0.5 * lower + 0.5 * upper;
        return {lower, upper, value, lower < value && value < upper};
    }

private:
    double lower_, upper_;
    std::vector<bool> observed_;
    std::size_t remaining_;
};

} // namespace NMSDK
