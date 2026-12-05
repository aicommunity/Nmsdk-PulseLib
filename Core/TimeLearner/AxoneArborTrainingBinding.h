#pragma once
#include "AxoneArborArchive.h"
#include "../NNeuronAxoneTimeLearner.h"

namespace NMSDK::TimeLearner {
struct AxoneArborTrainingControllerSpec {
    std::string receiverId,controllerName="ArborTrainer";
    int controllerVersion=2;
    unsigned maximumPresentations=128;
    double maximumInternodeDelay=.6,alignmentTolerance=0.;
};
struct AxoneArborTrainingControllerResult {
    bool attached=false,physicalRollbackVerified=false,recoveryRequired=false;
    RDK::UEPtr<NNeuronAxoneTimeLearner> controller;
    AxoneNativeProbeBindings probeBindings;
    QJsonObject report;
};
// Add only a network-owned controller to a CLOSED passive arbor at an explicit
// Reset boundary. All receivers must be listed; its selected terminal sections
// must be leaves used exclusively by that receiver. Source, tree, receivers,
// their parameters/links and scheduler order are retained without root Init,
// Reset, Calculate or time advancement. Leases are acquired by BeginSession,
// through the existing NNeuronAxoneTimeLearner authority, not by this helper.
// The coordinator owns all presentations, including Reset and source changes.
// Before joint passive readout/archive, cancel and remove this exact controller;
// physics stays network-owned. Old certificates are not transferred or relaxed.
// This operation does not train, classify, attach a new receiver, or edit a
// shared delay. A late failure removes only the newly added controller when its
// identity is still current; otherwise recoveryRequired forbids further runs.
RDK_LIB_TYPE AxoneArborTrainingControllerResult AttachAxoneArborTrainingController(
    const AxoneArborBindings&,const AxoneArborTrainingControllerSpec&);
struct AxoneArborTrainingDetachmentResult {
    bool detached=false,retainedPhysicsVerified=false,recoveryRequired=false;
    QJsonObject report;
};
// Closed presentation only. Cancel and remove exactly this controller; verify
// every retained parameter, connection, object lifetime and the physical clock.
// An open presentation is rejected without truncating it or releasing leases.
RDK_LIB_TYPE AxoneArborTrainingDetachmentResult DetachAxoneArborTrainingController(
    const AxoneArborBindings&,NNeuronAxoneTimeLearner&);
}
