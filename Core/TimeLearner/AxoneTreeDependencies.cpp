#include "AxoneTreeDependencies.h"
#include "ModelIdentity.h"
#include "../NNeuronAxoneTimeLearner.h"
#include "../NDatasetMatrix.h"
#include "../NAxoneDelay.h"
#include "../NAxoneSegment.h"
#include "../NPulseGenerator.h"
#include "../NPulseSynapseCommon.h"
#include <QJsonArray>
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
void Collect(UEPtr<UContainer> node,std::vector<UEPtr<UContainer>>& nodes){
    nodes.push_back(node);for(int i=0;i<node->GetNumComponents();++i)Collect(node->GetComponentByIndex(i),nodes);
}
UContainer* Top(UContainer* node,const UNet& network){
    while(node && node->GetOwner().Get()!=&network)node=node->GetOwner().Get();return node;
}
std::string Path(UContainer* node,UNet& network){return node->GetLongName(&network);}
using Graph=std::map<std::string,std::set<std::string>>;
std::set<std::string> Reach(const Graph& graph,std::set<std::string> seen){
    std::vector<std::string> queue(seen.begin(),seen.end());
    for(std::size_t i=0;i<queue.size();++i){const auto at=graph.find(queue[i]);if(at==graph.end())continue;
        for(const auto& to:at->second)if(seen.insert(to).second)queue.push_back(to);}
    return seen;
}
QJsonArray Strings(const std::vector<std::string>& values){QJsonArray out;for(const auto& value:values)out.append(QString::fromStdString(value));return out;}
}

AxoneTreeDependencyResult DiscoverAxoneTreeDependencies(UNet& network,NAxoneTreeChain& tree,
        const std::vector<UEPtr<UContainer>>& changedObjects){
    AxoneTreeDependencyResult result;
    result.evidence={{"kind","axone_tree_dependency_audit"},{"schema_version",1},
        {"scope","conservative native section closure; no permission or training-certificate transfer"},
        {"model_calculated",false},{"model_reset",false},{"model_edited",false}};
    try{
        Need(network.GetEnvironment() && network.GetEnvironment()->GetModel()==UEPtr<UNet>(&network) &&
            tree.GetOwner().Get()==&network && network.IsReady() && network.IsInit(),"dependency_top_level_ready_context_required");
        const auto life=network.ObserveLifecycle();const auto time=network.GetEnvironment()->GetTime().GetTime();
        const auto before=NmsdkTools::IdentifyModel(&network);
        Need(before["valid"].toBool(),"dependency_full_model_identity_invalid");
        const auto topology=NAxoneTreeChain::ParseTopology(tree.Topology.GetData());
        Need(tree.IsReady() && tree.IsInit() && tree.GetNumComponents()==int(topology.sections.size()),"dependency_topology_child_inventory_mismatch");
        std::map<const UContainer*,std::string> vertices;
        std::map<std::string,UEPtr<NAxoneCommon>> sections;
        std::map<std::string,UEPtr<NPulseNeuron>> receivers;
        std::set<std::string> sourceVertices;
        std::vector<UEPtr<UContainer>> nodes;
        Collect(UEPtr<UContainer>(&network),nodes);
        const auto treePath=Path(&tree,network);
        const auto entry="tree-entry:"+treePath,output="tree-output:"+treePath,other="tree-other-output:"+treePath;
        for(const auto& node:nodes){
            Need(node->IsReady() && node->IsInit() && node->GetTimeStep()==network.GetTimeStep(),"dependency_nonuniform_or_uninitialized_node");
            if(node.Get()==&network || node.Get()==&tree)continue;
            auto root=Top(node.Get(),network);Need(root!=nullptr,"dependency_node_outside_root");
            if(root==&tree){
                auto section=node.Get();while(section->GetOwner().Get()!=&tree)section=section->GetOwner().Get();
                vertices[node.Get()]="section:"+section->GetName();
            }else{
                const auto name="root:"+Path(root,network);vertices[node.Get()]=name;
                if(auto receiver=dynamic_cast<NPulseNeuron*>(root))receivers[name]=receiver;
                else if(dynamic_cast<NDatasetMatrix*>(root) || dynamic_cast<NPulseGenerator*>(root))sourceVertices.insert(name);
                else if(auto controller=dynamic_cast<NNeuronAxoneTimeLearner*>(root)){
                    Need(controller->GetNumComponents()==0,"dependency_controller_has_physical_children");
                }else Need(dynamic_cast<NAxoneDelay*>(root) || dynamic_cast<NAxoneSegment*>(root) ||
                    dynamic_cast<NPulseSynapseCommon*>(root),"dependency_unknown_physical_root");
            }
        }
        Graph graph;
        const auto edge=[&](const std::string& from,const std::string& to){if(from!=to)graph[from].insert(to);};
        const auto propertyVertex=[&](const UIProperty* property,bool asSource){
            Need(property!=nullptr,"dependency_null_property");auto owner=dynamic_cast<UContainer*>(property->GetOwner());
            Need(owner && owner!=&network,"dependency_property_outside_physical_roots");
            if(owner==&tree){
                if(property==&tree.Input)return entry;
                if(property==&tree.Output)return output;
                return asSource?other:entry;
            }
            const auto at=vertices.find(owner);Need(at!=vertices.end(),"dependency_property_owner_not_discovered");return at->second;
        };
        const auto incoming=tree.Input.GetDataSources();
        Need(incoming.size()==1 && tree.Input.CanInspectDataSources() && !tree.Input.UsesExternalDataSource(),"dependency_single_ordinary_source_required");
        auto primary=dynamic_cast<NPulseGenerator*>(incoming.front()->GetOwner());
        Need(primary && incoming.front()==&primary->Output && sourceVertices.count(vertices.at(primary)),"dependency_tree_source_is_not_ordinary_generator");
        for(const auto& section:topology.sections){
            auto physical=dynamic_pointer_cast<NAxoneCommon>(tree.GetComponent(section.id,true));Need(bool(physical),"dependency_missing_section");
            int count=0;
            if(section.carrier=="NAxoneChain"){
                auto chain=dynamic_pointer_cast<NAxoneChain>(physical);Need(bool(chain),"dependency_section_carrier_mismatch");count=chain->NumSegments.GetData();
            }else{
                auto chain=dynamic_pointer_cast<NAxoneChainAndDelay>(physical);Need(bool(chain),"dependency_section_carrier_mismatch");count=chain->NumNodes.GetData();
            }
            Need(count==section.segments,"dependency_section_length_mismatch");sections[section.id]=physical;
            if(section.parent.empty()){
                Need(!physical->Input.IsConnected() && !physical->Input.UsesExternalDataSource(),"dependency_root_input_bypasses_tree_copy");
                edge(entry,"section:"+section.id);
            }else{
                auto tap=tree.GetComponentL<NAxoneSegment>(section.parent+".Segment"+std::to_string(section.attachSegment),true);
                const auto links=physical->Input.GetDataSources();
                Need(tap && physical->Input.CanInspectDataSources() && !physical->Input.UsesExternalDataSource() &&
                    links.size()==1 && links.front()==&tap->Output,"dependency_declared_attachment_not_actual");
            }
            // Unknown outputs/parameter aliases of the composite are kept as a
            // whole-tree over-approximation. Its primary Output is exact below.
            edge("section:"+section.id,other);
        }
        for(const auto& port:topology.ports){
            // Composite aliases belong to UNet's nested-property registry;
            // UComponent::FindProperty only resolves aliases of local fields.
            const auto alias=tree.GetPropertyAlias(port.first);
            Need(alias && alias->ComponentPath==port.second && alias->PropertyName=="Output" &&
                tree.ResolveAlias(port.first)==port.second+".Output","dependency_port_alias_mismatch");
            const auto owner=tree.GetComponent(alias->ComponentPath,true);
            Need(owner.Get()==sections.at(port.second).Get() && owner->FindProperty(alias->PropertyName).Get()==&sections.at(port.second)->Output,
                "dependency_port_alias_mismatch");
        }
        edge("section:"+topology.ports.at(topology.outputPort),output);
        std::set<std::pair<const UIProperty*,const UContainer*>> forwardListeners;
        std::set<const UIProperty*> inspectedInputs;
        unsigned propertyEdges=0,nativeListeners=0;
        for(const auto& node:nodes)for(const auto& [name,descriptor]:node->GetPropertiesList()){
            auto input=dynamic_cast<UIPropertyInput*>(descriptor.Property.Get());if(!input || !inspectedInputs.insert(input).second)continue;
            Need(!input->UsesExternalDataSource(),"dependency_uninspectable_external_data_source");
            if(!input->IsConnected())continue;
            const auto links=input->GetDataSources();Need(input->CanInspectDataSources() && !links.empty(),"dependency_uninspectable_binding");
            for(const auto* source:links){
                edge(propertyVertex(source,true),propertyVertex(input,false));
                forwardListeners.insert({source,dynamic_cast<UContainer*>(input->GetOwner())});++propertyEdges;
            }
        }
        for(const auto& node:nodes)for(const auto& [name,descriptor]:node->GetPropertiesList()){
            auto physicalOutput=dynamic_cast<UIPropertyOutput*>(descriptor.Property.Get());if(!physicalOutput)continue;
            for(std::size_t i=0;i<physicalOutput->GetNumConnectors();++i){
                auto input=physicalOutput->GetConnectorProperty(int(i));if(!input)continue;
                const auto links=input->GetDataSources();
                Need(input->CanInspectDataSources() && std::find(links.begin(),links.end(),physicalOutput)!=links.end(),"dependency_reverse_property_listener_mismatch");
                edge(propertyVertex(physicalOutput,true),propertyVertex(input,false));
            }
            if(auto item=dynamic_cast<UItem*>(node.Get()))for(int i=0;i<item->GetNumAConnectors(name);++i){
                auto consumer=item->GetAConnectorByIndex(name,i);if(!consumer)continue;++nativeListeners;
                Need(forwardListeners.count({physicalOutput,consumer.Get()}),"dependency_native_listener_without_inspectable_forward_binding");
            }
        }
        Need(!changedObjects.empty() && changedObjects.size()<=4096,"dependency_empty_or_oversized_change_scope");
        std::set<std::string> seeds;std::vector<std::string> changes;
        for(const auto& object:changedObjects){
            Need(object && object.Get()!=&tree && Top(object.Get(),network)==&tree,"dependency_change_outside_axon_section");
            Need(seeds.insert(vertices.at(object.Get())).second ||
                std::find(changes.begin(),changes.end(),Path(object.Get(),network))==changes.end(),"dependency_duplicate_change_object");
            changes.push_back(Path(object.Get(),network));
        }
        const auto affected=Reach(graph,seeds);
        bool groupCycle=false;
        for(const auto& [from,targets]:graph)for(const auto& to:targets)
            groupCycle=groupCycle || Reach(graph,{to}).count(from)!=0;
        for(const auto& [id,section]:sections)if(affected.count("section:"+id))result.affectedSections.push_back(id);
        QJsonArray receiverNames;
        bool feedback=false;
        for(const auto& [vertex,receiver]:receivers){
            if(affected.count(vertex)){result.affectedReceivers.push_back(receiver);receiverNames.append(QString::fromStdString(Path(receiver.Get(),network)));}
            const auto downstream=Reach(graph,{vertex});
            for(const auto& [id,section]:sections)feedback=feedback || downstream.count("section:"+id);
            for(const auto& source:sourceVertices)feedback=feedback || downstream.count(source);
        }
        const auto after=NmsdkTools::IdentifyModel(&network);
        Need(after==before && life.IsCurrent() && time==network.GetEnvironment()->GetTime().GetTime(),"dependency_model_or_clock_changed_during_audit");
        result.complete=true;result.feedForwardSafe=!feedback && !groupCycle;
        result.evidence.insert("complete",true);result.evidence.insert("feed_forward_safe",result.feedForwardSafe);
        result.evidence.insert("full_model_sha256",before["sha256"]);result.evidence.insert("changed_objects",Strings(changes));
        result.evidence.insert("affected_sections",Strings(result.affectedSections));result.evidence.insert("affected_receivers",receiverNames);
        result.evidence.insert("property_edges_read",int(propertyEdges));result.evidence.insert("native_listeners_checked",int(nativeListeners));
        result.evidence.insert("receivers_discovered",int(receivers.size()));result.evidence.insert("source_roots_discovered",int(sourceVertices.size()));
        result.evidence.insert("has_receiver_feedback_to_axon_or_source",feedback);
        result.evidence.insert("has_cycle_between_conservative_groups",groupCycle);
    }catch(const std::exception& error){
        result.complete=false;result.feedForwardSafe=false;result.affectedSections.clear();result.affectedReceivers.clear();
        result.reasons.push_back(error.what());result.evidence.insert("complete",false);result.evidence.insert("feed_forward_safe",false);
        result.evidence.insert("failure",QString::fromStdString(error.what()));
    }
    return result;
}
}
