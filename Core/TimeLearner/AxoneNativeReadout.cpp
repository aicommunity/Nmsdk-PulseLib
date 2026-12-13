#include "AxoneNativeReadout.h"
#include "ModelIdentity.h"
#include "NativeCalculationPolicy.h"
#include "../NPulseLTZoneCommon.h"
#include "../NPulseMembrane.h"
#include "../NPulseSynapseCommon.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
double Scalar(const MDMatrix<double>& value){
    Need(value.GetSize()==1 && std::isfinite(value(0,0)),"axone_readout_nonfinite_or_nonscalar");return value(0,0);
}
void Watch(UEPtr<UContainer> node,unsigned frequency,std::vector<UEPtr<UContainer>>& nodes){
    Need(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"axone_readout_clock_or_lifecycle");
    RequireNativeCalculationScheduleNode(*node);nodes.push_back(node);
    for(int i=0;i<node->GetNumComponents();++i)Watch(node->GetComponentByIndex(i),frequency,nodes);
}
QJsonObject SourceModel(UEPtr<NPulseGeneratorTransit> source){
    const auto identity=NmsdkTools::IdentifyModel(source);Need(identity["valid"].toBool(),"axone_readout_invalid_source_identity");
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();Need(nodes.size()==1,"axone_readout_source_has_children");
    auto node=nodes[0].toObject();auto parameters=node["parameters"].toObject();
    // Exactly the ordinary dataset's native one-shot controls are normalized.
    // Their live values are checked separately on every observed sample.
    parameters.remove("Frequency");parameters.remove("Delay");node["parameters"]=parameters;nodes[0]=node;model["nodes"]=nodes;return model;
}
}
struct AxoneNativeReadout::Impl {
    AxoneNativeProbeBindings physical;
    explicit Impl(const AxoneNativeProbeBindings& value):physical(value){}
    AxoneNativeReadoutRequest request;
    UEPtr<NPulseGeneratorTransit> source;
    UEPtr<NPulseLTZoneCommon> zone;
    std::vector<UEPtr<NAxoneCommon>> terminals;
    std::vector<UEPtr<NPulseMembrane>> somas;
    std::vector<UEPtr<UContainer>> watched;
    std::vector<UModuleLifecycleObservation> lifetimes;
    UModuleLifecycleObservation networkLife;
    NmsdkTools::ModelBoundarySources treePorts,receiverPorts;
    NmsdkTools::ModelRevisionObserver treeObserver,receiverObserver;
    NmsdkTools::OneShotPulseSourceGuard sourceGuard;
    QJsonObject identity,treeIdentity,receiverIdentity,stimulus,sourceModel;
    std::vector<NameT> order;
    std::vector<double> inputs,neuronOutputs;
    std::vector<std::vector<double>> outputs;
    std::vector<std::string> reasons;
    std::uint64_t operationSequence=0;
    unsigned frequency=0;
    double startTime=0.;
    bool running=false,rejected=false;
    void Pattern()const{
        const auto data=physical.dataset;
        Need(data->NumFeatures.GetData()==1 && data->NumSamples.GetData()==1 && data->Iteration.GetData()==0 &&
            data->MaxSpikesPerFeature.GetData()==int(request.sourceIsi.size()) && data->MatrixData.GetRows()==int(request.sourceIsi.size()) &&
            data->MatrixData.GetCols()==1 && data->Generators.size()==1 && data->Generators[0]==source.Get(),"axone_readout_pattern_shape_changed");
        for(std::size_t i=0;i<request.sourceIsi.size();++i)
            Need(data->MatrixData(int(i),0)==request.sourceIsi[i],"axone_readout_pattern_changed");
        Need(data->StateGeneration.GetData()==2 && !data->LoopSamples.GetData() && !data->AdvanceSampleAfterBurst.GetData() &&
            data->Delay.GetData()>double(request.endTick+2)/frequency,"axone_readout_one_packet_controls_changed");
        Need(source->Amplitude.GetData()==1. && source->FrequencyDeviation.GetData()==0. &&
            source->PulseLength.GetData()==stimulus["pulse_width_s"].toDouble() && source->Delay.GetData()==0. &&
            !source->UseTransitSignal.GetData() && !source->UsePatternOutput.GetData(),"axone_readout_generator_controls_changed");
        const double expected=!data->ResetDelay.GetData() && data->GetOneShotEndTime(0)>0.?1./source->PulseLength.GetData():0.;
        Need(source->Frequency.GetData()==expected && sourceGuard.Unchanged(source.Get()),"axone_readout_native_source_control_changed");
    }
    void Check(bool full=false){
        const auto network=physical.network;
        Need(networkLife.IsCurrent() && network->GetTimeStep()==frequency && network->GetEnvironment() &&
            network->GetEnvironment()->GetModel()==network,"axone_readout_network_lifecycle_changed");
        Need(!network->HasOperationFailureSince(operationSequence),"axone_readout_native_operation_failed");
        RequireNativeCalculationScheduleAncestors(*network);
        for(std::size_t i=0;i<watched.size();++i){
            Need(lifetimes[i].IsAlive() && (watched[i]==source || lifetimes[i].IsCurrent()),"axone_readout_physical_lifecycle_changed");
            Need(watched[i]->IsReady() && watched[i]->IsInit() && watched[i]->GetTimeStep()==frequency,"axone_readout_clock_or_readiness_changed");
            RequireNativeCalculationScheduleNode(*watched[i]);
        }
        std::vector<NameT> actual;network->GetComponentsList(actual);Need(actual==order,"axone_readout_root_order_changed");
        Need(physical.dataset->GetOwner()==network && physical.tree->GetOwner()==network && physical.receiver->GetOwner()==network &&
            physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==source,"axone_readout_binding_replaced");
        Need(treeObserver.Read(physical.tree,treePorts,full).toStdString()==request.expectedTreeSha256 &&
            receiverObserver.Read(physical.receiver,receiverPorts,full).toStdString()==request.expectedReceiverSha256,
            "axone_readout_frozen_physics_changed");
        Pattern();
        if(full)Need(SourceModel(source)==sourceModel,"axone_readout_native_source_control_changed");
    }
};
AxoneNativeReadout::AxoneNativeReadout()=default;
AxoneNativeReadout::~AxoneNativeReadout()=default;
bool AxoneNativeReadout::Running()const{return implementation && implementation->running;}
void AxoneNativeReadout::Begin(const AxoneNativeProbeBindings& physical,AxoneNativeReadoutRequest request){
    Need(!Running(),"axone_readout_already_running");const auto key=std::make_pair(request.runId,request.trialId);
    Need(!request.runId.empty() && !request.trialId.empty() && !seenTrials.count(key),"axone_readout_invalid_or_reused_trial");
    Need(!request.sourceIsi.empty() && request.sourceIsi.size()<=4096 && request.endTick>0 &&
        request.maximumSamples>1 && request.maximumSamples<=AxoneNativeReadoutRequest::HardMaximumSamples &&
        request.endTick<request.maximumSamples &&
        std::isfinite(request.outputEventThreshold) && request.outputEventThreshold>0.,"axone_readout_invalid_request");
    double duration=0.;for(double gap:request.sourceIsi){duration+=gap;Need(std::isfinite(gap) && gap>=0. && std::isfinite(duration),"axone_readout_invalid_isi");}
    Need(physical.network && physical.dataset && physical.tree && physical.receiver && physical.paths.size()>=2 && physical.paths.size()<=16,
        "axone_readout_missing_bindings");
    auto next=std::make_unique<Impl>(physical);auto& s=*next;s.request=std::move(request);
    const auto network=physical.network;s.frequency=network->GetTimeStep();
    Need(s.frequency>0 && 1000000u%s.frequency==0 && network->GetEnvironment() && network->GetEnvironment()->GetModel()==network &&
        physical.dataset->GetOwner()==network && physical.tree->GetOwner()==network && physical.receiver->GetOwner()==network,
        "axone_readout_top_level_uniform_network_required");
    network->GetComponentsList(s.order);
    Need(network->GetNumComponents()==3,"axone_readout_requires_three_passive_roots");
    for(int i=0;i<network->GetNumComponents();++i){auto child=network->GetComponentByIndex(i);
        Need(child==physical.dataset || child==physical.tree || child==physical.receiver,"axone_readout_undeclared_network_root");}
    const auto position=[&](UContainer* node){const auto at=std::find(s.order.begin(),s.order.end(),node->GetName());
        Need(at!=s.order.end(),"axone_readout_missing_scheduler_member");return at-s.order.begin();};
    Need(position(physical.dataset)<position(physical.tree) && position(physical.tree)<position(physical.receiver),"axone_readout_scheduler_order");
    s.source=physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(s.source),"axone_readout_missing_generator");
    Need(std::isfinite(s.source->PulseLength.GetData()) && s.source->PulseLength.GetData()>=1./s.frequency,"axone_readout_pulse_width");
    const auto sourceLinks=physical.tree->Input.GetDataSources();Need(sourceLinks.size()==1 && sourceLinks[0]==&s.source->Output &&
        !physical.tree->Input.UsesExternalDataSource(),"axone_readout_tree_source_binding");
    s.treePorts={{&s.source->Output,"source"}};std::set<std::string> ids,ports,banks,somas;
    for(const auto& path:physical.paths){
        Need(!path.id.empty() && ids.insert(path.id).second && ports.insert(path.port).second && banks.insert(path.membranePath).second &&
            somas.insert(path.somaPath).second,"axone_readout_duplicate_path");
        auto terminal=physical.tree->GetPortComponent(path.port);auto membrane=physical.receiver->GetComponentL<NPulseMembrane>(path.membranePath,true);
        auto soma=physical.receiver->GetComponentL<NPulseMembrane>(path.somaPath,true);Need(terminal && membrane && soma,"axone_readout_missing_path");
        const int count=membrane->NumExcitatorySynapses.GetData();Need(count>0 && count<=4096,"axone_readout_bank_size");
        for(int i=1;i<=count;++i){auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(i),true);
            Need(bool(synapse),"axone_readout_missing_synapse");const auto links=synapse->Input.GetDataSources();
            Need(links.size()==1 && links[0]==&terminal->Output && !synapse->Input.UsesExternalDataSource(),"axone_readout_wrong_bank_source");}
        s.terminals.push_back(terminal);s.somas.push_back(soma);s.receiverPorts[&terminal->Output]=QString::fromStdString(path.id);
    }
    Need(physical.receiver->NumSomaMembraneParts.GetData()==int(physical.paths.size()) && s.receiverPorts.size()==physical.paths.size(),
        "axone_readout_receiver_path_count");
    s.zone=physical.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);Need(bool(s.zone),"axone_readout_missing_receiver_lt");
    s.treeIdentity=NmsdkTools::IdentifyModel(physical.tree.Get(),s.treePorts);s.receiverIdentity=NmsdkTools::IdentifyModel(physical.receiver.Get(),s.receiverPorts);
    Need(s.treeIdentity["valid"].toBool() && s.receiverIdentity["valid"].toBool() &&
        s.treeIdentity["sha256"].toString().toStdString()==s.request.expectedTreeSha256 &&
        s.receiverIdentity["sha256"].toString().toStdString()==s.request.expectedReceiverSha256,"axone_readout_frozen_model_mismatch");
    s.identity=InspectAxoneNativeModel(physical);s.sourceModel=SourceModel(s.source);s.sourceGuard.Capture(s.source.Get());QJsonArray isi;
    for(double gap:s.request.sourceIsi)isi.append(gap);
    s.stimulus={{"source_isi_s",isi},{"source_event_count",int(isi.size())},{"path_count",int(physical.paths.size())},
        {"pulse_width_s",s.source->PulseLength.GetData()},{"amplitude",1.},{"frequency_hz",int(s.frequency)},
        {"output_event_threshold",s.request.outputEventThreshold},{"end_tick",int(s.request.endTick)},
        {"maximum_samples",int(s.request.maximumSamples)}};
    s.networkLife=network->ObserveLifecycle();s.operationSequence=network->OperationFailureSequence();
    for(auto root:{UEPtr<UContainer>(physical.dataset.Get()),UEPtr<UContainer>(physical.tree.Get()),UEPtr<UContainer>(physical.receiver.Get())})Watch(root,s.frequency,s.watched);
    for(const auto& node:s.watched)s.lifetimes.push_back(node->ObserveLifecycle());s.Check(true);
    Need(physical.dataset->ResetDelay.GetData() && s.source->Frequency.GetData()==0.,"axone_readout_fresh_reset_required");
    s.startTime=network->GetEnvironment()->GetTime().GetDoubleTime();Need(std::isfinite(s.startTime),"axone_readout_invalid_start_time");
    s.stimulus.insert("run_id",QString::fromStdString(s.request.runId));s.stimulus.insert("trial_id",QString::fromStdString(s.request.trialId));
    s.stimulus.insert("begin_s",s.startTime);s.stimulus.insert("end_s",s.startTime+double(s.request.endTick)/s.frequency);
    s.outputs.resize(s.terminals.size());s.running=true;seenTrials.insert(key);implementation=std::move(next);
}
bool AxoneNativeReadout::Observe(){
    Need(Running(),"axone_readout_not_running");auto& s=*implementation;if(s.rejected)return false;
    try{
        s.Check();AxoneNativeSample sample;sample.tick=unsigned(s.inputs.size());Need(sample.tick<=s.request.endTick,"axone_readout_window_exceeded");
        sample.time=s.physical.network->GetEnvironment()->GetTime().GetDoubleTime();
        Need(std::abs(sample.time-s.startTime-double(sample.tick)/s.frequency)<=1e-12,"axone_readout_missing_duplicate_or_nonuniform_tick");
        sample.source=Scalar(s.source->Output.GetData());Need(sample.source==0. || sample.source==1.,"axone_readout_nonbinary_source");
        for(std::size_t i=0;i<s.terminals.size();++i){sample.terminals.push_back(Scalar(s.terminals[i]->Output.GetData()));
            sample.somas.push_back(Scalar(s.somas[i]->SumPotential.GetData()));s.outputs[i].push_back(sample.terminals.back());}
        sample.decisionPotential=s.zone->GetNeuralPotential();Need(std::isfinite(sample.decisionPotential),"axone_readout_nonfinite_lt_input");
        sample.neuronOutput=Scalar(s.physical.receiver->Output.GetData());s.inputs.push_back(sample.source);s.neuronOutputs.push_back(sample.neuronOutput);
        if(s.request.onSample)s.request.onSample(sample);return true;
    }catch(const std::exception& error){s.reasons.push_back(error.what());s.rejected=true;return false;}
}
AxoneNativeReadoutResult AxoneNativeReadout::Finish(const std::string& reason){
    Need(Running() && !reason.empty(),"axone_readout_invalid_finish");auto& s=*implementation;AxoneNativeReadoutResult result;
    try{
        s.Check(true);
        result.treeModelIdentityAfter=NmsdkTools::IdentifyModel(s.physical.tree.Get(),s.treePorts);
        result.receiverModelIdentityAfter=NmsdkTools::IdentifyModel(s.physical.receiver.Get(),s.receiverPorts);
        Need(result.treeModelIdentityAfter==s.treeIdentity && result.receiverModelIdentityAfter==s.receiverIdentity,
            "axone_readout_final_snapshot_changed");
        Need(!s.rejected && reason=="window_closed" && s.inputs.size()==std::size_t(s.request.endTick)+1,"axone_readout_incomplete_capture");
        result.sourceEvents=ExtractAxonePulseEvents(s.inputs,.5);Need(result.sourceEvents.size()==s.request.sourceIsi.size(),"axone_readout_source_count");
        for(const auto& event:result.sourceEvents)Need(event.onsetTick>0 && !event.rightCensored && event.peak==1. &&
            std::abs(double(event.endTick-event.onsetTick)/s.frequency-s.source->PulseLength.GetData())<=2./s.frequency,"axone_readout_source_coverage");
        result.captureComplete=true;
    }catch(const std::exception& error){s.reasons.push_back(error.what());s.rejected=true;}
    for(const auto& values:s.outputs)result.terminalEvents.push_back(ExtractAxonePulseEvents(values,s.request.outputEventThreshold));
    result.neuronEvents=ExtractAxonePulseEvents(s.neuronOutputs,s.request.outputEventThreshold);
    result.samples=unsigned(s.inputs.size());result.identity=s.identity;result.stimulus=s.stimulus;
    result.treeModelIdentity=s.treeIdentity;result.receiverModelIdentity=s.receiverIdentity;result.reasons=s.reasons;s.running=false;return result;
}
}
