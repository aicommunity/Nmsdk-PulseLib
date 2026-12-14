#pragma once
#include "FinalVerification.h"
#include "AxoneConductionObservation.h"
#include "../NAxoneTreeChain.h"
#include "../NDatasetMatrix.h"
#include "../NPulseNeuron.h"
#include <QJsonObject>
#include <functional>
#include <memory>
#include <cstdint>

namespace NMSDK::TimeLearner {
struct AxoneNativePath {
    std::string id,port,membranePath,somaPath;
};
struct AxoneNativeProbeBindings {
    RDK::UEPtr<RDK::UNet> network;
    RDK::UEPtr<NDatasetMatrix> dataset;
    RDK::UEPtr<NAxoneTreeChain> tree;
    RDK::UEPtr<NPulseNeuron> receiver;
    std::vector<AxoneNativePath> paths;
};
struct AxoneNativeSample {
    unsigned tick=0;
    double time=0.,source=0.,decisionPotential=0.,neuronOutput=0.;
    std::vector<double> terminals,somas;
};
struct AxoneNativeProbeRequest {
    VerificationProtocol protocol;
    std::string runId,trialId,inputId;
    std::size_t modelEpoch=0;
    unsigned endTick=0;
    std::vector<double> sourceIsi;
    std::function<void(const AxoneNativeSample&)> onSample;
    // Optional wall-clock diagnostics; physical clocks and guards are unchanged.
    bool collectCost=false;
};
struct AxoneNativeProbeCost {
    bool enabled=false;
    std::uint64_t checkCalls=0,contextNanoseconds=0,treeRevisionNanoseconds=0,
        receiverRevisionNanoseconds=0,patternNanoseconds=0;
    std::size_t treeFullReads=0,treeCacheHits=0,receiverFullReads=0,receiverCacheHits=0;
};
struct AxoneNativeProbeResult {
    bool captureComplete=false,packetPreserved=false;
    ProbeSpec requestedSpecification;
    ReferenceEvidence evidence;
    QJsonObject identity,integrationAdmission,treeModelIdentity,receiverModelIdentity;
    std::vector<AxonePulseEvent> sourceEvents;
    std::vector<std::vector<AxonePulseEvent>> terminalEvents;
    std::vector<std::string> reasons;
    AxoneNativeProbeCost cost;
};
// Semantic identity only, with the same source normalization, path declarations
// and boundary ports as Begin. It does not reset, calculate or admit a probe.
// The controller separately checks actual object lifetimes and edit leases.
RDK_LIB_TYPE QJsonObject InspectAxoneNativeModel(const AxoneNativeProbeBindings&);
// Read-only external-graph adapter. The caller configures and resets the whole
// network before Begin, calls Observe AFTER each root Calculate and BEFORE
// advancing time, then Finish. No routing edit, Reset, Calculate, teacher signal
// or ownership transfer is performed here. This initial adapter supports one
// NDatasetMatrix/ordinary pulse generator feeding the tree directly, with one
// complete packet at every declared receiver bank. It never trains a model.
class RDK_LIB_TYPE AxoneNativeProbe {
public:
    AxoneNativeProbe();
    ~AxoneNativeProbe();
    AxoneNativeProbe(const AxoneNativeProbe&)=delete;
    AxoneNativeProbe& operator=(const AxoneNativeProbe&)=delete;
    PreparedVerificationProbe Begin(const AxoneNativeProbeBindings&,AxoneNativeProbeRequest);
    bool Observe();
    AxoneNativeProbeResult Finish(const std::string& reason="window_closed");
    bool Running() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
    std::set<std::pair<std::string,std::string>> seenTrials;
};
}
