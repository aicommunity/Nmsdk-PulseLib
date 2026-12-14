#include "NativeRecognitionTrial.h"
#include "ModelIdentity.h"
#include <QJsonArray>

namespace NMSDK::TimeLearner {
namespace {
void Require(bool ok,const char* reason) { if(!ok)throw std::runtime_error(reason); }
QJsonArray Numbers(const std::vector<double>& values)
{ QJsonArray a;for(double v:values)a.append(v);return a; }
}

static QJsonObject RecognitionSampleJson(const NativeRecognitionTrialSample& s,bool threshold)
{
    QJsonObject frame{{"time",s.time},{"stimulus",s.stimulus},{"lt_output",s.ltOutput},
        {"soma",Numbers(s.somaPotentials)},{"stimulus_history",Numbers(s.stimulusHistory)},{"spike_history",Numbers(s.spikeHistory)}};
    if(threshold)frame["lt_potential"]=s.thresholdPotential;
    return frame;
}
static QJsonObject EncodeRecognitionTrial(const NativeRecognitionTrialObservation& o,bool referenced,
    const QJsonObject* explicitReference=nullptr)
{
    QJsonArray pattern;for(int i=0;i<o.request.pattern.GetRows();++i)pattern.append(o.request.pattern(i,0));
    QJsonArray samples;const auto append=[&](const NativeRecognitionTrialSample& s)
    {
        samples.append(RecognitionSampleJson(s,o.request.recordThresholdPotential));
    };
    if(!explicitReference && (!o.request.recording || !referenced)) {
        NativeRecognitionSampleCursor cursor(o);while(const auto* sample=cursor.Next())append(*sample);
    }
    QJsonArray relativeStimuli,relativeSpikes;
    if(!o.stimulusTimes.empty())
    {
        for(double t:o.stimulusTimes)relativeStimuli.append(t-o.stimulusTimes.front());
        for(double t:o.spikeTimes)relativeSpikes.append(t-o.stimulusTimes.front());
    }
    QJsonObject result{{"kind","native_recognition_trial"},{"schema_version",o.request.recordThresholdPotential?2:1},
        {"run_id",QString::fromStdString(o.request.runId)},{"trial_id",QString::fromStdString(o.request.trialId)},
        {"sample_id",QString::fromStdString(o.request.sampleId)},{"label",QString::fromStdString(o.request.label)},
        {"pattern_hash",QString::fromStdString(o.request.patternHash)},{"pattern_isi",pattern},
        {"reset_policy",o.request.resetPolicy==RecognitionResetPolicy::PerTrial?"reset_per_trial":"preserve_neuron_dynamics"},
        {"frequency_hz",o.frequencyHz},{"begin",o.begin},{"end",o.end},{"closed_at",o.closedAt},
        {"maximum_samples",double(o.request.maximumSamples)},
        {"model_before",QString::fromStdString(o.modelBefore)},{"model_after",QString::fromStdString(o.modelAfter)},
        {"armed",o.armed},{"complete",o.complete},{"censored",!o.complete},{"valid",o.valid},
        {"reason",QString::fromStdString(o.reason)},
        {"stimulus_onset",o.stimulusTimes.empty()?QJsonValue(QJsonValue::Null):QJsonValue(o.stimulusTimes.front())},
        {"stimulus_times",Numbers(o.stimulusTimes)},{"spike_times",Numbers(o.spikeTimes)},
        {"relative_stimulus_times",relativeStimuli},{"relative_spike_times",relativeSpikes},
        {"spike_count",double(o.spikeTimes.size())},{"samples",samples},
        {"evaluation_verdict",QJsonValue(QJsonValue::Null)}};
    if(o.request.somaLayout==RecognitionSomaLayout::FullPhysicalReceiver) {
        // Axone inline schema 3 and Recording reference schema 3 are distinct.
        Require(!explicitReference && !o.request.recording,"unsupported_full_receiver_recording");
        result["schema_version"]=3;
        result["soma_layout"]="full_physical_receiver";
    }
    if(o.request.recordThresholdPotential)
    {
        result["threshold_potential_source"]=o.thresholdPotentialPath.empty()?QJsonValue(QJsonValue::Null):QJsonValue(QJsonObject{
            {"path",QString::fromStdString(o.thresholdPotentialPath)},
            {"class",QString::fromStdString(o.thresholdPotentialClass)},
            {"sample_phase","native_after_children"},{"units","model_units_SI_unverified"}});
    }
    if(explicitReference || (o.request.recording && referenced)) {
        result["schema_version"]=3;result["source_observation_schema"]=o.request.recordThresholdPotential?2:1;
        result.remove("samples");result["sample_count"]=double(o.request.recording?o.recordedSampleCount:o.samples.size());
        result["samples_ref"]=explicitReference?*explicitReference:o.request.recording->reference;
    }
    return result;
}
QJsonObject NativeRecognitionTrialJson(const NativeRecognitionTrialObservation& o){return EncodeRecognitionTrial(o,true);}
QJsonObject NativeRecognitionTrialJsonWithReference(const NativeRecognitionTrialObservation& o,const QJsonObject& reference)
{Require(!reference.isEmpty(),"recognition_content_reference_required");return EncodeRecognitionTrial(o,true,&reference);}
QJsonObject NativeRecognitionTrialJsonInline(const NativeRecognitionTrialObservation& o){return EncodeRecognitionTrial(o,false);}
QString NativeRecognitionTrialSha256(const NativeRecognitionTrialObservation& o)
{
    if(!o.request.recording)return NmsdkTools::CanonicalModelDataSha256(EncodeRecognitionTrial(o,false));
    auto metadata=EncodeRecognitionTrial(o,true);
    metadata["schema_version"]=o.request.recordThresholdPotential?2:1;
    metadata.remove("source_observation_schema");metadata.remove("samples_ref");metadata.remove("sample_count");
    metadata["samples"]=QJsonArray{};NativeRecognitionSampleCursor cursor(o);
    const auto hash=NmsdkTools::CanonicalModelDataArraySha256(metadata,"samples",o.recordedSampleCount,[&]()->QJsonValue {
        const auto* sample=cursor.Next();Require(bool(sample),"recorded_recognition_samples_truncated");
        return RecognitionSampleJson(*sample,o.request.recordThresholdPotential);
    });
    Require(!cursor.Next(),"recorded_recognition_extra_samples");return hash;
}
}
