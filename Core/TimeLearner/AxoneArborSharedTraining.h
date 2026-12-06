#pragma once
#include "AxoneSharedDelayTransaction.h"

namespace NMSDK::TimeLearner {
enum class AxoneSharedSearchMode { RelativePairs, UniformShiftControl };
struct AxoneSharedSearchPath {
    std::string treeRelativePath;
    unsigned minimumTicks=1,maximumTicks=1000000;
};
struct AxoneArborSharedTrainingConfig {
    std::string runId;
    AxoneSharedSearchMode mode=AxoneSharedSearchMode::RelativePairs;
    std::vector<AxoneSharedSearchPath> paths;
    std::vector<unsigned> stepTicks;
    // Frozen calibration matrix and all-recipient criteria. Edits and runId
    // are supplied by the search. Independent Test must never be passed here.
    AxoneSharedDelayConfig calibration;
    unsigned maximumCandidates=64,maximumCommits=16;
    std::uint64_t maximumTotalSamples=4000000;
    // Required external journal of EVERY full transaction, including failures.
    // Read-only. Failure after a commit stops with RecoveryRequired; it cannot
    // retroactively roll back an already closed transaction.
    std::function<void(unsigned,const QJsonObject&)> onAttempt;
};
// Managed, bounded first-improvement search of phenomenological DelayTime.
// RelativePairs transfers ticks between two shared paths, preserving their sum;
// UniformShiftControl shifts every declared path equally and is a separate
// timing control. Neither mode changes physical Ns/Rs or claims local STDP.
//
// Start requires an explicitly reset working root at time zero. All private
// training sessions/helpers must already be closed. Step evaluates one complete
// baseline/candidate calibration pair in the existing private sandbox and uses
// the SINGLE AxoneDelayAuthority through AxoneSharedDelayTransaction. Commit
// requires no lost correct receiver/trial and at least one newly correct pair.
// After each commit search restarts in the same declared deterministic order.
// Full worst-case sample cost is reserved before each attempt, never refunded
// or reset after rejection/commit. The working root is never calculated/reset.
//
// Finished means only that this bounded search ended. Fresh live all-recipient
// readout, independent Cal/Test and classification are mandatory external work.
class RDK_LIB_TYPE AxoneArborSharedTraining {
public:
    AxoneArborSharedTraining(RDK::UContainer* permissionOwner,const AxoneArborBindings&,
        AxoneArborSharedTrainingConfig);
    ~AxoneArborSharedTraining();
    AxoneArborSharedTraining(const AxoneArborSharedTraining&)=delete;
    AxoneArborSharedTraining& operator=(const AxoneArborSharedTraining&)=delete;
    void Start();
    bool Step(); // false when no further physical attempt is available.
    void Stop(const std::string& reason);
    bool Finished()const;
    bool Failed()const;
    bool RecoveryRequired()const;
    QJsonObject Report()const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
