#pragma once
#include "AxoneNativeProbe.h"
#include "ModelArchive.h"

namespace NmsdkTools {
// Complete quiescent source/tree/receiver graph and immutable image closure.
// The caller first archives the training report, cancels/removes its trainer,
// and explicitly resets the root. No live graph is reset by this exporter.
// Lineage is an external evidence reference, never a training attestation.
RDK_LIB_TYPE QJsonObject ExportAxoneNetworkArchive(
    const NMSDK::TimeLearner::AxoneNativeProbeBindings&,const QJsonObject& lineage = {});
// Load into the current empty, uninitialized top-level network, at the archived
// frequency. Native image factories must be available. Derived images are
// verified/registered before loading. Dynamics are fresh, not a checkpoint.
// A late error may leave images or part of the NEW owner: discard that owner
// and its import storage before retrying. No live-network replacement or
// rollback, lease restoration, classifier or IsTrained certificate is supplied.
RDK_LIB_TYPE NMSDK::TimeLearner::AxoneNativeProbeBindings ImportAxoneNetworkArchive(
    const QJsonObject&,RDK::UNet& emptyOwner);
}
