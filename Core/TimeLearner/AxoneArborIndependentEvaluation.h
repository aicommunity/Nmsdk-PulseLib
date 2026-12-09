#pragma once
#include "AxoneArborRecognitionCapture.h"

namespace NMSDK::TimeLearner {
enum class AxoneArborEvaluationPhase { IndependentTest,HistoricalReadout,ColdTargetReplay };
struct AxoneArborEvaluationTrial {
    std::string sampleId;
    std::vector<double> isi;
    std::vector<unsigned> sourceTicks;
    unsigned endTick=0;
};
struct AxoneArborEvaluationRecipient {
    std::string receiverId,targetSampleId,expectedModelSha256;
    double expectedThreshold=0.;
    // The external archive reader verifies this original terminal Cal outcome.
    // A diagnostic outcome never becomes Confirmed merely by running Test.
    std::string calibrationState;
};
struct AxoneArborEvaluationConfig {
    std::string runId,exportManifestSha256,calibrationReportSha256;
    std::string expectedTreeSha256,expectedSourceModelSha256,expectedBindingsSha256;
    unsigned frequency=0,firstOrdinal=0;
    AxoneArborEvaluationPhase phase=AxoneArborEvaluationPhase::IndependentTest;
    // All unique assigned targets, then the phase's exact globally ordered rows.
    std::vector<AxoneArborEvaluationTrial> targets,trials,calibrationFoils;
    std::vector<std::string> testFoilSampleIds;
    std::vector<AxoneArborEvaluationRecipient> recipients;
    std::uint64_t maximumWindowScalars=16000000;
    unsigned maximumWindowEvents=200000;
    AxoneArborRecognitionCapture::Sink onSample;
    std::function<void(const std::string&,unsigned,
        const std::vector<AxoneArborRecognitionRecipient>&)> declareWindow;
    std::function<std::string(const std::string&,unsigned,
        const AxoneArborRecognitionResult&)> storeWindow;
};
struct AxoneArborEvaluationPresentation {
    AxoneArborEvaluationPhase phase=AxoneArborEvaluationPhase::IndependentTest;
    unsigned ordinal=0;
    AxoneArborEvaluationTrial trial;
};
RDK_LIB_TYPE std::string AxoneArborEvaluationPhaseName(AxoneArborEvaluationPhase);
// Test: own target + common independent foils; historical: all original rows;
// cold: this target's row, or an empty primary projection for another target.
// Every physical receiver is nevertheless acquired in every global window.
RDK_LIB_TYPE std::vector<std::vector<unsigned>> ProjectAxoneArborEvaluation(
    const AxoneArborEvaluationConfig&);
RDK_LIB_TYPE std::vector<AxoneArborRecognitionRecipient> DeclareAxoneArborEvaluationRequests(
    const AxoneArborEvaluationConfig&,const AxoneArborEvaluationPresentation&);

// One immutable post-Cal phase. The caller verifies the real export/Cal archive
// and supplies their fingerprints, NEVER a snapshot inferred by this constructor.
// Next -> prepare whole source/quiescent root -> Queue (durable declaration)
// -> Reset WHOLE root -> Begin -> external Calculate/time advance/Observe
// -> Finish (store full joint window, including partial/negative observations).
// No threshold changes, learning, classification or hidden source routing.
// ColdTargetReplay has exactly one row: construct a NEW instance after each
// fresh import, using the SAME externally verified frozen images and thresholds.
class RDK_LIB_TYPE AxoneArborIndependentEvaluation {
public:
    AxoneArborIndependentEvaluation(const AxoneArborBindings&,AxoneArborEvaluationConfig);
    ~AxoneArborIndependentEvaluation();
    std::optional<AxoneArborEvaluationPresentation> Next();
    void Queue();
    void Begin();
    bool Observe();
    AxoneArborRecognitionResult Finish();
    bool Done()const;
    bool Complete()const;
    QJsonObject Report()const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
}
