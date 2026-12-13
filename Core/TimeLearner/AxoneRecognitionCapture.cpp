#include "AxoneRecognitionCapture.h"
#include "ModelIdentity.h"
#include "NativeThresholdSupport.h"
#include "NativeTrainingBindings.h"
#include "NativeRecognitionObservationValidation.h"
#include <QJsonArray>
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
double Scalar(const RDK::MDMatrix<double>& data){Need(data.GetSize()==1 && std::isfinite(data(0,0)),"axone_recognition_nonscalar_or_nonfinite_output");return data(0,0);}
void History(const RDK::MDMatrix<double>& raw,double time,double begin,std::optional<double>& watermark,
    std::vector<double>& sample,std::vector<double>& accumulated){
    Need(raw.GetRows()==1,"axone_recognition_history_shape");std::optional<double> previous;
    for(int i=0;i<raw.GetCols();++i){const double event=raw(0,i);
        Need(std::isfinite(event) && event<=time && (!previous || event>*previous),"axone_recognition_invalid_native_history");
        previous=event;sample.push_back(event);
        if((!watermark || event>*watermark) && event>=begin)accumulated.push_back(event);
    }
    if(previous && (!watermark || *previous>*watermark))watermark=previous;
}
}
struct AxoneRecognitionCapture::Impl {
    AxoneNativeProbeBindings physical;
    RDK::UEPtr<NPulseGeneratorTransit> source;
    RDK::UEPtr<NPulseLTZoneCommon> zone;
    AxoneNativeReadout readout;
    NativeRecognitionTrialObservation observation;
    Sink sink;
    std::optional<double> sourceWatermark,spikeWatermark;
    explicit Impl(const AxoneNativeProbeBindings& value):physical(value){}
    void Sample(const AxoneNativeSample& value){
        Need(!zone->Potential.IsConnected() && !zone->Potential.UsesExternalDataSource(),"axone_recognition_decision_potential_rebound");
        NativeRecognitionTrialSample sample;sample.time=value.time;sample.stimulus=value.source;sample.somaPotentials=value.somas;
        sample.ltOutput=Scalar(zone->Output.GetData());sample.thresholdPotential=zone->Potential.GetData();
        Need(std::isfinite(sample.thresholdPotential),"axone_recognition_nonfinite_decision_potential");
        History(source->OutputPulseTimes.GetData(),sample.time,observation.begin,sourceWatermark,sample.stimulusHistory,observation.stimulusTimes);
        History(zone->OutputPulseTimes.GetData(),sample.time,observation.begin,spikeWatermark,sample.spikeHistory,observation.spikeTimes);
        observation.samples.push_back(sample);observation.closedAt=value.time;
        if(sink)sink(value,sample);
    }
};
AxoneRecognitionCapture::AxoneRecognitionCapture()=default;
AxoneRecognitionCapture::~AxoneRecognitionCapture()=default;
bool AxoneRecognitionCapture::Running()const{return implementation && implementation->readout.Running();}
void AxoneRecognitionCapture::Begin(const AxoneNativeProbeBindings& physical,NativeRecognitionTrialRequest request,Sink sink){
    Need(!Running(),"axone_recognition_already_running");auto next=std::make_unique<Impl>(physical);auto& s=*next;
    Need(physical.network && physical.dataset && physical.tree && physical.receiver && request.recordThresholdPotential &&
        request.resetPolicy==RecognitionResetPolicy::PerTrial && std::isfinite(request.duration) && request.duration>0.,
        "axone_recognition_explicit_reset_characterization_required");
    Need(!request.runId.empty() && !request.trialId.empty() && !request.sampleId.empty() &&
        (request.label=="target" || request.label=="foil") && !seenTrials.count({request.runId,request.trialId}),
        "axone_recognition_invalid_or_reused_identity");
    const unsigned frequency=physical.network->GetTimeStep();const double ticks=request.duration*frequency;
    Need(frequency>0 && 1000000u%frequency==0 && std::isfinite(ticks) && ticks>=1 &&
        request.maximumSamples>1 && request.maximumSamples<=AxoneNativeReadoutRequest::HardMaximumSamples &&
        ticks<request.maximumSamples &&
        std::abs(ticks-std::round(ticks))<=1e-9 && request.maximumSamples>=std::size_t(std::round(ticks))+1,
        "axone_recognition_window_or_clock");
    Need(request.pattern.GetCols()==1 && request.pattern.GetRows()>0 &&
        NativeTrainingPatternEqual(physical.dataset->MatrixData.GetData(),request.pattern),"axone_recognition_pattern_not_prepared");
    QJsonArray pattern;for(int i=0;i<request.pattern.GetRows();++i)pattern.append(request.pattern(i,0));
    Need(request.patternHash==NmsdkTools::CanonicalModelDataSha256(pattern).toStdString(),"axone_recognition_pattern_hash");
    s.source=physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    s.zone=physical.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);Need(s.source && s.zone,"axone_recognition_native_source_or_zone_missing");
    RequireNativeScalarSpikeThreshold(*s.zone);Need(!s.zone->Potential.IsConnected() && !s.zone->Potential.UsesExternalDataSource(),
        "axone_recognition_decision_potential_is_external");
    s.sink=std::move(sink);s.observation.request=std::move(request);
    s.observation.begin=physical.network->GetEnvironment()->GetTime().GetDoubleTime();s.observation.end=s.observation.begin+s.observation.request.duration;
    s.observation.frequencyHz=frequency;s.observation.thresholdPotentialPath="$."+s.zone->GetLongName(physical.receiver.Get())+".Potential";
    s.observation.thresholdPotentialClass=s.zone->GetCompClassName();
    const auto identity=InspectAxoneNativeModel(physical);s.observation.modelBefore=NmsdkTools::CanonicalModelDataSha256(identity).toStdString();
    AxoneNativeReadoutRequest native;native.runId=s.observation.request.runId;native.trialId=s.observation.request.trialId;
    native.maximumSamples=unsigned(s.observation.request.maximumSamples);
    native.endTick=unsigned(std::round(ticks));native.expectedTreeSha256=identity["tree_sha256"].toString().toStdString();
    native.expectedReceiverSha256=identity["receiver_sha256"].toString().toStdString();
    for(int i=0;i<s.observation.request.pattern.GetRows();++i)native.sourceIsi.push_back(s.observation.request.pattern(i,0));
    native.onSample=[&s](const AxoneNativeSample& sample){s.Sample(sample);};s.readout.Begin(physical,std::move(native));s.observation.armed=true;
    seenTrials.insert({s.observation.request.runId,s.observation.request.trialId});implementation=std::move(next);
}
bool AxoneRecognitionCapture::Observe(){Need(Running(),"axone_recognition_not_running");return implementation->readout.Observe();}
AxoneRecognitionCaptureResult AxoneRecognitionCapture::Finish(){
    Need(Running(),"axone_recognition_not_running");auto& s=*implementation;AxoneRecognitionCaptureResult result;
    result.physical=s.readout.Finish();s.observation.complete=result.physical.captureComplete;s.observation.valid=result.physical.captureComplete;
    s.observation.reason=result.physical.captureComplete?"window_closed":result.physical.reasons.empty()?"axone_recognition_incomplete":result.physical.reasons.front();
    try{if(s.observation.valid){
        s.observation.modelAfter=NmsdkTools::CanonicalModelDataSha256(InspectAxoneNativeModel(s.physical)).toStdString();
        ValidateNativeRecognitionObservation(s.observation.request,s.observation);}
    }catch(const std::exception& error){s.observation.valid=false;s.observation.reason=error.what();}
    result.observation=std::move(s.observation);return result;
}
}
