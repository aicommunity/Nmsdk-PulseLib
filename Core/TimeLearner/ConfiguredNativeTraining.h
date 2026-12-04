#pragma once
#include "NativeModelBuilder.h"
#include "NativeTrainingService.h"
#include "StrictNativeJson.h"
#include <QJsonObject>

namespace NMSDK::TimeLearner {
struct ConfiguredNativeEvidenceSinks {
    std::function<void(const PreparedVerificationProbe&,const ProbeSpec&)> onPrepared;
    std::function<void(const NativeProbeSample&)> onSample;
    std::function<void(const NativeProbeResult&)> onObservation;
    std::function<void(const NativeCompositeMeasurementRecord&)> onComposite;
    std::function<void(const NativeCompositeMeasurementRecord&)> beforeCompositeConsume;
    // Closed actual graph, persisted before allocating/replaying the complete
    // history package. DATA only; a sink failure aborts export explicitly.
    std::function<void(const QJsonObject&)> onPhysicalModelSnapshot;
};
// Portable cold-run declaration. Runtime callbacks, model hashes, references
// and certificates are deliberately not configuration or implicit checkpoints.
struct ConfiguredNativeTraining {
    NativeModelSpec model;
    StimulusProfile stimulusProfile;
    std::string runId,protocolRevision,sampleId="target";
    double duration=0.,maximumSampleGap=0.,minimumAmplitude=1e-6;
    std::size_t maximumSamples=0;
    bool recordSpikes=false;
    PeakSelectionPolicy peakSelection=PeakSelectionPolicy::IsolatedWindow;
    std::vector<std::pair<double,double>> windows;
    BoundedTrainingConfig search;
    std::size_t maximumReferenceProbes=0,maximumInvalidReferenceProbes=0;
    double maximumModelSeconds=0.,maximumWallSeconds=0.;
    bool recordCapacitanceHistory=false;
    double capacitanceMaximumRelativeChange=0.;
    std::optional<NativeCompositeTrainingPolicy> composite;
    // Cold7 only. Presence requires explicit common policy2; the resulting
    // protocol5 owns the authoritative full measurement declaration.
    std::optional<CandidateWindowPolicy> candidateWindowPolicy;
    // Orthogonal schema9 envelope over a complete schema1..8 declaration.
    // Absence preserves the legacy no-terminal-selection configuration.
    std::optional<NativeTerminalSelectionPolicy> terminalSelection;
};
QJsonObject EncodeNativeModelSpec(const NativeModelSpec& model);
NativeModelSpec DecodeNativeModelSpec(const QJsonObject& object);
// Single closed serializer shared by cold configuration and diagnostics.
QJsonObject EncodeCapacitanceSearchPolicy(const CapacitanceSearchPolicy& policy);
CapacitanceSearchPolicy DecodeCapacitanceSearchPolicy(const QJsonObject& object);
QJsonObject EncodeConfiguredNativeTraining(const ConfiguredNativeTraining& configuration);
ConfiguredNativeTraining DecodeConfiguredNativeTraining(const QJsonObject& object);
// Reject duplicate keys (including escaped spellings), unknown fields, invalid
// types/nonfinite numbers and unsupported schema. Parsing never touches Rdk.
ConfiguredNativeTraining ParseConfiguredNativeTraining(const std::string& text);
NativeTrainingPlan MakeConfiguredNativeTrainingPlan(const ConfiguredNativeTraining& configuration);
ConfiguredNativeTraining CaptureCompositeInitialConfiguration(const NativeModelSpec&,const NativeTrainingPlan&,
    const std::vector<InputParameters>& actualInitialParameters,double capacitanceMaximumRelativeChange);
ConfiguredNativeTraining CaptureCandidateWindowInitialConfiguration(const NativeModelSpec&,const NativeTrainingPlan&,
    const std::vector<InputParameters>& actualInitialParameters,double capacitanceMaximumRelativeChange);
}
