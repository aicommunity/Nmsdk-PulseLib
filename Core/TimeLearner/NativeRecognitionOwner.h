#pragma once
#include "NativeRecognitionState.h"
#include "NativePhysicalModelData.h"
#include "NativeModelOwner.h"
#include "NativeRecognitionTrial.h"
#include "NativeFinalizationControlPolicy.h"
#include <cmath>

namespace NMSDK::TimeLearner {
// A frozen physical model, not a training controller/checkpoint. Source solo
// proof remains inside the immutable package and never becomes a recognition
// training certificate. Presentation dynamics remain native component state.
struct NativeRecognitionHold {
    QJsonObject package;
    NativeModelSpec model;
    std::vector<InputParameters> parameters;
    MDMatrix<double> target,presentation;
    StimulusProfile stimulus;
    std::string revision,configurationText;
    int controllerVersion=1,calculateMode=0,structureBuildMode=1;
    double threshold=0.;
    bool calibrationConfirmed=false;
    bool physicalDataOnly=false;
    QJsonObject finalizationBoundary; // Empty for ordinary frozen evaluation.
    bool finalizationClosed=false; // Administrative lease, never a calibration claim.
    // Ephemeral instance identity: not a physical parameter or checkpoint.
    // A new import gets a new control block even for byte-identical packages.
    std::shared_ptr<const void> contextLifetime=std::make_shared<const unsigned char>(0);
    NativeRecognitionTrialExecutor trials;
    std::shared_ptr<NmsdkTools::ModelRevisionObserver> observer=std::make_shared<NmsdkTools::ModelRevisionObserver>();
};

template<class Owner,class Visitor> void VisitNativeRecognitionControls(Owner& owner,const NativeRecognitionHold& h,Visitor visit)
{
    const auto controls=h.finalizationBoundary["controls"].toObject()["parameters"].toObject();
    const bool managed=!h.finalizationBoundary.isEmpty();
    visit(owner.ControllerVersion,managed?controls["ControllerVersion"].toInt():h.controllerVersion);
    visit(owner.CalculateMode,managed?controls["CalculateMode"].toInt():h.calculateMode);
    visit(owner.StructureBuildMode,managed?controls["StructureBuildMode"].toInt():h.structureBuildMode);
    visit(owner.ConfiguredModelInitialized,true);
    visit(owner.ControllerConfiguration,managed?controls["ControllerConfiguration"].toString().toStdString():h.configurationText);
    if(!managed || !h.finalizationClosed)visit(owner.IsNeedToTrain,managed);
    visit(owner.SyncCapacitanceTrim,0);
    visit(owner.EnablePostTrainTuning,managed && controls["EnablePostTrainTuning"].toBool());
    visit(owner.AutoCalibrateFixedLTZThreshold,managed && controls["AutoCalibrateFixedLTZThreshold"].toBool());
    visit(owner.UseFixedLTZThreshold,true);
    visit(owner.LTZThreshold,h.threshold);visit(owner.FixedLTZThreshold,h.threshold);
    // Explicit status lives in the validated package/hold, not this legacy
    // numeric mirror (zero itself is an admissible calibrated threshold).
    visit(owner.CalibratedFixedLTZThreshold,h.calibrationConfirmed?h.threshold:0.);
}

template<class Owner> void CheckNativeRecognitionHold(Owner& owner,NativeRecognitionHold& h,bool full=false)
{
    CheckNativeFinalizationControls(owner,h.finalizationBoundary,h.finalizationClosed);
    CheckNativeOwnerOverrides(owner);
    const auto same=[](const auto& p,const auto& value) {
        if(!NativeOwnerValueEqual(p.GetData(),value))
            throw std::invalid_argument("native_recognition_owner_changed:"+p.GetName());
    };
    VisitNativeModelMirror(owner,h.model,h.parameters,h.target,same);
    VisitNativeRecognitionControls(owner,h,same);
    auto neuron=owner.template GetComponentL<NPulseNeuron>("Neuron",true);
    auto dataset=owner.template GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    if(!neuron || !dataset || owner.GetTimeStep()!=h.model.frequencyHz || dataset->GetTimeStep()!=h.model.frequencyHz)
        throw std::invalid_argument("native_recognition_context_changed");
    auto source=dataset->template GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    if(!source || !NativeTrainingPatternEqual(dataset->MatrixData.GetData(),h.presentation))
        throw std::invalid_argument("native_recognition_presentation_changed");
    const StimulusProfile actual{source->GetCompClassName(),source->Amplitude.GetData(),source->PulseLength.GetData(),
        double(source->GetTimeStep()),source->FrequencyDeviation.GetData(),source->UseTransitSignal.GetData(),source->UsePatternOutput.GetData()};
    if(actual!=h.stimulus)throw std::invalid_argument("native_recognition_stimulus_changed");
    if(h.observer->Read(neuron,{{&source->Output,"burst"}},full).toStdString()!=h.revision)
        throw std::invalid_argument("native_recognition_model_changed");
}

template<class Owner,class Prepare> NativeModelBuildResult InstallNativeFrozenState(Owner& owner,bool branch,const QJsonObject& package,
    bool& owned,std::optional<NativeModelSpec>& declaration,
    std::optional<ConfiguredNativeTraining>& configured,std::string& configuredText,
    NativeProbeExecutor& probe,NativeTrainingService& service,std::string& failure,std::unique_ptr<NativeRecognitionHold>& hold,
    Prepare prepare,const QJsonObject& finalizationBoundary={},bool diagnostic=false,bool physicalDataOnly=false)
{
    NativeModelBuildResult result;const bool wasOwned=owned;
    if((hold && (hold->trials.Busy() || hold->trials.HasResult())) || NativeTrainingIsActive(service) || probe.Status()==NativeProbeStatus::Queued || probe.Status()==NativeProbeStatus::Running)
    {result.reason="native_recognition_import_requires_idle_boundary";return result;}
    try
    {
        CheckNativeOwnerOverrides(owner);
        if(physicalDataOnly && !finalizationBoundary.isEmpty())
            throw std::invalid_argument("physical_model_data_cannot_finalize_training");
        CheckNativeFinalizationControls(owner,finalizationBoundary);
        if(!finalizationBoundary.isEmpty() && NativeFinalizationSourceSolo(package)!=finalizationBoundary["source_solo"].toObject())
            throw std::logic_error("native_finalization_candidate_source_changed");
        if(diagnostic && !finalizationBoundary.isEmpty())throw std::invalid_argument("diagnostic_recognition_cannot_finalize_training");
        auto prepared=prepare();
        if(prepared->configuration.model.branch!=branch)throw std::invalid_argument("native_recognition_import_topology_mismatch");
        auto next=std::make_unique<NativeRecognitionHold>();next->package=package;next->model=prepared->configuration.model;
        next->finalizationBoundary=finalizationBoundary;
        next->parameters=prepared->parameters;next->target=prepared->dataset->MatrixData.GetData();next->presentation=next->target;
        next->stimulus=prepared->configuration.stimulusProfile;next->revision=prepared->modelRevision;
        next->configurationText=prepared->configurationText;next->controllerVersion=prepared->controllerVersion;
        next->calculateMode=prepared->calculateMode;next->structureBuildMode=prepared->structureBuildMode;
        next->calibrationConfirmed=prepared->calibrationConfirmed;
        next->physicalDataOnly=physicalDataOnly;
        // Qt 5 operator[] on a temporary object returns QJsonValueRef.
        // Materialize an owning value before the temporary calibration dies.
        const QJsonValue threshold=package["neuron"].toObject()["metadata"].toObject()["calibration"].toObject()["threshold"];
        if(!threshold.isDouble() || !std::isfinite(threshold.toDouble()))throw std::invalid_argument("invalid_recognition_threshold");
        next->threshold=threshold.toDouble();
        CheckNativeModelMirrorAssignments(owner,next->model,next->parameters,next->target);
        VisitNativeRecognitionControls(owner,*next,[](const auto& p,const auto& value){CheckNativeOwnerAssignment(p,value);});
        owned=true;
        result=CommitNativeLearnerChildren(owner,next->model,next->parameters,prepared->neuron,prepared->dataset);
        if(result.status!=NativeModelBuildStatus::Adopted)
        {owned=result.modelMayHaveChanged?true:wasOwned;if(result.modelMayHaveChanged)failure=result.reason;return result;}
        MirrorNativeModel(owner,next->model,next->parameters,next->target);
        VisitNativeRecognitionControls(owner,*next,[](auto& p,const auto& value){AssignNativeOwnerValue(p,value);});
        declaration=next->model;configured=std::move(prepared->configuration);configuredText=next->configurationText;
        probe.ResetControl();service=NativeTrainingService{};failure.clear();hold=std::move(next);
        CheckNativeRecognitionHold(owner,*hold,true);
    }
    catch(const std::exception& error)
    {
        result.reason=error.what();result.status=result.modelMayHaveChanged?NativeModelBuildStatus::Failed:NativeModelBuildStatus::Rejected;
        owned=result.modelMayHaveChanged?true:wasOwned;
        if(result.modelMayHaveChanged){failure=result.reason;service.FailConfiguration(result.reason);}
    }
    return result;
}

template<class Owner> NativeModelBuildResult InstallNativeRecognitionState(Owner& owner,bool branch,const QJsonObject& package,
    const std::string& implementation,bool& owned,std::optional<NativeModelSpec>& declaration,
    std::optional<ConfiguredNativeTraining>& configured,std::string& configuredText,
    NativeProbeExecutor& probe,NativeTrainingService& service,std::string& failure,std::unique_ptr<NativeRecognitionHold>& hold,
    const QJsonObject& finalizationBoundary={},bool diagnostic=false,NativeRecognitionProofResolver* resolver=nullptr)
{
    return InstallNativeFrozenState(owner,branch,package,owned,declaration,configured,configuredText,
        probe,service,failure,hold,[&] {
            return diagnostic?PrepareNativeDiagnosticRecognitionState(package,owner.GetStorage(),owner.GetEnvironment(),implementation):
                PrepareNativeRecognitionState(package,owner.GetStorage(),owner.GetEnvironment(),implementation,resolver);
        },finalizationBoundary,diagnostic);
}

template<class Owner> NativeModelBuildResult InstallNativePhysicalModelData(Owner& owner,bool branch,const QJsonObject& package,
    const std::string& implementation,bool& owned,std::optional<NativeModelSpec>& declaration,
    std::optional<ConfiguredNativeTraining>& configured,std::string& configuredText,
    NativeProbeExecutor& probe,NativeTrainingService& service,std::string& failure,std::unique_ptr<NativeRecognitionHold>& hold)
{
    return InstallNativeFrozenState(owner,branch,package,owned,declaration,configured,configuredText,
        probe,service,failure,hold,[&] {
            return PrepareNativeFrozenPhysicalModelData(package,owner.GetStorage(),owner.GetEnvironment(),implementation);
        },{},false,true);
}

template<class Owner> void BeforeNativeRecognitionTrial(Owner& owner,NativeRecognitionHold& h,
    const NativeProbeBindings& bindings,double time)
{
    h.trials.BeforeChildren(bindings,time,[&](const MDMatrix<double>& pattern) {
        auto dataset=owner.template GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
        if(!dataset)throw std::runtime_error("missing_recognition_dataset");
        AssignNativeTarget(*dataset,pattern);h.presentation=pattern;
    },[&](bool full) { CheckNativeRecognitionHold(owner,h,full);return h.revision; });
}
}
