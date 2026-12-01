#include "AxoneNativeProbe.h"
#include <chrono>
#include "ModelIdentity.h"
#include "NativeModelEditor.h"
#include "NativeCalculationPolicy.h"
#include "../NPulseLTZoneCommon.h"
#include "../NPulseMembrane.h"
#include "../NPulseSynapseCommon.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
double Scalar(const MDMatrix<double>& value){
    Need(value.GetSize()==1 && std::isfinite(value(0,0)),"axone_probe_nonfinite_or_nonscalar_signal");return value(0,0);
}
void Watch(UEPtr<UContainer> node,unsigned frequency,std::vector<UEPtr<UContainer>>& nodes){
    Need(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"axone_probe_unready_or_multirate_graph");
    RequireNativeCalculationScheduleNode(*node);nodes.push_back(node);
    for(int i=0;i<node->GetNumComponents();++i)Watch(node->GetComponentByIndex(i),frequency,nodes);
}
QJsonObject SourceIdentity(UEPtr<NPulseGeneratorTransit> source){
    const auto identity=NmsdkTools::IdentifyModel(source);Need(identity["valid"].toBool(),"axone_probe_invalid_source_identity");
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();Need(nodes.size()==1,"axone_probe_source_has_children");
    auto node=nodes[0].toObject();auto parameters=node["parameters"].toObject();
    // Only these two native one-shot controls may vary. Their actual values
    // are checked against NDatasetBase's live one-shot state on every sample.
    parameters.remove("Frequency");parameters.remove("Delay");node["parameters"]=parameters;nodes[0]=node;model["nodes"]=nodes;return model;
}
StimulusProfile SourceProfile(UEPtr<NPulseGeneratorTransit> source){
    return {source->GetCompClassName(),source->Amplitude.GetData(),source->PulseLength.GetData(),
        double(source->GetTimeStep()),source->FrequencyDeviation.GetData(),source->UseTransitSignal.GetData(),source->UsePatternOutput.GetData()};
}
QJsonObject Admission(const NativeIntegrationAssessment& value){
    QJsonArray channels;for(const auto& channel:value.channels)channels.append(QJsonObject{
        {"path",QString::fromStdString(channel.path)},{"conductance_bound",channel.maximumConductance},{"maximum_step_gain",channel.maximumStepGain}});
    return {{"valid",value.valid},{"reason",QString::fromStdString(value.reason)},{"channels",channels}};
}
}
struct AxoneNativeProbe::Impl {
    AxoneNativeProbeBindings physical;
    explicit Impl(const AxoneNativeProbeBindings& value):physical(value){}
    AxoneNativeProbeRequest request;
    AxoneNativeProbeCost cost;
    struct TimedSection {
        std::uint64_t* elapsed;
        std::chrono::steady_clock::time_point begin;
        explicit TimedSection(std::uint64_t* value):elapsed(value){if(elapsed)begin=std::chrono::steady_clock::now();}
        ~TimedSection(){if(elapsed)*elapsed+=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-begin).count());}
    };
    UEPtr<NPulseGeneratorTransit> source;
    UEPtr<NPulseLTZoneCommon> zone;
    std::vector<UEPtr<NPulseMembrane>> somas;
    std::vector<UEPtr<NAxoneCommon>> terminals;
    std::vector<UEPtr<UContainer>> watched;
    std::vector<UModuleLifecycleObservation> lifetimes;
    UModuleLifecycleObservation networkLife;
    NmsdkTools::ModelBoundarySources treePorts,receiverPorts;
    NmsdkTools::ModelRevisionObserver treeObserver,receiverObserver;
    NmsdkTools::OneShotPulseSourceGuard sourceGuard;
    QJsonObject sourceIdentity,identity,integration,treeIdentity,receiverIdentity;
    StimulusProfile profile;
    std::string treeRevision,receiverRevision,revision;
    std::vector<NameT> order;
    PreparedVerificationProbe prepared;
    ProbeSpec requestedSpecification;
    std::unique_ptr<ProbeRecorder> recorder;
    std::vector<double> input;
    std::vector<std::vector<double>> outputs;
    std::vector<std::string> reasons;
    std::uint64_t operationSequence=0;
    unsigned frequency=0;
    double startTime=0.,lastTime=0.;
    bool running=false,rejected=false,sourceHigh=false;
    std::size_t emitted=0;

    void Pattern()const{
        const auto& data=physical.dataset;
        Need(data->NumFeatures.GetData()==1 && data->NumSamples.GetData()==1 && data->Iteration.GetData()==0 &&
            data->MaxSpikesPerFeature.GetData()==int(request.sourceIsi.size()) && data->MatrixData.GetRows()==int(request.sourceIsi.size()) &&
            data->MatrixData.GetCols()==1 && data->Generators.size()==1 && data->Generators[0]==source.Get(),"axone_probe_dataset_shape_changed");
        for(std::size_t i=0;i<request.sourceIsi.size();++i)Need(data->MatrixData(int(i),0)==request.sourceIsi[i],"axone_probe_pattern_changed");
        Need(data->StateGeneration.GetData()==2 && !data->LoopSamples.GetData() && !data->AdvanceSampleAfterBurst.GetData() &&
            data->Delay.GetData()>double(request.endTick+2)/frequency,"axone_probe_one_packet_controls_changed");
        Need(SourceProfile(source)==profile && sourceGuard.Unchanged(source.Get()) && source->Delay.GetData()==0.,"axone_probe_source_profile_changed");
        const double expected=!data->ResetDelay.GetData() && data->GetOneShotEndTime(0)>0.?1./source->PulseLength.GetData():0.;
        Need(source->Frequency.GetData()==expected,"axone_probe_source_control_changed");
    }
    void Check(bool full=false){
        if(cost.enabled)++cost.checkCalls;
        {
        TimedSection timer(cost.enabled?&cost.contextNanoseconds:nullptr);
        Need(networkLife.IsCurrent() && physical.network->GetTimeStep()==frequency && physical.network->GetEnvironment() &&
            physical.network->GetEnvironment()->GetModel()==physical.network,"axone_probe_network_lifecycle_changed");
        Need(!physical.network->HasOperationFailureSince(operationSequence),"axone_probe_native_operation_failed");
        RequireNativeCalculationScheduleAncestors(*physical.network);
        for(std::size_t i=0;i<watched.size();++i){
            Need(lifetimes[i].IsAlive(),"axone_probe_graph_destroyed");
            // Native DatasetBase Reset of its one-shot generator is expected;
            // reset of the dataset, tree, receiver or any other child is not.
            Need(watched[i]==source || lifetimes[i].IsCurrent(),"axone_probe_physical_lifecycle_changed");
            Need(watched[i]->IsReady() && watched[i]->IsInit() && watched[i]->GetTimeStep()==frequency,"axone_probe_unready_or_multirate_graph");
            RequireNativeCalculationScheduleNode(*watched[i]);
        }
        std::vector<NameT> current;physical.network->GetComponentsList(current);Need(current==order,"axone_probe_network_order_changed");
        Need(physical.dataset->GetOwner()==physical.network && physical.tree->GetOwner()==physical.network &&
            physical.receiver->GetOwner()==physical.network && physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==source,
            "axone_probe_physical_binding_replaced");
        }
        {
            TimedSection timer(cost.enabled?&cost.treeRevisionNanoseconds:nullptr);
            Need(treeObserver.Read(physical.tree,treePorts,full).toStdString()==treeRevision,"axone_probe_model_revision_changed");
        }
        {
            TimedSection timer(cost.enabled?&cost.receiverRevisionNanoseconds:nullptr);
            Need(receiverObserver.Read(physical.receiver,receiverPorts,full).toStdString()==receiverRevision,"axone_probe_model_revision_changed");
        }
        {TimedSection timer(cost.enabled?&cost.patternNanoseconds:nullptr);Pattern();
            if(full)Need(SourceIdentity(source)==sourceIdentity,"axone_probe_source_profile_changed");}
    }
};
AxoneNativeProbe::AxoneNativeProbe()=default;
AxoneNativeProbe::~AxoneNativeProbe()=default;
QJsonObject InspectAxoneNativeModel(const AxoneNativeProbeBindings& physical){
    Need(physical.network && physical.dataset && physical.tree && physical.receiver,"axone_identity_missing_binding");
    auto source=physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Need(bool(source),"axone_identity_missing_generator");
    NmsdkTools::ModelBoundarySources treePorts{{&source->Output,"source"}},receiverPorts;
    QJsonArray declarations,order;
    for(const auto& path:physical.paths){
        auto terminal=physical.tree->GetPortComponent(path.port);Need(bool(terminal),"axone_identity_missing_terminal");
        Need(receiverPorts.emplace(&terminal->Output,QString::fromStdString(path.id)).second,"axone_identity_duplicate_terminal");
        declarations.append(QJsonObject{{"id",QString::fromStdString(path.id)},{"port",QString::fromStdString(path.port)},
            {"bank",QString::fromStdString(path.membranePath)},{"soma",QString::fromStdString(path.somaPath)}});
    }
    const auto tree=NmsdkTools::IdentifyModel(physical.tree.Get(),treePorts);
    const auto receiver=NmsdkTools::IdentifyModel(physical.receiver.Get(),receiverPorts);
    Need(tree["valid"].toBool() && receiver["valid"].toBool(),"axone_identity_invalid_physical_model");
    std::vector<NameT> names;physical.network->GetComponentsList(names);
    for(const auto& name:names)order.append(QString::fromStdString(name));
    return {{"kind","axone_external_probe_model"},{"schema_version",1},{"source",SourceIdentity(source)},
        {"tree_sha256",tree["sha256"]},{"receiver_sha256",receiver["sha256"]},
        {"frequency_hz",int(physical.network->GetTimeStep())},{"root_order",order},{"paths",declarations}};
}
bool AxoneNativeProbe::Running()const{return implementation && implementation->running;}
PreparedVerificationProbe AxoneNativeProbe::Begin(const AxoneNativeProbeBindings& physical,AxoneNativeProbeRequest request){
    Need(!Running(),"axone_probe_already_running");
    const auto key=std::make_pair(request.runId,request.trialId);Need(!seenTrials.count(key),"axone_probe_reused_trial_id");
    auto next=std::make_unique<Impl>(physical);auto& state=*next;state.request=std::move(request);state.cost.enabled=state.request.collectCost;
    const auto& p=state.request.protocol;ValidateVerificationProtocol(p);
    Need(p.routing==ProbeRouting::AxoneFullBurst && p.schemaVersion==3 && !state.request.runId.empty() && !state.request.trialId.empty(),
         "axone_probe_explicit_full_burst_required");
    Need(physical.network && physical.dataset && physical.tree && physical.receiver && physical.paths.size()>=2 &&
        physical.paths.size()<=16 && physical.paths.size()==p.inputs.size() && p.stimulusIds.size()==physical.paths.size(),"axone_probe_missing_physical_bindings");
    auto network=physical.network;Need(network->GetEnvironment() && network->GetEnvironment()->GetModel()==network &&
        physical.dataset->GetOwner()==network && physical.tree->GetOwner()==network && physical.receiver->GetOwner()==network,
        "axone_probe_network_ownership_required");
    state.frequency=network->GetTimeStep();Need(state.frequency>0 && 1000000u%state.frequency==0,"axone_probe_unsupported_clock_grid");
    Need(state.request.endTick>0 && state.request.endTick<=200000 && p.maximumSampleGap>0. &&
        std::abs(p.maximumSampleGap-1./state.frequency)<=1e-14,"axone_probe_invalid_window_or_sample_gap");
    Need(state.request.sourceIsi.size()==physical.paths.size(),"axone_probe_input_dimension");QJsonArray isi;
    for(double gap:state.request.sourceIsi){Need(std::isfinite(gap) && gap>=0.,"axone_probe_invalid_isi");isi.append(gap);}
    Need(NmsdkTools::CanonicalModelDataSha256(isi).toStdString()==p.patternHash,"axone_probe_pattern_hash_mismatch");
    state.source=physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(state.source),"axone_probe_missing_generator");
    state.profile=SourceProfile(state.source);Need(ValidStimulusProfile(state.profile) && state.profile.amplitude==1. &&
        state.profile.pulseLength>=1./state.frequency && state.profile.frequencyDeviation==0. &&
        !state.profile.useTransitSignal && !state.profile.usePatternOutput && p.stimulusProfile==state.profile,"axone_probe_source_profile_mismatch");
    state.sourceIdentity=SourceIdentity(state.source);
    state.sourceGuard.Capture(state.source.Get());
    const auto inputs=physical.tree->Input.GetDataSources();Need(inputs.size()==1 && inputs.front()==&state.source->Output &&
        !physical.tree->Input.UsesExternalDataSource(),"axone_probe_generator_must_feed_tree_directly");
    network->GetComponentsList(state.order);
    const auto position=[&](UContainer* node){const auto at=std::find(state.order.begin(),state.order.end(),node->GetName());
        Need(at!=state.order.end(),"axone_probe_missing_scheduler_member");return at-state.order.begin();};
    Need(position(physical.dataset)<position(physical.tree) && position(physical.tree)<position(physical.receiver),"axone_probe_source_tree_receiver_order_required");
    std::set<std::string> ids,ports,banks,somaPaths;QJsonArray declarations;bool inputFound=false;
    for(std::size_t i=0;i<physical.paths.size();++i){const auto& path=physical.paths[i];
        Need(!path.id.empty() && ids.insert(path.id).second && ports.insert(path.port).second && banks.insert(path.membranePath).second &&
            somaPaths.insert(path.somaPath).second && path.id==p.inputs[i].id && p.inputs[i].stimulusId==p.stimulusIds[i],"axone_probe_duplicate_or_misordered_path");
        inputFound=inputFound || path.id==state.request.inputId;
        auto terminal=physical.tree->GetPortComponent(path.port);auto membrane=physical.receiver->GetComponentL<NPulseMembrane>(path.membranePath,true);
        auto soma=physical.receiver->GetComponentL<NPulseMembrane>(path.somaPath,true);Need(terminal && membrane && soma,"axone_probe_missing_path_or_membrane");
        const int count=membrane->NumExcitatorySynapses.GetData();Need(count>0 && count<=4096,"axone_probe_invalid_bank_size");
        for(int k=1;k<=count;++k){auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
            Need(bool(synapse),"axone_probe_missing_receiving_synapse");const auto sources=synapse->Input.GetDataSources();
            Need(sources.size()==1 && sources.front()==&terminal->Output && !synapse->Input.UsesExternalDataSource(),"axone_probe_receiver_not_using_declared_terminal");}
        state.terminals.push_back(terminal);state.somas.push_back(soma);state.receiverPorts[&terminal->Output]=QString::fromStdString(path.id);
        declarations.append(QJsonObject{{"id",QString::fromStdString(path.id)},{"port",QString::fromStdString(path.port)},
            {"bank",QString::fromStdString(path.membranePath)},{"soma",QString::fromStdString(path.somaPath)}});
    }
    Need(inputFound && physical.receiver->NumSomaMembraneParts.GetData()==int(physical.paths.size()),"axone_probe_input_or_soma_count_mismatch");
    state.zone=physical.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);Need(bool(state.zone),"axone_probe_missing_ltzone");
    state.treePorts={{&state.source->Output,"source"}};
    state.treeRevision=state.treeObserver.Read(physical.tree.Get(),state.treePorts,true).toStdString();
    state.receiverRevision=state.receiverObserver.Read(physical.receiver.Get(),state.receiverPorts,true).toStdString();
    state.treeIdentity=NmsdkTools::IdentifyModel(physical.tree.Get(),state.treePorts);
    state.receiverIdentity=NmsdkTools::IdentifyModel(physical.receiver.Get(),state.receiverPorts);
    Need(state.treeIdentity["valid"].toBool() && state.receiverIdentity["valid"].toBool() &&
        state.treeIdentity["sha256"]==QJsonValue(QString::fromStdString(state.treeRevision)) &&
        state.receiverIdentity["sha256"]==QJsonValue(QString::fromStdString(state.receiverRevision)),"axone_probe_full_identity_mismatch");
    const auto integration=AssessNativeIntegration(physical.receiver,1.);state.integration=Admission(integration);
    Need(integration.valid,integration.reason.c_str());
    QJsonArray order;for(const auto& name:state.order)order.append(QString::fromStdString(name));
    state.identity={{"kind","axone_external_probe_model"},{"schema_version",1},{"source",state.sourceIdentity},
        {"tree_sha256",QString::fromStdString(state.treeRevision)},{"receiver_sha256",QString::fromStdString(state.receiverRevision)},
        {"frequency_hz",int(state.frequency)},{"root_order",order},{"paths",declarations}};
    state.revision=NmsdkTools::CanonicalModelDataSha256(state.identity).toStdString();
    state.networkLife=network->ObserveLifecycle();state.operationSequence=network->OperationFailureSequence();
    for(auto root:{UEPtr<UContainer>(physical.dataset.Get()),UEPtr<UContainer>(physical.tree.Get()),UEPtr<UContainer>(physical.receiver.Get())})Watch(root,state.frequency,state.watched);
    for(const auto& node:state.watched)state.lifetimes.push_back(node->ObserveLifecycle());
    RequireNativeCalculationScheduleAncestors(*network);state.Pattern();
    Need(physical.dataset->ResetDelay.GetData() && state.source->Frequency.GetData()==0.,"axone_probe_fresh_reset_required");
    state.startTime=network->GetEnvironment()->GetTime().GetDoubleTime();Need(std::isfinite(state.startTime),"axone_probe_invalid_initial_time");
    ProbeSpec spec;spec.schemaVersion=3;spec.runId=state.request.runId;spec.trialId=state.request.trialId;spec.sampleId=p.sampleId;
    spec.patternHash=p.patternHash;spec.modelRevision=state.revision;spec.begin=state.startTime;spec.end=state.startTime+double(state.request.endTick)/state.frequency;
    spec.maximumSampleGap=p.maximumSampleGap;spec.minimumAmplitude=p.minimumAmplitude;spec.maximumSamples=state.request.endTick+1;
    spec.expectedStimulusIds=p.stimulusIds;spec.stimulusProfile=state.profile;spec.waveAssignment=p.waveAssignment;spec.peakSelection=p.peakSelection;
    for(std::size_t i=0;i<state.somas.size();++i){spec.baseline.push_back(Scalar(state.somas[i]->SumPotential.GetData()));
        spec.windows.push_back({physical.paths[i].id,i,spec.begin,spec.end,p.inputs[i].stimulusId});}
    state.requestedSpecification=spec;state.requestedSpecification.begin=0.;
    state.requestedSpecification.end=double(state.request.endTick)/state.frequency;
    state.requestedSpecification.baseline.clear();state.requestedSpecification.modelRevision.clear();
    for(auto& window:state.requestedSpecification.windows){window.begin=0.;window.end=state.requestedSpecification.end;}
    state.recorder=std::make_unique<ProbeRecorder>(spec);state.outputs.resize(state.terminals.size());
    state.prepared={p.routing,state.request.inputId,p.revision,state.revision,state.revision,state.request.modelEpoch};
    state.running=true;seenTrials.insert(key);const auto prepared=state.prepared;implementation=std::move(next);return prepared;
}
bool AxoneNativeProbe::Observe(){
    Need(Running(),"axone_probe_not_running");auto& state=*implementation;if(state.rejected)return false;
    try{
        state.Check();const auto tick=unsigned(state.input.size());Need(tick<=state.request.endTick,"axone_probe_window_exceeded");
        const double time=state.physical.network->GetEnvironment()->GetTime().GetDoubleTime();
        Need(std::abs(time-state.startTime-double(tick)/state.frequency)<=1e-12,"axone_probe_missing_duplicate_or_nonuniform_tick");
        AxoneNativeSample sample;sample.tick=tick;sample.time=time;sample.source=Scalar(state.source->Output.GetData());
        Need(sample.source==0. || sample.source==1.,"axone_probe_nonbinary_source");
        const bool high=sample.source>.5;
        if(high && !state.sourceHigh){Need(state.emitted<state.request.protocol.stimulusIds.size(),"axone_probe_extra_source_event");
            state.recorder->RecordStimulus(state.request.protocol.stimulusIds[state.emitted++],time);}
        state.sourceHigh=high;
        for(std::size_t i=0;i<state.somas.size();++i){sample.somas.push_back(Scalar(state.somas[i]->SumPotential.GetData()));
            sample.terminals.push_back(Scalar(state.terminals[i]->Output.GetData()));state.outputs[i].push_back(sample.terminals.back());}
        sample.decisionPotential=state.zone->GetNeuralPotential();Need(std::isfinite(sample.decisionPotential),"axone_probe_nonfinite_decision_potential");
        sample.neuronOutput=Scalar(state.physical.receiver->Output.GetData());
        state.input.push_back(sample.source);state.lastTime=time;state.recorder->Observe(time,sample.somas,state.revision);
        if(state.request.onSample)state.request.onSample(sample);return true;
    }catch(const std::exception& error){state.reasons.push_back(error.what());state.rejected=true;return false;}
}
AxoneNativeProbeResult AxoneNativeProbe::Finish(const std::string& reason){
    Need(Running() && !reason.empty(),"axone_probe_invalid_finish_boundary");auto& state=*implementation;AxoneNativeProbeResult result;
    try{
        state.Check(true);Need(!state.rejected && reason=="window_closed" && state.input.size()==std::size_t(state.request.endTick)+1,"axone_probe_incomplete_capture");
        result.captureComplete=true;
        result.sourceEvents=ExtractAxonePulseEvents(state.input,.5);Need(result.sourceEvents.size()==state.request.protocol.stimulusIds.size(),"axone_probe_source_event_count_mismatch");
        for(const auto& event:result.sourceEvents)Need(!event.rightCensored && event.onsetTick>0 && event.peak==1. &&
            std::abs(double(event.endTick-event.onsetTick)/state.frequency-state.profile.pulseLength)<=2./state.frequency,"axone_probe_source_event_width_or_coverage");
        for(const auto& output:state.outputs){auto events=ExtractAxonePulseEvents(output,.5);result.terminalEvents.push_back(events);
            const auto match=AssignAxoneConductionEvents(result.sourceEvents,events,0,state.request.endTick);
            Need(match.completeOneToOne && std::none_of(events.begin(),events.end(),[](const auto& event){return event.rightCensored;}),"axone_probe_terminal_packet_loss_extra_or_censored");}
        result.captureComplete=true;result.packetPreserved=true;
    }catch(const std::exception& error){state.reasons.push_back(error.what());state.rejected=true;}
    result.evidence.prepared=state.prepared;result.requestedSpecification=state.requestedSpecification;
    result.identity=state.identity;result.integrationAdmission=state.integration;
    result.treeModelIdentity=state.treeIdentity;result.receiverModelIdentity=state.receiverIdentity;
    const auto endReason=state.rejected?"axone_physical_capture_rejected":reason;
    result.evidence.observation=state.recorder->Close(state.input.empty()?state.startTime:state.lastTime,state.rejected?"":state.revision,endReason);
    result.reasons=state.reasons;
    if(state.rejected){result.evidence.observation.valid=false;
        result.evidence.observation.reasons.insert(result.evidence.observation.reasons.end(),state.reasons.begin(),state.reasons.end());}
    if(state.cost.enabled){
        state.cost.treeFullReads=state.treeObserver.FullReads();state.cost.treeCacheHits=state.treeObserver.CacheHits();
        state.cost.receiverFullReads=state.receiverObserver.FullReads();state.cost.receiverCacheHits=state.receiverObserver.CacheHits();
        result.cost=state.cost;
    }
    state.running=false;return result;
}
}
