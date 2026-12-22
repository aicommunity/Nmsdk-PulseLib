#pragma once
#include "PacketBaselines.h"
#include "PacketLimits.h"
#include "AxoneLocalTimingRule.h"

// This interface has no schedule, class centre, sample identity or source graph.
// One decision follows a completed physical presentation or a completed pass.
// Individual stimulus times come exclusively from observed rising edges.
namespace NMSDK::TimeLearner::ShortPacket::Presentation {
using namespace Limits;
using State=Baseline::Model;
struct Observation {
    Events input,output;
    std::array<Events,4> arrivals;
    double early=0,late=0,tail=0;
    bool lastInput=false,lastOutput=false;
    std::array<bool,4> last{};
    int samples=0;
    void sample(bool source,bool spike,const std::array<bool,4>& paths,double voltage) {
        const int tick=samples++;
        check(std::isfinite(voltage),"presentation_voltage");
        if(source && !lastInput)input.push_back(tick);
        if(spike && !lastOutput)output.push_back(tick);
        lastInput=source;lastOutput=spike;
        for(int i=0;i<4;i++) {
            if(paths[i] && !last[i])arrivals[i].push_back(tick);
            last[i]=paths[i];
        }
        // The last physical event is detected, not forecast.
        double& peak=input.size()<4 ? early :
            tick<=input.back()+ResponseWindow ? late : tail;
        peak=std::max(peak,voltage);
    }
    void validate(bool axon) const {
        check(samples==DevelopmentSamples && input.size()==4 && output.empty(),"presentation_shape");
        if(axon)for(const auto& row:arrivals)check(row.size()==4,"presentation_path");
    }
};

inline State initial(bool axon) {
    State state;
    state.dendrite=!axon;
    state.a.delays={540,373,207,40};
    state.b.site=42;state.b.length=83;state.b.extension=126;state.b.contacts=1;
    return state;
}

struct Epoch {
    Calibration bounds;
    std::array<double,3> residual{};
    std::array<double,3> local{};
    std::array<int,3> localEvents{};
    int count=0;
    void add(const Observation& x,Label label,bool axon) {
        x.validate(axon);
        bounds.observe(count++,label,x.early,
            label==Label::Negative ? std::max(x.late,x.tail) : x.late);
        if(label!=Label::Positive)return;
        if(!axon) {
            for(int i=0;i<3;i++)residual[i]+=x.input.back()-x.input[i];
            return;
        }
        const int reference=x.arrivals[3].back();
        for(int i=0;i<3;i++) {
            residual[i]+=reference-x.arrivals[i][i];
            // Independent diagnostic. A single physical reference event is the
            // teacher. No teacher event is inferred from the nominal target.
            AxoneLocalTimingParameters parameters;
            parameters.desiredLead=0.;
            AxoneLocalTimingRule rule(parameters);
            std::size_t j=0;
            for(int k=0;k<x.samples;++k) {
                bool arrival=j<x.arrivals[i].size() && x.arrivals[i][j]==k;
                if(arrival)++j;
                if(arrival || k==reference)++localEvents[i];
                local[i]+=Frequency*rule.Observe(double(k)/Frequency,arrival,k==reference).delayIncrement;
            }
        }
    }
    double margin() const {
        check(bounds.positives && bounds.negatives && bounds.high+bounds.low>0,"presentation_classes");
        return (bounds.high-bounds.low)/(bounds.high+bounds.low);
    }
};

// The first structural correction uses measured time differences. The
// propagation rate is fixed for the 20 kHz class, without an inverse fit.
inline State align(State s,const Epoch& e) {
    check(e.bounds.positives>0,"presentation_no_positive");
    if(!s.dendrite) {
        for(int i=0;i<3;i++) {
            s.a.delays[i]+=int(std::round(e.residual[i]/e.bounds.positives));
            check(s.a.delays[i]>40 && s.a.delays[i]<1024 &&
                 (!i || s.a.delays[i-1]>s.a.delays[i]),"presentation_delay");
        }
    } else {
        const auto site=[&](int i){return 1+int(std::round(e.residual[i]/(4.*e.bounds.positives)));};
        s.b.site=site(2);s.b.length=site(1);s.b.extension=site(0);
        check(s.b.site>1 && s.b.length>s.b.site && s.b.extension>s.b.length &&
              s.b.extension<=512,"presentation_geometry");
    }
    return s;
}

inline std::array<int,3> layout(const State& s) {
    if(s.dendrite)return {s.b.extension,s.b.length,s.b.site};
    return {s.a.delays[0],s.a.delays[1],s.a.delays[2]};
}

// A single adjacent change is tested on identical measurements for each
// candidate. Each candidate gets a fresh physical graph and a new pass.
inline State adjacent(State s,int path,int delta) {
    check(path>=0 && path<3 && std::abs(delta)==1,"presentation_adjacent");
    if(s.dendrite) {
        int* slot[]={&s.b.extension,&s.b.length,&s.b.site};
        *slot[path]+=delta;
    } else s.a.delays[path]+=delta;
    const auto p=layout(s);
    check(p[0]>p[1] && p[1]>p[2] && p[2]>(s.dendrite?1:40) &&
          p[0]<=(s.dendrite?512:1024),"presentation_adjacent_bounds");
    return s;
}

inline State electrical(State s,int direction) {
    check(std::abs(direction)==1,"presentation_electrical");
    if(s.dendrite)s.b.distal+=direction*.001;
    else s.resistance[1]*=1.+direction*.01;
    return s;
}
} // namespace NMSDK::TimeLearner::ShortPacket::Presentation
