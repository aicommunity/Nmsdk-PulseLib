#pragma once
#include "NativeCompositeTrainingRecord.h"
#include "FinalVerification.h"

namespace NMSDK::TimeLearner {
// Bind the measured maximum to the actual first full trial. Clock values
// corroborate the indices; no inverse timestamp conversion is permitted.
inline std::optional<SamplePlateau> NativeSamplePlateau(const VerificationProtocol& protocol,
        const std::vector<NativeCompositeRawTrial>& trials,const ResponseMaximum& peak,double originTime) {
    const auto rule=TimingRuleFor(protocol);
    if(!rule)return {};
    if(trials.empty())throw std::invalid_argument("sample_grid_missing_full_trial");
    const auto& full=trials.front();
    const auto& samples=full.samples;
    if(!full.actual.stimulusProfile || full.actual.stimulusProfile->frequencyHz!=rule->frequency ||
       full.actual.maximumSampleGap!=protocol.maximumSampleGap || peak.firstSample>peak.lastSample ||
       peak.lastSample>=samples.size() || samples.TimeAt(peak.firstSample)!=peak.time ||
       samples.TimeAt(peak.lastSample)!=peak.plateauEnd)
        throw std::invalid_argument("sample_grid_unbound_maximum");
    std::optional<std::size_t> origin;
    samples.ForEachStimulus([&](std::size_t i,const auto& event) {
        if(event.id!=protocol.originStimulusId)return;
        if(origin || event.time!=originTime || samples.TimeAt(i)!=event.time)
            throw std::invalid_argument("sample_grid_origin_mismatch");
        origin=i;
    });
    if(!origin || *origin>peak.firstSample)throw std::invalid_argument("sample_grid_missing_origin");
    // Validate the callback cadence independently of the tolerance decision.
    // Reject dropped/duplicated frames and clocks that cannot resolve a tick.
    const double period=1./rule->frequency;
    double previous=samples.TimeAt(0);
    for(std::size_t i=1;i<samples.size();++i) {
        const double current=samples.TimeAt(i);
        const double rounding=64.*std::numeric_limits<double>::epsilon()*
            std::max({1.,std::fabs(previous),std::fabs(current)});
        if(!(current>previous) || rounding>=period/2 || std::fabs(current-previous-period)>rounding)
            throw std::invalid_argument("sample_grid_nonuniform_clock");
        previous=current;
    }
    return SamplePlateau{*origin,peak.firstSample,peak.lastSample,rule->frequency};
}
}
