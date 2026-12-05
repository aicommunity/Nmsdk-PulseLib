#pragma once
#include "AxoneArborTrainingBinding.h"

namespace NMSDK::TimeLearner {
struct AxoneArborLocalSequenceItem {
    AxoneArborTrainingControllerSpec controller;
    AxoneLocalTrainingConfig training;
    std::vector<double> feedbackDelaySeconds;
    std::string auxiliaryPrefix="ArborLocal";
};
struct AxoneArborLocalSequencePresentation {
    std::string receiverId;
    std::size_t receiverOrdinal=0;
    AxoneLocalPresentation presentation;
};
// Complete LOCAL sessions on an existing passive arbor. The network owns the
// original source, tree and every recipient. This coordinator adds only its
// temporary controller, real feedback delays and optional ordinary teacher.
// The caller sets each declared source packet, resets the whole model before
// Start and every Begin, calculates all recipients, and advances native time.
// No Reset/Calculate/time advance is performed here. Completed sessions retain
// their physical delay edits; fresh joint Cal/Test is required after removal.
class RDK_LIB_TYPE AxoneArborLocalSequence {
public:
    AxoneArborLocalSequence(std::string runId,const AxoneArborBindings&,
        std::vector<AxoneArborLocalSequenceItem>);
    ~AxoneArborLocalSequence();
    AxoneArborLocalSequence(const AxoneArborLocalSequence&)=delete;
    AxoneArborLocalSequence& operator=(const AxoneArborLocalSequence&)=delete;
    void StartNextReceiver();
    std::optional<AxoneArborLocalSequencePresentation> Next();
    void Begin();
    AxoneNativeProbeResult Finish();
    void CompleteReceiver();
    // Explicit interruption records the partial session before cancellation.
    // Removes only still-identifiable own helpers, retaining all original
    // physics and the current clock. An uncertain cleanup requires recovery.
    void Stop(const std::string& reason);
    bool Complete() const;
    bool RecoveryRequired() const;
    QJsonObject Report() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
