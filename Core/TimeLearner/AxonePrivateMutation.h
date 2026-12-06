#pragma once
#include "../../../../Rdk/Deploy/Include/rdk.h"
#include <QJsonObject>
#include <cstdint>
#include <memory>
#include <string>

namespace NMSDK {
class NNeuronAxoneTimeLearner;
namespace TimeLearner {
class AxoneArborTrainingCohort;
// A live controller issues this only after its existing leased transaction
// succeeds at a closed presentation boundary. There is no JSON constructor,
// callback or caller-supplied digest that can issue an equivalent receipt.
// It records a private transaction, NOT permission to refresh another learner,
// transfer a certificate, accept a shared edit, or attest a Native execution.
// Peer adoption still requires the cohort's complete retained-context check.
class RDK_LIB_TYPE AxonePrivateMutationReceipt final {
public:
    AxonePrivateMutationReceipt(const AxonePrivateMutationReceipt&)=delete;
    AxonePrivateMutationReceipt& operator=(const AxonePrivateMutationReceipt&)=delete;
    ~AxonePrivateMutationReceipt()=default;
    QJsonObject Report() const;
private:
    friend class NMSDK::NNeuronAxoneTimeLearner;
    friend class AxoneArborTrainingCohort;
    enum class Kind { TerminalDelays, ReceivingBanks };
    AxonePrivateMutationReceipt(Kind,const NNeuronAxoneTimeLearner*,const RDK::UNet*,
        RDK::UModuleIdentityObservation,RDK::UModuleIdentityObservation,
        std::uint64_t,std::uint64_t,std::uint64_t,unsigned,int,std::string,std::string,std::string);
    Kind kind_;
    const NNeuronAxoneTimeLearner* producer_=nullptr;
    const RDK::UNet* network_=nullptr;
    RDK::UModuleIdentityObservation producerIdentity_,networkIdentity_;
    std::uint64_t session_=0,ordinal_=0,clock_=0;
    unsigned frequency_=0;
    int controllerVersion_=0;
    std::string runId_,beforeTree_,beforeReceiver_,afterTree_,afterReceiver_;
    bool committed_=false;
};
}
}
