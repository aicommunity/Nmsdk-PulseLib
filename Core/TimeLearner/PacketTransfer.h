#pragma once
#include "PacketSelective.h"

namespace NMSDK::TimeLearner::ShortPacket::Transfer {
// Four equal conductances at each original site. A transfer changes
// attachment only. The derivative is taken with respect to the number
// of extra distal contacts transferred, at one transfer in each group.
struct Layout {
    int site=0,length=0,direction=0,moved=0,units=4,middleMoved=0;
    int mid() const { return middleMoved ? middleMoved : units/4; }
    double nominal() const { return units*86e6; }
    int end() const { return length+(direction>0); }
    int count(int j) const {
        return j==1?units:j==site?units-mid():j==site+direction?mid():
               j==length?units-moved:j==length+direction?moved:0;
    }
    void validate() const {
        check((direction==1 || direction==-1) && site>2 && length-site>2 &&
              end()<=512 && mid()>0 && mid()<units && (units==4 || units==8) && moved>=1 && moved<=units,"transfer geometry");
    }
};

struct Trace {Curve y,dy,middle;};
inline Trace signal(const Layout& b,Packet t,bool both=false) {
    auto x=transmitter(t,Samples);
    Trace z{Curve(x.size()),Curve(x.size()),Curve(both?x.size():0)};
    for(int j=b.end();j>=0;--j) {
        const double g=b.count(j)*1.e7/b.nominal();
        const double dg=((j==b.length+b.direction)-(j==b.length))*1.e7/Selective::UnitResistance;
        const double dm=((j==b.site+b.direction)-(j==b.site))*1.e7/Selective::UnitResistance;
        double v=0,dv=0,m=0;
        for(size_t k=0;k<x.size();++k) {
            double u=g*x[k], h=1.+u, du=dg*x[k];
            const double a=z.y[k]+u-h*v;
            dv+=.2*(du*a+h*(z.dy[k]+du-du*v-h*dv));
            if(both) {
                const double de=dm*x[k];
                m+=.2*(de*a+h*(z.middle[k]+de-de*v-h*m));
                z.middle[k]=m;
            }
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

// Only this failure permits extrapolation. Geometry and nonunique
// solutions must never cause a retry at another scale.
struct EmptyInterval final : std::invalid_argument {
    EmptyInterval():std::invalid_argument("empty transfer interval"){}
};

inline Fit fit(Packet t,const Baseline::Proposal& base) {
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
    if(!(lo<hi && lo<3 && hi>0))throw EmptyInterval();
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
inline Fit fit(Packet t) {return fit(t,Baseline::fit(t,false,1));}
// D403. Same initial group conductances. Work in half units throughout
// the physical graph. One half-step back after an overshoot only.
inline Fit halfStep(Packet t) {
    auto f=fit(t);
    const auto& s=f.quality.final;
    const auto d=f.layout.direction;
    check(s.high-s.low<=2*Reserve && s.worst==(d>0?1:3) && f.layout.moved>1,
          "no transfer overshoot");
    f.layout.units=8;
    f.layout.moved=2*f.layout.moved-1;
    f.layout.validate();
    const auto p=stabilityPanel(t);
    f.quality.final=Separation{};
    ++f.quality.proposals;
    for(int i=0;i<8;i++)f.quality.final.observe(signal(f.layout,p[i]).y,i);
    return f;
}
// D415. Estimate the two displacements jointly. One local correction is
// allowed if the limiting second-pulse shift reverses after extrapolation.
struct Translation {
    Fit fit;
    double tip=0,middle=0;
    int origin=0,steps=0;
    bool corrected=false;
};
inline Translation translate(Packet t,const Baseline::Proposal& base) {
    const auto& b=base.model.b;
    auto p=stabilityPanel(t);
    const auto& s=base.quality.initial;
    const int d=p[s.worst][1]-t[1];
    check(s.high-s.low<=2*Reserve && std::abs(d)==1 && d==p[s.worst][2]-t[2] &&
          !b.extension && b.contacts==1,"no joint translation");
    Translation r;
    auto& f=r.fit;
    f.originalEdits=base.model.acceptedEdits;
    f.quality.initial=s;
    auto& q=f.layout;
    q={b.site,b.length,d,1};
    q.validate();
    // Equalise the two maxima for each single-pulse pair. Derivatives
    // of signal() use a single contact as the unit, not a whole group.
    struct Peak {double h,x,y;};
    std::array<Peak,4> v{};
    for(int i=1;i<=4;++i) {
        const auto z=signal(q,p[i],true);
        const int k=peak(z.y);
        v[i-1]={z.y[k],z.dy[k],z.middle[k]};
    }
    const auto a=v[0].x-v[2].x, b1=v[0].y-v[2].y, h=v[2].h-v[0].h;
    const auto c=v[3].x-v[1].x, e=v[3].y-v[1].y, g=v[1].h-v[3].h;
    double det=a*e-b1*c;
    check(det!=0,"singular contact system");
    r.tip=1+(h*e-b1*g)/det;
    r.middle=1+(a*g-h*c)/det;
    check(r.tip>=4.5 && r.tip<=4.*512 && r.middle>=.5 && r.middle<3.5,
          "translation outside domain");
    r.origin=b.length;
    r.steps=int(std::floor(r.tip+.5));
    q.length+=d*((r.steps-1)/4);
    q.moved=(r.steps-1)%4+1;
    q.middleMoved=int(std::floor(r.middle+.5));
    q.validate();
    auto& outcome=f.quality.final;
    double top=0,deriv=0;
    // Initial linearization, translated layout, optional local correction.
    f.quality.proposals=2;
    double lo=-1,hi=5;
    for(int i=0;i<8;i++) {
        const auto z=signal(q,p[i]);
        outcome.observe(z.y,i);
        if(!i){top=outcome.high;deriv=z.dy[outcome.tick];}
        const int k=peak(z.y,0,i?Samples:520);
        const double gap=top-z.y[k],slope=deriv-z.dy[k];
        if(slope>0)lo=std::max(lo,q.moved+(2*Reserve-gap)/slope);
        else if(slope<0)hi=std::min(hi,q.moved+(2*Reserve-gap)/slope);
        else if(gap<=2*Reserve)hi=-1;
    }
    // Clip to physical candidates before any conversion to an integer.
    f.lower=std::min(5.,lo);
    f.upper=std::max(-1.,hi);
    if(outcome.high-outcome.low>2*Reserve || outcome.worst!=(d>0?1:3))return r;
    const int n=std::max(0,int(std::floor(f.lower))+1);
    if(n!=std::min(4,int(std::ceil(f.upper))-1) || n==q.moved)return r;
    // Zero transfers and four transfers use the same occupied section
    // after moving the origin one step back.
    if(!n){q.length-=d;q.moved=4;}else q.moved=n;
    q.validate();
    ++f.quality.proposals;
    r.corrected=true;
    outcome=Separation{};
    for(int i=0;i<8;i++)outcome.observe(signal(q,p[i]).y,i);
    return r;
}
inline Translation translate(Packet t) {return translate(t,Baseline::fit(t,false,1));}

// D421. A rejected split leaves the initial geometry unchanged. Reuse
// the measured proposal, including its limiting training input.
inline bool jointShift(Packet t,const Baseline::Proposal& base) {
    const auto& s=base.quality.initial;
    const auto& b=base.model.b;
    const auto other=stabilityPanel(t)[s.worst];
    int d=other[1]-t[1];
    return s.high-s.low<=2*Reserve && std::abs(d)==1 && d==other[2]-t[2] &&
           b.contacts==1 && !b.extension;
}
struct Unsplit {
    int site,length;
    static constexpr int units=4;
    int end() const {return length;}
    int count(int j) const {return j==1 || j==site || j==length ? units : 0;}
    double nominal() const {return Selective::UnitResistance;}
};

// D424. Signed displacements are in quarters of one cable section.
// Negative integer division truncates toward zero. The remainder moves
// contacts to the adjacent section in the direction of the displacement.
struct ContactGroup {
    int pos=0, quarters=0;
    int first() const {return pos+quarters/4;}
    int last() const {return first()+(quarters%4>0)-(quarters%4<0);}
    int count(int j) const {
        int n=std::abs(quarters%4);
        return (j==first() ? 4-n : 0)+(j==last() ? n : 0);
    }
    int moved() const {return std::min(4,std::abs(quarters));}
    int lo() const {return std::min(first(),last());}
    int hi() const {return std::max(first(),last());}
};

struct Displacement {
    ContactGroup tip,mid;
    static constexpr int units=4;
    int end() const {return tip.hi();}
    int count(int j) const {return tip.count(j)+mid.count(j)+units*(j==1);}
    double nominal() const {return Selective::UnitResistance;}
    int edits() const {return tip.moved()+mid.moved();}
    int extra() const {
        return tip.hi()!=tip.lo() && mid.hi()!=mid.lo() ? mid.hi() : 0;
    }
    void validate() const {
        check(mid.pos>2 && mid.pos+2<tip.pos && tip.pos<512 && tip.hi()<=512 &&
              mid.lo()>1 && tip.lo()>mid.hi(),"packet_displacement_order");
    }
};

// At the original position the derivatives use opposite half contacts
// one section on either side. The final waveform uses integer counts only.
struct DisplacedSignal {Curve y,u,v;};
inline DisplacedSignal displacedSignal(Packet t,const Displacement& b,bool derivative=false) {
    auto x=transmitter(t,Samples);
    DisplacedSignal p{Curve(x.size()),Curve(x.size()),Curve(x.size())};
    const double g=1.e7/Selective::UnitResistance;
    const auto slope=[&](int origin,int j){
        return .5*g*((j==origin+1)-(j==origin-1));
    };
    for(int j=b.end()+int(derivative);j>=0;--j) {
        const double a=g*b.count(j);
        double v=0,du=0,dv=0;
        for(size_t k=0;k<x.size();++k) {
            double u=a*x[k], h=1+u, e=p.y[k]+u-h*v;
            if(derivative) {
                auto advance=[&](double z,double y,double m){
                    return z+.2*(m*e+h*(y+m*(1-v)-h*z));
                };
                du=advance(du,p.u[k],slope(b.tip.pos,j)*x[k]);
                dv=advance(dv,p.v[k],slope(b.mid.pos,j)*x[k]);
                p.u[k]=du; p.v[k]=dv;
            }
            v+=.2*h*e;
            p.y[k]=v;
        }
    }
    return p;
}

struct SignedFit {
    Displacement layout;
    Stability quality;
    double tip=0,middle=0;
};
inline bool singleShift(const Baseline::Proposal& f) {
    const auto& b=f.model.b;
    auto& s=f.quality.final;
    return s.high-s.low<=2*Reserve && s.worst>=1 && s.worst<=4 &&
           f.quality.proposals==1 && b.contacts==1 && !b.extension &&
           b.site>2 && b.length<512 && b.length>b.site+2;
}
inline SignedFit estimateDisplacement(Packet t,const Baseline::Proposal& base) {
    check(singleShift(base),"packet_displacement_case");
    const auto p=stabilityPanel(t);
    const auto& b=base.model.b;
    SignedFit f;
    auto& q=f.layout;
    q={{b.length,0},{b.site,0}};
    struct Point {double h,x,y;};
    std::array<Point,4> v{};
    for(int i=1;i<=4;++i) {
        auto z=displacedSignal(p[i],q,true);
        int k=peak(z.y);
        v[i-1]={z.y[k],z.u[k],z.v[k]};
    }
    auto a=v[0].x-v[2].x, b1=v[0].y-v[2].y, h=v[2].h-v[0].h;
    auto c=v[3].x-v[1].x, e=v[3].y-v[1].y, g=v[1].h-v[3].h;
    double det=a*e-b1*c;
    check(det!=0,"packet_displacement_singular");
    f.tip=(h*e-b1*g)/det;
    f.middle=(a*g-h*c)/det;
    check(std::abs(f.tip)<2048 && std::abs(f.middle)<2048,"packet_displacement_bounds");
    return f;
}
inline SignedFit displace(Packet t,const Baseline::Proposal& base) {
    auto f=estimateDisplacement(t,base);
    auto& q=f.layout;
    const auto p=stabilityPanel(t);
    q.tip.quarters=int(std::round(f.tip));
    q.mid.quarters=int(std::round(f.middle));
    q.validate();
    f.quality.initial=base.quality.initial;
    f.quality.proposals=base.quality.proposals+1;
    for(int i=0;i<8;i++)f.quality.final.observe(displacedSignal(p[i],q).y,i);
    return f;
}
// D444. Three equal conductances split into eight physical contacts each.
// Only the two distal attachment groups move, by at most one section.
struct CloseGroups {
    static constexpr int units=8;
    int length=0,site=0,tip=0,mid=0;
    int end() const {return length+(tip>0)-(tip==-units);}
    double nominal() const {return units*86e6;}
    int edits() const {return std::abs(tip)+std::abs(mid);}
    static int group(int j,int pos,int n) {
        if(j==pos)return units-std::abs(n);
        return (j==pos+(n>0)-(n<0))?std::abs(n):0;
    }
    int count(int j) const {
        return group(j,length,tip)+group(j,site,mid)+units*(j==1);
    }
    int extra() const {
        return tip && mid && std::abs(tip)<units && std::abs(mid)<units ?
               site+(mid>0)-(mid<0) : 0;
    }
    void validate() const {
        check(site>2 && site+2<length && length<512 && std::abs(tip)<=units &&
              std::abs(mid)<=units,"packet_close_groups");
    }
    Curve signal(Packet t) const {
        auto x=transmitter(t,Samples);
        Curve y(x.size());
        for(int j=end();j>=0;--j) {
            const double g=count(j)*1.e7/nominal();
            double v=0;
            for(size_t k=0;k<y.size();++k) {
                const double u=g*x[k];
                v+=.2*(1+u)*(y[k]+u-(1+u)*v);
                y[k]=v;
            }
        }
        return y;
    }
};

struct CloseFit {
    CloseGroups layout;
    Stability quality;
    double tip=0,middle=0;
};

inline CloseFit closeStructural(Packet t) {
    check(t[2]-t[1]<=60,"packet_close_interval");
    Branch proximal;
    proximal.site=1;
    auto y=response(proximal,transmitter(t,1400),true);
    const int anchor=peak(y,t[3]),third=peak(y,t[2],t[3]);
    check(third>t[2] && third+1<t[3] && y[third]>std::max(y[third-1],y[third+1]),
          "unresolved third reference");
    Baseline::Proposal base;
    auto& m=base.model;
    m.dendrite=true;
    m.b=innerContactGeometry(t,anchor,third);
    auto& s=base.quality;
    s.initial=s.final=Baseline::measure(m,t,Samples);
    s.proposals=1;
    CloseFit f;
    auto& q=f.layout;
    q={m.b.length,m.b.site,0,0};
    q.validate();
    f.quality.initial=s.initial;
    if(s.final.high-s.final.low<=2*Reserve) {
        const auto d=estimateDisplacement(t,base);
        // d is in quarters of a section. One physical contact now weighs 1/8.
        f.tip=d.tip*2;
        f.middle=d.middle*2;
        q.tip=int(std::round(f.tip));
        q.mid=int(std::round(f.middle));
        q.validate();
        ++s.proposals;
    }
    f.quality.proposals=s.proposals;
    const auto p=stabilityPanel(t);
    for(int i=0;i<8;i++)f.quality.final.observe(q.signal(p[i]),i);
    return f;
}
} // namespace NMSDK::TimeLearner::ShortPacket::Transfer
