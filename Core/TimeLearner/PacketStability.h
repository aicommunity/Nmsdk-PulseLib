#pragma once
#include "AutonomousShortPacket.h"
#include "PacketLimits.h"

namespace NMSDK { namespace TimeLearner { namespace ShortPacket {

// Measured bounds for a labelled family. The old Separation::observe
// assumes that only row zero is positive and is kept for archived models.
inline void observeLabelled(Limits::Calibration& bounds, int i, Limits::Label label,
                            const Curve& v) {
    constexpr int end=520+Limits::ResponseWindow+1;
    check(v.size()>=end,"packet_short_response");
    const double early=v[peak(v,0,520)];
    const double late=v[peak(v,520,label==Limits::Label::Positive?end:int(v.size()))];
    bounds.observe(i,label,early,late);
}

// Separate from the calibration panel. The last row tests a common shift of
// the two internal pulses: a third rise can also move the last stem rise.
using StabilityPanel = std::array<Packet,8>;
inline StabilityPanel stabilityPanel(Packet target) {
    auto base=panel(target);
    StabilityPanel p;
    std::copy(base.begin(),base.end(),p.begin());
    p.back()=target;
    ++p.back()[1]; ++p.back()[2];
    check(valid(p.back()),"invalid joint shift");
    return p;
}

struct Stability {
    Separation initial, final;
    int proposals=0;
    static double margin(const Separation& s) {
        return (s.high-s.low)/(s.high+s.low);
    }
    void finish() const {
        check(final.high-final.low>2*Reserve,"unstable training response");
    }
};

// Express displacement in the frame of the fourth stem onset. The
// limiting foil need not be the last row of the training panel.
inline Packet onsetCorrection(Packet goal, Packet other, bool unresolved) {
    const int last=other[3]-goal[3];
    const int second=other[1]-goal[1]-last;
    const int third=other[2]-goal[2]-last;
    Packet step{};
    if(unresolved && second==third && std::abs(second)==1) {
        step[1]=step[2]=second;
    } else if(second || third) {
        int path=std::abs(second)>=std::abs(third)?1:2;
        step[path]=(path==1?second:third)>0?1:-1;
    }
    return step;
}

inline Stability refineAxon(Packet target,Axon& a) {
    auto p=stabilityPanel(target);
    std::array<Packet,8> rises;
    for(int i=0;i<8;++i) {
        rises[i]=stem(p[i],a).rise;
        check(!i || rises[i]!=rises[0],"indistinguishable stem responses");
    }
    auto score=[&](Packet delays) {
        Separation s;
        for(int i=0;i<8;++i) s.observe(soma(rises[i],delays),i);
        return s;
    };
    Stability r;
    r.initial=r.final=score(a.delays);
    auto step=onsetCorrection(rises[0],rises[r.initial.worst],
                              r.initial.high-r.initial.low<=2*Reserve);
    if(step[1] || step[2]) {
        auto q=a.delays;
        q[1]+=step[1];
        q[2]+=step[2];
        if(q[0]>q[1] && q[1]>q[2] && q[2]>q[3]) {
            auto s=score(q);
            ++r.proposals;
            if(Stability::margin(s)>Stability::margin(r.final)) {
                a.delays=q;
                r.final=s;
            }
        }
    }
    r.finish();
    a.threshold=r.final.threshold();
    return r;
}

// On a paired branch only, predict one correction of the two propagation
// times and middle conductance. Coordinates are in thousandths. Each gap
// is measured relative to the margin already achieved on the full panel.
inline bool reduceIsolatedOffset(Packet target, Branch& b, Stability& r, Packet originalGuard) {
    if(!b.paired || b.extension || b.isolatedOffset>=-2)return false;
    auto p=stabilityPanel(target);
    auto src=transmitter(target,1400);
    const auto base=initial(target,src,true);
    const int k=base.anchor+b.isolatedOffset;
    check(k>0 && k+1<int(src.size()),"isolated offset");
    const auto guard=earlyMaximum(p[6],b);
    const double ratio=Stability::margin(r.final);
    auto model=[&](Point x){
        Branch q=b;
        q.middle+=.001*x[0];
        q.distal+=.001*x[1];
        q.resistance=int(std::round(b.resistance/(1+.001*x[2])));
        return q;
    };
    auto gaps=[&](Branch q){
        std::array<double,10> g{};
        double high=0;
        for(int i=0;i<9;++i) {
            auto y=response(q,transmitter(i==8?guard:p[i],1400));
            if(!i)high=y[peak(y,520)];
            g[i]=high*(1-ratio)/(1+ratio)-y[peak(y,0,i?1400:520)];
        }
        auto y=response(q,src,true);
        g[9]=y[k+1]-y[k];
        return g;
    };
    const auto origin=gaps(b);
    std::array<Point,10> slope{};
    for(int j=0;j<3;++j) {
        Point unit{};unit[j]=.1;
        auto y=gaps(model(unit));
        for(int i=0;i<10;++i)slope[i][j]=(y[i]-origin[i])/.1;
    }
    Point x{};
    auto project=[&](const std::array<double,10>& intercept,int passes,double upper) {
        for(int pass=0;pass<passes;++pass) {
            for(int i=0;i<10;++i){
                auto a=slope[i];
                const double deficit=(i==9?3.e-7:1.5e-7)-intercept[i]-dot(a,x);
                if(deficit>0 && dot(a,a)>1.e-25)
                    for(int j=0;j<3;++j)x[j]+=deficit*a[j]/dot(a,a);
            }
            x[0]=std::clamp(x[0],1000*(.98-b.middle),1000*(1.02-b.middle));
            x[1]=std::clamp(x[1],1000*(.96-b.distal),1000*(1.04-b.distal));
            x[2]=std::clamp(x[2],std::max(-20.,1000*(b.resistance/86e6-1)),upper);
        }
        for(int i=0;i<10;++i)
            if(intercept[i]+dot(slope[i],x)<=0)return false;
        return true;
    };
    // If the original trust region is exhausted, estimate the nonlinear
    // residual once along the predicted direction. Keep the same slopes.
    // On a long paired branch the two limiting foils may require
    // opposite distal changes. At the conductance limit first set the
    // proximal delay from the isolated slope, then equalise the two
    // tightest bounds on the distal delay. Do not iterate over sites.
    auto balanceDelays=[&]() {
        if(target[2]-target[1]<=60 || slope[9][0]<=1.e-14)return false;
        x[2]=30.;
        x[0]=(1.5e-7-origin[9]-x[2]*slope[9][2])/slope[9][0];
        if(!std::isfinite(x[0]) || std::abs(b.middle+.001*x[0]-1)>.02)return false;
        double lower=1000*(.96-b.distal), upper=1000*(1.04-b.distal);
        for(int i=0;i<9;++i) {
            double remaining=origin[i]+slope[i][0]*x[0]+slope[i][2]*x[2];
            if(slope[i][1]>1.e-14)lower=std::max(lower,-remaining/slope[i][1]);
            else if(slope[i][1]<-1.e-14)upper=std::min(upper,-remaining/slope[i][1]);
            else if(remaining<=0)return false;
        }
        if(!(lower<upper))return false;
        x[1]=(lower+upper)/2;
        return true;
    };
    bool balanced=false;
    if(!project(origin,150,20.)) {
        bool solved=x[2]>=20. && project(origin,1200,30.);
        if(solved) {
            auto measured=gaps(model(x));
            for(int i=0;i<10;++i)measured[i]-=dot(slope[i],x);
            solved=project(measured,1200,30.);
        }
        if(!solved) {
            if(!balanceDelays())return false;
            balanced=true;
        }
    }
    auto q=model(x);
    auto y=response(q,src,true);
    const int next=peak(y,base.anchor-60,base.anchor+61);
    q.isolatedOffset=next-base.anchor;
    q.amplitudeError=y[next]-base.reference;
    if(balanced && std::abs(q.amplitudeError)>=std::abs(b.amplitudeError))return false;
    ++r.proposals;
    if(std::abs(q.isolatedOffset)>=std::abs(b.isolatedOffset))return false;
    Separation s;
    for(int i=0;i<8;++i)s.observe(response(q,transmitter(p[i],Samples)),i);
    s.observe(response(q,transmitter(guard,Samples)),8);
    if(originalGuard!=guard)s.observe(response(q,transmitter(originalGuard,Samples)),9);
    auto moved=earlyMaximum(p[6],q);
    if(moved!=originalGuard && moved!=guard)
        s.observe(response(q,transmitter(moved,Samples)),10);
    if(Stability::margin(s)<ratio || s.high-s.low<=2*Reserve)return false;
    r.final=s;
    q.threshold=s.threshold();
    b=q;
    return true;
}

// Before the last input, an identical three-pulse prefix cannot tell
// whether a fourth pulse will arrive. Learn a provisional match only.
// The physical output and its threshold are never triggered by this cue.
struct PrefixFit {
    static constexpr int first=490, second=510;
    double v1=0, v2=0, radius=0, omitted=0;
    int omittedTick=0;
    bool matches(double a,double b) const {
        return radius>0 && std::hypot(a-v1,b-v2)<radius;
    }
};
inline PrefixFit prefixFit(Packet target,const Branch& b) {
    auto p=stabilityPanel(target);
    auto absent=target;
    absent[3]=Samples+1;
    auto u=response(b,transmitter(absent,Samples));
    PrefixFit f;
    f.v1=u[PrefixFit::first];f.v2=u[PrefixFit::second];
    f.omittedTick=peak(u);f.omitted=u[f.omittedTick];
    double nearest=1.;
    for(size_t i=1;i<p.size();++i) {
        const auto v=response(b,transmitter(p[i],PrefixFit::second+1));
        nearest=std::min(nearest,std::hypot(v[PrefixFit::first]-f.v1,
                                           v[PrefixFit::second]-f.v2));
    }
    if(nearest>2.e-10)f.radius=nearest/2;
    return f;
}
// A pair of pulses straddling the normal third input can concentrate
// excitation at the middle contact, replacing the lost second tip response.
// Use the shortest admissible pair centred there, independent of test data.
inline Packet middlePair(Packet t) {
    return {t[0],t[2]-20,t[2]+20,t[3]};
}
inline void protectMiddlePair(Packet t, Branch& b, Stability& r, bool rebalance=true) {
    if(b.extension || b.paired || t[1]-t[0]>=t[2]-t[1])return;
    const auto probe=middlePair(t);
    if(!valid(probe) || probe[1]-t[1]<=20)return;
    const auto p=stabilityPanel(t);
    const auto guard=earlyMaximum(p[6],b);
    const auto pair=transmitter(probe,1400);
    const auto target=transmitter(t,1400);
    const auto gap=[&](const Branch& q){
        const auto v=response(q,target),w=response(q,pair);
        return v[peak(v,520)]-w[peak(w)];
    };
    const double separation=gap(b);
    if(separation>=r.final.high-r.final.low && separation>2*Reserve)return;
    Branch q=b;
    if(separation<=2*Reserve) {
        // Estimate the increase in shared tip conductance required to
        // reject the pair. Keep the original threefold conductance limit.
        q.sharedResistance=int(std::round(b.sharedResistance/1.001));
        const double slope=(gap(q)-separation)/.001;
        check(slope>0,"middle pair sensitivity");
        const double change=1.15*(r.final.high-r.final.low-separation)/slope;
        q.sharedResistance=std::max(int(std::ceil(86e6/3)),int(std::round(b.sharedResistance/(1+change))));
        // The extra tip current changes the relative gains for a one-tick
        // shift of pulse two. Re-centre the distal delay on the two neighbours.
        auto balance=[&](const Branch& model){
            const auto left=response(model,transmitter(p[1],1400));
            const auto right=response(model,transmitter(p[3],1400));
            return left[peak(left)]-right[peak(right)];
        };
        for(int pass=0;rebalance && pass<3;++pass) {
            double diff=balance(q);
            if(std::abs(diff)<1.e-8)break;
            auto next=q;
            next.distal+=.0001;
            const double rate=(balance(next)-diff)/.0001;
            check(std::abs(rate)>1.e-10,"middle pair delay");
            q.distal=std::clamp(q.distal-diff/rate,.96,1.04);
        }
        ++r.proposals;
    }
    Separation full;
    for(int i=0;i<8;++i)full.observe(response(q,transmitter(p[i],Samples)),i);
    full.observe(response(q,transmitter(guard,Samples)),8);
    const auto moved=earlyMaximum(p[6],q);
    if(moved!=guard)full.observe(response(q,transmitter(moved,Samples)),9);
    full.observe(response(q,transmitter(probe,Samples)),12);
    check(full.high-full.low>2*Reserve && Stability::margin(full)>=Stability::margin(r.initial),
          "middle pair constraints");
    r.final=full;
    b=q;
}
inline Stability refineBranch(Packet target,Branch& b,PrefixFit* cue=nullptr) {
    auto p=stabilityPanel(target);
    // Keep an extra early maximum from the original learner as a constraint.
    const auto guard=earlyMaximum(p[6],b);
    auto margins=[&](Branch q,Separation& s,int count) {
        std::array<double,9> v{};
        for(int i=0;i<9;++i) {
            Packet t=i<8?p[i]:guard;
            auto y=response(q,transmitter(t,count));
            s.observe(y,i);
            v[i]=s.high-y[peak(y,0,i?count:520)];
        }
        return v;
    };
    Stability r;
    const auto original=b;
    auto gaps=margins(b,r.initial,Samples);
    r.final=r.initial;
    // The local isolated peak is independent of the distal delay and tip gain.
    // Balance the limiting two constraints instead of saturating gain alone.
    if(!b.extension) {
        auto probe=b;
        probe.distal+=.0001;
        Separation tmp;
        auto shifted=margins(probe,tmp,1400);
        const int active=r.initial.worst;
        double slope=(shifted[active]-gaps[active])/.0001;
        if(std::abs(slope)>1e-12) {
            double sign=slope>0?1.:-1.;
            double step=std::min(.001,sign>0 ? 1.04-b.distal : b.distal-.96);
            for(int i=0;i<9;++i) {
                double relative=sign*(slope-(shifted[i]-gaps[i])/.0001);
                if(relative>1e-12)
                    step=std::min(step,(gaps[i]-gaps[active])/relative);
            }
            if(step>1e-10) {
                probe.distal=b.distal+sign*step;
                Separation s;
                margins(probe,s,1400);
                ++r.proposals;
                if(Stability::margin(s)>Stability::margin(r.final)) {
                    b=probe;
                    r.final=s;
                }
            }
        }
    }
    // Confirm the winning proposal over the entire window, including any
    // displacement of the early maximum.
    Separation full;
    margins(b,full,Samples);
    auto next=earlyMaximum(p[6],b);
    if(next!=guard) full.observe(response(b,transmitter(next,Samples)),9);
    if(Stability::margin(full)<Stability::margin(r.initial)) {
        b=original;
        full=r.initial;
    }
    r.final=full;
    reduceIsolatedOffset(target,b,r,guard);
    protectMiddlePair(target,b,r);
    // A trained receptor must remain silent also after an omitted fourth
    // input. Include the peak over the complete omission window in the
    // floor inherited by automatic calibration, not just the first 520 ticks.
    const auto fit=prefixFit(target,b);
    if(fit.omitted>r.final.low) {
        r.final.low=fit.omitted;
        r.final.worst=11;
        check(r.final.high-r.final.low>2*Reserve &&
              Stability::margin(r.final)>=Stability::margin(r.initial),
              "omission defeats branch separation");
    }
    if(cue)*cue=fit;
    r.finish();
    b.threshold=r.final.threshold();
    return r;
}
}}}
