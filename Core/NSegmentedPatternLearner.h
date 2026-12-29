#pragma once
#include "MultiInputPattern.h"
#include "NPulseGenerator.h"
#include "NPulseNeuron.h"
#include <map>

namespace NMSDK {
using namespace RDK;

// U04 reference before iterative growth. Each instance owns one native
// neuron. The input of a path is a physical source, never an event index.
class RDK_LIB_TYPE NSegmentedPatternLearner : public UNet {
public:
    using Drivers = std::map<int,UEPtr<NPulseGeneratorTransit>>;
    struct Path { int address; MultiInput::Tick lag; int length; };
    NSegmentedPatternLearner();
    NSegmentedPatternLearner* New() override;
    static UComponent* NewStatic();

    // A portable cold start: rebuild in a fresh instance, then connect
    // external sources by address. No membrane state is copied.
    UProperty<std::string,NSegmentedPatternLearner,ptPubState> Design;
    static std::vector<Path> CalculatePaths(const MultiInput::Pattern& example);
    UEPtr<NPulseNeuron> Form(const MultiInput::Pattern& example);
    UEPtr<NPulseNeuron> RestoreDesign(const std::string& record);
    void ConnectInputs(const Drivers& sources);
    const std::vector<Path>& Paths() const { return paths_; }

protected:
    bool ADefault() override;

private:
    std::vector<Path> paths_;
    std::vector<int> addresses_;
    UEPtr<NPulseNeuron> assemble(const MultiInput::Pattern& example);
};
} // namespace NMSDK
