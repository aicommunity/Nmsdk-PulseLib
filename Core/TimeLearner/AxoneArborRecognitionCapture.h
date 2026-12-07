#pragma once
#include "AxoneArborReadout.h"
#include "NativeRecognitionTrial.h"

namespace NMSDK::TimeLearner {
struct AxoneArborRecognitionRecipient {
    std::string receiverId;
    NativeRecognitionTrialRequest trial;
};
struct AxoneArborRecognitionRequest {
    AxoneArborReadoutRequest physical;
    // Exactly the actual binding order. Labels may differ between recipients;
    // the source pattern, sample ID and physical window must be identical.
    std::vector<AxoneArborRecognitionRecipient> recipients;
    std::uint64_t maximumNativeScalars=16000000;
    unsigned maximumNativeEvents=200000;
};
struct AxoneArborRecognitionResult {
    AxoneArborReadoutResult physical;
    std::vector<NativeRecognitionTrialObservation> observations;
    bool captureComplete=false;
    std::uint64_t nativeScalars=0;
    unsigned nativeEvents=0;
};
// Joint passive acquisition for scientific P8 Cal/Test. Samples actual native
// generator/LTZone histories, LTZone.Output and LTZone.Potential for EVERY
// physical receiver during ONE shared root window. Raw LT input is separate.
// No threshold selection, classification, training or inferred output spikes.
//
// Queue is read-only and records reset generations. The caller must then Reset
// the WHOLE root at its current absolute clock before Begin; it alone performs
// Calculate/time advancement. Each request carries one common full packet;
// receiver labels never select source events. The caller durably records the
// returned complete observations and must keep Cal/Test projections separate.
class RDK_LIB_TYPE AxoneArborRecognitionCapture {
public:
    using Sink=std::function<void(const AxoneArborSample&,
        const std::vector<NativeRecognitionTrialSample>&)>;
    AxoneArborRecognitionCapture();
    ~AxoneArborRecognitionCapture();
    AxoneArborRecognitionCapture(const AxoneArborRecognitionCapture&)=delete;
    AxoneArborRecognitionCapture& operator=(const AxoneArborRecognitionCapture&)=delete;
    void Queue(const AxoneArborBindings&,AxoneArborRecognitionRequest,Sink={});
    void Begin();
    bool Observe();
    AxoneArborRecognitionResult Finish(const std::string& reason="window_closed");
    bool Queued()const;
    bool Running()const;
private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
    std::set<std::pair<std::string,std::string>> seenTrials;
};
}
