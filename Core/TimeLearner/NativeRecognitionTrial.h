#pragma once
#include "NativeProbe.h"
#include "../NPulseLTZoneCommon.h"
#include "ModelIdentity.h"
#include <QJsonObject>
#include <memory>
#include <stdexcept>

namespace NMSDK::TimeLearner {
enum class RecognitionResetPolicy { PerTrial, PreserveNeuronDynamics };
struct NativeRecognitionRecording;

enum class RecognitionSomaLayout { LearnerTopology, FullPhysicalReceiver };
struct NativeRecognitionTrialRequest {
    std::string runId,trialId,sampleId,label,patternHash;
    MDMatrix<double> pattern;
    double duration=0.;
    RecognitionResetPolicy resetPolicy=RecognitionResetPolicy::PerTrial;
    std::size_t maximumSamples=1000000;
    // Opt-in schema 2: the actual LTZone decision potential, not soma amplitude
    // or spike output reconstructed as an analogue measurement.
    bool recordThresholdPotential=false;
    // Ephemeral output adapter; excluded from physical request serialization.
    std::shared_ptr<NativeRecognitionRecording> recording;

    // Explicit schema 3: pulse count and physical receiving-channel count
    // are independent. The executor verifies every declared SomaN belongs
    // to the receiver, in order; no bank is disconnected or substituted.
    // Existing learner trials keep their original topology/count contract.
    RecognitionSomaLayout somaLayout=RecognitionSomaLayout::LearnerTopology;
};
struct NativeRecognitionTrialSample {
    double time=0.,stimulus=0.,ltOutput=0.;
    double thresholdPotential=0.;
    std::vector<double> somaPotentials,stimulusHistory,spikeHistory;
};
struct NativeRecognitionTrialObservation {
    NativeRecognitionTrialRequest request;
    std::string modelBefore,modelAfter,reason;
    std::string thresholdPotentialPath,thresholdPotentialClass;
    double begin=0.,end=0.,closedAt=0.,frequencyHz=0.;
    bool armed=false,complete=false,valid=false;
    std::vector<double> stimulusTimes,spikeTimes;
    std::vector<NativeRecognitionTrialSample> samples;
    std::size_t recordedSampleCount=0;
};
inline std::size_t NativeRecognitionSampleCount(const NativeRecognitionTrialObservation& observation) {
    return observation.request.recording?observation.recordedSampleCount:observation.samples.size();
}
struct NativeRecognitionSampleReader {
    virtual ~NativeRecognitionSampleReader()=default;
    virtual bool Next(NativeRecognitionTrialSample& sample)=0;
};
// Borrowed only for the synchronous onSampleHistoryView call. Never retain a
// getter beyond that callback; the native matrix remains owned by the graph.
struct NativeRecognitionEventHistoryView {
    std::size_t count=0;
    std::function<double(std::size_t)> value;
};
struct NativeRecognitionRecording {
    // A prepared callback may bind the position/revision lazily. Cancellation
    // before preparation must still close its explicit unarmed observation.
    QJsonObject reference;
    std::function<void(const std::string& effectiveModelRevision)> onPrepared;
    std::function<void(const NativeRecognitionTrialSample&)> onSample;
    std::function<void(const NativeRecognitionTrialSample&,const NativeRecognitionEventHistoryView&,
                       const NativeRecognitionEventHistoryView&)> onSampleHistoryView;
    std::function<void(const NativeRecognitionTrialObservation&)> onObservation;
    std::function<std::unique_ptr<NativeRecognitionSampleReader>()> openSamples;
    // Ephemeral output-session ownership, never serialized or hashed as physics.
    // Read-only imported proof bindings leave this empty.
    std::weak_ptr<const void> sinkIdentity;
};
// One traversal contract for legacy vectors and explicitly bound recorded
// observations. A short/extra stream is never an ordinary end of observation.
class NativeRecognitionSampleCursor {
    const NativeRecognitionTrialObservation& observation;
    std::unique_ptr<NativeRecognitionSampleReader> source;
    NativeRecognitionTrialSample current;
    std::size_t position=0,count;
    bool closed=false;
public:
    explicit NativeRecognitionSampleCursor(const NativeRecognitionTrialObservation& observation)
        :observation(observation),count(NativeRecognitionSampleCount(observation)) {
        if(count>observation.request.maximumSamples)throw std::invalid_argument("invalid_calibration_observation_sample_count");
        if(observation.request.recording) {
            if(!observation.request.recording->openSamples)throw std::invalid_argument("missing_recorded_recognition_sample_reader");
            source=observation.request.recording->openSamples();
            if(!source)throw std::invalid_argument("missing_recorded_recognition_sample_reader");
        }
    }
    const NativeRecognitionTrialSample* Next() {
        if(closed)return nullptr;
        if(position==count) {
            if(source && source->Next(current))throw std::invalid_argument("recorded_recognition_extra_samples");
            closed=true;return nullptr;
        }
        if(source) {
            if(!source->Next(current))throw std::invalid_argument("recorded_recognition_samples_truncated");
            ++position;return &current;
        }
        return &observation.samples[position++];
    }
};
inline std::size_t NativeRecognitionSomaChannels(const NativeRecognitionTrialObservation& observation) {
    NativeRecognitionSampleCursor cursor(observation);const auto* first=cursor.Next();
    if(!first || first->somaPotentials.empty())throw std::invalid_argument("missing_calibration_soma_channels");
    return first->somaPotentials.size();
}
// This is a full-pattern recognition trial, not a peak-search/training probe.
// No Calculate calls; the owner invokes these around its native child scheduler.
class NativeRecognitionTrialExecutor {
public:
    void Queue(NativeRecognitionTrialRequest request);
    bool Busy() const { return queued || running; }
    bool HasResult() const { return bool(result); }
    bool HasIdentity(const std::string& runId,const std::string& trialId) const {
        const auto* value=current?&*current:result?&*result:nullptr;
        return value && value->request.runId==runId && value->request.trialId==trialId;
    }
    void BeforeChildren(const NativeProbeBindings& bindings,double time,
        const std::function<void(const MDMatrix<double>&)>& applyPresentation,
        const std::function<std::string(bool)>& readRevision);
    void AfterChildren(const NativeProbeBindings& bindings,double time);
    void Cancel(const std::string& reason);
    std::optional<NativeRecognitionTrialObservation> TakeResult();
private:
    struct Watched {
        RDK::UEPtr<RDK::UContainer> node;std::string path;
        RDK::UModuleLifecycleObservation lifecycle;
    };
    std::optional<NativeRecognitionTrialObservation> current,result;
    std::optional<NativeProbeBindings> physical;
    RDK::UEPtr<NPulseGeneratorTransit> source;
    RDK::UEPtr<NPulseLTZoneCommon> zone;
    RDK::UModuleLifecycleObservation ownerLife;
    std::uint64_t operationSequence=0;
    std::vector<Watched> watched;
    std::set<std::pair<std::string,std::string>> seen;
    std::function<std::string(bool)> revision;
    std::optional<double> lastStimulus,lastSpike,lastSample;
    NmsdkTools::OneShotPulseSourceGuard sourceGuard;
    bool queued=false,running=false,saved=false;
    double oldDelay=0.;bool oldAdvance=false;
    void Check(const NativeProbeBindings& bindings) const;
    void Stop();
    void Finish(const std::string& reason,bool complete,bool valid=false);
};
RDK_LIB_TYPE QJsonObject NativeRecognitionTrialJson(const NativeRecognitionTrialObservation& observation);
// Metadata-only representation for a checked portable content reference. No
// vector/sample materialization, even when the source observation is legacy.
RDK_LIB_TYPE QJsonObject NativeRecognitionTrialJsonWithReference(
    const NativeRecognitionTrialObservation& observation,const QJsonObject& reference);
// Compatibility/model-proof materialization; reads one sample at a time.
RDK_LIB_TYPE QJsonObject NativeRecognitionTrialJsonInline(const NativeRecognitionTrialObservation& observation);
// Canonical identity of the legacy inline observation, without constructing its
// complete samples array when reading a recorded observation.
RDK_LIB_TYPE QString NativeRecognitionTrialSha256(const NativeRecognitionTrialObservation& observation);
}
