#pragma once
#include <cstddef>
#include <vector>

namespace NMSDK::TimeLearner {

// Threshold-crossing width, not FWHM of a membrane potential.
struct AxonePulseEvent {
    std::size_t onsetTick = 0;
    std::size_t endTick = 0; // First low sample; exclusive.
    double peak = 0.;
    bool rightCensored = false;
};

std::vector<AxonePulseEvent> ExtractAxonePulseEvents(
    const std::vector<double>& waveform, double threshold);

struct AxoneCertainEventPair {
    std::size_t input = 0;
    std::size_t output = 0;
    std::size_t lagTicks = 0;
};

struct AxoneConductionAssignment {
    std::size_t maximumMatched = 0;
    bool ambiguous = false;
    bool completeOneToOne = false;
    std::vector<AxoneCertainEventPair> certainPairs;
    // Every candidate in some maximum-cardinality order-preserving matching.
    std::vector<std::vector<std::size_t>> possibleOutputs;
    std::vector<std::vector<std::size_t>> possibleInputs;
    std::vector<bool> inputCanBeUnmatched;
    std::vector<bool> outputCanBeUnmatched;
};

// Temporal association only. Does not establish causal conduction or learning.
// Bounds are declared before capture, not fitted to the current response.
// Reports all maximum-cardinality possibilities instead of greedy matching.
AxoneConductionAssignment AssignAxoneConductionEvents(
    const std::vector<AxonePulseEvent>& inputs,
    const std::vector<AxonePulseEvent>& outputs,
    std::size_t minimumLagTicks, std::size_t maximumLagTicks);

} // namespace NMSDK::TimeLearner
