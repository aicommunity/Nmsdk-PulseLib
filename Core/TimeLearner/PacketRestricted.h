#pragma once
#include "PacketBaselines.h"

// D323 and A264. The only input to either search is the target packet.
namespace NMSDK::TimeLearner::ShortPacket::Restricted {
using Pair=std::array<double,2>;
using Losses=std::array<double,8>;

// Equal fronts matter only across opposite required decisions for the
// onset-driven contacts. This diagnostic never discards a candidate.
inline std::pair<int,int> opposingFronts(const Limits::Panel& panel,const Axon& axon) {
    std::vector<Packet> fronts;
    for(const auto& row:panel.rows) {
        const auto rise=stem(row.ticks,axon).rise;
        for(int i=0;i<int(fronts.size());++i)
            if(panel.rows[i].expected!=row.expected && fronts[i]==rise)
                return {i,int(fronts.size())};
        fronts.push_back(rise);
    }
    return {-1,-1};
}

struct Fit {
    Baseline::Model model;
    Stability quality;
    int collision=0;
    Packet original{},competing{};
};

// Positive gaps mean a late maximum greater than all forbidden maxima.
// The local maximisation uses 1600 ticks, followed by full verification.
inline Losses gaps(const Branch& b,const StabilityPanel& p) {
    Losses v{};
    double high=0;
    for(int i=0;i<8;++i) {
        auto y=response(b,transmitter(p[i],1600));
        if(!i)high=y[peak(y,520)];
        v[i]=high-y[peak(y,0,i?1600:520)];
    }
    return v;
}

inline double minimum(const Losses& v){return *std::min_element(v.begin(),v.end());}

// A clipping step retains conductance increments for which the linearised
// response satisfies a given lower bound. No grid of resistor settings.
inline void clip(std::vector<Pair>& polygon,double a,double b,double c) {
    if(polygon.empty())return;
    std::vector<Pair> next;
    auto value=[&](Pair x){return a*x[0]+b*x[1]+c;};
    Pair x=polygon.back();
    double u=value(x);
    for(Pair y:polygon) {
        const double v=value(y);
        if((u<0)!=(v<0)) {
            const double t=u/(u-v);
            next.push_back({x[0]+t*(y[0]-x[0]),x[1]+t*(y[1]-x[1])});
        }
        if(v>=0)next.push_back(y);
        x=y;u=v;
    }
    polygon.swap(next);
}

inline Pair direction(Pair g,double radius,Losses now,Losses dx,Losses dy) {
    const double l=std::max(-radius,1.-g[0]),r=std::min(radius,10.-g[0]);
    const double d=std::max(-radius,1.-g[1]),u=std::min(radius,3.-g[1]);
    double lo=minimum(now),hi=lo;
    for(int i=0;i<8;++i) {
        dx[i]=(dx[i]-now[i])/.001;
        dy[i]=(dy[i]-now[i])/.001;
        hi=std::max(hi,now[i]+radius*(std::abs(dx[i])+std::abs(dy[i])));
    }
    Pair best{};
    for(int step=0;step<40;++step) {
        const double bound=(lo+hi)*.5;
        std::vector<Pair> region{{l,d},{r,d},{r,u},{l,u}};
        for(int i=0;i<8;++i)clip(region,dx[i],dy[i],now[i]-bound);
        if(region.empty()){hi=bound;continue;}
        lo=bound;
        best={};
        for(auto point:region)for(int j=0;j<2;++j)best[j]+=point[j]/region.size();
    }
    return best;
}

inline Fit resistive(Packet t) {
    Fit result;
    auto& m=result.model;
    m.dendrite=true;
    auto& b=m.b;
    b=initial(t,transmitter(t,1400),false).start;
    check(!b.extension && b.middle==1 && b.distal==1,"shared contact required");
    auto& s=result.quality;
    const auto p=stabilityPanel(t);
    s.initial=Baseline::measure(m,t,Samples);
    auto now=gaps(b,p);
    double radius=.25;
    for(int k=0;k<14;++k) {
        const Pair g{86.e6/b.resistance,86.e6/b.sharedResistance};
        auto at=[&](Pair step){
            Branch q=b;
            q.resistance=int(std::round(86.e6/(g[0]+step[0])));
            q.sharedResistance=int(std::round(86.e6/(g[1]+step[1])));
            return q;
        };
        auto move=direction(g,radius,now,gaps(at({.001,0}),p),gaps(at({0,.001}),p));
        Branch candidate=at(move);
        candidate.resistance=std::clamp(candidate.resistance,8600000,86000000);
        candidate.sharedResistance=std::clamp(candidate.sharedResistance,28666667,86000000);
        if(candidate.resistance==b.resistance && candidate.sharedResistance==b.sharedResistance)break;
        const auto trial=gaps(candidate,p);
        ++s.proposals;
        if(minimum(trial)>minimum(now)) {
            now=trial;b=candidate;++m.acceptedEdits;
        } else radius*=.5;
    }
    s.final=Baseline::measure(m,t,Samples);
    return result;
}

// Stem pulse widths can differ. The pinned 25 pF receiver uses
// NPulseSynapse::UsePulseSignal on all four paths. Equal starts drive
// identical synaptic timers after any fixed relays. Different starts do
// not guarantee separation. This test is invalid for level-driven inputs.
inline int collision(Packet t,Packet& goal,Packet& foil) {
    const auto p=stabilityPanel(t);
    goal=stem(t,Axon{}).rise;
    for(int i=1;i<8;++i)if(stem(p[i],Axon{}).rise==goal) {
        foil=p[i];return i;
    }
    return 0;
}
inline Fit conditional(Packet t) {
    Fit result;
    result.collision=collision(t,result.original,result.competing);
    if(!result.collision) {
        auto regular=Baseline::fit(t,true,1);
        result.model=regular.model;
        result.quality=regular.quality;
        return result;
    }
    auto& a=result.model.a;
    a=trainAxon(t,true);
    result.quality=refineAxon(t,a);
    for(auto p:stabilityPanel(t))
        check(Baseline::signal(result.model,p)==soma(stem(p,a).rise,a.delays),"unit path mismatch");
    return result;
}
} // namespace NMSDK::TimeLearner::ShortPacket::Restricted
