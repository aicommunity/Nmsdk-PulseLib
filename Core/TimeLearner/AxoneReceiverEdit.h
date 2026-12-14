#pragma once
#include "NativeModelEditor.h"
#include <functional>

namespace NMSDK::TimeLearner {
struct AxoneReceivingBank {
    std::string membranePath,sourceId;
    RDK::UIPropertyOutput* terminal=nullptr;
};
struct AxoneBankParameters {
    int synapses=1;
    double resistance=86e6;
    bool operator==(const AxoneBankParameters&) const=default;
};
struct AxoneReceiverEditContext {
    RDK::UEPtr<RDK::UNet> network;
    RDK::UEPtr<NPulseNeuron> receiver;
    std::vector<AxoneReceivingBank> banks;
    Normalization normalization=Normalization::SynapseCount;
    int maximumSynapses=128;
    double minimumResistance=8.6e6,maximumResistance=860e6,maximumTerminalAmplitude=1.;
    // The controller must verify its closed edit boundary, live network and
    // actual exclusive leases. This callback must allow its own receiver edit;
    // it must not compare the receiver against the old revision after apply.
    std::function<void()> checkLease;
};
enum class AxoneReceiverEditStatus { Applied,Rejected,Failed };
struct AxoneReceiverEditResult {
    AxoneReceiverEditStatus status=AxoneReceiverEditStatus::Rejected;
    std::string reason;
    bool modelMayHaveChanged=false,rollbackVerified=false,noOp=false;
    QJsonObject beforeIdentity,previewIdentity,afterIdentity,integrationAdmission,rollbackSnapshot;
};
// Read-only physical bank inspection. No Dataset/generator ownership assumption.
RDK_LIB_TYPE std::vector<AxoneBankParameters> ReadAxoneReceivingBanks(const AxoneReceiverEditContext& context);
// Quiescent parameter/bank edit, never Calculate or a root Reset. The last bank
// is fixed. Ns mode supports flat image-owned homogeneous synapses; Rs mode
// retains one synapse per bank. A private native clone and zero-valued unowned
// boundary-port proxies admit the complete candidate before any live write.
// In-place rollback is checked against the complete old identity; catastrophic
// rollback failure is explicit and requires caller recovery before calculation.
RDK_LIB_TYPE AxoneReceiverEditResult ApplyAxoneReceivingBanks(const AxoneReceiverEditContext& context,
    const std::vector<AxoneBankParameters>& candidate,const std::string& expectedReceiverRevision);
}
