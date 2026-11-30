#include "AxoneTreeAttachment.h"
#include "../NNeuronAxoneTimeLearner.h"
#include "../NAxoneSegment.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
using namespace RDK;
namespace {
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(std::string("AxoneTreeAttachment: ")+reason);}
struct FlagScope {
    bool& flag;bool previous;
    explicit FlagScope(bool& value):flag(value),previous(value){flag=true;}
    ~FlagScope(){flag=previous;}
};
struct ObservedNode {UContainer* node;UModuleIdentityObservation identity;};
struct OutputUses {
    UContainer* node;NameT name;UIPropertyOutput* output;
    std::multiset<const UIProperty*> properties;
    std::multiset<const UContainer*> nativeConsumers;
};
struct StagedSection {
    std::string id;UEPtr<NAxoneCommon> node;UModuleIdentityObservation identity;
    QJsonObject model;bool added=false;
};
void Nodes(UContainer* root,std::vector<ObservedNode>& result){
    Need(root && root->IsReady() && root->IsInit(),"unready_native_dependency");
    result.push_back({root,root->ObserveIdentity()});
    for(int i=0;i<root->GetNumComponents();++i)Nodes(root->GetComponentByIndex(i).Get(),result);
}
void Current(const std::vector<ObservedNode>& nodes){for(const auto& node:nodes)Need(node.identity.IsCurrent(),"old_component_use_changed");}
OutputUses ReadUses(UContainer* node,const NameT& name,UIPropertyOutput* output){
    OutputUses result{node,name,output,{},{}};
    for(std::size_t i=0;i<output->GetNumConnectors();++i)
        if(auto input=output->GetConnectorProperty(int(i)))result.properties.insert(input);
    if(auto item=dynamic_cast<UItem*>(node))for(int i=0;i<item->GetNumAConnectors(name);++i)
        if(auto consumer=item->GetAConnectorByIndex(name,i))result.nativeConsumers.insert(consumer.Get());
    return result;
}
std::vector<OutputUses> Outputs(const std::vector<ObservedNode>& nodes){
    std::vector<OutputUses> result;
    for(const auto& node:nodes)for(const auto& entry:node.node->GetPropertiesList())
        if(auto output=dynamic_cast<UIPropertyOutput*>(entry.second.Property.Get()))
            result.push_back(ReadUses(node.node,entry.first,output));
    return result;
}
using AllowedUses=std::map<const UIPropertyOutput*,std::set<const UIProperty*>>;
void CheckUses(const std::vector<OutputUses>& original,const AllowedUses& additions){
    for(const auto& before:original){
        auto expectedProperties=before.properties;auto expectedConsumers=before.nativeConsumers;
        const auto permitted=additions.find(before.output);
        if(permitted!=additions.end())for(const auto* input:permitted->second){
            expectedProperties.insert(input);
            auto consumer=dynamic_cast<const UContainer*>(input->GetOwner());Need(consumer,"invalid_attachment_input_owner");
            expectedConsumers.insert(consumer);
        }
        const auto after=ReadUses(before.node,before.name,before.output);
        Need(after.properties==expectedProperties && after.nativeConsumers==expectedConsumers,"old_output_scope_changed");
    }
}
void InspectInputs(UContainer* root){
    for(const auto& entry:root->GetPropertiesList())if(auto input=dynamic_cast<UIPropertyInput*>(entry.second.Property.Get()))
        if(input->IsConnected() || input->UsesExternalDataSource())
            Need(input->CanInspectDataSources() && !input->GetDataSources().empty(),"uninspectable_network_input");
    for(int i=0;i<root->GetNumComponents();++i)InspectInputs(root->GetComponentByIndex(i).Get());
}
QJsonObject Identity(UContainer* node,const NmsdkTools::ModelBoundarySources& ports){
    auto result=NmsdkTools::IdentifyModel(node,ports);Need(result["valid"].toBool(),"invalid_native_identity");return result;
}
QJsonObject RootProjection(QJsonObject node){
    auto parameters=node["parameters"].toObject();parameters.remove("Topology");node["parameters"]=parameters;
    node.remove("child_order");node.remove("aliases");return node;
}
void PreserveOldModel(const QJsonObject& before,const QJsonObject& after,const AxoneTreeTopology& proposed){
    const auto a=before["model"].toObject(),b=after["model"].toObject();
    Need(a["schema_version"]==b["schema_version"] && a["stimulus_ports"]==b["stimulus_ports"],"attachment_boundary_changed");
    std::map<QString,QJsonObject> actual;for(const auto& entry:b["nodes"].toArray())actual.emplace(entry.toObject()["path"].toString(),entry.toObject());
    std::set<QString> oldPaths;
    for(const auto& entry:a["nodes"].toArray()){
        const auto node=entry.toObject();const auto path=node["path"].toString();oldPaths.insert(path);
        const auto found=actual.find(path);Need(found!=actual.end(),"old_node_missing_after_attachment");
        if(path=="$")Need(RootProjection(node)==RootProjection(found->second),"old_tree_parameters_changed");
        else Need(node==found->second,"old_section_physics_or_structure_changed");
    }
    const auto root=actual.at("$");QJsonArray order;
    for(const auto& section:proposed.sections)order.append(QString::fromStdString(section.id));
    Need(root["child_order"]==order,"attachment_order_not_declared");
    QJsonArray aliases;for(const auto& port:proposed.ports)aliases.append(QJsonObject{
        {"name",QString::fromStdString(port.first)},{"component",QString::fromStdString(port.second)},
        {"property","Output"},{"type",QString::number(ptOutput|ptPubState)}});
    Need(root["aliases"]==aliases,"attachment_aliases_not_declared");
    QJsonArray bindings,caches;
    for(const auto& entry:b["bindings"].toArray())if(oldPaths.count(entry.toObject()["target"].toString().section(':',0,0)))bindings.append(entry);
    for(const auto& entry:b["caches"].toArray())if(oldPaths.count(entry.toObject()["path"].toString()))caches.append(entry);
    Need(bindings==a["bindings"].toArray() && caches==a["caches"].toArray(),"old_binding_or_native_cache_changed");
}
QJsonObject InternalModel(QJsonObject identity){
    auto model=identity["model"].toObject();model.remove("schema_version");model.remove("stimulus_ports");
    QJsonArray bindings;for(const auto& entry:model["bindings"].toArray())
        if(entry.toObject()["target"]!=QJsonValue("$:Input"))bindings.append(entry);
    model["bindings"]=bindings;return model;
}
void PreserveOldNetwork(const QJsonObject& before,const QJsonObject& after,const QString& treePath){
    const auto a=before["model"].toObject(),b=after["model"].toObject();
    std::map<QString,QJsonObject> actual;for(const auto& entry:b["nodes"].toArray())
        Need(actual.emplace(entry.toObject()["path"].toString(),entry.toObject()).second,"duplicate_network_path");
    std::set<QString> oldPaths;
    for(const auto& entry:a["nodes"].toArray()){
        const auto node=entry.toObject();const auto path=node["path"].toString();oldPaths.insert(path);
        const auto found=actual.find(path);Need(found!=actual.end(),"old_network_node_missing");
        if(path==treePath)Need(RootProjection(node)==RootProjection(found->second),"old_tree_root_changed");
        else if(path=="$"){
            auto previous=node,current=found->second;const auto oldOrder=previous.take("child_order").toArray();
            const auto newOrder=current.take("child_order").toArray();QJsonArray filtered;
            for(const auto& name:newOrder)if(oldOrder.contains(name))filtered.append(name);
            Need(previous==current && filtered==oldOrder,"old_network_root_or_relative_order_changed");
        }else Need(node==found->second,"old_network_physics_or_structure_changed");
    }
    QJsonArray bindings,caches;
    for(const auto& entry:b["bindings"].toArray())if(oldPaths.count(entry.toObject()["target"].toString().section(':',0,0)))bindings.append(entry);
    for(const auto& entry:b["caches"].toArray())if(oldPaths.count(entry.toObject()["path"].toString()))caches.append(entry);
    Need(bindings==a["bindings"].toArray() && caches==a["caches"].toArray(),"old_network_binding_or_cache_changed");
}
void Configure(NAxoneCommon* node,const AxoneTreeSection& section,const AxoneAttachmentProfile& profile){
    Need(!profile.membraneClass.empty() && !profile.ltZoneClass.empty() && !profile.positiveGeneratorClass.empty(),"incomplete_new_section_profile");
    if(auto chain=dynamic_cast<NAxoneChain*>(node)){
        chain->MembraneClassName=profile.membraneClass;chain->LTZoneClassName=profile.ltZoneClass;
        chain->PosGeneratorClassName=profile.positiveGeneratorClass;chain->NumSegments=section.segments;
    }else if(auto chain=dynamic_cast<NAxoneChainAndDelay*>(node)){
        chain->MembraneClassName=profile.membraneClass;chain->LTZoneClassName=profile.ltZoneClass;
        chain->PosGeneratorClassName=profile.positiveGeneratorClass;chain->NumNodes=section.segments;
        chain->InternodeDelayTime=section.internodeDelay;
    }else Need(false,"unsupported_new_section");
}
std::string Failure(){try{throw;}catch(const std::exception& error){return error.what();}catch(...){return "unknown_native_attachment_failure";}}
}

AxoneTreeAttachmentResult AxoneTreeAttachment::Append(NAxoneTreeChain& tree,
    const AxoneTreeAttachmentRequest& request,std::function<bool(const AxoneTreeAttachmentResult&)> approve){
    AxoneTreeAttachmentResult result;
    std::vector<StagedSection> staged;std::vector<ObservedNode> observed;
    std::vector<OutputUses> outputs;std::set<const UContainer*> oldChildren;
    std::string oldText;AxoneTreeTopology previous,proposed;
    UEPtr<UEnvironment> environment;UEPtr<UContainer> network;
    UModuleIdentityObservation networkIdentity,boundaryIdentity;
    UContainer* boundaryOwner=nullptr;const UIProperty* boundaryProperty=nullptr;NameT boundaryName;
    ULongTime clock=0;bool mutated=false;
    QString treePath;
    const auto contextCurrent=[&]{
        Need(networkIdentity.IsCurrent() && boundaryIdentity.IsCurrent(),"network_or_boundary_use_changed");
        Need(environment->GetModel().Get()==network.Get() && boundaryOwner->FindProperty(boundaryName).Get()==boundaryProperty,"network_or_boundary_replaced");
        Need(environment->GetTime().GetTime()==clock,"attachment_advanced_model_time");
    };
    const auto cleanupDetached=[&]{
        bool complete=true;
        for(auto& item:staged)if(!item.added){
            if(!item.identity.IsCurrent()){complete=false;continue;}
            try{item.node->BreakLinks();item.node->Free();item.node=0;}catch(...){complete=false;}
        }
        return complete;
    };
    try{
        Need(!tree.attaching && !tree.attachmentFailed && !tree.building && !tree.releasing,"tree_not_at_closed_attachment_boundary");
        Need(tree.IsReady() && tree.IsInit() && tree.GetStorage() && tree.GetEnvironment(),"attachment_requires_initialized_network_tree");
        const auto frequency=tree.GetTimeStep();Need(frequency>0 && 1000000u%frequency==0,"unsupported_attachment_clock");
        environment=tree.GetEnvironment();network=environment->GetModel();Need(network,"missing_attachment_network");
        Need(!NNeuronAxoneTimeLearner::HasActiveTerminalDelayLeases(*network),"active_terminal_delay_lease_blocks_attachment");
        treePath="";UContainer* ancestor=&tree;
        while(ancestor && ancestor!=network.Get()){treePath="."+QString::fromStdString(ancestor->GetName())+treePath;ancestor=ancestor->GetOwner().Get();}
        Need(ancestor==network.Get() && !treePath.isEmpty(),"tree_outside_attachment_network");treePath="$"+treePath;
        Need(!environment->GetUseIndTimeStepFlag(),"global_attachment_clock_required");
        if(auto input=dynamic_cast<UIPropertyInput*>(&tree.Topology))
            Need(!input->IsConnected() && !input->UsesExternalDataSource(),"bound_topology_cannot_be_attached");
        networkIdentity=network->ObserveIdentity();clock=environment->GetTime().GetTime();
        const auto sources=tree.Input.GetDataSources();
        Need(!tree.Input.UsesExternalDataSource() && sources.size()==1 && request.boundarySources.size()==1 &&
             request.boundarySources.count(sources.front()),"one_declared_native_source_required");
        boundaryProperty=sources.front();boundaryOwner=dynamic_cast<UContainer*>(boundaryProperty->GetOwner());
        Need(boundaryOwner,"unsupported_attachment_source_owner");boundaryName=boundaryProperty->GetName();boundaryIdentity=boundaryOwner->ObserveIdentity();
        contextCurrent();InspectInputs(network.Get());
        oldText=tree.Topology.GetData();previous=NAxoneTreeChain::ParseTopology(oldText);
        proposed=NAxoneTreeChain::ParseTopology(request.proposedTopology);NAxoneTreeChain::ValidateExtension(previous,proposed);
        Need(request.maximumNewSections>=1 && request.maximumNewSections<=16 && request.maximumNewNodes>=1 && request.maximumNewNodes<=4096 &&
             request.maximumNewDelaySamples>=1 && request.maximumNewDelaySamples<=1048576,"attachment_budget_outside_scope");
        Need(proposed.sections.size()>previous.sections.size() && proposed.sections.size()-previous.sections.size()<=request.maximumNewSections,"new_section_count_outside_budget");
        Need(request.newSectionProfiles.size()==proposed.sections.size()-previous.sections.size(),"new_section_profile_inventory");
        Need(tree.GetNumComponents()==int(previous.sections.size()),"tree_has_undeclared_sections");
        unsigned nodes=0;std::uint64_t delaySamples=0;
        for(std::size_t i=0;i<proposed.sections.size();++i){const auto& section=proposed.sections[i];
            if(i<previous.sections.size()){
                const auto& old=previous.sections[i];
                Need(section.id==old.id && section.parent==old.parent && section.carrier==old.carrier && section.segments==old.segments &&
                     section.attachSegment==old.attachSegment && section.internodeDelay==old.internodeDelay,"attachment_cannot_edit_or_reorder_old_sections");
                Need(tree.GetComponentByIndex(int(i))->GetName()==old.id,"old_native_order_differs_from_topology");
                oldChildren.insert(tree.GetComponentByIndex(int(i)).Get());continue;
            }
            Need(request.newSectionProfiles.count(section.id),"missing_new_section_profile");
            const auto& profile=request.newSectionProfiles.at(section.id);
            Need(tree.GetStorage()->CheckClass(profile.membraneClass) && tree.GetStorage()->CheckClass(profile.ltZoneClass) &&
                 tree.GetStorage()->CheckClass(profile.positiveGeneratorClass),"missing_immutable_section_profile_class");
            nodes+=unsigned(section.segments);Need(nodes<=request.maximumNewNodes,"new_node_budget_exhausted");
            if(section.carrier=="NAxoneChainAndDelay" && section.segments>1){
                const double ticks=std::floor(section.internodeDelay*frequency);
                Need(std::isfinite(ticks) && ticks>=1 && ticks<=double(request.maximumNewDelaySamples),"new_delay_outside_budget");
                delaySamples+=(std::uint64_t(ticks)+2)*std::uint64_t(section.segments-1);
                Need(delaySamples<=request.maximumNewDelaySamples,"new_fifo_budget_exhausted");
            }
        }
        Nodes(network.Get(),observed);
        observed.erase(std::remove_if(observed.begin(),observed.end(),[&](const auto& n){return n.node==&tree;}),observed.end());Current(observed);
        auto rootObservation=tree.ObserveIdentity();Need(rootObservation.IsCurrent(),"tree_identity_unavailable");
        std::vector<ObservedNode> all=observed;all.insert(all.begin(),{&tree,rootObservation});outputs=Outputs(all);
        result.beforeIdentity=Identity(&tree,request.boundarySources);
        result.beforeNetworkIdentity=Identity(network.Get(),{});
        PreserveOldModel(result.beforeIdentity,result.beforeIdentity,previous);
        staged.reserve(proposed.sections.size()-previous.sections.size());
        for(std::size_t i=previous.sections.size();i<proposed.sections.size();++i){const auto& section=proposed.sections[i];
            auto node=dynamic_pointer_cast<NAxoneCommon>(tree.GetStorage()->TakeObject(section.carrier));Need(node,"new_section_factory_failed");
            staged.push_back({section.id,node,node->ObserveIdentity(),{},false});
            node->Name=section.id;node->SetEnvironment(environment);node->SetGlobalTimeStep(frequency);
            node->ChangeUseIndTimeStepMode((tree.FindProperty("TimeStep")->GetType()&ptPubParameter)==ptPubParameter);
            node->UnInit();staged.back().identity=node->ObserveIdentity();
            const auto marker=node->OperationFailureSequence();Configure(node.Get(),section,request.newSectionProfiles.at(section.id));
            node->Build();node->Init();node->Reset();Need(node->IsReady() && node->IsInit() && !node->HasOperationFailureSince(marker),"new_section_initialization_failed");
            std::vector<ObservedNode> checked;Nodes(node.Get(),checked);
            for(const auto& child:checked)Need(child.node->GetTimeStep()==frequency,"new_section_frequency_mismatch");
            staged.back().identity=node->ObserveIdentity();staged.back().model=Identity(node.Get(),{});
        }
        contextCurrent();Current(observed);CheckUses(outputs,{});
        Need(rootObservation.IsCurrent() && Identity(&tree,request.boundarySources)==result.beforeIdentity,"old_tree_changed_while_staging");
        Need(Identity(network.Get(),{})==result.beforeNetworkIdentity,"old_network_changed_while_staging");
        FlagScope attaching(tree.attaching);
        tree.AdvanceIdentityObservation();mutated=true;result.treeIdentityRevoked=true;
        try{
            const auto marker=tree.OperationFailureSequence(),networkMarker=network->OperationFailureSequence();
            for(auto& item:staged){
                UEPtr<UContainer> base=item.node.Get();Need(tree.AddComponent(base)!=ForbiddenId,"failed_to_own_new_section");
                item.added=true;item.identity=item.node->ObserveIdentity();result.addedSections.push_back(item.id);
            }
            tree.Topology.SetDataDirect(request.proposedTopology);tree.Ready=false;
            {FlagScope internal(tree.attachmentMutation);tree.Build();tree.Init();}
            Need(tree.IsReady() && tree.IsInit() && !tree.HasOperationFailureSince(marker),"attachment_build_failed");
            std::vector<ObservedNode> newObserved;for(const auto& item:staged)Nodes(item.node.Get(),newObserved);
            AllowedUses additions;
            for(std::size_t i=previous.sections.size();i<proposed.sections.size();++i){const auto& section=proposed.sections[i];
                const auto parent=std::find_if(previous.sections.begin(),previous.sections.end(),[&](const auto& p){return p.id==section.parent;});
                if(parent!=previous.sections.end()){
                    auto segment=tree.GetComponentL<NAxoneSegment>(section.parent+".Segment"+std::to_string(section.attachSegment),true);
                    Need(segment,"missing_old_attachment_segment");
                    auto child=dynamic_pointer_cast<NAxoneCommon>(tree.GetComponent(section.id,true));Need(child,"missing_attached_child");
                    additions[&segment->Output].insert(&child->Input);
                }
            }
            const auto validate=[&]{
                contextCurrent();Current(observed);Current(newObserved);InspectInputs(network.Get());CheckUses(outputs,additions);
                for(const auto& item:staged){
                    Need(item.identity.IsCurrent() && item.node->GetOwner().Get()==&tree,"new_section_use_changed");
                    const auto section=std::find_if(proposed.sections.begin(),proposed.sections.end(),[&](const auto& s){return s.id==item.id;});
                    auto parent=tree.GetComponentL<NAxoneSegment>(section->parent+".Segment"+std::to_string(section->attachSegment),true);
                    Need(parent,"missing_new_section_parent");
                    const auto current=Identity(item.node.Get(),{{&parent->Output,"attachment_source"}});
                    Need(InternalModel(current)==InternalModel(item.model),"new_profile_or_internal_graph_changed");
                }
                result.afterIdentity=Identity(&tree,request.boundarySources);PreserveOldModel(result.beforeIdentity,result.afterIdentity,proposed);
                result.afterNetworkIdentity=Identity(network.Get(),{});PreserveOldNetwork(result.beforeNetworkIdentity,result.afterNetworkIdentity,treePath);
                Need(!tree.HasOperationFailureSince(marker) && !network->HasOperationFailureSince(networkMarker),"native_failure_during_attachment");
            };
            validate();result.status=AxoneTreeAttachmentStatus::Prepared;
            Need(!approve || approve(result),"participant_rejected_attachment");validate();
            result.status=AxoneTreeAttachmentStatus::Applied;return result;
        }catch(...){
            result.reason=Failure();bool cleanup=true;
            try{
                contextCurrent();Current(observed);
                tree.Topology.SetDataDirect(oldText);tree.active=previous;tree.Ready=false;
                for(const auto& port:proposed.ports)if(!previous.ports.count(port.first))tree.DelPropertyAlias(port.first);
                std::set<const UContainer*> removed;
                {FlagScope releasing(tree.releasing);
                    for(int i=tree.GetNumComponents()-1;i>=0;--i){auto child=tree.GetComponentByIndex(i);
                        if(!oldChildren.count(child.Get())){
                            auto net=dynamic_cast<UNet*>(child.Get());Need(net,"unexpected_non_network_attachment_child");
                            removed.insert(child.Get());net->BreakLinks();tree.DelComponent(child,true);
                        }
                    }
                }
                cleanup=cleanupDetached();for(const auto& item:staged)if(item.added && !removed.count(item.node.Get()))cleanup=false;
                const auto marker=tree.OperationFailureSequence();
                {FlagScope internal(tree.attachmentMutation);tree.Build();tree.Init();}
                contextCurrent();Current(observed);CheckUses(outputs,{});
                Need(cleanup && tree.IsReady() && tree.IsInit() && !tree.HasOperationFailureSince(marker),"rollback_native_structure_failed");
                result.afterIdentity=Identity(&tree,request.boundarySources);
                result.afterNetworkIdentity=Identity(network.Get(),{});
                Need(result.afterIdentity==result.beforeIdentity,"rollback_physics_or_bindings_changed");
                Need(result.afterNetworkIdentity==result.beforeNetworkIdentity,"rollback_network_not_restored");
                result.rollbackVerified=true;result.status=AxoneTreeAttachmentStatus::RolledBack;
            }catch(...){
                result.reason+="; rollback: "+Failure();result.afterIdentity={};result.afterNetworkIdentity={};
                try{contextCurrent();Current(observed);
                    if(tree.IsReady() && tree.IsInit())result.afterIdentity=Identity(&tree,request.boundarySources);
                    result.afterNetworkIdentity=Identity(network.Get(),{});
                }catch(...){}
                tree.attachmentFailed=true;tree.Ready=false;
                result.status=AxoneTreeAttachmentStatus::Inconsistent;
            }
            return result;
        }
    }catch(...){
        result.reason=Failure();
        if(!cleanupDetached()){
            tree.AdvanceIdentityObservation();tree.attachmentFailed=true;tree.Ready=false;
            result.treeIdentityRevoked=true;result.status=AxoneTreeAttachmentStatus::Inconsistent;
        }else if(mutated){tree.attachmentFailed=true;tree.Ready=false;result.status=AxoneTreeAttachmentStatus::Inconsistent;}
        return result;
    }
}
}
