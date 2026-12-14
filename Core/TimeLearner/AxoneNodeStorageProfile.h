#pragma once
#include "../../../../Rdk/Core/Engine/UClassImageRegistry.h"
#include <string>
#include <vector>

namespace NMSDK::TimeLearner {
struct AxoneNodeStorageProfileSpec {
    std::string name;
    unsigned frequencyHz=20000;
    std::string membraneBaseClass="NPMembraneBio",ltZoneBaseClass="NPLTZone";
    double capacity=25e-12,ltTimeConstant=.00144,threshold=.02,thresholdOff=0.,pulseAmplitude=1.;
    bool integrate=true,stabilizeSpike=true;
};
struct RegisteredAxoneNodeStorageProfile {
    std::string membraneClass,ltZoneClass,excChannelClass,inhChannelClass;
    std::string membraneBaseClass,excChannelBaseClass,inhChannelBaseClass,ltZoneBaseClass;
    std::vector<std::string> classNames;
};
// Derives complete private native templates. Only the declared channel
// capacity and LT parameters are changed; synapse/membrane recipe defaults
// are never substituted. Supplying these images to both chain classes makes
// newly created nodes inherit the same recipe. No live graph is edited.
// Registration precedes graph construction, is not a graph-growth transaction,
// and may leave unused immutable images if a later registration fails.
RDK_LIB_TYPE RegisteredAxoneNodeStorageProfile RegisterAxoneNodeStorageProfile(
    RDK::UEPtr<RDK::UStorage>,RDK::UEPtr<RDK::UEnvironment>,const AxoneNodeStorageProfileSpec&);
}
