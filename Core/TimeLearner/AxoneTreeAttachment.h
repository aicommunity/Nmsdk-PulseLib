#pragma once
#include "../NAxoneTreeChain.h"
#include "ModelIdentity.h"
#include <QJsonObject>
#include <functional>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace NMSDK::TimeLearner {
struct AxoneAttachmentProfile {
    std::string membraneClass,ltZoneClass,positiveGeneratorClass;
};
struct AxoneTreeAttachmentRequest {
    std::string proposedTopology;
    std::map<std::string,AxoneAttachmentProfile> newSectionProfiles;
    NmsdkTools::ModelBoundarySources boundarySources;
    unsigned maximumNewSections=16,maximumNewNodes=4096;
    std::uint64_t maximumNewDelaySamples=1048576;
};
enum class AxoneTreeAttachmentStatus { Rejected,Prepared,Applied,RolledBack,Inconsistent };
struct AxoneTreeAttachmentResult {
    AxoneTreeAttachmentStatus status=AxoneTreeAttachmentStatus::Rejected;
    std::string reason;
    bool treeIdentityRevoked=false,rollbackVerified=false;
    std::vector<std::string> addedSections;
    QJsonObject beforeIdentity,afterIdentity;
    QJsonObject beforeNetworkIdentity,afterNetworkIdentity;
};

// Append at a closed presentation boundary, on the single native scheduler
// thread. No Calculate or model-time advance is performed. Old section growth,
// reparenting and parameter edits are deliberately separate transactions.
// Native Build resets tree dynamics; this is not a continuous-state checkpoint.
// A receiver/network coordinator may wire NEW terminal outputs in approve.
// It owns rollback of those external participants before returning false/throwing.
// Old outputs may gain only the declared old-parent -> new-root connections.
// An unsuccessful physical rollback persistently blocks calculation until an
// explicit factory Default/discard. Equal XML never revives the old authority.
class RDK_LIB_TYPE AxoneTreeAttachment {
public:
    static AxoneTreeAttachmentResult Append(NAxoneTreeChain& tree,
        const AxoneTreeAttachmentRequest& request,
        std::function<bool(const AxoneTreeAttachmentResult&)> approve={});
};
}
