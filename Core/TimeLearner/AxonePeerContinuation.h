#pragma once
#include "AxonePrivateMutation.h"
#include "FinalVerification.h"
#include <vector>

namespace NMSDK::TimeLearner {
// Read-only internal boundary data. Callers cannot submit this as an admission.
// References are copied for comparison only; adoption never assigns them back.
struct AxoneTrainingPeerState {
    std::string runId,phase,revision,treeRevision,receiverRevision;
    std::uint64_t session=0;
    unsigned requested=0,actual=0,completed=0,epoch=0,localEpochs=0,rawCompleted=0;
    bool referenceCaptureFinished=false,safe=false,terminal=false;
    bool presentationPrepared=false,presentationOpen=false;
    const void* referencesIdentity=nullptr;
    const void* finalIdentity=nullptr;
    const void* certificateIdentity=nullptr;
    std::string referenceRevision;
    std::vector<CapturedInputReference> referenceInputs;
    std::vector<double> latentTicks;
    bool operator==(const AxoneTrainingPeerState&)const=default;
};
class AxonePrivatePeerWitness;
// No public construction, deserialization or digest-based issuance. The real
// cohort alone validates its closed step and applies every peer transition.
class RDK_LIB_TYPE AxonePrivatePeerWitness final {
public:
    ~AxonePrivatePeerWitness();
    AxonePrivatePeerWitness(const AxonePrivatePeerWitness&)=delete;
    AxonePrivatePeerWitness& operator=(const AxonePrivatePeerWitness&)=delete;
    QJsonObject Report()const;
private:
    friend class AxoneArborTrainingCohort;
    friend class NMSDK::NNeuronAxoneTimeLearner;
    struct Impl;
    struct Update {
        AxoneTrainingPeerState before;
        std::string revision,treeRevision,receiverRevision;
        RDK::UContainer* changedReceiver=nullptr;
    };
    explicit AxonePrivatePeerWitness(std::unique_ptr<Impl>);
    const Update& CheckPeer(const NNeuronAxoneTimeLearner*,const AxoneTrainingPeerState&)const;
    void ConsumePeer(const NNeuronAxoneTimeLearner*)const;
    std::unique_ptr<Impl> implementation;
};
}
