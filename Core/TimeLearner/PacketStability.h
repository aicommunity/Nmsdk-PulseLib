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
        q[path]+=change>0?1:-1;
        if(q[path-1]>q[path] && q[path]>q[path+1]) {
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
    r.finish();
    b.threshold=full.threshold();
    return r;
}
}}}
