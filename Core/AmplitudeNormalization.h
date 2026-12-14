#pragma once
#include <cmath>

namespace NMSDK { namespace amplitude {

enum Mode { Legacy = 0, NearestAmplitude = 1, NotAboveTarget = 2 };
enum Action { RemoveAndFinish = -2, Finish = 0, Add = 2 };

inline bool ValidMode(int mode) { return mode >= Legacy && mode <= NotAboveTarget; }
inline bool ValidTolerance(double value) { return std::isfinite(value) && value >= 0.; }

// Unlike division by the magnitude, this also handles the initial zero.
inline bool Crossed(double current, double previous)
{
    return (current > 0. && previous < 0.) || (current < 0. && previous > 0.);
}

// Counts grow one by one. Removing the last synapse ends the search.
// Legacy deliberately compares against the shifted target before subtraction.
inline Action Decide(int mode, double tolerance, double peak, double target,
                     int count, bool havePrevious, double previousError)
{
    if (mode == Legacy)
        return peak < target + 0.000005 ? Add : RemoveAndFinish;

    const double error = peak - target;
    if (mode == NotAboveTarget && error > 0.)
        return count > 1 ? RemoveAndFinish : Finish;
    if (std::fabs(error) <= tolerance)
        return Finish;
    if (error < 0.)
        return Add;
    if (havePrevious && Crossed(error, previousError) && error <= -previousError)
        return Finish; // On a tie keep the current structure.
    return count > 1 ? RemoveAndFinish : Finish;
}

}} // namespace NMSDK::amplitude
