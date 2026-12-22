#pragma once
#include "NativeModelEditor.h"
#include "ModelIdentity.h"
#include <functional>

namespace NMSDK::TimeLearner {
struct NativeInitialInput {
    int attachment=1,synapses=1;
    // Omitted means the effective storage image value, never a parent fallback.
    std::optional<double> resistance;
};
struct NativeModelSpec {
    unsigned schemaVersion=1,frequencyHz=0;
    bool branch=false;
    std::string neuronClass,datasetClass="NDatasetMatrix",generatorClass="NPulseGeneratorTransit";
    int neuronStructureMode=2;
    Normalization normalization=Normalization::SynapseCount;
    std::vector<NativeInitialInput> inputs;
    std::vector<double> initialIsi;
    // Optional explicit allocation, including extra cable. Mode 1 requires a
    // common scalar allocation; mode 0 uses the graph in the declared image.
    std::vector<int> allocatedCableLengths;
    NativeEditSpec editPolicy;
    // Applies only to schema1/2 LegacyGlobal rules. Schema3 owns each rule.
    bool scaleInhibitionWithInput=true;
    // Compatibility adoption may retain a Branch's native muted baseline.
    // Actual binding state remains part of the model hash; no implicit relink.
    bool allowMutedInputBaseline=false;
    // Schema 2: an explicit per-instance construction value. Absence in schema
    // 1 preserves the storage image. It is never reapplied by inspection,
    // Reset, growth, learned-state import or recognition/calibration probes.
    std::optional<double> initialThreshold;
    // Schema3 adds fixed/follow-input-ratio inhibition. initialThreshold may
    // remain absent (encoded as null); no threshold is inferred at adoption.
};
enum class NativeModelBuildStatus { Constructed,Adopted,Rejected,Failed };
struct NativeModelBuildResult {
    NativeModelBuildStatus status=NativeModelBuildStatus::Rejected;
    std::string reason,modelRevision;
    bool modelMayHaveChanged=false;
    std::vector<InputParameters> effective;
};
// Diagnostic DATA from actual, unowned children. They are always discarded;
// an unsafe preview cannot be attached, adopted, trained or calculated here.
struct NativeColdNumericalPreview {
    bool complete=false,ownerUnchanged=false;
    std::string reason;
    QJsonObject identity;
    std::vector<InputParameters> parameters;
    StimulusProfile stimulusProfile;
    NativeIntegrationAssessment integration;
};
NativeColdNumericalPreview PreviewNativeLearnerNumerics(RDK::UNet& owner,
    const NativeModelSpec& specification,const StimulusProfile& stimulusProfile);
void ValidateNativeModelSpec(const NativeModelSpec& specification);
// Creates both children privately before attaching them. Existing named slots
// are rejected; this is an explicit cold operation, never an inferred reset.
// Uniform physics comes entirely from images. No Default or Calculate calls.
NativeModelBuildResult ConstructNativeLearnerModel(RDK::UNet& owner,const NativeModelSpec& specification,
                                                  bool explicitColdReplacement=false);
using NativeModelPrecommitCheck=std::function<void(const NativeModelSpec&,const std::vector<InputParameters>&,const MDMatrix<double>&)>;
// Validate owner metadata against the actual private preview before replacing
// live children; retain the existing overload and its ABI.
NativeModelBuildResult ConstructNativeLearnerModel(RDK::UNet& owner,const NativeModelSpec& specification,
    bool explicitColdReplacement,const NativeModelPrecommitCheck& beforeCommit);
// Read-only validation of the current learned graph, not an initial-parameter
// overlay. Attachments are current learned values; Rs/C may differ from initial.
NativeModelBuildResult InspectNativeLearnerModel(RDK::UNet& owner,const NativeModelSpec& specification,
                                               const std::vector<int>& attachments);
// The same child-graph/readback checks before owner attachment. Owner clock,
// sibling order and lifecycle belong to the subsequent native commit boundary.
NativeModelBuildResult InspectNativePreparedChildren(const NativeModelSpec& specification,
    RDK::UEPtr<NPulseNeuron> neuron,RDK::UEPtr<NDatasetMatrix> dataset,const std::vector<int>& attachments);
// Reconstruct the actual physical neuron through the common native snapshot
// path. Dataset, images, effective child physics and owner order are retained.
// No defaults, inferred parent physics or nested Calculate. The caller must
// refresh any cached Neuron pointer after return, including a failed commit.
NativeModelBuildResult ReconstructNativeLearnerNeuron(RDK::UNet& owner,
    const NmsdkTools::ModelBoundarySources& boundarySources);
// Physical stage-boundary rollback foundation for PostTune. Captures both
// children before any candidate edit and reconnects the archived neuron to the
// restored Dataset generator. Same owner/storage/environment only. No clock,
// controller/learner properties, certificate or mid-probe dynamics are restored.
// Callers must refresh cached child aliases after every Restore result.
class NativeLearnerGraphCheckpoint {
public:
    static std::unique_ptr<NativeLearnerGraphCheckpoint> Capture(RDK::UNet& owner);
    NativeModelBuildResult Restore(RDK::UNet& owner,const std::function<void()>& beforeCommit={}) const;
    QJsonObject NeuronIdentity() const {return neuronSnapshot["identity"].toObject();}
    QJsonObject DatasetIdentity() const {return datasetSnapshot["identity"].toObject();}
    const QJsonObject& NeuronSnapshot() const {return neuronSnapshot;}
    const QJsonObject& DatasetSnapshot() const {return datasetSnapshot;}
    std::size_t EncodedBytes() const;
private:
    NativeLearnerGraphCheckpoint()=default;
    RDK::UNet* capturedOwner=nullptr;
    RDK::UStorage* capturedStorage=nullptr;
    RDK::UEnvironment* capturedEnvironment=nullptr;
    RDK::UModuleLifecycleObservation ownerLifecycle;
    unsigned frequency=0;
    std::vector<RDK::NameT> order;
    QJsonObject neuronSnapshot,datasetSnapshot;
};
// Verified unowned import children. Preserves owner order, checks external
// listeners before replacement and restores the old children on commit failure.
NativeModelBuildResult CommitNativeLearnerChildren(RDK::UNet& owner,const NativeModelSpec& specification,
    const std::vector<InputParameters>& expected,RDK::UEPtr<NPulseNeuron> neuron,RDK::UEPtr<NDatasetMatrix> dataset);
NativeModelSpec DescribeNativeLearnerModel(RDK::UNet& owner,bool branch,Normalization normalization,
    const std::vector<int>& attachments,const NativeEditSpec& policy);
NativeEditSpec NativeModelEditPolicy(const NativeModelSpec& declaration,const std::vector<InputParameters>& requested);
bool ValidNativeTarget(const MDMatrix<double>& pattern,std::size_t inputs);
void AssignNativeTarget(NDatasetMatrix& dataset,const MDMatrix<double>& pattern);
// Add one contact on an isolated branch before its first presentation.
void AddNativeBranchContact(NPulseNeuron& neuron,NDatasetMatrix& dataset,
                            int address,int previousCount,double resistance);
const char* NativeModelBuildStatusName(NativeModelBuildStatus status);
}
