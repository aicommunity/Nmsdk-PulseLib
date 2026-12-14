#pragma once
#include "../NAxoneTreeChain.h"
#include "../NPulseNeuron.h"
#include <QJsonObject>
#include <string>
#include <vector>

namespace NMSDK::TimeLearner {
struct AxoneTreeDependencyResult {
    bool complete=false,feedForwardSafe=false;
    std::vector<std::string> affectedSections,reasons;
    std::vector<RDK::UEPtr<NPulseNeuron>> affectedReceivers;
    QJsonObject evidence;
};
// Read-only, whole-root discovery at a quiescent scheduler boundary. Receivers
// are discovered from actual properties and native reverse connections, not a
// caller's recipient list. Known copy operations of the tree and carriers are
// included explicitly. A section is conservative: changing a late internode
// also includes users of its earlier taps. Unknown roots/bindings reject the
// audit. This snapshot grants no edit right or certificate; re-audit after graph
// changes. Existing whole-tree training certificates retain their old meaning.
RDK_LIB_TYPE AxoneTreeDependencyResult DiscoverAxoneTreeDependencies(
    RDK::UNet& network,NAxoneTreeChain& tree,
    const std::vector<RDK::UEPtr<RDK::UContainer>>& changedObjects);
}
