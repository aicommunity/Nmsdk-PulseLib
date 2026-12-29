#pragma once
#include "NFixedTopologyLearner.h"

namespace NMSDK {
// Feedback controller for a fixed set of addressed paths. A zero tolerance
// preserves a single receiving segment. Other paths search three depths.
class RDK_LIB_TYPE NResponseWidthLearner final : public NFixedTopologyLearner {
public:
    NResponseWidthLearner* New() override;
    static UComponent* NewStatic();
    UEPtr<NPulseNeuron> BeginWidth(const MultiInput::Pattern& sample,
                                  const std::vector<int>& toleranceTicks);
    void StartWidthProbe();
    void ObserveWidthProbe();
    bool AdjustWidth(const Drivers& sources);
    const std::vector<double>& Widths() const { return widths_; }
protected:
    bool ADefault() override;
private:
    struct Choice {
        int seed=0, depth=0;
        double unit=0., ampError=0., widthError=0., bestWidth=0.;
        Path heightChoice{}, chosen{};
        bool done=false;
    };
    std::vector<int> targets_;
    std::vector<double> widths_;
    std::vector<std::vector<double>> waves_;
    std::vector<Choice> choices_;
    bool alignedPhase_=false;
};
} // namespace NMSDK
