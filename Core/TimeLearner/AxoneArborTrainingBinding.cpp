#include "AxoneArborTrainingBinding.h"
#include "AxoneTreeDependencies.h"
#include "ModelIdentity.h"
#include "NativeOperationChecks.h"
#include "../NAxoneDelay.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
bool Identifier(const std::string& value){
    const auto letter=[](char c){return (c>='a' && c<='z') || (c>='A' && c<='Z');};
    return !value.empty() && value.size()<=64 && letter(value.front()) &&
        std::all_of(value.begin(),value.end(),[&](char c){return letter(c) || (c>='0' && c<='9') || c=='_';});
}
struct Watched {UModuleIdentityObservation identity;UModuleLifecycleObservation lifecycle;};
void Watch(UContainer* node,std::vector<Watched>& out){
    out.push_back({node->ObserveIdentity(),node->ObserveLifecycle()});for(int i=0;i<node->GetNumComponents();++i)Watch(node->GetComponentByIndex(i).Get(),out);
}
QJsonObject WithoutController(const QJsonObject& full,const std::string& name){
    Need(full["valid"].toBool(),"arbor_training_invalid_retained_identity");
    auto model=full["model"].toObject();const auto prefix=QString::fromStdString("$."+name);QJsonArray nodes,caches;unsigned removed=0;
    const auto inside=[&](const QString& path){return path==prefix || path.startsWith(prefix+".");};
    for(const auto& entry:model["nodes"].toArray()){
        auto node=entry.toObject();const auto path=node["path"].toString();
        if(inside(path)){++removed;continue;}
        if(path=="$"){QJsonArray order;unsigned occurrences=0;
            for(const auto& child:node["child_order"].toArray())
                if(child.toString()==QString::fromStdString(name))++occurrences;else order.append(child);
            Need(occurrences==1,"arbor_training_controller_root_membership");node["child_order"]=order;}
        nodes.append(node);
    }
    Need(removed==1,"arbor_training_controller_must_have_no_physical_children");
    for(const auto& entry:model["caches"].toArray())if(!inside(entry.toObject()["path"].toString()))caches.append(entry);
    // The controller has no signal connections. A new connection is never
    // filtered away to make the old physical model appear unchanged.
    model["nodes"]=nodes;model["caches"]=caches;return model;
}
}

namespace {
AxoneArborTrainingControllerResult AttachControllerImpl(
    const AxoneArborBindings& b,const AxoneArborTrainingControllerSpec& s,
    const QJsonObject* inspectedPassiveArbor){
    AxoneArborTrainingControllerResult result;auto& report=result.report;
    report={{"kind","axone_arbor_training_controller_attachment"},{"schema_version",1},
        {"attached",false},{"training_performed",false},{"classification_evaluated",false},
        {"shared_parameters_edited",false},{"root_reset_performed",false},{"clock_advanced",false},
        {"delay_authority_acquired",false},{"old_certificates_reused",false}};
    UEPtr<NNeuronAxoneTimeLearner> added;UEPtr<UContainer> pending;UModuleIdentityObservation addedIdentity;
    QJsonObject before;std::vector<Watched> retained;ULongTime time=0;
    try{
        const auto description=inspectedPassiveArbor?*inspectedPassiveArbor:NmsdkTools::InspectAxoneArborBindings(b);
        Need(Identifier(s.controllerName) && !s.receiverId.empty() && (s.controllerVersion==2 || s.controllerVersion==3) &&
            s.maximumPresentations>=4 && s.maximumPresentations<=2048 &&
            std::isfinite(s.maximumInternodeDelay) && s.maximumInternodeDelay>0. &&
            std::isfinite(s.alignmentTolerance) && s.alignmentTolerance>=0.,"arbor_training_invalid_controller_spec");
        Need(!b.network->GetComponentL<UContainer>(s.controllerName,true),"arbor_training_controller_name_collision");
        const auto frequency=b.network->GetTimeStep();const auto maximumTicks=std::floor(s.maximumInternodeDelay*frequency);
        Need(maximumTicks>=1 && maximumTicks<=1000000.,"arbor_training_delay_buffer_bound");
        const AxoneArborReceiverBinding* selected=nullptr;
        for(const auto& receiver:b.receivers)if(receiver.id==s.receiverId)selected=&receiver;
        Need(selected && s.maximumPresentations>=2*selected->paths.size(),"arbor_training_missing_receiver_or_presentation_bound");
        const auto topology=NAxoneTreeChain::ParseTopology(b.tree->Topology.GetData());QJsonArray bindings,paths;
        std::vector<UEPtr<UContainer>> changed;std::set<std::string> leaves;
        auto& view=result.probeBindings;view.network=b.network.Get();view.dataset=b.dataset.Get();view.tree=b.tree.Get();view.receiver=selected->receiver.Get();
        for(std::size_t i=0;i<selected->paths.size();++i){const auto& path=selected->paths[i];
            const auto leaf=topology.ports.at(path.port);
            Need(leaves.insert(leaf).second && path.somaPath=="Soma"+std::to_string(i+1),"arbor_training_nonstandard_or_aliased_path");
            for(const auto& section:topology.sections)Need(section.parent!=leaf,"arbor_training_editable_terminal_not_leaf");
            auto chain=dynamic_pointer_cast<NAxoneChainAndDelay>(b.tree->GetPortComponent(path.port));
            Need(chain && chain->NumNodes.GetData()>=2,"arbor_training_terminal_requires_chain_and_delay");
            auto delay=chain->GetComponentL<NAxoneDelay>("Delay1",true);
            Need(delay && std::isfinite(delay->DelayTime.GetData()) && std::floor(delay->DelayTime.GetData()*frequency)>=1 &&
                std::floor(delay->DelayTime.GetData()*frequency)<=maximumTicks,"arbor_training_initial_delay_outside_bound");
            for(const auto& other:b.receivers)for(const auto& otherPath:other.paths)
                if(other.id!=selected->id)Need(b.tree->GetPortComponent(otherPath.port)!=chain,"arbor_training_terminal_shared_by_receivers");
            changed.push_back(delay.Get());
            bindings.append(QJsonObject{{"port",QString::fromStdString(path.port)},{"membrane",QString::fromStdString(path.membranePath)},{"internode",1}});
            view.paths.push_back({"axon_"+path.port,path.port,path.membranePath,path.somaPath});
            paths.append(QJsonObject{{"arbor_path_id",QString::fromStdString(path.id)},{"training_path_id",QString::fromStdString("axon_"+path.port)},
                {"port",QString::fromStdString(path.port)},{"delay",QString::fromStdString(leaf+".Delay1")}});
        }
        const auto dependencies=DiscoverAxoneTreeDependencies(*b.network,*b.tree,changed);
        Need(dependencies.complete && dependencies.feedForwardSafe && dependencies.affectedReceivers.size()==1 &&
            dependencies.affectedReceivers.front()==selected->receiver,"arbor_training_unlisted_terminal_dependency");
        // The current learner deliberately accepts section outputs only. Do
        // not silently rewire a receiver that uses the primary tree alias.
        const auto receivers=description["receivers"].toArray();
        for(const auto& value:receivers)if(value.toObject()["id"]==QString::fromStdString(s.receiverId))
            for(const auto& path:value.toObject()["paths"].toArray())
                Need(path.toObject()["source_endpoint"]==QJsonValue("section_output"),"arbor_training_primary_alias_requires_explicit_adapter");
        before=NmsdkTools::IdentifyModel(b.network.Get());Need(before["valid"].toBool(),"arbor_training_invalid_initial_identity");
        time=b.network->GetEnvironment()->GetTime().GetTime();
        for(int i=0;i<b.network->GetNumComponents();++i)Watch(b.network->GetComponentByIndex(i).Get(),retained);
        std::vector<NameT> order;b.network->GetComponentsList(order);const auto marker=b.network->OperationFailureSequence();
        pending=dynamic_pointer_cast<UContainer>(b.network->GetStorage()->TakeObject("NNeuronAxoneTimeLearner"));
        auto candidate=dynamic_pointer_cast<NNeuronAxoneTimeLearner>(pending);
        Need(bool(candidate),"arbor_training_controller_image_type");
        candidate->Name=s.controllerName;candidate->SetEnvironment(b.network->GetEnvironment());candidate->UnInit();candidate->SetGlobalTimeStep(frequency);
        Need(b.network->AddComponent(pending)!=ForbiddenId,"arbor_training_attach_failed");
        added=candidate;pending=0;addedIdentity=added->ObserveIdentity();
        added->ControllerVersion=s.controllerVersion;added->SourcePath=b.dataset->GetName()+".Generator1";
        added->TreePath=b.tree->GetName();added->ReceiverPath=selected->receiver->GetName();
        added->MaximumPresentations=int(s.maximumPresentations);added->MaximumInternodeDelay=s.maximumInternodeDelay;
        added->AlignmentTolerance=s.alignmentTolerance;
        added->PathBindings=QJsonDocument(QJsonObject{{"schema_version",1},{"paths",bindings}}).toJson(QJsonDocument::Compact).toStdString();
        const auto localMarker=added->OperationFailureSequence();added->Build();added->Init();added->Reset();
        Need(added->IsInit() && added->IsReady() && added->GetTimeStep()==frequency,"arbor_training_controller_not_ready");
        NmsdkTools::RequireNativeOperationsUnchanged(*added,localMarker);NmsdkTools::RequireNativeOperationsUnchanged(*b.network,marker);
        // Initialization changes the new controller's identity legitimately.
        addedIdentity=added->ObserveIdentity();std::vector<NameT> actual;b.network->GetComponentsList(actual);order.push_back(s.controllerName);
        Need(actual==order,"arbor_training_existing_scheduler_order_changed");
        for(const auto& item:retained)Need(item.identity.IsCurrent() && item.lifecycle.IsCurrent(),"arbor_training_existing_object_reinitialized");
        Need(b.network->GetEnvironment()->GetTime().GetTime()==time &&
            WithoutController(NmsdkTools::IdentifyModel(b.network.Get()),s.controllerName)==before["model"].toObject(),
            "arbor_training_existing_physics_or_clock_changed");
        report["receiver_id"]=QString::fromStdString(s.receiverId);report["path_mapping"]=paths;report["dependencies"]=dependencies.evidence;
        report["retained_physics_verified"]=true;report["retained_lifetimes_verified"]=true;report["controller_name"]=QString::fromStdString(s.controllerName);
        report["controller_version"]=s.controllerVersion;report["attached"]=true;result.attached=true;result.controller=added;
    }catch(const std::exception& error){
        report["reason"]=error.what();
        if(pending){
            // Return a private factory object only if it never entered a root.
            // A partially attached object is an unresolved live mutation.
            if(pending->GetOwner()){result.recoveryRequired=true;report["reason"]="arbor_training_partial_factory_attachment";}
            else try{b.network->GetStorage()->ReturnObject(pending);pending=0;}catch(...){result.recoveryRequired=true;}
        }
        if(added){
            try{
                Need(addedIdentity.IsCurrent() && added->GetOwner()==b.network &&
                    b.network->GetComponentL<NNeuronAxoneTimeLearner>(s.controllerName,true)==added,"arbor_training_cannot_remove_foreign_controller");
                added->CancelSession("attachment_failed");b.network->DelComponent(s.controllerName,true);added=0;
                result.physicalRollbackVerified=b.network->GetEnvironment()->GetTime().GetTime()==time &&
                    NmsdkTools::IdentifyModel(b.network.Get())==before;
                for(const auto& item:retained)result.physicalRollbackVerified=result.physicalRollbackVerified && item.identity.IsCurrent() && item.lifecycle.IsCurrent();
            }catch(...){result.physicalRollbackVerified=false;}
            result.recoveryRequired=!result.physicalRollbackVerified;
        }
        result.probeBindings.network=0;result.probeBindings.dataset=0;result.probeBindings.tree=0;result.probeBindings.receiver=0;result.probeBindings.paths.clear();
    }
    report["physical_rollback_verified"]=result.physicalRollbackVerified;report["recovery_required"]=result.recoveryRequired;return result;
}
}
AxoneArborTrainingControllerResult AttachAxoneArborTrainingController(
    const AxoneArborBindings& b,const AxoneArborTrainingControllerSpec& s){
    return AttachControllerImpl(b,s,nullptr);
}
AxoneArborTrainingDetachmentResult DetachAxoneArborTrainingController(
    const AxoneArborBindings& b,NNeuronAxoneTimeLearner& controller){
    AxoneArborTrainingDetachmentResult result;auto& report=result.report;bool removing=false;
    report={{"kind","axone_arbor_training_controller_detachment"},{"schema_version",1},
        {"detached",false},{"root_reset_performed",false},{"clock_advanced",false},{"old_certificates_reused",false}};
    try{
        Need(b.network && controller.GetOwner()==b.network &&
            b.network->GetComponentL<NNeuronAxoneTimeLearner>(controller.GetName(),true).Get()==&controller,
            "arbor_training_detach_foreign_controller");
        Need(!controller.IsPresentationOpen(),"arbor_training_detach_open_presentation");
        const auto token=controller.ObserveIdentity();const auto name=controller.GetName();
        const auto before=WithoutController(NmsdkTools::IdentifyModel(b.network.Get()),name);
        const auto time=b.network->GetEnvironment()->GetTime().GetTime();std::vector<Watched> retained;
        for(int i=0;i<b.network->GetNumComponents();++i){auto node=b.network->GetComponentByIndex(i);
            if(node.Get()!=&controller)Watch(node.Get(),retained);}
        controller.CancelSession("closed_arbor_training_detachment");
        Need(token.IsCurrent() && controller.GetOwner()==b.network,"arbor_training_detach_identity_changed");
        removing=true;b.network->DelComponent(name,true);result.detached=true;
        const auto after=NmsdkTools::IdentifyModel(b.network.Get());
        Need(after["valid"].toBool() && after["model"].toObject()==before &&
            b.network->GetEnvironment()->GetTime().GetTime()==time,"arbor_training_detach_changed_retained_physics");
        for(const auto& item:retained)Need(item.identity.IsCurrent() && item.lifecycle.IsCurrent(),
            "arbor_training_detach_reinitialized_retained_object");
        result.retainedPhysicsVerified=true;
    }catch(const std::exception& error){report["reason"]=error.what();result.recoveryRequired=removing;}
    report["detached"]=result.detached;report["retained_physics_verified"]=result.retainedPhysicsVerified;
    report["recovery_required"]=result.recoveryRequired;return result;
}

struct AxoneArborTrainingCohort::Impl {
    std::string runId,phase="Idle",reason;
    AxoneArborBindings bindings;std::vector<AxoneArborTrainingControllerSpec> specs;
    std::vector<AxoneArborTrainingControllerResult> controllers;
    std::vector<UModuleIdentityObservation> controllerIdentities;
    UModuleIdentityObservation ownerIdentity;
    unsigned frequency=0;
    std::vector<NameT> expectedOrder;
    QJsonArray attachments,detachments,sessions;
    bool recovery=false,attachmentRollbackVerified=false;
    void Check()const{
        Need(ownerIdentity.IsCurrent(),"arbor_cohort_owner_destroyed_or_replaced");
        Need(bindings.network->GetEnvironment()&&bindings.network->GetEnvironment()->GetModel()==bindings.network&&
            bindings.network->GetTimeStep()==frequency,"arbor_cohort_root_environment_or_clock_changed");
        std::vector<NameT> order;bindings.network->GetComponentsList(order);
        Need(order==expectedOrder,"arbor_cohort_network_membership_or_order_changed");
        Need(controllers.size()==controllerIdentities.size(),"arbor_cohort_controller_inventory");
        for(std::size_t i=0;i<controllers.size();++i){
            Need(controllerIdentities[i].IsCurrent(),"arbor_cohort_controller_destroyed_or_replaced");
            const auto node=controllers[i].controller;
            Need(node&&node->GetName()==specs[i].controllerName&&node->GetOwner()==bindings.network&&
                bindings.network->GetComponentL<NNeuronAxoneTimeLearner>(specs[i].controllerName,true)==node,
                "arbor_cohort_controller_no_longer_owned");
        }
    }
    QJsonObject PhysicalModel()const{
        Check();auto full=NmsdkTools::IdentifyModel(bindings.network.Get());
        Need(full["valid"].toBool(),"arbor_cohort_invalid_physical_model");
        for(const auto& item:controllers){
            const auto model=WithoutController(full,item.controller->GetName());
            full=QJsonObject{{"valid",true},{"model",model}};
        }
        return full["model"].toObject();
    }
    void RecordSession(std::size_t i,const char* stage){
        auto node=controllers[i].controller;QJsonObject row{{"receiver_id",QString::fromStdString(specs[i].receiverId)},
            {"stage",stage},{"presentation_open",node->IsPresentationOpen()},{"classifier_accepted",false}};
        try{
            if(specs[i].controllerVersion==2)row["training"]=node->ManagedTrainingReport();
            else row["training"]=node->LocalTrainingReport();
        }catch(const std::exception& error){row["training_report_unavailable_reason"]=error.what();}
        sessions.append(row);
    }
    void RemoveClosed(bool recordSessions){
        Check();for(const auto& item:controllers)Need(!item.controller->IsPresentationOpen(),"arbor_cohort_detach_open_presentation");
        const auto physical=PhysicalModel();const auto time=bindings.network->GetEnvironment()->GetTime().GetTime();
        std::set<UContainer*> own;for(const auto& item:controllers)own.insert(item.controller.Get());
        std::vector<Watched> retained;
        for(int i=0;i<bindings.network->GetNumComponents();++i){auto node=bindings.network->GetComponentByIndex(i);
            if(!own.count(node.Get()))Watch(node.Get(),retained);}
        if(recordSessions)for(std::size_t i=0;i<controllers.size();++i)RecordSession(i,"before_detach");
        while(!controllers.empty()){
            Check();const auto detached=DetachAxoneArborTrainingController(bindings,*controllers.back().controller);
            detachments.append(detached.report);recovery=recovery||detached.recoveryRequired;
            if(detached.detached){controllers.pop_back();controllerIdentities.pop_back();expectedOrder.pop_back();}
            Need(detached.detached&&detached.retainedPhysicsVerified&&!detached.recoveryRequired,"arbor_cohort_controller_detachment_failed");
        }
        Check();const auto after=NmsdkTools::IdentifyModel(bindings.network.Get());
        Need(after["valid"].toBool()&&after["model"].toObject()==physical&&
            bindings.network->GetEnvironment()->GetTime().GetTime()==time,"arbor_cohort_detachment_changed_physics_or_clock");
        for(const auto& item:retained)Need(item.identity.IsCurrent()&&item.lifecycle.IsCurrent(),"arbor_cohort_detachment_reinitialized_original_object");
    }
};
AxoneArborTrainingCohort::AxoneArborTrainingCohort(std::string runId,const AxoneArborBindings& bindings,
    std::vector<AxoneArborTrainingControllerSpec> specs):implementation(std::make_unique<Impl>()){
    Need(!runId.empty()&&runId.size()<=120&&!specs.empty()&&specs.size()<=16,"arbor_cohort_invalid_run_or_count");
    auto& s=*implementation;s.runId=std::move(runId);s.bindings=bindings;s.specs=std::move(specs);
}
AxoneArborTrainingCohort::~AxoneArborTrainingCohort(){
    try{if(implementation&&!implementation->controllers.empty())Cancel("cohort_destroyed");}catch(...){}
}
bool AxoneArborTrainingCohort::Attach(){
    auto& s=*implementation;Need(s.phase=="Idle","arbor_cohort_attachment_already_attempted");s.phase="Attaching";
    QJsonObject before;std::vector<Watched> retained;ULongTime time=0;
    try{
        const auto description=NmsdkTools::InspectAxoneArborBindings(s.bindings);
        std::set<std::string> receivers,names,declared;
        for(const auto& item:s.bindings.receivers)declared.insert(item.id);
        for(const auto& spec:s.specs)Need(declared.count(spec.receiverId)&&receivers.insert(spec.receiverId).second&&
            Identifier(spec.controllerName)&&names.insert(spec.controllerName).second&&
            (spec.controllerVersion==2||spec.controllerVersion==3),"arbor_cohort_unknown_duplicate_or_invalid_controller");
        before=NmsdkTools::IdentifyModel(s.bindings.network.Get());Need(before["valid"].toBool(),"arbor_cohort_invalid_initial_identity");
        s.ownerIdentity=s.bindings.network->ObserveIdentity();s.frequency=s.bindings.network->GetTimeStep();s.bindings.network->GetComponentsList(s.expectedOrder);
        time=s.bindings.network->GetEnvironment()->GetTime().GetTime();
        for(int i=0;i<s.bindings.network->GetNumComponents();++i)Watch(s.bindings.network->GetComponentByIndex(i).Get(),retained);
        for(const auto& spec:s.specs){
            const auto attached=AttachControllerImpl(s.bindings,spec,&description);s.attachments.append(attached.report);
            s.recovery=s.recovery||attached.recoveryRequired;
            if(attached.attached){s.controllers.push_back(attached);s.controllerIdentities.push_back(attached.controller->ObserveIdentity());s.expectedOrder.push_back(spec.controllerName);}
            Need(attached.attached&&!attached.recoveryRequired,"arbor_cohort_controller_attachment_failed");
            s.Check();Need(s.PhysicalModel()==before["model"].toObject()&&s.bindings.network->GetEnvironment()->GetTime().GetTime()==time,
                "arbor_cohort_attachment_changed_original_physics_or_clock");
            for(const auto& item:retained)Need(item.identity.IsCurrent()&&item.lifecycle.IsCurrent(),"arbor_cohort_attachment_reinitialized_original_object");
        }
        s.phase="Attached";return true;
    }catch(const std::exception& error){
        s.reason=error.what();
        if(!s.controllers.empty()){
            try{s.RemoveClosed(false);const auto after=NmsdkTools::IdentifyModel(s.bindings.network.Get());
                s.attachmentRollbackVerified=after==before&&s.bindings.network->GetEnvironment()->GetTime().GetTime()==time;
                for(const auto& item:retained)s.attachmentRollbackVerified=s.attachmentRollbackVerified&&item.identity.IsCurrent()&&item.lifecycle.IsCurrent();
                s.recovery=s.recovery||!s.attachmentRollbackVerified;
            }catch(...){s.recovery=true;}
        }
        s.phase=s.recovery?"RecoveryRequired":"Rejected";return false;
    }
}
const std::vector<AxoneArborTrainingControllerResult>& AxoneArborTrainingCohort::Controllers()const{
    const auto& s=*implementation;Need(s.phase=="Attached","arbor_cohort_not_attached");s.Check();return s.controllers;
}
bool AxoneArborTrainingCohort::Detach(){
    auto& s=*implementation;Need(s.phase=="Attached","arbor_cohort_closed_attachment_required");
    // Do not cancel another closed session if any recipient is still observing.
    try{s.Check();for(const auto& item:s.controllers)if(item.controller->IsPresentationOpen()){
            s.reason="arbor_cohort_detach_open_presentation";return false;}}
    catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="RecoveryRequired";return false;}
    try{s.RemoveClosed(true);s.phase="Detached";return true;}
    catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="RecoveryRequired";return false;}
}
bool AxoneArborTrainingCohort::Cancel(const std::string& reason){
    Need(!reason.empty(),"arbor_cohort_missing_cancellation_reason");auto& s=*implementation;
    if(s.controllers.empty())return !s.recovery;
    try{s.Check();for(std::size_t i=0;i<s.controllers.size();++i){s.RecordSession(i,"before_cancel");s.controllers[i].controller->CancelSession(reason);s.RecordSession(i,"after_cancel");}
        s.RemoveClosed(false);s.reason=reason;s.phase="Cancelled";return !s.recovery;
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="RecoveryRequired";return false;}
}
bool AxoneArborTrainingCohort::Attached()const{return implementation->phase=="Attached";}
bool AxoneArborTrainingCohort::RecoveryRequired()const{return implementation->recovery;}
QJsonObject AxoneArborTrainingCohort::Report()const{
    const auto& s=*implementation;return {{"kind","axone_arbor_training_controller_cohort"},{"schema_version",1},
        {"run_id",QString::fromStdString(s.runId)},{"phase",QString::fromStdString(s.phase)},{"reason",QString::fromStdString(s.reason)},
        {"attached",Attached()},{"recovery_required",s.recovery},{"attachment_rollback_verified",s.attachmentRollbackVerified},
        {"declared_controllers",int(s.specs.size())},{"controllers_remaining",int(s.controllers.size())},
        {"attachments",s.attachments},{"detachments",s.detachments},{"sessions",s.sessions},
        {"physical_steps_performed_by_cohort",0},{"delay_authority_acquired_on_attachment",false},
        {"interleaved_training_performed",false},{"shared_plasticity_performed",false},{"classifier_accepted",false},
        {"partial_probe_result_retained_by_cohort",false},{"sample_sink_remains_callers_responsibility",true},
        {"foreign_revision_bypass_permitted",false},{"fresh_joint_evaluation_required",true}};
}
}
