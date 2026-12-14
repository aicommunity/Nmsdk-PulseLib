#pragma once
#include <cmath>

namespace NMSDK {
namespace detail {
// Exact leaky integrator with constant current during one interval.
// Times are relative to its left boundary, in seconds.
struct IaFInterval {
    double voltage;
    double first = -1.;
    double period = 0.;
    double count = 0.;
};

inline IaFInterval integrateIaF(double v, double equilibrium, double tau,
                                double reset, double threshold, double dt) {
    const auto evolve = [=](double initial, double duration) {
        return initial + (initial-equilibrium)*std::expm1(-duration/tau);
    };
    IaFInterval result{evolve(v,dt)};
    if (v < threshold && equilibrium <= threshold) return result;
    const auto crossing = [=](double initial) {
        return tau*std::log1p((threshold-initial)/(equilibrium-threshold));
    };
    const double first = v >= threshold ? 0. : crossing(v);
    if (first > dt) return result;
    result.first = first;
    result.count = 1.;
    double remaining = dt-first;
    if (equilibrium > threshold) {
        result.period = crossing(reset);
        if (remaining >= result.period && result.period > 0.) {
            result.count += std::floor(remaining/result.period);
            remaining = std::fmod(remaining,result.period);
        }
    }
    result.voltage = evolve(reset,remaining);
    return result;
}
} // namespace detail
} // namespace NMSDK
