#include "NativeModelBuilder.h"
#include "NPulseChannel.h"
#include "ModelIdentity.h"
#include "ModelArchive.h"
#include "NativeThresholdSupport.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Require(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
bool Positive(double value){return std::isfinite(value) && value>0.;}
std::string Path(bool branch,std::size_t input,int position)
{return "Dendrite"+std::to_string(branch?1u:input+1)+"_"+std::to_string(position);}
void Tree(UEPtr<UContainer> node,unsigned frequency)
{
    Require(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"native_model_not_uniform_ready_initialized");
    std::vector<NameT> names;node->GetComponentsList(names);
    for(const auto& name:names)Tree(node->GetComponent(name,true),frequency);
}
void OwnerRate(UNet& owner,unsigned frequency)
{
    Require(owner.GetStorage() && owner.GetEnvironment() && frequency>0,"missing_native_model_context");
    for(UEPtr<UContainer> node(&owner);node;node=node->GetOwner())
        Require(node->GetTimeStep()==frequency,"native_model_owner_frequency_mismatch");
}
std::vector<int> Allocation(const NativeModelSpec& s)
{
    std::vector<int> required(s.branch?1:s.inputs.size(),1);
    for(std::size_t i=0;i<s.inputs.size();++i)required[s.branch?0:i]=std::max(required[s.branch?0:i],s.inputs[i].attachment);
    for(const auto& rule:s.editPolicy.inhibition)
    {
        const long long position=static_cast<long long>(s.inputs.at(rule.inputIndex).attachment)+rule.offset;
        Require(position<=s.editPolicy.maximumCableLength,"native_model_missing_inhibition_headroom");
        required[s.branch?0:rule.inputIndex]=std::max(required[s.branch?0:rule.inputIndex],int(position));
    }
    if(!s.allocatedCableLengths.empty())
    {
        Require(s.allocatedCableLengths.size()==required.size(),"native_model_allocation_dimension_mismatch");
        for(std::size_t i=0;i<required.size();++i)Require(s.allocatedCableLengths[i]>=required[i] &&
            s.allocatedCableLengths[i]<=s.editPolicy.maximumCableLength,"native_model_allocation_outside_bounds");
        required=s.allocatedCableLengths;
    }
    if(s.neuronStructureMode==1)
    {
        const int maximum=*std::max_element(required.begin(),required.end());
        if(!s.allocatedCableLengths.empty())for(int value:required)Require(value==maximum,"native_scalar_allocation_is_not_uniform");
        std::fill(required.begin(),required.end(),maximum);
    }
    return required;
}
template<class T> UEPtr<T> Take(UNet& owner,const std::string& name,unsigned frequency)
{
    Require(!name.empty() && owner.GetStorage()->CheckClass(name),"missing_native_model_image");
    auto object=dynamic_pointer_cast<UContainer>(owner.GetStorage()->TakeObject(name));
    auto typed=dynamic_pointer_cast<T>(object);
    if(!typed){if(object)owner.GetStorage()->ReturnObject(object);throw std::invalid_argument("wrong_native_model_image_type");}
    typed->SetEnvironment(owner.GetEnvironment());typed->UnInit();typed->SetGlobalTimeStep(frequency);return typed;
}
void Connect(NPulseSynapseCommon& synapse,NPulseGeneratorTransit& source)
{
    const auto sources=synapse.Input.GetDataSources();
    Require(sources.empty() || (sources.size()==1 && sources.front()==&source.Output),"native_initial_bank_has_foreign_stimulus");
    if(sources.empty()){int slot=0;source.Connect(&synapse,"Output","Input",slot,true);}
    const auto actual=synapse.Input.GetDataSources();
    Require(actual.size()==1 && actual.front()==&source.Output,"native_initial_stimulus_not_connected");
}
struct NewObjects {
    UNet& owner;UEPtr<NPulseNeuron> neuron;UEPtr<NDatasetMatrix> dataset;
    bool neuronAttached=false,datasetAttached=false,released=false;
    ~NewObjects()
    {
        if(released)return;
        if(neuron)neuron->BreakLinks();if(dataset)dataset->BreakLinks();
        if(neuronAttached)owner.DelComponent("Neuron",true);else if(neuron)owner.GetStorage()->ReturnObject(neuron);
        if(datasetAttached)owner.DelComponent("DatasetMatrix",true);else if(dataset)owner.GetStorage()->ReturnObject(dataset);
    }
};
NativeProbeBindings Bindings(UNet& owner,const NativeModelSpec& s)
{
    NativeProbeBindings b;b.owner=&owner;b.branch=s.branch;b.inputCount=int(s.inputs.size());
    b.neuron=owner.GetComponentL<NPulseNeuron>("Neuron",true);b.dataset=owner.GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    return b;
}
bool Within(UContainer* node,UContainer* root)
{for(auto p=node;p;p=p->GetOwner().Get())if(p==root)return true;return false;}
void Collect(UEPtr<UContainer> root,std::vector<UEPtr<UContainer>>& nodes)
{if(!root)return;nodes.push_back(root);std::vector<NameT> names;root->GetComponentsList(names);for(const auto& n:names)Collect(root->GetComponent(n,true),nodes);}
void CheckReplacement(UNet& owner)
{
    auto oldNeuron=owner.GetComponent("Neuron",true),oldDataset=owner.GetComponent("DatasetMatrix",true);
    Require(!oldNeuron || dynamic_cast<NPulseNeuron*>(oldNeuron.Get()),"occupied_native_model_slot_wrong_type");
    Require(!oldDataset || dynamic_cast<NDatasetMatrix*>(oldDataset.Get()),"occupied_native_model_slot_wrong_type");
    const auto inside=[&](UContainer* node){return Within(node,oldNeuron.Get()) || Within(node,oldDataset.Get());};
    std::vector<UEPtr<UContainer>> old;Collect(oldNeuron,old);Collect(oldDataset,old);
    std::set<const UIProperty*> outputs;
    for(const auto& node:old)for(const auto& [name,entry]:node->GetPropertiesList())
        if(auto output=dynamic_cast<UIPropertyOutput*>(entry.Property.Get()))
        {
            outputs.insert(output);
            for(std::size_t i=0;i<output->GetNumConnectors();++i)
            {auto input=output->GetConnectorProperty(int(i));Require(!input || inside(input->GetOwner()),"native_cold_replace_has_external_listener");}
            if(auto item=dynamic_cast<UItem*>(node.Get()))for(int i=0;i<item->GetNumAConnectors(name);++i)
            {auto consumer=item->GetAConnectorByIndex(name,i);Require(!consumer || inside(consumer.Get()),"native_cold_replace_has_external_listener");}
        }
    UEPtr<UContainer> root(&owner);while(root->GetOwner())root=root->GetOwner();
    if(outputs.empty())return;
    std::vector<UEPtr<UContainer>> all;Collect(root,all);
    for(const auto& node:all)if(!inside(node.Get()))for(const auto& [name,entry]:node->GetPropertiesList())
        if(auto input=dynamic_cast<UIPropertyInput*>(entry.Property.Get()))
        {
            if(!input->IsConnected() && !input->UsesExternalDataSource())continue;
            Require(input->CanInspectDataSources(),"uninspectable_native_replacement_listener");
            for(auto source:input->GetDataSources())Require(!outputs.count(source),"native_cold_replace_has_external_listener");
        }
}
}
bool ValidNativeTarget(const MDMatrix<double>& pattern,std::size_t inputs)
{
    if(!inputs || pattern.GetRows()!=int(inputs) || pattern.GetCols()!=1)return false;
    double total=0.;for(std::size_t i=0;i<inputs;++i)
    {const auto value=pattern(int(i),0);if(!std::isfinite(value) || value<0. || !std::isfinite(total+=value))return false;}
    return true;
}
void AssignNativeTarget(NDatasetMatrix& dataset,const MDMatrix<double>& pattern)
{
    Require(ValidNativeTarget(pattern,std::size_t(dataset.MaxSpikesPerFeature.GetData())),"invalid_native_target_pattern");
    Require(dataset.NumSamples.GetData()==1 && dataset.NumFeatures.GetData()==1,"native_target_dataset_dimension_mismatch");
    dataset.MatrixData=pattern;dataset.Build();dataset.Init();
    Require(dataset.MatrixData.GetData().GetRows()==pattern.GetRows() && dataset.MatrixData.GetData().GetCols()==1,
        "native_target_readback_dimension_mismatch");
    for(int i=0;i<pattern.GetRows();++i)Require(dataset.MatrixData(i,0)==pattern(i,0),"native_target_readback_mismatch");
}
void ValidateNativeModelSpec(const NativeModelSpec& s)
{
    Require((s.schemaVersion==1 || s.schemaVersion==2 || s.schemaVersion==3) &&
        (s.schemaVersion==3 || (s.schemaVersion==2)==bool(s.initialThreshold)) &&
        (!s.initialThreshold || std::isfinite(*s.initialThreshold)) &&
        s.frequencyHz>0 && !s.neuronClass.empty() && !s.datasetClass.empty() && !s.generatorClass.empty() &&
        !s.inputs.empty() && s.inputs.size()<=std::size_t(std::numeric_limits<int>::max()) &&
        s.initialIsi.size()==s.inputs.size(),"invalid_native_model_specification");
    Require(s.neuronStructureMode>=0 && s.neuronStructureMode<=2 &&
        (s.normalization==Normalization::SynapseCount || s.normalization==Normalization::TipResistance) &&
        s.editPolicy.normalization==s.normalization && s.editPolicy.maximumCableLength>=1,"invalid_native_model_policy");
    Require(!s.allowMutedInputBaseline || s.branch,"muted_native_baseline_requires_branch");
    Require(s.neuronStructureMode!=0 || s.allocatedCableLengths.empty(),"explicit_native_allocation_belongs_to_image");
    Require(std::isfinite(s.editPolicy.maximumResistanceRatio) && s.editPolicy.maximumResistanceRatio>=1. &&
        std::isfinite(s.editPolicy.configuredMinimumResistance) && s.editPolicy.configuredMinimumResistance>=0.,"invalid_native_model_resistance_policy");
    double total=0.;std::map<int,const NativeInitialInput*> shared;
    for(std::size_t i=0;i<s.inputs.size();++i)
    {
        const auto& p=s.inputs[i];Require(p.attachment>=1 && p.attachment<=s.editPolicy.maximumCableLength &&
            p.synapses>=1 && p.synapses<=128 && (!p.resistance || Positive(*p.resistance)) &&
            (s.normalization!=Normalization::TipResistance || p.synapses==1),"invalid_native_initial_input");
        Require(std::isfinite(s.initialIsi[i]) && s.initialIsi[i]>=0. && std::isfinite(total+=s.initialIsi[i]),"invalid_native_initial_isi");
        if(s.branch)
        {
            Require(!i || s.inputs[i-1].attachment>=p.attachment,"invalid_native_branch_order");
            auto [found,inserted]=shared.emplace(p.attachment,&p);
            Require(inserted || (found->second->synapses==p.synapses && found->second->resistance==p.resistance),"incompatible_native_initial_shared_bank");
        }
    }
    for(const auto& rule:s.editPolicy.inhibition)
    {
        Require(rule.inputIndex<s.inputs.size() && rule.offset>0 && Positive(rule.resistance),"invalid_native_initial_inhibition");
        using Policy=NativeInhibitionResistancePolicy;
        Require(s.schemaVersion<3?
            (rule.resistancePolicy==Policy::LegacyGlobal && rule.inputResistanceRatio==0.):
            ((rule.resistancePolicy==Policy::Fixed && rule.inputResistanceRatio==0.) ||
             (rule.resistancePolicy==Policy::FollowInputRatio && Positive(rule.inputResistanceRatio))),
            "invalid_native_inhibition_resistance_policy");
    }
    Allocation(s);
}
static NativeModelBuildResult InspectBuiltModel(UNet* owner,const NativeModelSpec& s,const std::vector<int>& attachments,
                                               NativeProbeBindings b)
{
    NativeModelBuildResult r;
    try
    {
        ValidateNativeModelSpec(s);if(owner)OwnerRate(*owner,s.frequencyHz);
        Require(b.neuron && b.dataset,"missing_native_model_children");
        Require(b.neuron->GetCompClassName()==s.neuronClass && b.dataset->GetCompClassName()==s.datasetClass,"native_model_class_mismatch");
        Require(!b.neuron->UseElementDefaults.GetData(),"native_model_requires_storage_owned_physics");
        Require(b.neuron->StructureBuildMode.GetData()==s.neuronStructureMode &&
            b.neuron->NumSomaMembraneParts.GetData()==(s.branch?1:int(s.inputs.size())),"native_model_topology_mismatch");
        Tree(b.neuron,s.frequencyHz);Tree(b.dataset,s.frequencyHz);
        const int somas=s.branch?1:int(s.inputs.size());
        auto allocation=b.neuron->NumDendriteMembranePartsVec.GetData();
        if(s.neuronStructureMode==1)allocation.assign(somas,b.neuron->NumDendriteMembraneParts.GetData());
        if(s.neuronStructureMode!=0)Require(allocation.size()==std::size_t(somas),"native_model_cable_allocation_dimension_mismatch");
        for(int i=0;i<somas;++i)
        {
            Require(bool(b.neuron->GetComponentL<NPulseMembrane>("Soma"+std::to_string(i+1),true)),"missing_native_model_soma");
            if(s.neuronStructureMode!=0)
            {
                Require(allocation[i]>=1,"invalid_native_model_cable_allocation");
                for(int k=1;k<=allocation[i];++k)
                    Require(bool(b.neuron->GetComponentL<NPulseMembrane>(Path(s.branch,std::size_t(i),k),true)),"missing_native_model_cable_segment");
            }
        }
        auto source=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Require(source && source->GetCompClassName()==s.generatorClass,"native_model_generator_class_mismatch");
        Require(b.dataset->Generators.size()==1 && b.dataset->Generators[0]==source.Get(),"native_model_generator_cache_mismatch");
        Require(Positive(source->Amplitude.GetData()) && Positive(source->PulseLength.GetData()) &&
            source->PulseLength.GetData()>=1./s.frequencyHz && !source->UseTransitSignal.GetData() &&
            !source->UsePatternOutput.GetData() && source->FrequencyDeviation.GetData()==0.,"native_model_unsupported_generator_profile");
        Require(b.dataset->NumSamples.GetData()==1 && b.dataset->NumFeatures.GetData()==1 &&
            b.dataset->Iteration.GetData()==0 &&
            b.dataset->MaxSpikesPerFeature.GetData()==int(s.inputs.size()) &&
            ValidNativeTarget(b.dataset->MatrixData.GetData(),s.inputs.size()),"native_model_dataset_mismatch");
        r.effective=ReadNativeInputParameters(b,attachments);
        for(std::size_t i=0;i<attachments.size();++i)
        {
            Require(attachments[i]>=1 && attachments[i]<=s.editPolicy.maximumCableLength &&
                (!s.branch || !i || attachments[i-1]>=attachments[i]),"native_model_attachment_mismatch");
            auto membrane=b.neuron->GetComponentL<NPulseMembrane>(Path(s.branch,i,attachments[i]),true);
            std::optional<bool> bankConnected;
            for(int k=1;k<=r.effective[i].synapses;++k)
            {
                auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
                const auto inputs=synapse->Input.GetDataSources();
                const bool connected=inputs.size()==1 && inputs.front()==&source->Output;
                Require(connected || (s.allowMutedInputBaseline && inputs.empty()),"native_model_input_binding_mismatch");
                Require(!bankConnected || *bankConnected==connected,"native_model_partially_connected_input_bank");bankConnected=connected;
            }
        }
        // This read-only check is shared by Solo and frozen Recognition.
        // Recognition explicitly preserves source inhibition even when its
        // conversion changes excitation Rs; do not apply a Solo edit here.
        // Construction/editor validate the actual requested inhibitory values;
        // import separately verifies the complete archived physical identity.
        for(const auto& rule:s.editPolicy.inhibition)
        {
            const long long position=static_cast<long long>(attachments.at(rule.inputIndex))+rule.offset;
            Require(position<=s.editPolicy.maximumCableLength,"native_inhibition_attachment_outside_bounds");
            auto synapse=b.neuron->GetComponentL<NPulseSynapseCommon>(Path(s.branch,rule.inputIndex,int(position))+".InhSynapse1",true);
            Require(bool(synapse),"missing_native_inhibitory_attachment");const auto inputs=synapse->Input.GetDataSources();
            Require((inputs.size()==1 && inputs.front()==&source->Output) ||
                (s.allowMutedInputBaseline && inputs.empty()),"native_model_inhibition_binding_mismatch");
        }
        const auto identity=NmsdkTools::IdentifyModel(b.neuron,{{&source->Output,"burst"}});
        Require(identity["valid"].toBool(),"invalid_native_built_model_identity");
        r.modelRevision=identity["sha256"].toString().toStdString();r.status=NativeModelBuildStatus::Adopted;
    }
    catch(const std::exception& e){r.reason=e.what();}
    return r;
}
NativeModelBuildResult InspectNativeLearnerModel(UNet& owner,const NativeModelSpec& s,const std::vector<int>& attachments)
{return InspectBuiltModel(&owner,s,attachments,Bindings(owner,s));}
NativeModelBuildResult InspectNativePreparedChildren(const NativeModelSpec& s,UEPtr<NPulseNeuron> neuron,
    UEPtr<NDatasetMatrix> dataset,const std::vector<int>& attachments)
{
    NativeProbeBindings bindings;bindings.neuron=neuron;bindings.dataset=dataset;
    bindings.branch=s.branch;bindings.inputCount=int(s.inputs.size());
    return InspectBuiltModel(nullptr,s,attachments,bindings);
}
NativeModelBuildResult ReconstructNativeLearnerNeuron(UNet& owner,const NmsdkTools::ModelBoundarySources& sources)
{
    NativeModelBuildResult result;UEPtr<NPulseNeuron> original,candidate;
    std::vector<NameT> order;owner.GetComponentsList(order);bool detached=false,committed=false;
    QJsonObject identity;
    const auto restoreOrder=[&] {
        for(std::size_t i=0;i<order.size();++i)
        {
            std::vector<NameT> now;owner.GetComponentsList(now);const auto at=std::find(now.begin(),now.end(),order[i]);
            Require(at!=now.end(),"reconstruction_owner_member_lost");
            const int offset=int(i)-int(at-now.begin());
            if(offset)Require(owner.ChangeComponentPosition(order[i],offset),"reconstruction_order_restore_failed");
        }
    };
    try
    {
        Require(owner.GetStorage() && owner.GetEnvironment(),"missing_reconstruction_context");
        original=owner.GetComponentL<NPulseNeuron>("Neuron",true);Require(bool(original),"missing_reconstruction_neuron");
        CheckReplacement(owner);
        identity=NmsdkTools::IdentifyModel(original,sources);
        candidate=dynamic_pointer_cast<NPulseNeuron>(NmsdkTools::ClonePhysicalGraphForEdit(original,sources));
        Require(bool(candidate) && !candidate->GetOwner(),"invalid_reconstruction_candidate");
        Require(NmsdkTools::IdentifyModel(candidate,sources)==identity,"reconstruction_preview_changed_model");
        // Keep the original object alive until attachment and full readback pass.
        detached=true;owner.DelComponent("Neuron",false);
        UEPtr<UContainer> child=candidate;Require(owner.AddComponent(child)!=ForbiddenId,"reconstruction_attach_failed");
        restoreOrder();
        Require(candidate->IsReady() && candidate->IsInit() &&
            NmsdkTools::IdentifyModel(candidate,sources)==identity,"reconstruction_attachment_changed_model");
        committed=true;result.status=NativeModelBuildStatus::Adopted;
        result.modelRevision=identity.value("sha256").toString().toStdString();result.modelMayHaveChanged=true;
        original->BreakLinks();owner.GetStorage()->ReturnObject(original);original=0;return result;
    }
    catch(const std::exception& error)
    {
        result.reason=error.what();result.status=committed?NativeModelBuildStatus::Failed:NativeModelBuildStatus::Rejected;
        result.modelMayHaveChanged=committed;
        if(detached && !committed)try
        {
            if(candidate && candidate->GetOwner().Get()==&owner)owner.DelComponent("Neuron",false);
            if(original && !original->GetOwner())
            {UEPtr<UContainer> child=original;Require(owner.AddComponent(child)!=ForbiddenId,"reconstruction_rollback_attach_failed");}
            restoreOrder();
            Require(original && NmsdkTools::IdentifyModel(original,sources)==identity,"reconstruction_rollback_changed_model");
        }
        catch(...){result.status=NativeModelBuildStatus::Failed;result.modelMayHaveChanged=true;result.reason+=";reconstruction_rollback_failed";}
        if(candidate && !candidate->GetOwner())
        {candidate->BreakLinks();owner.GetStorage()->ReturnObject(candidate);}
        return result;
    }
}
std::unique_ptr<NativeLearnerGraphCheckpoint> NativeLearnerGraphCheckpoint::Capture(UNet& owner)
{
    Require(owner.GetStorage() && owner.GetEnvironment(),"missing_boundary_checkpoint_context");
    auto neuron=owner.GetComponentL<NPulseNeuron>("Neuron",true);
    auto dataset=owner.GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    Require(neuron && dataset,"missing_boundary_checkpoint_children");
    auto source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Require(bool(source),"missing_boundary_checkpoint_generator");
    CheckReplacement(owner);Tree(neuron,owner.GetTimeStep());Tree(dataset,owner.GetTimeStep());
    auto result=std::unique_ptr<NativeLearnerGraphCheckpoint>(new NativeLearnerGraphCheckpoint);
    result->capturedOwner=&owner;result->capturedStorage=owner.GetStorage().Get();
    result->capturedEnvironment=owner.GetEnvironment().Get();result->frequency=owner.GetTimeStep();
    result->ownerLifecycle=owner.ObserveLifecycle();
    owner.GetComponentsList(result->order);
    result->neuronSnapshot=NmsdkTools::ExportPhysicalGraphForEdit(neuron,{{&source->Output,"burst"}});
    result->datasetSnapshot=NmsdkTools::ExportDatasetSnapshot(dataset);
    return result;
}
std::size_t NativeLearnerGraphCheckpoint::EncodedBytes() const
{
    return std::size_t(QJsonDocument(neuronSnapshot).toJson(QJsonDocument::Compact).size())+
        std::size_t(QJsonDocument(datasetSnapshot).toJson(QJsonDocument::Compact).size());
}
NativeModelBuildResult NativeLearnerGraphCheckpoint::Restore(UNet& owner,const std::function<void()>& beforeCommit) const
{
    NativeModelBuildResult result;
    UEPtr<NPulseNeuron> neuron,oldNeuron;UEPtr<NDatasetMatrix> dataset,oldDataset;
    std::vector<NameT> previousOrder;owner.GetComponentsList(previousOrder);
    bool detached=false,committed=false;
    const auto restoreOrder=[&](const std::vector<NameT>& expected) {
        for(std::size_t i=0;i<expected.size();++i)
        {
            std::vector<NameT> now;owner.GetComponentsList(now);
            const auto found=std::find(now.begin(),now.end(),expected[i]);
            Require(found!=now.end(),"boundary_checkpoint_owner_member_lost");
            const auto offset=int(i)-int(found-now.begin());
            if(offset)Require(owner.ChangeComponentPosition(expected[i],offset),"boundary_checkpoint_order_restore_failed");
        }
    };
    try
    {
        Require(&owner==capturedOwner && owner.GetStorage().Get()==capturedStorage &&
            owner.GetEnvironment().Get()==capturedEnvironment && owner.GetTimeStep()==frequency,
            "boundary_checkpoint_context_changed");
        Require(ownerLifecycle.IsCurrent(),"boundary_checkpoint_owner_lifecycle_changed");
        auto previousSet=previousOrder,originalSet=order;
        std::sort(previousSet.begin(),previousSet.end());std::sort(originalSet.begin(),originalSet.end());
        Require(previousSet==originalSet,"boundary_checkpoint_owner_members_changed");
        CheckReplacement(owner);
        oldNeuron=owner.GetComponentL<NPulseNeuron>("Neuron",true);
        oldDataset=owner.GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
        Require(oldNeuron && oldDataset,"missing_boundary_checkpoint_current_children");
        // Both previews are private and fully initialized before touching the
        // live graph. The saved input ports bind to the NEW Dataset source.
        dataset=dynamic_pointer_cast<NDatasetMatrix>(NmsdkTools::ImportDatasetSnapshot(
            datasetSnapshot,owner.GetStorage(),owner.GetEnvironment()));
        auto source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Require(bool(source),"missing_boundary_checkpoint_restored_generator");
        const NmsdkTools::ModelBoundarySources ports{{&source->Output,"burst"}};
        neuron=dynamic_pointer_cast<NPulseNeuron>(NmsdkTools::ImportPhysicalGraphForEdit(
            neuronSnapshot,owner.GetStorage(),owner.GetEnvironment(),ports));
        Tree(neuron,frequency);Tree(dataset,frequency);
        // The caller can revalidate a separately granted terminal transaction
        // AFTER private construction and BEFORE the first live mutation.
        if(beforeCommit)beforeCommit();
        // Do not release old objects until BOTH attachments and readbacks pass.
        detached=true;owner.DelComponent("Neuron",false);owner.DelComponent("DatasetMatrix",false);
        UEPtr<UContainer> child=dataset;Require(owner.AddComponent(child)!=ForbiddenId,"boundary_checkpoint_dataset_attach_failed");
        child=neuron;Require(owner.AddComponent(child)!=ForbiddenId,"boundary_checkpoint_neuron_attach_failed");
        restoreOrder(order);
        Require(NmsdkTools::IdentifyModel(neuron,ports)==neuronSnapshot["identity"].toObject() &&
            NmsdkTools::IdentifyModel(dataset)==datasetSnapshot["identity"].toObject(),
            "boundary_checkpoint_attachment_changed_model");
        Tree(neuron,frequency);Tree(dataset,frequency);
        committed=true;result.status=NativeModelBuildStatus::Adopted;result.modelMayHaveChanged=true;
        result.modelRevision=neuronSnapshot["identity"].toObject()["sha256"].toString().toStdString();
        oldNeuron->BreakLinks();oldDataset->BreakLinks();
        owner.GetStorage()->ReturnObject(oldNeuron);owner.GetStorage()->ReturnObject(oldDataset);
        return result;
    }
    catch(const std::exception& error)
    {
        result.status=committed?NativeModelBuildStatus::Failed:NativeModelBuildStatus::Rejected;
        result.reason=error.what();result.modelMayHaveChanged=committed;
        if(detached && !committed)try
        {
            if(neuron && neuron->GetOwner().Get()==&owner)owner.DelComponent("Neuron",false);
            if(dataset && dataset->GetOwner().Get()==&owner)owner.DelComponent("DatasetMatrix",false);
            if(oldDataset && !oldDataset->GetOwner())
            {UEPtr<UContainer> child=oldDataset;Require(owner.AddComponent(child)!=ForbiddenId,"boundary_checkpoint_rollback_dataset_failed");}
            if(oldNeuron && !oldNeuron->GetOwner())
            {UEPtr<UContainer> child=oldNeuron;Require(owner.AddComponent(child)!=ForbiddenId,"boundary_checkpoint_rollback_neuron_failed");}
            restoreOrder(previousOrder);
        }
        catch(...){result.status=NativeModelBuildStatus::Failed;result.modelMayHaveChanged=true;result.reason+=";boundary_checkpoint_rollback_failed";}
        if(neuron && !neuron->GetOwner()){neuron->BreakLinks();owner.GetStorage()->ReturnObject(neuron);}
        if(dataset && !dataset->GetOwner()){dataset->BreakLinks();owner.GetStorage()->ReturnObject(dataset);}
        return result;
    }
}
NativeModelBuildResult CommitNativeLearnerChildren(UNet& owner,const NativeModelSpec& s,
    const std::vector<InputParameters>& expected,UEPtr<NPulseNeuron> neuron,UEPtr<NDatasetMatrix> dataset)
{
    NativeModelBuildResult result;UEPtr<UContainer> oldNeuron,oldDataset;bool detached=false,committed=false;
    std::vector<NameT> order;owner.GetComponentsList(order);
    const auto restoreOrder=[&] {
        for(std::size_t i=0;i<order.size();++i)
        {
            std::vector<NameT> now;owner.GetComponentsList(now);const auto at=std::find(now.begin(),now.end(),order[i]);
            Require(at!=now.end(),"import_owner_member_lost");const int offset=int(i)-int(at-now.begin());
            if(offset)Require(owner.ChangeComponentPosition(order[i],offset),"import_owner_order_restore_failed");
        }
    };
    try
    {
        Require(neuron && dataset && !neuron->GetOwner() && !dataset->GetOwner(),"import_children_must_be_unowned");
        Require(neuron->GetName()=="Neuron" && dataset->GetName()=="DatasetMatrix","import_children_name_mismatch");
        std::vector<int> positions;for(const auto& p:expected)positions.push_back(p.length);
        NativeProbeBindings b;b.owner=&owner;b.neuron=neuron;b.dataset=dataset;b.branch=s.branch;b.inputCount=int(s.inputs.size());
        const auto preview=InspectBuiltModel(&owner,s,positions,b);
        Require(preview.status==NativeModelBuildStatus::Adopted,preview.reason.c_str());
        Require(preview.effective==expected,"import_effective_parameters_mismatch");
        auto source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        const auto stability=AssessNativeIntegration(neuron,source->Amplitude.GetData());Require(stability.valid,stability.reason.c_str());
        CheckReplacement(owner);oldNeuron=owner.GetComponent("Neuron",true);oldDataset=owner.GetComponent("DatasetMatrix",true);
        if(oldNeuron)owner.DelComponent("Neuron",false);if(oldDataset)owner.DelComponent("DatasetMatrix",false);detached=true;
        UEPtr<UContainer> child=dataset;Require(owner.AddComponent(child)!=ForbiddenId,"import_dataset_attach_failed");
        child=neuron;Require(owner.AddComponent(child)!=ForbiddenId,"import_neuron_attach_failed");restoreOrder();
        result=InspectNativeLearnerModel(owner,s,positions);
        Require(result.status==NativeModelBuildStatus::Adopted && result.modelRevision==preview.modelRevision && result.effective==expected,
            "import_graph_changed_during_attachment");
        committed=true;result.modelMayHaveChanged=true;
        if(oldNeuron)dynamic_pointer_cast<UNet>(oldNeuron)->BreakLinks();if(oldDataset)dynamic_pointer_cast<UNet>(oldDataset)->BreakLinks();
        if(oldNeuron)owner.GetStorage()->ReturnObject(oldNeuron);if(oldDataset)owner.GetStorage()->ReturnObject(oldDataset);
        result.modelMayHaveChanged=true;return result;
    }
    catch(const std::exception& error)
    {
        if(committed){result.status=NativeModelBuildStatus::Failed;result.reason=error.what();result.modelMayHaveChanged=true;return result;}
        result.status=NativeModelBuildStatus::Rejected;result.reason=error.what();result.modelMayHaveChanged=false;
        if(detached)try
        {
            if(neuron->GetOwner().Get()==&owner)owner.DelComponent("Neuron",false);
            if(dataset->GetOwner().Get()==&owner)owner.DelComponent("DatasetMatrix",false);
            if(oldDataset)Require(owner.AddComponent(oldDataset)!=ForbiddenId,"import_rollback_dataset_failed");
            if(oldNeuron)Require(owner.AddComponent(oldNeuron)!=ForbiddenId,"import_rollback_neuron_failed");restoreOrder();
        }
        catch(...){result.status=NativeModelBuildStatus::Failed;result.modelMayHaveChanged=true;result.reason+=";import_rollback_failed";}
        return result;
    }
}
NativeModelBuildResult ConstructNativeLearnerModel(UNet& owner,const NativeModelSpec& s,bool explicitColdReplacement)
{return ConstructNativeLearnerModel(owner,s,explicitColdReplacement,{});}
static NativeModelBuildResult ConstructNativeLearnerModelImpl(UNet&,const NativeModelSpec&,bool,
    const NativeModelPrecommitCheck&,NativeColdNumericalPreview*,const StimulusProfile*);
NativeModelBuildResult ConstructNativeLearnerModel(UNet& owner,const NativeModelSpec& s,bool explicitColdReplacement,
    const NativeModelPrecommitCheck& beforeCommit)
{return ConstructNativeLearnerModelImpl(owner,s,explicitColdReplacement,beforeCommit,nullptr,nullptr);}
NativeColdNumericalPreview PreviewNativeLearnerNumerics(UNet& owner,const NativeModelSpec& s,const StimulusProfile& profile)
{
    NativeColdNumericalPreview preview;
    const auto environment=owner.GetEnvironment();
    if(!environment){preview.reason="missing_native_model_context";return preview;}
    const auto clock=environment->GetTime().GetTime();std::vector<NameT> before,after;owner.GetComponentsList(before);
    const auto result=ConstructNativeLearnerModelImpl(owner,s,false,{},&preview,&profile);
    owner.GetComponentsList(after);preview.ownerUnchanged=before==after && environment->GetTime().GetTime()==clock && !result.modelMayHaveChanged;
    if(!preview.complete)preview.reason=result.reason;
    if(!preview.ownerUnchanged){preview.complete=false;preview.reason="numerical_preview_changed_owner_or_clock";}
    return preview;
}
static NativeModelBuildResult ConstructNativeLearnerModelImpl(UNet& owner,const NativeModelSpec& s,bool explicitColdReplacement,
    const NativeModelPrecommitCheck& beforeCommit,NativeColdNumericalPreview* diagnostic,const StimulusProfile* profile)
{
    NativeModelBuildResult r;NewObjects lease{owner};
    try
    {
        ValidateNativeModelSpec(s);OwnerRate(owner,s.frequencyHz);
        Require(bool(diagnostic)==bool(profile),"numerical_preview_profile_scope");
        if(profile)Require(!explicitColdReplacement && !beforeCommit && ValidStimulusProfile(*profile) &&
            profile->frequencyHz==s.frequencyHz && profile->generatorClass==s.generatorClass,"numerical_preview_invalid_profile");
        if(explicitColdReplacement)CheckReplacement(owner);
        else Require(!owner.GetComponent("Neuron",true) && !owner.GetComponent("DatasetMatrix",true),"native_construction_requires_empty_named_slots");
        lease.neuron=Take<NPulseNeuron>(owner,s.neuronClass,s.frequencyHz);
        auto neuron=lease.neuron;neuron->Name="Neuron";
        Require(!neuron->UseElementDefaults.GetData(),"native_model_requires_storage_owned_physics");
        const auto allocation=Allocation(s);neuron->StructureBuildMode=s.neuronStructureMode;
        if(s.neuronStructureMode!=0)
        {
            neuron->NumSomaMembraneParts=s.branch?1:int(s.inputs.size());
            if(s.neuronStructureMode==1)neuron->NumDendriteMembraneParts=allocation.front();
            else neuron->NumDendriteMembranePartsVec=allocation;
        }
        neuron->Build();
        lease.dataset=Take<NDatasetMatrix>(owner,s.datasetClass,s.frequencyHz);
        auto dataset=lease.dataset;dataset->Name="DatasetMatrix";dataset->PulseGeneratorClassName=s.generatorClass;
        dataset->NumSamples=1;dataset->NumFeatures=1;dataset->MaxSpikesPerFeature=int(s.inputs.size());
        dataset->AdvanceSampleAfterBurst=false;dataset->Iteration=0;dataset->StateGeneration=0;
        MDMatrix<double> pattern;pattern.Assign(int(s.inputs.size()),1,0.);
        for(std::size_t i=0;i<s.inputs.size();++i)pattern(int(i),0)=s.initialIsi[i];
        AssignNativeTarget(*dataset,pattern);
        auto source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Require(bool(source),"missing_native_constructed_generator");
        if(profile) {
            source->Amplitude=profile->amplitude;source->PulseLength=profile->pulseLength;
            source->FrequencyDeviation=profile->frequencyDeviation;
            source->UseTransitSignal=profile->useTransitSignal;source->UsePatternOutput=profile->usePatternOutput;
        }
        std::map<std::string,NativeInitialInput> banks;
        for(std::size_t i=0;i<s.inputs.size();++i)banks.emplace(Path(s.branch,i,s.inputs[i].attachment),s.inputs[i]);
        for(const auto& [path,p]:banks)
        {
            auto membrane=neuron->GetComponentL<NPulseMembrane>(path,true);Require(bool(membrane),"native_initial_attachment_outside_graph");
            if(membrane->NumExcitatorySynapses.GetData()!=p.synapses){membrane->NumExcitatorySynapses=p.synapses;membrane->Build();}
            for(int k=1;k<=p.synapses;++k)
            {
                auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
                Require(bool(synapse),"missing_native_initial_bank_member");
                if(p.resistance)synapse->Resistance=*p.resistance;
                Connect(*synapse,*source);
            }
        }
        std::map<std::string,double> inhib;
        NativeProbeBindings initialBindings;initialBindings.neuron=neuron;initialBindings.branch=s.branch;
        initialBindings.inputCount=int(s.inputs.size());
        std::vector<int> initialPositions;for(const auto& p:s.inputs)initialPositions.push_back(p.attachment);
        const auto initialPolicy=s.schemaVersion==3?
            NativeModelEditPolicy(s,ReadNativeInputParameters(initialBindings,initialPositions)):s.editPolicy;
        for(const auto& rule:initialPolicy.inhibition)
        {
            const auto path=Path(s.branch,rule.inputIndex,s.inputs[rule.inputIndex].attachment+rule.offset);
            auto [found,inserted]=inhib.emplace(path,rule.resistance);
            Require(inserted || found->second==rule.resistance,"incompatible_native_initial_inhibition_bank");
        }
        for(const auto& [path,resistance]:inhib)
        {
            auto membrane=neuron->GetComponentL<NPulseMembrane>(path,true);Require(bool(membrane),"native_initial_inhibition_outside_graph");
            if(membrane->NumInhibitorySynapses.GetData()<1){membrane->NumInhibitorySynapses=1;membrane->Build();}
            auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("InhSynapse1",true);Require(bool(synapse),"missing_native_initial_inhibition_bank");
            synapse->Resistance=resistance;Connect(*synapse,*source);
        }
        if(s.initialThreshold)
        {
            auto initialZone=neuron->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
            Require(bool(initialZone),"native_initial_threshold_zone_missing");
            RequireNativeScalarSpikeThreshold(*initialZone);
            initialZone->Threshold=*s.initialThreshold;
        }
        neuron->Init();Tree(neuron,s.frequencyHz);Tree(dataset,s.frequencyHz);
        if(s.initialThreshold)
        {
            const auto effectiveZone=neuron->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
            Require(bool(effectiveZone),"native_initial_threshold_not_applied");
            RequireNativeScalarSpikeThreshold(*effectiveZone);
            Require(effectiveZone->Threshold.GetData()==*s.initialThreshold,"native_initial_threshold_not_applied");
        }
        const auto integration=AssessNativeIntegration(neuron,source->Amplitude.GetData());
        if(!diagnostic)Require(integration.valid,integration.reason.c_str());
        std::vector<int> positions;for(const auto& p:s.inputs)positions.push_back(p.attachment);
        NativeProbeBindings preview;preview.owner=&owner;preview.neuron=neuron;preview.dataset=dataset;
        preview.branch=s.branch;preview.inputCount=int(s.inputs.size());
        const auto expected=InspectBuiltModel(&owner,s,positions,preview);
        Require(expected.status==NativeModelBuildStatus::Adopted,expected.reason.c_str());
        if(diagnostic) {
            const NmsdkTools::ModelBoundarySources ports{{&source->Output,"burst"}};
            diagnostic->identity=NmsdkTools::IdentifyModel(neuron,ports);
            Require(diagnostic->identity["valid"]==QJsonValue(true) &&
                diagnostic->identity["sha256"]==QJsonValue(QString::fromStdString(expected.modelRevision)),"numerical_preview_identity_changed");
            diagnostic->stimulusProfile={source->GetCompClassName(),source->Amplitude.GetData(),source->PulseLength.GetData(),
                double(source->GetTimeStep()),source->FrequencyDeviation.GetData(),source->UseTransitSignal.GetData(),source->UsePatternOutput.GetData()};
            Require(diagnostic->stimulusProfile==*profile,"numerical_preview_source_profile_changed");
            diagnostic->parameters=expected.effective;diagnostic->integration=integration;diagnostic->reason=integration.reason;
            diagnostic->complete=true;r.reason="private_numerical_preview_not_committed";return r;
        }
        if(beforeCommit)beforeCommit(s,expected.effective,dataset->MatrixData.GetData());
        r.modelMayHaveChanged=true;
        if(explicitColdReplacement){owner.DelComponent("Neuron",true);owner.DelComponent("DatasetMatrix",true);}
        UEPtr<UContainer> child=dataset;Require(owner.AddComponent(child)!=ForbiddenId,"native_dataset_attach_failed");lease.datasetAttached=true;
        child=neuron;Require(owner.AddComponent(child)!=ForbiddenId,"native_neuron_attach_failed");lease.neuronAttached=true;
        auto checked=InspectNativeLearnerModel(owner,s,positions);
        Require(checked.status==NativeModelBuildStatus::Adopted,checked.reason.c_str());
        Require(checked.modelRevision==expected.modelRevision,"native_model_changed_during_attachment");
        checked.status=NativeModelBuildStatus::Constructed;checked.modelMayHaveChanged=true;lease.released=true;return checked;
    }
    catch(const std::exception& e){r.reason=e.what();r.status=r.modelMayHaveChanged?NativeModelBuildStatus::Failed:NativeModelBuildStatus::Rejected;}
    return r;
}
NativeModelSpec DescribeNativeLearnerModel(UNet& owner,bool branch,Normalization normalization,
    const std::vector<int>& attachments,const NativeEditSpec& policy)
{
    auto neuron=owner.GetComponentL<NPulseNeuron>("Neuron",true);auto dataset=owner.GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    Require(neuron && dataset,"missing_native_model_children");auto generator=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Require(bool(generator),"missing_native_model_generator");NativeModelSpec s;s.frequencyHz=owner.GetTimeStep();s.branch=branch;
    s.normalization=normalization;s.editPolicy=policy;s.neuronClass=neuron->GetCompClassName();s.datasetClass=dataset->GetCompClassName();
    if(std::any_of(policy.inhibition.begin(),policy.inhibition.end(),[](const auto& rule){
        return rule.resistancePolicy!=NativeInhibitionResistancePolicy::LegacyGlobal;}))s.schemaVersion=3;
    s.generatorClass=generator->GetCompClassName();s.neuronStructureMode=neuron->StructureBuildMode.GetData();
    if(s.neuronStructureMode==2)s.allocatedCableLengths=neuron->NumDendriteMembranePartsVec.GetData();
    else if(s.neuronStructureMode==1)s.allocatedCableLengths.assign(branch?1:attachments.size(),neuron->NumDendriteMembraneParts.GetData());
    NativeProbeBindings b;b.owner=&owner;b.neuron=neuron;b.dataset=dataset;b.branch=branch;b.inputCount=int(attachments.size());
    for(const auto& p:ReadNativeInputParameters(b,attachments))s.inputs.push_back({p.length,p.synapses,p.resistance});
    if(branch)for(std::size_t i=0;i<attachments.size();++i)
    {
        auto synapse=neuron->GetComponentL<NPulseSynapseCommon>(Path(true,i,attachments[i])+".ExcSynapse1",true);
        if(synapse && synapse->Input.GetDataSources().empty())s.allowMutedInputBaseline=true;
    }
    for(int i=0;i<dataset->MatrixData.GetRows();++i)s.initialIsi.push_back(dataset->MatrixData(i,0));
    ValidateNativeModelSpec(s);return s;
}
NativeEditSpec NativeModelEditPolicy(const NativeModelSpec& declaration,const std::vector<InputParameters>& requested)
{
    Require(requested.size()==declaration.inputs.size(),"native_edit_declaration_dimension_mismatch");
    auto policy=declaration.editPolicy;
    for(auto& rule:policy.inhibition)
    {
        if(rule.resistancePolicy==NativeInhibitionResistancePolicy::Fixed)continue;
        if(rule.resistancePolicy==NativeInhibitionResistancePolicy::FollowInputRatio)
        {
            rule.resistance=rule.inputResistanceRatio*requested.at(rule.inputIndex).resistance;
            Require(Positive(rule.resistance),"nonfinite_native_inhibition_resistance");continue;
        }
        Require(rule.resistancePolicy==NativeInhibitionResistancePolicy::LegacyGlobal,"invalid_native_inhibition_resistance_policy");
        if(!declaration.scaleInhibitionWithInput)continue;
        const auto baseline=declaration.inputs.at(rule.inputIndex).resistance;
        Require(baseline && Positive(*baseline),"native_inhibition_reference_resistance_missing");
        rule.resistance=rule.resistance/ *baseline*requested.at(rule.inputIndex).resistance;
        Require(Positive(rule.resistance),"nonfinite_native_inhibition_resistance");
    }
    return policy;
}
void AddNativeBranchContact(NPulseNeuron& neuron,NDatasetMatrix& dataset,
                            int address,int previousCount,double resistance) {
    Require(address>0 && (previousCount==0 || previousCount==1) && Positive(resistance),
            "native_add_contact_request");
    auto source=dataset.GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    auto section=neuron.GetComponentL<NPulseMembrane>(Path(true,0,address),true);
    Require(source && section && section->NumExcitatorySynapses.GetData()==1,
            "native_add_contact_site");
    // The branch profile allocates one unused bank even on passive
    // sections. Count actual driven contacts before changing this graph.
    auto first=section->GetComponentL<NPulseSynapseCommon>("ExcSynapse1",true);
    Require(first && int(first->Input.GetDataSources().size())==previousCount,
            "native_add_contact_source");
    if(previousCount) {
        section->NumExcitatorySynapses=previousCount+1;
        Require(section->Build(),"native_add_contact_build");
    }
    for(int i=1;i<=previousCount+1;i++) {
        auto syn=section->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(i),true);
        Require(bool(syn),"native_add_contact_member");
        if(i>previousCount)syn->Resistance=resistance;
        Connect(*syn,*source);
        Require(syn->Resistance.GetData()==resistance,"native_add_contact_ohms");
    }
    auto channel=section->GetComponentL<NPulseChannel>("ExcChannel",true);
    Require(channel && int(channel->SynapticInputs.GetDataSources().size())==previousCount+1,
            "native_add_contact_channel");
}

const char* NativeModelBuildStatusName(NativeModelBuildStatus s)
{switch(s){case NativeModelBuildStatus::Constructed:return "constructed";case NativeModelBuildStatus::Adopted:return "adopted";
 case NativeModelBuildStatus::Rejected:return "rejected";case NativeModelBuildStatus::Failed:return "failed";}return "unknown";}
}
