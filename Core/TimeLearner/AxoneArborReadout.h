#pragma once
#include "AxoneArborArchive.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <set>

namespace NMSDK::TimeLearner {
struct AxoneArborReceiverSample {
    std::string id;
    std::vector<double> terminals,somas;
    double decisionPotential=0.,neuronOutput=0.;
};
struct AxoneArborSample {
    unsigned tick=0;
    double time=0.,source=0.;
    std::vector<AxoneArborReceiverSample> receivers;
};
struct AxoneArborReadoutRequest {
    std::string runId,trialId,expectedTreeSha256;
    std::vector<std::string> expectedReceiverSha256; // Binding order, all receivers.
    std::vector<double> sourceIsi;
    std::vector<unsigned> expectedSourceTicks;
    unsigned endTick=0,maximumSamples=200001,maximumRecordedEvents=200000;
    std::uint64_t maximumScalarSamples=16000000;
    double outputEventThreshold=.5;
    std::function<void(const AxoneArborSample&)> onSample;
};
struct AxoneArborReceiverReadout {
    std::string id;
    QJsonObject modelBefore,modelAfter;
    std::vector<std::vector<AxonePulseEvent>> terminalEvents;
    std::vector<AxonePulseEvent> neuronEvents;
};
struct AxoneArborReadoutResult {
    bool captureComplete=false;
    unsigned samples=0;
    QJsonObject bindings,stimulus,treeBefore,treeAfter;
    std::vector<AxonePulseEvent> sourceEvents;
    std::vector<AxoneArborReceiverReadout> receivers;
    std::vector<std::string> reasons;
};
// Passive all-recipient readout. The external coordinator prepares an ordinary
// packet, resets the root and owns Calculate/time advancement. No edits, peak
// assignment, learning, threshold selection or classification are performed.
// Source/tree/whole-model lifetime guards are shared once per observed tick.
class RDK_LIB_TYPE AxoneArborReadout {
public:
    AxoneArborReadout();
    ~AxoneArborReadout();
    AxoneArborReadout(const AxoneArborReadout&)=delete;
    AxoneArborReadout& operator=(const AxoneArborReadout&)=delete;
    void Begin(const AxoneArborBindings&,AxoneArborReadoutRequest);
    bool Observe();
    AxoneArborReadoutResult Finish(const std::string& reason="window_closed");
    bool Running() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
    std::set<std::pair<std::string,std::string>> seenTrials;
};
}
