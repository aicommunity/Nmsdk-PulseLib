#pragma once
#include "NSource.h"
#include <cmath>
#include <cstdint>

namespace NMSDK {
// One scalar output per source. Triples in SI units, half-open intervals.
// Read the integration grid directly, without cumulative rounding of microseconds.
class NPulseSchedule final : public NSource {
    std::uint64_t tick=0;
public:
    UProperty<std::vector<double>,NPulseSchedule,ptPubParameter> Pulses{"Pulses",this};
    NPulseSchedule* New() override {return new NPulseSchedule;}
protected:
    bool AReset() override {
        tick=0;
        Output.Assign(1,1,0.);
        const auto& p=Pulses.GetData();
        if(p.size()%3)return false;
        for(size_t i=0;i<p.size();i+=3)
            if(!std::isfinite(p[i]) || p[i]<0 || !std::isfinite(p[i+1]) ||
               p[i+1]<=0 || !std::isfinite(p[i+2]))return false;
        return NSource::AReset();
    }
    bool ACalculate() override {
        const double hz=TimeStep;
        if(!(hz>0))return false;
        const double now=double(tick++)/hz;
        const auto& p=Pulses.GetData();
        double v=0;
        for(size_t i=0;i+2<p.size();i+=3)
            if(now+1e-13>=p[i] && now+1e-13<p[i]+p[i+1])v+=p[i+2];
        Output(0,0)=v;
        return std::isfinite(v);
    }
};
}
