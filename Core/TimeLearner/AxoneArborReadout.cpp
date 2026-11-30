#include "AxoneArborReadout.h"
#include "NativeCalculationPolicy.h"
#include "../NPulseLTZoneCommon.h"
#include "../NPulseMembrane.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
double Scalar(const MDMatrix<double>& value){
    Need(value.GetSize()==1 && std::isfinite(value(0,0)),"arbor_readout_nonfinite_or_nonscalar");return value(0,0);
}
void Watch(UEPtr<UContainer> node,unsigned frequency,std::vector<UEPtr<UContainer>>& nodes){
    Need(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"arbor_readout_clock_or_lifecycle");
    RequireNativeCalculationScheduleNode(*node);nodes.push_back(node);
    for(int i=0;i<node->GetNumComponents();++i)Watch(node->GetComponentByIndex(i),frequency,nodes);
}
QJsonObject SourceModel(UEPtr<NPulseGeneratorTransit> source){
    const auto identity=NmsdkTools::IdentifyModel(source);Need(identity["valid"].toBool(),"arbor_readout_source_identity");
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();Need(nodes.size()==1,"arbor_readout_source_has_children");
    auto node=nodes[0].toObject();auto parameters=node["parameters"].toObject();parameters.remove("Frequency");parameters.remove("Delay");
    node["parameters"]=parameters;nodes[0]=node;model["nodes"]=nodes;return model;
}
struct Events {
    std::vector<AxonePulseEvent> values;
    bool high=false;
    void Add(unsigned tick,double value,double threshold,unsigned& count,unsigned maximum){
        if(value>threshold){
            if(!high){Need(count<maximum,"arbor_readout_event_budget_exceeded");values.push_back({tick,tick+1,value,false});++count;}
            else values.back().peak=std::max(values.back().peak,value);
            high=true;
        }else if(high){values.back().endTick=tick;high=false;}
    }
    void Close(unsigned samples){if(high){values.back().endTick=samples;values.back().rightCensored=true;}}
};
}
struct AxoneArborReadout::Impl {
    struct Receiver {
        AxoneArborReceiverBinding binding;
        UEPtr<NPulseLTZoneCommon> zone;
        std::vector<UEPtr<NAxoneCommon>> terminals;
        std::vector<bool> treeOutputEndpoints;
        std::vector<UEPtr<NPulseMembrane>> somas;
        NmsdkTools::ModelBoundarySources ports;
        NmsdkTools::ModelRevisionObserver observer;
        QJsonObject before,after;
        std::vector<Events> terminalEvents;
        Events outputEvents;
    };
    AxoneArborBindings physical;
    AxoneArborReadoutRequest request;
    UEPtr<NPulseGeneratorTransit> source;
    std::vector<std::unique_ptr<Receiver>> receivers;
    std::vector<UEPtr<UContainer>> watched;
    std::vector<UModuleLifecycleObservation> lifetimes;
    UModuleLifecycleObservation networkLife;
    NmsdkTools::ModelBoundarySources treePorts;
    NmsdkTools::ModelRevisionObserver treeObserver;
    NmsdkTools::OneShotPulseSourceGuard sourceGuard;
    QJsonObject description,treeBefore,treeAfter,sourceBefore,stimulus;
    std::vector<NameT> order;
    Events sourceEvents;
    std::vector<std::string> reasons;
    std::uint64_t operationSequence=0;
    unsigned frequency=0,samples=0,eventCount=0;
    double startTime=0.;
    bool running=false,rejected=false;
    void Pattern() const{
        const auto data=physical.dataset;
        Need(data->NumFeatures.GetData()==1 && data->NumSamples.GetData()==1 && data->Iteration.GetData()==0 &&
            data->MaxSpikesPerFeature.GetData()==int(request.sourceIsi.size()) && data->MatrixData.GetRows()==int(request.sourceIsi.size()) &&
            data->MatrixData.GetCols()==1 && data->Generators.size()==1 && data->Generators[0]==source.Get(),"arbor_readout_pattern_shape_changed");
        for(std::size_t i=0;i<request.sourceIsi.size();++i)Need(data->MatrixData(int(i),0)==request.sourceIsi[i],"arbor_readout_pattern_changed");
        Need(data->StateGeneration.GetData()==2 && !data->LoopSamples.GetData() && !data->AdvanceSampleAfterBurst.GetData() &&
            data->Delay.GetData()>double(request.endTick+2)/frequency,"arbor_readout_one_packet_controls_changed");
        Need(source->Amplitude.GetData()==1. && source->FrequencyDeviation.GetData()==0. && source->Delay.GetData()==0. &&
            source->PulseLength.GetData()==stimulus["pulse_width_s"].toDouble() && !source->UseTransitSignal.GetData() && !source->UsePatternOutput.GetData(),
            "arbor_readout_generator_controls_changed");
        const auto expected=!data->ResetDelay.GetData() && data->GetOneShotEndTime(0)>0.?1./source->PulseLength.GetData():0.;
        Need(source->Frequency.GetData()==expected && sourceGuard.Unchanged(source.Get()),"arbor_readout_native_source_changed");
    }
    void Check(bool full=false){
        const auto network=physical.network;
        Need(networkLife.IsCurrent() && network->GetEnvironment() && network->GetEnvironment()->GetModel()==network && network->GetTimeStep()==frequency,
            "arbor_readout_network_lifecycle_changed");
        Need(!network->HasOperationFailureSince(operationSequence),"arbor_readout_native_operation_failed");RequireNativeCalculationScheduleAncestors(*network);
        for(std::size_t i=0;i<watched.size();++i){
            Need(lifetimes[i].IsAlive() && (watched[i]==source || lifetimes[i].IsCurrent()),"arbor_readout_physical_lifecycle_changed");
            Need(watched[i]->IsReady() && watched[i]->IsInit() && watched[i]->GetTimeStep()==frequency,"arbor_readout_clock_or_readiness_changed");
            RequireNativeCalculationScheduleNode(*watched[i]);
        }
        std::vector<NameT> actual;network->GetComponentsList(actual);Need(actual==order,"arbor_readout_membership_or_order_changed");
        Need(physical.dataset->GetOwner()==network && physical.tree->GetOwner()==network &&
            physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==source,"arbor_readout_binding_replaced");
        Need(treeObserver.Read(physical.tree,treePorts,full).toStdString()==request.expectedTreeSha256,"arbor_readout_tree_changed");
        for(std::size_t i=0;i<receivers.size();++i){auto& item=*receivers[i];
            Need(item.binding.receiver->GetOwner()==network && item.observer.Read(item.binding.receiver,item.ports,full).toStdString()==request.expectedReceiverSha256[i],
                "arbor_readout_receiver_changed");}
        Pattern();if(full)Need(SourceModel(source)==sourceBefore,"arbor_readout_source_identity_changed");
    }
};

AxoneArborReadout::AxoneArborReadout()=default;
AxoneArborReadout::~AxoneArborReadout()=default;
bool AxoneArborReadout::Running() const{return implementation && implementation->running;}
void AxoneArborReadout::Begin(const AxoneArborBindings& bindings,AxoneArborReadoutRequest request){
    Need(!Running() && !request.runId.empty() && !request.trialId.empty() && !seenTrials.count({request.runId,request.trialId}),"arbor_readout_invalid_or_reused_identity");
    Need(request.endTick>0 && request.maximumSamples>1 && request.maximumSamples<=1000001 && request.endTick<request.maximumSamples &&
        request.maximumRecordedEvents>0 && request.maximumRecordedEvents<=1000000 && request.maximumScalarSamples>0 && request.maximumScalarSamples<=128000000 &&
        std::isfinite(request.outputEventThreshold) && request.outputEventThreshold>0.,"arbor_readout_invalid_limits");
    Need(!request.sourceIsi.empty() && request.sourceIsi.size()<=4096 && request.expectedSourceTicks.size()==request.sourceIsi.size() &&
        request.expectedReceiverSha256.size()==bindings.receivers.size(),"arbor_readout_request_dimensions");
    double duration=0.;unsigned previous=0;
    for(std::size_t i=0;i<request.sourceIsi.size();++i){duration+=request.sourceIsi[i];
        Need(std::isfinite(request.sourceIsi[i]) && request.sourceIsi[i]>=0. && std::isfinite(duration) &&
            request.expectedSourceTicks[i]>previous && request.expectedSourceTicks[i]<request.endTick,"arbor_readout_invalid_isi_or_expected_tick");previous=request.expectedSourceTicks[i];}
    auto next=std::make_unique<Impl>();auto& s=*next;s.physical=bindings;s.request=std::move(request);
    s.description=NmsdkTools::InspectAxoneArborBindings(bindings);s.frequency=bindings.network->GetTimeStep();
    std::uint64_t scalarSignals=1;for(const auto& item:bindings.receivers)scalarSignals+=2*item.paths.size()+2;
    Need(std::uint64_t(s.request.endTick+1)<=s.request.maximumScalarSamples/scalarSignals,"arbor_readout_scalar_budget_exceeded");
    s.source=bindings.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(s.source),"arbor_readout_source_missing");
    s.treePorts={{&s.source->Output,"source"}};s.treeBefore=NmsdkTools::IdentifyModel(bindings.tree.Get(),s.treePorts);
    Need(s.treeBefore["valid"].toBool() && s.treeBefore["sha256"].toString().toStdString()==s.request.expectedTreeSha256,"arbor_readout_initial_tree_mismatch");
    const auto declared=s.description["receivers"].toArray();
    for(std::size_t index=0;index<bindings.receivers.size();++index){
        auto item=std::make_unique<Impl::Receiver>();item->binding=bindings.receivers[index];
        item->zone=item->binding.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);Need(bool(item->zone),"arbor_readout_receiver_zone_missing");
        const auto endpoints=declared[int(index)].toObject()["paths"].toArray();
        for(std::size_t pathIndex=0;pathIndex<item->binding.paths.size();++pathIndex){const auto& path=item->binding.paths[pathIndex];
            auto terminal=bindings.tree->GetPortComponent(path.port);auto soma=item->binding.receiver->GetComponentL<NPulseMembrane>(path.somaPath,true);
            Need(terminal && soma,"arbor_readout_terminal_or_soma_missing");item->terminals.push_back(terminal);item->somas.push_back(soma);
            const auto endpoint=endpoints[int(pathIndex)].toObject()["source_endpoint"].toString();
            item->treeOutputEndpoints.push_back(endpoint=="tree_output");
            const UIProperty* property=endpoint=="tree_output"?static_cast<const UIProperty*>(&bindings.tree->Output):static_cast<const UIProperty*>(&terminal->Output);
            item->ports[property]=QString::fromStdString(path.id);
        }
        item->before=NmsdkTools::IdentifyModel(item->binding.receiver.Get(),item->ports);
        Need(item->before["valid"].toBool() && item->before["sha256"].toString().toStdString()==s.request.expectedReceiverSha256[index],"arbor_readout_initial_receiver_mismatch");
        item->terminalEvents.resize(item->terminals.size());s.receivers.push_back(std::move(item));
    }
    s.sourceBefore=SourceModel(s.source);s.sourceGuard.Capture(s.source.Get());
    s.stimulus={{"pulse_width_s",s.source->PulseLength.GetData()},{"amplitude",1.},{"frequency_hz",int(s.frequency)},
        {"end_tick",int(s.request.endTick)},{"maximum_samples",int(s.request.maximumSamples)},
        {"maximum_recorded_events",int(s.request.maximumRecordedEvents)},{"maximum_scalar_samples",double(s.request.maximumScalarSamples)},
        {"output_event_threshold",s.request.outputEventThreshold},{"signals_per_sample",double(scalarSignals)}};
    QJsonArray isi,ticks;for(const auto gap:s.request.sourceIsi)isi.append(gap);for(const auto tick:s.request.expectedSourceTicks)ticks.append(int(tick));
    s.stimulus.insert("source_isi_s",isi);s.stimulus.insert("expected_source_ticks",ticks);
    s.startTime=bindings.network->GetEnvironment()->GetTime().GetDoubleTime();Need(std::isfinite(s.startTime),"arbor_readout_invalid_start");
    s.stimulus.insert("begin_s",s.startTime);s.stimulus.insert("end_s",s.startTime+double(s.request.endTick)/s.frequency);
    s.stimulus.insert("run_id",QString::fromStdString(s.request.runId));s.stimulus.insert("trial_id",QString::fromStdString(s.request.trialId));
    bindings.network->GetComponentsList(s.order);s.networkLife=bindings.network->ObserveLifecycle();s.operationSequence=bindings.network->OperationFailureSequence();
    Watch(bindings.network.Get(),s.frequency,s.watched);for(const auto& node:s.watched)s.lifetimes.push_back(node->ObserveLifecycle());
    s.Check(true);s.running=true;seenTrials.insert({s.request.runId,s.request.trialId});implementation=std::move(next);
}
bool AxoneArborReadout::Observe(){
    Need(Running(),"arbor_readout_not_running");auto& s=*implementation;if(s.rejected)return false;
    try{
        s.Check();AxoneArborSample sample;sample.tick=s.samples;Need(sample.tick<=s.request.endTick,"arbor_readout_window_exceeded");
        sample.time=s.physical.network->GetEnvironment()->GetTime().GetDoubleTime();
        Need(std::abs(sample.time-s.startTime-double(sample.tick)/s.frequency)<=1e-12,"arbor_readout_missing_duplicate_or_nonuniform_tick");
        sample.source=Scalar(s.source->Output.GetData());Need(sample.source==0. || sample.source==1.,"arbor_readout_nonbinary_source");
        for(const auto& item:s.receivers){AxoneArborReceiverSample value;value.id=item->binding.id;
            for(std::size_t p=0;p<item->terminals.size();++p)
                value.terminals.push_back(Scalar(item->treeOutputEndpoints[p]?s.physical.tree->Output.GetData():item->terminals[p]->Output.GetData()));
            for(const auto& soma:item->somas)value.somas.push_back(Scalar(soma->SumPotential.GetData()));
            value.decisionPotential=item->zone->GetNeuralPotential();Need(std::isfinite(value.decisionPotential),"arbor_readout_nonfinite_decision");
            value.neuronOutput=Scalar(item->binding.receiver->Output.GetData());sample.receivers.push_back(std::move(value));}
        s.sourceEvents.Add(sample.tick,sample.source,.5,s.eventCount,s.request.maximumRecordedEvents);
        for(std::size_t i=0;i<s.receivers.size();++i){auto& item=*s.receivers[i];const auto& value=sample.receivers[i];
            for(std::size_t p=0;p<item.terminals.size();++p)item.terminalEvents[p].Add(sample.tick,value.terminals[p],s.request.outputEventThreshold,s.eventCount,s.request.maximumRecordedEvents);
            item.outputEvents.Add(sample.tick,value.neuronOutput,s.request.outputEventThreshold,s.eventCount,s.request.maximumRecordedEvents);}
        ++s.samples;if(s.request.onSample)s.request.onSample(sample);return true;
    }catch(const std::exception& error){s.reasons.push_back(error.what());s.rejected=true;return false;}
}
AxoneArborReadoutResult AxoneArborReadout::Finish(const std::string& reason){
    Need(Running() && !reason.empty(),"arbor_readout_invalid_finish");auto& s=*implementation;AxoneArborReadoutResult result;
    s.sourceEvents.Close(s.samples);for(auto& item:s.receivers){for(auto& events:item->terminalEvents)events.Close(s.samples);item->outputEvents.Close(s.samples);}
    try{
        s.Check(true);s.treeAfter=NmsdkTools::IdentifyModel(s.physical.tree.Get(),s.treePorts);Need(s.treeAfter==s.treeBefore,"arbor_readout_final_tree_changed");
        for(auto& item:s.receivers){item->after=NmsdkTools::IdentifyModel(item->binding.receiver.Get(),item->ports);Need(item->after==item->before,"arbor_readout_final_receiver_changed");}
        Need(!s.rejected && reason=="window_closed" && s.samples==s.request.endTick+1,"arbor_readout_incomplete_capture");
        Need(s.sourceEvents.values.size()==s.request.sourceIsi.size(),"arbor_readout_source_count");
        for(std::size_t i=0;i<s.sourceEvents.values.size();++i){const auto& event=s.sourceEvents.values[i];
            Need(event.onsetTick==s.request.expectedSourceTicks[i] && !event.rightCensored && event.peak==1. &&
                std::abs(double(event.endTick-event.onsetTick)/s.frequency-s.source->PulseLength.GetData())<=2./s.frequency,"arbor_readout_source_coverage");}
        result.captureComplete=true;
    }catch(const std::exception& error){s.reasons.push_back(error.what());s.rejected=true;}
    result.samples=s.samples;result.bindings=s.description;result.stimulus=s.stimulus;result.treeBefore=s.treeBefore;result.treeAfter=s.treeAfter;
    result.sourceEvents=std::move(s.sourceEvents.values);result.reasons=s.reasons;
    for(auto& item:s.receivers){AxoneArborReceiverReadout value;value.id=item->binding.id;value.modelBefore=item->before;value.modelAfter=item->after;
        value.neuronEvents=std::move(item->outputEvents.values);for(auto& events:item->terminalEvents)value.terminalEvents.push_back(std::move(events.values));
        result.receivers.push_back(std::move(value));}
    s.running=false;return result;
}
}
