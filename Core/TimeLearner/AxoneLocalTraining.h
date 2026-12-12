#pragma once
#include "AxoneNativeProbe.h"
#include "AxoneLocalTimingRule.h"
#include "../NAxoneDelay.h"
#include <optional>
#include <cmath>
#include <stdexcept>
#include "AxonePeerContinuation.h"

namespace NMSDK::TimeLearner {
enum class AxoneLocalFeedbackMode { PhysicalTeacher, ReceiverActivity };
class AxoneLocalFeedbackCohortAdmission;
struct AxoneLocalFeedbackBindings {
    RDK::UEPtr<NDatasetMatrix> teacherDataset;
    // One delivered signal per terminal. Routes may share the same physical
    // delay component; every route reads the SAME teacher/receiver output.
    std::vector<RDK::UEPtr<NAxoneDelay>> routes;
    // Every other actual receiver on the same source/tree, explicitly bound.
    // They are calculated with the selected receiver, never used to select a
    // local update, and must retain their exact parameters, links and lives.
    // An empty list preserves the original single-recipient root inventory.
    std::vector<AxoneNativeProbeBindings> retainedReceivers;
    // Issued only by the actual owner of a complete physical helper roster.
    // This admits its known inventory/order, never a foreign model revision.
    std::shared_ptr<const AxoneLocalFeedbackCohortAdmission> cohort;
};
class AxoneArborTrainingCohort;
class RDK_LIB_TYPE AxoneLocalFeedbackCohortAdmission {
public:
    ~AxoneLocalFeedbackCohortAdmission();
    AxoneLocalFeedbackCohortAdmission(const AxoneLocalFeedbackCohortAdmission&)=delete;
    AxoneLocalFeedbackCohortAdmission& operator=(const AxoneLocalFeedbackCohortAdmission&)=delete;
    void CheckController(const RDK::UContainer*) const;
    void Check(const AxoneNativeProbeBindings&,const AxoneLocalFeedbackBindings&) const;
private:
    friend class AxoneArborTrainingCohort;
    struct Impl;
    explicit AxoneLocalFeedbackCohortAdmission(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> implementation;
};
struct AxoneLocalSample {
    AxoneNativeSample physical;
    double feedbackOrigin=0.;
    std::vector<double> feedback;
};
struct AxoneLocalTrainingConfig {
    VerificationProtocol protocol;
    std::vector<double> sourceIsi;
    std::vector<AxoneLocalTimingParameters> rules;
    AxoneLocalFeedbackMode feedbackMode=AxoneLocalFeedbackMode::ReceiverActivity;
    double teacherFirstIsi=.03,feedbackEventThreshold=.5;
    unsigned endTick=0,maximumPresentations=128,learningPresentations=16,maximumDelayTicks=0;
    bool plasticityEnabled=true;
    // Both modes check every sample. The reference mode rebuilds all semantic
    // identities; the observer mode reads the same actual typed values and
    // bindings through ModelRevisionObserver and refreshes on any change.
    bool feedbackRevisionObservers=true;
    VerificationTolerances tolerances;
    std::function<void(const AxoneLocalSample&)> onSample;
    // Explicit single-reference intervention, never a training program.
    // Appended fields preserve existing aggregate initializers and defaults.
    bool diagnosticReferenceOnly=false;
    double teacherAmplitude=1.;
};
inline void ValidateAxoneLocalDiagnosticScope(const AxoneLocalTrainingConfig& config){
    if(!std::isfinite(config.teacherAmplitude) ||
        (config.teacherAmplitude!=1. && !(config.diagnosticReferenceOnly && config.teacherAmplitude==0.)) ||
        (config.diagnosticReferenceOnly && config.feedbackMode!=AxoneLocalFeedbackMode::PhysicalTeacher))
        throw std::invalid_argument("axone_local_invalid_diagnostic_teacher_scope");
}
struct AxoneLocalAuthority {
    // NNeuronAxoneTimeLearner holds the existing private-terminal leases.
    std::function<void()> checkCurrent;
    std::function<bool(const std::vector<unsigned>&)> editDelays;
};
struct AxoneLocalPresentation {
    std::string purpose;
    std::size_t inputIndex=0;
    AxoneNativeProbeRequest request;
};
// Fixed-length local learning with actual delivered feedback, followed by an
// independent fresh all-input verification. Only terminal/feedback edges and
// the native clock enter AxoneLocalTimingRule. Initial/final somatic diagnostics
// never select a local update or stop an otherwise complete local epoch.
// The root coordinator performs every Reset and Calculate. No physics or
// second parameter-lease registry is owned here; edits are batched at a closed
// presentation boundary and the last reference terminal remains fixed.
class RDK_LIB_TYPE AxoneLocalTraining {
public:
    AxoneLocalTraining(std::string runId,const AxoneNativeProbeBindings&,
        std::vector<RDK::UEPtr<NAxoneDelay>>,const AxoneLocalFeedbackBindings&,
        AxoneLocalTrainingConfig,AxoneLocalAuthority);
    ~AxoneLocalTraining();
    std::optional<AxoneLocalPresentation> Next();
    void Begin();
    bool Observe();
    AxoneNativeProbeResult Finish();
    void Stop(const std::string& reason);
    bool Running() const;
    bool Terminal() const;
    bool IsTrained() const;
    unsigned Requested() const;
    unsigned Actual() const;
    unsigned Completed() const;
    std::string State() const;
    std::string Reason() const;
    QJsonObject Report() const;
private:
    friend class NMSDK::NNeuronAxoneTimeLearner;
    AxoneTrainingPeerState PeerState()const;
    void ApplyPeerRevision(std::string,RDK::UContainer* changedReceiver);
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
