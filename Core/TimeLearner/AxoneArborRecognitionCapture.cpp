#include "AxoneArborRecognitionCapture.h"
#include "NativeRecognitionObservationValidation.h"
#include "NativeThresholdSupport.h"
#include "NativeTrainingBindings.h"
#include <QJsonArray>
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
double Scalar(const MDMatrix<double>& data){
    Need(data.GetSize()==1 && std::isfinite(data(0,0)),"arbor_recognition_invalid_native_scalar");return data(0,0);
}
QJsonObject SourceModel(UEPtr<NPulseGeneratorTransit> source){
    const auto identity=NmsdkTools::IdentifyModel(source);Need(identity["valid"].toBool(),"arbor_recognition_source_identity");
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();
    Need(nodes.size()==1,"arbor_recognition_source_has_children");auto node=nodes[0].toObject();
    auto parameters=node["parameters"].toObject();parameters.remove("Frequency");parameters.remove("Delay");
    node["parameters"]=parameters;nodes[0]=node;model["nodes"]=nodes;return model;
}
std::string Revision(const QString& tree,const QString& receiver,unsigned frequency){
    Need(!tree.isEmpty() && !receiver.isEmpty(),"arbor_recognition_missing_physical_revision");
    return NmsdkTools::CanonicalModelDataSha256(QJsonObject{{"tree",tree},{"receiver",receiver},
        {"frequency_hz",int(frequency)}}).toStdString();
}
}
struct AxoneArborRecognitionCapture::Impl {
    struct Recipient {
        UEPtr<NPulseLTZoneCommon> zone;
        UModuleIdentityObservation zoneIdentity;
        NativeRecognitionTrialObservation observation;
        std::optional<double> sourceWatermark,spikeWatermark;
    };
    AxoneArborBindings bindings;
    AxoneArborRecognitionRequest request;
    AxoneArborReadout readout;
    UEPtr<NPulseGeneratorTransit> source;
    std::vector<Recipient> recipients;
    std::vector<UModuleLifecycleObservation> resets;
    UModuleIdentityObservation sourceIdentity;
    QJsonObject sourceModel;
    Sink sink;
    std::uint64_t scalars=0,operationSequence=0;
    unsigned events=0,frequency=0;
    bool queued=true;
    void Reserve(std::uint64_t amount){
        Need(scalars<=request.maximumNativeScalars && amount<=request.maximumNativeScalars-scalars,
            "arbor_recognition_native_scalar_budget");scalars+=amount;
    }
    void History(const MDMatrix<double>& raw,double time,double begin,std::optional<double>& watermark,
        std::vector<double>& frame,std::vector<double>& accumulated){
        Need(raw.GetRows()==1 && raw.GetCols()>=0,"arbor_recognition_native_history_shape");
        Reserve(std::uint64_t(raw.GetCols()));std::optional<double> previous;
        for(int i=0;i<raw.GetCols();++i){const double event=raw(0,i);
            Need(std::isfinite(event) && event>=begin && event<=time && (!previous || event>*previous),
                "arbor_recognition_invalid_native_history");previous=event;frame.push_back(event);
            if(!watermark || event>*watermark){
                Need(events<request.maximumNativeEvents,"arbor_recognition_native_event_budget");
                Reserve(1);++events;accumulated.push_back(event);
            }
        }
        if(previous && (!watermark || *previous>*watermark))watermark=previous;
    }
    void Sample(const AxoneArborSample& physical){
        Need(physical.receivers.size()==recipients.size(),"arbor_recognition_sample_roster_changed");
        std::vector<NativeRecognitionTrialSample> frames;frames.reserve(recipients.size());
        for(std::size_t i=0;i<recipients.size();++i){auto& item=recipients[i];auto& o=item.observation;
            Need(physical.receivers[i].id==request.recipients[i].receiverId && !item.zone->Potential.IsConnected() &&
                !item.zone->Potential.UsesExternalDataSource(),"arbor_recognition_external_or_wrong_receiver");
            Reserve(4+physical.receivers[i].somas.size());
            NativeRecognitionTrialSample frame;frame.time=physical.time;frame.stimulus=physical.source;
            frame.somaPotentials=physical.receivers[i].somas;frame.ltOutput=Scalar(item.zone->Output.GetData());
            frame.thresholdPotential=item.zone->Potential.GetData();
            Need(std::isfinite(frame.thresholdPotential),"arbor_recognition_nonfinite_threshold_potential");
            History(source->OutputPulseTimes.GetData(),frame.time,o.begin,item.sourceWatermark,frame.stimulusHistory,o.stimulusTimes);
            History(item.zone->OutputPulseTimes.GetData(),frame.time,o.begin,item.spikeWatermark,frame.spikeHistory,o.spikeTimes);
            o.closedAt=frame.time;o.samples.push_back(frame);frames.push_back(std::move(frame));
        }
        if(sink)sink(physical,frames);
    }
};
AxoneArborRecognitionCapture::AxoneArborRecognitionCapture()=default;
AxoneArborRecognitionCapture::~AxoneArborRecognitionCapture()=default;
bool AxoneArborRecognitionCapture::Queued()const{return implementation && implementation->queued;}
bool AxoneArborRecognitionCapture::Running()const{return implementation && implementation->readout.Running();}
void AxoneArborRecognitionCapture::Queue(const AxoneArborBindings& bindings,AxoneArborRecognitionRequest request,Sink sink){
    Need(!Queued() && !Running(),"arbor_recognition_close_previous_window_first");
    const auto& q=request.physical;
    Need(bindings.network && bindings.dataset && bindings.tree && !q.runId.empty() && !q.trialId.empty() &&
        !seenTrials.count({q.runId,q.trialId}) && !q.onSample,"arbor_recognition_invalid_or_reused_window");
    Need(request.maximumNativeScalars>0 && request.maximumNativeScalars<=16000000 &&
        request.maximumNativeEvents>0 && request.maximumNativeEvents<=1000000 && q.endTick>0 &&
        q.maximumSamples>q.endTick && q.maximumSamples<=1000001,"arbor_recognition_invalid_native_limits");
    Need(request.recipients.size()==bindings.receivers.size() && !request.recipients.empty() &&
        request.recipients.size()<=16 && q.expectedReceiverSha256.size()==request.recipients.size(),"arbor_recognition_complete_roster_required");
    NmsdkTools::InspectAxoneArborBindings(bindings);
    const unsigned frequency=bindings.network->GetTimeStep();
    Need(frequency>0 && 1000000u%frequency==0,"arbor_recognition_clock");
    Need(!q.sourceIsi.empty() && q.sourceIsi.size()==q.expectedSourceTicks.size(),"arbor_recognition_whole_source_required");
    QJsonArray pattern;for(double isi:q.sourceIsi){Need(std::isfinite(isi) && isi>=0.,"arbor_recognition_invalid_isi");pattern.append(isi);}
    const auto hash=NmsdkTools::CanonicalModelDataSha256(pattern).toStdString();
    const auto duration=double(q.endTick)/frequency;std::string sampleId;std::uint64_t minimumScalars=0;
    for(std::size_t i=0;i<request.recipients.size();++i){const auto& item=request.recipients[i];const auto& trial=item.trial;
        Need(item.receiverId==bindings.receivers[i].id && trial.runId==q.runId+"/"+item.receiverId && trial.trialId==q.trialId &&
            !trial.sampleId.empty() && (trial.label=="target" || trial.label=="foil") && trial.patternHash==hash &&
            trial.pattern.GetCols()==1 && trial.pattern.GetRows()==int(q.sourceIsi.size()) && trial.duration==duration &&
            trial.maximumSamples==q.maximumSamples && trial.recordThresholdPotential &&
            trial.resetPolicy==RecognitionResetPolicy::PerTrial && trial.somaLayout==RecognitionSomaLayout::FullPhysicalReceiver,
            "arbor_recognition_receiver_design_changed");
        if(sampleId.empty())sampleId=trial.sampleId;Need(trial.sampleId==sampleId,"arbor_recognition_multiple_source_samples");
        for(std::size_t k=0;k<q.sourceIsi.size();++k)Need(trial.pattern(int(k),0)==q.sourceIsi[k],"arbor_recognition_receiver_packet_changed");
        minimumScalars+=std::uint64_t(q.endTick+1)*(4+bindings.receivers[i].paths.size());
    }
    Need(minimumScalars<=request.maximumNativeScalars,"arbor_recognition_native_base_scalar_budget");
    auto next=std::make_unique<Impl>();auto& s=*next;s.bindings=bindings;s.request=std::move(request);s.sink=std::move(sink);s.frequency=frequency;
    s.source=bindings.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Need(bool(s.source),"arbor_recognition_ordinary_source_missing");s.sourceIdentity=s.source->ObserveIdentity();s.sourceModel=SourceModel(s.source);
    s.resets={bindings.network->ObserveLifecycle(),bindings.dataset->ObserveLifecycle(),bindings.tree->ObserveLifecycle()};
    for(const auto& item:bindings.receivers){Impl::Recipient value;value.zone=item.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
        Need(bool(value.zone),"arbor_recognition_native_zone_missing");RequireNativeScalarSpikeThreshold(*value.zone);
        Need(!value.zone->Potential.IsConnected() && !value.zone->Potential.UsesExternalDataSource(),"arbor_recognition_external_threshold_potential");
        value.zoneIdentity=value.zone->ObserveIdentity();
        s.resets.push_back(item.receiver->ObserveLifecycle());s.recipients.push_back(std::move(value));}
    s.operationSequence=bindings.network->OperationFailureSequence();
    seenTrials.insert({s.request.physical.runId,s.request.physical.trialId});implementation=std::move(next);
}
void AxoneArborRecognitionCapture::Begin(){
    Need(Queued() && !Running(),"arbor_recognition_queued_window_required");auto& s=*implementation;
    for(const auto& reset:s.resets)Need(reset.IsAlive() && !reset.IsCurrent(),"arbor_recognition_whole_root_reset_required");
    Need(!s.bindings.network->HasOperationFailureSince(s.operationSequence) && s.sourceIdentity.IsCurrent() &&
        s.bindings.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==s.source &&
        SourceModel(s.source)==s.sourceModel && s.source->OutputPulseTimes.GetData().GetSize()==0,
        "arbor_recognition_source_changed_or_not_reset");
    const double begin=s.bindings.network->GetEnvironment()->GetTime().GetDoubleTime();
    Need(std::isfinite(begin) && begin>=0.,"arbor_recognition_invalid_absolute_clock");
    for(std::size_t i=0;i<s.recipients.size();++i){auto& item=s.recipients[i];auto& o=item.observation;
        Need(item.zoneIdentity.IsCurrent() && s.bindings.receivers[i].receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true)==item.zone,
            "arbor_recognition_native_zone_replaced_or_reused");
        Need(item.zone->OutputPulseTimes.GetData().GetSize()==0,"arbor_recognition_receiver_history_not_reset");
        o.request=s.request.recipients[i].trial;o.begin=begin;o.end=begin+o.request.duration;o.frequencyHz=s.frequency;
        o.thresholdPotentialPath="$."+item.zone->GetLongName(s.bindings.receivers[i].receiver.Get())+".Potential";
        o.thresholdPotentialClass=item.zone->GetCompClassName();
        o.modelBefore=Revision(QString::fromStdString(s.request.physical.expectedTreeSha256),
            QString::fromStdString(s.request.physical.expectedReceiverSha256[i]),s.frequency);
        o.samples.reserve(s.request.physical.endTick+1);
    }
    auto q=s.request.physical;q.onSample=[&s](const AxoneArborSample& sample){s.Sample(sample);};
    s.readout.Begin(s.bindings,std::move(q));for(auto& item:s.recipients)item.observation.armed=true;s.queued=false;
}
bool AxoneArborRecognitionCapture::Observe(){Need(Running(),"arbor_recognition_not_running");return implementation->readout.Observe();}
AxoneArborRecognitionResult AxoneArborRecognitionCapture::Finish(const std::string& reason){
    Need(Running(),"arbor_recognition_not_running");auto& s=*implementation;AxoneArborRecognitionResult result;
    result.physical=s.readout.Finish(reason);result.captureComplete=result.physical.captureComplete;
    for(std::size_t i=0;i<s.recipients.size();++i){auto& o=s.recipients[i].observation;
        o.complete=result.physical.captureComplete;o.valid=o.complete;
        o.reason=o.complete?"window_closed":result.physical.reasons.empty()?"arbor_recognition_incomplete_window":result.physical.reasons.front();
        try{if(o.valid){o.modelAfter=Revision(result.physical.treeAfter["sha256"].toString(),
                result.physical.receivers.at(i).modelAfter["sha256"].toString(),s.frequency);
            ValidateNativeRecognitionObservation(o.request,o);}}
        catch(const std::exception& error){o.valid=false;o.reason=error.what();}
        result.captureComplete=result.captureComplete && o.valid;result.observations.push_back(std::move(o));
    }
    result.nativeScalars=s.scalars;result.nativeEvents=s.events;return result;
}
}
