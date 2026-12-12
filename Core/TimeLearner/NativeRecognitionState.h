#pragma once
#include "NativeLearnedState.h"
#include <optional>

namespace NMSDK::TimeLearner {
class NativeRecognitionProofResolver;
enum class RecognitionConversionMode { Identity, HistoricalBranchN1 };
struct RecognitionResistanceBounds { double minimum=0.,maximum=0.; };
enum class NativePostTuneMode { Off, KeepDone, CanonRmin, FlatLastR, SearchSyntheticCandidate };
struct NativePostTuneSpec {
    NativePostTuneMode mode=NativePostTuneMode::Off;
    // Anchor to the recognition graph before this edit, not the solo graph.
    std::string sourceModelRevision;
    double canonicalFloor=0.,canonicalLast=0.;
    std::vector<double> requestedResistances;
    std::vector<RecognitionResistanceBounds> resistanceBounds;
};
struct NativeRecognitionSpec {
    RecognitionConversionMode mode=RecognitionConversionMode::Identity;
    // Explicit experiment conditions for scaled conversion. Native hard
    // ratio/floor limits are intersected and recorded separately.
    std::vector<RecognitionResistanceBounds> resistanceBounds;
    // A candidate is a reproducible edit, not a measured search outcome or a
    // calibration certificate. Absence preserves schema-1 packages exactly.
    std::optional<NativePostTuneSpec> postTune;
};
// Shared implementation for full-proof and physical-DATA importers. Callers
// first construct private native children; this edit must never operate on a
// live owner, calculate a component, mutate a prototype or manufacture proof.
namespace detail {
struct NativeRecognitionPhysicalConversion {QJsonObject record,identity;};
NativeRecognitionPhysicalConversion ApplyNativeRecognitionConversion(const QJsonObject& sourceBoundary,
    const NativeRecognitionSpec&,const ConfiguredNativeTraining&,
    RDK::UEPtr<NPulseNeuron>,RDK::UEPtr<NDatasetMatrix>,std::vector<InputParameters>&,
    const std::vector<double>& referenceAmplitudes);
QJsonObject NativeRecognitionMetadata(const QJsonObject& sourceMetadata,const QJsonObject& sourceBoundary,
    const NativeRecognitionPhysicalConversion&);
}
struct PreparedNativeRecognitionState {
    RDK::UEPtr<RDK::UStorage> storage;
    RDK::UEPtr<NPulseNeuron> neuron;
    RDK::UEPtr<NDatasetMatrix> dataset;
    ConfiguredNativeTraining configuration;
    std::string configurationText;
    int controllerVersion=1,calculateMode=0,structureBuildMode=1;
    std::vector<InputParameters> parameters;
    std::string modelRevision,sourceSoloRevision;
    QJsonObject conversionRecord;
    // Set only by the validated calibrated-state import path. A zero threshold
    // is valid, so calibration status cannot be inferred from its numeric value.
    bool calibrationConfirmed=false;
    ~PreparedNativeRecognitionState();
};
QJsonObject EncodeNativeRecognitionSpec(const NativeRecognitionSpec& specification);
NativeRecognitionSpec DecodeNativeRecognitionSpec(const QJsonObject& object);
// Always starts from an immutable completed solo package, never from already
// scaled live Rs. Uses private native imports; does not calculate components,
// change the caller's neuron or modify storage images. Unresolved completed
// training retains its outcome; a stopped/partial package is rejected.
QJsonObject ConvertNativeSoloToRecognition(const QJsonObject& solo,const NativeRecognitionSpec& specification,
    RDK::UEPtr<RDK::UStorage> storage,RDK::UEPtr<RDK::UEnvironment> environment,const std::string& implementationId);
// Explicit diagnostic path for an immutable stopped solo package. Its distinct
// kind/state_kind and null certificates must never satisfy completed training,
// ordinary recognition import or calibrated-state validators.
QJsonObject ConvertNativeStoppedToDiagnosticRecognition(const QJsonObject& stopped,const NativeRecognitionSpec& specification,
    RDK::UEPtr<RDK::UStorage> storage,RDK::UEPtr<RDK::UEnvironment> environment,const std::string& implementationId);
QJsonObject ParseNativeRecognitionState(const std::string& text);
// Re-derives the expected conversion from source_solo, checks the recorded
// decision, then loads the actual recognition archive through native import.
// No training service/certificate is installed in the returned frozen graph.
std::unique_ptr<PreparedNativeRecognitionState> PrepareNativeRecognitionState(const QJsonObject& package,
    RDK::UEPtr<RDK::UStorage> storage,RDK::UEPtr<RDK::UEnvironment> environment,const std::string& implementationId,
    NativeRecognitionProofResolver* resolver=nullptr);
std::unique_ptr<PreparedNativeRecognitionState> PrepareNativeDiagnosticRecognitionState(const QJsonObject& package,
    RDK::UEPtr<RDK::UStorage> storage,RDK::UEPtr<RDK::UEnvironment> environment,const std::string& implementationId);
}
