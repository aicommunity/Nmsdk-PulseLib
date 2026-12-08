#pragma once
#include "AxoneArborRecognitionCapture.h"
#include "NativeCalibrationProposal.h"
#include "NativeCalibrationAssessment.h"

namespace NMSDK::TimeLearner {
struct AxoneArborCalibrationTrial {
    std::string sampleId;
    std::vector<double> isi;
    std::vector<unsigned> sourceTicks;
    unsigned endTick=0;
};
struct AxoneArborCalibrationRecipient {
    std::string receiverId,targetSampleId;
    CalibrationResponseWindow response;
    double minimumThreshold=1e-9,maximumThreshold=1.;
};
struct AxoneArborThresholdCalibrationConfig {
    std::string runId;
    // Exactly the unique assigned targets followed by the common Cal foils.
    // Other receivers' targets are acquired, but NEVER added to a primary
    // target-plus-foils projection. Test rows do not belong in this declaration.
    std::vector<AxoneArborCalibrationTrial> trials;
    std::vector<std::string> foilSampleIds;
    std::vector<AxoneArborCalibrationRecipient> recipients;
    unsigned maximumGlobalPresentations=72;
    std::uint64_t maximumWindowScalars=16000000;
    unsigned maximumWindowEvents=200000;
    AxoneArborRecognitionCapture::Sink onSample;
    // Persist the COMPLETE joint result, including partial/negative results.
    // Return a unique immutable reference. The reader retrieves one receiver
    // from that exact window; the component verifies its original SHA256.
    // This bounds retained memory to one joint window plus one primary matrix,
    // rather than retaining every sample of every receiver for the entire Cal.
    std::function<std::string(const std::string&,unsigned,const AxoneArborRecognitionResult&)> storeWindow;
    std::function<NativeRecognitionTrialObservation(const std::string&,const std::string&)> loadObservation;
};
struct AxoneArborCalibrationPresentation {
    std::string purpose;
    unsigned ordinal=0;
    AxoneArborCalibrationTrial trial;
    std::vector<double> thresholds;
};
// Validates the whole predeclared roster without touching a model. Each result
// is [own target, common Cal foils in their original order], in receiver order.
RDK_LIB_TYPE std::vector<std::vector<unsigned>> ProjectAxoneArborCalibration(
    const AxoneArborThresholdCalibrationConfig&);
// Pure declaration for an external durable writer, BEFORE Queue/Calculate.
// Uses the same request construction as Queue; never reconstructs an expected
// request from an observation or its JSON. Other targets remain outside each
// primary projection even though their global observations carry foil labels.
RDK_LIB_TYPE std::vector<AxoneArborRecognitionRecipient> DeclareAxoneArborCalibrationRequests(
    const AxoneArborThresholdCalibrationConfig&,const AxoneArborCalibrationPresentation&,unsigned frequency);

// Joint outer-loop Cal only. A complete common-source window is calculated ONCE
// for all recipients. Each recipient independently uses the existing native
// nonspiking proposal, real candidate assessment and fresh confirmation.
// NoMeasuredGap/failed confirmation are preserved per recipient. Only actual
// LTZone.Threshold values may change, and only between closed windows.
//
// Caller: Next -> prepare the exact whole source packet/quiescent root -> Queue
// -> Reset WHOLE root at its current clock -> Begin -> external Calculate and
// time advancement/Observe -> Finish. No source routing or clock rewind occurs
// here. Caller must durably freeze/export the final model BEFORE separate Test.
class RDK_LIB_TYPE AxoneArborThresholdCalibration {
public:
    AxoneArborThresholdCalibration(const AxoneArborBindings&,AxoneArborThresholdCalibrationConfig);
    ~AxoneArborThresholdCalibration();
    std::optional<AxoneArborCalibrationPresentation> Next();
    void Queue();
    void Begin();
    bool Observe();
    AxoneArborRecognitionResult Finish();
    bool Done()const;
    std::vector<bool> Confirmed()const;
    QJsonObject Report()const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
