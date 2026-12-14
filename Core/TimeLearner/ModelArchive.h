#pragma once
#include "ModelIdentity.h"
#include <QJsonArray>
#include <stdexcept>
#include <map>
#include <optional>

namespace NmsdkTools {
// Immutable storage image dependency closure for an initialized physical model.
// Uses the same native image snapshots as ExportModelArchive, without exporting
// dynamic model state or modifying a shared prototype.
RDK_LIB_TYPE QJsonArray CaptureModelImageDefinitions(RDK::UEPtr<RDK::UContainer> model,
    const ModelBoundarySources& boundarySources = {},const std::vector<std::string>& additionalImageRoots = {});
// Validate the closed native definitions and hash their parameter/graph
// semantics. Incidental XML formatting and temporary root names are excluded.
RDK_LIB_TYPE QString ModelImageDefinitionsFingerprint(const QJsonArray& definitions);
// Compare two complete archive representations without changing either one.
// Verify original archive/snapshot digests and identities, then compare every
// XML token through Rdk's portable scalar-type spelling contract. Private
// NPMembraneBio class definitions additionally canonicalize a disconnected
// neutral 1x1-zero feedback cache to an empty cache; graph state stays exact.
// Does not import a graph or attest a training result.
RDK_LIB_TYPE bool SamePortableModelArchive(const QJsonObject& first,const QJsonObject& second);
// Same-storage native Save/Load construction for a speculative boundary edit.
// Preserves the physical graph/ports and initializes fresh dynamics. This is
// neither Alloc/Copy nor a dynamic checkpoint or a training-result certificate.
RDK_LIB_TYPE RDK::UEPtr<RDK::UContainer> ClonePhysicalGraphForEdit(
    RDK::UEPtr<RDK::UContainer> model,const ModelBoundarySources& boundarySources = {});
// Same-storage immutable edit snapshot. Unlike ModelArchive this does not
// publish an image closure or claim a training result. Callers own context and
// boundary ports; loading initializes fresh native dynamics, not a checkpoint.
RDK_LIB_TYPE QJsonObject ExportPhysicalGraphForEdit(
    RDK::UEPtr<RDK::UContainer> model,const ModelBoundarySources& boundarySources = {});
RDK_LIB_TYPE RDK::UEPtr<RDK::UContainer> ImportPhysicalGraphForEdit(
    const QJsonObject& snapshot,RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment,const ModelBoundarySources& boundarySources = {});
// Axonal counterpart through the SAME native XML/identity implementation.
// Only NAxoneTreeChain roots are accepted. Images must already be registered
// and the entire imported graph must match their effective parameters.
// The returned tree has fresh dynamics and no owner. Outgoing receiver links,
// controller history and training certificates are outside this snapshot;
// this operation does not replace or commit any network-owned subtree.
RDK_LIB_TYPE QJsonObject ExportAxoneTreeSnapshot(
    RDK::UEPtr<RDK::UContainer> tree,const ModelBoundarySources& boundarySources = {});
RDK_LIB_TYPE RDK::UEPtr<RDK::UContainer> ImportAxoneTreeSnapshot(
    const QJsonObject& snapshot,RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment,const ModelBoundarySources& boundarySources = {});
// Copy an actual prepared carrier, including heterogeneous child parameters.
// The fresh unowned copy has ONLY its root Input detached through native APIs.
// No Default, ownership transfer, live-source Reset or training attestation.
RDK_LIB_TYPE RDK::UEPtr<RDK::UContainer> CloneDetachedAxoneSection(
    RDK::UEPtr<RDK::UContainer> section);
// Exact physical carrier identity except the explicitly replaceable root Input.
// All other external bindings are rejected, not removed from the comparison.
RDK_LIB_TYPE QJsonObject AxoneSectionAttachmentProfile(RDK::UEPtr<RDK::UContainer> section);
// Private native import through already registered derived images. Only exact
// class substitutions and the optional uniform FeedbackGain may differ from
// the complete source identity. Gain is inherited from each replacement image,
// not assigned to live components. Does not modify/replace the source model,
// register images, preserve a certificate, or resume controller history.
RDK_LIB_TYPE RDK::UEPtr<RDK::UContainer> ImportFeedbackProfileGraphForEdit(
    const QJsonObject& snapshot,RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment,const std::map<std::string,std::string>& classRenames,
    std::optional<double> feedbackGain = {},const ModelBoundarySources& boundarySources = {});
class RDK_LIB_TYPE ModelArchiveError : public std::runtime_error
{
public:
    const std::string code;
    ModelArchiveError(const std::string& reason, const std::string& detail)
        : std::runtime_error(reason + ": " + detail), code(reason) {}
};

// Complete native physical graph plus immutable image dependency closure.
// Version 1 is closed; version 2 requires explicitly named external stimulus
// outputs. Source owners must be initialized/ready before native connection.
// metadata declares implementation_id, state_kind, training, calibration and
// conversion. This is not a physical/controller mid-probe checkpoint.
RDK_LIB_TYPE QJsonObject ExportModelArchive(RDK::UEPtr<RDK::UContainer> model, const QJsonObject& metadata,
                               const ModelBoundarySources& boundarySources = {},const std::vector<std::string>& additionalImageRoots = {});
// Validate/register the complete immutable dependency closure before creating
// caller-owned stimulus sources. Does not instantiate the archived neuron.
RDK_LIB_TYPE void PrepareModelArchive(const QJsonObject& archive,RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment,const QString& implementationId);
// Auxiliary closed DatasetMatrix graph, used only inside a complete learned
// state package whose neuron archive supplies its immutable image closure.
RDK_LIB_TYPE QJsonObject ExportDatasetSnapshot(RDK::UEPtr<RDK::UContainer> dataset);
RDK_LIB_TYPE RDK::UEPtr<RDK::UContainer> ImportDatasetSnapshot(const QJsonObject& snapshot,
    RDK::UEPtr<RDK::UStorage> storage,RDK::UEPtr<RDK::UEnvironment> environment);

// Returns a newly acquired model only after native Load/Init and full identity
// verification. Caller owns the instance and must Free/ReturnObject it.
// Existing shared images are verified, never replaced. On failure, newly
// registered unused images may remain; discard that import storage before retry.
// Before returning a port-bound model or its sources, disconnect it through
// native UNet::BreakLinks; the live source pointers are caller-owned.
RDK_LIB_TYPE RDK::UEPtr<RDK::UContainer> ImportModelArchive(
    const QJsonObject& archive, RDK::UEPtr<RDK::UStorage> storage,
    RDK::UEPtr<RDK::UEnvironment> environment, const QString& implementationId,
    const ModelBoundarySources& boundarySources = {});
}
