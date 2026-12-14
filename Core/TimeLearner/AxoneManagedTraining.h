#pragma once
#include "AxoneNativeProbe.h"
#include "AxoneReceiverEdit.h"
#include "../NAxoneDelay.h"
#include <optional>
#include "AxonePeerContinuation.h"

namespace NMSDK::TimeLearner {
struct AxoneManagedTrainingConfig {
    VerificationProtocol protocol;
    std::vector<double> sourceIsi;
    unsigned endTick=0,maximumPresentations=128,maximumDelayTicks=0;
    Normalization normalization=Normalization::SynapseCount;
    int maximumSynapses=128;
    double minimumResistance=8.6e6,maximumResistance=860e6;
    VerificationTolerances tolerances;
    std::function<void(const AxoneNativeSample&)> onSample;
};
struct AxoneManagedAuthority {
    // Supplied by NNeuronAxoneTimeLearner, which alone holds terminal leases.
    // No second lease registry or independent owner is introduced here.
    std::function<void()> checkCurrent;
    std::function<void(std::size_t,unsigned)> editDelay;
    std::function<AxoneReceiverEditResult(const std::vector<AxoneBankParameters>&)> editBanks;
};
struct AxoneManagedPresentation {
    std::string purpose;
    std::size_t inputIndex=0;
    AxoneNativeProbeRequest request;
};
// The root coordinator executes every reset and Calculate. Each request
// presents the unchanged complete packet to every path. Search uses separate
// anchor/input trials; the final session issues its own fresh all-input pass.
// This class owns no neuron, axon, generator or physical parameter lease.
class RDK_LIB_TYPE AxoneManagedTraining {
public:
    AxoneManagedTraining(std::string runId,AxoneNativeProbeBindings,
        std::vector<RDK::UEPtr<NAxoneDelay>>,AxoneManagedTrainingConfig,AxoneManagedAuthority);
    ~AxoneManagedTraining();
    std::optional<AxoneManagedPresentation> Next();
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
    void ApplyPeerRevision(std::string);
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
