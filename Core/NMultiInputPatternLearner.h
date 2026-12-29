#pragma once

#include "../../../Rdk/Deploy/Include/rdk.h"
#include "NNeuronLearner.h"
#include "MultiInputPattern.h"
#include "TimeLearner/UnifiedPacket.h"

namespace NMSDK {
using namespace RDK;

// One instance owns one learned structure. Explicit compatibility interfaces
// prevent the line count from silently selecting a different training method.
class RDK_LIB_TYPE NMultiInputPatternLearner : public UNet {
public:
    NMultiInputPatternLearner();
    NMultiInputPatternLearner* New() override;
    static UComponent* NewStatic();

    UProperty<std::vector<MDMatrix<double>>,NMultiInputPatternLearner,ptInput | ptPubState> Signals;
    UProperty<std::vector<int>,NMultiInputPatternLearner,ptPubParameter> InputAddresses;
    UProperty<std::string,NMultiInputPatternLearner,ptPubParameter> LearnedStructure;
    UProperty<bool,NMultiInputPatternLearner,ptPubParameter> Listen;
    UProperty<MDMatrix<double>,NMultiInputPatternLearner,ptOutput | ptPubState> Detection;
    UProperty<std::string,NMultiInputPatternLearner,ptPubState> InputError;

    // The teacher marks a training interval. Capture records only measured
    // input levels. No class, target time or end signal enters recognition.
    void BeginRecording();
    MultiInput::Pattern EndRecording();
    void LearnPatterns(const std::vector<MultiInput::Pattern>& training);
    bool Observe(const std::vector<int>& levels);
    void ResetObservation();
    void Restore(const std::string& record);
    UnifiedPacket::Model LearnPackets(const std::vector<MultiInput::Labelled>& training,
                                     const std::vector<MultiInput::Labelled>& calibration,
                                     bool axon,bool pair=false,bool groups=false);
    int FirstResponse(const MultiInput::Pattern& observation) const;

    // Initialisation only. The child performs the original training inside NModel.
    UEPtr<NNeuronLearner> ConfigureAlignment(const MultiInput::Pattern& observation,int compatibility);

protected:
    bool ADefault() override;
    bool ABuild() override;
    bool AReset() override;
    bool ACalculate() override;

private:
    bool recording_=false;
    MultiInput::Pattern captured_{};
    void capture(const std::vector<int>& levels);
    MultiInput::Structure structure_;
    MultiInput::Stream stream_;
    UnifiedPacket::Model packet_;
    int packetAddress_=-1;
    std::string loaded_;
    bool reload();
};
} // namespace NMSDK
