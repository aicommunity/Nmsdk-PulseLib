#include "AxoneArborAttachment.h"
#include "AxoneArborSandbox.h"
#include "AxoneDelayAuthority.h"
#include "AxoneTreeDependencies.h"
#include "NativeOperationChecks.h"
#include "../NAxoneSegment.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool okay,const char* why){if(!okay)throw std::invalid_argument(why);}
bool Identifier(const std::string& value){
    const auto letter=[](char c){return (c>='a' && c<='z') || (c>='A' && c<='Z');};
    return !value.empty() && value.size()<=64 && letter(value.front()) && std::all_of(value.begin(),value.end(),[&](char c){return letter(c) || (c>='0' && c<='9') || c=='_';});
}
void Collect(UEPtr<UContainer> node,std::vector<UEPtr<UContainer>>& out){out.push_back(node);for(int i=0;i<node->GetNumComponents();++i)Collect(node->GetComponentByIndex(i),out);}
QJsonObject SourceProfile(UEPtr<NDatasetMatrix> dataset){
    auto source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(source),"attachment_missing_ordinary_source");
    const auto identity=NmsdkTools::IdentifyModel(source.Get());Need(identity["valid"].toBool(),"attachment_invalid_source_identity");
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();Need(nodes.size()==1,"attachment_source_has_children");
    auto node=nodes[0].toObject();auto parameters=node["parameters"].toObject();parameters.remove("Frequency");parameters.remove("Delay");
    node["parameters"]=parameters;nodes[0]=node;model["nodes"]=nodes;return model;
}
std::string Encode(const AxoneTreeTopology& topology){
    QJsonArray rows;QJsonObject ports;for(const auto& section:topology.sections){
        QJsonObject row{{"id",QString::fromStdString(section.id)},{"parent",QString::fromStdString(section.parent)},
            {"carrier",QString::fromStdString(section.carrier)},{"segments",section.segments},{"attach_segment",section.attachSegment}};
        if(section.carrier=="NAxoneChainAndDelay")row["internode_delay_s"]=section.internodeDelay;rows.append(row);}
    for(const auto& port:topology.ports)ports[QString::fromStdString(port.first)]=QString::fromStdString(port.second);
    return QJsonDocument(QJsonObject{{"schema_version",1},{"sections",rows},{"ports",ports},{"output_port",QString::fromStdString(topology.outputPort)}}).toJson(QJsonDocument::Compact).toStdString();
}
QJsonObject RetainedModel(const QJsonObject& before,const QJsonObject& after,const QString& treePath){
    Need(before["valid"].toBool() && after["valid"].toBool(),"attachment_invalid_retained_model");
    const auto old=before["model"].toObject();auto projected=after["model"].toObject();std::map<QString,QJsonObject> wanted;
    for(const auto& entry:old["nodes"].toArray())wanted.emplace(entry.toObject()["path"].toString(),entry.toObject());
    QJsonArray nodes;for(const auto& entry:projected["nodes"].toArray()){
        auto node=entry.toObject();const auto path=node["path"].toString();if(!wanted.count(path))continue;
        if(path=="$" || path==treePath){const auto previous=wanted.at(path);QJsonArray order;
            for(const auto& name:node["child_order"].toArray())if(previous["child_order"].toArray().contains(name))order.append(name);node["child_order"]=order;
            if(path==treePath){auto parameters=node["parameters"].toObject();parameters["Topology"]=previous["parameters"].toObject()["Topology"];node["parameters"]=parameters;
                std::set<QString> names;for(const auto& alias:previous["aliases"].toArray())names.insert(alias.toObject()["name"].toString());
                QJsonArray aliases;for(const auto& alias:node["aliases"].toArray())if(names.count(alias.toObject()["name"].toString()))aliases.append(alias);node["aliases"]=aliases;}}
        nodes.append(node);
    }
    projected["nodes"]=nodes;QJsonArray bindings,caches;
    for(const auto& entry:projected["bindings"].toArray()){const auto target=entry.toObject()["target"].toString();if(wanted.count(target.left(target.lastIndexOf(':'))))bindings.append(entry);}
    for(const auto& entry:projected["caches"].toArray())if(wanted.count(entry.toObject()["path"].toString()))caches.append(entry);
    projected["bindings"]=bindings;projected["caches"]=caches;return projected;
}
bool RetainedImages(const QJsonObject& before,const QJsonObject& after){
    std::set<QString> names;for(const auto& entry:before["class_definitions"].toArray())names.insert(entry.toObject()["name"].toString());
    QJsonArray retained;for(const auto& entry:after["class_definitions"].toArray())if(names.count(entry.toObject()["name"].toString()))retained.append(entry);
    return NmsdkTools::ModelImageDefinitionsFingerprint(retained)==before["image_definitions_sha256"].toString();
}
void RequireNoForeignOutputs(const std::vector<UEPtr<UContainer>>& roots){
    std::vector<UEPtr<UContainer>> nodes;for(const auto& root:roots)Collect(root,nodes);std::set<UContainer*> owned;
    for(const auto& node:nodes)owned.insert(node.Get());
    for(const auto& node:nodes)for(const auto& entry:node->GetPropertiesList())if(auto output=dynamic_cast<UIPropertyOutput*>(entry.second.Property.Get())){
        for(std::size_t i=0;i<output->GetNumConnectors();++i){auto input=output->GetConnectorProperty(int(i));
            Need(input && owned.count(dynamic_cast<UContainer*>(input->GetOwner())),"attachment_foreign_property_listener_blocks_rollback");}
        if(auto item=dynamic_cast<UItem*>(node.Get()))for(int i=0;i<item->GetNumAConnectors(entry.first);++i){const auto receiver=item->GetAConnectorByIndex(entry.first,i);
            Need(receiver && owned.count(receiver.Get()),"attachment_foreign_native_listener_blocks_rollback");}
    }
}
}

AxoneArborAttachmentResult AxoneArborAttachment::Apply(const AxoneArborBindings& working,const AxoneArborAttachmentConfig& config){
    AxoneArborAttachmentResult result;result.bindings=working;
    auto& report=result.report;report={{"kind","axone_arbor_attachment"},{"schema_version",1},{"run_id",QString::fromStdString(config.runId)},
        {"attached",false},{"state","Preparing"},{"training_attested",false},{"classification_verified",false},{"old_certificates_reused",false},
        {"live_model_calculated",false},{"live_model_reset",false},{"dynamic_checkpoint_restored",false},{"unused_prepared_images_may_remain",true}};
    AxoneArborSandbox donor;std::unique_ptr<AxoneDelayAuthority> authority;
    std::vector<UEPtr<UContainer>> clones;std::vector<UModuleIdentityObservation> cloneUses,oldUses;
    std::vector<QJsonObject> profiles;UEPtr<NPulseNeuron> newReceiver;UModuleIdentityObservation receiverUse,treeUse;
    std::vector<NmsdkTools::ModelBoundarySources> oldReceiverPorts;std::vector<QJsonObject> oldReceiverModels;
    std::string oldTopology,proposedTopology;QJsonObject before,beforeArchive;ULongTime time=0;
    AxoneTreeDependencyResult dependenciesBefore;
    bool entered=false,liveMutation=false,topologyAssigned=false,leasesRequired=false;
    const auto originalsCurrent=[&]{for(const auto& use:oldUses)if(!use.IsCurrent())return false;return true;};
    const auto installedCurrent=[&]{
        if(!newReceiver || !receiverUse.IsCurrent() || newReceiver->GetOwner()!=working.network)return false;
        for(std::size_t i=0;i<clones.size();++i)if(!cloneUses[i].IsCurrent() || clones[i]->GetOwner()!=working.tree)return false;return true;
    };
    const auto cleanup=[&]() noexcept {
        bool okay=true;
        try{if(newReceiver && receiverUse.IsCurrent() && !newReceiver->GetOwner())newReceiver->GetStorage()->ReturnObject(newReceiver.Get());}catch(...){okay=false;}
        for(std::size_t i=0;i<clones.size();++i)try{if(cloneUses[i].IsCurrent() && !clones[i]->GetOwner())clones[i]->GetStorage()->ReturnObject(clones[i]);}catch(...){okay=false;}
        if(!donor.Clear())okay=false;if(authority)authority->Release();
        if(entered && treeUse.IsCurrent())working.tree->attachmentEditing=false;
        return okay;
    };
    try{
        Need(working.network && working.tree && working.dataset && !config.runId.empty() && Identifier(config.prefix) && Identifier(config.parentSection) &&
            Identifier(config.receiverName) && Identifier(config.receiverId) && bool(config.onArchive),"attachment_invalid_request_or_archive_sink");
        Need(working.receivers.size()<16 && !working.network->GetComponent(config.receiverName,true) && !working.network->FindProperty(config.receiverName),"attachment_receiver_limit_or_name_collision");
        for(const auto& receiver:working.receivers)Need(receiver.id!=config.receiverId,"attachment_duplicate_receiver_id");
        const auto initialBindings=NmsdkTools::InspectAxoneArborBindings(working);Need(!working.tree->attachmentEditing,"attachment_edit_already_in_progress");
        const auto descriptions=initialBindings["receivers"].toArray();
        for(std::size_t i=0;i<working.receivers.size();++i){NmsdkTools::ModelBoundarySources ports;const auto paths=descriptions[int(i)].toObject()["paths"].toArray();
            for(std::size_t p=0;p<working.receivers[i].paths.size();++p){const auto& path=working.receivers[i].paths[p];
                const UIProperty* source=paths[int(p)].toObject()["source_endpoint"].toString()=="tree_output"?static_cast<const UIProperty*>(&working.tree->Output):
                    static_cast<const UIProperty*>(&working.tree->GetPortComponent(path.port)->Output);ports[source]=QString::fromStdString(path.id);}
            oldReceiverPorts.push_back(ports);oldReceiverModels.push_back(NmsdkTools::IdentifyModel(working.receivers[i].receiver.Get(),ports));}
        treeUse=working.tree->ObserveIdentity();working.tree->attachmentEditing=true;entered=true;
        oldTopology=working.tree->Topology.GetData();const auto previous=NAxoneTreeChain::ParseTopology(oldTopology);
        auto parent=std::find_if(previous.sections.begin(),previous.sections.end(),[&](const AxoneTreeSection& section){return section.id==config.parentSection;});
        Need(parent!=previous.sections.end() && config.attachSegment>0 && config.attachSegment<=unsigned(parent->segments),"attachment_invalid_existing_segment");
        auto tap=working.tree->GetComponentL<NAxoneSegment>(config.parentSection+".Segment"+std::to_string(config.attachSegment),true);
        Need(tap && tap->IsReady() && tap->IsInit(),"attachment_missing_physical_segment");
        dependenciesBefore=DiscoverAxoneTreeDependencies(*working.network,*working.tree,{tap.Get()});
        Need(dependenciesBefore.complete && dependenciesBefore.feedForwardSafe,"attachment_initial_dependencies_not_closed");report["dependencies_before"]=dependenciesBefore.evidence;
        std::vector<UEPtr<UContainer>> oldNodes;Collect(working.network.Get(),oldNodes);std::vector<UEPtr<NAxoneDelay>> delays;
        for(const auto& node:oldNodes){oldUses.push_back(node->ObserveIdentity());if(auto delay=dynamic_pointer_cast<NAxoneDelay>(node))delays.push_back(delay);}
        authority=std::make_unique<AxoneDelayAuthority>(working.network.Get());leasesRequired=!delays.empty();
        Need(!leasesRequired || authority->TryAcquire(delays),"attachment_existing_delay_permission_conflict");
        before=NmsdkTools::IdentifyModel(working.network.Get());Need(before["valid"].toBool(),"attachment_invalid_initial_model");
        beforeArchive=NmsdkTools::ExportAxoneArborArchive(working);time=working.network->GetEnvironment()->GetTime().GetTime();
        config.onArchive("before",beforeArchive);
        Need(originalsCurrent() && NmsdkTools::IdentifyModel(working.network.Get())==before && working.network->GetEnvironment()->GetTime().GetTime()==time,
            "attachment_before_archive_sink_changed_working_model");
        donor.LoadPreparedBranch(config.preparedArchive,working);const auto& prepared=donor.Bindings();
        Need(SourceProfile(working.dataset)==SourceProfile(prepared.dataset),"attachment_prepared_source_profile_mismatch");
        const auto donorTopology=NAxoneTreeChain::ParseTopology(prepared.tree->Topology.GetData());auto proposed=previous;
        std::map<std::string,std::string> sectionNames,portNames;QJsonArray mapping;
        for(const auto& section:donorTopology.sections){const auto name=config.prefix+"_"+section.id;
            Need(Identifier(name) && !working.tree->GetComponent(name,true) && !working.tree->FindProperty(name),"attachment_section_name_collision_or_length");sectionNames.emplace(section.id,name);}
        for(const auto& port:donorTopology.ports){const auto name=config.prefix+"_"+port.first;
            Need(Identifier(name) && !proposed.ports.count(name) && !working.tree->FindProperty(name),"attachment_port_name_collision_or_length");portNames.emplace(port.first,name);proposed.ports.emplace(name,sectionNames.at(port.second));}
        for(const auto& section:donorTopology.sections){auto next=section;next.id=sectionNames.at(section.id);
            if(section.parent.empty()){next.parent=config.parentSection;next.attachSegment=int(config.attachSegment);}else next.parent=sectionNames.at(section.parent);
            proposed.sections.push_back(next);
            auto sourceSection=prepared.tree->GetComponent(section.id,true);Need(bool(sourceSection),"attachment_prepared_section_missing");
            profiles.push_back(NmsdkTools::AxoneSectionAttachmentProfile(sourceSection));auto clone=NmsdkTools::CloneDetachedAxoneSection(sourceSection);
            clone->Name=next.id;clones.push_back(clone);cloneUses.push_back(clone->ObserveIdentity());
            mapping.append(QJsonObject{{"prepared_section",QString::fromStdString(section.id)},{"installed_section",QString::fromStdString(next.id)}});
        }
        proposedTopology=Encode(proposed);NAxoneTreeChain::ParseTopology(proposedTopology);NAxoneTreeChain::ValidateExtension(previous,proposed);
        report["section_mapping"]=mapping;report["parent_section"]=QString::fromStdString(config.parentSection);report["attach_segment"]=int(config.attachSegment);
        report["prepared_archive_sha256"]=config.preparedArchive["sha256"];report["working_before_sha256"]=before["sha256"];
        Need(donor.WorkingUnchanged() && originalsCurrent() && (!leasesRequired || authority->IsCurrent()),"attachment_working_changed_during_preparation");
        const auto operation=working.network->OperationFailureSequence();liveMutation=true;report["state"]="Installing";
        working.tree->Topology=proposedTopology;topologyAssigned=working.tree->Topology.GetData()==proposedTopology;
        Need(topologyAssigned,"attachment_topology_assignment_rejected");
        for(std::size_t i=0;i<clones.size();++i){
            try{Need(working.tree->AddComponent(clones[i])!=ForbiddenId,"attachment_add_section_failed");}
            catch(...){cloneUses[i]=clones[i]->ObserveIdentity();throw;}
            cloneUses[i]=clones[i]->ObserveIdentity();Need(clones[i]->GetName()==sectionNames.at(donorTopology.sections[i].id),"attachment_section_was_renamed");
            if(config.onSectionInstalled)config.onSectionInstalled(i);
        }
        Need(working.tree->Topology.GetData()==proposedTopology,"attachment_section_audit_changed_topology");
        Need(working.tree->Build() && working.tree->IsReady(),"attachment_tree_build_failed");NmsdkTools::InitializeNative(working.tree.Get());
        for(std::size_t i=0;i<clones.size();++i)Need(NmsdkTools::AxoneSectionAttachmentProfile(clones[i])==profiles[i],"attachment_prepared_carrier_profile_changed");
        const auto& donorReceiver=prepared.receivers.front();NmsdkTools::ModelBoundarySources sourcePorts,targetPorts;AxoneArborReceiverBinding added;
        added.id=config.receiverId;QJsonArray endpointMapping;const auto donorDescription=NmsdkTools::InspectAxoneArborBindings(prepared)["receivers"].toArray()[0].toObject()["paths"].toArray();
        for(std::size_t i=0;i<donorReceiver.paths.size();++i){const auto& path=donorReceiver.paths[i];auto next=path;next.port=portNames.at(path.port);added.paths.push_back(next);
            const auto endpoint=donorDescription[int(i)].toObject()["source_endpoint"].toString();
            const UIProperty* source=endpoint=="tree_output"?static_cast<const UIProperty*>(&prepared.tree->Output):static_cast<const UIProperty*>(&prepared.tree->GetPortComponent(path.port)->Output);
            sourcePorts[source]=QString::fromStdString(path.id);targetPorts[&working.tree->GetPortComponent(next.port)->Output]=QString::fromStdString(path.id);
            endpointMapping.append(QJsonObject{{"path",QString::fromStdString(path.id)},{"prepared_endpoint",endpoint},{"installed_endpoint","section_output"},
                {"installed_port",QString::fromStdString(next.port)}});
        }
        const auto receiverSnapshot=NmsdkTools::ExportPhysicalGraphForEdit(donorReceiver.receiver.Get(),sourcePorts);
        newReceiver=dynamic_pointer_cast<NPulseNeuron>(NmsdkTools::ImportPhysicalGraphForEdit(receiverSnapshot,working.network->GetStorage(),working.network->GetEnvironment(),targetPorts));
        Need(bool(newReceiver),"attachment_receiver_import_failed");receiverUse=newReceiver->ObserveIdentity();newReceiver->Name=config.receiverName;
        try{Need(working.network->AddComponent(newReceiver.Get())!=ForbiddenId,"attachment_add_receiver_failed");}
        catch(...){receiverUse=newReceiver->ObserveIdentity();throw;}
        receiverUse=newReceiver->ObserveIdentity();Need(newReceiver->GetName()==config.receiverName,"attachment_receiver_was_renamed");
        NmsdkTools::InitializeNative(working.network.Get());NmsdkTools::RequireNativeOperationsUnchanged(*working.network,operation);
        added.receiver=newReceiver;auto complete=working;complete.receivers.push_back(added);NmsdkTools::InspectAxoneArborBindings(complete);
        const auto expectedReceiver=NmsdkTools::IdentifyModel(donorReceiver.receiver.Get(),sourcePorts);
        Need(NmsdkTools::IdentifyModel(newReceiver.Get(),targetPorts)==expectedReceiver,"attachment_receiver_physics_changed");
        const auto treePath=QString::fromStdString("$."+working.tree->GetLongName(working.network.Get()));
        auto after=NmsdkTools::IdentifyModel(working.network.Get());
        Need(originalsCurrent() && installedCurrent() && working.tree->Topology.GetData()==proposedTopology &&
            RetainedModel(before,after,treePath)==before["model"].toObject() && working.network->GetEnvironment()->GetTime().GetTime()==time,
            "attachment_changed_existing_physics_identity_or_clock");
        const auto dependencies=DiscoverAxoneTreeDependencies(*working.network,*working.tree,{tap.Get()});
        Need(dependencies.complete && dependencies.feedForwardSafe && std::find(dependencies.affectedReceivers.begin(),dependencies.affectedReceivers.end(),newReceiver)!=dependencies.affectedReceivers.end(),
            "attachment_actual_dependencies_not_closed");
        report["endpoint_mapping"]=endpointMapping;report["dependencies_after"]=dependencies.evidence;
        if(config.onInstalledAudit)config.onInstalledAudit();
        Need(originalsCurrent() && installedCurrent() && NmsdkTools::IdentifyModel(working.network.Get())==after,"attachment_install_audit_changed_model");
        const auto afterArchive=NmsdkTools::ExportAxoneArborArchive(complete);Need(RetainedImages(beforeArchive,afterArchive),"attachment_changed_existing_image_definitions");
        config.onArchive("after",afterArchive);
        Need(originalsCurrent() && installedCurrent() && NmsdkTools::IdentifyModel(working.network.Get())==after && working.network->GetEnvironment()->GetTime().GetTime()==time &&
            NmsdkTools::ModelImageDefinitionsFingerprint(NmsdkTools::CaptureModelImageDefinitions(working.network.Get()))==afterArchive["image_definitions_sha256"].toString(),
            "attachment_after_archive_sink_changed_model_or_images");
        report["attached"]=true;report["state"]="Attached";report["working_after_sha256"]=after["sha256"];
        report["old_objects_parameters_and_bindings_preserved"]=true;report["clock_preserved"]=true;result.attached=true;result.bindings=complete;
        if(!cleanup()){result.recoveryRequired=true;report["state"]="RecoveryRequired";}return result;
    }catch(const std::exception& error){
        report["reason"]=error.what();report["state"]=liveMutation?"RollingBack":"Rejected";
        if(liveMutation){bool restored=false;
            try{
                Need(originalsCurrent() && treeUse.IsCurrent(),"attachment_old_identity_lost_before_rollback");
                if(newReceiver && receiverUse.IsCurrent() && newReceiver->GetOwner()==working.network)working.network->DelComponent(newReceiver->GetName());
                if(topologyAssigned){
                    for(std::size_t i=0;i<working.receivers.size();++i)Need(NmsdkTools::IdentifyModel(working.receivers[i].receiver.Get(),oldReceiverPorts[i])==oldReceiverModels[i],
                        "attachment_old_receiver_changed_before_rollback");
                    std::vector<UEPtr<UContainer>> added;for(std::size_t i=0;i<clones.size();++i)
                        if(cloneUses[i].IsCurrent() && clones[i]->GetOwner()==working.tree)added.push_back(clones[i]);
                    RequireNoForeignOutputs(added);
                    working.tree->RollbackAttachmentTopology(proposedTopology,oldTopology);
                }
                NmsdkTools::InitializeNative(working.network.Get());
                restored=originalsCurrent() && NmsdkTools::IdentifyModel(working.network.Get())==before && working.network->GetEnvironment()->GetTime().GetTime()==time;
                if(restored){auto tap=working.tree->GetComponentL<NAxoneSegment>(config.parentSection+".Segment"+std::to_string(config.attachSegment),true);
                    const auto closed=DiscoverAxoneTreeDependencies(*working.network,*working.tree,{tap.Get()});
                    restored=closed.complete && closed.feedForwardSafe && closed.affectedSections==dependenciesBefore.affectedSections && closed.affectedReceivers==dependenciesBefore.affectedReceivers;}
                if(restored){const auto archive=NmsdkTools::ExportAxoneArborArchive(working);restored=archive["image_definitions_sha256"]==beforeArchive["image_definitions_sha256"];}
            }catch(...){restored=false;}
            result.physicalRollbackVerified=restored;result.recoveryRequired=!restored;report["physical_rollback_verified"]=restored;report["state"]=restored?"RolledBack":"RecoveryRequired";
        }
        if(!cleanup()){result.recoveryRequired=true;report["state"]="RecoveryRequired";}return result;
    }
}
}
