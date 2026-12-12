#pragma once
#include "NativeLearnedState.h"
#include "NativeRecognitionState.h"

namespace NMSDK::TimeLearner {
// Complete, freshly initialized physical children and their native declaration.
// Deliberately has no training service, certificate, search cursor or callbacks.
// Source-boundary metadata is provenance DATA, not restored proof authority.
struct PreparedNativePhysicalModelData {
    // Physical DATA cannot restore calibration proof, including when its
    // source archive originally came from a calibrated recognition model.
    static constexpr bool calibrationConfirmed=false;
    RDK::UEPtr<RDK::UStorage> storage;
    RDK::UEPtr<NPulseNeuron> neuron;
    RDK::UEPtr<NDatasetMatrix> dataset;
    ConfiguredNativeTraining configuration;
    std::string configurationText,modelRevision,sourceSoloRevision;
    std::vector<InputParameters> parameters;
    QJsonObject sourceBoundary,protocol,capacitanceState;
    int controllerVersion=2,calculateMode=0,structureBuildMode=1;
    ~PreparedNativePhysicalModelData();
};

// Validates the complete existing solo/recognition/candidate/calibrated source
// through its normal native importer ONCE, then captures the complete physical
// model separately from observation/search history. The original evidence must
// be published separately and linked by source_boundary.sha256; this document
// alone must never satisfy a completed-training/calibration proof validator.
QJsonObject ExportNativePhysicalModelData(const QJsonObject& source,
    RDK::UEPtr<RDK::UStorage> storage,RDK::UEPtr<RDK::UEnvironment> environment,
    const std::string& implementationId,NativeRecognitionProofResolver* resolver=nullptr);
// DATA4: capture the actual closed owner BEFORE history export/replay. The
// signed capture_record identifies this physical snapshot, never a fictitious
// completed/stopped full package. References and C0 are DATA only; no service,
// observations, checkpoint, calibration or training authority is restored.
// The caller excludes an outstanding native probe. This operation does not
// Calculate, Reset, rebuild or detach the live graph.
QJsonObject CaptureNativePhysicalModelDataAtBoundary(RDK::UNet& owner,
    const ConfiguredNativeTraining& configuration,const NativeTrainingService& service,
    const std::vector<InputParameters>& parameters,int controllerVersion,int calculateMode,int structureBuildMode,
    const std::string& implementationId,const NativeCapacitanceCorrection* capacitance=nullptr);
// Explicit physical DATA transition, retaining its complete compact solo DATA
// source and conversion specification in schema2. Uses the same native graph
// conversion as full recognition packages. The source stays immutable and no
// training/calibration certificate or source-evidence validation is granted.
// HistoricalBranchN1 requires separately supplied per-input captured amplitudes;
// they are DATA to reproduce the physical edit, not certified measurements.
// Identity requires an empty amplitude vector. Every PostTune mode is supported
// through the common primitive; candidates remain unmeasured and unconfirmed.
QJsonObject ConvertNativeSoloPhysicalModelDataToRecognition(const QJsonObject& soloData,
    const NativeRecognitionSpec&,const std::vector<double>& referenceAmplitudes,
    RDK::UEPtr<RDK::UStorage>,RDK::UEPtr<RDK::UEnvironment>,const std::string& implementationId);
// Schema3 is one explicit threshold candidate from immutable recognition DATA1
// or DATA2. The complete compact source is retained, including its original
// stopped/diagnostic boundary. Candidates cannot be chained or grant proof.
// Uses the same supported scalar threshold edit as full recognition packages.
QJsonObject CreateNativePhysicalThresholdCandidate(const QJsonObject& recognitionData,double threshold,
    RDK::UEPtr<RDK::UStorage>,RDK::UEPtr<RDK::UEnvironment>,const std::string& implementationId);
// Constructor preflight only; does not validate history or grant authority.
unsigned NativePhysicalModelSourceFrequency(const QJsonObject& source);

// Native image registration -> Dataset import -> port-bound neuron import.
// Verifies effective graph, input parameters, frequency and stimulus/target.
// No live owner replacement, Calculate, shared-prototype mutation, controller
// continuation or certificate/calibration authority is installed.
// Solo source references include terminal8. Recognition references keep their
// existing 1..7 range; unknown solo9/recognition8 do not become valid DATA.
std::unique_ptr<PreparedNativePhysicalModelData> PrepareNativePhysicalModelData(
    const QJsonObject& document,RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment,const std::string& implementationId);
// Frozen evaluation requires an explicitly converted recognition boundary and
// all input banks connected. A solo DATA archive is not implicitly converted.
std::unique_ptr<PreparedNativePhysicalModelData> PrepareNativeFrozenPhysicalModelData(
    const QJsonObject& document,RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment,const std::string& implementationId);
}
