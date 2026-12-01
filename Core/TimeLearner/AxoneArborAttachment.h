#pragma once
#include "AxoneArborArchive.h"
#include <functional>
#include <cstddef>

namespace NMSDK::TimeLearner {
struct AxoneArborAttachmentConfig {
    std::string runId,prefix,parentSection,receiverName,receiverId;
    unsigned attachSegment=0;
    QJsonObject preparedArchive; // One passive, prepared receiver and its complete tree.
    // Must durably record complete before/after archives outside the repository.
    // Callbacks are read-only and use the same scheduler thread.
    std::function<void(const std::string&,const QJsonObject&)> onArchive;
    std::function<void(std::size_t)> onSectionInstalled;
    std::function<void()> onInstalledAudit;
};
struct AxoneArborAttachmentResult {
    bool attached=false,physicalRollbackVerified=false,recoveryRequired=false;
    AxoneArborBindings bindings;
    QJsonObject report;
};
// Rest-boundary structural attachment, without live calculations or Reset.
// Copies prepared physical carriers and one neuron, attaches the new root to
// an actual existing SegmentN, and preserves every existing object/parameter.
// No old training/calibration certificate is transferred. Source waveform,
// upstream conduction and all recipients require fresh joint verification.
class RDK_LIB_TYPE AxoneArborAttachment {
public:
    static AxoneArborAttachmentResult Apply(const AxoneArborBindings&,const AxoneArborAttachmentConfig&);
};
}
