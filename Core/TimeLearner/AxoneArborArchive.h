#pragma once
#include "AxoneNativeProbe.h"
#include "ModelArchive.h"

namespace NMSDK::TimeLearner {
struct AxoneArborReceiverBinding {
    std::string id;
    RDK::UEPtr<NPulseNeuron> receiver;
    std::vector<AxoneNativePath> paths;
    // UEPtr's legacy assignment takes a non-const reference. Keep this value
    // type const-copyable without changing ownership or the legacy pointer API.
    AxoneArborReceiverBinding& operator=(const AxoneArborReceiverBinding& other){
        id=other.id;receiver=other.receiver.Get();paths=other.paths;return *this;
    }
};
struct AxoneArborBindings {
    RDK::UEPtr<RDK::UNet> network;
    RDK::UEPtr<NDatasetMatrix> dataset;
    RDK::UEPtr<NAxoneTreeChain> tree;
    // Must enumerate every actual receiver, in native scheduler order.
    std::vector<AxoneArborReceiverBinding> receivers;
    AxoneArborBindings& operator=(const AxoneArborBindings& other){
        network=other.network.Get();dataset=other.dataset.Get();tree=other.tree.Get();receivers=other.receivers;return *this;
    }
};
}
namespace NmsdkTools {
// Read-only promotion of an existing passive single-recipient network. Keeps
// every object, connection, parameter and clock; requires an explicit caller
// Reset and rejects an omitted receiver or controller. The identifier names
// this receiver in joint observations, not a training/classifier certificate.
RDK_LIB_TYPE NMSDK::TimeLearner::AxoneArborBindings BindSingleReceiverAxoneArbor(
    const NMSDK::TimeLearner::AxoneNativeProbeBindings&,const std::string& receiverId);
// Read-only closed binding/source/scheduler validation at an explicit Reset.
// No archive, image registration, model reset or calculation is performed.
RDK_LIB_TYPE QJsonObject InspectAxoneArborBindings(
    const NMSDK::TimeLearner::AxoneArborBindings&);
// Whole passive root: one ordinary dataset, one axon tree and 1..16 receivers.
// Export follows an explicit caller Reset; it does not reset or calculate the
// live source. Native rest normalization and image closure match the existing
// single-receiver archive. No controller, classifier/training attestation or
// mid-packet dynamics are transferred. Arbitrary omitted roots are rejected.
RDK_LIB_TYPE QJsonObject ExportAxoneArborArchive(
    const NMSDK::TimeLearner::AxoneArborBindings&,const QJsonObject& lineage={});
// Load into a fresh, empty current root at the archived clock. A late failure
// can leave a partial NEW owner; discard it. Never call this on a live root as
// rollback. Physical parameter rollback and dynamic restoration are separate.
RDK_LIB_TYPE NMSDK::TimeLearner::AxoneArborBindings ImportAxoneArborArchive(
    const QJsonObject&,RDK::UNet& emptyOwner);
}
