#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "NPulseSynapse.h"

// Starting structure of NNeuronLearner from the discrete model itself.
// One pass along a chain of dendrite segments gives the response of every
// length at once: segment n of the chain is the first segment of a dendrite
// of length n, so each segment also drives a soma segment of its own.
namespace NMSDK { namespace discrete_start {

struct Segment { double resistance = 0., resting = 0., capacity = 0.; };

struct Model
{
    Segment dendrite, soma;
    double drive = -1., offset = 1.;              // resting potentials of both channels
    double firstResistance = 0., stepResistance = 0., weight = 1.;
    double secretion = 0., dissociation = 0.;     // time constants, in steps
    int pulse = 0;                                // synaptic pulse, in steps
    bool inhibited = false, clipped = false;      // presynaptic inhibition
    double inhibition = 0.;
    double rate = 0.;                             // steps per second
    int window = 0;                               // one presentation, in steps
    bool somaFirst = false;                       // NNeuronLearner::HistoricalCompatibility
    int maxLength = 1;

    bool Valid() const
    {
        auto positive = [](double v) { return std::isfinite(v) && v > 0.; };
        auto segment = [&](const Segment& s) {
            return positive(s.resistance) && positive(s.resting) && positive(s.capacity);
        };
        return segment(dendrite) && segment(soma) && positive(firstResistance)
            && positive(stepResistance) && positive(weight) && positive(secretion)
            && positive(dissociation) && positive(rate) && pulse > 0 && window > pulse
            && maxLength > 0 && std::isfinite(drive) && std::isfinite(offset);
    }
};

struct Response { double amplitude = 0.; int tick = 0; };

// The step of NPulseChannel::ACalculate2 for an excitatory channel at rest feedback.
inline double Advance(double out, double input, double g, const Segment& s, double rate)
{
    const double r = out > input ? s.resting : s.resistance;
    return out + (input - out * (1. + g * r)) / (s.capacity / (g + 1. / r) * rate);
}

// Responses of the soma for lengths 1..length with the given number of synapses.
inline std::vector<Response> Respond(const Model& m, int synapses, int length)
{
    auto conductance = [&](double resistance, double p, bool active) {
        const double unit = m.inhibited && m.inhibition > 0. ? 4. * m.inhibition / resistance : 1. / resistance;
        const double g = m.inhibited
            ? PresynapticInhibitionConductance(unit, m.inhibition, p, active, m.clipped) : unit * p;
        return std::max(0., g) * m.weight;
    };
    std::vector<double> dendrite(length, m.drive), soma(length, m.drive);
    std::vector<Response> result(length);
    double p = 0.;
    for (int tick = 0; tick < m.window; ++tick)
    {
        const bool active = tick < m.pulse;
        p += active ? (1. - p) / m.secretion : -p / m.dissociation;
        const double g = conductance(m.firstResistance, p, active)
                       + (synapses - 1) * conductance(m.stepResistance, p, active);
        auto somas = [&]() {
            for (int n = 0; n < length; ++n)
                soma[n] = Advance(soma[n], dendrite[n], 0., m.soma, m.rate);
        };
        auto segment = [&](int n) {
            dendrite[n] = n ? Advance(dendrite[n], dendrite[n - 1], 0., m.dendrite, m.rate)
                            : Advance(dendrite[n], m.drive, g, m.dendrite, m.rate);
        };
        // A segment computed before its source sees the value of the previous step.
        if (m.somaFirst)
        {
            somas();
            for (int n = length - 1; n >= 0; --n) segment(n);
        }
        else
        {
            for (int n = 0; n < length; ++n) segment(n);
            somas();
        }
        for (int n = 0; n < length; ++n)
            if (soma[n] + m.offset >= result[n].amplitude)
                result[n] = {soma[n] + m.offset, tick};
    }
    return result;
}

struct Entry { int synapses = 1; double amplitude = 0.; double lag = 0.; };

// For each length: the number of synapses with the amplitude nearest to that of
// one segment with one synapse, and the delay of its peak relative to that branch.
inline std::vector<Entry> Table(const Model& m, int length)
{
    const int kMaxSynapses = 1000;
    std::vector<Entry> table(length);
    std::vector<Response> previous;
    Response reference;
    for (int synapses = 1; synapses <= kMaxSynapses; ++synapses)
    {
        const auto current = Respond(m, synapses, length);
        if (synapses == 1) reference = current[0];
        bool pending = false;
        for (int n = 0; n < length; ++n)
        {
            const double a = current[n].amplitude;
            // An explicit step diverges at a very large conductance.
            if (!std::isfinite(a) || a > std::fabs(m.offset)) return table;
            if (synapses == 1 || std::fabs(a - reference.amplitude)
                                     < std::fabs(table[n].amplitude - reference.amplitude))
                table[n] = {synapses, a, (current[n].tick - reference.tick) / m.rate};
            pending = pending || a < reference.amplitude;
        }
        if (!pending) break;
    }
    return table;
}

struct Structure { std::vector<int> lengths, synapses; double reference = 0.; };

// delays: compensation required of each branch, in seconds.
inline bool Find(const Model& m, const std::vector<double>& delays, Structure& result)
{
    if (!m.Valid() || delays.empty()) return false;
    const double longest = *std::max_element(delays.begin(), delays.end());
    if (!std::isfinite(longest)) return false;
    int length = std::min(m.maxLength, 16);
    auto table = Table(m, length);
    while (length < m.maxLength && table.back().lag < longest)
    {
        length = length > m.maxLength / 2 ? m.maxLength : 2 * length;
        table = Table(m, length);
    }
    result = Structure();
    result.reference = table[0].amplitude;
    if (!(result.reference > 0.)) return false;
    for (double delay : delays)
    {
        size_t best = 0;
        for (size_t n = 1; n < table.size(); ++n)
            if (std::fabs(table[n].lag - delay) < std::fabs(table[best].lag - delay)) best = n;
        result.lengths.push_back(static_cast<int>(best) + 1);
        result.synapses.push_back(table[best].synapses);
    }
    return true;
}

}} // namespace NMSDK::discrete_start
