#include "NativeProbe.h"
#include "NumericChecks.h"
#include "NativeModelEditor.h"
#include "ModelIdentity.h"
#include "NativeCalculationPolicy.h"
#include "NativeOperationChecks.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Require(bool condition,const char* reason)
{ if(!condition)throw std::runtime_error(reason); }
void Collect(UEPtr<UContainer> node,std::vector<UEPtr<UContainer>>& nodes,std::set<UContainer*>& seen)
{
    Require(node && seen.insert(node.Get()).second,"invalid_native_tree");
    nodes.push_back(node);std::vector<NameT> names;node->GetComponentsList(names);
    for(const auto& name:names)Collect(node->GetComponent(name,true),nodes,seen);
}
NPulseGeneratorTransit* Generator(const NativeProbeBindings& b)
{
    Require(bool(b.dataset),"missing_native_dataset");
    auto generator=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Require(bool(generator),"missing_native_generator");return generator.Get();
}
std::map<std::string,std::string> SourceParameters(NPulseGeneratorTransit* source)
{
    std::map<std::string,std::string> values{{"$class",source->GetCompClassName()}};
    for(const auto& name:source->GetPropertiesOrder())
    {
        const auto property=source->FindProperty(name);
        if(property && (property->GetType() & ptParameter) && name!="Frequency" && name!="Delay")
            source->GetPropertyValue(name,values[name]);
    }
    return values;
}
StimulusProfile SourceProfile(NPulseGeneratorTransit* source)
{
    return {source->GetCompClassName(),source->Amplitude.GetData(),source->PulseLength.GetData(),
        double(source->GetTimeStep()),source->FrequencyDeviation.GetData(),
        source->UseTransitSignal.GetData(),source->UsePatternOutput.GetData()};
}
}

void NativeProbeExecutor::Queue(NativeProbeRequest value)
{
    if(state==NativeProbeStatus::Running || state==NativeProbeStatus::Queued || result || presentationSaved)
        throw std::logic_error("native_probe_busy_or_unconsumed_result");
    // This owner-bound adapter reconnects banks for Classic/Branch. External
    // axonal paths require their own adapter and must never enter that routing.
    if(value.routing!=ProbeRouting::ClassicBurst && value.routing!=ProbeRouting::BranchSoloBurst)
        throw std::invalid_argument("unsupported_owner_bound_native_probe_routing");
    const auto key=std::make_pair(value.specification.runId,value.specification.trialId);
    if(!seenTrials.insert(key).second)throw std::logic_error("reused_native_trial_id");
    ++controlGeneration;request=std::move(value);state=NativeProbeStatus::Queued;prepared.reset();
    lastEmission.reset();emitted=0;watched.clear();generatorParameters.clear();capturedGenerator=nullptr;
    ownerLife={};neuronLife={};datasetLife={};generatorLife={};stimulusProfile.reset();
}

bool NativeProbeExecutor::SameLiveRoots() const
{
    if(!physical || !ownerLife.IsAlive() || !neuronLife.IsAlive() || !datasetLife.IsAlive())return false;
    auto neuron=physical->owner->GetComponentL<NPulseNeuron>("Neuron",true);
    auto dataset=physical->owner->GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    return neuron.Get()==physical->neuron.Get() && dataset.Get()==physical->dataset.Get() &&
        (!capturedGenerator || dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true).Get()==capturedGenerator);
}
bool NativeProbeExecutor::CanReadModel() const
{
    return SameLiveRoots() && generatorLife.IsAlive() &&
        std::all_of(watched.begin(),watched.end(),[this](const auto& node){
            return node.lifecycle.IsAlive() && physical->owner->GetComponentL(node.path,true).Get()==node.node.Get();
        });
}
void NativeProbeExecutor::CheckLiveGraph(const NativeProbeBindings& b) const
{
    Require(SameLiveRoots() && b.neuron.Get()==physical->neuron.Get() &&
        b.dataset.Get()==physical->dataset.Get() && b.somas==physical->somas,"native_graph_replaced");
    Require(ownerLife.IsCurrent(),"native_lifecycle_changed");
    NmsdkTools::RequireNativeOperationsUnchanged(*b.owner,operationSequence);
    RequireNativeCalculationScheduleAncestors(*b.owner);
    for(const auto& node:watched)
    {
        Require(node.lifecycle.IsAlive(),"native_graph_destroyed");
        Require(b.owner->GetComponentL(node.path,true).Get()==node.node.Get(),"native_graph_replaced");
        Require(node.node->IsReady() && node.node->IsInit(),"native_graph_not_ready");
        RequireNativeCalculationScheduleNode(*node.node);
        Require(!node.stable || node.lifecycle.IsCurrent(),"native_lifecycle_changed");
    }
}
void NativeProbeExecutor::CheckSource(const NativeProbeBindings& b) const
{
    for(auto ancestor=b.owner;ancestor;ancestor=dynamic_cast<UNet*>(ancestor->GetOwner().Get()))
        Require(double(ancestor->GetTimeStep())==frequency,"unsupported_native_multirate");
    Require(double(b.dataset->GetTimeStep())==frequency,"unsupported_native_multirate");
    auto source=Generator(b);
    Require(stimulusProfile && SourceProfile(source)==*stimulusProfile &&
        SourceParameters(source)==generatorParameters && source->Delay.GetData()==0.,
        "native_generator_configuration_changed");
    const double expected=!b.dataset->ResetDelay.GetData() && b.dataset->GetOneShotEndTime(0)>0.
        ?1./source->PulseLength.GetData():0.;
    Require(source->Frequency.GetData()==expected,"native_generator_control_changed");
    Require(b.dataset->StateGeneration.GetData()==2 && !b.dataset->AdvanceSampleAfterBurst.GetData() &&
        b.dataset->Delay.GetData()==std::max(oldDelay,request.specification.end+2./frequency),
        "native_dataset_control_changed");
}

void NativeProbeExecutor::CheckPattern(const NativeProbeBindings& b) const
{
    const bool single=bool(request.specification.characterization);
    const bool subset=bool(request.specification.stimulusSubset);
    Require(b.inputCount>0 && request.expectedInputIsi.size()==std::size_t(b.inputCount),"unsupported_native_dataset_shape");
    const auto presented=subset?PlanStimulusSubset(request.expectedInputIsi,
        request.specification.stimulusSubset->sourceOrdinals).presentedIsi:
        single?std::vector<double>{request.expectedInputIsi.front()}:std::vector<double>{};
    const auto& expected=presentationSaved?presented:request.expectedInputIsi;
    const int pulses=int(expected.size());
    Require(b.dataset && b.dataset->NumSamples.GetData()==1 && b.dataset->NumFeatures.GetData()==1 &&
        b.dataset->Iteration.GetData()==0 && b.dataset->MaxSpikesPerFeature.GetData()==pulses &&
        b.dataset->MatrixData.GetRows()==pulses && b.dataset->MatrixData.GetCols()==1 &&
        request.expectedInputIsi.size()==std::size_t(b.inputCount),"unsupported_native_dataset_shape");
    QJsonArray actual;
    for(int i=0;i<pulses;++i)
    {
        Require(Detail::Finite(expected[i]) && expected[i]>=0. &&
            b.dataset->MatrixData(i,0)==expected[i],"native_pattern_changed");
        actual.append(b.dataset->MatrixData(i,0));
    }
    const auto& hash=!presentationSaved && (single || subset)?
        (subset?request.specification.stimulusSubset->sourceTrainingPatternHash:
         request.specification.characterization->sourceTrainingPatternHash):request.specification.patternHash;
    Require(NmsdkTools::CanonicalModelDataSha256(actual).toStdString()==hash,"native_pattern_hash_mismatch");
    if(subset)
    {
        const auto& c=*request.specification.stimulusSubset;
        Require(ValidStimulusSubset(c) && c.physicalInputCount==std::size_t(b.inputCount) &&
            request.specification.windows.empty() && request.specification.expectedStimulusIds.size()==presented.size(),
            "invalid_native_stimulus_subset");
        QJsonArray values;for(double gap:presented)values.append(gap);
        Require(NmsdkTools::CanonicalModelDataSha256(values).toStdString()==request.specification.patternHash,
            "native_subset_presented_hash_mismatch");
        for(std::size_t i=0;i<c.sourceOrdinals.size();++i)
            Require(request.specification.expectedStimulusIds[i]=="pulse"+std::to_string(c.sourceOrdinals[i]),
                "native_subset_source_identity_mismatch");
    }
    if(single)
    {
        const auto& c=*request.specification.characterization;
        QJsonArray presented{request.expectedInputIsi.front()};
        Require(c.physicalInputCount==std::size_t(b.inputCount) && request.activeInput>=0 &&
            c.selectedInputIndex==std::size_t(request.activeInput) && c.selectedInputIndex<c.physicalInputCount &&
            request.inputId=="input"+std::to_string(request.activeInput) &&
            request.specification.expectedStimulusIds.size()==1 &&
            NmsdkTools::CanonicalModelDataSha256(presented).toStdString()==request.specification.patternHash,
            "invalid_single_pulse_declaration");
    }
}

void NativeProbeExecutor::PreparePresentation(const NativeProbeBindings& b)
{
    if(!request.specification.characterization && !request.specification.stimulusSubset)return;
    // No connected parameters are silently detached for diagnostic playback.
    for(const auto property:{static_cast<const RDK::UIProperty*>(&b.dataset->NumSamples),
        static_cast<const RDK::UIProperty*>(&b.dataset->NumFeatures),
        static_cast<const RDK::UIProperty*>(&b.dataset->MaxSpikesPerFeature),
        static_cast<const RDK::UIProperty*>(&b.dataset->MatrixData),
        static_cast<const RDK::UIProperty*>(&b.dataset->MatrixClasses)})
        if(const auto input=dynamic_cast<const RDK::UIPropertyInput*>(property))
            Require(!input->IsConnected() && !input->UsesExternalDataSource(),"connected_single_pulse_presentation");
    Require(b.dataset->MatrixClasses.GetRows()==1 && b.dataset->MatrixClasses.GetCols()==1,
        "unsupported_single_pulse_classes");
    savedPattern.clear();savedClasses={b.dataset->MatrixClasses(0,0)};
    for(int i=0;i<b.inputCount;++i)savedPattern.push_back(b.dataset->MatrixData(i,0));
    presentationSaved=true; // Arm restoration before the first setter can fail.
    const auto values=request.specification.stimulusSubset?
        PlanStimulusSubset(savedPattern,request.specification.stimulusSubset->sourceOrdinals).presentedIsi:
        std::vector<double>{savedPattern.front()};
    b.dataset->MaxSpikesPerFeature=int(values.size());
    RDK::MDMatrix<double> pattern;pattern.Assign(int(values.size()),1,0.);
    for(std::size_t i=0;i<values.size();++i)pattern(int(i),0)=values[i];
    b.dataset->MatrixData=pattern;
    b.dataset->Build(); // Legal preparation boundary; never an extra Calculate.
    Require(b.dataset->IsReady() && b.dataset->IsInit() && Generator(b)==capturedGenerator &&
        generatorLife.IsAlive(),"single_pulse_dataset_build_failed");
    Require(stimulusProfile && SourceProfile(capturedGenerator)==*stimulusProfile &&
        SourceParameters(capturedGenerator)==generatorParameters,"single_pulse_source_changed");
    CheckPattern(b);
}

void NativeProbeExecutor::RestorePresentation()
{
    if(!presentationSaved)return;
    Require(SameLiveRoots() && generatorLife.IsAlive(),"single_pulse_restore_graph_unavailable");
    const auto& b=*physical;
    b.dataset->MaxSpikesPerFeature=int(savedPattern.size());
    RDK::MDMatrix<double> pattern;pattern.Assign(int(savedPattern.size()),1,0.);
    for(std::size_t i=0;i<savedPattern.size();++i)pattern(int(i),0)=savedPattern[i];
    b.dataset->MatrixData=pattern;
    RDK::MDMatrix<int> classes;classes.Assign(1,1,savedClasses.at(0));b.dataset->MatrixClasses=classes;
    b.dataset->Build();
    Require(b.dataset->IsReady() && b.dataset->IsInit() && Generator(b)==capturedGenerator &&
        stimulusProfile && SourceProfile(capturedGenerator)==*stimulusProfile &&
        SourceParameters(capturedGenerator)==generatorParameters,"single_pulse_restore_source_changed");
    // Check original shape and every value independently of the live request.
    Require(b.dataset->NumSamples.GetData()==1 && b.dataset->NumFeatures.GetData()==1 &&
        b.dataset->MaxSpikesPerFeature.GetData()==int(savedPattern.size()) &&
        b.dataset->MatrixData.GetRows()==int(savedPattern.size()) && b.dataset->MatrixData.GetCols()==1 &&
        b.dataset->MatrixClasses.GetRows()==1 && b.dataset->MatrixClasses.GetCols()==1 &&
        b.dataset->MatrixClasses(0,0)==savedClasses.at(0),"single_pulse_restore_shape_changed");
    for(std::size_t i=0;i<savedPattern.size();++i)
        Require(b.dataset->MatrixData(int(i),0)==savedPattern[i],"single_pulse_restore_pattern_changed");
    presentationSaved=false;savedPattern.clear();savedClasses.clear();
}

void NativeProbeExecutor::BeforeChildren(const NativeProbeBindings& b,double time)
{
    const auto enteredGeneration=controlGeneration;
    if(state==NativeProbeStatus::Running)
    {
        try
        {
            Require(Detail::Finite(time),"invalid_native_time");
            CheckLiveGraph(b);CheckPattern(b);CheckSource(b);
            Require(prepared && request.readModelRevision()==prepared->effectiveModelRevision,"model_revision_changed");
        }
        catch(const std::exception& error){Failure(time,error.what());}
        catch(...){Failure(time,"native_boundary_exception");}
        return;
    }
    if(state!=NativeProbeStatus::Queued)return;
    lastTime=time;
    try
    {
        Require(b.owner && b.neuron && b.dataset && b.inputCount>0,"missing_native_probe_graph");
        operationSequence=b.owner->OperationFailureSequence();
        RequireNativeCalculationSchedule(*b.owner);
        physical.emplace(b); // UEPtr is a native weak handle, not const-assignable.
        ownerLife=b.owner->ObserveLifecycle();neuronLife=b.neuron->ObserveLifecycle();datasetLife=b.dataset->ObserveLifecycle();
        Require(!b.unsafeIntegration,"native_integration_preflight_failed");
        Require(!b.legacyPhysicsPending,"pending_legacy_physics_edit");
        Require(!b.postTuneActive,"concurrent_native_posttune");
        Require(Detail::Finite(time),"invalid_native_time");
        Require(bool(request.readModelRevision) && !request.baseModelRevision.empty(),"missing_native_revision_provider");
        Require((request.specification.schemaVersion==2 || request.specification.schemaVersion==3 ||
            request.specification.schemaVersion==4 || request.specification.schemaVersion==5 ||
            request.specification.schemaVersion==6) &&
            request.specification.begin==0. && request.specification.baseline.empty() &&
            request.specification.modelRevision.empty() && !request.specification.recordSpikes,
            "unsupported_native_probe_specification");
        Require((request.specification.schemaVersion==4 || request.specification.schemaVersion==5)==bool(request.specification.characterization),
            "invalid_single_pulse_schema");
        Require((request.specification.schemaVersion==6)==bool(request.specification.stimulusSubset),
            "invalid_stimulus_subset_schema");
        Require(!request.specification.stimulusSubset || bool(request.onSample),
            "missing_native_stimulus_subset_sample_sink");
        Require(b.branch==(request.routing==ProbeRouting::BranchSoloBurst),"native_routing_mismatch");
        Require(b.routingComplete,"missing_native_routing_component");
        Require(!b.branch || (request.activeInput>=0 && request.activeInput<b.inputCount &&
            !b.soloSynapses.empty()),"invalid_native_solo_input");
        CheckPattern(b);
        auto generator=Generator(b);
        capturedGenerator=generator;
        frequency=b.owner->GetTimeStep();
        Require(Detail::Finite(frequency) && frequency>0.,"invalid_native_frequency");
        for(auto ancestor=b.owner->GetOwner();ancestor;ancestor=ancestor->GetOwner())
            Require(double(ancestor->GetTimeStep())==frequency,"unsupported_native_multirate");
        std::vector<UEPtr<UContainer>> nodes;std::set<UContainer*> seen;
        Collect(b.neuron.Get(),nodes,seen);Collect(b.dataset.Get(),nodes,seen);
        for(const auto& node:nodes)
            Require(node->IsReady() && node->IsInit() && double(node->GetTimeStep())==frequency,
                "unready_or_multirate_native_graph");
        Require(!generator->UseTransitSignal.GetData() && !generator->UsePatternOutput.GetData() &&
            generator->FrequencyDeviation.GetData()==0. && Detail::Finite(generator->PulseLength.GetData()) &&
            generator->PulseLength.GetData()>=1./frequency && generator->Delay.GetData()==0. &&
            Detail::Finite(generator->Amplitude.GetData()) && generator->Amplitude.GetData()>0.,
            "unsupported_native_generator_mode");
        generatorLife=generator->ObserveLifecycle();
        const auto integration=AssessNativeIntegration(b.neuron,generator->Amplitude.GetData());
        if(!integration.valid)throw std::runtime_error(integration.reason);
        generatorParameters=SourceParameters(generator);
        stimulusProfile=SourceProfile(generator);
        Require(!request.specification.stimulusProfile || request.specification.stimulusProfile==stimulusProfile,
            "native_source_profile_mismatch");
        Require(b.somas.size()==(b.branch?1u:std::size_t(b.inputCount)),"missing_native_physical_somas");
        Require(request.specification.maximumSampleGap>0. &&
            !Detail::After(request.specification.maximumSampleGap,1./frequency),"unsupported_native_sample_gap");
        Require(ReadRevision(true)==request.baseModelRevision,"native_base_revision_changed");
        if(request.specification.schemaVersion==3 || request.specification.characterization)
        {
            const auto& ids=request.specification.expectedStimulusIds;
            Require(ids.size()==(request.specification.characterization?1u:std::size_t(b.inputCount)),"native_physical_input_count_mismatch");
            Require(!b.branch || request.specification.windows.size()==1,"native_solo_window_count_mismatch");
            for(const auto& window:request.specification.windows)
            {
                const auto event=std::find(ids.begin(),ids.end(),window.stimulusId);
                Require(event!=ids.end(),"native_window_stimulus_mismatch");
                const auto index=std::size_t(event-ids.begin());
                if(request.specification.characterization)
                    Require(index==0 && window.channel==(b.branch?0u:std::size_t(request.activeInput)) &&
                        window.inputId==request.inputId,"single_pulse_window_mapping_mismatch");
                else
                {
                    Require(window.channel==(b.branch?0u:index),"native_input_channel_mismatch");
                    Require(!b.branch || (index==std::size_t(request.activeInput) && window.inputId==request.inputId),
                        "native_solo_selector_mismatch");
                }
            }
        }
        // Snapshot all stimulus inputs before any transient Branch routing edit.
        // The standard typed input API is used; persistent UNet link records
        // remain untouched and are correct again when this overlay is restored.
        if(b.branch)
        {
            std::set<NPulseSynapseCommon*> selected(b.soloSynapses.begin(),b.soloSynapses.end());
            for(const auto& node:nodes)if(auto synapse=dynamic_pointer_cast<NPulseSynapseCommon>(node))
            {
                Require(!synapse->Input.UsesExternalDataSource(),"unsupported_native_external_binding");
                const auto sources=synapse->Input.GetDataSources();
                Require(sources.size()<=1,"unsupported_native_multi_binding");
                Require(sources.empty() || sources[0]==&generator->Output,"foreign_native_stimulus_binding");
                if(sources.empty())
                    Require(synapse->Input.GetData().GetSize()==0 ||
                        (synapse->Input.GetRows()==1 && synapse->Input.GetCols()==1 && synapse->Input(0,0)==0.),
                        "unsupported_native_unconnected_stimulus");
                savedInputs.push_back({synapse,sources.empty()?nullptr:&generator->Output,
                    synapse->GetLongName(b.owner),synapse->ObserveLifecycle()});
                selected.erase(synapse.Get());
            }
            Require(selected.empty(),"native_solo_synapse_outside_graph");
        }
        oldDelay=b.dataset->Delay.GetData();oldAdvance=b.dataset->AdvanceSampleAfterBurst.GetData();sourceSaved=true;
        StopSource();PreparePresentation(b);b.neuron->Reset();b.dataset->Reset();
        NmsdkTools::RequireNativeOperationsUnchanged(*b.owner,operationSequence);
        Require(ReadRevision(true)==request.baseModelRevision,"native_reset_changed_model");
        for(const auto& saved:savedInputs)
            Require(saved.lifetime.IsAlive() && b.owner->GetComponentL(saved.path,true).Get()==saved.synapse.Get(),
                "native_reset_replaced_graph");
        if(b.branch)
        {
            const std::set<NPulseSynapseCommon*> selected(b.soloSynapses.begin(),b.soloSynapses.end());
            for(auto& saved:savedInputs)
                if(selected.count(saved.synapse.Get()))saved.synapse->Input.SetPointer(0,&generator->Output);
                else
                {
                    saved.synapse->Input.DetachFrom();
                    saved.synapse->Input.Assign(1,1,0.);
                }
        }
        ProbeSpec spec=request.specification;
        spec.stimulusProfile=stimulusProfile;
        const double duration=spec.end;
        Require(Detail::Finite(duration) && duration>0. && Detail::Finite(time+duration),"invalid_native_duration");
        spec.begin=time;spec.end=time+duration;end=spec.end;
        for(auto& window:spec.windows){window.begin+=time;window.end+=time;}
        for(const auto& soma:b.somas)
        {
            Require(soma && soma->SumPotential.GetRows()==1 && soma->SumPotential.GetCols()==1,
                "unsupported_native_soma_dimensions");
            spec.baseline.push_back(soma->SumPotential(0,0));
        }
        spec.modelRevision=ReadRevision(true);
        recorder=std::make_unique<ProbeRecorder>(spec);
        b.dataset->Delay=std::max(oldDelay,duration+2./frequency);
        b.dataset->AdvanceSampleAfterBurst=false;b.dataset->StateGeneration=2;
        nodes.clear();seen.clear();Collect(b.neuron.Get(),nodes,seen);
        for(const auto& node:nodes)watched.push_back({node,node->GetLongName(b.owner),node->ObserveLifecycle(),true});
        nodes.clear();seen.clear();Collect(b.dataset.Get(),nodes,seen);
        for(const auto& node:nodes)watched.push_back({node,node->GetLongName(b.owner),node->ObserveLifecycle(),node.Get()==b.dataset.Get()});
        prepared=PreparedVerificationProbe{request.routing,request.inputId,request.protocolRevision,
            request.baseModelRevision,spec.modelRevision,request.modelEpoch};
        if(spec.schemaVersion>=3 && b.branch)prepared->selectedInputIndex=std::size_t(request.activeInput);
        const auto* preparedRecorder=recorder.get();
        const auto preparedSink=request.onPrepared;
        const auto preparedContext=*prepared;
        if(preparedSink)preparedSink(preparedContext,spec);
        // An explicit callback cancellation/reset owns its result, as in the
        // sample callback path below. Do not overwrite it with another failure
        // or continue preparing a replacement request queued by the callback.
        if(controlGeneration!=enteredGeneration || state!=NativeProbeStatus::Queued || recorder.get()!=preparedRecorder ||
           request.specification.runId!=spec.runId || request.specification.trialId!=spec.trialId)return;
        CheckLiveGraph(b);CheckPattern(b);CheckSource(b);
        Require(ReadRevision(true)==spec.modelRevision,"native_prepared_callback_changed_model");
        state=NativeProbeStatus::Running;
    }
    catch(const std::exception& error){if(controlGeneration==enteredGeneration && state==NativeProbeStatus::Queued)Failure(time,error.what());}
    catch(...){if(controlGeneration==enteredGeneration && state==NativeProbeStatus::Queued)Failure(time,"native_preparation_exception");}
}

void NativeProbeExecutor::AfterChildren(const NativeProbeBindings& b,double time)
{
    if(state!=NativeProbeStatus::Running)return;
    const auto enteredGeneration=controlGeneration;
    lastTime=time;
    try
    {
        CheckLiveGraph(b);CheckPattern(b);CheckSource(b);
        const auto revision=request.readModelRevision();
        auto generator=Generator(b);
        NativeProbeSample sample;sample.time=time;sample.effectiveModelRevision=revision;
        Require(generator->Output.GetRows()==1 && generator->Output.GetCols()==1 &&
            Detail::Finite(generator->Output(0,0)),"invalid_native_stimulus_sample");
        sample.stimulus=generator->Output(0,0);
        for(int i=0;i<generator->OutputPulseTimes.GetCols();++i)
        {
            const double emission=generator->OutputPulseTimes(0,i);
            Require(Detail::Finite(emission) && !Detail::After(emission,time),"invalid_native_emission_time");
            if(emission>=end-request.specification.end && (!lastEmission || emission>*lastEmission))
            {
                const auto& ids=request.specification.expectedStimulusIds;
                const auto id=emitted<ids.size()?ids[emitted]:"unexpected_native_emission";
                recorder->RecordStimulus(id,emission);sample.newStimuli.push_back({id,emission});
                ++emitted;lastEmission=emission;
            }
        }
        std::vector<double> values;
        for(const auto& soma:b.somas)
        {
            Require(soma && soma->SumPotential.GetRows()==1 && soma->SumPotential.GetCols()==1,
                "unsupported_native_soma_dimensions");
            values.push_back(soma->SumPotential(0,0));
        }
        recorder->Observe(time,values,revision);
        const auto sampleSink=request.onSample;
        if(sampleSink)
        {sample.potentials=std::move(values);sampleSink(sample);}
        // An explicit callback cancellation/reset already owns the outcome.
        if(controlGeneration!=enteredGeneration || state!=NativeProbeStatus::Running)return;
        // A callback can change an inherited policy on the final sample too.
        // Diagnose it before closing a successful observation, retaining the
        // recorder and unrestricted revision reader for partial diagnostics.
        CheckLiveGraph(b);
        if(!Detail::After(end,time))Finish(time,"window_closed",NativeProbeStatus::Completed);
    }
    catch(const std::exception& error){if(controlGeneration==enteredGeneration && state==NativeProbeStatus::Running)Failure(time,error.what());}
    catch(...){if(controlGeneration==enteredGeneration && state==NativeProbeStatus::Running)Failure(time,"native_observation_exception");}
}

void NativeProbeExecutor::StopSource()
{
    if(!SameLiveRoots())return;
    physical->dataset->StateGeneration=0;
    auto generator=physical->dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    if(generator && generatorLife.IsAlive()){generator->Frequency=0.;generator->Reset();}
}
void NativeProbeExecutor::Restore()
{
    StopSource();
    for(auto& saved:savedInputs)
        if(SameLiveRoots() && generatorLife.IsAlive() && saved.lifetime.IsAlive() &&
            physical->owner->GetComponentL(saved.path,true).Get()==saved.synapse.Get())
        {
            if(saved.source)saved.synapse->Input.SetPointer(0,saved.source);
            else saved.synapse->Input.DetachFrom();
        }
    savedInputs.clear();
    RestorePresentation();
    if(SameLiveRoots() && sourceSaved)
    {
        physical->dataset->Delay=oldDelay;
        physical->dataset->AdvanceSampleAfterBurst=oldAdvance;
    }
    sourceSaved=false;
}
void NativeProbeExecutor::Finish(double time,const std::string& reason,NativeProbeStatus status)
{
    NativeProbeResult completed;completed.status=status;completed.prepared=prepared;
    completed.requestedSpecification=request.specification;
    if(status!=NativeProbeStatus::Completed)completed.reasons.push_back(reason);
    try
    {
        if(recorder)completed.observation=recorder->Close(time,CanReadModel()?ReadRevision(true):"",reason);
    }
    catch(const std::exception& error){completed.reasons.push_back(error.what());completed.status=NativeProbeStatus::Rejected;}
    try
    {
        Restore();
        if(CanReadModel() && request.readModelRevision)
            completed.currentBaseRevision=ReadRevision(true);
        if(completed.currentBaseRevision.empty())
        {completed.reasons.push_back("native_base_revision_unavailable");completed.status=NativeProbeStatus::Rejected;}
        else if(completed.currentBaseRevision!=request.baseModelRevision)
        {completed.reasons.push_back("native_base_revision_changed");completed.status=NativeProbeStatus::Rejected;}
        if(physical && ownerLife.IsAlive())
            NmsdkTools::RequireNativeOperationsUnchanged(*physical->owner,operationSequence);
    }
    catch(const std::exception& error){completed.reasons.push_back(error.what());completed.status=NativeProbeStatus::Rejected;}
    completed.requiresFreshVerification=completed.status!=NativeProbeStatus::Completed ||
        (completed.observation && std::find(completed.observation->reasons.begin(),completed.observation->reasons.end(),
            "model_revision_changed")!=completed.observation->reasons.end());
    if(completed.observation && (completed.status!=NativeProbeStatus::Completed || !completed.reasons.empty()))
    {
        completed.observation->valid=false;
        completed.observation->reasons.insert(completed.observation->reasons.end(),completed.reasons.begin(),completed.reasons.end());
    }
    state=completed.status;result=std::move(completed);recorder.reset();
    if(!presentationSaved){physical.reset();watched.clear();}
}
void NativeProbeExecutor::Failure(double time,const std::string& reason)
{ Finish(time,reason,NativeProbeStatus::Rejected); }
std::string NativeProbeExecutor::ReadRevision(bool full) const
{return full && request.readFullModelRevision?request.readFullModelRevision():request.readModelRevision();}
void NativeProbeExecutor::Cancel(const std::string& reason)
{
    if(state==NativeProbeStatus::Queued || state==NativeProbeStatus::Running)
        Finish(lastTime,reason,NativeProbeStatus::Cancelled);
}
void NativeProbeExecutor::ResetControl()
{
    ++controlGeneration;
    Cancel("learner_reset");Restore();physical.reset();recorder.reset();result.reset();prepared.reset();
    request=NativeProbeRequest{};seenTrials.clear();state=NativeProbeStatus::Idle;
}
std::optional<NativeProbeResult> NativeProbeExecutor::TakeResult()
{ auto value=std::move(result);result.reset();return value; }
const char* NativeProbeStatusName(NativeProbeStatus status)
{
    switch(status)
    {
    case NativeProbeStatus::Idle:return "idle";case NativeProbeStatus::Queued:return "queued";
    case NativeProbeStatus::Running:return "running";case NativeProbeStatus::Completed:return "completed";
    case NativeProbeStatus::Rejected:return "rejected";case NativeProbeStatus::Cancelled:return "cancelled";
    }
    return "unknown";
}
}
