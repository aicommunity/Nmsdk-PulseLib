#pragma once
#include "NPulseGenerator.h"
#include <cmath>
#include <cstdint>
#include <limits>

namespace NMSDK {
// Drive the existing pulse and pattern state machines from the integration
// grid. The environment clock has integer microseconds even at 32 kHz.
class NPulseGeneratorGrid final : public NPulseGeneratorTransit {
    double epoch=0., rate=0.;
    std::uint64_t ticks=0;
public:
    NPulseGeneratorGrid *New() override { return new NPulseGeneratorGrid; }
protected:
    bool AReset() override {
        if(!NPulseGeneratorTransit::AReset()) return false;
        epoch=ResetTime;
        ticks=0;
        rate=0.;
        return true;
    }
    bool ACalculate() override {
        const double hz=TimeStep;
        if(!std::isfinite(hz) || hz<=0.) return false;
        if(hz!=rate) {
            if(rate>0.) epoch+=static_cast<double>(ticks)/rate;
            ticks=0;
            rate=hz;
        }
        // Sample at the left endpoint. Count idle steps before a trigger.
        const double now=epoch+static_cast<double>(ticks)/rate;
        const double tolerance=4.*std::numeric_limits<double>::epsilon()*std::abs(now);
        if(!CalculateTransitAt(now,tolerance)) return false;
        ++ticks;
        return true;
    }
};
}
