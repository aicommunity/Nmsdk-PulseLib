#pragma once
#include "AutonomousShortPacket.h"

namespace NMSDK { namespace TimeLearner { namespace ShortPacket {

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
    const auto& worst=rises[r.initial.worst];
    // Choose the inner path with the largest signed displacement relative
    // to the final arrival. One directed tick only. Do not shift the origin.
    int path=0, change=0;
    for(int j:{1,2}) {
        int relative=(worst[j]-rises[0][j])-(worst[3]-rises[0][3]);
        if(std::abs(relative)>std::abs(change)) {path=j;change=relative;}
    }
    if(path) {
        auto q=a.delays;
        // A common displacement can shift the maximum into another tick.
        // Shift the two inner delays together only for an unresolved joint
        // foil and a common direction relative to the fourth stem onset.
        const int last=worst[3]-rises[0][3];
        const int second=worst[1]-rises[0][1]-last;
        const int third=worst[2]-rises[0][2]-last;
        if(r.initial.worst==7 && r.initial.high-r.initial.low<=2*Reserve &&
           second==third && std::abs(second)==1) {
            q[1]+=second;
            q[2]+=third;
        } else {
            q[path]+=change>0?1:-1;
        }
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
    // Bounded projections of one linearization, not repeated model fits.
    // The last inequality moves the next sample above the current maximum.
    for(int pass=0;pass<150;++pass) {
        for(int i=0;i<10;++i){
            auto a=slope[i];
            const double deficit=(i==9?3.e-7:1.5e-7)-origin[i]-dot(a,x);
            if(deficit>0 && dot(a,a)>1.e-25)
                for(int j=0;j<3;++j)x[j]+=deficit*a[j]/dot(a,a);
        }
        x[0]=std::clamp(x[0],1000*(.98-b.middle),1000*(1.02-b.middle));
        x[1]=std::clamp(x[1],1000*(.96-b.distal),1000*(1.04-b.distal));
        x[2]=std::clamp(x[2],std::max(-20.,1000*(b.resistance/86e6-1)),20.);
    }
    for(int i=0;i<10;++i)
        if(origin[i]+dot(slope[i],x)<=0)return false;
    auto q=model(x);
    auto y=response(q,src,true);
    const int next=peak(y,base.anchor-60,base.anchor+61);
    q.isolatedOffset=next-base.anchor;
    q.amplitudeError=y[next]-base.reference;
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

inline Stability refineBranch(Packet target,Branch& b) {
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
    r.finish();
    b.threshold=r.final.threshold();
    return r;
}
}}}
