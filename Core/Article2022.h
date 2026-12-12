#pragma once

#include <array>
#include <cmath>

namespace NMSDK::Article2022 {

// SI units. Equations (2), (3), (5)-(7), doi:10.18500/0869-6632-2022-30-3-299-310.
// Only one of Ns independent somatic segments receives the dendritic chain.
// Identical synchronous synapses are represented by their total conductance.
struct Neuron {
    int ns = 1, nd = 0, synapses = 1;
    bool iaf = false, subthreshold = false;
    double gain = 1;
    // rho, ion contributions relative to rest along the chain, common feedback
    using State = std::array<double, 6>;
    State state{};
    bool firing = false;
    static constexpr double rest = -0.07, on = -0.055, off = -0.1;

    bool valid() const {
        return ns >= 1 && ns <= 4 && nd >= 0 && nd <= 3 &&
               synapses >= 1 && synapses <= 10 && std::isfinite(gain) && gain >= 0 && gain <= 1;
    }

    double voltage(const State &s) const {
        return rest + s[1+nd] / ns + s[5];
    }

    State rate(const State &s, double input) const {
        State f{};
        f[0] = (input - s[0]) / (input > 0 ? 0.001 : 0.005);
        const double g = gain * synapses * s[0] / 2e7;
        if (iaf) {
            f[1] = -s[1] / 0.01 + 0.07 * g / 250e-12;
            return f;
        }
        constexpr double tau = 1e7 * 1e-9;
        // The negative mechanism has resting contribution -1 V.
        // The positive one (+0.93 V) is unaffected by excitatory conductance.
        const double a = g * 1e7;
        const double feedback = firing ? 2.0 : 0.0;
        f[1] = (a - (1+a)*s[1] - (nd == 0 ? feedback : 0)) * (1+a) / tau;
        for (int i=1; i<=nd; ++i)
            f[i+1] = (s[i] - s[i+1] - (i == nd ? feedback : 0)) / tau;
        // Positive channel and negative channels of the remaining soma.
        f[5] = (-feedback * (2.0 - 1.0/ns) - s[5]) / tau;
        return f;
    }

    State advance(double dt, double input) const {
        auto shifted = [&](const State &f, double h) {
            State y = state;
            for (unsigned i=0; i<y.size(); ++i) y[i] += h*f[i];
            return y;
        };
        auto k1 = rate(state,input);
        auto k2 = rate(shifted(k1,dt/2),input);
        auto k3 = rate(shifted(k2,dt/2),input);
        auto k4 = rate(shifted(k3,dt),input);
        State y = state;
        for (unsigned i=0; i<y.size(); ++i)
            y[i] += dt*(k1[i]+2*k2[i]+2*k3[i]+k4[i])/6;
        return y;
    }

    // Return first upward crossing within this interval in seconds, or -1.
    double step(double dt, double input) {
        double elapsed = 0, spike = -1;
        while (elapsed < dt) {
            double lo = 0, hi = dt-elapsed;
            const auto next = advance(hi,input);
            auto crossed = [&](const State &s) {
                return firing ? voltage(s) <= off : voltage(s) >= on;
            };
            if (subthreshold || !crossed(next)) {
                state = next;
                break;
            }
            // Resolve relay switching inside a step (feedback can last < 0.5 ms).
            for (int j=0; j<32; ++j) {
                const double mid = (lo+hi)/2;
                if (crossed(advance(mid,input))) hi=mid; else lo=mid;
            }
            state = advance(hi,input);
            elapsed += hi;
            if (!firing && spike < 0) spike = elapsed;
            if (iaf) state[1] = off-rest;
            else firing = !firing;
        }
        return spike;
    }
};
} // namespace NMSDK::Article2022
