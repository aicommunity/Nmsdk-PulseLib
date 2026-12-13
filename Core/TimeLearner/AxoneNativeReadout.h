#pragma once
#include "AxoneNativeProbe.h"
#include <set>
#include <utility>

namespace NMSDK::TimeLearner {
struct AxoneNativeReadoutRequest {
    std::string runId,trialId;
    // Frozen before the evaluation series. Pattern length is independent of
    // the number of learned paths. No training-wave assignment is requested.
    std::string expectedTreeSha256,expectedReceiverSha256;
    std::vector<double> sourceIsi;
    unsigned endTick=0;
    // Default retains the original ten-second bound at 20 kHz. Longer passive
    // streams require an explicit budget, including the sample at tick zero.
    unsigned maximumSamples=200001;
    static constexpr unsigned HardMaximumSamples=1000001;
    double outputEventThreshold=.5;
    std::function<void(const AxoneNativeSample&)> onSample;
};
struct AxoneNativeReadoutResult {
    bool captureComplete=false;
    unsigned samples=0;
    QJsonObject identity,treeModelIdentity,receiverModelIdentity,stimulus;
    QJsonObject treeModelIdentityAfter,receiverModelIdentityAfter;
    std::vector<AxonePulseEvent> sourceEvents,neuronEvents;
    std::vector<std::vector<AxonePulseEvent>> terminalEvents;
    std::vector<std::string> reasons;
};
// Passive finite-window readout of a frozen single-receiver network. The
// external coordinator sets its ordinary generator's pattern, resets the root,
// and calls Observe after each root Calculate, before advancing the clock.
// No Reset, Calculate, graph edit, peak assignment, certificate or TP/FP
// decision is performed here. Missing terminal/receiver responses remain data.
// Version 1 requires exactly the source dataset, tree and receiver as roots.
// Archive training lineage before removing its controller. Coupled receivers
// and physical teacher pathways require an extended dependency scope.
class RDK_LIB_TYPE AxoneNativeReadout {
public:
    AxoneNativeReadout();
    ~AxoneNativeReadout();
    AxoneNativeReadout(const AxoneNativeReadout&)=delete;
    AxoneNativeReadout& operator=(const AxoneNativeReadout&)=delete;
    void Begin(const AxoneNativeProbeBindings&,AxoneNativeReadoutRequest);
    bool Observe();
    AxoneNativeReadoutResult Finish(const std::string& reason="window_closed");
    bool Running() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
    std::set<std::pair<std::string,std::string>> seenTrials;
};
}
