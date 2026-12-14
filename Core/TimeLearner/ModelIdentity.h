#pragma once
#include <QJsonObject>
#include <rdk.h>
#include <memory>
#include <functional>
#include "ModelBoundary.h"

namespace NMSDK { class NPulseGeneratorTransit; }

namespace NmsdkTools {
// Version-1 length-framed UTF8/binary64 encoding shared by identity and archive.
// Streams canonical bytes into SHA256 without retaining a document-sized
// canonical byte buffer. Encoding and existing archive/model hashes are unchanged.
RDK_LIB_TYPE QString CanonicalModelDataSha256(const QJsonValue& data);
// Replace one explicit empty top-level array with exactly count streamed
// elements. Produces the same canonical hash as the materialized document.
RDK_LIB_TYPE QString CanonicalModelDataArraySha256(const QJsonObject& data,const QString& key,
    std::size_t count,const std::function<QJsonValue()>& next);
// Read-only semantic identity of a complete, ready graph. Version 1 is closed;
// version 2 records explicitly declared external matrix-double stimulus ports.
// Dynamic state, names/IDs of the root and presentation/diagnostic settings are
// excluded. Unsupported parameter types, unused ports or undeclared bindings invalidate it.
// The code/runtime identity and controller certificate remain separate records.
RDK_LIB_TYPE QJsonObject IdentifyModel(RDK::UEPtr<RDK::UContainer> model,
                         const ModelBoundarySources& boundarySources = {});
// Process-local read-only accelerator for the SAME semantic identity. Every
// Read checks actual typed parameters, bindings, named membership, child order,
// aliases, frequency, lifecycle and native caches. A change or forceFull uses
// IdentifyModel; no own-edit counter or rounded textual value is trusted.
// Callers must supply a live root and live declared ports, as for IdentifyModel.
// Single scheduler thread only; not a checkpoint and not a dynamic-state hash.
class RDK_LIB_TYPE ModelRevisionObserver {
public:
    ModelRevisionObserver();
    ~ModelRevisionObserver();
    ModelRevisionObserver(const ModelRevisionObserver&)=delete;
    ModelRevisionObserver& operator=(const ModelRevisionObserver&)=delete;
    QString Read(RDK::UEPtr<RDK::UContainer> model,const ModelBoundarySources& ports={},bool forceFull=false);
    void Clear();
    std::size_t FullReads() const;
    std::size_t CacheHits() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
// A frozen, childless ordinary source used by NDatasetBase one-shot playback.
// Every check reads actual typed values and property/binding membership. Only
// Frequency/Delay VALUES and source Reset generation may vary; callers must
// check those values against the live dataset state. Their bindings are frozen.
// Unlike semantic model identity, presentation/diagnostic parameters are also
// frozen. This is not a hash or a change counter. Single scheduler thread only.
// A source/owner use identity change requires fresh Capture; Reset alone does not.
class RDK_LIB_TYPE OneShotPulseSourceGuard {
public:
    OneShotPulseSourceGuard();
    ~OneShotPulseSourceGuard();
    OneShotPulseSourceGuard(const OneShotPulseSourceGuard&)=delete;
    OneShotPulseSourceGuard& operator=(const OneShotPulseSourceGuard&)=delete;
    void Capture(NMSDK::NPulseGeneratorTransit* source);
    bool Unchanged(NMSDK::NPulseGeneratorTransit* source) const;
    void Clear();
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
// Validate the archived identity itself, then compare against an independently
// captured native model. Never trust a stored hash without checking its data.
RDK_LIB_TYPE QJsonObject VerifyModelIdentity(const QJsonObject& expected, RDK::UEPtr<RDK::UContainer> model,
                               const ModelBoundarySources& boundarySources = {});
}
