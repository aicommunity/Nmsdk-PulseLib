#include "AxoneConductionObservation.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
void Require(bool valid, const char* reason)
{
    if(!valid) throw std::invalid_argument(reason);
}

void Ordered(const std::vector<AxonePulseEvent>& events)
{
    for(std::size_t index = 0; index < events.size(); ++index) {
        const auto& value = events[index];
        Require(value.endTick > value.onsetTick && std::isfinite(value.peak),
                "invalid_axone_pulse_event");
        if(index > 0)
            Require(events[index-1].endTick <= value.onsetTick &&
                    events[index-1].onsetTick < value.onsetTick &&
                    !events[index-1].rightCensored, "unordered_axone_pulse_events");
    }
}
} // namespace

std::vector<AxonePulseEvent> ExtractAxonePulseEvents(
    const std::vector<double>& waveform, double threshold)
{
    Require(std::isfinite(threshold), "nonfinite_axone_event_threshold");
    std::vector<AxonePulseEvent> result;
    bool high = false;
    for(std::size_t tick = 0; tick < waveform.size(); ++tick) {
        const double value = waveform[tick];
        Require(std::isfinite(value), "nonfinite_axone_waveform");
        if(value > threshold) {
            if(!high) result.push_back({tick, tick+1, value, false});
            else result.back().peak = std::max(result.back().peak, value);
            high = true;
        } else if(high) {
            result.back().endTick = tick;
            high = false;
        }
    }
    if(high) {
        result.back().endTick = waveform.size();
        result.back().rightCensored = true;
    }
    return result;
}

AxoneConductionAssignment AssignAxoneConductionEvents(
    const std::vector<AxonePulseEvent>& inputs,
    const std::vector<AxonePulseEvent>& outputs,
    std::size_t minimumLagTicks, std::size_t maximumLagTicks)
{
    Require(!inputs.empty(), "missing_axone_input_events");
    Require(minimumLagTicks <= maximumLagTicks, "invalid_axone_lag_bounds");
    Ordered(inputs);
    Ordered(outputs);
    const auto n = inputs.size(), m = outputs.size();
    constexpr std::size_t maximumCells = 4*1024*1024;
    constexpr std::size_t maximumEvents = 65536;
    Require(n < maximumEvents && m < maximumEvents &&
            n+1 <= maximumCells/(m+1), "axone_assignment_capacity_exceeded");
    const std::size_t columns = m+1, cells = (n+1)*columns;
    std::vector<std::size_t> forward(cells, 0), backward(cells, 0);
    const auto cell = [columns](std::size_t i, std::size_t j) { return i*columns+j; };
    const auto edge = [&](std::size_t i, std::size_t j) {
        if(outputs[j].onsetTick < inputs[i].onsetTick) return false;
        const auto lag = outputs[j].onsetTick-inputs[i].onsetTick;
        return lag >= minimumLagTicks && lag <= maximumLagTicks;
    };
    for(std::size_t i = 0; i < n; ++i)
        for(std::size_t j = 0; j < m; ++j) {
            auto& value = forward[cell(i+1,j+1)];
            value = std::max(forward[cell(i,j+1)], forward[cell(i+1,j)]);
            if(edge(i,j)) value = std::max(value, forward[cell(i,j)]+1);
        }
    for(std::size_t i = n; i-- > 0;)
        for(std::size_t j = m; j-- > 0;) {
            auto& value = backward[cell(i,j)];
            value = std::max(backward[cell(i+1,j)], backward[cell(i,j+1)]);
            if(edge(i,j)) value = std::max(value, backward[cell(i+1,j+1)]+1);
        }

    AxoneConductionAssignment result;
    result.maximumMatched = forward[cell(n,m)];
    result.possibleOutputs.resize(n);
    result.possibleInputs.resize(m);
    result.inputCanBeUnmatched.assign(n, false);
    result.outputCanBeUnmatched.assign(m, false);
    for(std::size_t i = 0; i < n; ++i)
        for(std::size_t j = 0; j < m; ++j)
            if(edge(i,j) && forward[cell(i,j)]+1+backward[cell(i+1,j+1)] == result.maximumMatched) {
                result.possibleOutputs[i].push_back(j);
                result.possibleInputs[j].push_back(i);
            }
    for(std::size_t i = 0; i < n; ++i)
        for(std::size_t j = 0; j <= m; ++j)
            if(forward[cell(i,j)]+backward[cell(i+1,j)] == result.maximumMatched) {
                result.inputCanBeUnmatched[i] = true;
                break;
            }
    for(std::size_t j = 0; j < m; ++j)
        for(std::size_t i = 0; i <= n; ++i)
            if(forward[cell(i,j)]+backward[cell(i,j+1)] == result.maximumMatched) {
                result.outputCanBeUnmatched[j] = true;
                break;
            }
    for(std::size_t i = 0; i < n; ++i) {
        const auto& possible = result.possibleOutputs[i];
        if(possible.size() > 1 || (!possible.empty() && result.inputCanBeUnmatched[i]))
            result.ambiguous = true;
        if(possible.size() != 1 || result.inputCanBeUnmatched[i]) continue;
        const auto j = possible.front();
        if(result.possibleInputs[j].size() == 1 && !result.outputCanBeUnmatched[j])
            result.certainPairs.push_back({i,j,outputs[j].onsetTick-inputs[i].onsetTick});
    }
    for(std::size_t j = 0; j < m; ++j)
        if(result.possibleInputs[j].size() > 1 ||
           (!result.possibleInputs[j].empty() && result.outputCanBeUnmatched[j]))
            result.ambiguous = true;
    result.completeOneToOne = result.maximumMatched == n && n == m &&
                              result.certainPairs.size() == n && !result.ambiguous;
    return result;
}

} // namespace NMSDK::TimeLearner
