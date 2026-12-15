#pragma once
#include "NativeModelBuilder.h"
#include "AxoneNativeProbe.h"
#include "../NNeuronAxoneTimeLearner.h"

namespace NMSDK::TimeLearner {
// Explicit cold construction recipe. Receiver images retain their own physical
// parameters. The declared capacity is applied to every axonal node, including
// the shared stem, and read back after native initialization.
struct AxoneNativeModelSpec {
    NativeModelSpec receiver;
    std::string nodeLtZoneClass;
    double nodeChannelCapacity=25e-12;
    int stemNodes=1,privateNodes=3;
    double internodeDelay=.002,maximumInternodeDelay=.6;
    double sourceAmplitude=1.,sourcePulseWidth=.001,sourceRepeatDelay=2.;
    unsigned maximumPresentations=128;
    // Seconds. Zero preserves the original inertial links.
    double localRecoveryTau=0.;
};
// Cold sections only. Configure after building the nodes, before setting
// channel capacities. A failed operation invalidates the cold network.
RDK_LIB_TYPE void ConfigureAxoneSectionRecovery(NAxoneCommon& section,int nodes,double tau);
RDK_LIB_TYPE void CheckAxoneSectionRecovery(NAxoneCommon& section,int nodes,double tau);
struct AxoneNativeModelBuildResult {
    NativeModelBuildStatus status=NativeModelBuildStatus::Rejected;
    bool modelMayHaveChanged=false;
    std::string reason;
    AxoneNativeProbeBindings bindings;
    RDK::UEPtr<NNeuronAxoneTimeLearner> trainer;
    QJsonObject identity;
};
// Requires an empty top-level network at the declared clock. Constructs one
// ordinary packet source, one shared stem, M private CAD leaves and one short
// receiver; every terminal is connected to its entire receiving bank.
// Performs Init/Reset at this explicit cold boundary, never Calculate/Default.
// Validation is read-only. A later failure may leave a partial graph: the
// caller must discard that cold network and must not run it or retry in place.
RDK_LIB_TYPE AxoneNativeModelBuildResult ConstructAxoneLearnerModel(
    RDK::UNet& owner,const AxoneNativeModelSpec& specification);
}
