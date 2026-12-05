#pragma once
#include "AxoneArborTrainingBinding.h"

namespace NMSDK::TimeLearner {
struct AxoneArborManagedSequenceItem {
    AxoneArborTrainingControllerSpec controller;
    AxoneManagedTrainingConfig training;
};
struct AxoneArborManagedSequencePresentation {
    std::string receiverId;
    std::size_t receiverOrdinal=0;
    AxoneManagedPresentation presentation;
};
// Sequential COMPLETE managed sessions on one existing arbor. This is not
// interleaving. The caller sets the declared complete packet before starting
// each receiver, and owns every physical Reset, Calculate and time advance.
// A single controller is attached at a time; the network retains all physics.
// After all sessions, fresh joint Cal/Test is required for every recipient.
class RDK_LIB_TYPE AxoneArborManagedSequence {
public:
    AxoneArborManagedSequence(std::string runId,const AxoneArborBindings&,
        std::vector<AxoneArborManagedSequenceItem>);
    ~AxoneArborManagedSequence();
    AxoneArborManagedSequence(const AxoneArborManagedSequence&)=delete;
    AxoneArborManagedSequence& operator=(const AxoneArborManagedSequence&)=delete;
    // Explicit caller Reset required before this operation and each Begin.
    void StartNextReceiver();
    std::optional<AxoneArborManagedSequencePresentation> Next();
    void Begin();
    AxoneNativeProbeResult Finish();
    // Only after Next returned no request. Preserves the terminal report before
    // cancellation, then verifies removal of the exact owned controller.
    void CompleteReceiver();
    // An explicit stop may close a partial probe as rejected. It never advances
    // to another receiver or removes any source, axon or receiving neuron.
    void Stop(const std::string& reason);
    bool Complete() const;
    bool RecoveryRequired() const;
    QJsonObject Report() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
