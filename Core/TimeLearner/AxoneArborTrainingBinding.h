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

// Installs the complete controller roster before any session starts. Every
// controller retains its own existing terminal-delay authority and algorithm;
// no authority is acquired by attachment. The passive arbor is inspected once,
// and every subsequent insertion must preserve that exact physical model,
// object lives, clock and original scheduler order.
//
// This is ownership support for future interleaving, not an interleaved trainer
// or permission to ignore foreign model revisions. The optional helper roster
// has a physical inventory/order admission. Typed private-change witnesses
// and the interleaving barriers still need their own explicit admission.
struct AxoneArborTrainingFeedbackSpec {
    std::string receiverId,auxiliaryPrefix="ArborFeedback";
    AxoneLocalFeedbackMode mode=AxoneLocalFeedbackMode::ReceiverActivity;
    unsigned endTick=0;
    double teacherFirstIsi=.03;
    std::vector<double> delaySeconds;
};
struct AxoneArborTrainingProgress {
    std::string receiverId,phase;
    unsigned requested=0,actual=0,completed=0;
    bool originalReferencesComplete=false,safe=false,terminal=false;
    bool presentationPrepared=false,presentationOpen=false;
};
class RDK_LIB_TYPE AxoneArborTrainingCohort {
public:
    AxoneArborTrainingCohort(std::string runId,const AxoneArborBindings&,
        std::vector<AxoneArborTrainingControllerSpec>);
    AxoneArborTrainingCohort(std::string runId,const AxoneArborBindings&,
        std::vector<AxoneArborTrainingControllerSpec>,std::vector<AxoneArborTrainingFeedbackSpec>);
    ~AxoneArborTrainingCohort();
    AxoneArborTrainingCohort(const AxoneArborTrainingCohort&)=delete;
    AxoneArborTrainingCohort& operator=(const AxoneArborTrainingCohort&)=delete;
    bool Attach();
    const std::vector<AxoneArborTrainingControllerResult>& Controllers() const;
    // All feedback helpers calculate after the original physics and before
    // every controller. The opaque admission expires on teardown/replacement.
    AxoneLocalFeedbackBindings Feedback(const std::string& receiverId) const;
    // Every session first captures its original references on unchanged
    // physics. Execute this actor to its next safe algorithm boundary, then
    // close the step. The cohort verifies actual writer receipts and resumes
    // peers without BeginTraining, new references or extra physical steps.
    void BeginPrivateStep(const std::string& receiverId);
    std::shared_ptr<const AxonePrivatePeerWitness> FinishPrivateStep();
    bool PrivateStepReady(const std::string& receiverId)const;
    // Typed read-only scheduling information, never a revision capability.
    std::vector<AxoneArborTrainingProgress> Progress()const;
    // Refuses the whole operation before mutation if any window is open.
    // Captures terminal reports before cancellation; preserves current physics.
    bool Detach();
    // Explicit interruption may close partial probes, then removes only the
    // still-identifiable own controllers. It never advances physical time.
    bool Cancel(const std::string& reason);
    bool Attached() const;
    bool RecoveryRequired() const;
    QJsonObject Report() const;
private:
    friend class AxonePrivatePeerWitness;
    void CheckPrivateWitness(const AxonePrivatePeerWitness&)const;
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
