#include "AxoneArborLocalSequence.h"
#include "ModelIdentity.h"
#include "NativeOperationChecks.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
QString Text(const std::string& value){return QString::fromStdString(value);}
bool Identifier(const std::string& value){
    const auto letter=[](char c){return(c>='A'&&c<='Z')||(c>='a'&&c<='z');};
    return !value.empty()&&value.size()<=40&&letter(value.front())&&
        std::all_of(value.begin(),value.end(),[&](char c){return letter(c)||(c>='0'&&c<='9')||c=='_';});
}
struct Life {UModuleIdentityObservation identity;UModuleLifecycleObservation lifecycle;};
void Watch(UContainer* node,std::vector<Life>& out){
    out.push_back({node->ObserveIdentity(),node->ObserveLifecycle()});
    for(int i=0;i<node->GetNumComponents();++i)Watch(node->GetComponentByIndex(i).Get(),out);
}
}
struct AxoneArborLocalSequence::Impl {
    std::string runId,phase="BetweenReceivers",reason,stopReason;
    std::string feedbackOriginPath;
    AxoneArborBindings bindings;std::vector<AxoneArborLocalSequenceItem> items;std::size_t ordinal=0;
    bool recovery=false;AxoneArborTrainingControllerResult active;AxoneLocalFeedbackBindings feedback;
    UModuleIdentityObservation ownerIdentity,treeIdentity,datasetIdentity,controllerIdentity;
    std::vector<UModuleIdentityObservation> receiverIdentities;
    std::vector<UEPtr<UContainer>> temporary;std::vector<UModuleIdentityObservation> temporaryIdentity;
    std::vector<std::string> temporaryNames;std::optional<AxoneLocalPresentation> pending;
    QJsonArray rows,windows;QJsonObject interrupted;
    void CheckOwner()const{
        Need(ownerIdentity.IsCurrent()&&treeIdentity.IsCurrent()&&datasetIdentity.IsCurrent(),"arbor_local_sequence_original_object_replaced");
        for(const auto& token:receiverIdentities)Need(token.IsCurrent(),"arbor_local_sequence_original_receiver_destroyed_or_replaced");
    }
    void CheckController()const{
        CheckOwner();Need(active.controller&&controllerIdentity.IsCurrent()&&active.controller->GetOwner().Get()==bindings.network.Get()&&
            bindings.network->GetComponentL<NNeuronAxoneTimeLearner>(active.controller->GetName(),true).Get()==active.controller.Get(),
            "arbor_local_sequence_controller_no_longer_owned");
    }
    void CheckTemporary()const{
        CheckOwner();Need(temporary.size()==temporaryIdentity.size()&&temporary.size()==temporaryNames.size(),"arbor_local_sequence_temporary_inventory");
        for(std::size_t i=0;i<temporary.size();++i)
            Need(temporaryIdentity[i].IsCurrent()&&temporary[i]->GetOwner().Get()==bindings.network.Get()&&
                bindings.network->GetComponentL<UContainer>(temporaryNames[i],true).Get()==temporary[i].Get(),
                "arbor_local_sequence_temporary_object_replaced");
    }
    template<class T> UEPtr<T> Add(const std::string& image,const std::string& name){
        auto raw=dynamic_pointer_cast<UContainer>(bindings.network->GetStorage()->TakeObject(image));auto node=dynamic_pointer_cast<T>(raw);
        try{
            Need(bool(node),"arbor_local_sequence_auxiliary_image_type");node->Name=name;
            node->SetEnvironment(bindings.network->GetEnvironment());node->UnInit();node->SetGlobalTimeStep(bindings.network->GetTimeStep());
            const auto id=bindings.network->AddComponent(raw);
            if(node->GetOwner().Get()==bindings.network.Get()){
                temporary.push_back(UEPtr<UContainer>(node.Get()));temporaryNames.push_back(name);temporaryIdentity.push_back(node->ObserveIdentity());
            }
            Need(id!=ForbiddenId&&node->GetOwner().Get()==bindings.network.Get(),"arbor_local_sequence_auxiliary_attach_failed");
            return node;
        }catch(...){
            if(raw&&!raw->GetOwner())bindings.network->GetStorage()->ReturnObject(raw);
            else recovery=true;
            throw;
        }
    }
    QJsonObject PhysicalSnapshot()const{
        CheckOwner();QJsonArray receivers,order;
        const auto source=bindings.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Need(bool(source),"arbor_local_sequence_missing_original_generator");
        const auto tree=NmsdkTools::IdentifyModel(bindings.tree.Get(),{{&source->Output,"source"}});
        const auto dataset=NmsdkTools::IdentifyModel(bindings.dataset.Get());
        const auto root=NmsdkTools::IdentifyModel(bindings.network.Get());
        Need(tree["valid"].toBool()&&dataset["valid"].toBool()&&root["valid"].toBool(),"arbor_local_sequence_invalid_physical_identity");
        const auto whole=root["model"].toObject();QJsonObject rootNode;for(const auto& value:whole["nodes"].toArray())
            if(value.toObject()["path"]==QJsonValue("$"))rootNode=value.toObject();
        Need(!rootNode.isEmpty(),"arbor_local_sequence_missing_owner_identity");rootNode.remove("child_order");
        std::set<std::string> helpers(temporaryNames.begin(),temporaryNames.end());
        if(active.controller)helpers.insert(active.controller->GetName());
        const auto isHelper=[&](const QString& path){for(const auto& name:helpers){const auto prefix=Text("$."+name);
            // ModelIdentity uses '.' for children and ':' before a property.
            if(path==prefix||path.startsWith(prefix+".")||path.startsWith(prefix+":"))return true;}return false;};
        QJsonArray retainedBindings;for(const auto& value:whole["bindings"].toArray()){
            const auto binding=value.toObject();if(isHelper(binding["target"].toString()))continue;
            Need(!isHelper(binding["source"].toString()),"arbor_local_sequence_temporary_output_drives_original_physics");retainedBindings.append(binding);
        }
        std::vector<NameT> actual;bindings.network->GetComponentsList(actual);
        for(const auto& name:actual)if(!helpers.count(name))order.append(Text(name));
        for(const auto& receiver:bindings.receivers){
            Need(receiver.receiver&&receiver.receiver->GetOwner().Get()==bindings.network.Get(),"arbor_local_sequence_original_receiver_replaced");
            NmsdkTools::ModelBoundarySources ports;
            for(const auto& path:receiver.paths){const auto terminal=bindings.tree->GetPortComponent(path.port);
                Need(terminal&&ports.emplace(&terminal->Output,Text(path.id)).second,"arbor_local_sequence_receiver_boundary");}
            const auto identity=NmsdkTools::IdentifyModel(receiver.receiver.Get(),ports);
            Need(identity["valid"].toBool(),"arbor_local_sequence_invalid_receiver_identity");
            receivers.append(QJsonObject{{"id",Text(receiver.id)},{"identity",identity}});
        }
        return {{"owner",rootNode},{"source",dataset},{"tree",tree},{"receivers",receivers},{"retained_order",order},{"retained_bindings",retainedBindings}};
    }
    std::vector<Life> PhysicalLives()const{
        std::vector<Life> out;Watch(bindings.dataset.Get(),out);Watch(bindings.tree.Get(),out);
        for(const auto& item:bindings.receivers)Watch(item.receiver.Get(),out);return out;
    }
    QJsonObject Cleanup(){
        CheckTemporary();if(active.controller)CheckController();
        const auto before=PhysicalSnapshot();const auto lives=PhysicalLives();const auto time=bindings.network->GetEnvironment()->GetTime().GetTime();
        if(active.controller){
            Need(!active.controller->IsPresentationOpen(),"arbor_local_sequence_cleanup_open_window");
            const auto removed=DetachAxoneArborTrainingController(bindings,*active.controller);
            recovery=recovery||removed.recoveryRequired;if(removed.detached)active.controller=0;
            Need(removed.detached&&removed.retainedPhysicsVerified&&!removed.recoveryRequired,"arbor_local_sequence_controller_detachment_failed");
        }
        CheckTemporary();
        for(const auto& route:feedback.routes){
            const auto sources=route->Input.GetDataSources();
            Need(sources.size()==1&&!route->Input.UsesExternalDataSource(),"arbor_local_sequence_feedback_cleanup_binding");
            Need(bindings.network->BreakLink(feedbackOriginPath,"Output",route->GetName(),"Input"),"arbor_local_sequence_feedback_unlink_failed");
            route->Input.DetachFrom();
        }
        // Remove only the actual network-owned helper identities checked above.
        // Neither the source, tree nor any original recipient enters this list.
        for(std::size_t i=temporary.size();i>0;--i){
            Need(temporaryIdentity[i-1].IsCurrent(),"arbor_local_sequence_helper_changed_during_cleanup");
            bindings.network->DelComponent(temporaryNames[i-1],true);
            Need(!bindings.network->GetComponentL<UContainer>(temporaryNames[i-1],true),"arbor_local_sequence_helper_deletion_failed");
        }
        temporary.clear();temporaryIdentity.clear();temporaryNames.clear();feedback.routes.clear();feedback.teacherDataset=0;
        Need(PhysicalSnapshot()==before&&bindings.network->GetEnvironment()->GetTime().GetTime()==time,
            "arbor_local_sequence_cleanup_changed_original_physics_or_clock");
        for(const auto& item:lives)Need(item.identity.IsCurrent()&&item.lifecycle.IsCurrent(),"arbor_local_sequence_cleanup_reinitialized_original_object");
        return {{"retained_physics_verified",true},{"retained_lifetimes_verified",true},{"clock_advanced",false},{"root_reset_performed",false}};
    }
};
AxoneArborLocalSequence::AxoneArborLocalSequence(std::string runId,const AxoneArborBindings& bindings,
    std::vector<AxoneArborLocalSequenceItem> items):implementation(std::make_unique<Impl>()){
    auto& s=*implementation;Need(!runId.empty()&&runId.size()<=120&&!items.empty()&&items.size()<=16,"arbor_local_sequence_invalid_run_or_count");
    NmsdkTools::InspectAxoneArborBindings(bindings);s.bindings=bindings;s.runId=std::move(runId);s.items=std::move(items);
    s.ownerIdentity=bindings.network->ObserveIdentity();s.treeIdentity=bindings.tree->ObserveIdentity();s.datasetIdentity=bindings.dataset->ObserveIdentity();
    for(const auto& receiver:bindings.receivers)s.receiverIdentities.push_back(receiver.receiver->ObserveIdentity());
    std::set<std::string> selected;const double frequency=bindings.network->GetTimeStep();
    for(const auto& item:s.items){
        const auto& c=item.training;const auto& q=item.controller;ValidateVerificationProtocol(c.protocol);const AxoneArborReceiverBinding* receiver=nullptr;
        for(const auto& candidate:bindings.receivers)if(candidate.id==q.receiverId)receiver=&candidate;
        const double ticks=std::floor(q.maximumInternodeDelay*frequency);
        Need(receiver&&selected.insert(q.receiverId).second&&q.controllerVersion==3&&Identifier(item.auxiliaryPrefix)&&
            std::isfinite(ticks)&&ticks>=1.&&ticks<=200000.&&c.maximumDelayTicks==unsigned(ticks)&&
            c.maximumPresentations==q.maximumPresentations&&c.sourceIsi.size()==receiver->paths.size()&&
            c.maximumPresentations<=2048&&c.rules.size()==receiver->paths.size()&&c.protocol.inputs.size()==receiver->paths.size()&&
            c.protocol.schemaVersion==3&&c.protocol.routing==ProbeRouting::AxoneFullBurst&&
            c.learningPresentations>=1&&c.maximumPresentations>=2*c.sourceIsi.size()+c.learningPresentations&&
            c.endTick>0&&c.endTick<=200000&&item.feedbackDelaySeconds.size()==receiver->paths.size(),
            "arbor_local_sequence_configuration_disagrees");
        ValidateAxoneLocalDiagnosticScope(c);
        Need(!c.diagnosticReferenceOnly || (s.items.size()==1 && s.bindings.receivers.size()==1),
            "arbor_local_sequence_diagnostic_single_receiver_required");
        Need(c.feedbackMode==AxoneLocalFeedbackMode::PhysicalTeacher||c.feedbackMode==AxoneLocalFeedbackMode::ReceiverActivity,
            "arbor_local_sequence_unknown_feedback_mode");
        for(double delay:item.feedbackDelaySeconds)
            Need(std::isfinite(delay)&&delay>=0.&&delay<=double(c.endTick)/frequency,"arbor_local_sequence_feedback_delay_domain");
        for(double gap:c.sourceIsi)Need(std::isfinite(gap)&&gap>=0.,"arbor_local_sequence_source_interval_domain");
        for(const auto& rule:c.rules){const AxoneLocalTimingRule validated(rule);(void)validated;}
        if(c.feedbackMode==AxoneLocalFeedbackMode::PhysicalTeacher)
            Need(std::isfinite(c.teacherFirstIsi)&&c.teacherFirstIsi>0.,"arbor_local_sequence_teacher_time_domain");
    }
    s.PhysicalSnapshot();
}
AxoneArborLocalSequence::~AxoneArborLocalSequence(){
    try{if(implementation&&(implementation->active.controller||!implementation->temporary.empty()))Stop("sequence_destroyed");}catch(...){}
}
void AxoneArborLocalSequence::StartNextReceiver(){
    auto& s=*implementation;Need(s.phase=="BetweenReceivers"&&s.ordinal<s.items.size()&&!s.active.controller&&s.temporary.empty(),"arbor_local_sequence_receiver_boundary_required");
    try{
        s.CheckOwner();NmsdkTools::InspectAxoneArborBindings(s.bindings);const auto before=s.PhysicalSnapshot();
        const auto operationMarker=s.bindings.network->OperationFailureSequence();
        const auto lives=s.PhysicalLives();const auto time=s.bindings.network->GetEnvironment()->GetTime().GetTime();
        const auto& item=s.items[s.ordinal];std::vector<std::string> names;
        if(item.training.feedbackMode==AxoneLocalFeedbackMode::PhysicalTeacher)names.push_back(item.auxiliaryPrefix+"_Teacher");
        for(std::size_t i=0;i<item.feedbackDelaySeconds.size();++i)names.push_back(item.auxiliaryPrefix+"_Feedback"+std::to_string(i));
        for(const auto& name:names)Need(name!=item.controller.controllerName&&!s.bindings.network->GetComponentL<UContainer>(name,true),"arbor_local_sequence_helper_name_collision");
        auto added=AttachAxoneArborTrainingController(s.bindings,item.controller);s.active=added;
        Need(added.attached&&!added.recoveryRequired,"arbor_local_sequence_controller_attachment_failed");
        s.controllerIdentity=s.active.controller->ObserveIdentity();s.feedback.retainedReceivers.clear();
        s.feedbackOriginPath=s.active.probeBindings.receiver->GetName();
        if(item.training.feedbackMode==AxoneLocalFeedbackMode::PhysicalTeacher){
            auto teacher=s.Add<NDatasetMatrix>("NDatasetMatrix",item.auxiliaryPrefix+"_Teacher");s.feedback.teacherDataset=teacher.Get();
            teacher->NumSamples=1;teacher->NumFeatures=1;teacher->MaxSpikesPerFeature=1;teacher->PulseGeneratorClassName="NPulseGeneratorTransit";
            MDMatrix<double> pattern;pattern.Assign(1,1,item.training.teacherFirstIsi);MDMatrix<int> classes;classes.Assign(1,1,1);
            teacher->MatrixData=pattern;teacher->MatrixClasses=classes;teacher->Iteration=0;
            teacher->TimeGeneration=double(item.training.endTick+4)/s.bindings.network->GetTimeStep()+1.;teacher->Build();
            teacher->StateGeneration=2;teacher->Delay=teacher->TimeGeneration.GetData()+1.;teacher->LoopSamples=false;teacher->AdvanceSampleAfterBurst=false;
            auto generator=teacher->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(generator),"arbor_local_sequence_missing_teacher_generator");
            const auto source=s.bindings.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
            generator->Amplitude=item.training.teacherAmplitude;generator->PulseLength=source->PulseLength.GetData();generator->FrequencyDeviation=0.;
            generator->UseTransitSignal=false;generator->UsePatternOutput=false;teacher->Init();teacher->Reset();
            s.temporaryIdentity.back()=teacher->ObserveIdentity();s.feedbackOriginPath=teacher->GetName()+".Generator1";
        }
        for(std::size_t i=0;i<item.feedbackDelaySeconds.size();++i){
            auto route=s.Add<NAxoneDelay>("NAxoneDelay",item.auxiliaryPrefix+"_Feedback"+std::to_string(i));
            route->DelayTime=item.feedbackDelaySeconds[i];route->Build();
            Need(s.bindings.network->CreateLink(s.feedbackOriginPath,"Output",route->GetName(),"Input"),"arbor_local_sequence_feedback_link_failed");
            route->Init();route->Reset();s.temporaryIdentity.back()=route->ObserveIdentity();s.feedback.routes.push_back(route);
        }
        Need(s.bindings.network->SetComponentPosition(s.active.controller->GetName(),s.bindings.network->GetNumComponents()-1),"arbor_local_sequence_controller_schedule");
        for(const auto& receiver:s.bindings.receivers)if(receiver.id!=item.controller.receiverId){
            AxoneNativeProbeBindings other;other.network=s.bindings.network.Get();other.dataset=s.bindings.dataset.Get();other.tree=s.bindings.tree.Get();
            other.receiver=receiver.receiver.Get();other.paths=receiver.paths;s.feedback.retainedReceivers.push_back(other);
        }
        Need(s.PhysicalSnapshot()==before&&s.bindings.network->GetEnvironment()->GetTime().GetTime()==time,"arbor_local_sequence_attachment_changed_original_physics_or_clock");
        for(const auto& node:lives)Need(node.identity.IsCurrent()&&node.lifecycle.IsCurrent(),"arbor_local_sequence_attachment_reinitialized_original_object");
        NmsdkTools::RequireNativeOperationsUnchanged(*s.bindings.network,operationMarker);
        s.CheckTemporary();s.windows=QJsonArray{};s.active.controller->BeginLocalTraining(s.runId+"_"+item.controller.receiverId,s.feedback,item.training);s.phase="Ready";
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
std::optional<AxoneArborLocalSequencePresentation> AxoneArborLocalSequence::Next(){
    auto& s=*implementation;Need(s.phase=="Ready"||s.phase=="Armed","arbor_local_sequence_next_closed_boundary_required");
    try{s.CheckController();s.CheckTemporary();s.pending=s.active.controller->NextLocalPresentation();
        if(!s.pending){s.phase="ReceiverComplete";return {};}
        s.phase="Armed";return AxoneArborLocalSequencePresentation{s.items[s.ordinal].controller.receiverId,s.ordinal,*s.pending};
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
void AxoneArborLocalSequence::Begin(){
    auto& s=*implementation;Need(s.phase=="Armed"&&bool(s.pending),"arbor_local_sequence_pending_presentation_required");
    try{s.CheckController();s.CheckTemporary();s.active.controller->BeginLocalPresentation();s.phase="Observing";}
    catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
AxoneNativeProbeResult AxoneArborLocalSequence::Finish(){
    auto& s=*implementation;Need(s.phase=="Observing"&&bool(s.pending),"arbor_local_sequence_open_presentation_required");
    try{s.CheckController();s.CheckTemporary();auto result=s.active.controller->FinishLocalPresentation();
        s.windows.append(QJsonObject{{"trial_id",Text(s.pending->request.trialId)},{"purpose",Text(s.pending->purpose)},
            {"capture_complete",result.captureComplete},{"packet_preserved",result.packetPreserved},{"observation_valid",result.evidence.observation.valid}});
        s.pending.reset();s.phase="Ready";return result;
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
void AxoneArborLocalSequence::CompleteReceiver(){
    auto& s=*implementation;Need(s.phase=="ReceiverComplete"&&s.active.controller&&!s.active.controller->IsPresentationOpen(),"arbor_local_sequence_terminal_receiver_required");
    try{s.CheckController();const auto report=s.active.controller->LocalTrainingReport();
        Need(report["current_model_revision"].toString()==NmsdkTools::CanonicalModelDataSha256(InspectAxoneNativeModel(s.active.probeBindings)),"arbor_local_sequence_terminal_model_changed");
        const auto cleanup=s.Cleanup();s.rows.append(QJsonObject{{"receiver_id",Text(s.items[s.ordinal].controller.receiverId)},
            {"training_at_closed_session",report},{"presentations",s.windows},{"cleanup",cleanup},{"fresh_joint_evaluation_required",true},{"classifier_accepted",false}});
        ++s.ordinal;s.phase=s.ordinal==s.items.size()?"Complete":"BetweenReceivers";
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
void AxoneArborLocalSequence::Stop(const std::string& reason){
    auto& s=*implementation;Need(!reason.empty(),"arbor_local_sequence_missing_stop_reason");if(s.reason.empty())s.reason=reason;s.stopReason=reason;
    try{
        if(s.active.controller){s.CheckController();s.interrupted["presentation_open"]=s.active.controller->IsPresentationOpen();
            try{s.interrupted["training_before_stop"]=s.active.controller->LocalTrainingReport();}catch(const std::exception& e){s.interrupted["report_unavailable_reason"]=e.what();}
            s.active.controller->CancelSession(reason);}
        if(s.active.controller||!s.temporary.empty())s.interrupted["cleanup"]=s.Cleanup();
        s.pending.reset();s.phase="Stopped";
    }catch(...){s.recovery=true;s.phase="Failed";throw;}
}
bool AxoneArborLocalSequence::Complete()const{return implementation->phase=="Complete";}
bool AxoneArborLocalSequence::RecoveryRequired()const{return implementation->recovery;}
QJsonObject AxoneArborLocalSequence::Report()const{
    const auto& s=*implementation;QJsonObject result{{"kind","axone_arbor_local_sequential_training"},{"schema_version",1},{"run_id",Text(s.runId)},
        {"phase",Text(s.phase)},{"reason",Text(s.reason)},{"stop_reason",Text(s.stopReason)},{"sessions_complete",Complete()},
        {"recovery_required",s.recovery},{"receiver_count",int(s.items.size())},{"completed_receivers",int(s.ordinal)},{"receivers",s.rows},
        {"interleaved",false},{"shared_plasticity",false},{"physical_steps_performed_by_coordinator",0},{"old_certificates_transferred",false},
        {"classification_evaluated",false},{"fresh_joint_evaluation_required",true},{"temporary_helpers_remaining",int(s.temporary.size())}};
    if(!s.interrupted.isEmpty())result["interrupted_session"]=s.interrupted;
    if(s.active.controller)try{s.CheckController();result["active_training"]=s.active.controller->LocalTrainingReport();}
        catch(const std::exception& e){result["active_report_unavailable_reason"]=e.what();}
    return result;
}
}
