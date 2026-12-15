#include "ConfiguredNativeTraining.h"
#include "CompositeTrainingDeclarations.h"
#include "CandidateWindowTrainingDeclarations.h"
#include "ModelIdentity.h"
#include "NativeTerminalPolicyJson.h"
#include "InputTraversalJson.h"
#include <QJsonArray>
#include <cmath>
#include <limits>
#include <set>

namespace NMSDK::TimeLearner {
namespace {
void Require(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
void Keys(const QJsonObject& o,std::initializer_list<const char*> names)
{
    Require(o.size()==int(names.size()),"native_configuration_field_set_mismatch");
    for(auto name:names)Require(o.contains(name),"missing_native_configuration_field");
}
void Keys(const QJsonObject& o,const std::set<QString>& names)
{
    Require(o.size()==int(names.size()),"native_configuration_field_set_mismatch");
    for(const auto& name:names)Require(o.contains(name),"missing_native_configuration_field");
}
QJsonObject EncodeCandidateWindowNativePolicy(const NativeCompositeTrainingPolicy& common,const CandidateWindowPolicy& window)
{
    Require(common.schemaVersion==2 && common.methodId==DeclaredWindowBasinResult::MethodId(),"candidate_window_native_policy2_required");
    ValidateCandidateWindowPolicyDeclaration(window,window.inputs.size(),common.contextPolicy.maximumSamples);
    auto result=EncodeNativeCompositeTrainingPolicy(common);result["candidate_window_policy"]=EncodeCandidateWindowPolicy(window);return result;
}
std::pair<NativeCompositeTrainingPolicy,CandidateWindowPolicy> DecodeCandidateWindowNativePolicy(const QJsonObject& object)
{
    Keys(object,{"schema_version","method_id","context_policy","geometry_policy","attempt_limits",
        "maximum_group_model_seconds","maximum_group_wall_seconds","maximum_total_primary_bytes","candidate_window_policy"});
    auto fields=object;fields.remove("candidate_window_policy");const auto common=DecodeNativeCompositeTrainingPolicy(fields);
    const auto window=DecodeCandidateWindowPolicy(object["candidate_window_policy"].toObject());
    Require(EncodeCandidateWindowNativePolicy(common,window)==object,"candidate_window_native_policy_roundtrip");return {common,window};
}
double Number(const QJsonValue& v)
{Require(v.isDouble() && std::isfinite(v.toDouble()),"invalid_native_configuration_number");return v.toDouble();}
QJsonValue Numeric(double value)
{Require(std::isfinite(value),"nonfinite_native_configuration_number");return value;}
std::size_t Count(const QJsonValue& v,std::size_t maximum=std::numeric_limits<std::size_t>::max())
{
    const auto d=Number(v);Require(d>=0. && d<=9007199254740991. && d<=double(maximum) && std::floor(d)==d,
        "invalid_native_configuration_integer");return std::size_t(d);
}
QJsonValue Integer(std::size_t value)
{Require(value<=9007199254740991ULL,"unrepresentable_native_configuration_integer");return double(value);}
int Int(const QJsonValue& v){return int(Count(v,std::numeric_limits<int>::max()));}
bool Boolean(const QJsonValue& v)
{Require(v.isBool(),"invalid_native_configuration_boolean");return v.toBool();}
std::string Text(const QJsonValue& v)
{Require(v.isString() && !v.toString().trimmed().isEmpty(),"invalid_native_configuration_string");return v.toString().toStdString();}
QJsonObject Object(const QJsonValue& v)
{Require(v.isObject(),"invalid_native_configuration_object");return v.toObject();}
QJsonArray Array(const QJsonValue& v)
{Require(v.isArray(),"invalid_native_configuration_array");return v.toArray();}
QString Norm(Normalization n)
{Require(n==Normalization::SynapseCount || n==Normalization::TipResistance,"invalid_native_configuration_normalization");return n==Normalization::SynapseCount?"N0":"N1";}
Normalization Norm(const QJsonValue& v)
{const auto n=Text(v);Require(n=="N0" || n=="N1","invalid_native_configuration_normalization");return n=="N0"?Normalization::SynapseCount:Normalization::TipResistance;}
QString Selection(PeakSelectionPolicy p)
{Require(p==PeakSelectionPolicy::IsolatedWindow || p==PeakSelectionPolicy::AssignedBurstWave,"invalid_native_configuration_selection");return p==PeakSelectionPolicy::IsolatedWindow?"isolated_window":"assigned_burst_wave";}

}
QJsonObject EncodeNativeModelSpec(const NativeModelSpec& s)
{
    ValidateNativeModelSpec(s);QJsonArray inputs,isi,allocation,inhibition;
    for(const auto& p:s.inputs)inputs.append(QJsonObject{{"attachment",p.attachment},{"synapses",p.synapses},
        {"resistance",p.resistance?Numeric(*p.resistance):QJsonValue(QJsonValue::Null)}});
    for(double v:s.initialIsi)isi.append(Numeric(v));for(int v:s.allocatedCableLengths)allocation.append(v);
    for(const auto& r:s.editPolicy.inhibition)
    {
        QJsonObject rule{{"input_index",Integer(r.inputIndex)},{"offset",r.offset},{"resistance",Numeric(r.resistance)}};
        if(s.schemaVersion==3)
        {
            const bool fixed=r.resistancePolicy==NativeInhibitionResistancePolicy::Fixed;
            rule["resistance_policy"]=fixed?"fixed":"follow_input_ratio";
            rule["input_resistance_ratio"]=fixed?QJsonValue(QJsonValue::Null):Numeric(r.inputResistanceRatio);
        }
        inhibition.append(rule);
    }
    QJsonObject result{{"schema_version",int(s.schemaVersion)},{"branch",s.branch},{"frequency_hz",double(s.frequencyHz)},
        {"neuron_class",QString::fromStdString(s.neuronClass)},{"dataset_class",QString::fromStdString(s.datasetClass)},
        {"generator_class",QString::fromStdString(s.generatorClass)},{"neuron_structure_mode",s.neuronStructureMode},
        {"normalization",Norm(s.normalization)},{"inputs",inputs},{"initial_isi",isi},{"allocated_cable_lengths",allocation},
        {"maximum_cable_length",s.editPolicy.maximumCableLength},{"preserve_allocated_cable",s.editPolicy.preserveAllocatedCable},
        {"maximum_resistance_ratio",Numeric(s.editPolicy.maximumResistanceRatio)},
        {"configured_minimum_resistance",Numeric(s.editPolicy.configuredMinimumResistance)},{"inhibition",inhibition},
        {"scale_inhibition_with_input",s.scaleInhibitionWithInput},{"allow_muted_input_baseline",s.allowMutedInputBaseline}};
    if(s.initialThreshold)result["initial_threshold"]=Numeric(*s.initialThreshold);
    else if(s.schemaVersion==3)result["initial_threshold"]=QJsonValue(QJsonValue::Null);
    return result;
}
NativeModelSpec DecodeNativeModelSpec(const QJsonObject& o)
{
    const auto version=Int(o["schema_version"]);
    Require(version==1 || version==2 || version==3,"unsupported_native_model_spec_schema");
    std::set<QString> keys{"schema_version","branch","frequency_hz","neuron_class","dataset_class","generator_class","neuron_structure_mode",
        "normalization","inputs","initial_isi","allocated_cable_lengths","maximum_cable_length","preserve_allocated_cable",
        "maximum_resistance_ratio","configured_minimum_resistance","inhibition","scale_inhibition_with_input","allow_muted_input_baseline"};
    if(version>=2){keys.insert("initial_threshold");}
    Keys(o,keys);
    NativeModelSpec s;s.schemaVersion=unsigned(version);
    if(version>=2 && !(version==3 && o["initial_threshold"].isNull()))s.initialThreshold=Number(o["initial_threshold"]);
    s.branch=Boolean(o["branch"]);s.frequencyHz=unsigned(Count(o["frequency_hz"],std::numeric_limits<unsigned>::max()));
    s.neuronClass=Text(o["neuron_class"]);s.datasetClass=Text(o["dataset_class"]);s.generatorClass=Text(o["generator_class"]);
    s.neuronStructureMode=Int(o["neuron_structure_mode"]);s.normalization=Norm(o["normalization"]);s.editPolicy.normalization=s.normalization;
    for(const auto& v:Array(o["inputs"]))
    {const auto p=Object(v);Keys(p,{"attachment","synapses","resistance"});s.inputs.push_back({Int(p["attachment"]),Int(p["synapses"]),
        p["resistance"].isNull()?std::nullopt:std::optional<double>(Number(p["resistance"]))});}
    for(const auto& v:Array(o["initial_isi"]))s.initialIsi.push_back(Number(v));
    for(const auto& v:Array(o["allocated_cable_lengths"]))s.allocatedCableLengths.push_back(Int(v));
    s.editPolicy.maximumCableLength=Int(o["maximum_cable_length"]);s.editPolicy.preserveAllocatedCable=Boolean(o["preserve_allocated_cable"]);
    s.editPolicy.maximumResistanceRatio=Number(o["maximum_resistance_ratio"]);s.editPolicy.configuredMinimumResistance=Number(o["configured_minimum_resistance"]);
    for(const auto& v:Array(o["inhibition"]))
    {
        const auto r=Object(v);std::set<QString> fields{"input_index","offset","resistance"};
        if(version==3){fields.insert("resistance_policy");fields.insert("input_resistance_ratio");}
        Keys(r,fields);
        NativeInhibitoryTarget rule{Count(r["input_index"]),Int(r["offset"]),Number(r["resistance"])};
        if(version==3)
        {
            const auto policy=Text(r["resistance_policy"]);
            Require(policy=="fixed" || policy=="follow_input_ratio","invalid_native_inhibition_resistance_policy");
            if(policy=="fixed")
            {Require(r["input_resistance_ratio"].isNull(),"fixed_native_inhibition_has_input_ratio");rule.resistancePolicy=NativeInhibitionResistancePolicy::Fixed;}
            else
            {rule.resistancePolicy=NativeInhibitionResistancePolicy::FollowInputRatio;rule.inputResistanceRatio=Number(r["input_resistance_ratio"]);}
        }
        s.editPolicy.inhibition.push_back(rule);
    }
    s.scaleInhibitionWithInput=Boolean(o["scale_inhibition_with_input"]);s.allowMutedInputBaseline=Boolean(o["allow_muted_input_baseline"]);
    ValidateNativeModelSpec(s);return s;
}
NativeTrainingPlan MakeConfiguredNativeTrainingPlan(const ConfiguredNativeTraining& c)
{
    Require(!c.candidateWindowPolicy || c.composite,"candidate_window_cold7_requires_native_policy2");
    ValidateInvalidMeasurementRecovery(c.search.invalidMeasurementRecovery,c.search.maximumInvalidObservations);
    Require(c.search.invalidMeasurementRecovery!=InvalidMeasurementRecovery::AdvanceRejectedCandidateWindow ||
        (c.candidateWindowPolicy && c.composite),"candidate_window_recovery_requires_candidate_window_contract");
    ValidateNativeModelSpec(c.model);const auto size=c.model.inputs.size();
    Require(ValidStimulusProfile(c.stimulusProfile) && c.stimulusProfile.generatorClass==c.model.generatorClass &&
        c.stimulusProfile.frequencyHz==c.model.frequencyHz,"invalid_configured_native_stimulus_profile");
    Require(!c.runId.empty() && !c.protocolRevision.empty() && !c.sampleId.empty() && c.windows.size()==size &&
        std::isfinite(c.duration) && c.duration>0. && std::isfinite(c.maximumSampleGap) && c.maximumSampleGap>=1./c.model.frequencyHz &&
        std::isfinite(c.minimumAmplitude) && c.minimumAmplitude>0. && c.maximumSamples>0 &&
        c.maximumReferenceProbes>=size && std::isfinite(c.maximumModelSeconds) && c.maximumModelSeconds>0. &&
        std::isfinite(c.maximumWallSeconds) && c.maximumWallSeconds>0.,"invalid_configured_native_training");
    Require(c.search.normalization==c.model.normalization && c.search.bounds.size()==size && c.search.maximumProbes &&
        c.search.maximumEdits && c.search.maximumCandidatesPerInput && c.search.maximumSweeps && c.search.resistanceSubdivisionDepth<=20,
        "invalid_configured_native_search");
    Require(c.search.n0CandidateRepeats>=1 && c.search.n0CandidateRepeats<=128 &&
        (c.search.normalization==Normalization::SynapseCount || c.search.n0CandidateRepeats==1),"invalid_n0_candidate_repeats");
    ValidateN0LengthProposalBudget(c.search);
    Require(c.search.initialModelRevision.empty() && c.search.initialModelEpoch==0,"configuration_is_not_controller_checkpoint");
    Require(std::isfinite(c.capacitanceMaximumRelativeChange) && c.capacitanceMaximumRelativeChange>=0. &&
        (c.recordCapacitanceHistory || c.capacitanceMaximumRelativeChange==0.),"invalid_configured_capacitance_history_policy");
    for(double value:{c.search.tolerances.amplitudeAbsolute,c.search.tolerances.amplitudeRelative,c.search.tolerances.sync})
        Require(std::isfinite(value) && value>=0.,"invalid_configured_native_tolerance");
    NativeTrainingPlan plan;plan.terminalSelection=c.terminalSelection;
    if(plan.terminalSelection)ValidateNativeTerminalSelectionPolicy(*plan.terminalSelection);
    auto& p=plan.protocol;p.schemaVersion=3;
    p.routing=c.model.branch?ProbeRouting::BranchSoloBurst:ProbeRouting::ClassicBurst;
    ValidateNativeInputTraversalConfiguration(c.search,p.routing);
    p.revision=c.protocolRevision;p.sampleId=c.sampleId;p.originStimulusId="pulse0";
    p.maximumSampleGap=c.maximumSampleGap;p.minimumAmplitude=c.minimumAmplitude;p.stimulusProfile=c.stimulusProfile;
    p.waveAssignment=WaveAssignmentPolicy::OrderedWholeBurst;p.peakSelection=c.peakSelection;Selection(c.peakSelection);
    QJsonArray pattern;for(double v:c.model.initialIsi)pattern.append(v);
    p.patternHash=NmsdkTools::CanonicalModelDataSha256(pattern).toStdString();
    auto& request=plan.probe;request.routing=p.routing;request.protocolRevision=p.revision;request.expectedInputIsi=c.model.initialIsi;
    auto& s=request.specification;s.schemaVersion=3;s.sampleId=p.sampleId;s.patternHash=p.patternHash;s.end=c.duration;
    s.maximumSampleGap=c.maximumSampleGap;s.minimumAmplitude=c.minimumAmplitude;s.maximumSamples=c.maximumSamples;
    s.recordSpikes=c.recordSpikes;s.waveAssignment=p.waveAssignment;s.peakSelection=p.peakSelection;s.stimulusProfile=p.stimulusProfile;
    double onset=0.;
    for(std::size_t i=0;i<size;++i)
    {
        const auto& b=c.search.bounds[i];const auto& input=c.model.inputs[i];
        Require(b.minimumLength>=1 && b.maximumLength>=b.minimumLength && b.maximumLength<=c.model.editPolicy.maximumCableLength &&
            b.minimumSynapses>=1 && b.maximumSynapses>=b.minimumSynapses && b.maximumSynapses<=128 &&
            std::isfinite(b.minimumResistance) && std::isfinite(b.maximumResistance) && b.minimumResistance>0. && b.maximumResistance>=b.minimumResistance &&
            input.attachment>=b.minimumLength && input.attachment<=b.maximumLength && input.synapses>=b.minimumSynapses && input.synapses<=b.maximumSynapses &&
            (!input.resistance || (*input.resistance>=b.minimumResistance && *input.resistance<=b.maximumResistance)),"invalid_configured_native_bounds");
        const auto [begin,end]=c.windows[i];onset+=c.model.initialIsi[i];
        Require(std::isfinite(begin) && std::isfinite(end) && begin>=0. && end>begin && end<=c.duration && onset<c.duration,
            "invalid_configured_native_window");
        const auto id="input"+std::to_string(i),event="pulse"+std::to_string(i);
        p.inputs.push_back({id,event});p.stimulusIds.push_back(event);s.expectedStimulusIds.push_back(event);
        plan.inputWindows.push_back({id,c.model.branch?0u:i,begin,end,event});
    }
    if(c.search.capacitanceSearch)
    {
        Require(c.recordCapacitanceHistory && c.search.capacitanceSearch->minimumScale>=1.-c.capacitanceMaximumRelativeChange &&
            c.search.capacitanceSearch->maximumScale<=1.+c.capacitanceMaximumRelativeChange,
            "configured_capacitance_search_requires_compatible_recorded_C0");
        ValidateCapacitanceSearchPolicy(c.search,p.routing);
    }
    if(c.composite) {
        const auto& policy=*c.composite;
        Require(c.search.invalidMeasurementRecovery==InvalidMeasurementRecovery::RetrySameCandidate ||
            (c.candidateWindowPolicy && c.search.invalidMeasurementRecovery==InvalidMeasurementRecovery::AdvanceRejectedCandidateWindow),
            "composite_recovery_policy_not_implemented");
        Require(!c.recordSpikes && c.peakSelection==PeakSelectionPolicy::IsolatedWindow &&
            c.stimulusProfile.generatorClass=="NPulseGeneratorTransit" && c.stimulusProfile.amplitude>0. &&
            c.stimulusProfile.pulseLength>=1./c.stimulusProfile.frequencyHz && c.stimulusProfile.frequencyDeviation==0. &&
            !c.stimulusProfile.useTransitSignal && !c.stimulusProfile.usePatternOutput,
            "unsupported_composite_native_source_or_selection");
        if(c.candidateWindowPolicy) {
            Require(policy.schemaVersion==2,"candidate_window_cold7_requires_native_policy2");
            Require(size>=2,"candidate_window_multi_input_method_requires_at_least_two_inputs");
            p.schemaVersion=5;p.waveAssignment=WaveAssignmentPolicy::WindowOnly;s.waveAssignment=p.waveAssignment;
            CandidateWindowMeasurementContract contract;contract.methodId=policy.methodId;
            contract.contextPolicy=policy.contextPolicy;contract.geometryPolicy=policy.geometryPolicy;
            contract.candidateWindowPolicy=*c.candidateWindowPolicy;
            for(const auto& w:c.windows)contract.referenceInputWindows.push_back({w.first,w.second});
            p.candidateWindowMeasurement=contract;ValidateCandidateWindowMeasurementContract(p);
        } else {
            p.schemaVersion=4;p.waveAssignment=WaveAssignmentPolicy::WindowOnly;s.waveAssignment=p.waveAssignment;
            CompositeMeasurementContract contract;contract.schemaVersion=policy.schemaVersion;contract.methodId=policy.methodId;
            contract.contextPolicy=policy.contextPolicy;contract.geometryPolicy=policy.geometryPolicy;
            for(const auto& w:c.windows)contract.inputWindows.push_back({w.first,w.second});
            p.compositeMeasurement=contract;ValidateCompositeMeasurementContract(p);
        }
        for(auto value:{policy.maximumGroups,policy.maximumNativeProbes,policy.maximumTotalSamples,policy.maximumTotalPrimaryBytes})
            Require(value>0 && value<=9007199254740991ULL,"invalid_composite_attempt_limit");
        Require(policy.maximumNativeProbes>=size+2 && policy.maximumTotalSamples>=policy.contextPolicy.maximumTotalSamples &&
            c.maximumSamples<=policy.contextPolicy.maximumSamples && std::isfinite(policy.maximumGroupModelSeconds) &&
            policy.maximumGroupModelSeconds>0. && policy.maximumGroupModelSeconds<=c.maximumModelSeconds &&
            std::isfinite(policy.maximumGroupWallSeconds) && policy.maximumGroupWallSeconds>0. &&
            policy.maximumGroupWallSeconds<=c.maximumWallSeconds,"invalid_composite_group_or_attempt_budget");
        plan.composite=policy;
    }
    ValidateVerificationProtocol(p);ValidateInputTraversalConfiguration(p,c.search);
    if(auto grid=ParseSampleTiming(p.revision,c.stimulusProfile.frequencyHz,p.maximumSampleGap))
        grid->CheckTolerance(c.search.tolerances.sync);
    plan.search=c.search;plan.search.runId=c.runId;
    plan.maximumReferenceProbes=c.maximumReferenceProbes;plan.maximumInvalidReferenceProbes=c.maximumInvalidReferenceProbes;
    plan.maximumModelSeconds=c.maximumModelSeconds;plan.maximumWallSeconds=c.maximumWallSeconds;
    plan.recordCapacitanceHistory=c.recordCapacitanceHistory;return plan;
}
QJsonObject EncodeCapacitanceSearchPolicy(const CapacitanceSearchPolicy& policy)
{
    ValidateCapacitanceSearchPolicy(policy);
    return {{"enumeration","round_robin_absolute_C0_v1"},{"minimum_scale",Numeric(policy.minimumScale)},
        {"maximum_scale",Numeric(policy.maximumScale)},{"subdivision_depth",double(policy.subdivisionDepth)},
        {"maximum_contexts",Integer(policy.maximumContexts)},{"maximum_membranes",Integer(policy.maximumMembranes)},
        {"maximum_cursor_elements",Integer(policy.maximumCursorElements)}};
}
CapacitanceSearchPolicy DecodeCapacitanceSearchPolicy(const QJsonObject& object)
{
    Keys(object,{"enumeration","minimum_scale","maximum_scale","subdivision_depth","maximum_contexts", "maximum_membranes","maximum_cursor_elements"});
    Require(Text(object["enumeration"])=="round_robin_absolute_C0_v1","unsupported_capacitance_enumeration");
    CapacitanceSearchPolicy policy{Number(object["minimum_scale"]),Number(object["maximum_scale"]),
        unsigned(Count(object["subdivision_depth"],20)),Count(object["maximum_contexts"],4096),
        Count(object["maximum_membranes"]),Count(object["maximum_cursor_elements"])};
    ValidateCapacitanceSearchPolicy(policy);return policy;
}
QJsonObject EncodeConfiguredNativeTraining(const ConfiguredNativeTraining& c)
{
    ValidateNativeInputTraversalConfiguration(c.search);
    MakeConfiguredNativeTrainingPlan(c);
    if(c.terminalSelection) {
        auto base=c;base.terminalSelection.reset();auto result=EncodeConfiguredNativeTraining(base);
        const QJsonValue baseSchema=result.value("schema_version");
        Require(baseSchema.toInt()>=1 && baseSchema.toInt()<=8,"terminal_configuration_base_schema");
        // base_schema_version belongs to existing composite/recovery envelopes.
        // Keep it unchanged and use a separate outer-envelope discriminator.
        result["terminal_base_schema_version"]=baseSchema;result["schema_version"]=9;
        result["terminal_selection"]=EncodeNativeTerminalSelectionPolicy(*c.terminalSelection);return result;
    }
    if(c.candidateWindowPolicy) {
        auto base=c;base.composite.reset();base.candidateWindowPolicy.reset();
        base.search.invalidMeasurementRecovery=InvalidMeasurementRecovery::RetrySameCandidate;
        auto result=EncodeConfiguredNativeTraining(base);
        // Own the value before inserting another key into this same object.
        // QJsonValueRef stores an index that insertion may shift.
        const QJsonValue baseSchema=result.value("schema_version");
        Require(baseSchema.toInt()>=1 && baseSchema.toInt()<=4,"candidate_window_base_schema_unsupported");
        result["base_schema_version"]=baseSchema;result["schema_version"]=7;
        result["composite_measurement"]=EncodeCandidateWindowNativePolicy(*c.composite,*c.candidateWindowPolicy);
        if(c.search.invalidMeasurementRecovery==InvalidMeasurementRecovery::AdvanceRejectedCandidateWindow) {
            result["schema_version"]=8;result["invalid_measurement_recovery"]="advance_rejected_candidate_window";
        }
        return result;
    }
    if(c.composite) {
        auto base=c;base.composite.reset();auto result=EncodeConfiguredNativeTraining(base);
        // A mutable operator[] yields an index-based QJsonValueRef. Inserting
        // base_schema_version can shift that index before proxy assignment.
        const QJsonValue baseSchema=result.value("schema_version");
        Require(baseSchema.toInt()>=1 && baseSchema.toInt()<=4,"composite_base_schema_unsupported");
        result["base_schema_version"]=baseSchema;result["schema_version"]=6;
        result["composite_measurement"]=EncodeNativeCompositeTrainingPolicy(*c.composite);return result;
    }
    QJsonArray windows,bounds;
    for(auto [begin,end]:c.windows)windows.append(QJsonObject{{"begin",Numeric(begin)},{"end",Numeric(end)}});
    for(const auto& b:c.search.bounds)bounds.append(QJsonObject{{"minimum_length",b.minimumLength},{"maximum_length",b.maximumLength},
        {"minimum_synapses",b.minimumSynapses},{"maximum_synapses",b.maximumSynapses},{"minimum_resistance",Numeric(b.minimumResistance)},
        {"maximum_resistance",Numeric(b.maximumResistance)}});
    const auto& source=c.stimulusProfile;
    QJsonObject result{{"kind","timelearner_native_cold_configuration"},{"schema_version",1},{"model",EncodeNativeModelSpec(c.model)},
        {"stimulus_profile",QJsonObject{{"generator_class",QString::fromStdString(source.generatorClass)},
            {"amplitude",Numeric(source.amplitude)},{"pulse_length",Numeric(source.pulseLength)},{"frequency_hz",Numeric(source.frequencyHz)},
            {"frequency_deviation",Numeric(source.frequencyDeviation)},{"use_transit_signal",source.useTransitSignal},{"use_pattern_output",source.usePatternOutput}}},
        {"run_id",QString::fromStdString(c.runId)},{"protocol_revision",QString::fromStdString(c.protocolRevision)},{"sample_id",QString::fromStdString(c.sampleId)},
        {"duration",Numeric(c.duration)},{"maximum_sample_gap",Numeric(c.maximumSampleGap)},{"minimum_amplitude",Numeric(c.minimumAmplitude)},
        {"maximum_samples",Integer(c.maximumSamples)},{"record_spikes",c.recordSpikes},{"peak_selection",Selection(c.peakSelection)},{"windows",windows},
        {"search",QJsonObject{{"maximum_probes",Integer(c.search.maximumProbes)},{"maximum_edits",Integer(c.search.maximumEdits)},
            {"maximum_candidates_per_input",Integer(c.search.maximumCandidatesPerInput)},{"maximum_sweeps",Integer(c.search.maximumSweeps)},
            {"maximum_invalid_observations",Integer(c.search.maximumInvalidObservations)},{"resistance_subdivision_depth",double(c.search.resistanceSubdivisionDepth)},
            {"bounds",bounds},{"tolerances",QJsonObject{{"amplitude_absolute",Numeric(c.search.tolerances.amplitudeAbsolute)},
                {"amplitude_relative",Numeric(c.search.tolerances.amplitudeRelative)},{"sync",Numeric(c.search.tolerances.sync)}}}}},
        {"maximum_reference_probes",Integer(c.maximumReferenceProbes)},{"maximum_invalid_reference_probes",Integer(c.maximumInvalidReferenceProbes)},
        {"maximum_model_seconds",Numeric(c.maximumModelSeconds)},{"maximum_wall_seconds",Numeric(c.maximumWallSeconds)}};
    if(c.search.maximumN0LengthProposals)
    {
        auto search=result["search"].toObject();
        search["maximum_n0_length_proposals"]=Integer(c.search.maximumN0LengthProposals);
        result["search"]=search;
    }
    {
        auto search=result["search"].toObject();AppendInputTraversalDeclaration(search,c.search);result["search"]=search;
    }
    if(c.search.n0CandidateRepeats!=1)
    {
        result["schema_version"]=2;
        auto search=result["search"].toObject();search["n0_candidate_repeats"]=Integer(c.search.n0CandidateRepeats);
        result["search"]=search;
    }
    if(c.recordCapacitanceHistory)
    {
        result["schema_version"]=3;
        auto search=result["search"].toObject();search["n0_candidate_repeats"]=Integer(c.search.n0CandidateRepeats);
        result["search"]=search;
        result["capacitance_history"]=QJsonObject{{"record",true},{"maximum_relative_change",Numeric(c.capacitanceMaximumRelativeChange)}};
    }
    if(c.search.capacitanceSearch)
    {
        result["schema_version"]=4;
        result["capacitance_search"]=EncodeCapacitanceSearchPolicy(*c.search.capacitanceSearch);
    }
    if(c.search.invalidMeasurementRecovery==InvalidMeasurementRecovery::AdvanceUnassignedBurst)
    {
        // An orthogonal envelope retains the exact established repeat/C codec.
        // Missing envelope means the historical retry policy, never opt-in.
        const auto baseSchema=result.value("schema_version");
        result["base_schema_version"]=baseSchema;
        result["schema_version"]=5;
        result["invalid_measurement_recovery"]="advance_unassigned_burst";
    }
    return result;
}
ConfiguredNativeTraining DecodeConfiguredNativeTraining(const QJsonObject& o)
{
    const int schema=Int(o["schema_version"]);auto fields=o;
    if(schema==9) {
        const int base=Int(o.value("terminal_base_schema_version"));
        Require(base>=1 && base<=8,"terminal_configuration_base_schema");
        const auto policy=DecodeNativeTerminalSelectionPolicy(Object(o.value("terminal_selection")));
        fields.remove("terminal_base_schema_version");fields.remove("terminal_selection");fields["schema_version"]=base;
        auto c=DecodeConfiguredNativeTraining(fields);Require(!c.terminalSelection,"recursive_terminal_configuration");
        c.terminalSelection=policy;MakeConfiguredNativeTrainingPlan(c);return c;
    }
    if(schema==8) {
        Require(Text(o["invalid_measurement_recovery"])=="advance_rejected_candidate_window",
            "unsupported_candidate_window_recovery_envelope");
        fields.remove("invalid_measurement_recovery");fields["schema_version"]=7;
        auto c=DecodeConfiguredNativeTraining(fields);
        c.search.invalidMeasurementRecovery=InvalidMeasurementRecovery::AdvanceRejectedCandidateWindow;
        MakeConfiguredNativeTrainingPlan(c);return c;
    }
    if(schema==7) {
        const int base=Int(o["base_schema_version"]);Require(base>=1 && base<=4,"candidate_window_base_schema_unsupported");
        fields.remove("base_schema_version");fields.remove("composite_measurement");fields["schema_version"]=base;
        auto c=DecodeConfiguredNativeTraining(fields);const auto policy=DecodeCandidateWindowNativePolicy(Object(o["composite_measurement"]));
        c.composite=policy.first;c.candidateWindowPolicy=policy.second;MakeConfiguredNativeTrainingPlan(c);return c;
    }
    if(schema==6) {
        const int base=Int(o["base_schema_version"]);Require(base>=1 && base<=4,"composite_base_schema_unsupported");
        fields.remove("base_schema_version");fields.remove("composite_measurement");fields["schema_version"]=base;
        auto c=DecodeConfiguredNativeTraining(fields);c.composite=DecodeNativeCompositeTrainingPolicy(Object(o["composite_measurement"]));
        MakeConfiguredNativeTrainingPlan(c);return c;
    }
    if(schema==5)
    {
        const int base=Int(o["base_schema_version"]);
        Require(base>=1 && base<=4 &&
            Text(o["invalid_measurement_recovery"])=="advance_unassigned_burst",
            "unsupported_native_candidate_recovery_envelope");
        // Re-enter only a strictly older flat codec. Unknown fields and all
        // original validation still run there; nested envelopes are forbidden.
        fields.remove("base_schema_version");fields.remove("invalid_measurement_recovery");
        fields["schema_version"]=base;
        auto c=DecodeConfiguredNativeTraining(fields);
        c.search.invalidMeasurementRecovery=InvalidMeasurementRecovery::AdvanceUnassignedBurst;
        MakeConfiguredNativeTrainingPlan(c);return c;
    }
    if(schema==3 || schema==4)fields.remove("capacitance_history");
    if(schema==4)fields.remove("capacitance_search");
    Keys(fields,{"kind","schema_version","model","stimulus_profile","run_id","protocol_revision","sample_id","duration","maximum_sample_gap","minimum_amplitude",
        "maximum_samples","record_spikes","peak_selection","windows","search","maximum_reference_probes","maximum_invalid_reference_probes",
        "maximum_model_seconds","maximum_wall_seconds"});
    Require(Text(o["kind"])=="timelearner_native_cold_configuration" && (schema==1 || schema==2 || schema==3 || schema==4),"unsupported_native_configuration_schema");
    ConfiguredNativeTraining c;c.model=DecodeNativeModelSpec(Object(o["model"]));c.runId=Text(o["run_id"]);
    if(schema==3 || schema==4)
    {
        const auto history=Object(o["capacitance_history"]);Keys(history,{"record","maximum_relative_change"});
        Require(Boolean(history["record"]),"configured_capacitance_history_requires_recording");
        c.recordCapacitanceHistory=true;c.capacitanceMaximumRelativeChange=Number(history["maximum_relative_change"]);
    }
    if(schema==4)c.search.capacitanceSearch=DecodeCapacitanceSearchPolicy(Object(o["capacitance_search"]));
    const auto source=Object(o["stimulus_profile"]);Keys(source,{"generator_class","amplitude","pulse_length","frequency_hz",
        "frequency_deviation","use_transit_signal","use_pattern_output"});
    c.stimulusProfile={Text(source["generator_class"]),Number(source["amplitude"]),Number(source["pulse_length"]),Number(source["frequency_hz"]),
        Number(source["frequency_deviation"]),Boolean(source["use_transit_signal"]),Boolean(source["use_pattern_output"])};
    c.protocolRevision=Text(o["protocol_revision"]);c.sampleId=Text(o["sample_id"]);c.duration=Number(o["duration"]);
    c.maximumSampleGap=Number(o["maximum_sample_gap"]);c.minimumAmplitude=Number(o["minimum_amplitude"]);
    c.maximumSamples=Count(o["maximum_samples"]);c.recordSpikes=Boolean(o["record_spikes"]);
    const auto selection=Text(o["peak_selection"]);Require(selection=="isolated_window" || selection=="assigned_burst_wave","invalid_native_configuration_selection");
    c.peakSelection=selection=="isolated_window"?PeakSelectionPolicy::IsolatedWindow:PeakSelectionPolicy::AssignedBurstWave;
    for(const auto& v:Array(o["windows"]))
    {const auto w=Object(v);Keys(w,{"begin","end"});c.windows.emplace_back(Number(w["begin"]),Number(w["end"]));}
    auto s=Object(o["search"]);
    TakeInputTraversalDeclaration(s,c.search);
    if(s.contains("maximum_n0_length_proposals"))
    {
        c.search.maximumN0LengthProposals=Count(s["maximum_n0_length_proposals"]);
        Require(c.search.maximumN0LengthProposals>0,"zero_n0_length_proposal_budget_must_be_omitted");
        s.remove("maximum_n0_length_proposals");
    }
    if(schema==2 || schema==3 || schema==4)
    {
        c.search.n0CandidateRepeats=Count(s["n0_candidate_repeats"],128);
        Require(schema>=3 || (c.search.n0CandidateRepeats>=2 && c.model.normalization==Normalization::SynapseCount),"invalid_n0_candidate_repeats");
        s.remove("n0_candidate_repeats");
    }
    Keys(s,{"maximum_probes","maximum_edits","maximum_candidates_per_input","maximum_sweeps",
        "maximum_invalid_observations","resistance_subdivision_depth","bounds","tolerances"});
    c.search.normalization=c.model.normalization;c.search.runId=c.runId;
    c.search.maximumProbes=Count(s["maximum_probes"]);c.search.maximumEdits=Count(s["maximum_edits"]);
    c.search.maximumCandidatesPerInput=Count(s["maximum_candidates_per_input"]);c.search.maximumSweeps=Count(s["maximum_sweeps"]);
    c.search.maximumInvalidObservations=Count(s["maximum_invalid_observations"]);c.search.resistanceSubdivisionDepth=unsigned(Count(s["resistance_subdivision_depth"],20));
    const auto t=Object(s["tolerances"]);Keys(t,{"amplitude_absolute","amplitude_relative","sync"});
    c.search.tolerances={Number(t["amplitude_absolute"]),Number(t["amplitude_relative"]),Number(t["sync"])};
    for(const auto& v:Array(s["bounds"]))
    {const auto b=Object(v);Keys(b,{"minimum_length","maximum_length","minimum_synapses","maximum_synapses","minimum_resistance","maximum_resistance"});
     c.search.bounds.push_back({Int(b["minimum_length"]),Int(b["maximum_length"]),Int(b["minimum_synapses"]),Int(b["maximum_synapses"]),Number(b["minimum_resistance"]),Number(b["maximum_resistance"])});}
    c.maximumReferenceProbes=Count(o["maximum_reference_probes"]);c.maximumInvalidReferenceProbes=Count(o["maximum_invalid_reference_probes"]);
    c.maximumModelSeconds=Number(o["maximum_model_seconds"]);c.maximumWallSeconds=Number(o["maximum_wall_seconds"]);
    MakeConfiguredNativeTrainingPlan(c);return c;
}
ConfiguredNativeTraining ParseConfiguredNativeTraining(const std::string& text)
{return DecodeConfiguredNativeTraining(ParseStrictNativeJsonObject(text));}
ConfiguredNativeTraining CaptureCompositeInitialConfiguration(const NativeModelSpec& declaration,const NativeTrainingPlan& plan,
    const std::vector<InputParameters>& actual,double capacitanceMaximumRelativeChange) {
    Require(bool(plan.composite) && plan.protocol.schemaVersion==4 && actual.size()==declaration.inputs.size(),"invalid_composite_initial_declaration");
    ConfiguredNativeTraining c;c.model=declaration;for(std::size_t i=0;i<actual.size();++i)
        c.model.inputs[i]={actual[i].length,actual[i].synapses,actual[i].resistance};
    c.stimulusProfile=*plan.protocol.stimulusProfile;c.runId=plan.search.runId;c.protocolRevision=plan.protocol.revision;c.sampleId=plan.protocol.sampleId;
    c.duration=plan.probe.specification.end;c.maximumSampleGap=plan.protocol.maximumSampleGap;c.minimumAmplitude=plan.protocol.minimumAmplitude;
    c.maximumSamples=plan.probe.specification.maximumSamples;c.recordSpikes=plan.probe.specification.recordSpikes;c.peakSelection=plan.protocol.peakSelection;
    for(const auto& w:plan.inputWindows)c.windows.emplace_back(w.begin,w.end);c.search=plan.search;c.search.initialModelRevision.clear();c.search.initialModelEpoch=0;
    c.maximumReferenceProbes=plan.maximumReferenceProbes;c.maximumInvalidReferenceProbes=plan.maximumInvalidReferenceProbes;
    c.maximumModelSeconds=plan.maximumModelSeconds;c.maximumWallSeconds=plan.maximumWallSeconds;c.recordCapacitanceHistory=plan.recordCapacitanceHistory;
    c.capacitanceMaximumRelativeChange=c.recordCapacitanceHistory?capacitanceMaximumRelativeChange:0.;c.composite=plan.composite;
    c.terminalSelection=plan.terminalSelection;
    MakeConfiguredNativeTrainingPlan(c);return c;
}
ConfiguredNativeTraining CaptureCandidateWindowInitialConfiguration(const NativeModelSpec& declaration,const NativeTrainingPlan& plan,
    const std::vector<InputParameters>& actual,double capacitanceMaximumRelativeChange) {
    ValidateVerificationProtocol(plan.protocol);ValidateCandidateWindowMeasurementContract(plan.protocol);
    Require(plan.composite && plan.composite->schemaVersion==2 && actual.size()==declaration.inputs.size(),"invalid_candidate_window_initial_declaration");
    const auto& method=*plan.protocol.candidateWindowMeasurement;
    Require(plan.composite->methodId==method.methodId && plan.composite->contextPolicy==method.contextPolicy &&
        plan.composite->geometryPolicy==method.geometryPolicy,"candidate_window_initial_policy_mismatch");
    Require(plan.inputWindows.size()==plan.protocol.inputs.size(),"candidate_window_initial_window_mapping");
    for(std::size_t i=0;i<plan.protocol.inputs.size();++i) {
        const auto& window=plan.inputWindows[i];const auto& reference=method.referenceInputWindows[i];
        Require(window.inputId==plan.protocol.inputs[i].id && window.stimulusId==plan.protocol.inputs[i].stimulusId &&
            window.channel==(plan.protocol.routing==ProbeRouting::ClassicBurst?i:0u) &&
            window.begin==reference.beginOffset && window.end==reference.endOffset,"candidate_window_initial_window_mapping");
    }
    ConfiguredNativeTraining c;c.model=declaration;for(std::size_t i=0;i<actual.size();++i)
        c.model.inputs[i]={actual[i].length,actual[i].synapses,actual[i].resistance};
    c.stimulusProfile=*plan.protocol.stimulusProfile;c.runId=plan.search.runId;c.protocolRevision=plan.protocol.revision;c.sampleId=plan.protocol.sampleId;
    c.duration=plan.probe.specification.end;c.maximumSampleGap=plan.protocol.maximumSampleGap;c.minimumAmplitude=plan.protocol.minimumAmplitude;
    c.maximumSamples=plan.probe.specification.maximumSamples;c.recordSpikes=plan.probe.specification.recordSpikes;c.peakSelection=plan.protocol.peakSelection;
    for(const auto& w:method.referenceInputWindows)c.windows.emplace_back(w.beginOffset,w.endOffset);
    c.search=plan.search;c.search.initialModelRevision.clear();c.search.initialModelEpoch=0;
    c.maximumReferenceProbes=plan.maximumReferenceProbes;c.maximumInvalidReferenceProbes=plan.maximumInvalidReferenceProbes;
    c.maximumModelSeconds=plan.maximumModelSeconds;c.maximumWallSeconds=plan.maximumWallSeconds;c.recordCapacitanceHistory=plan.recordCapacitanceHistory;
    c.capacitanceMaximumRelativeChange=c.recordCapacitanceHistory?capacitanceMaximumRelativeChange:0.;
    c.composite=plan.composite;c.candidateWindowPolicy=method.candidateWindowPolicy;c.terminalSelection=plan.terminalSelection;
    const auto reconstructed=MakeConfiguredNativeTrainingPlan(c);
    // Cold7 declares canonical input/stimulus IDs, origin and source pattern.
    // A valid low-level protocol can use other values, but this configuration
    // format must reject them instead of silently normalizing their meaning.
    Require(reconstructed.protocol==plan.protocol && reconstructed.inputWindows.size()==plan.inputWindows.size(),
        "candidate_window_initial_protocol_not_representable");
    for(std::size_t i=0;i<plan.inputWindows.size();++i) {
        const auto& expected=plan.inputWindows[i];const auto& actualWindow=reconstructed.inputWindows[i];
        Require(actualWindow.inputId==expected.inputId && actualWindow.channel==expected.channel &&
            actualWindow.begin==expected.begin && actualWindow.end==expected.end && actualWindow.stimulusId==expected.stimulusId,
            "candidate_window_initial_protocol_not_representable");
    }
    return c;
}

}
