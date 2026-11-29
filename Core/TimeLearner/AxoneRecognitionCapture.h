#pragma once
#include "AxoneNativeReadout.h"
#include "NativeRecognitionTrial.h"

namespace NMSDK::TimeLearner {
struct AxoneRecognitionCaptureResult {
    AxoneNativeReadoutResult physical;
    NativeRecognitionTrialObservation observation;
};
// Bridge the existing strict passive axonal observer to the SAME native
// recognition/calibration observation used by the dendritic learners. Actual
// generator/LT-zone histories, LTZone.Output and LTZone.Potential are sampled;
// no analogue threshold crossing is substituted for a real spike. The raw
// input to the LT zone remains a separate AxoneNativeSample field.
// Caller prepares the requested pattern, resets the root at its current
// absolute clock, calculates it once per tick and advances time externally.
// No root Reset, Calculate, threshold edit or source edit occurs here.
class RDK_LIB_TYPE AxoneRecognitionCapture {
public:
    using Sink=std::function<void(const AxoneNativeSample&,const NativeRecognitionTrialSample&)>;
    AxoneRecognitionCapture();
    ~AxoneRecognitionCapture();
    void Begin(const AxoneNativeProbeBindings&,NativeRecognitionTrialRequest,Sink={});
    bool Observe();
    AxoneRecognitionCaptureResult Finish();
    bool Running() const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
    std::set<std::pair<std::string,std::string>> seenTrials;
};
}
