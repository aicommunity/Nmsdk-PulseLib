#pragma once
#include <cstddef>

namespace NMSDK::TimeLearner {

enum class AxoneLocalPairing { AllPairs, LastArrivalBeforeFeedback };

struct AxoneLocalTimingParameters {
    double traceTimeConstant = .01; // Seconds.
    double learningRate = .0001; // Seconds per dimensionless event update.
    double desiredLead = .001; // Arrival precedes the physical teacher by this many seconds.
    double feedbackLatency = 0.; // Declared latency of the feedback pathway.
    // Optional causal pairing for the delay proposal only. The receiver
    // continues to observe every terminal event.
    AxoneLocalPairing pairing = AxoneLocalPairing::AllPairs;
};

struct AxoneLocalTimingState {
    double time = 0.;
    double arrival = 0., arrivalAge = 0.;
    double feedback = 0., feedbackAge = 0.;
};

struct AxoneLocalTimingObservation {
    AxoneLocalTimingState beforeEvents;
    AxoneLocalTimingState afterEvents;
    double delayIncrement = 0.; // Unquantized proposal, not a physical graph edit.
};

// One local terminal: one arrival edge and one feedback edge per native tick.
// Each tick is supplied once, with coincident edges in the same batch.
// No target vector, pulse ordinal, receiver class or graph ownership is accepted.
class AxoneLocalTimingRule {
public:
    explicit AxoneLocalTimingRule(const AxoneLocalTimingParameters& parameters = {});
    const AxoneLocalTimingParameters& Parameters() const { return parameters; }
    AxoneLocalTimingState StateAt(double time) const;
    AxoneLocalTimingObservation Observe(double time, bool arrival, bool feedback);
    // Dynamics only; persistent physical delay belongs to the axon/model.
    void ResetDynamics(double time);
private:
    AxoneLocalTimingParameters parameters;
    AxoneLocalTimingState state;
    bool observed = false;
};

} // namespace NMSDK::TimeLearner
