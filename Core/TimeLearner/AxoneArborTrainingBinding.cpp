#include "AxoneArborTrainingBinding.h"
#include "AxoneTreeDependencies.h"
#include "ModelIdentity.h"
#include "NativeOperationChecks.h"
#include "NativeCalculationPolicy.h"
#include "../NAxoneDelay.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>
#include <limits>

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
        Need(!controller.IsPresentationOpen()&&!controller.IsPrivateMutationOpen(),"arbor_training_detach_open_presentation_or_mutation");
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

#include "AxoneArborFeedbackCohort.inc"

namespace {
struct PrivateStepLife {bool alive=true;std::uint64_t serial=0;};
struct PrivateStepWatch {
    UEPtr<UContainer> node;UModuleIdentityObservation identity;std::vector<NameT> children;
    UContainer* receivingRoot=nullptr;
};
void WatchPrivateStep(UContainer* node,UNet* network,std::vector<PrivateStepWatch>& rows,UContainer* receiver=nullptr){
    if(dynamic_cast<NPulseNeuron*>(node)&&node->GetOwner().Get()==network)receiver=node;
    PrivateStepWatch row;row.node=node;row.identity=node->ObserveIdentity();row.receivingRoot=receiver;node->GetComponentsList(row.children);rows.push_back(std::move(row));
    for(int i=0;i<node->GetNumComponents();++i)WatchPrivateStep(node->GetComponentByIndex(i).Get(),network,rows,receiver);
}
void CheckPrivateIdentities(const std::vector<PrivateStepWatch>& rows,UContainer* changedReceiver,unsigned frequency){
    for(const auto& row:rows){
        if(changedReceiver&&row.receivingRoot==changedReceiver&&row.node.Get()!=changedReceiver)continue;
        Need(row.identity.IsCurrent(),"private_step_unowned_object_replaced");
        Need(row.node->IsReady()&&row.node->IsInit()&&row.node->GetTimeStep()==frequency,"private_step_readiness_or_clock_changed");
        if(row.node->GetOwner())RequireNativeCalculationScheduleNode(*row.node);
        if(row.node.Get()!=changedReceiver){std::vector<NameT> children;row.node->GetComponentsList(children);
            Need(children==row.children,"private_step_unowned_nested_order_changed");}
    }
}
QJsonObject PrivateControllerConfig(const NNeuronAxoneTimeLearner& node){
    return {{"version",node.ControllerVersion.GetData()},{"source",QString::fromStdString(node.SourcePath.GetData())},
        {"tree",QString::fromStdString(node.TreePath.GetData())},{"receiver",QString::fromStdString(node.ReceiverPath.GetData())},
        {"bindings",QString::fromStdString(node.PathBindings.GetData())},{"maximum_presentations",node.MaximumPresentations.GetData()},
        {"maximum_delay",node.MaximumInternodeDelay.GetData()},{"alignment_tolerance",node.AlignmentTolerance.GetData()}};
}
QJsonObject NormalizePrivateSource(QJsonObject model,const AxoneArborBindings& b){
    const auto source=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Need(source&&b.dataset->Generators.size()==1&&b.dataset->Generators[0]==source.Get()&&source->Delay.GetData()==0.&&
        std::isfinite(source->PulseLength.GetData())&&source->PulseLength.GetData()>0.,"private_step_source_driver_changed");
    const auto expected=!b.dataset->ResetDelay.GetData()&&b.dataset->GetOneShotEndTime(0)>0.?1./source->PulseLength.GetData():0.;
    Need(source->Frequency.GetData()==expected,"private_step_source_one_shot_control_changed");
    const auto path=QString::fromStdString("$."+b.dataset->GetName()+".Generator1");auto nodes=model["nodes"].toArray();unsigned found=0;
    for(int i=0;i<nodes.size();++i){auto node=nodes[i].toObject();if(node["path"]!=QJsonValue(path))continue;
        auto parameters=node["parameters"].toObject();parameters.remove("Frequency");parameters.remove("Delay");node["parameters"]=parameters;nodes[i]=node;++found;}
    Need(found==1,"private_step_source_identity_missing");model["nodes"]=nodes;return model;
}
QJsonObject OutsidePrivateDomains(QJsonObject model,const AxoneArborBindings& b,UContainer* receiver,bool treeChanged,bool bankChanged){
    std::vector<QString> roots;if(treeChanged)roots.push_back(QString::fromStdString("$."+b.tree->GetName()));
    if(bankChanged)roots.push_back(QString::fromStdString("$."+receiver->GetName()));
    const auto inside=[&](const QString& path){for(const auto& root:roots)if(path==root||path.startsWith(root+".")||path.startsWith(root+":"))return true;return false;};
    for(const auto* key:{"nodes","caches"}){QJsonArray kept;for(const auto& row:model[key].toArray())if(!inside(row.toObject()["path"].toString()))kept.append(row);model[key]=kept;}
    QJsonArray kept;for(const auto& row:model["bindings"].toArray())if(!inside(row.toObject()["target"].toString()))kept.append(row);
    model["bindings"]=kept;return model;
}
struct PrivateStepSnapshot {
    std::size_t actor=0,receiptStart=0;std::uint64_t serial=0;
    QJsonObject physical;std::vector<AxoneTrainingPeerState> states;std::vector<QJsonObject> configurations;
    std::vector<PrivateStepWatch> identities;
};
}
struct AxonePrivatePeerWitness::Impl {
    struct Peer {NNeuronAxoneTimeLearner* node=nullptr;Update update;bool consumed=false;};
    AxoneArborTrainingCohort* owner=nullptr;std::weak_ptr<PrivateStepLife> life;
    std::uint64_t serial=0,clock=0;std::size_t actor=0;unsigned physicalPresentations=0;
    QJsonObject physical,report;std::vector<PrivateStepWatch> identities;std::vector<QJsonObject> configurations;
    std::vector<std::uint64_t> sessions;std::vector<Peer> peers;
};
AxonePrivatePeerWitness::AxonePrivatePeerWitness(std::unique_ptr<Impl> value):implementation(std::move(value)){}
AxonePrivatePeerWitness::~AxonePrivatePeerWitness()=default;
QJsonObject AxonePrivatePeerWitness::Report()const{
    auto result=implementation->report;unsigned count=0;for(const auto& peer:implementation->peers)if(peer.consumed)++count;
    result["peer_transitions_applied"]=int(count);return result;
}
const AxonePrivatePeerWitness::Update& AxonePrivatePeerWitness::CheckPeer(const NNeuronAxoneTimeLearner* node,const AxoneTrainingPeerState& before)const{
    const auto life=implementation->life.lock();Need(life&&life->alive&&life->serial==implementation->serial,"private_peer_witness_expired");
    implementation->owner->CheckPrivateWitness(*this);
    for(const auto& peer:implementation->peers)if(peer.node==node){Need(!peer.consumed&&peer.update.before==before,"private_peer_wrong_session_history_or_replay");return peer.update;}
    throw std::invalid_argument("private_peer_witness_for_another_controller");
}
void AxonePrivatePeerWitness::ConsumePeer(const NNeuronAxoneTimeLearner* node)const{
    implementation->owner->CheckPrivateWitness(*this);
    for(auto& peer:implementation->peers)if(peer.node==node){Need(!peer.consumed,"private_peer_witness_replayed");peer.consumed=true;return;}
    throw std::invalid_argument("private_peer_witness_for_another_controller");
}

struct AxoneArborTrainingCohort::Impl {
    std::string runId,phase="Idle",reason;
    AxoneArborBindings bindings;std::vector<AxoneArborTrainingControllerSpec> specs;
    std::vector<AxoneArborTrainingFeedbackSpec> feedbackSpecs;
    std::shared_ptr<AxoneFeedbackCohortState> feedbackRoster=std::make_shared<AxoneFeedbackCohortState>();
    struct Helper {UEPtr<UContainer> node;UModuleIdentityObservation identity;std::string name,originPath;UIPropertyOutput* origin=nullptr;};
    std::vector<Helper> helpers;
    std::vector<AxoneArborTrainingControllerResult> controllers;
    std::vector<UModuleIdentityObservation> controllerIdentities;
    UModuleIdentityObservation ownerIdentity;
    unsigned frequency=0;
    std::vector<NameT> expectedOrder;
    QJsonArray attachments,detachments,sessions,helperAttachments;
    std::shared_ptr<PrivateStepLife> privateLife=std::make_shared<PrivateStepLife>();
    std::unique_ptr<PrivateStepSnapshot> privateStep;
    QJsonArray privateSteps;
    bool privateBarrier=false;
    bool recovery=false,attachmentRollbackVerified=false,feedbackAdmissionIssued=false;
    void Check(bool feedback=true)const{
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
        for(const auto& helper:helpers){
            Need(helper.identity.IsCurrent(),"arbor_cohort_helper_destroyed_or_replaced");
            Need(helper.node->GetOwner()==bindings.network&&bindings.network->GetComponentL<UContainer>(helper.name,true)==helper.node,
                "arbor_cohort_helper_no_longer_owned");}
        if(feedback&&feedbackAdmissionIssued)feedbackRoster->Check();
    }
    QJsonObject PhysicalModel(bool feedback=true)const{
        Check(feedback);auto full=NmsdkTools::IdentifyModel(bindings.network.Get());
        Need(full["valid"].toBool(),"arbor_cohort_invalid_physical_model");
        for(const auto& item:controllers){
            const auto model=WithoutController(full,item.controller->GetName());
            full=QJsonObject{{"valid",true},{"model",model}};
        }
        auto model=full["model"].toObject();if(helpers.empty())return model;
        const auto inside=[&](const QString& path){for(const auto& helper:helpers){const auto prefix=QString::fromStdString("$."+helper.name);
            if(path==prefix||path.startsWith(prefix+".")||path.startsWith(prefix+":"))return true;}return false;};
        QJsonArray nodes,caches,bindingsKept;std::set<std::string> roots;
        for(const auto& item:model["nodes"].toArray()){auto node=item.toObject();const auto path=node["path"].toString();
            if(inside(path)){for(const auto& helper:helpers)if(path==QString::fromStdString("$."+helper.name))roots.insert(helper.name);continue;}
            if(path=="$"){QJsonArray order;for(const auto& child:node["child_order"].toArray())if(!inside("$."+child.toString()))order.append(child);node["child_order"]=order;}
            nodes.append(node);}
        Need(roots.size()==helpers.size(),"arbor_cohort_helper_projection_inventory");
        for(const auto& item:model["caches"].toArray())if(!inside(item.toObject()["path"].toString()))caches.append(item);
        for(const auto& item:model["bindings"].toArray()){const auto binding=item.toObject();
            if(inside(binding["target"].toString()))continue;
            Need(!inside(binding["source"].toString()),"arbor_cohort_helper_drives_original_physics");bindingsKept.append(binding);}
        model["nodes"]=nodes;model["caches"]=caches;model["bindings"]=bindingsKept;return model;
    }
    template<class T>UEPtr<T> AddHelper(const char* image,const std::string& name,const std::string& originPath={},UIPropertyOutput* origin=nullptr){
        auto raw=dynamic_pointer_cast<UContainer>(bindings.network->GetStorage()->TakeObject(image));auto node=dynamic_pointer_cast<T>(raw);
        try{
            Need(bool(node),"arbor_cohort_helper_image_type");node->Name=name;node->SetEnvironment(bindings.network->GetEnvironment());
            node->UnInit();node->SetGlobalTimeStep(frequency);const auto id=bindings.network->AddComponent(raw);
            if(node->GetOwner()==bindings.network){helpers.push_back({raw,node->ObserveIdentity(),name,originPath,origin});expectedOrder.push_back(name);}
            Need(id!=ForbiddenId&&node->GetOwner()==bindings.network,"arbor_cohort_helper_attach_failed");Check();return node;
        }catch(...){if(raw&&!raw->GetOwner())bindings.network->GetStorage()->ReturnObject(raw);throw;}
    }
    void AddFeedback(const AxoneArborTrainingFeedbackSpec& spec){
        std::size_t index=0;while(index<specs.size()&&specs[index].receiverId!=spec.receiverId)++index;
        Need(index<controllers.size(),"arbor_cohort_feedback_controller_missing");
        auto row=std::make_unique<AxoneFeedbackCohortState::Row>(controllers[index].probeBindings);row->spec=spec;row->controller=controllers[index].controller.Get();
        auto* current=row.get();feedbackRoster->rows.push_back(std::move(row));auto originPath=current->physical.receiver->GetName();
        current->origin=&current->physical.receiver->Output;
        if(spec.mode==AxoneLocalFeedbackMode::PhysicalTeacher){
            auto teacher=AddHelper<NDatasetMatrix>("NDatasetMatrix",spec.auxiliaryPrefix+"_Teacher");current->feedback.teacherDataset=teacher.Get();
            teacher->NumSamples=1;teacher->NumFeatures=1;teacher->MaxSpikesPerFeature=1;teacher->PulseGeneratorClassName="NPulseGeneratorTransit";
            MDMatrix<double> pattern;pattern.Assign(1,1,spec.teacherFirstIsi);MDMatrix<int> classes;classes.Assign(1,1,1);
            teacher->MatrixData=pattern;teacher->MatrixClasses=classes;teacher->Iteration=0;
            teacher->TimeGeneration=double(spec.endTick+4)/frequency+1.;teacher->Build();teacher->StateGeneration=2;
            teacher->Delay=teacher->TimeGeneration.GetData()+1.;teacher->LoopSamples=false;teacher->AdvanceSampleAfterBurst=false;
            const auto generator=teacher->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
            const auto source=bindings.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(generator&&source,"arbor_cohort_feedback_generator_required");
            generator->Amplitude=1.;generator->PulseLength=source->PulseLength.GetData();generator->FrequencyDeviation=0.;
            generator->UseTransitSignal=false;generator->UsePatternOutput=false;teacher->Init();teacher->Reset();
            helpers.back().identity=teacher->ObserveIdentity();current->origin=&generator->Output;originPath=teacher->GetName()+".Generator1";
        }
        for(std::size_t i=0;i<spec.delaySeconds.size();++i){
            auto route=AddHelper<NAxoneDelay>("NAxoneDelay",spec.auxiliaryPrefix+"_Feedback"+std::to_string(i),originPath,current->origin);
            route->DelayTime=spec.delaySeconds[i];route->Build();
            Need(bindings.network->CreateLink(originPath,"Output",route->GetName(),"Input"),"arbor_cohort_feedback_link_failed");
            route->Init();route->Reset();helpers.back().identity=route->ObserveIdentity();current->feedback.routes.push_back(route);
        }
        for(const auto& receiver:bindings.receivers)if(receiver.id!=spec.receiverId){
            AxoneNativeProbeBindings other;other.network=bindings.network.Get();other.dataset=bindings.dataset.Get();other.tree=bindings.tree.Get();
            other.receiver=receiver.receiver.Get();other.paths=receiver.paths;current->feedback.retainedReceivers.push_back(other);}
        helperAttachments.append(QJsonObject{{"receiver_id",QString::fromStdString(spec.receiverId)},
            {"mode",spec.mode==AxoneLocalFeedbackMode::PhysicalTeacher?"physical_teacher":"receiver_activity"},
            {"routes",int(spec.delaySeconds.size())},{"teacher_added",bool(current->feedback.teacherDataset)}});
    }
    void RecordSession(std::size_t i,const char* stage){
        auto node=controllers[i].controller;QJsonObject row{{"receiver_id",QString::fromStdString(specs[i].receiverId)},
            {"stage",stage},{"presentation_open",node->IsPresentationOpen()},{"classifier_accepted",false},
            {"private_mutation_open",node->IsPrivateMutationOpen()},
            {"private_mutation_recovery_required",node->PrivateMutationRecoveryRequired()}};
        QJsonArray receipts;for(const auto& receipt:node->PrivateMutationReceipts())receipts.append(receipt->Report());
        row["private_mutation_receipts"]=receipts;
        try{
            if(specs[i].controllerVersion==2)row["training"]=node->ManagedTrainingReport();
            else row["training"]=node->LocalTrainingReport();
        }catch(const std::exception& error){row["training_report_unavailable_reason"]=error.what();}
        sessions.append(row);
    }
    void RemoveClosed(bool recordSessions){
        Check();for(const auto& item:controllers)Need(!item.controller->IsPresentationOpen()&&!item.controller->IsPrivateMutationOpen(),"arbor_cohort_detach_open_presentation_or_mutation");
        const auto physical=PhysicalModel();const auto time=bindings.network->GetEnvironment()->GetTime().GetTime();
        std::set<UContainer*> own;for(const auto& item:controllers)own.insert(item.controller.Get());for(const auto& helper:helpers)own.insert(helper.node.Get());
        std::vector<Watched> retained;
        for(int i=0;i<bindings.network->GetNumComponents();++i){auto node=bindings.network->GetComponentByIndex(i);
            if(!own.count(node.Get()))Watch(node.Get(),retained);}
        if(recordSessions)for(std::size_t i=0;i<controllers.size();++i)RecordSession(i,"before_detach");
        feedbackAdmissionIssued=false;feedbackRoster->valid=false;
        while(!controllers.empty()){
            Check();const auto name=controllers.back().controller->GetName();const auto detached=DetachAxoneArborTrainingController(bindings,*controllers.back().controller);
            detachments.append(detached.report);recovery=recovery||detached.recoveryRequired;
            if(detached.detached){controllers.pop_back();controllerIdentities.pop_back();expectedOrder.erase(std::find(expectedOrder.begin(),expectedOrder.end(),name));}
            Need(detached.detached&&detached.retainedPhysicsVerified&&!detached.recoveryRequired,"arbor_cohort_controller_detachment_failed");
        }
        while(!helpers.empty()){
            Check();const auto helper=helpers.back();
            if(helper.origin){const auto route=dynamic_pointer_cast<NAxoneDelay>(helper.node);Need(bool(route),"arbor_cohort_feedback_route_type_changed");
                const auto sources=route->Input.GetDataSources();Need(sources.empty()||(sources.size()==1&&sources[0]==helper.origin&&!route->Input.UsesExternalDataSource()),"arbor_cohort_feedback_cleanup_foreign_binding");
                if(!sources.empty())Need(bindings.network->BreakLink(helper.originPath,"Output",helper.name,"Input"),"arbor_cohort_feedback_unlink_failed");}
            bindings.network->DelComponent(helper.name,true);Need(!bindings.network->GetComponentL<UContainer>(helper.name,true),"arbor_cohort_helper_removal_failed");
            helpers.pop_back();expectedOrder.erase(std::find(expectedOrder.begin(),expectedOrder.end(),helper.name));
        }
        Check();const auto after=NmsdkTools::IdentifyModel(bindings.network.Get());
        Need(after["valid"].toBool()&&after["model"].toObject()==physical&&
            bindings.network->GetEnvironment()->GetTime().GetTime()==time,"arbor_cohort_detachment_changed_physics_or_clock");
        for(const auto& item:retained)Need(item.identity.IsCurrent()&&item.lifecycle.IsCurrent(),"arbor_cohort_detachment_reinitialized_original_object");
    }
};
AxoneArborTrainingCohort::AxoneArborTrainingCohort(std::string runId,const AxoneArborBindings& bindings,
    std::vector<AxoneArborTrainingControllerSpec> specs):AxoneArborTrainingCohort(std::move(runId),bindings,std::move(specs),{}){}
AxoneArborTrainingCohort::AxoneArborTrainingCohort(std::string runId,const AxoneArborBindings& bindings,
    std::vector<AxoneArborTrainingControllerSpec> specs,std::vector<AxoneArborTrainingFeedbackSpec> feedback):implementation(std::make_unique<Impl>()){
    Need(!runId.empty()&&runId.size()<=120&&!specs.empty()&&specs.size()<=16&&feedback.size()<=specs.size(),"arbor_cohort_invalid_run_or_count");
    auto& s=*implementation;s.runId=std::move(runId);s.bindings=bindings;s.specs=std::move(specs);s.feedbackSpecs=std::move(feedback);
}
AxoneArborTrainingCohort::~AxoneArborTrainingCohort(){
    if(implementation)implementation->privateLife->alive=false;
    try{if(implementation&&(!implementation->controllers.empty()||!implementation->helpers.empty()))Cancel("cohort_destroyed");}catch(...){}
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
        const auto frequency=s.bindings.network->GetTimeStep();std::set<std::string> feedbackReceivers;
        for(const auto& spec:s.feedbackSpecs){
            const auto controller=std::find_if(s.specs.begin(),s.specs.end(),[&](const auto& value){return value.receiverId==spec.receiverId;});
            const auto receiver=std::find_if(s.bindings.receivers.begin(),s.bindings.receivers.end(),[&](const auto& value){return value.id==spec.receiverId;});
            Need(controller!=s.specs.end()&&controller->controllerVersion==3&&receiver!=s.bindings.receivers.end()&&feedbackReceivers.insert(spec.receiverId).second&&
                Identifier(spec.auxiliaryPrefix)&&spec.auxiliaryPrefix.size()<=40&&spec.endTick>0&&spec.endTick<=200000&&
                spec.delaySeconds.size()==receiver->paths.size()&&(spec.mode==AxoneLocalFeedbackMode::PhysicalTeacher||spec.mode==AxoneLocalFeedbackMode::ReceiverActivity)&&
                (spec.mode!=AxoneLocalFeedbackMode::PhysicalTeacher||(std::isfinite(spec.teacherFirstIsi)&&spec.teacherFirstIsi>0.)),"arbor_cohort_invalid_feedback_spec");
            std::vector<std::string> helperNames;if(spec.mode==AxoneLocalFeedbackMode::PhysicalTeacher)helperNames.push_back(spec.auxiliaryPrefix+"_Teacher");
            for(std::size_t i=0;i<spec.delaySeconds.size();++i){Need(std::isfinite(spec.delaySeconds[i])&&spec.delaySeconds[i]>=0.&&
                spec.delaySeconds[i]<=double(spec.endTick)/frequency,"arbor_cohort_feedback_delay_domain");helperNames.push_back(spec.auxiliaryPrefix+"_Feedback"+std::to_string(i));}
            for(const auto& name:helperNames)Need(names.insert(name).second&&!s.bindings.network->GetComponentL<UContainer>(name,true),"arbor_cohort_feedback_name_collision");
        }
        before=NmsdkTools::IdentifyModel(s.bindings.network.Get());Need(before["valid"].toBool(),"arbor_cohort_invalid_initial_identity");
        const auto operationMarker=s.bindings.network->OperationFailureSequence();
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
        for(const auto& spec:s.feedbackSpecs){s.AddFeedback(spec);s.Check();
            Need(s.PhysicalModel()==before["model"].toObject(),"arbor_cohort_feedback_changed_original_physics");}
        if(!s.feedbackSpecs.empty()){
            for(const auto& item:s.controllers){const auto name=item.controller->GetName();
                Need(s.bindings.network->SetComponentPosition(name,s.bindings.network->GetNumComponents()-1),"arbor_cohort_feedback_controller_schedule");
                s.expectedOrder.erase(std::find(s.expectedOrder.begin(),s.expectedOrder.end(),name));s.expectedOrder.push_back(name);s.Check();}
            s.feedbackRoster->network=s.bindings.network.Get();s.feedbackRoster->Capture();s.feedbackAdmissionIssued=true;
            for(std::size_t i=0;i<s.feedbackRoster->rows.size();++i)s.feedbackRoster->rows[i]->feedback.cohort=
                std::shared_ptr<const AxoneLocalFeedbackCohortAdmission>(new AxoneLocalFeedbackCohortAdmission(
                    std::make_unique<AxoneLocalFeedbackCohortAdmission::Impl>(s.feedbackRoster,i)));
        }
        Need(s.PhysicalModel()==before["model"].toObject()&&s.bindings.network->GetEnvironment()->GetTime().GetTime()==time,"arbor_cohort_feedback_changed_physics_or_clock");
        for(const auto& item:retained)Need(item.identity.IsCurrent()&&item.lifecycle.IsCurrent(),"arbor_cohort_feedback_reinitialized_original_object");
        NmsdkTools::RequireNativeOperationsUnchanged(*s.bindings.network,operationMarker);
        s.phase="Attached";return true;
    }catch(const std::exception& error){
        s.reason=error.what();
        if(!s.controllers.empty()||!s.helpers.empty()){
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
AxoneLocalFeedbackBindings AxoneArborTrainingCohort::Feedback(const std::string& receiverId)const{
    const auto& s=*implementation;Need(s.phase=="Attached","arbor_cohort_feedback_not_attached");s.Check();
    for(const auto& row:s.feedbackRoster->rows)if(row->spec.receiverId==receiverId)return row->feedback;
    throw std::invalid_argument("arbor_cohort_no_feedback_for_receiver");
}
void AxoneArborTrainingCohort::BeginPrivateStep(const std::string& receiverId){
    auto& s=*implementation;Need(s.phase=="Attached"&&!s.recovery&&!s.privateStep,"private_step_closed_cohort_required");s.Check();
    Need(s.privateLife->serial<std::numeric_limits<std::uint64_t>::max(),"private_step_serial_exhausted");
    auto step=std::make_unique<PrivateStepSnapshot>();step->actor=s.controllers.size();
    for(std::size_t i=0;i<s.controllers.size();++i){
        auto node=s.controllers[i].controller;const auto state=node->PeerState(true);
        Need(state.referenceCaptureFinished&&state.safe,"private_step_all_original_references_and_safe_boundaries_required");
        Need(state.phase!="ExternalStop"&&state.phase!="InvalidObservation","private_step_failed_or_cancelled_participant");
        if(!s.privateBarrier)Need(node->PrivateMutationReceipts().empty(),"private_step_learning_preceded_original_reference_barrier");
        if(s.specs[i].receiverId==receiverId)step->actor=i;
        step->states.push_back(state);step->configurations.push_back(PrivateControllerConfig(*node));
    }
    Need(step->actor<s.controllers.size()&&!step->states[step->actor].terminal,"private_step_unknown_or_finished_actor");
    step->receiptStart=s.controllers[step->actor].controller->PrivateMutationReceipts().size();
    step->physical=NormalizePrivateSource(s.PhysicalModel(),s.bindings);
    WatchPrivateStep(s.bindings.network.Get(),s.bindings.network.Get(),step->identities);
    step->serial=++s.privateLife->serial;s.privateBarrier=true;s.privateStep=std::move(step);
}
bool AxoneArborTrainingCohort::PrivateStepReady(const std::string& receiverId)const{
    const auto& s=*implementation;Need(s.phase=="Attached"&&!s.recovery,"private_step_attached_cohort_required");s.Check(!s.privateStep);
    for(std::size_t i=0;i<s.specs.size();++i)if(s.specs[i].receiverId==receiverId){
        if(s.privateStep)Need(i==s.privateStep->actor,"private_step_another_actor_is_running");
        const auto value=s.controllers[i].controller->PeerState(false);return value.referenceCaptureFinished&&value.safe;
    }
    throw std::invalid_argument("private_step_unknown_receiver");
}
std::vector<AxoneArborTrainingProgress> AxoneArborTrainingCohort::Progress()const{
    const auto& s=*implementation;Need(s.phase=="Attached"&&!s.recovery,"arbor_cohort_progress_requires_attached_owner");
    s.Check(!s.privateStep);std::vector<AxoneArborTrainingProgress> result;
    for(std::size_t i=0;i<s.controllers.size();++i){const auto state=s.controllers[i].controller->PeerState(!s.privateStep);
        result.push_back({s.specs[i].receiverId,state.phase,state.requested,state.actual,state.completed,
            state.referenceCaptureFinished,state.safe,state.terminal,state.presentationPrepared,state.presentationOpen});}
    return result;
}
void AxoneArborTrainingCohort::CheckPrivateWitness(const AxonePrivatePeerWitness& witness)const{
    const auto& s=*implementation;const auto& proof=*witness.implementation;const auto life=proof.life.lock();
    Need(life&&life==s.privateLife&&life->alive&&life->serial==proof.serial&&s.privateStep&&s.privateStep->serial==proof.serial&&
        s.phase=="Attached"&&!s.recovery&&proof.owner==this,"private_peer_witness_expired_or_wrong_cohort");
    s.Check();CheckPrivateIdentities(proof.identities,nullptr,s.frequency);
    Need(s.bindings.network->GetEnvironment()->GetTime().GetTime()==proof.clock,"private_peer_transition_advanced_or_reset_clock");
    Need(NormalizePrivateSource(s.PhysicalModel(),s.bindings)==proof.physical,"private_peer_model_changed_after_issuance");
    Need(proof.sessions.size()==s.controllers.size()&&proof.configurations.size()==s.controllers.size(),"private_peer_roster_changed");
    for(std::size_t i=0;i<s.controllers.size();++i){auto node=s.controllers[i].controller;
        Need(!node->IsPresentationOpen()&&!node->IsPrivateMutationOpen()&&node->PeerState(false).session==proof.sessions[i]&&
            PrivateControllerConfig(*node)==proof.configurations[i],"private_peer_session_or_configuration_changed");}
}
std::shared_ptr<const AxonePrivatePeerWitness> AxoneArborTrainingCohort::FinishPrivateStep(){
    auto& s=*implementation;Need(s.phase=="Attached"&&!s.recovery&&s.privateStep,"private_step_not_open");
    auto& step=*s.privateStep;
    for(const auto& item:s.controllers)Need(!item.controller->IsPresentationOpen()&&!item.controller->IsPrivateMutationOpen(),"private_step_close_current_window_first");
    Need(s.controllers[step.actor].controller->PeerState(false).safe,"private_step_finish_anchor_pair_or_final_pass_first");
    try{
        s.Check(false);for(const auto& item:s.controllers)Need(!item.controller->IsPresentationOpen()&&!item.controller->IsPrivateMutationOpen(),"private_step_open_presentation_or_write");
        auto actor=s.controllers[step.actor].controller;auto receiver=s.controllers[step.actor].probeBindings.receiver;
        const auto after=actor->PeerState(true);const auto& before=step.states[step.actor];
        Need(after.session==before.session&&after.runId==before.runId&&after.safe&&after.actual>before.actual&&
            after.requested-before.requested==after.actual-before.actual,"private_step_actor_history_or_safe_boundary");
        Need(!after.terminal||after.phase=="Exact"||after.phase=="OutsideTolerance"||after.phase=="BudgetExhausted"||after.phase=="MissingInitialReference", "private_step_actor_failed_or_cancelled");
        for(std::size_t i=0;i<s.controllers.size();++i){
            Need(PrivateControllerConfig(*s.controllers[i].controller)==step.configurations[i],"private_step_controller_configuration_changed");
            if(i!=step.actor)Need(s.controllers[i].controller->PeerState(false)==step.states[i],"private_step_peer_algorithm_was_not_paused");
        }
        const auto receipts=actor->PrivateMutationReceipts();Need(receipts.size()>=step.receiptStart,"private_step_writer_history_replaced");
        auto tree=before.treeRevision,bank=before.receiverRevision;bool treeChanged=false,bankChanged=false;QJsonArray journal;
        for(std::size_t i=step.receiptStart;i<receipts.size();++i){const auto& row=receipts[i];
            Need(row&&row->committed_&&row->producer_==actor.Get()&&row->network_==s.bindings.network.Get()&&
                row->producerIdentity_.IsCurrent()&&row->networkIdentity_.IsCurrent()&&row->session_==before.session&&row->ordinal_==i+1&&
                row->frequency_==s.frequency&&row->controllerVersion_==s.specs[step.actor].controllerVersion&&
                row->beforeTree_==tree&&row->beforeReceiver_==bank,"private_step_untrusted_or_discontinuous_writer_receipt");
            if(row->kind_==AxonePrivateMutationReceipt::Kind::TerminalDelays){
                Need(row->afterReceiver_==bank,"private_step_delay_changed_receiving_domain");treeChanged|=tree!=row->afterTree_;
            }else{Need(row->afterTree_==tree,"private_step_bank_changed_axonal_domain");bankChanged|=bank!=row->afterReceiver_;}
            tree=row->afterTree_;bank=row->afterReceiver_;journal.append(row->Report());
        }
        Need(tree==after.treeRevision&&bank==after.receiverRevision,"private_step_actual_writer_state_does_not_match_receipts");
        const auto physical=NormalizePrivateSource(s.PhysicalModel(false),s.bindings);
        Need(OutsidePrivateDomains(step.physical,s.bindings,receiver.Get(),treeChanged,bankChanged)==
            OutsidePrivateDomains(physical,s.bindings,receiver.Get(),treeChanged,bankChanged),"private_step_unowned_parameters_or_graph_changed");
        CheckPrivateIdentities(step.identities,bankChanged?receiver.Get():nullptr,s.frequency);
        if(bankChanged&&s.feedbackAdmissionIssued)s.feedbackRoster->RefreshValidatedBank(receiver.Get());
        s.Check();
        auto proof=std::make_unique<AxonePrivatePeerWitness::Impl>();proof->owner=this;proof->life=s.privateLife;proof->serial=step.serial;
        proof->actor=step.actor;proof->physical=physical;proof->configurations=step.configurations;proof->physicalPresentations=after.actual-before.actual;
        proof->clock=s.bindings.network->GetEnvironment()->GetTime().GetTime();
        WatchPrivateStep(s.bindings.network.Get(),s.bindings.network.Get(),proof->identities);
        for(std::size_t i=0;i<s.controllers.size();++i){
            const auto node=s.controllers[i].controller;proof->sessions.push_back(node->PeerState(false).session);
            if(i==step.actor)continue;
            const auto current=InspectAxoneNativeModel(s.controllers[i].probeBindings);
            AxonePrivatePeerWitness::Impl::Peer peer;peer.node=node.Get();peer.update.before=step.states[i];
            peer.update.revision=NmsdkTools::CanonicalModelDataSha256(current).toStdString();
            peer.update.treeRevision=current["tree_sha256"].toString().toStdString();peer.update.receiverRevision=current["receiver_sha256"].toString().toStdString();
            peer.update.changedReceiver=bankChanged?receiver.Get():nullptr;proof->peers.push_back(std::move(peer));
        }
        proof->report={{"kind","axone_validated_private_peer_step"},{"schema_version",1},{"run_id",QString::fromStdString(s.runId)},
            {"step_serial",QString::number(qulonglong(step.serial))},{"receiver_id",QString::fromStdString(s.specs[step.actor].receiverId)},
            {"actual_actor_presentations",int(proof->physicalPresentations)},{"private_receipts",journal},
            {"physical_clock_at_adoption",QString::number(qulonglong(proof->clock))},
            {"tree_changed",treeChanged},{"receiving_bank_changed",bankChanged},{"whole_retained_context_verified",true},
            {"source_packet_split",false},{"shared_edit_authorized",false},{"native_execution_attested",false},
            {"references_recaptured",false},{"peer_algorithms_restarted",false},{"fractional_delays_reinitialized",false}};
        auto witness=std::shared_ptr<AxonePrivatePeerWitness>(new AxonePrivatePeerWitness(std::move(proof)));
        CheckPrivateWitness(*witness);
        for(std::size_t i=0;i<s.controllers.size();++i)if(i!=step.actor)s.controllers[i].controller->AdoptPrivatePeer(*witness);
        CheckPrivateWitness(*witness);
        s.privateSteps.append(witness->Report());s.privateStep.reset();return witness;
    }catch(const std::exception& error){
        s.reason=error.what();s.recovery=true;s.phase="RecoveryRequired";s.privateLife->alive=false;
        // Preserve the actual physics and all reports. Release only these
        // still-identifiable controllers' authorities; never delete, Reset,
        // restore a foreign revision or restart an algorithm after failure.
        for(std::size_t i=0;i<s.controllers.size();++i)if(s.controllerIdentities[i].IsCurrent()){
            try{s.RecordSession(i,"private_step_validation_failed");s.controllers[i].controller->CancelSession("private_step_validation_failed");}catch(...){}
        }
        throw;
    }
}
bool AxoneArborTrainingCohort::Detach(){
    auto& s=*implementation;Need(s.phase=="Attached","arbor_cohort_closed_attachment_required");
    // Do not cancel another closed session if any recipient is still observing.
    if(s.privateStep){s.reason="arbor_cohort_detach_open_private_step";return false;}
    try{s.Check();for(const auto& item:s.controllers)if(item.controller->IsPresentationOpen()||item.controller->IsPrivateMutationOpen()){
            s.reason="arbor_cohort_detach_open_presentation_or_mutation";return false;}}
    catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="RecoveryRequired";return false;}
    try{s.RemoveClosed(true);s.phase="Detached";return true;}
    catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="RecoveryRequired";return false;}
}
bool AxoneArborTrainingCohort::Cancel(const std::string& reason){
    Need(!reason.empty(),"arbor_cohort_missing_cancellation_reason");auto& s=*implementation;
    if(s.controllers.empty()&&s.helpers.empty())return !s.recovery;
    for(std::size_t i=0;i<s.controllers.size();++i)if(s.controllerIdentities[i].IsCurrent()&&s.controllers[i].controller->IsPrivateMutationOpen()){
        s.reason="arbor_cohort_cannot_cancel_open_private_mutation";return false;}
    s.privateLife->alive=false;
    if(s.privateStep){
        // Close only our identifiable sessions before checking an interrupted
        // world's final invariants. A bank may already have been replaced;
        // failure of that check must not leave the old peer leases active.
        for(std::size_t i=0;i<s.controllers.size();++i)if(s.controllerIdentities[i].IsCurrent()){
            try{s.RecordSession(i,"private_step_interrupted");s.controllers[i].controller->CancelSession(reason);s.RecordSession(i,"private_step_stopped");}catch(...){}
        }
        s.privateStep.reset();
    }
    try{s.Check();for(std::size_t i=0;i<s.controllers.size();++i){s.RecordSession(i,"before_cancel");s.controllers[i].controller->CancelSession(reason);s.RecordSession(i,"after_cancel");}
        s.RemoveClosed(false);s.reason=reason;s.phase="Cancelled";return !s.recovery;
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="RecoveryRequired";return false;}
}
bool AxoneArborTrainingCohort::Attached()const{return implementation->phase=="Attached";}
bool AxoneArborTrainingCohort::RecoveryRequired()const{return implementation->recovery;}
QJsonObject AxoneArborTrainingCohort::Report()const{
    const auto& s=*implementation;std::set<QString> seen;QString previous;bool alternated=false;
    for(const auto& step:s.privateSteps){const auto receiver=step.toObject()["receiver_id"].toString();
        alternated=alternated||(seen.count(receiver)&&receiver!=previous);seen.insert(receiver);previous=receiver;}
    return {{"kind","axone_arbor_training_controller_cohort"},{"schema_version",1},
        {"run_id",QString::fromStdString(s.runId)},{"phase",QString::fromStdString(s.phase)},{"reason",QString::fromStdString(s.reason)},
        {"attached",Attached()},{"recovery_required",s.recovery},{"attachment_rollback_verified",s.attachmentRollbackVerified},
        {"declared_controllers",int(s.specs.size())},{"controllers_remaining",int(s.controllers.size())},
        {"declared_feedback_rosters",int(s.feedbackSpecs.size())},{"helpers_remaining",int(s.helpers.size())},
        {"feedback_attachments",s.helperAttachments},{"feedback_admission_current",s.feedbackRoster->valid},
        {"attachments",s.attachments},{"detachments",s.detachments},{"sessions",s.sessions},
        {"private_reference_barrier_established",s.privateBarrier},{"private_step_open",bool(s.privateStep)},
        {"verified_private_steps",s.privateSteps},{"private_peer_continuation_implemented",true},
        {"physical_steps_performed_by_cohort",0},{"delay_authority_acquired_on_attachment",false},
        {"interleaved_training_performed",alternated},{"interleaved_physical_coordinator_implemented",false},
        {"shared_plasticity_performed",false},{"classifier_accepted",false},
        {"partial_probe_result_retained_by_cohort",false},{"sample_sink_remains_callers_responsibility",true},
        {"foreign_revision_bypass_permitted",false},{"fresh_joint_evaluation_required",true}};
}
}
