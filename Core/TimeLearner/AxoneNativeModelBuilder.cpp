#include "AxoneNativeModelBuilder.h"
#include "../NAxoneSegment.h"
#include "../NPulseChannel.h"
#include "../NPulseSynapseCommon.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
bool Positive(double value){return std::isfinite(value) && value>0.;}
template<class T> UEPtr<T> Attach(UNet& owner,const char* image,const char* name,unsigned frequency){
    auto object=dynamic_pointer_cast<UContainer>(owner.GetStorage()->TakeObject(image));
    auto typed=dynamic_pointer_cast<T>(object);
    if(!typed){if(object)owner.GetStorage()->ReturnObject(object);throw std::invalid_argument("axone_builder_image_type");}
    typed->Name=name;typed->SetEnvironment(owner.GetEnvironment());typed->UnInit();typed->SetGlobalTimeStep(frequency);
    if(owner.AddComponent(object)==ForbiddenId){owner.GetStorage()->ReturnObject(object);throw std::invalid_argument("axone_builder_attach");}
    return typed;
}
void Built(UEPtr<UContainer> component){
    const auto marker=component->OperationFailureSequence();component->Build();
    Need(component->IsReady() && !component->HasOperationFailureSince(marker),"axone_builder_native_build");
}
void ReadyTree(UEPtr<UContainer> component,unsigned frequency){
    Need(component && component->IsReady() && component->IsInit() && component->GetTimeStep()==frequency,"axone_builder_effective_clock_lifecycle");
    for(int i=0;i<component->GetNumComponents();++i)ReadyTree(component->GetComponentByIndex(i),frequency);
}
void Capacity(UEPtr<UContainer> section,int count,double capacity,bool write){
    for(int i=1;i<=count;++i){
        auto soma=section->GetComponentL<NPulseMembrane>("Segment"+std::to_string(i)+".Soma",true);
        Need(bool(soma),"axone_builder_node_membrane");
        auto exc=dynamic_cast<NPulseChannel*>(soma->GetPosChannel(0));
        auto inh=dynamic_cast<NPulseChannel*>(soma->GetNegChannel(0));
        Need(exc && inh,"axone_builder_node_channels");
        if(write){exc->Capacity=capacity;inh->Capacity=capacity;}
        Need(exc->Capacity.GetData()==capacity && inh->Capacity.GetData()==capacity,"axone_builder_capacity_readback");
    }
}
std::string Leaf(std::size_t i){return "Leaf"+std::to_string(i+1);}
std::string Port(std::size_t i){return "p"+std::to_string(i+1);}
}
void CheckAxoneSectionRecovery(NAxoneCommon& section,int nodes,double tau){
    Need(nodes>0 && std::isfinite(tau) && tau>=0.,"axone_builder_recovery_configuration");
    for(int i=1;i<=nodes;++i){
        auto segment=section.GetComponentL<NAxoneSegment>("Segment"+std::to_string(i),true);
        Need(segment && segment->Inertial,"axone_builder_missing_inertial");
        auto link=dynamic_pointer_cast<NAxoneRecoveryLink>(segment->Inertial);
        if(tau==0.)Need(!link && segment->Inertial->GetCompClassName()=="NAperiodicLink","axone_builder_stock_link_changed");
        else Need(link && link->RecoveryTau.GetData()==tau && tau<=link->Tau.GetData() &&
                  tau*segment->GetTimeStep()>=1.,"axone_builder_recovery_readback");
    }
}
void ConfigureAxoneSectionRecovery(NAxoneCommon& section,int nodes,double tau){
    Need(nodes>0 && std::isfinite(tau) && tau>=0.,"axone_builder_recovery_configuration");
    if(tau>0.)for(int i=1;i<=nodes;++i){
        auto segment=section.GetComponentL<NAxoneSegment>("Segment"+std::to_string(i),true);
        Need(bool(segment),"axone_builder_missing_segment");
        segment->UnInit();
        Need(segment->ConfigureLocalRecovery(tau),"axone_builder_recovery_install");
        Built(segment);
    }
    CheckAxoneSectionRecovery(section,nodes,tau);
}
AxoneNativeModelBuildResult ConstructAxoneLearnerModel(RDK::UNet& owner,const AxoneNativeModelSpec& s){
    AxoneNativeModelBuildResult result;
    try{
        ValidateNativeModelSpec(s.receiver);const auto count=s.receiver.inputs.size();const auto frequency=s.receiver.frequencyHz;
        Need(owner.GetEnvironment() && owner.GetStorage() && owner.GetEnvironment()->GetModel()==UEPtr<UNet>(&owner),"axone_builder_top_level_context");
        Need(owner.GetNumComponents()==0 && !owner.IsInit() && owner.GetTimeStep()==frequency,"axone_builder_requires_empty_cold_network");
        Need(!s.receiver.branch && s.receiver.neuronStructureMode==2 && count>=2 && count<=16 &&
            s.receiver.editPolicy.inhibition.empty() && !s.receiver.allowMutedInputBaseline,"axone_builder_short_independent_receiver_required");
        Need(s.receiver.allocatedCableLengths.size()==count,"axone_builder_explicit_short_allocation_required");
        for(std::size_t i=0;i<count;++i)Need(s.receiver.inputs[i].attachment==1 && s.receiver.allocatedCableLengths[i]==1,"axone_builder_cable_must_remain_short");
        Need(!s.nodeLtZoneClass.empty() && owner.GetStorage()->CheckClass(s.nodeLtZoneClass),"axone_builder_missing_node_lt_image");
        Need(Positive(s.nodeChannelCapacity) && s.stemNodes>=1 && s.stemNodes<=128 && s.privateNodes>=2 && s.privateNodes<=128,"axone_builder_node_profile");
        Need(std::isfinite(s.localRecoveryTau) && (s.localRecoveryTau==0. || s.localRecoveryTau*frequency>=1.),
             "axone_builder_recovery_time_step");
        Need(Positive(s.internodeDelay) && Positive(s.maximumInternodeDelay) && s.internodeDelay<=s.maximumInternodeDelay &&
            Positive(s.sourceAmplitude) && Positive(s.sourcePulseWidth) && Positive(s.sourceRepeatDelay) &&
            s.maximumPresentations>=2*count && s.maximumPresentations<=2048,"axone_builder_controls");
        double packetEnd=0.;for(double isi:s.receiver.initialIsi)packetEnd+=isi;
        Need(s.sourceRepeatDelay>packetEnd+s.sourcePulseWidth,"axone_builder_repeat_overlaps_packet");
        const auto receiverBuild=ConstructNativeLearnerModel(owner,s.receiver);
        result.modelMayHaveChanged=receiverBuild.modelMayHaveChanged;
        Need(receiverBuild.status==NativeModelBuildStatus::Constructed,receiverBuild.reason.c_str());
        auto& b=result.bindings;b.network=UEPtr<UNet>(&owner);
        b.dataset=owner.GetComponentL<NDatasetMatrix>("DatasetMatrix",true);b.receiver=owner.GetComponentL<NPulseNeuron>("Neuron",true);
        Need(b.dataset && b.receiver,"axone_builder_receiver_children");
        auto source=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(source),"axone_builder_source");
        b.dataset->StateGeneration=2;b.dataset->Delay=s.sourceRepeatDelay;b.dataset->LoopSamples=false;b.dataset->AdvanceSampleAfterBurst=false;
        source->Amplitude=s.sourceAmplitude;source->PulseLength=s.sourcePulseWidth;source->FrequencyDeviation=0.;
        source->UseTransitSignal=false;source->UsePatternOutput=false;
        b.tree=Attach<NAxoneTreeChain>(owner,"NAxoneTreeChain","Axon",frequency);
        QJsonArray sections{QJsonObject{{"id","Stem"},{"parent",""},{"attach_segment",0},{"carrier","NAxoneChain"},{"segments",s.stemNodes}}};
        QJsonObject ports;QJsonArray pathBindings;
        for(std::size_t i=0;i<count;++i){
            sections.append(QJsonObject{{"id",QString::fromStdString(Leaf(i))},{"parent","Stem"},{"attach_segment",s.stemNodes},
                {"carrier","NAxoneChainAndDelay"},{"segments",s.privateNodes},{"internode_delay_s",s.internodeDelay}});
            ports[QString::fromStdString(Port(i))]=QString::fromStdString(Leaf(i));
            const auto membrane="Dendrite"+std::to_string(i+1)+"_1";
            pathBindings.append(QJsonObject{{"port",QString::fromStdString(Port(i))},{"membrane",QString::fromStdString(membrane)},{"internode",1}});
            b.paths.push_back({"axon_"+Port(i),Port(i),membrane,"Soma"+std::to_string(i+1)});
        }
        b.tree->Topology=QJsonDocument(QJsonObject{{"schema_version",1},{"sections",sections},{"ports",ports},
            {"output_port",QString::fromStdString(Port(count-1))}}).toJson(QJsonDocument::Compact).toStdString();
        Built(b.tree);auto stem=b.tree->GetComponentL<NAxoneChain>("Stem",true);Need(bool(stem),"axone_builder_stem");
        stem->LTZoneClassName=s.nodeLtZoneClass;Built(stem);
        ConfigureAxoneSectionRecovery(*stem,s.stemNodes,s.localRecoveryTau);
        Capacity(stem,s.stemNodes,s.nodeChannelCapacity,true);
        for(std::size_t i=0;i<count;++i){
            auto leaf=dynamic_pointer_cast<NAxoneChainAndDelay>(b.tree->GetPortComponent(Port(i)));Need(bool(leaf),"axone_builder_leaf");
            leaf->LTZoneClassName=s.nodeLtZoneClass;Built(leaf);
            ConfigureAxoneSectionRecovery(*leaf,s.privateNodes,s.localRecoveryTau);
            Capacity(leaf,s.privateNodes,s.nodeChannelCapacity,true);
        }
        Need(owner.CreateLink("DatasetMatrix.Generator1","Output","Axon","Input"),"axone_builder_stem_source_link");
        for(std::size_t i=0;i<count;++i){
            const auto path=b.tree->ResolvePortPath(Port(i));const auto dot=path.rfind('.');Need(dot!=std::string::npos,"axone_builder_terminal_path");
            for(int k=1;k<=s.receiver.inputs[i].synapses;++k){
                const auto destination="Neuron."+b.paths[i].membranePath+".ExcSynapse"+std::to_string(k);
                owner.BreakLink("DatasetMatrix.Generator1","Output",destination,"Input");
                auto synapse=owner.GetComponentL<NPulseSynapseCommon>(destination,true);Need(bool(synapse),"axone_builder_bank_member");synapse->Input.DetachFrom();
                Need(owner.CreateLink("Axon."+path.substr(0,dot),path.substr(dot+1),destination,"Input"),"axone_builder_terminal_bank_link");
            }
        }
        result.trainer=Attach<NNeuronAxoneTimeLearner>(owner,"NNeuronAxoneTimeLearner","Trainer",frequency);
        result.trainer->ControllerVersion=2;result.trainer->MaximumPresentations=int(s.maximumPresentations);
        result.trainer->MaximumInternodeDelay=s.maximumInternodeDelay;
        result.trainer->PathBindings=QJsonDocument(QJsonObject{{"schema_version",1},{"paths",pathBindings}}).toJson(QJsonDocument::Compact).toStdString();
        Need(owner.SetComponentPosition("DatasetMatrix",0) && owner.SetComponentPosition("Axon",1) &&
            owner.SetComponentPosition("Neuron",2) && owner.SetComponentPosition("Trainer",3),"axone_builder_root_order");
        const auto marker=owner.OperationFailureSequence();owner.Init();owner.Reset();
        Need(!owner.HasOperationFailureSince(marker),"axone_builder_initialization_failed");ReadyTree(UEPtr<UContainer>(&owner),frequency);
        Capacity(stem,s.stemNodes,s.nodeChannelCapacity,false);
        CheckAxoneSectionRecovery(*stem,s.stemNodes,s.localRecoveryTau);
        for(std::size_t i=0;i<count;++i){
            auto section=b.tree->GetPortComponent(Port(i));
            Capacity(section,s.privateNodes,s.nodeChannelCapacity,false);
            CheckAxoneSectionRecovery(*section,s.privateNodes,s.localRecoveryTau);
        }
        Need(source==b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true) &&
            source->Amplitude.GetData()==s.sourceAmplitude && source->PulseLength.GetData()==s.sourcePulseWidth &&
            source->FrequencyDeviation.GetData()==0. && !source->UseTransitSignal.GetData() && !source->UsePatternOutput.GetData() &&
            b.dataset->StateGeneration.GetData()==2 && b.dataset->Delay.GetData()==s.sourceRepeatDelay &&
            !b.dataset->LoopSamples.GetData() && !b.dataset->AdvanceSampleAfterBurst.GetData(),"axone_builder_effective_source_changed");
        result.identity=InspectAxoneNativeModel(b);
        result.status=NativeModelBuildStatus::Constructed;
    }catch(const std::exception& e){result.reason=e.what();result.status=result.modelMayHaveChanged?NativeModelBuildStatus::Failed:NativeModelBuildStatus::Rejected;}
    return result;
}
}
