#pragma once
#include "NativeProbe.h"
#include "BoundedTraining.h"
#include "ResistanceDomain.h"
#include <QJsonObject>

namespace NMSDK::TimeLearner {
struct NativeCapacitanceCorrection;
enum class NativeInhibitionResistancePolicy { LegacyGlobal, Fixed, FollowInputRatio };
struct NativeInhibitoryTarget {
    std::size_t inputIndex=0;
    int offset=1;
    double resistance=0.;
    // Schema1/2 retain the historical model-wide scaling switch. Schema3
    // declares each dependency; its ratio survives rebasing/import of inputs.
    NativeInhibitionResistancePolicy resistancePolicy=NativeInhibitionResistancePolicy::LegacyGlobal;
    double inputResistanceRatio=0.;
};
bool NativeInhibitionFollowsInput(const NativeInhibitoryTarget& rule,bool legacyScale);
struct NativeEditSpec {
    Normalization normalization=Normalization::SynapseCount;
    int maximumCableLength=1;
    bool preserveAllocatedCable=false;
    double maximumResistanceRatio=1000.,configuredMinimumResistance=0.;
    std::vector<NativeInhibitoryTarget> inhibition;
};
enum class NativeEditStatus { Applied, Rejected, Failed };
struct NativeEditResult {
    NativeEditStatus status=NativeEditStatus::Rejected;
    std::string reason;
    bool modelMayHaveChanged=false;
    std::vector<InputParameters> effective;
    std::vector<double> minimumResistance,maximumResistance;
    // Joint-candidate rollback may restore equivalent physics in new children.
    bool graphWasReplaced=false;
    // Only committed bound C candidates return an extended immutable C0 map.
    QJsonObject capacitanceBaseline;
    // Complete prospective C0/scales/revision, validated before live commit.
    QJsonObject capacitanceState;
};
struct IntegrationChannelBound {
    std::string path;
    double maximumConductance=0.,maximumStepGain=0.;
};
struct NativeIntegrationAssessment {
    bool valid=false;
    std::string reason;
    std::vector<IntegrationChannelBound> channels;
};

// Read-only assessment of the actual explicit NPulseChannel/NPulseSynapse
// equations, including secretion discretization, PSI, Weight and averaging.
// Unsupported equations/bindings are explicit diagnostics, never assumed safe.
NativeIntegrationAssessment AssessNativeIntegration(RDK::UEPtr<NPulseNeuron> neuron,double sourceAmplitude);
// Read-only native preview, including declared excitation/inhibition Rs
// dependencies. An unsafe proposed Rs can still have a finite legal domain.
// No physical tick, live edit or common intersection of different inputs.
ResistanceDomainAssessment AssessNativeInputResistanceDomain(NativeProbeExecutor& executor,const NativeProbeBindings& bindings,
    const std::vector<int>& attachments,const std::vector<InputParameters>& geometry,const NativeEditSpec& specification,
    std::size_t inputIndex,bool scaleInhibitionWithInput);
ResistanceDomainAssessment AssessNativeInputResistanceDomain(NativeProbeExecutor& executor,const NativeProbeBindings& bindings,
    const std::vector<int>& attachments,const std::vector<InputParameters>& geometry,const NativeEditSpec& specification,
    std::size_t inputIndex,bool scaleInhibitionWithInput,const NativeCapacitanceCorrection& capacitance,
    bool recordTrainingCapacitance=false);
std::vector<InputParameters> ReadNativeInputParameters(const NativeProbeBindings& bindings,
                                                      const std::vector<int>& attachments);
// Native Save/Load preview validates a candidate before changing the live graph.
// No Calculate, learner Build/Reset, prototype mutation or per-tick repair.
NativeEditResult ApplyNativeInputParameters(NativeProbeExecutor& executor,const NativeProbeBindings& bindings,
    const std::vector<int>& attachments,const std::vector<InputParameters>& requested,const NativeEditSpec& specification);
// One physical preview validates L/Ns/Rs/C together. No unstable intermediate
// candidate is calculated. On live failure a native full-graph checkpoint is
// restored; refresh child aliases when graphWasReplaced is true.
NativeEditResult ApplyNativeInputParameters(NativeProbeExecutor& executor,const NativeProbeBindings& bindings,
    const std::vector<int>& attachments,const std::vector<InputParameters>& requested,const NativeEditSpec& specification,
    const NativeCapacitanceCorrection& capacitance);
const char* NativeEditStatusName(NativeEditStatus status);
NativeEditSpec MakeNativeEditSpec(Normalization normalization,int maximumLength,const std::vector<InputParameters>& requested,
    bool nextSegment,bool segmentEI,int delta,double alpha,double maximumResistanceRatio,double configuredMinimumResistance,
    bool preserveAllocatedCable=false);
}
