#include "AxoneReceiverEdit.h"
#include "ModelArchive.h"
#include "../NPulseGenerator.h"
#include "../NPulseChannelCommon.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <exception>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
bool Inside(const UContainer* node,const UContainer* root){
    for(auto current=node;current;current=current->GetOwner().Get())if(current==root)return true;return false;
}
void Collect(UEPtr<UContainer> node,std::vector<UEPtr<UContainer>>& result){
    result.push_back(node);for(int i=0;i<node->GetNumComponents();++i)Collect(node->GetComponentByIndex(i),result);
}
void Ready(UEPtr<UContainer> node,unsigned frequency){
    Need(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"axone_receiver_edit_unready_or_multirate");
    for(int i=0;i<node->GetNumComponents();++i)Ready(node->GetComponentByIndex(i),frequency);
}
NmsdkTools::ModelBoundarySources Ports(const AxoneReceiverEditContext& c){
    Need(c.banks.size()>=2 && c.banks.size()<=16,"axone_receiver_edit_bank_dimension");
    NmsdkTools::ModelBoundarySources result;std::set<std::string> paths,ids;
    for(const auto& bank:c.banks){
        Need(bank.terminal && !bank.sourceId.empty() && paths.insert(bank.membranePath).second && ids.insert(bank.sourceId).second,
             "axone_receiver_edit_duplicate_or_missing_bank");
        Need(result.emplace(bank.terminal,QString::fromStdString(bank.sourceId)).second,"axone_receiver_edit_reused_terminal");
    }
    return result;
}
void Context(const AxoneReceiverEditContext& c){
    Need(c.network && c.receiver && c.receiver->GetEnvironment() &&
         c.receiver->GetEnvironment()->GetModel().Get()==c.network.Get() && Inside(c.receiver.Get(),c.network.Get()),
         "axone_receiver_edit_network_context");
    Need(!c.receiver->UseElementDefaults.GetData(),"axone_receiver_edit_requires_image_owned_physics");
    Need(c.normalization==Normalization::SynapseCount || c.normalization==Normalization::TipResistance,"axone_receiver_edit_normalization");
    Need(c.maximumSynapses>=1 && c.maximumSynapses<=128 && std::isfinite(c.minimumResistance) && c.minimumResistance>0. &&
         std::isfinite(c.maximumResistance) && c.maximumResistance>=c.minimumResistance &&
         std::isfinite(c.maximumTerminalAmplitude) && c.maximumTerminalAmplitude>0.,"axone_receiver_edit_limits");
    Ready(c.receiver.Get(),c.network->GetTimeStep());Ports(c);
    for(const auto& bank:c.banks){auto owner=bank.terminal->GetOwner();
        Need(owner && Inside(owner,c.network.Get()) && !Inside(owner,c.receiver.Get()) &&
             owner->IsReady() && owner->IsInit() && owner->GetTimeStep()==c.receiver->GetTimeStep(),"axone_receiver_edit_terminal_context");}
}
QJsonObject Identity(UEPtr<NPulseNeuron> receiver,const NmsdkTools::ModelBoundarySources& ports){
    auto value=NmsdkTools::IdentifyModel(receiver,ports);Need(value["valid"].toBool(),"axone_receiver_edit_invalid_identity");return value;
}
void PrivateSynapseOutputs(const AxoneReceiverEditContext& c,UEPtr<NPulseMembrane> membrane){
    Need(membrane->GetNumPosChannels()>0,"axone_receiver_edit_missing_exc_channel");
    auto channel=membrane->GetPosChannel(0);Need(channel!=nullptr,"axone_receiver_edit_missing_exc_channel");
    auto allowed=dynamic_cast<UIPropertyInput*>(channel->FindProperty("SynapticInputs").Get());Need(allowed,"axone_receiver_edit_missing_synaptic_input");
    std::set<const UIProperty*> outputs,signalOutputs;std::set<const UContainer*> members;
    for(int i=1;i<=membrane->NumExcitatorySynapses.GetData();++i){
        auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(i),true);
        Need(bool(synapse),"axone_receiver_edit_missing_synapse");members.insert(synapse.Get());signalOutputs.insert(&synapse->Output);
        for(const auto& [name,entry]:synapse->GetPropertiesList())if(auto output=dynamic_cast<UIPropertyOutput*>(entry.Property.Get())){
            if(!(output->GetType() & ptOutput))continue;outputs.insert(output);const bool signal=output==&synapse->Output;
            for(std::size_t k=0;k<output->GetNumConnectors();++k){
                const auto input=output->GetConnectorProperty(int(k));Need(!input || (signal && input==allowed),"axone_receiver_edit_foreign_property_listener");}
            for(int k=0;k<synapse->GetNumAConnectors(name);++k){const auto consumer=synapse->GetAConnectorByIndex(name,k);
                Need(!consumer || (signal && dynamic_cast<UContainer*>(consumer.Get())==static_cast<UContainer*>(channel)),"axone_receiver_edit_foreign_native_listener");}
        }
    }
    std::vector<UEPtr<UContainer>> all;Collect(c.network.Get(),all);
    for(const auto& node:all)if(!members.count(node.Get()))for(const auto& [name,entry]:node->GetPropertiesList())
        if(auto input=dynamic_cast<UIPropertyInput*>(entry.Property.Get())){
            if(!input->IsConnected() && !input->UsesExternalDataSource())continue;
            Need(input->CanInspectDataSources(),"axone_receiver_edit_uninspectable_listener");
            for(const auto source:input->GetDataSources())if(outputs.count(source))Need(input==allowed && signalOutputs.count(source),"axone_receiver_edit_undeclared_consumer");
        }
}
struct PrivatePreview {
    UEPtr<UStorage> storage;UEPtr<NPulseNeuron> receiver;std::vector<UEPtr<NPulseGenerator>> sources;
    ~PrivatePreview(){if(receiver){receiver->BreakLinks();storage->ReturnObject(receiver);}
        for(auto source:sources)if(source){source->BreakLinks();storage->ReturnObject(source);}}
};
QJsonObject NodeParameters(const QJsonObject& identity,const QString& path){
    for(const auto& value:identity["model"].toObject()["nodes"].toArray()){
        const auto node=value.toObject();if(node["path"]==QJsonValue(path))return node["parameters"].toObject();}
    throw std::invalid_argument("axone_receiver_edit_missing_identity_node");
}
void ImageOwnedBanks(const AxoneReceiverEditContext& c,UEPtr<NPulseNeuron> receiver,const QJsonObject& identity){
    if(c.normalization!=Normalization::SynapseCount)return;
    for(const auto& bank:c.banks){
        auto membrane=receiver->GetComponentL<NPulseMembrane>(bank.membranePath,true);Need(bool(membrane),"axone_receiver_edit_missing_bank");
        auto storage=receiver->GetStorage();
        auto image=dynamic_pointer_cast<NPulseSynapseCommon>(storage->TakeObject(membrane->ExcSynapseClassName.GetData()));
        Need(bool(image),"axone_receiver_edit_missing_synapse_image");
        struct ReturnImage{UEPtr<UStorage> storage;UEPtr<NPulseSynapseCommon> image;
            ~ReturnImage(){if(image){image->BreakLinks();storage->ReturnObject(image);}}} lease{storage,image};
        image->SetEnvironment(receiver->GetEnvironment());image->SetGlobalTimeStep(receiver->GetTimeStep());image->Init();
        Ready(image,receiver->GetTimeStep());Need(image->GetNumComponents()==0,"axone_receiver_edit_requires_flat_synapse_image");
        auto expected=NmsdkTools::IdentifyModel(image);Need(expected["valid"].toBool(),"axone_receiver_edit_invalid_synapse_image");
        auto parameters=NodeParameters(expected,"$");parameters.remove("Resistance");
        for(int i=1;i<=membrane->NumExcitatorySynapses.GetData();++i){
            const auto name="ExcSynapse"+std::to_string(i);auto synapse=membrane->GetComponentL<NPulseSynapseCommon>(name,true);
            Need(synapse && synapse->GetNumComponents()==0 && synapse->GetCompClassName()==image->GetCompClassName(),"axone_receiver_edit_heterogeneous_synapse_class");
            auto actual=NodeParameters(identity,QString::fromStdString("$."+bank.membranePath+"."+name));actual.remove("Resistance");
            Need(actual==parameters,"axone_receiver_edit_nonimage_synapse_parameters");
        }
    }
}
QJsonObject UntouchedModel(const QJsonObject& identity,const AxoneReceivingBank& bank,Normalization mode){
    auto model=identity["model"].toObject();QJsonArray nodes,bindings,caches;
    const QString prefix=QString::fromStdString("$."+bank.membranePath),synapsePrefix=prefix+".ExcSynapse";
    const auto ownedSynapse=[&](const QString& path){
        if(!path.startsWith(synapsePrefix))return false;
        const auto suffix=path.mid(synapsePrefix.size());bool valid=false;const int index=suffix.toInt(&valid);
        return valid && index>=1 && QString::number(index)==suffix;
    };
    for(const auto& value:model["nodes"].toArray()){
        auto node=value.toObject();const auto path=node["path"].toString();
        if(mode==Normalization::SynapseCount && ownedSynapse(path))continue;
        if(path==prefix && mode==Normalization::SynapseCount){
            auto parameters=node["parameters"].toObject();parameters.remove("NumExcitatorySynapses");node["parameters"]=parameters;
            QJsonArray order;for(const auto& child:node["child_order"].toArray())if(!ownedSynapse(prefix+"."+child.toString()))order.append(child);
            node["child_order"]=order;
        }
        if(path==synapsePrefix+"1" && mode==Normalization::TipResistance){
            auto parameters=node["parameters"].toObject();parameters.remove("Resistance");node["parameters"]=parameters;
        }
        nodes.append(node);
    }
    for(const auto& value:model["bindings"].toArray()){
        const auto binding=value.toObject();const auto source=binding["source"].toString(),target=binding["target"].toString();
        if(mode==Normalization::SynapseCount && ((target.endsWith(":Input") && ownedSynapse(target.chopped(6)) &&
              binding["kind"]==QJsonValue("stimulus_port") && source==QString::fromStdString(bank.sourceId)) ||
             (source.endsWith(":Output") && ownedSynapse(source.chopped(7)) && target==prefix+".ExcChannel:SynapticInputs")))continue;
        bindings.append(binding);
    }
    for(const auto& value:model["caches"].toArray()){
        const auto cache=value.toObject();
        if(mode==Normalization::SynapseCount && ownedSynapse(cache["path"].toString())){
            Need(cache==QJsonObject{{"path",cache["path"]},{"cached_channels",QJsonArray{}},{"cached_membranes",QJsonArray{}}},
                 "axone_receiver_edit_unsupported_synapse_cache");continue;
        }
        caches.append(cache);
    }
    model["nodes"]=nodes;model["bindings"]=bindings;model["caches"]=caches;return model;
}
void Transform(const AxoneReceiverEditContext& c,UEPtr<NPulseNeuron> receiver,
               const std::vector<UIPropertyOutput*>& ports,const std::vector<AxoneBankParameters>& values,UNet* network){
    const auto marker=receiver->OperationFailureSequence();
    for(std::size_t i=0;i<c.banks.size();++i){
        auto membrane=receiver->GetComponentL<NPulseMembrane>(c.banks[i].membranePath,true);Need(bool(membrane),"axone_receiver_edit_lost_bank");
        std::vector<NameT> names;membrane->GetComponentsList(names);
        for(const auto& name:names)if(name.rfind("ExcSynapse",0)==0){
            auto synapse=membrane->GetComponentL<NPulseSynapseCommon>(name,true);Need(bool(synapse),"axone_receiver_edit_synapse_type");
            if(network)network->BreakLink(ports[i]->GetOwner()->GetLongName(network),ports[i]->GetName(),synapse->GetLongName(network),"Input");
            synapse->Input.DetachFrom();
        }
        if(membrane->NumExcitatorySynapses.GetData()!=values[i].synapses){membrane->NumExcitatorySynapses=values[i].synapses;membrane->Build();}
        for(int k=1;k<=values[i].synapses;++k){
            auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
            Need(bool(synapse),"axone_receiver_edit_new_synapse_missing");synapse->Resistance=values[i].resistance;
            if(network)network->CreateLink(ports[i]->GetOwner()->GetLongName(network),ports[i]->GetName(),synapse->GetLongName(network),"Input",-1,true);
            else{auto item=dynamic_cast<UItem*>(ports[i]->GetOwner());Need(item,"axone_receiver_edit_proxy_has_no_native_output_interface");
                int slot=0;item->Connect(synapse.Get(),ports[i]->GetName(),"Input",slot,true);}
            const auto inputs=synapse->Input.GetDataSources();
            Need(inputs.size()==1 && inputs.front()==ports[i] && !synapse->Input.UsesExternalDataSource() &&
                 synapse->Resistance.GetData()==values[i].resistance,"axone_receiver_edit_binding_or_resistance_readback");
        }
    }
    receiver->Build();receiver->Init();Ready(receiver,c.receiver->GetTimeStep());
    Need(!receiver->HasOperationFailureSince(marker),"axone_receiver_edit_native_operation_failed");
}
std::string ExceptionReason(std::exception_ptr error){try{std::rethrow_exception(error);}catch(const UException& e){return e.what();}
    catch(const std::exception& e){return e.what();}catch(...){return "unknown_axone_receiver_edit_failure";}}
}
std::vector<AxoneBankParameters> ReadAxoneReceivingBanks(const AxoneReceiverEditContext& c){
    Context(c);std::vector<AxoneBankParameters> result;
    for(const auto& bank:c.banks){auto membrane=c.receiver->GetComponentL<NPulseMembrane>(bank.membranePath,true);
        Need(bool(membrane),"axone_receiver_edit_missing_receiving_bank");const int count=membrane->NumExcitatorySynapses.GetData();
        Need(count>=1 && count<=c.maximumSynapses,"axone_receiver_edit_bank_count_limit");double resistance=0.;
        for(int k=1;k<=count;++k){auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
            Need(bool(synapse),"axone_receiver_edit_missing_receiving_synapse");const auto inputs=synapse->Input.GetDataSources();
            Need(inputs.size()==1 && inputs.front()==bank.terminal && !synapse->Input.UsesExternalDataSource(),"axone_receiver_edit_wrong_terminal_binding");
            Need(!synapse->WeightInput.IsConnected() && !synapse->WeightInput.UsesExternalDataSource() && synapse->TrainerClassName.GetData().empty(),
                 "axone_receiver_edit_dynamic_synaptic_weights_unsupported");
            const auto value=synapse->Resistance.GetData();Need(std::isfinite(value) && value>0. && (k==1 || value==resistance),"axone_receiver_edit_nonuniform_resistance");resistance=value;}
        PrivateSynapseOutputs(c,membrane);result.push_back({count,resistance});
    }
    return result;
}
AxoneReceiverEditResult ApplyAxoneReceivingBanks(const AxoneReceiverEditContext& c,
    const std::vector<AxoneBankParameters>& candidate,const std::string& expectedReceiverRevision){
    AxoneReceiverEditResult result;std::vector<AxoneBankParameters> previous;std::vector<UIPropertyOutput*> actualPorts;
    NmsdkTools::ModelBoundarySources boundary;UModuleLifecycleObservation receiverLife,networkLife;
    std::vector<UModuleLifecycleObservation> sourceLives;bool attempted=false;
    try{
        Need(bool(c.checkLease),"axone_receiver_edit_requires_lease_check");c.checkLease();previous=ReadAxoneReceivingBanks(c);boundary=Ports(c);
        result.beforeIdentity=Identity(c.receiver,boundary);
        Need(result.beforeIdentity["sha256"]==QJsonValue(QString::fromStdString(expectedReceiverRevision)),"axone_receiver_edit_stale_revision");
        Need(candidate.size()==previous.size() && candidate.back()==previous.back(),"axone_receiver_edit_fixed_reference_or_dimensions");
        std::size_t changed=0;
        for(std::size_t i=0;i<candidate.size();++i){const auto& value=candidate[i];
            Need(value.synapses>=1 && value.synapses<=c.maximumSynapses && std::isfinite(value.resistance) &&
                 value.resistance>=c.minimumResistance && value.resistance<=c.maximumResistance,"axone_receiver_edit_candidate_bounds");
            Need(c.normalization==Normalization::SynapseCount?value.resistance==previous[i].resistance:value.synapses==1 && previous[i].synapses==1,
                 "axone_receiver_edit_changes_wrong_normalizer");if(value!=previous[i])++changed;actualPorts.push_back(c.banks[i].terminal);}
        Need(changed<=1,"axone_receiver_edit_one_bank_per_transaction");
        if(!changed){result.status=AxoneReceiverEditStatus::Applied;result.noOp=true;result.afterIdentity=result.beforeIdentity;return result;}
        std::size_t changedAt=0;while(candidate[changedAt]==previous[changedAt])++changedAt;
        ImageOwnedBanks(c,c.receiver,result.beforeIdentity);result.rollbackSnapshot=NmsdkTools::ExportPhysicalGraphForEdit(c.receiver.Get(),boundary);
        {PrivatePreview preview;preview.storage=c.receiver->GetStorage();NmsdkTools::ModelBoundarySources proxies;std::vector<UIPropertyOutput*> proxyPorts;
            for(const auto& bank:c.banks){auto proxy=dynamic_pointer_cast<NPulseGenerator>(preview.storage->TakeObject("NPGenerator"));
                Need(bool(proxy),"axone_receiver_edit_proxy_factory");preview.sources.push_back(proxy);proxy->SetEnvironment(c.receiver->GetEnvironment());
                proxy->SetGlobalTimeStep(c.receiver->GetTimeStep());proxy->Frequency=0.;proxy->Init();proxy->Reset();Ready(proxy,c.receiver->GetTimeStep());
                proxies[&proxy->Output]=QString::fromStdString(bank.sourceId);proxyPorts.push_back(&proxy->Output);}
            preview.receiver=dynamic_pointer_cast<NPulseNeuron>(NmsdkTools::ImportPhysicalGraphForEdit(result.rollbackSnapshot,preview.storage,c.receiver->GetEnvironment(),proxies));
            Need(preview.receiver && Identity(preview.receiver,proxies)==result.beforeIdentity,"axone_receiver_edit_preview_origin_mismatch");
            Transform(c,preview.receiver,proxyPorts,candidate,nullptr);
            result.previewIdentity=Identity(preview.receiver,proxies);
            ImageOwnedBanks(c,preview.receiver,result.previewIdentity);
            Need(UntouchedModel(result.beforeIdentity,c.banks[changedAt],c.normalization)==
                 UntouchedModel(result.previewIdentity,c.banks[changedAt],c.normalization),"axone_receiver_edit_unrequested_physics_or_graph_change");
            const auto stability=AssessNativeIntegration(preview.receiver,c.maximumTerminalAmplitude);QJsonArray channels;
            for(const auto& channel:stability.channels){const bool finite=std::isfinite(channel.maximumConductance) && std::isfinite(channel.maximumStepGain);
                channels.append(QJsonObject{{"path",QString::fromStdString(channel.path)},{"finite",finite},
                    {"maximum_conductance",std::isfinite(channel.maximumConductance)?QJsonValue(channel.maximumConductance):QJsonValue(QJsonValue::Null)},
                    {"maximum_step_gain",std::isfinite(channel.maximumStepGain)?QJsonValue(channel.maximumStepGain):QJsonValue(QJsonValue::Null)}});}
            result.integrationAdmission={{"kind","axone_receiver_integration_admission"},{"valid",stability.valid},
                {"reason",QString::fromStdString(stability.reason)},{"channels",channels},{"maximum_terminal_amplitude",c.maximumTerminalAmplitude}};
            if(!stability.valid)throw std::invalid_argument("axone_receiver_edit_candidate_rejected: "+stability.reason);
        }
        c.checkLease();Need(ReadAxoneReceivingBanks(c)==previous && Identity(c.receiver,boundary)==result.beforeIdentity,"axone_receiver_edit_compare_and_swap_failed");
        receiverLife=c.receiver->ObserveLifecycle();networkLife=c.network->ObserveLifecycle();
        for(const auto port:actualPorts)sourceLives.push_back(port->GetOwner()->ObserveLifecycle());
        attempted=true;Transform(c,c.receiver,actualPorts,candidate,c.network.Get());
        result.afterIdentity=Identity(c.receiver,boundary);Need(result.afterIdentity==result.previewIdentity,"axone_receiver_edit_live_preview_mismatch");
        Need(ReadAxoneReceivingBanks(c)==candidate,"axone_receiver_edit_final_bank_readback");c.checkLease();
        result.status=AxoneReceiverEditStatus::Applied;result.modelMayHaveChanged=true;return result;
    }catch(...){result.reason=ExceptionReason(std::current_exception());
        if(!attempted)return result;
        result.status=AxoneReceiverEditStatus::Failed;result.modelMayHaveChanged=true;
        try{
            Need(receiverLife.IsAlive() && networkLife.IsAlive() && std::all_of(sourceLives.begin(),sourceLives.end(),[](const auto& life){return life.IsAlive();}),
                 "axone_receiver_edit_rollback_context_released");
            Transform(c,c.receiver,actualPorts,previous,c.network.Get());result.afterIdentity=Identity(c.receiver,boundary);
            Need(result.afterIdentity==result.beforeIdentity && ReadAxoneReceivingBanks(c)==previous,"axone_receiver_edit_rollback_identity_mismatch");
            result.rollbackVerified=true;result.modelMayHaveChanged=false;
        }catch(...){result.reason+="; rollback: "+ExceptionReason(std::current_exception());}
        return result;
    }
}
}
