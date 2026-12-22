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
    std::vector<TrainingPeak> contactPeaks;
    // Intervals measured on the two examples currently limiting separation.
    // A positive early peak can also set the lower bound. It is not a distractor.
    std::array<int,3> weakest{},distractor{};
    std::array<int,3> requiredArrival{},otherArrival{};
    bool negativeLimits=false;
    std::array<double,3> residual{};
    std::array<double,3> local{};
    std::array<int,3> localEvents{};
    int count=0;
    void add(const Observation& x,Label label,bool axon) {
        x.validate(axon);
        const int row=count++;
        bounds.observe(row,label,x.early,
            label==Label::Negative ? std::max(x.late,x.tail) : x.late);
        if(!axon) {
            contactPeaks.push_back({{x.input[0],x.input[1],x.input[2],x.input[3]},label,
                x.early,label==Label::Negative ? std::max(x.late,x.tail) : x.late});
            if(bounds.lowerRow==row)negativeLimits=label==Label::Negative;
            for(int i=0;i<3;i++) {
                const int lag=x.input.back()-x.input[i];
                if(bounds.upperRow==row)weakest[i]=lag;
                if(bounds.lowerRow==row)distractor[i]=lag;
            }
        }
        if(axon) {
            if(bounds.lowerRow==row)negativeLimits=label==Label::Negative;
            for(int i=0;i<3;i++) {
                const int time=x.arrivals[i][i]-x.arrivals[3].back();
                if(bounds.upperRow==row)requiredArrival[i]=time;
                if(bounds.lowerRow==row)otherArrival[i]=time;
            }
        }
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

// For a fixed span, move the contact whose input interval differs most
// between the limiting examples. Move towards the weak positive relative
// to the average positive delay, away from the negative. A second trial
// is allowed only after the one-section trial actually improves separation.
struct ContactMove {
    int path=-1, step=0;
};
inline ContactMove separatingMove(const Epoch& e) {
    if(!e.negativeLimits || !e.bounds.positives || e.bounds.low<e.bounds.high)return {};
    int path=1;
    const auto contrast=[&](int i){return e.weakest[i]-e.distractor[i];};
    if(std::abs(contrast(2))>std::abs(contrast(1)))path=2;
    const int diff=contrast(path);
    if(!diff)return {};
    const int sign=diff>0?1:-1;
    const double mean=e.residual[path]/e.bounds.positives;
    const int distance=int(std::round(sign*(e.weakest[path]-mean)/4.));
    return {path,sign*std::clamp(distance,1,3)};
}
inline bool canMove(const State& s,int path,int step) {
    if(!s.dendrite || path<1 || path>2 || !step || step < -3 || step>3)return false;
    auto sites=layout(s);
    sites[path]+=step;
    return sites[0]>sites[1] && sites[1]>sites[2] && sites[2]>1 && sites[0]<=512;
}
inline State moveContact(State s,int path,int step) {
    check(canMove(s,path,step),"presentation_contact_bounds");
    (path==1?s.b.length:s.b.site)+=step;
    return s;
}

// Keep the weakest two required and the strongest two unwanted responses.
// The second contrast resolves a tie at the first one. Timing differences
// suggest directions only: retention requires a measured physical pass.
struct ContactDirections {
    std::array<int,2> sign{};
    bool conflict=false;
};
inline ContactDirections directions(const Epoch& e) {
    ContactDirections result;
    if(!e.negativeLimits)return result;
    const auto shift=estimateShift(e.contactPeaks);
    if(shift.supported && e.bounds.low+shift.negative<e.bounds.high-shift.positive)return result;
    std::vector<const TrainingPeak*> accept,reject;
    for(const auto& row:e.contactPeaks)
        (row.label==Label::Positive?accept:reject).push_back(&row);
    std::stable_sort(accept.begin(),accept.end(),[](auto p,auto q){return p->after<q->after;});
    std::stable_sort(reject.begin(),reject.end(),[](auto p,auto q){
        return std::max(p->before,p->after)>std::max(q->before,q->after);
    });
    const auto lag=[](const TrainingPeak* p,int path){return p->ticks[3]-p->ticks[path];};
    for(int path=1;path<=2;++path) {
        int& sign=result.sign[path-1];
        for(int k=0;k<2;++k) {
            const auto pos=accept.at(k && accept.size()>1 ? 1 : 0);
            const auto neg=reject.at(k && reject.size()>1 ? 1 : 0);
            const auto dx=lag(pos,path)-lag(neg,path);
            if(sign*dx<0)result.conflict=true;
            if(!sign && dx)sign=dx>0?1:-1;
        }
        // Two pairs may coincide on one path. Use the nearest limiting
        // positive with a distinct lag before giving up on that coordinate.
        if(!sign)for(auto row:accept) {
            const auto dx=lag(row,path)-lag(reject.front(),path);
            if(dx){sign=dx>0?1:-1;break;}
        }
    }
    return result;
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

// Compare the limiting front times relative to the reference terminal.
// Matching fronts give no evidence in favour of a delay change.
inline std::vector<State> arrivalProbes(State origin,const Epoch& e) {
    std::vector<State> candidates;
    if(origin.dendrite || !e.negativeLimits || e.margin()>0.)return candidates;
    for(int path:{2,1}) {
        const int difference=e.otherArrival[path]-e.requiredArrival[path];
        if(!difference)continue;
        const int step=difference>0?1:-1;
        const int next=origin.a.delays[path]+step;
        if(next>=origin.a.delays[path-1] || next<=origin.a.delays[path+1])continue;
        origin=adjacent(origin,path,step);
        candidates.push_back(origin);
    }
    return candidates;
}

inline State electrical(State s,int direction) {
    check(std::abs(direction)==1,"presentation_electrical");
    if(s.dendrite)s.b.distal+=direction*.001;
    else s.resistance[1]*=1.+direction*.01;
    return s;
}
} // namespace NMSDK::TimeLearner::ShortPacket::Presentation
