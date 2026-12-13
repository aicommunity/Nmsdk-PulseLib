#pragma once
#include "AxoneArborRecognitionCapture.h"
#include <QString>

namespace NMSDK::TimeLearner {
struct AxoneArborObservationStoreLimits {
    std::uint64_t maximumJsonBytes=128ull*1024*1024;
    std::uint64_t maximumWindowBytes=512ull*1024*1024;
    std::uint64_t maximumStoreBytes=32ull*1024*1024*1024;
    unsigned maximumWindows=1024,maximumFiles=50000;
};
// One writer, a fresh caller-owned absolute directory, immutable windows.
// Individual JSON files are losslessly qCompress-encoded. A reference is the
// SHA256 of the closed window manifest, independent of the store's location.
// Expected requests MUST be declared before Queue/Calculate from the design.
// No model calls/edits, inferred spikes, calibration or classification here.
class RDK_LIB_TYPE AxoneArborObservationStore {
public:
    explicit AxoneArborObservationStore(QString root,AxoneArborObservationStoreLimits={});
    ~AxoneArborObservationStore();
    AxoneArborObservationStore(const AxoneArborObservationStore&)=delete;
    AxoneArborObservationStore& operator=(const AxoneArborObservationStore&)=delete;
    void DeclareWindow(const std::string& phase,unsigned ordinal,
        const std::vector<AxoneArborRecognitionRecipient>& independentlyExpected);
    std::string StoreWindow(const std::string& phase,unsigned ordinal,const AxoneArborRecognitionResult&);
    NativeRecognitionTrialObservation LoadObservation(const std::string& reference,const std::string& receiver)const;
    // Cold read: expected comes from the independently declared design, never
    // from the stored observation. Invalid/partial raw JSON remains on disk,
    // but deliberately cannot enter this strict calibration-proof path.
    static NativeRecognitionTrialObservation ReadObservation(const QString& root,const std::string& reference,
        const std::string& receiver,const NativeRecognitionTrialRequest& independentlyExpected,
        AxoneArborObservationStoreLimits={});
    // Full file roster/hash audit, separate from loading one primary row.
    static QJsonObject AuditWindow(const QString& root,const std::string& reference,AxoneArborObservationStoreLimits={});
    QJsonObject Report()const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
