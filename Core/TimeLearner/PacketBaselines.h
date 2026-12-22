#pragma once
#include "PacketStability.h"

// Restricted families fixed before C15. The standalone equation reference in
// Scripts/StructTrain/TimeLearner remains an independent regression oracle.
namespace NMSDK::TimeLearner::ShortPacket::Baseline {
using Weights = std::array<double,4>;
struct Model {
    Branch b;
    Axon a;
    Weights resistance{86e6,86e6,86e6,86e6};
    bool dendrite=false;
    int acceptedEdits=0;
};
// Each link relays its incoming event on the following tick. DelayTime
// is not fitted. These independent virtual chains are not NAxoneSegment.
inline Curve chain(const Model& m,Packet t,int samples) {
    auto front=stem(t,m.a).rise;
    Curve v(samples);
    for(int path=0;path<4;++path) {
        auto arrival=front;
        check(m.a.delays[path]>0 && m.a.delays[path]<1024,"length");
        for(int link=0;link<m.a.delays[path]+40;++link)
            for(int& k:arrival)++k;
        double transmitter=0,dendrite=0,body=0;
        for(int k=0;k<samples;++k) {
            bool pulse=false;
            for(int j:arrival)pulse|=j<=k && k<j+20;
            transmitter+=(pulse-transmitter)/20.;
            const double load=(1./m.resistance[path])*transmitter*1e7;
            dendrite+=.2*(1+load)*(load-(1+load)*dendrite);
            body+=.2*(dendrite-body);
            v[k]+=body/4;
        }
    }
    return v;
}
inline Curve signal(const Model& m,Packet t,int n=Samples) {
    return m.dendrite ? response(m.b, transmitter(t,n)) : chain(m,t,n);
}
inline Separation measure(const Model& m,Packet t,int n) {
    Separation s;
    auto p=stabilityPanel(t);
    for(int i=0;i<8;i++)s.observe(signal(m,p[i],n),i);
    return s;
}
inline double margin(const Model& m,Packet t) {
    return Stability::margin(measure(m,t,1600));
}
// Nominal D construction. Estimate site from the isolated maximum and
// use its amplitude only for the integer contact count. No R or C fit.
inline Model structuralDSeed(Packet t) {
    Model m; m.dendrite=true;
    auto& b=m.b;
    auto x=transmitter(t,1600);
    b.site=1;
    auto y=response(b,x,true);
    int last=peak(y,520), third=peak(y,t[2],520);
    b.site=std::max(2,1+(last-third+1)/4);
    auto single=response(b,x,true);
    const int dt=peak(single,last-6,last+7)-last;
    if(std::abs(dt)>2)b.site+=dt>0?-1:1;
    check(b.site>1,"middle site");
    single=response(b,x,true);
    b.contacts=std::clamp(int(y[third]/single[peak(single,last-6,last+7)]),1,2);
    b.length=b.site+1;
    auto tip=response(b,x,false,true);
    b.length+=std::max(0,(last-peak(tip,0,520)+2)/4);
    const int second=peak(y,t[1],t[2]);
    if(b.contacts==1 && last-4*(b.length-1)<(peak(y,t[0],t[1])+second)/2.-2) {
        b.extension=b.length;
        b.length=1+int(std::nearbyint((last-second)/4.));
    }
    check(b.length>b.site && b.length<=512 && (!b.extension || b.extension>b.length),"geometry");
    return m;
}
inline Model structuralD(Packet t) {
    Model m=structuralDSeed(t);
    auto& b=m.b;
    // Up to three strict improvements over single neighbouring edits.
    for(int k=0;k<3;++k) {
        Model best=m;
        double value=margin(m,t);
        for(int i=0;i<4;i++)for(int move:{-1,1}) {
            if(i==2 && !b.extension)continue;
            Model q=m;
            auto& g=q.b;
            std::array<int*,4> edit{&g.site,&g.length,&g.extension,&g.contacts};
            *edit[i]+=move;
            if(g.site<=1 || g.site>=g.length || g.length>512 ||
               (g.extension && (g.extension<=g.length || g.extension>512)) ||
               g.contacts<1 || g.contacts>2)continue;
            double v=margin(q,t);
            if(v>value){best=q;value=v;}
        }
        if(!(value>margin(m,t)))break;
        m=best;
        ++m.acceptedEdits;
    }
    return m;
}
inline Model structuralA(Packet t,bool rc) {
    Model m;
    auto ref=stem(t,m.a).rise;
    for(int j=0;j<4;++j)m.a.delays[j]=40+ref[3]-ref[j];
    auto s=measure(m,t,Samples);
    auto other=stem(stabilityPanel(t)[s.worst],m.a).rise;
    if(s.worst && other!=ref) {
        auto shift=onsetCorrection(ref,other,false);
        Model q=m;
        for(int j:{1,2})q.a.delays[j]+=shift[j];
        if(margin(q,t)>margin(m,t)){m=q;++m.acceptedEdits;}
    }
    // With equal synaptic resistances the shifted trains must exactly
    // reproduce the standard soma equation on the training examples.
    for(auto p:stabilityPanel(t))
        check(signal(m,p)==soma(stem(p,m.a).rise,m.a.delays),"chain mismatch");
    if(rc) {
        // One local conductance direction per step, selected on training only.
        // Keep 25 pF and the common stem unchanged.
        for(int k=0;k<3;++k) {
            Model best=m;
            double value=margin(m,t);
            for(int i=0;i<4;++i) {
                Model q=m;
                q.resistance[i]*=.99;
                double v=margin(q,t);
                if(v>value){value=v;best=q;}
            }
            if(best.resistance==m.resistance)break;
            m=best;
            ++m.acceptedEdits;
        }
    }
    return m;
}

struct Proposal {
    Model model;
    Stability quality;
};
inline Proposal fit(Packet t,bool axon,int family) {
    check(family==1 || family==2,"packet_baseline");
    Model m;
    if(axon)m=structuralA(t,family==2);
    else if(family==1)m=structuralD(t);
    else {
        m.dendrite=true;
        m.b=trainBranch(t,nullptr,false);
    }
    Stability s;
    s.initial=s.final=measure(m,t,Samples);
    // Keep an unseparated proposal only to measure the limiting pair in the
    // real graph. It must never become a calibrated or serializable classifier.
    return {m,s};
}
} // namespace NMSDK::TimeLearner::ShortPacket::Baseline
