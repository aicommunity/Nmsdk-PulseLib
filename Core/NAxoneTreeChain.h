// Composite axon tree. See Docs/Components/NAxoneTreeChain.md.
#ifndef NAXONE_TREE_CHAIN_H
#define NAXONE_TREE_CHAIN_H

#include "NAxoneChain.h"
#include "NAxoneChainAndDelay.h"
#include <map>
#include <string>
#include <vector>

namespace NMSDK {
namespace TimeLearner { class AxoneArborAttachment; }

struct AxoneTreeSection {
    std::string id, parent, carrier;
    int segments = 1;
    int attachSegment = 0;
    double internodeDelay = .001;
};

struct AxoneTreeTopology {
    std::vector<AxoneTreeSection> sections; // Parent before children.
    std::map<std::string, std::string> ports; // Stable port ID -> section ID.
    std::string outputPort;
};

/// Network-owned tree of existing chain components. No additional regeneration.
class RDK_LIB_TYPE NAxoneTreeChain : public NAxoneCommon {
public:
    UProperty<std::string, NAxoneTreeChain, ptPubParameter> Topology;

    NAxoneTreeChain();
    virtual NAxoneTreeChain* New(void) override;
    virtual bool CheckComponentType(UEPtr<UContainer> component) const override;
    virtual void Init(void) override;
    virtual bool Build(void) override;
    virtual void Free(void) override;
    virtual bool Calculate(void) override;

    // Throws on malformed/ambiguous topology, before changing a native graph.
    static AxoneTreeTopology ParseTopology(const std::string& json);
    // Version 1 permits additions and growth, not deletion or live reparenting.
    static void ValidateExtension(const AxoneTreeTopology& previous,
                                  const AxoneTreeTopology& proposed);
    UEPtr<NAxoneCommon> GetPortComponent(const std::string& port) const;
    std::string ResolvePortPath(const std::string& port) const;

protected:
    bool SetTopology(const std::string& value);
    virtual bool ADefault(void) override;
    virtual bool ABuild(void) override;
    virtual bool AReset(void) override;
    virtual bool ACalculate(void) override;
    virtual void UpdateComputationOrder(void) override;

private:
    friend class TimeLearner::AxoneArborAttachment;
    // Only the attachment coordinator may undo its exact append. Ordinary
    // Topology assignments keep the existing extension-only contract.
    void RollbackAttachmentTopology(const std::string& expected,const std::string& previous);
    AxoneTreeTopology active;
    bool building = false;
    bool releasing = false;
    bool restoringAttachment = false;
    bool attachmentEditing = false;
};

} // namespace NMSDK
#endif
