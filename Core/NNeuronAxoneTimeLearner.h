#pragma once
#include "../../../Rdk/Deploy/Include/rdk.h"
#include <QJsonObject>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace NMSDK {

struct AxoneLearnerSample {
    unsigned tick=0;
    double time=0.,source=0.,receiverDecisionPotential=0.;
    std::vector<double> terminalOutputs,somaPotentials;
};

// Network-owned source/tree/receiver; this component owns controller state
// only. Version 1 is a managed terminal-onset diagnostic. It does not claim
// complete neuronal training or amplitude normalization (IsTrained=false).
// The coordinator resets/advances the root model between presentations.
class RDK_LIB_TYPE NNeuronAxoneTimeLearner:public RDK::UNet {
public:
    RDK::UProperty<int,NNeuronAxoneTimeLearner,RDK::ptPubParameter> ControllerVersion;
    RDK::UProperty<std::string,NNeuronAxoneTimeLearner,RDK::ptPubParameter> SourcePath,TreePath,ReceiverPath,PathBindings;
    RDK::UProperty<int,NNeuronAxoneTimeLearner,RDK::ptPubParameter> MaximumPresentations;
    RDK::UProperty<double,NNeuronAxoneTimeLearner,RDK::ptPubParameter> MaximumInternodeDelay,AlignmentTolerance;
    RDK::UProperty<std::string,NNeuronAxoneTimeLearner,RDK::ptPubState> State,FailureReason;
    RDK::UProperty<int,NNeuronAxoneTimeLearner,RDK::ptPubState> RequestedPresentations,ActualPresentations,CompletedObservations;
    RDK::UProperty<bool,NNeuronAxoneTimeLearner,RDK::ptPubState> TerminalAlignmentVerified;

    NNeuronAxoneTimeLearner();
    ~NNeuronAxoneTimeLearner() override;
    NNeuronAxoneTimeLearner* New(void) override;
    bool CheckComponentType(RDK::UEPtr<RDK::UContainer> component) const override;
    void Free(void) override;

    void BeginSession(const std::string& runId);
    void BeginPresentation(const std::vector<unsigned>& expectedSourceTicks,unsigned endTick,bool jointVerification=false);
    QJsonObject FinishPresentation();
    bool CommitProposedDelays();
    void CancelSession(const std::string& reason);
    void SetSampleSink(std::function<void(const AxoneLearnerSample&)> sink);
    QJsonObject LastPresentation() const;
    bool HasVerifiedTerminalAlignment() const;
    bool IsTrained() const {return false;}

protected:
    bool ADefault(void) override;
    bool ABuild(void) override;
    bool AReset(void) override;
    bool ACalculate(void) override;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
    void PublishState();
};
}
