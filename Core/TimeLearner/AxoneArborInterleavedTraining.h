#pragma once
#include "AxoneArborTrainingBinding.h"
#include "AxoneArborReadout.h"
#include <variant>

namespace NMSDK::TimeLearner {
struct AxoneArborInterleavedItem {
    AxoneArborTrainingControllerSpec controller;
    std::variant<AxoneManagedTrainingConfig,AxoneLocalTrainingConfig> training;
    std::vector<unsigned> expectedSourceTicks;
    std::vector<double> feedbackDelaySeconds;
    std::string auxiliaryPrefix="ArborInterleavedFeedback";
};
struct AxoneArborInterleavedPresentation {
    std::string receiverId,purpose;
    std::size_t receiverOrdinal=0,inputIndex=0;
    AxoneNativeProbeRequest request;
};
// One physical arbor and persistent controller per selected recipient. Capture
// ALL original references first, then round-robin complete safe steps: a managed
// anchor/input pair (including any ensuing whole final pass), or one local epoch
// (including its last whole final pass). The existing cohort alone validates
// real private receipts and resumes paused algorithms. No session is restarted.
//
// The declared complete packet may differ between recipients. Only this owner
// writes MatrixData, at a closed boundary, verifying every other parameter,
// binding, object identity and clock. No source parameter is globally ignored.
// Each physical window still validates its complete actual source packet.
//
// Caller owns Reset, Calculate and time advancement. After training it must
// Reset and call CompleteTraining to remove every own helper. The mandatory
// final barrier then reads EVERY recipient afresh for EVERY declared packet,
// without plasticity. Independent Cal/Test and classification remain separate.
class RDK_LIB_TYPE AxoneArborInterleavedTraining {
public:
    AxoneArborInterleavedTraining(std::string runId,const AxoneArborBindings&,
        std::vector<AxoneArborInterleavedItem>,
        std::function<void(const AxoneArborSample&)> jointSampleSink={});
    ~AxoneArborInterleavedTraining();
    AxoneArborInterleavedTraining(const AxoneArborInterleavedTraining&)=delete;
    AxoneArborInterleavedTraining& operator=(const AxoneArborInterleavedTraining&)=delete;
    void Start();
    std::optional<AxoneArborInterleavedPresentation> Next();
    void Begin();
    AxoneNativeProbeResult Finish();
    // Only after Next returned no request and all algorithms are terminal.
    void CompleteTraining();
    std::optional<AxoneArborReadoutRequest> NextJoint();
    void BeginJoint();
    bool ObserveJoint();
    AxoneArborReadoutResult FinishJoint();
    void Stop(const std::string& reason);
    bool TrainingComplete()const;
    bool Complete()const;
    bool RecoveryRequired()const;
    QJsonObject Report()const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
