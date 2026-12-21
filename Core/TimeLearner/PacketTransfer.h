#pragma once
#include "PacketSelective.h"

namespace NMSDK::TimeLearner::ShortPacket::Transfer {
// Four equal conductances at each original site. A transfer changes
// attachment only. The derivative is taken with respect to the number
// of extra distal contacts transferred, at one transfer in each group.
struct Layout {
    int site=0,length=0,direction=0,moved=0;
    int end() const { return length+(direction>0); }
    int count(int j) const {
        return j==1?4:j==site?3:j==site+direction?1:
               j==length?4-moved:j==length+direction?moved:0;
    }
    void validate() const {
        check((direction==1 || direction==-1) && site>2 && length-site>2 &&
              end()<=512 && moved>=1 && moved<=4,"transfer geometry");
    }
};

struct Trace {Curve y,dy;};
inline Trace signal(const Layout& b,Packet t) {
    auto x=transmitter(t,Samples);
    Trace z{Curve(x.size()),Curve(x.size())};
    for(int j=b.end();j>=0;--j) {
        const double g=b.count(j)*1.e7/Selective::UnitResistance;
        const double dg=((j==b.length+b.direction)-(j==b.length))*1.e7/Selective::UnitResistance;
        double v=0,dv=0;
        for(size_t k=0;k<x.size();++k) {
            double u=g*x[k], h=1.+u, du=dg*x[k];
            const double a=z.y[k]+u-h*v;
            dv+=.2*(du*a+h*(z.dy[k]+du-du*v-h*dv));
            v+=.2*h*a;
            z.y[k]=v;
            z.dy[k]=dv;
        }
    }
    return z;
}

struct Fit {
    Layout layout;
    Stability quality;
    int originalEdits=0;
    double lower=0,upper=0;
};

inline Fit fit(Packet t) {
    const auto base=Baseline::fit(t,false,1);
    const auto& b=base.model.b;
    auto p=stabilityPanel(t);
    const auto& s=base.quality.initial;
    const int d=p[s.worst][1]-t[1];
    check(s.high-s.low<=2*Reserve && std::abs(d)==1 && d==p[s.worst][2]-t[2] &&
          !b.extension && b.contacts==1,"no joint transfer");
    Fit f;
    f.originalEdits=base.model.acceptedEdits;
    f.quality.initial=s;
    f.layout={b.site,b.length,d,1};
    f.layout.validate();
    // Strict inequalities. Clip to a finite superset of the physical
    // domain [0,3] before converting an endpoint to an integer.
    double lo=-1,hi=4,top=0,deriv=0;
    Separation first;
    for(int i=0;i<8;i++) {
        const auto z=signal(f.layout,p[i]);
        first.observe(z.y,i);
        if(!i){top=first.high;deriv=z.dy[first.tick];}
        int k=peak(z.y,0,i?Samples:520);
        const double gap=top-z.y[k],slope=deriv-z.dy[k];
        if(slope>0)lo=std::max(lo,(2*Reserve-gap)/slope);
        else if(slope<0)hi=std::min(hi,(2*Reserve-gap)/slope);
        else check(gap>2*Reserve,"transfer flat constraint");
    }
    check(lo<hi && lo<3 && hi>0,"empty transfer interval");
    const int n=int(std::floor(lo))+1;
    check(n==int(std::ceil(hi))-1 && n>=0 && n<=3,"nonunique transfer");
    f.lower=lo;f.upper=hi;
    f.layout.moved+=n;
    f.layout.validate();
    f.quality.proposals=1+int(n!=0);
    if(!n)f.quality.final=first;
    else for(int i=0;i<8;i++)f.quality.final.observe(signal(f.layout,p[i]).y,i);
    return f;
}
} // namespace NMSDK::TimeLearner::ShortPacket::Transfer
