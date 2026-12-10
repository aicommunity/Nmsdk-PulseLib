#pragma once
#include "NativeRecognitionContentIdentity.h"
#include <set>

namespace NMSDK::TimeLearner {
inline QString NativeRecognitionReferenceContentId(const QJsonObject& reference) {
    const auto keys=reference.keys();
    if(std::set<QString>(keys.begin(),keys.end())!=std::set<QString>{"kind","schema_version","content_id"} ||
       reference["kind"]!=QJsonValue("nmsdk_recorded_recognition_samples") ||
       reference["schema_version"]!=QJsonValue(2) || !reference["content_id"].isString())
        throw std::invalid_argument("invalid_recognition_content_reference");
    const auto text=reference["content_id"].toString().toLatin1(),bytes=QByteArray::fromHex(text);
    if(text.size()!=64 || bytes.size()!=32 || bytes.toHex()!=text)
        throw std::invalid_argument("invalid_recognition_content_reference");
    return QString::fromLatin1(text);
}
// Job-owned read-only input context; no singleton, roots or output callbacks.
// Bind is given the independently decoded request and exact input metadata.
class NativeRecognitionProofResolver {
public:
    virtual ~NativeRecognitionProofResolver()=default;
    virtual std::shared_ptr<NativeRecognitionRecording> Bind(const QJsonObject& reference,
        const NativeRecognitionTrialRequest& request,const QJsonObject& observation)=0;
    // JSON may normalize signed zero in clocks, pattern and event metadata.
    // A capsule resolver restores their original binary64 representations from
    // its bound raw context. The caller separately verifies unchanged semantic
    // metadata, reader binding and raw content ID. No Calculate or output IO.
    virtual void RestoreRawContext(NativeRecognitionTrialObservation&) {}
};
// Output storage is a separate capability, never required for import.
class NativeRecognitionProofStore {
public:
    virtual ~NativeRecognitionProofStore()=default;
    virtual QJsonObject Store(const NativeRecognitionTrialObservation& observation)=0;
};
inline void CheckNativeRecognitionContent(const NativeRecognitionTrialObservation& observation,
    const QJsonObject& reference) {
    if(NativeRecognitionContentId(observation)!=NativeRecognitionReferenceContentId(reference))
        throw std::invalid_argument("recognition_content_identity_mismatch");
}
}
