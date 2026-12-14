#pragma once
#include "AxoneRecognitionCapture.h"
#include "NativeCalibrationProposal.h"
#include "NativeCalibrationAssessment.h"

namespace NMSDK::TimeLearner {
struct AxoneThresholdCalibrationConfig {
    std::string runId,trainingPatternHash;
    std::vector<NativeRecognitionTrialRequest> trials;
    CalibrationResponseWindow window;
    double minimumThreshold=1e-9,maximumThreshold=1.;
    unsigned maximumPresentations=64;
    AxoneRecognitionCapture::Sink onSample;
    // Keep only observation hashes in Report().journal when the caller stores
    // every complete Finish() observation externally. Current-phase native
    // samples are still retained and fully validated by the shared algorithms.
    bool retainFullJournal=true;
};
struct AxoneCalibrationPresentation {std::string purpose;double threshold=0.;NativeRecognitionTrialRequest request;};
// Outer-loop single-proposal calibration. The shared dendritic proposal uses
// a COMPLETE NONSPIKING target/foil matrix of actual LTZone.Potential. Its
// proposal must pass a real spiking matrix AND a separate fresh full matrix.
// Only LTZone.Threshold may change, between windows. Caller applies each
// returned source pattern, explicitly resets the whole root without rewinding
// the absolute clock, calculates it and advances the clock externally.
class RDK_LIB_TYPE AxoneThresholdCalibration {
public:
    AxoneThresholdCalibration(const AxoneNativeProbeBindings&,AxoneThresholdCalibrationConfig);
    ~AxoneThresholdCalibration();
    std::optional<AxoneCalibrationPresentation> Next();
    void Begin();
    bool Observe();
    AxoneRecognitionCaptureResult Finish();
    bool Done() const;
    bool Confirmed() const;
    // Before exporting a confirmed model, caller restores the target source
    // and resets the root. No certificate/old IsTrained state is transferred.
    bool ExportReady() const;
    QJsonObject Report() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
