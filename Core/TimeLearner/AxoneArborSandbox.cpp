#include "AxoneArborSandbox.h"
#include "NativeCalculationPolicy.h"
#include <QJsonArray>
#include <cstdint>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
void Collect(UEPtr<UContainer> node,std::vector<UEPtr<UContainer>>& out){
    out.push_back(node);for(int i=0;i<node->GetNumComponents();++i)Collect(node->GetComponentByIndex(i),out);
}
void Ready(UEPtr<UContainer> node,unsigned frequency){
    Need(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==frequency,"sandbox_unready_or_multirate_candidate");
    for(int i=0;i<node->GetNumComponents();++i)Ready(node->GetComponentByIndex(i),frequency);
}
}
struct AxoneArborSandbox::Impl {
    AxoneArborBindings working,candidate;
    RDK::UEPtr<RDK::UStorage> storage;
    RDK::UEPtr<RDK::UEnvironment> workingEnvironment,environment;
    ULongTime workingTime=0;
    QJsonObject workingIdentity;
    QString imagesFingerprint;
    std::vector<RDK::UModuleLifecycleObservation> workingLifetimes;
    bool captured=false,active=false,sampled=false,faulted=false;
    unsigned maximumSamples=0,samples=0;
    std::uint64_t operationSequence=0;
    bool Loaded() const{return environment && candidate.network && environment->GetModel()==candidate.network;}
};

AxoneArborSandbox::AxoneArborSandbox():implementation(std::make_unique<Impl>()){}
AxoneArborSandbox::~AxoneArborSandbox(){Clear();}
bool AxoneArborSandbox::Loaded() const{return implementation->Loaded();}
const AxoneArborBindings& AxoneArborSandbox::Bindings() const{
    Need(Loaded(),"sandbox_not_loaded");return implementation->candidate;
}
bool AxoneArborSandbox::WorkingUnchanged() const{
    const auto& s=*implementation;
    if(!s.captured || !s.working.network || !s.workingEnvironment ||
        s.workingEnvironment->GetModel()!=s.working.network || s.workingEnvironment->GetTime().GetTime()!=s.workingTime ||
        s.working.network->GetStorage()!=s.storage.Get())return false;
    for(const auto& observation:s.workingLifetimes)if(!observation.IsCurrent())return false;
    try{
        return NmsdkTools::IdentifyModel(s.working.network.Get())==s.workingIdentity &&
            NmsdkTools::ModelImageDefinitionsFingerprint(NmsdkTools::CaptureModelImageDefinitions(s.working.network.Get()))==s.imagesFingerprint;
    }catch(const std::exception&){return false;}
}
void AxoneArborSandbox::Load(const QJsonObject& archive,const AxoneArborBindings& working){
    LoadArchive(archive,working,true);
}
void AxoneArborSandbox::LoadPreparedBranch(const QJsonObject& archive,const AxoneArborBindings& working){
    Need(working.network && archive["bindings"].toObject()["receivers"].toArray().size()==1,"sandbox_prepared_branch_requires_one_receiver");
    const auto nodes=archive["graph"].toObject()["identity"].toObject()["model"].toObject()["nodes"].toArray();
    Need(!nodes.isEmpty() && nodes[0].toObject()["frequency_hz"].toString()==QString::number(working.network->GetTimeStep()),"sandbox_prepared_branch_clock_mismatch");
    LoadArchive(archive,working,false);
}
void AxoneArborSandbox::LoadArchive(const QJsonObject& archive,const AxoneArborBindings& working,bool requireSamePhysics){
    auto& s=*implementation;Need(!s.environment && !s.captured,"sandbox_requires_explicit_clear_before_reload");
    Need(working.network && working.network->GetStorage() && working.network->GetEnvironment(),"sandbox_missing_working_context");
    s.working=working;s.storage=working.network->GetStorage();s.workingEnvironment=working.network->GetEnvironment();
    s.workingTime=s.workingEnvironment->GetTime().GetTime();s.workingIdentity=NmsdkTools::IdentifyModel(s.working.network);
    Need(s.workingIdentity["valid"].toBool(),"sandbox_invalid_working_identity");
    std::vector<RDK::UEPtr<RDK::UContainer>> nodes;Collect(s.working.network.Get(),nodes);
    for(const auto& node:nodes)s.workingLifetimes.push_back(node->ObserveLifecycle());
    s.captured=true;
    try{
        const auto actual=NmsdkTools::ExportAxoneArborArchive(working);
        Need(!requireSamePhysics || (actual["graph"].toObject()["identity"]==archive["graph"].toObject()["identity"] && actual["bindings"]==archive["bindings"] &&
            actual["image_definitions_sha256"]==archive["image_definitions_sha256"]),"sandbox_archive_does_not_match_working_physics");
        s.imagesFingerprint=actual["image_definitions_sha256"].toString();
        s.environment=new RDK::UEnvironment;
        Need(s.environment->SetLogger(s.workingEnvironment->GetLogger()) && s.environment->SetStorage(s.storage.Get()),"sandbox_environment_setup_failed");
        s.environment->SetUseIndTimeStepFlag(false);s.environment->Init();
        const auto graph=archive["graph"].toObject();const auto rows=graph["identity"].toObject()["model"].toObject()["nodes"].toArray();
        Need(!rows.isEmpty(),"sandbox_missing_root_clock");bool okay=false;
        const auto frequency=rows[0].toObject()["frequency_hz"].toString().toUInt(&okay);
        Need(okay && frequency>0 && 1000000u%frequency==0,"sandbox_invalid_root_clock");
        Need(s.environment->CreateModel(graph["component_class"].toString().toStdString()),"sandbox_create_root_failed");
        auto owner=RDK::dynamic_pointer_cast<RDK::UNet>(s.environment->GetModel());Need(bool(owner),"sandbox_root_is_not_a_network");
        owner->SetGlobalTimeStep(frequency);s.environment->GetTime().SetTime(0);
        s.candidate=NmsdkTools::ImportAxoneArborArchive(archive,*owner);
        Need(s.environment!=s.workingEnvironment && s.candidate.network!=s.working.network && WorkingUnchanged(),"sandbox_load_changed_working_context");
    }catch(...){
        if(!Clear())throw std::runtime_error("sandbox_failed_load_cleanup_failed");
        throw;
    }
}
void AxoneArborSandbox::BeginWindow(unsigned maximumSamples){
    auto& s=*implementation;Need(Loaded() && !s.active && !s.faulted,"sandbox_invalid_window_boundary");
    Need(maximumSamples>1 && maximumSamples<=1000001,"sandbox_invalid_sample_budget");
    Need(WorkingUnchanged(),"sandbox_working_model_changed_before_window");
    const auto frequency=s.candidate.network->GetTimeStep();Ready(s.candidate.network.Get(),frequency);
    RequireNativeCalculationSchedule(*s.candidate.network);
    Need(s.candidate.dataset->Delay.GetData()>double(maximumSamples+1)/frequency,"sandbox_source_repeat_inside_window");
    s.operationSequence=s.candidate.network->OperationFailureSequence();
    try{
        s.environment->GetTime().SetTime(0);s.candidate.network->Reset();
        Need(!s.candidate.network->HasOperationFailureSince(s.operationSequence),"sandbox_private_reset_failed");
    }catch(...){s.faulted=true;throw;}
    s.maximumSamples=maximumSamples;s.samples=0;s.sampled=false;s.active=true;
}
void AxoneArborSandbox::Calculate(){
    auto& s=*implementation;Need(Loaded() && s.active && !s.faulted && !s.sampled && s.samples<s.maximumSamples,"sandbox_duplicate_or_over_budget_calculation");
    try{
        s.candidate.network->Calculate();Need(!s.candidate.network->HasOperationFailureSince(s.operationSequence),"sandbox_private_native_operation_failed");
    }catch(...){s.faulted=true;throw;}
    s.sampled=true;++s.samples;
}
void AxoneArborSandbox::AdvanceTime(){
    auto& s=*implementation;Need(Loaded() && s.active && !s.faulted && s.sampled,"sandbox_advance_without_sample");
    try{s.environment->IncreaseModelTimeByStep();s.sampled=false;}catch(...){s.faulted=true;throw;}
}
QJsonObject AxoneArborSandbox::FinishWindow(){
    auto& s=*implementation;Need(Loaded() && s.active,"sandbox_no_active_window");
    const bool unchanged=WorkingUnchanged(),complete=!s.faulted && !s.sampled && s.samples==s.maximumSamples && unchanged;
    if(!unchanged)s.faulted=true;
    QJsonObject result{{"kind","axone_arbor_sandbox_window"},{"schema_version",1},{"complete",complete},
        {"samples",int(s.samples)},{"maximum_samples",int(s.maximumSamples)},{"working_context_unchanged",unchanged},
        {"private_calculation_failed",s.faulted},
        {"candidate_clock_s",s.environment->GetTime().GetDoubleTime()},{"training_attested",false},{"classification_attested",false},
        {"dynamic_checkpoint_restored",false}};
    s.active=false;s.sampled=false;return result;
}
bool AxoneArborSandbox::Clear() noexcept{
    auto& s=*implementation;
    try{
        if(s.environment){
            Need(s.environment!=s.workingEnvironment,"sandbox_cannot_destroy_working_environment");
            if(auto root=s.environment->GetModel()){
                auto network=RDK::dynamic_pointer_cast<RDK::UNet>(root);
                Need(bool(network),"sandbox_private_root_is_not_network");
                network->BreakLinks();
            }
            Need(s.environment->DestroyModel(),"sandbox_destroy_private_model_failed");
        }
        s.candidate={};s.environment=0;s.working={};s.workingEnvironment=0;s.storage=0;
        s.workingLifetimes.clear();s.workingIdentity={};s.imagesFingerprint.clear();s.captured=false;s.active=false;s.sampled=false;s.faulted=false;
        s.samples=0;s.maximumSamples=0;return true;
    }catch(...){return false;}
}
}
