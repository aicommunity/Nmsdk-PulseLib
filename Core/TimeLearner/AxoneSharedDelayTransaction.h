#pragma once
#include "AxoneArborReadout.h"
#include "NativeCalibrationCriterion.h"
#include "NativeRecognitionTrial.h"

namespace NMSDK::TimeLearner {
struct AxoneSharedDelayEdit {
    std::string treeRelativePath;
    double delaySeconds=0.;
};
struct AxoneSharedDelayTrial {
    std::string id,split="calibration";
    std::vector<double> isi;
    std::vector<unsigned> sourceTicks;
    unsigned endTick=0;
};
struct AxoneSharedDelayCriterion {
    std::string receiverId,targetPatternHash;
    CalibrationResponseWindow response;
};
struct AxoneSharedDelayConfig {
    std::string runId;
    std::vector<AxoneSharedDelayEdit> edits;
    std::vector<AxoneSharedDelayTrial> trials;
    std::vector<AxoneSharedDelayCriterion> criteria; // Every actual receiver, in binding order.
    unsigned maximumSamples=200001,maximumRecordedEvents=200000;
    std::uint64_t maximumWindowScalars=16000000,maximumTotalSamples=4000000;
    // Nonregression is per receiver AND per trial, not only pooled accuracy.
    // Imperfect baselines remain useful diagnostic data unless strict is requested.
    bool requireCorrectBaseline=false,requireAnyImprovement=false;
    // Read-only sinks, same scheduler thread. A sink failure rejects the edit.
    // No model edits, calculations or clock changes may be made by a sink.
    std::function<void(const std::string& phase,const std::string& trial,
        const AxoneArborSample&,const std::vector<NativeRecognitionTrialSample>&)> onSample;
    std::function<void(const std::string& phase,const std::string& trial,
        const AxoneArborReadoutResult&,const std::vector<NativeRecognitionTrialObservation>&)> onWindow;
    // Audit actual live writes. A logging failure triggers physical rollback.
    std::function<void(std::size_t,const AxoneSharedDelayEdit&)> onCommitEdit;
};
// Exclusive, bounded delay-parameter transaction at an explicit rest boundary.
// Both complete calibration matrices run in a private physical model. All real
// recipients are checked from native spike histories with frozen thresholds.
// The working root is never calculated, reset, rebuilt or replaced here.
// Commit changes only the leased DelayTime parameters and their delay buffers.
// A failed commit restores physical parameters; this is not a dynamic checkpoint,
// structural attachment transaction, training certificate or independent Test.
class RDK_LIB_TYPE AxoneSharedDelayTransaction {
public:
    explicit AxoneSharedDelayTransaction(RDK::UContainer* permissionOwner);
    ~AxoneSharedDelayTransaction();
    AxoneSharedDelayTransaction(const AxoneSharedDelayTransaction&)=delete;
    AxoneSharedDelayTransaction& operator=(const AxoneSharedDelayTransaction&)=delete;
    bool Evaluate(const AxoneArborBindings&,AxoneSharedDelayConfig);
    bool ReadyToCommit() const;
    bool Commit();
    bool Cancel(const std::string& reason="external_cancel");
    QJsonObject Report() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
