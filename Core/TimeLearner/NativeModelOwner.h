#pragma once
#include "NativeModelBuilder.h"
#include "NativeTrainingBindings.h"
#include "../NPulseSynapseCommon.h"
#include <cmath>

namespace NMSDK::TimeLearner {

template<class Owner> NativeEditSpec NativeOwnerEditSpec(Owner& owner,const std::optional<NativeModelSpec>& declaration,
    const std::vector<InputParameters>& requested,double configuredFloor,bool branch=false)
{
    if(declaration)return NativeModelEditPolicy(*declaration,requested);
    const auto actual=owner.ReadNativeParameters();
    auto policy=MakeNativeEditSpec(owner.NormalizationMode.GetData()==0?Normalization::SynapseCount:Normalization::TipResistance,
        owner.MaxDendriteLength.GetData(),actual,owner.EnableNextSegmentInhibition.GetData(),owner.EnableSegExcInh.GetData(),
        owner.SegExcInhDelta.GetData(),owner.SegExcInhAlpha.GetData(),owner.MaxSynapseToMembraneResistanceRatio.GetData(),
        configuredFloor,owner.StructureBuildMode.GetData()==0);
    if(actual.size()!=requested.size())throw std::invalid_argument("native_edit_declaration_dimension_mismatch");
    // Capture actual effective ownership once at adoption (including legacy
    // clipping). A fixed Branch NextSeg cannot inherit the tip-Rs dependency.
    // When delta==1 MakeNativeEditSpec emits only the winning SegEI rule.
    auto neuron=owner.template GetComponentL<NPulseNeuron>("Neuron",true);
    for(auto& rule:policy.inhibition)
    {
        const auto i=rule.inputIndex;
        const auto path="Dendrite"+std::to_string(branch?1:i+1)+"_"+
            std::to_string(actual.at(i).length+rule.offset)+".InhSynapse1";
        auto synapse=neuron?neuron->template GetComponentL<NPulseSynapseCommon>(path,true):RDK::UEPtr<NPulseSynapseCommon>{};
        if(!synapse)throw std::invalid_argument("missing_native_inhibitory_attachment");
        rule.resistance=synapse->Resistance.GetData();
        const bool fixed=branch && rule.offset==1 &&
            !(owner.EnableSegExcInh.GetData() && owner.SegExcInhDelta.GetData()==1);
        rule.resistancePolicy=fixed?NativeInhibitionResistancePolicy::Fixed:NativeInhibitionResistancePolicy::FollowInputRatio;
        if(!fixed)
        {
            rule.inputResistanceRatio=rule.resistance/actual.at(i).resistance;
            if(!std::isfinite(rule.inputResistanceRatio) || rule.inputResistanceRatio<=0.)
                throw std::invalid_argument("invalid_native_inhibition_resistance_policy");
            rule.resistance=rule.inputResistanceRatio*requested.at(i).resistance;
        }
    }
    return policy;
}
template<class Owner> void CheckNativeOwnerOverrides(const Owner& owner)
{
    if(owner.OverrideMembraneCapacity.GetData()!=0. || owner.OverrideExcMembraneResistance.GetData()!=0. ||
       owner.OverrideInhMembraneResistance.GetData()!=0. || owner.OverrideExcSynapseResistance.GetData()!=0. ||
       owner.OverrideInhSynapseResistance.GetData()!=0.)
        throw std::invalid_argument("native_model_requires_images_instead_of_parent_overrides");
}

template<class Value> bool NativeOwnerValueEqual(const Value& a,const Value& b)
{
    if constexpr(requires{a.GetRows();a.GetCols();})return NativeTrainingPatternEqual(a,b);
    else return a==b;
}
template<class Property,class Value> void CheckNativeOwnerAssignment(const Property& property,const Value& expected)
{
    if((property.IsConnected() || property.UsesExternalDataSource()) && !NativeOwnerValueEqual(property.GetData(),expected))
        throw std::invalid_argument("native_model_owner_assignment_is_external:"+property.GetName());
}
template<class Property,class Value> void AssignNativeOwnerValue(Property& property,const Value& expected)
{
    CheckNativeOwnerAssignment(property,expected);
    if(property.IsConnected() || property.UsesExternalDataSource())return;
    if(!NativeOwnerValueEqual(property.GetData(),expected))property.SetDataDirect(expected);
}
// The editor proves preview/readback == requested before committing physical
// changes. Validate the same three owner fields before entering that editor.
template<class Owner,class Visitor> void VisitNativeParameterMirror(Owner& owner,
    const std::vector<InputParameters>& actual,Visitor visit)
{
    std::vector<int> positions,counts;std::vector<double> resistances;
    for(const auto& p:actual){positions.push_back(p.length);counts.push_back(p.synapses);resistances.push_back(p.resistance);}
    visit(owner.DendriteLength,positions);visit(owner.NumSynapse,counts);visit(owner.TipSynapseResistance,resistances);
}
template<class Owner> void CheckNativeParameterMirrorAssignments(const Owner& owner,const std::vector<InputParameters>& actual)
{VisitNativeParameterMirror(owner,actual,[](const auto& p,const auto& value){CheckNativeOwnerAssignment(p,value);});}
template<class Owner> void MirrorNativeParameters(Owner& owner,const std::vector<InputParameters>& actual)
{
    CheckNativeParameterMirrorAssignments(owner,actual);
    VisitNativeParameterMirror(owner,actual,[](auto& p,const auto& value){AssignNativeOwnerValue(p,value);});
}
// One field list validates the private preview and mirrors owner metadata.
// Equal read-only sources stay connected and never receive a write.
template<class Owner,class Visitor> void VisitNativeModelMirror(Owner& owner,const NativeModelSpec& s,
    const std::vector<InputParameters>& actual,const MDMatrix<double>& pattern,Visitor visit)
{
    visit(owner.NumInputDendrite,int(actual.size()));visit(owner.NeuronClassName,s.neuronClass);
    visit(owner.PulseGeneratorClassName,s.generatorClass);
    visit(owner.NormalizationMode,s.normalization==Normalization::SynapseCount?0:1);
    visit(owner.MaxDendriteLength,s.editPolicy.maximumCableLength);
    visit(owner.MaxSynapseToMembraneResistanceRatio,s.editPolicy.maximumResistanceRatio);
    VisitNativeParameterMirror(owner,actual,visit);visit(owner.InputPattern,pattern);
}
template<class Owner> void CheckNativeModelMirrorAssignments(const Owner& owner,const NativeModelSpec& s,
    const std::vector<InputParameters>& actual,const MDMatrix<double>& pattern)
{VisitNativeModelMirror(owner,s,actual,pattern,[](const auto& p,const auto& value){CheckNativeOwnerAssignment(p,value);});}
template<class Owner> void MirrorNativeModel(Owner& owner,const NativeModelSpec& s,const std::vector<InputParameters>& actual,
    const MDMatrix<double>& pattern)
{
    CheckNativeModelMirrorAssignments(owner,s,actual,pattern);
    VisitNativeModelMirror(owner,s,actual,pattern,[](auto& p,const auto& value){AssignNativeOwnerValue(p,value);});
}

template<class Owner> NativeModelBuildResult ValidateNativeOwner(Owner& owner,const NativeModelSpec& s)
{
    CheckNativeOwnerOverrides(owner);
    if(owner.NumInputDendrite.GetData()!=int(s.inputs.size()) || owner.NeuronClassName.GetData()!=s.neuronClass ||
       owner.PulseGeneratorClassName.GetData()!=s.generatorClass ||
       owner.NormalizationMode.GetData()!=(s.normalization==Normalization::SynapseCount?0:1) ||
       owner.MaxDendriteLength.GetData()!=s.editPolicy.maximumCableLength ||
       owner.MaxSynapseToMembraneResistanceRatio.GetData()!=s.editPolicy.maximumResistanceRatio)
        throw std::invalid_argument("native_model_owner_declaration_mismatch");
    auto actual=InspectNativeLearnerModel(owner,s,owner.DendriteLength.GetData());
    if(actual.status!=NativeModelBuildStatus::Adopted)throw std::invalid_argument(actual.reason);
    const auto dataset=owner.template GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    if(!NativeTrainingPatternEqual(owner.InputPattern.GetData(),dataset->MatrixData.GetData()))
        throw std::invalid_argument("native_model_owner_target_mismatch");
    if(owner.NumSynapse.size()!=actual.effective.size() || owner.TipSynapseResistance.size()!=actual.effective.size())
        throw std::invalid_argument("native_model_owner_parameter_dimension_mismatch");
    for(std::size_t i=0;i<actual.effective.size();++i)
        if(owner.NumSynapse[i]!=actual.effective[i].synapses || owner.TipSynapseResistance[i]!=actual.effective[i].resistance)
            throw std::invalid_argument("native_model_owner_parameter_readback_mismatch");
    return actual;
}
// Shared construction/adoption boundary. It never calls learner Build/Init or
// Calculate. The component wrapper marks itself unready for native lifecycle.
template<class Owner> NativeModelBuildResult InitializeNativeOwnedModel(Owner& owner,NativeModelSpec s,bool branch,bool adopt,
    bool& owned,std::optional<NativeModelSpec>& declaration,NativeProbeExecutor& probe,NativeTrainingService& service,
    std::string& failure)
{
    NativeModelBuildResult result;
    if(NativeTrainingIsActive(service) || probe.Status()==NativeProbeStatus::Queued || probe.Status()==NativeProbeStatus::Running)
        throw std::logic_error("native_model_initialization_requires_idle_boundary");
    const bool wasOwned=owned;
    try
    {
        ValidateNativeModelSpec(s);CheckNativeOwnerOverrides(owner);
        if(s.branch!=branch)throw std::invalid_argument("native_model_learner_topology_mismatch");
        owned=true; // Suppress legacy AAddComponent dataset repair during commit.
        std::vector<int> positions;for(const auto& p:s.inputs)positions.push_back(p.attachment);
        result=adopt?InspectNativeLearnerModel(owner,s,positions):ConstructNativeLearnerModel(owner,s,true,
            [&owner](const auto& declaration,const auto& actual,const auto& pattern){CheckNativeModelMirrorAssignments(owner,declaration,actual,pattern);});
        if(result.status!=NativeModelBuildStatus::Constructed && result.status!=NativeModelBuildStatus::Adopted)
        {owned=wasOwned;if(result.modelMayHaveChanged){owned=true;failure=result.reason;service.FailConfiguration(result.reason);}return result;}
        const auto dataset=owner.template GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
        CheckNativeModelMirrorAssignments(owner,s,result.effective,dataset->MatrixData.GetData());
        for(std::size_t i=0;i<s.inputs.size();++i)
        {
            if(adopt && (s.inputs[i].synapses!=result.effective[i].synapses ||
                (s.inputs[i].resistance && *s.inputs[i].resistance!=result.effective[i].resistance) ||
                s.initialIsi[i]!=dataset->MatrixData(int(i),0)))
                throw std::invalid_argument("native_adoption_declaration_does_not_match_actual_state");
            // Explicit baseline for inhibition scaling, not a target amplitude.
            s.inputs[i].resistance=result.effective[i].resistance;
        }
        declaration.emplace(std::move(s));MirrorNativeModel(owner,*declaration,result.effective,dataset->MatrixData.GetData());
        probe.ResetControl();service.InvalidateTarget();failure.clear();owner.IsNeedToTrain.SetDataDirect(false);
    }
    catch(const std::exception& e)
    {result.reason=e.what();result.status=result.modelMayHaveChanged?NativeModelBuildStatus::Failed:NativeModelBuildStatus::Rejected;
     owned=result.modelMayHaveChanged?true:wasOwned;if(result.modelMayHaveChanged){failure=result.reason;service.FailConfiguration(result.reason);}}
    return result;
}

// Install complete prepared children on a fresh owner, without constructing a
// substitute cold graph or importing another controller's history/certificate.
// The caller retains ownership of uncommitted children. After an escaped
// post-commit failure the fresh context must be discarded, as for native import.
template<class Owner> NativeModelBuildResult InstallNativePreparedChildren(Owner& owner,NativeModelSpec s,bool branch,
    RDK::UEPtr<NPulseNeuron> neuron,RDK::UEPtr<NDatasetMatrix> dataset,const std::vector<InputParameters>& expected,
    bool& owned,std::optional<NativeModelSpec>& declaration,NativeProbeExecutor& probe,NativeTrainingService& service,
    std::string& failure)
{
    NativeModelBuildResult result;bool committed=false;
    if(owned || declaration || owner.IsInit() || owner.ConfiguredModelInitialized.GetData() ||
        probe.Status()!=NativeProbeStatus::Idle || service.State()!=NativeTrainingState::Idle ||
        service.References() || service.Search() || service.Certificate() || !service.ObservedPackets().empty())
    {result.reason="prepared_model_requires_fresh_owner";return result;}
    try
    {
        ValidateNativeModelSpec(s);CheckNativeOwnerOverrides(owner);
        if(s.branch!=branch)throw std::invalid_argument("native_model_learner_topology_mismatch");
        if(!neuron || !dataset || neuron->GetOwner() || dataset->GetOwner())
            throw std::invalid_argument("prepared_model_requires_unowned_children");
        CheckNativeModelMirrorAssignments(owner,s,expected,dataset->MatrixData.GetData());
        owned=true; // Native import owns Dataset; suppress legacy AAdd repair.
        result=CommitNativeLearnerChildren(owner,s,expected,neuron,dataset);
        committed=result.modelMayHaveChanged;
        if(result.status!=NativeModelBuildStatus::Adopted)
        {
            owned=committed;
            if(committed){failure=result.reason;service.FailConfiguration(result.reason);}
            return result;
        }
        committed=true;
        result=InitializeNativeOwnedModel(owner,std::move(s),branch,true,owned,declaration,probe,service,failure);
        result.modelMayHaveChanged=true;
        if(result.status!=NativeModelBuildStatus::Adopted)
        {
            result.status=NativeModelBuildStatus::Failed;owned=true;failure=result.reason;service.FailConfiguration(result.reason);
        }
    }
    catch(const std::exception& error)
    {
        result.reason=error.what();result.modelMayHaveChanged=committed;
        result.status=committed?NativeModelBuildStatus::Failed:NativeModelBuildStatus::Rejected;
        if(committed){owned=true;failure=result.reason;service.FailConfiguration(result.reason);}
        else owned=false;
    }
    return result;
}
}
