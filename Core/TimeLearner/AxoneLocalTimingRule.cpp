#include "AxoneLocalTimingRule.h"
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool value, const char* reason)
{ if(!value) throw std::invalid_argument(reason); }

void Finite(const AxoneLocalTimingState& state)
{
    Need(std::isfinite(state.time) && std::isfinite(state.arrival) && std::isfinite(state.arrivalAge) &&
         std::isfinite(state.feedback) && std::isfinite(state.feedbackAge),
         "nonfinite_axone_local_trace");
}
}

AxoneLocalTimingRule::AxoneLocalTimingRule(const AxoneLocalTimingParameters& value)
    : parameters(value)
{
    Need((value.pairing==AxoneLocalPairing::AllPairs ||
          value.pairing==AxoneLocalPairing::LastArrivalBeforeFeedback) &&
         std::isfinite(value.traceTimeConstant) && value.traceTimeConstant > 0. &&
         std::isfinite(value.learningRate) && value.learningRate >= 0. &&
         std::isfinite(value.desiredLead) && value.desiredLead >= 0. &&
         std::isfinite(value.feedbackLatency) && value.feedbackLatency >= 0. &&
         std::isfinite(value.desiredLead+value.feedbackLatency) &&
         std::isfinite((value.desiredLead+value.feedbackLatency)/value.traceTimeConstant),
         "invalid_axone_local_timing_parameters");
    ResetDynamics(0.);
}

void AxoneLocalTimingRule::ResetDynamics(double time)
{
    Need(std::isfinite(time) && time >= 0., "invalid_axone_local_reset_time");
    state = AxoneLocalTimingState{};
    state.time = time;
    observed = false;
}

AxoneLocalTimingState AxoneLocalTimingRule::StateAt(double time) const
{
    Need(std::isfinite(time) && time >= state.time, "axone_local_clock_moved_backwards");
    const double elapsed = time-state.time;
    const double age = elapsed/parameters.traceTimeConstant;
    const double decay = std::exp(-age);
    AxoneLocalTimingState result;
    result.time = time;
    if(decay != 0.) {
        // This order avoids inf*0 for a very large elapsed time or trace.
        const double ageDecay = age*decay;
        result.arrival = state.arrival*decay;
        result.arrivalAge = state.arrivalAge*decay+state.arrival*ageDecay;
        result.feedback = state.feedback*decay;
        result.feedbackAge = state.feedbackAge*decay+state.feedback*ageDecay;
    }
    Finite(result);
    return result;
}

AxoneLocalTimingObservation AxoneLocalTimingRule::Observe(double time, bool arrival, bool feedback)
{
    Need(!observed || time > state.time, "axone_local_tick_must_be_batched_once");
    const auto before = StateAt(time);
    const double lead = (parameters.desiredLead+parameters.feedbackLatency)/parameters.traceTimeConstant;
    double update = 0.;
    const bool lastOnly = parameters.pairing==AxoneLocalPairing::LastArrivalBeforeFeedback;
    if(lastOnly) {
        // A coincident event supersedes any older arrival. Once used, an
        // arrival cannot be paired again. Later arrivals wait for new feedback.
        if(feedback && parameters.learningRate != 0.)
            update = (arrival ? -lead : before.arrivalAge-lead*before.arrival)*parameters.learningRate;
    } else if(parameters.learningRate != 0.) {
        if(feedback) update += before.arrivalAge-lead*before.arrival;
        if(arrival) update -= before.feedbackAge+lead*before.feedback;
        if(arrival && feedback) update -= lead;
        update *= parameters.learningRate;
    }
    auto after = before;
    if(lastOnly) {
        if(arrival || feedback) {
            after.arrival = feedback ? 0. : 1.;
            after.arrivalAge = 0.;
        }
    } else {
        after.arrival += arrival ? 1. : 0.;
        after.feedback += feedback ? 1. : 0.;
    }
    Finite(after);
    Need(std::isfinite(update), "nonfinite_axone_local_delay_proposal");
    state = after;
    observed = true;
    return {before, after, update};
}

} // namespace NMSDK::TimeLearner
