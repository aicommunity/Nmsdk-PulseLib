#pragma once
#include "../../../Rdk/Deploy/Include/rdk.h"
#include <QJsonObject>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "TimeLearner/AxoneManagedTraining.h"
#include "TimeLearner/AxoneLocalTraining.h"
#include "TimeLearner/AxonePrivateMutation.h"

#include "TimeLearner/AutonomousShortPacket.h"
#include "TimeLearner/PacketController.h"

namespace NMSDK {

struct AxoneLearnerSample {
    unsigned tick=0;
    double time=0.,source=0.,receiverDecisionPotential=0.;
    std::vector<double> terminalOutputs,somaPotentials;
};

// Network-owned source/tree/receiver; this component owns controller state
// only. Version 1 is a terminal-onset diagnostic. Version 2 delegates complete
// packet measurements, parameter search and fresh verification to the managed
// session, using the SAME private terminal-delay authority as version 1.
// Version 3 adds locally driven physical feedback through that same authority.
// The coordinator resets/advances the root model between presentations.
class RDK_LIB_TYPE NNeuronAxoneTimeLearner:public RDK::UNet {
public:
    // Explicit 20 kHz profile. Existing controllers keep their original defaults.
    TimeLearner::PacketProperties<NNeuronAxoneTimeLearner> packet{this};
    RDK::UProperty<bool,NNeuronAxoneTimeLearner,::ptPubParameter> IsNeedToTrain{"IsNeedToTrain",this};
    RDK::UProperty<RDK::MDMatrix<double>,NNeuronAxoneTimeLearner,::ptOutput | ::ptPubState> Output{"Output",this};
    static TimeLearner::ShortPacket::Axon TrainShortPacket(TimeLearner::ShortPacket::Packet target,bool recover=false) {
        return TimeLearner::ShortPacket::trainAxon(target,recover);
    }

    RDK::UProperty<int,NNeuronAxoneTimeLearner,::ptPubParameter> ControllerVersion;
    RDK::UProperty<std::string,NNeuronAxoneTimeLearner,::ptPubParameter> SourcePath,TreePath,ReceiverPath,PathBindings;
    RDK::UProperty<int,NNeuronAxoneTimeLearner,::ptPubParameter> MaximumPresentations;
    RDK::UProperty<double,NNeuronAxoneTimeLearner,::ptPubParameter> MaximumInternodeDelay,AlignmentTolerance;
    RDK::UProperty<std::string,NNeuronAxoneTimeLearner,::ptPubState> State,FailureReason;
    RDK::UProperty<int,NNeuronAxoneTimeLearner,::ptPubState> RequestedPresentations,ActualPresentations,CompletedObservations;
    RDK::UProperty<bool,NNeuronAxoneTimeLearner,::ptPubState> TerminalAlignmentVerified;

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
    void BeginManagedTraining(const std::string& runId,TimeLearner::AxoneManagedTrainingConfig configuration);
    std::optional<TimeLearner::AxoneManagedPresentation> NextManagedPresentation();
    void BeginManagedPresentation();
    TimeLearner::AxoneNativeProbeResult FinishManagedPresentation();
    QJsonObject ManagedTrainingReport() const;
    void BeginLocalTraining(const std::string& runId,const TimeLearner::AxoneLocalFeedbackBindings&,
        TimeLearner::AxoneLocalTrainingConfig configuration);
    std::optional<TimeLearner::AxoneLocalPresentation> NextLocalPresentation();
    void BeginLocalPresentation();
    TimeLearner::AxoneNativeProbeResult FinishLocalPresentation();
    QJsonObject LocalTrainingReport() const;
    bool IsTrained() const;
    bool IsPresentationOpen() const;
    // Historical, immutable receipts from this actual session. A receipt is
    // not a peer-rebase capability and cannot be deserialized from its report.
    std::vector<std::shared_ptr<const TimeLearner::AxonePrivateMutationReceipt>> PrivateMutationReceipts() const;
    bool IsPrivateMutationOpen() const;
    bool PrivateMutationRecoveryRequired() const;

protected:
    bool ADefault(void) override;
    bool ABuild(void) override;
    bool AReset(void) override;
    bool ACalculate(void) override;
private:
    friend class TimeLearner::AxoneArborTrainingCohort;
    TimeLearner::AxoneTrainingPeerState PeerState(bool checkCurrent)const;
    void AdoptPrivatePeer(const TimeLearner::AxonePrivatePeerWitness&);
    struct Impl;
    std::unique_ptr<Impl> implementation;
    std::uint64_t privateMutationSessionSerial=0;
    std::shared_ptr<TimeLearner::AxonePrivateMutationReceipt> BeginPrivateMutation(bool receivingBanks);
    void PublishPrivateMutation(const std::shared_ptr<TimeLearner::AxonePrivateMutationReceipt>&,
        std::string afterTree,std::string afterReceiver);
    void PublishState();
};
}
