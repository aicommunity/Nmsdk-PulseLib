#include "AxoneLocalTraining.h"
#include "ModelIdentity.h"
#include "NativeCalculationPolicy.h"
#include "ProbeEvidenceJson.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
QString Text(const std::string& value){return QString::fromStdString(value);}
double Scalar(const MDMatrix<double>& value){Need(value.GetSize()==1 && std::isfinite(value(0,0)),"axone_local_nonfinite_signal");return value(0,0);}
QJsonArray Numbers(const std::vector<double>& values){QJsonArray result;for(double value:values)result.append(value);return result;}
QJsonArray Ticks(const std::vector<unsigned>& values){QJsonArray result;for(unsigned value:values)result.append(int(value));return result;}
QJsonObject RuleState(const AxoneLocalTimingState& s){return {{"time",s.time},{"arrival",s.arrival},{"arrival_age",s.arrivalAge},{"feedback",s.feedback},{"feedback_age",s.feedbackAge}};}
void Watch(UEPtr<UContainer> node,unsigned frequency,std::vector<UEPtr<UContainer>>& nodes){
    Need(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"axone_local_feedback_lifecycle_or_clock");
    RequireNativeCalculationScheduleNode(*node);nodes.push_back(node);
    for(int i=0;i<node->GetNumComponents();++i)Watch(node->GetComponentByIndex(i),frequency,nodes);
}
}
struct AxoneLocalTraining::Impl {
    std::string runId,state="CapturingReferences",reason,revision;
    AxoneNativeProbeBindings physical;
    AxoneLocalFeedbackBindings feedback;
    std::vector<UEPtr<NAxoneDelay>> delays;
    AxoneLocalTrainingConfig config;
    AxoneLocalAuthority authority;
    AxoneNativeProbe probe;
    std::optional<AxoneLocalPresentation> pending;
    std::vector<AxoneLocalTimingRule> rules;
    std::vector<double> latentTicks,increments,originSignal;
    std::vector<std::vector<double>> deliveredSignals;
    std::vector<bool> arrivalHigh,feedbackHigh;
    UEPtr<NPulseGeneratorTransit> teacher;
    UIPropertyOutput* feedbackOrigin=nullptr;
    std::vector<UEPtr<UContainer>> watched;
    std::vector<UModuleLifecycleObservation> lifetimes;
    QJsonObject expectedAux;
    std::vector<QString> expectedRouteRevisions;
    QString expectedTeacherRevision;
    mutable std::vector<std::unique_ptr<NmsdkTools::ModelRevisionObserver>> routeObservers;
    mutable NmsdkTools::ModelRevisionObserver teacherObserver;
    mutable QString teacherRawRevision,teacherNormalizedRevision;
    struct RetainedReceiver {
        UEPtr<NPulseNeuron> receiver;
        UModuleIdentityObservation identity;
        NmsdkTools::ModelBoundarySources ports;
        std::unique_ptr<NmsdkTools::ModelRevisionObserver> observer;
        QString revision;
    };
    std::vector<RetainedReceiver> retainedReceivers;
    mutable std::size_t fullAuxiliaryReads=0,teacherNormalizations=0;
    QJsonArray eventJournal,trialJournal,editJournal,peerTransitions;
    std::vector<ReferenceEvidence> initialEvidence;
    std::optional<CapturedReferences> references;
    std::unique_ptr<FinalVerificationSession> final;
    std::optional<TrainingCertificate> certificate;
    unsigned requested=0,actual=0,completed=0,rawCompleted=0,epoch=0,referenceIndex=0,localEpochs=0,finalIndex=0;
    bool sourceSeen=false,terminal=false,referencesValid=true;
    Impl(std::string id,const AxoneNativeProbeBindings& b,const AxoneLocalFeedbackBindings& f):runId(std::move(id)),physical(b),feedback(f){}
    unsigned Frequency()const{return physical.network->GetTimeStep();}
    std::string Revision()const{return NmsdkTools::CanonicalModelDataSha256(InspectAxoneNativeModel(physical)).toStdString();}
    std::vector<unsigned> CurrentTicks()const{
        std::vector<unsigned> result;for(const auto& delay:delays){const double ticks=std::floor(delay->DelayTime.GetData()*Frequency());
            Need(ticks>=1 && ticks<=config.maximumDelayTicks,"axone_local_physical_delay_outside_domain");result.push_back(unsigned(ticks));}return result;
    }
    QJsonObject NormalizeTeacher(const QJsonObject& identity)const{
        Need(identity["valid"].toBool(),"axone_local_invalid_teacher_identity");
        auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();bool found=false;
        for(int i=0;i<nodes.size();++i){auto node=nodes[i].toObject();if(node["path"]!=QJsonValue("$.Generator1"))continue;
            auto parameters=node["parameters"].toObject();parameters.remove("Frequency");parameters.remove("Delay");node["parameters"]=parameters;nodes[i]=node;found=true;}
        Need(found,"axone_local_teacher_generator_identity_missing");model["nodes"]=nodes;++teacherNormalizations;return model;
    }
    QJsonObject Auxiliary()const{
        ++fullAuxiliaryReads;
        QJsonArray routes;
        for(const auto& route:feedback.routes){
            const NmsdkTools::ModelBoundarySources boundary{{feedbackOrigin,"feedback_origin"}};
            const auto identity=NmsdkTools::IdentifyModel(route.Get(),boundary);Need(identity["valid"].toBool(),"axone_local_invalid_feedback_identity");
            routes.append(identity);
        }
        QJsonObject result{{"mode",config.feedbackMode==AxoneLocalFeedbackMode::PhysicalTeacher?"physical_teacher":"receiver_activity"},{"routes",routes}};
        if(teacher)result["teacher_normalized_model"]=NormalizeTeacher(NmsdkTools::IdentifyModel(feedback.teacherDataset.Get()));
        return result;
    }
    void AuxiliaryIdentityCheck(bool full)const{
        if(!config.feedbackRevisionObservers){Need(Auxiliary()==expectedAux,"axone_local_feedback_context_changed");return;}
        Need(routeObservers.size()==feedback.routes.size() && expectedRouteRevisions.size()==feedback.routes.size(),
            "axone_local_feedback_observer_shape");
        const NmsdkTools::ModelBoundarySources boundary{{feedbackOrigin,"feedback_origin"}};
        for(std::size_t i=0;i<feedback.routes.size();++i)
            Need(routeObservers[i]->Read(feedback.routes[i].Get(),boundary,full)==expectedRouteRevisions[i],"axone_local_feedback_context_changed");
        if(teacher){
            const auto raw=teacherObserver.Read(feedback.teacherDataset.Get(),{},full);
            // Only the ordinary one-shot Frequency/Delay values are normalized.
            // TeacherControls checks their real values on EVERY sample. The
            // observer still checks every other actual value and binding; a
            // change forces the full read before this digest can be accepted.
            if(full || raw!=teacherRawRevision){
                const auto identity=NmsdkTools::IdentifyModel(feedback.teacherDataset.Get());
                Need(identity["sha256"].toString()==raw,"axone_local_teacher_observer_disagrees_with_full_identity");
                teacherNormalizedRevision=NmsdkTools::CanonicalModelDataSha256(NormalizeTeacher(identity));teacherRawRevision=raw;
            }
            Need(teacherNormalizedRevision==expectedTeacherRevision,"axone_local_feedback_context_changed");
        }
    }
    void TeacherControls()const{
        if(!teacher)return;
        const auto data=feedback.teacherDataset;
        Need(data->NumFeatures.GetData()==1 && data->NumSamples.GetData()==1 && data->Iteration.GetData()==0 &&
            data->MaxSpikesPerFeature.GetData()==1 && data->MatrixData.GetRows()==1 && data->MatrixData.GetCols()==1 &&
            data->MatrixData(0,0)==config.teacherFirstIsi && data->Generators.size()==1 && data->Generators[0]==teacher.Get(),"axone_local_teacher_pattern_changed");
        Need(data->StateGeneration.GetData()==2 && !data->LoopSamples.GetData() && !data->AdvanceSampleAfterBurst.GetData() &&
            data->Delay.GetData()>double(config.endTick+2)/Frequency() && teacher->Amplitude.GetData()==config.teacherAmplitude &&
            teacher->PulseLength.GetData()>=1./Frequency() && teacher->FrequencyDeviation.GetData()==0. && teacher->Delay.GetData()==0. &&
            !teacher->UsePatternOutput.GetData() && !teacher->UseTransitSignal.GetData(),"axone_local_teacher_controls_changed");
        const double expected=!data->ResetDelay.GetData() && data->GetOneShotEndTime(0)>0.?1./teacher->PulseLength.GetData():0.;
        Need(teacher->Frequency.GetData()==expected,"axone_local_teacher_one_shot_control_changed");
    }
    void AuxCheck(bool currentLifetimes,bool full=false)const{
        if(feedback.cohort)feedback.cohort->Check(physical,feedback);
        for(const auto& item:retainedReceivers){
            Need(item.identity.IsCurrent(),"axone_local_retained_receiver_destroyed_or_replaced");
            Need(item.receiver->GetOwner().Get()==physical.network.Get() &&
                physical.network->GetComponentL<NPulseNeuron>(item.receiver->GetName(),true).Get()==item.receiver.Get(),
                "axone_local_retained_receiver_no_longer_owned");
            Need(item.observer->Read(item.receiver.Get(),item.ports,full)==item.revision,
                "axone_local_retained_receiver_changed");
        }
        if(currentLifetimes){
            for(std::size_t i=0;i<watched.size();++i){Need(lifetimes[i].IsAlive() && (watched[i]==teacher || lifetimes[i].IsCurrent()),
                    "axone_local_feedback_lifecycle_changed");
                Need(watched[i]->IsReady() && watched[i]->IsInit() && watched[i]->GetTimeStep()==Frequency(),"axone_local_feedback_readiness_changed");
                RequireNativeCalculationScheduleNode(*watched[i]);}
        }
        TeacherControls();AuxiliaryIdentityCheck(full);
        for(const auto& route:feedback.routes){const auto sources=route->Input.GetDataSources();
            Need(route->GetOwner()==physical.network && sources.size()==1 && sources[0]==feedbackOrigin && !route->Input.UsesExternalDataSource(),
                "axone_local_feedback_route_rebound");}
        if(teacher)Need(feedback.teacherDataset->GetOwner()==physical.network &&
            feedback.teacherDataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==teacher,"axone_local_teacher_replaced");
    }
    void Check(bool full=false)const{
        authority.checkCurrent();Need(Revision()==revision,"axone_local_model_changed_outside_transaction");
        const auto data=physical.dataset;
        Need(data->NumFeatures.GetData()==1 && data->NumSamples.GetData()==1 && data->Iteration.GetData()==0 &&
            data->MaxSpikesPerFeature.GetData()==int(config.sourceIsi.size()) && data->MatrixData.GetRows()==int(config.sourceIsi.size()) &&
            data->MatrixData.GetCols()==1,"axone_local_source_shape_changed");
        for(std::size_t i=0;i<config.sourceIsi.size();++i)Need(data->MatrixData(int(i),0)==config.sourceIsi[i],"axone_local_source_pattern_changed");
        const auto source=data->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Need(source && data->Generators.size()==1 && data->Generators[0]==source.Get() &&
            data->StateGeneration.GetData()==2 && !data->LoopSamples.GetData() && !data->AdvanceSampleAfterBurst.GetData() &&
            data->Delay.GetData()>double(config.endTick+2)/Frequency() && source->Delay.GetData()==0.,
            "axone_local_source_one_shot_controls_changed");
        const double expected=!data->ResetDelay.GetData() && data->GetOneShotEndTime(0)>0.?1./source->PulseLength.GetData():0.;
        Need(source->Frequency.GetData()==expected,"axone_local_source_one_shot_frequency_changed");
        AuxCheck(false,full);
    }
    void End(const std::string& next,const std::string& why){state=next;reason=why;terminal=true;pending.reset();}
    void StartFinal(){
        state="FinalVerification";finalIndex=0;
        if(references){VerificationConfig v;v.runId=runId+"/local-final";v.currentModelRevision=revision;v.maximumProbes=physical.paths.size();
            v.modelEpoch=epoch;v.tolerances=config.tolerances;final=std::make_unique<FinalVerificationSession>(*references,v);}
    }
    void Sample(const AxoneNativeSample& sample){
        AuxCheck(true);if(sample.source>.5 && !sourceSeen){sourceSeen=true;++actual;}
        AxoneLocalSample delivered;delivered.physical=sample;
        auto origin=dynamic_cast<UVBaseDataProperty<MDMatrix<double>>*>(feedbackOrigin);Need(origin!=nullptr,"axone_local_feedback_signal_type");
        delivered.feedbackOrigin=Scalar(origin->GetData());originSignal.push_back(delivered.feedbackOrigin);
        for(std::size_t i=0;i<feedback.routes.size();++i){const double value=Scalar(feedback.routes[i]->Output.GetData());
            delivered.feedback.push_back(value);deliveredSignals[i].push_back(value);
            if(state=="LocalPlasticity"){
                const bool a=sample.terminals[i]>.5,b=value>config.feedbackEventThreshold;
                const bool arrival=a && !arrivalHigh[i],back=b && !feedbackHigh[i];
                const auto observation=rules[i].Observe(sample.time,arrival,back);increments[i]+=observation.delayIncrement;
                Need(std::isfinite(increments[i]),"axone_local_nonfinite_accumulated_update");arrivalHigh[i]=a;feedbackHigh[i]=b;
                if(arrival || back)eventJournal.append(QJsonObject{{"tick",int(sample.tick)},{"time",sample.time},{"path",int(i)},
                    {"arrival_edge",arrival},{"feedback_edge",back},{"before",RuleState(observation.beforeEvents)},
                    {"after",RuleState(observation.afterEvents)},{"delay_increment_s",observation.delayIncrement}});
            }
        }
        if(config.onSample)config.onSample(delivered);
    }
    void FeedbackCoverage()const{
        Need(originSignal.size()==std::size_t(config.endTick)+1,"axone_local_feedback_window_incomplete");
        const auto origin=ExtractAxonePulseEvents(originSignal,config.feedbackEventThreshold);
        if(teacher)Need(origin.size()==1 && origin[0].onsetTick>0 && !origin[0].rightCensored,"axone_local_teacher_packet_missing_or_censored");
        for(std::size_t i=0;i<deliveredSignals.size();++i){
            const auto delivered=ExtractAxonePulseEvents(deliveredSignals[i],config.feedbackEventThreshold);
            Need(std::none_of(delivered.begin(),delivered.end(),[](const auto& e){return e.rightCensored;}),"axone_local_feedback_tail_censored");
            const auto ticks=unsigned(std::floor(feedback.routes[i]->DelayTime.GetData()*Frequency()));
            Need(delivered.size()==origin.size(),"axone_local_feedback_event_lost");
            for(std::size_t j=0;j<origin.size();++j)Need(!origin[j].rightCensored && delivered[j].onsetTick==origin[j].onsetTick+ticks &&
                delivered[j].endTick==origin[j].endTick+ticks,"axone_local_feedback_delivery_not_measured_delay");
        }
    }
    void Apply(){
        Need(!config.diagnosticReferenceOnly,"axone_local_diagnostic_delay_updates_forbidden");
        const auto before=CurrentTicks();const auto beforeRevision=revision;const auto beforeEpoch=epoch;
        const auto beforeLatent=latentTicks;auto candidate=before;auto latent=latentTicks;QJsonArray clipped;
        for(std::size_t i=0;i+1<candidate.size();++i){const double proposed=latent[i]+increments[i]*Frequency();
            const double bounded=std::clamp(proposed,1.,double(config.maximumDelayTicks));
            if(proposed!=bounded)clipped.append(int(i));latent[i]=bounded;
            candidate[i]=unsigned(std::clamp(std::floor(bounded+.5),1.,double(config.maximumDelayTicks)));}
        Need(candidate.back()==before.back(),"axone_local_fixed_reference_proposal");
        bool changed=false;if(config.plasticityEnabled){
            if(candidate!=before){Check();changed=authority.editDelays(candidate);Need(changed && CurrentTicks()==candidate,"axone_local_batch_edit_readback_failed");
                ++epoch;revision=Revision();}
            latentTicks=latent;
        }
        editJournal.append(QJsonObject{{"learning_presentation",int(localEpochs)},{"plasticity_enabled",config.plasticityEnabled},
            {"before_epoch",int(beforeEpoch)},{"before_revision",Text(beforeRevision)},{"before_latent_ticks",Numbers(beforeLatent)},
            {"increments_s",Numbers(increments)},{"before_ticks",Ticks(before)},{"proposed_ticks",Ticks(candidate)},
            {"after_ticks",Ticks(CurrentTicks())},{"proposed_latent_ticks",Numbers(latent)},{"latent_ticks",Numbers(latentTicks)},{"clipped_paths",clipped},
            {"changed",changed},{"resulting_epoch",int(epoch)},{"resulting_revision",Text(revision)}});
    }
};

AxoneLocalTraining::AxoneLocalTraining(std::string runId,const AxoneNativeProbeBindings& physical,
    std::vector<UEPtr<NAxoneDelay>> delays,const AxoneLocalFeedbackBindings& feedback,
    AxoneLocalTrainingConfig config,AxoneLocalAuthority authority):implementation(std::make_unique<Impl>(std::move(runId),physical,feedback)){
    auto& s=*implementation;s.delays=std::move(delays);s.config=std::move(config);s.authority=std::move(authority);const auto& c=s.config;
    ValidateVerificationProtocol(c.protocol);const auto count=physical.paths.size();
    Need(!s.runId.empty() && physical.network && physical.dataset && physical.tree && physical.receiver && count>=2 && count<=16 &&
        s.delays.size()==count && feedback.routes.size()==count && c.rules.size()==count && c.sourceIsi.size()==count &&
        c.protocol.schemaVersion==3 && c.protocol.routing==ProbeRouting::AxoneFullBurst && c.protocol.inputs.size()==count,
        "axone_local_explicit_full_packet_bindings_required");
    ValidateAxoneLocalDiagnosticScope(c);
    Need(!c.diagnosticReferenceOnly || !feedback.cohort,"axone_local_diagnostic_cohort_not_supported");
    Need(s.Frequency()>0 && 1000000u%s.Frequency()==0,"axone_local_unsupported_native_clock");
    Need(c.maximumPresentations>=2*count+1 && c.maximumPresentations<=2048 && c.learningPresentations>=1 &&
        c.learningPresentations<=c.maximumPresentations-2*count && c.endTick>0 && c.endTick<=200000 &&
        c.maximumDelayTicks>=1 && c.maximumDelayTicks<=200000 &&
        std::isfinite(c.feedbackEventThreshold) && c.feedbackEventThreshold>0. && bool(s.authority.checkCurrent) && bool(s.authority.editDelays),
        "axone_local_invalid_budget_or_authority");
    Need(std::isfinite(c.tolerances.sync) && c.tolerances.sync>=0. && std::isfinite(c.tolerances.amplitudeAbsolute) &&
        c.tolerances.amplitudeAbsolute>=0. && std::isfinite(c.tolerances.amplitudeRelative) && c.tolerances.amplitudeRelative>=0.,"axone_local_invalid_tolerances");
    Need(c.feedbackMode==AxoneLocalFeedbackMode::PhysicalTeacher || c.feedbackMode==AxoneLocalFeedbackMode::ReceiverActivity,"axone_local_unknown_feedback_mode");
    if(c.feedbackMode==AxoneLocalFeedbackMode::PhysicalTeacher){
        Need(feedback.teacherDataset && feedback.teacherDataset->GetOwner()==physical.network && feedback.teacherDataset!=physical.dataset &&
            std::isfinite(c.teacherFirstIsi) && c.teacherFirstIsi>0.,"axone_local_teacher_dataset_required");
        s.teacher=feedback.teacherDataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(s.teacher),"axone_local_missing_teacher_generator");
        s.feedbackOrigin=&s.teacher->Output;
    }else{Need(!feedback.teacherDataset,"axone_local_self_mode_has_no_teacher");s.feedbackOrigin=&physical.receiver->Output;}
    std::vector<NameT> order;physical.network->GetComponentsList(order);
    const auto position=[&](UContainer* node){const auto at=std::find(order.begin(),order.end(),node->GetName());Need(at!=order.end(),"axone_local_aux_root_missing");return at-order.begin();};
    const auto receiverPosition=position(physical.receiver.Get());const auto originPosition=s.teacher?position(feedback.teacherDataset.Get()):receiverPosition;
    const auto last=order.empty()?std::string():order.back();
    Need(originPosition>=receiverPosition,"axone_local_feedback_origin_schedule");
    std::set<const NAxoneDelay*> privateDelays;std::set<const UContainer*> extra;
    if(s.teacher){Watch(UEPtr<UContainer>(feedback.teacherDataset.Get()),s.Frequency(),s.watched);extra.insert(feedback.teacherDataset.Get());}
    for(std::size_t i=0;i<count;++i){
        Need(s.delays[i] && privateDelays.insert(s.delays[i].Get()).second && physical.paths[i].id==c.protocol.inputs[i].id &&
            feedback.routes[i] && feedback.routes[i]->GetOwner()==physical.network && !privateDelays.count(feedback.routes[i].Get()) &&
            position(feedback.routes[i].Get())>originPosition && feedback.routes[i]->GetName()!=last,"axone_local_feedback_route_scope_or_schedule");
        const double delay=feedback.routes[i]->DelayTime.GetData();Need(std::isfinite(delay) && delay>=0. && delay<=double(c.endTick)/s.Frequency(),"axone_local_feedback_delay_domain");
        if(extra.insert(feedback.routes[i].Get()).second)Watch(UEPtr<UContainer>(feedback.routes[i].Get()),s.Frequency(),s.watched);
        s.rules.emplace_back(c.rules[i]);
    }
    for(const auto& route:feedback.routes)Need(!privateDelays.count(route.Get()),"axone_local_feedback_aliases_editable_delay");
    for(auto* node:{static_cast<UContainer*>(physical.dataset.Get()),static_cast<UContainer*>(physical.tree.Get()),static_cast<UContainer*>(physical.receiver.Get())})
        extra.insert(node);
    Need(feedback.retainedReceivers.size()<=15,"axone_local_retained_receiver_count");
    for(const auto& other:feedback.retainedReceivers){
        Need(other.network.Get()==physical.network.Get() && other.dataset.Get()==physical.dataset.Get() &&
            other.tree.Get()==physical.tree.Get() && other.receiver && other.receiver->GetOwner().Get()==physical.network.Get() &&
            extra.insert(other.receiver.Get()).second && other.paths.size()>=2 && other.paths.size()<=16,
            "axone_local_invalid_retained_receiver_scope");
        const auto snapshot=InspectAxoneNativeModel(other);
        Impl::RetainedReceiver item;item.receiver=other.receiver.Get();item.identity=other.receiver->ObserveIdentity();
        std::set<std::string> ids;
        for(const auto& path:other.paths){
            auto terminal=physical.tree->GetPortComponent(path.port);
            Need(terminal && !path.id.empty() && ids.insert(path.id).second &&
                item.ports.emplace(&terminal->Output,Text(path.id)).second,
                "axone_local_invalid_retained_receiver_boundary");
        }
        item.observer=std::make_unique<NmsdkTools::ModelRevisionObserver>();
        item.revision=item.observer->Read(item.receiver.Get(),item.ports,true);
        Need(!item.revision.isEmpty() && item.revision==snapshot["receiver_sha256"].toString(),
            "axone_local_invalid_retained_receiver_identity");
        Watch(UEPtr<UContainer>(other.receiver.Get()),s.Frequency(),s.watched);
        s.retainedReceivers.push_back(std::move(item));
    }
    if(feedback.cohort)feedback.cohort->Check(physical,feedback);
    else{
        Need(order.size()==extra.size()+1,"axone_local_undeclared_network_root");
        for(int i=0;i<physical.network->GetNumComponents()-1;++i)
            Need(extra.count(physical.network->GetComponentByIndex(i).Get())==1,"axone_local_undeclared_network_participant");
    }
    const auto ticks=s.CurrentTicks();for(unsigned value:ticks)s.latentTicks.push_back(value);
    for(const auto& node:s.watched)s.lifetimes.push_back(node->ObserveLifecycle());
    s.expectedAux=s.Auxiliary();
    for(const auto& value:s.expectedAux["routes"].toArray()){
        s.expectedRouteRevisions.push_back(value.toObject()["sha256"].toString());
        s.routeObservers.push_back(std::make_unique<NmsdkTools::ModelRevisionObserver>());}
    if(s.teacher)s.expectedTeacherRevision=NmsdkTools::CanonicalModelDataSha256(s.expectedAux["teacher_normalized_model"]);
    s.revision=s.Revision();s.Check(true);
}
AxoneLocalTraining::~AxoneLocalTraining()=default;
std::optional<AxoneLocalPresentation> AxoneLocalTraining::Next(){
    auto& s=*implementation;Need(!s.probe.Running(),"axone_local_close_current_window_first");
    const auto publicRequest=[](const AxoneLocalPresentation& value){auto copy=value;copy.request.onSample={};return copy;};
    if(s.terminal)return {};if(s.pending)return publicRequest(*s.pending);
    if(s.config.diagnosticReferenceOnly && s.requested){
        s.End("DiagnosticReferenceOnly","diagnostic_single_reference_boundary");return {};
    }
    try{
        s.Check(true);Need(s.requested<s.config.maximumPresentations,"axone_local_presentation_budget_overrun");
        AxoneLocalPresentation p;p.purpose=s.state;p.inputIndex=s.state=="CapturingReferences"?s.referenceIndex:s.state=="FinalVerification"?s.finalIndex:0;
        if(s.state=="FinalVerification" && s.final && s.final->Status()==VerificationStatus::Collecting){const auto request=s.final->NextRequest();Need(request.has_value(),"axone_local_missing_final_request");
            p.inputIndex=request->inputIndex;p.request.runId=request->runId;p.request.trialId=request->trialId;
        }else{p.request.runId=s.runId;p.request.trialId="local-presentation"+std::to_string(s.requested);}
        p.request.protocol=s.config.protocol;p.request.inputId=s.physical.paths.at(p.inputIndex).id;p.request.modelEpoch=s.epoch;
        p.request.sourceIsi=s.config.sourceIsi;p.request.endTick=s.config.endTick;p.request.onSample=[&s](const AxoneNativeSample& value){s.Sample(value);};
        ++s.requested;s.sourceSeen=false;s.pending=p;return publicRequest(p);
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());throw;}
}
void AxoneLocalTraining::Begin(){
    auto& s=*implementation;Need(s.pending && !s.terminal && !s.probe.Running(),"axone_local_pending_request_required");
    try{
        s.Check(true);
        for(std::size_t i=0;i<s.watched.size();++i)Need(s.lifetimes[i].IsAlive() &&
            (s.watched[i]==s.teacher || !s.lifetimes[i].IsCurrent()),"axone_local_coordinator_must_reset_feedback_nodes");
        if(s.teacher)Need(s.feedback.teacherDataset->ResetDelay.GetData() && s.teacher->Frequency.GetData()==0.,"axone_local_fresh_teacher_reset_required");
        s.lifetimes.clear();for(const auto& node:s.watched){
            Need(node->IsReady() && node->IsInit() && node->GetTimeStep()==s.Frequency(),"axone_local_aux_not_ready_before_window");
            s.lifetimes.push_back(node->ObserveLifecycle());}
        s.increments.assign(s.rules.size(),0.);s.arrivalHigh.assign(s.rules.size(),false);s.feedbackHigh.assign(s.rules.size(),false);
        s.originSignal.clear();s.deliveredSignals.assign(s.rules.size(),{});s.eventJournal=QJsonArray{};
        const double time=s.physical.network->GetEnvironment()->GetTime().GetDoubleTime();for(auto& rule:s.rules)rule.ResetDynamics(time);
        const auto prepared=s.probe.Begin(s.physical,s.pending->request);Need(prepared.baseModelRevision==s.revision,"axone_local_probe_revision_mismatch");
        if(s.state=="FinalVerification" && s.final && s.final->Status()==VerificationStatus::Collecting)s.final->Arm(prepared);
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());throw;}
}
bool AxoneLocalTraining::Observe(){return implementation->probe.Observe();}
AxoneNativeProbeResult AxoneLocalTraining::Finish(){
    auto& s=*implementation;Need(s.pending && s.probe.Running(),"axone_local_running_window_required");
    auto result=s.probe.Finish();const auto p=*s.pending;s.pending.reset();
    if(s.config.diagnosticReferenceOnly){
        try{
            s.Check(true);s.AuxCheck(true,true);
            Need(p.purpose=="CapturingReferences" && p.inputIndex==0 && s.requested==1 && result.captureComplete,
                "axone_local_diagnostic_complete_first_reference_required");
            ++s.rawCompleted;
            if(result.packetPreserved && result.evidence.observation.valid)++s.completed;
            s.trialJournal.append(QJsonObject{{"kind","diagnostic_reference_capture"},{"purpose",Text(p.purpose)},
                {"input_index",int(p.inputIndex)},{"capture_complete",result.captureComplete},
                {"packet_preserved",result.packetPreserved},{"local_updates_allowed",false}});
            s.End("DiagnosticReferenceOnly",result.packetPreserved?"":"diagnostic_packet_not_preserved");
        }catch(const std::exception& error){s.End("InvalidObservation",error.what());}
        return result;
    }
    try{
        s.Check(true);s.AuxCheck(true,true);Need(result.captureComplete && result.packetPreserved,"axone_local_complete_physical_packet_required");s.FeedbackCoverage();++s.rawCompleted;
        const bool valid=result.evidence.observation.valid;
        if(valid)++s.completed;
        else for(const auto& why:result.evidence.observation.reasons)
            Need(why.rfind("burst_",0)==0 || why.rfind("peak_",0)==0,"axone_local_invalid_nondiagnostic_observation");
        s.trialJournal.append(QJsonObject{{"kind","presentation"},{"purpose",Text(p.purpose)},{"run_id",Text(p.request.runId)},
            {"trial_id",Text(p.request.trialId)},{"input_index",int(p.inputIndex)},{"epoch",int(s.epoch)},{"model_revision",Text(s.revision)},
            {"raw_complete",true},{"somatic_assignment_valid",valid},{"local_events",s.eventJournal}});
        if(s.state=="CapturingReferences"){
            s.referencesValid=s.referencesValid && valid;if(valid)s.initialEvidence.push_back(result.evidence);
            if(++s.referenceIndex==s.physical.paths.size()){
                if(s.referencesValid)s.references=CapturedReferences::Capture(s.config.protocol,s.initialEvidence);
                s.state="LocalPlasticity";}
        }else if(s.state=="LocalPlasticity"){
            ++s.localEpochs;s.Apply();if(s.localEpochs==s.config.learningPresentations)s.StartFinal();
        }else if(s.state=="FinalVerification"){
            if(s.final && s.final->Status()==VerificationStatus::Collecting)s.final->Consume(result.evidence.observation,s.revision);
            if(++s.finalIndex==s.physical.paths.size()){
                if(!s.final)s.End("MissingInitialReference","initial_somatic_assignment_unavailable");
                else{s.certificate=s.final->Certificate();
                    if(s.final->Status()==VerificationStatus::Exact && s.certificate && s.certificate->Exact())s.End("Exact","");
                    else if(s.final->Status()==VerificationStatus::OutsideTolerance)s.End("OutsideTolerance","bounded_local_epochs_finished");
                    else s.End("InvalidObservation","local_fresh_final_verification_rejected");}
            }
        }else throw std::invalid_argument("axone_local_unexpected_phase");
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());}
    return result;
}
void AxoneLocalTraining::Stop(const std::string& reason){auto& s=*implementation;Need(!reason.empty(),"axone_local_stop_reason_required");
    if(s.probe.Running())s.probe.Finish("external_stop");s.End("ExternalStop",reason);}
bool AxoneLocalTraining::Running()const{return implementation->probe.Running();}
bool AxoneLocalTraining::Terminal()const{return implementation->terminal;}
bool AxoneLocalTraining::IsTrained()const{
    const auto& s=*implementation;if(s.config.diagnosticReferenceOnly || !s.terminal || s.state!="Exact" || !s.references || !s.certificate)return false;
    try{s.Check();return s.certificate->Exact() && s.certificate->Matches(s.revision,*s.references,s.config.tolerances,ModelStateKind::LearnedSolo,s.epoch);}
    catch(const std::exception&){return false;}
}
unsigned AxoneLocalTraining::Requested()const{return implementation->requested;}
unsigned AxoneLocalTraining::Actual()const{return implementation->actual;}
unsigned AxoneLocalTraining::Completed()const{return implementation->completed;}
std::string AxoneLocalTraining::State()const{return implementation->state;}
std::string AxoneLocalTraining::Reason()const{return implementation->reason;}
AxoneTrainingPeerState AxoneLocalTraining::PeerState()const{
    const auto& s=*implementation;AxoneTrainingPeerState value;
    value.runId=s.runId;value.phase=s.state;value.revision=s.revision;value.requested=s.requested;value.actual=s.actual;
    value.completed=s.completed;value.rawCompleted=s.rawCompleted;value.epoch=s.epoch;value.localEpochs=s.localEpochs;value.terminal=s.terminal;
    value.presentationPrepared=bool(s.pending);value.presentationOpen=s.probe.Running();
    value.referenceCaptureFinished=s.referenceIndex==s.physical.paths.size()||s.terminal;
    value.safe=!s.probe.Running()&&!s.pending&&(s.terminal||s.state=="LocalPlasticity");
    value.referencesIdentity=s.references?&*s.references:nullptr;value.finalIdentity=s.final.get();
    value.certificateIdentity=s.certificate?&*s.certificate:nullptr;value.latentTicks=s.latentTicks;
    if(s.references){value.referenceRevision=s.references->InitialModelRevision();value.referenceInputs=s.references->Inputs();}
    return value;
}
void AxoneLocalTraining::ApplyPeerRevision(std::string revision,RDK::UContainer* changedReceiver){
    auto& s=*implementation;const auto before=PeerState();
    Need(before.safe&&revision==s.Revision(),"local_peer_requires_safe_verified_boundary");
    // Only the actor's bank may have changed. All other retained receivers
    // keep their previous exact revision; their observers are never rebased.
    for(auto& row:s.retainedReceivers)if(row.receiver.Get()==changedReceiver){
        Need(row.identity.IsCurrent(),"local_peer_retained_receiver_replaced");
        row.revision=row.observer->Read(row.receiver.Get(),row.ports,true);
        Need(!row.revision.isEmpty(),"local_peer_retained_receiver_invalid");
    }
    QJsonObject record{{"before_revision",Text(s.revision)},{"after_revision",Text(revision)},
        {"own_epoch",int(s.epoch)},{"local_epochs",int(s.localEpochs)},{"latent_ticks",Numbers(s.latentTicks)},
        {"references_recaptured",false},{"learning_restarted",false},{"certificate_rewritten",false}};
    s.revision.swap(revision);auto after=PeerState();after.revision=before.revision;
    Need(after==before,"local_peer_transition_changed_algorithm_history");s.peerTransitions.append(record);
}
QJsonObject AxoneLocalTraining::Report()const{
    const auto& s=*implementation;QJsonArray parameters;
    for(const auto& p:s.config.rules){
        QJsonObject item{{"trace_time_constant_s",p.traceTimeConstant},{"learning_rate_s",p.learningRate},
            {"desired_lead_s",p.desiredLead},{"declared_feedback_latency_s",p.feedbackLatency}};
        if(p.pairing==AxoneLocalPairing::LastArrivalBeforeFeedback)
            item["pairing"]="last_arrival_before_feedback";
        parameters.append(item);
    }
    QJsonObject result{{"kind","axone_local_training_attempt"},{"schema_version",1},{"run_id",Text(s.runId)},{"state",Text(s.state)},{"reason",Text(s.reason)},
        {"training_complete",IsTrained()},{"requested_presentations",int(s.requested)},{"actual_presentations",int(s.actual)},
        {"completed_observations",int(s.completed)},{"complete_physical_windows",int(s.rawCompleted)},{"maximum_presentations",int(s.config.maximumPresentations)},
        {"learning_presentations",int(s.localEpochs)},{"declared_learning_presentations",int(s.config.learningPresentations)},
        {"source_isi_s",Numbers(s.config.sourceIsi)},{"window_end_tick",int(s.config.endTick)},{"model_epoch",int(s.epoch)},
        {"maximum_delay_ticks",int(s.config.maximumDelayTicks)},{"frequency_hz",int(s.Frequency())},{"teacher_first_isi_s",s.config.teacherFirstIsi},
        {"current_model_revision",Text(s.revision)},{"feedback_context",s.expectedAux},{"feedback_event_threshold",s.config.feedbackEventThreshold},
        {"plasticity_enabled",s.config.plasticityEnabled},{"rules",parameters},{"journal",s.trialJournal},{"edit_journal",s.editJournal},{"peer_transitions",s.peerTransitions},
        {"normalization","frozen_receiving_banks"},{"rule_input_policy","actual_terminal_and_delivered_feedback_edges_only"},
        {"trace_reset_policy","fresh_traces_per_reset_presentation_fractional_delay_retained"},
        {"classification_evaluated",false},{"portable_training_proof",false},{"verification_protocol",EncodeVerificationProtocol(s.config.protocol)}};
    if(s.config.diagnosticReferenceOnly){
        result["diagnostic_reference_only"]=true;result["declared_teacher_amplitude"]=s.config.teacherAmplitude;
        result["local_updates_allowed"]=false;result["training_credential_allowed"]=false;
    }
    result["retained_receiver_count"]=int(s.retainedReceivers.size());
    result["physical_feedback_cohort_admission_used"]=bool(s.feedback.cohort);
    result["retained_receivers_checked_every_sample"]=true;
    std::size_t routeFull=0,routeHits=0;for(const auto& observer:s.routeObservers){routeFull+=observer->FullReads();routeHits+=observer->CacheHits();}
    result["feedback_identity_checks"]=QJsonObject{{"mode",s.config.feedbackRevisionObservers?"revision_observers":"full_reference"},
        {"every_sample_checked",true},{"forced_full_boundary_checks",true},
        {"route_full_reads",QString::number(qulonglong(routeFull))},{"route_cache_hits",QString::number(qulonglong(routeHits))},
        {"teacher_full_reads",QString::number(qulonglong(s.teacherObserver.FullReads()))},
        {"teacher_cache_hits",QString::number(qulonglong(s.teacherObserver.CacheHits()))},
        {"full_auxiliary_reads",QString::number(qulonglong(s.fullAuxiliaryReads))},
        {"teacher_normalizations",QString::number(qulonglong(s.teacherNormalizations))}};
    if(s.certificate)result["final_certificate"]=EncodeTrainingCertificate(*s.certificate);return result;
}
}
