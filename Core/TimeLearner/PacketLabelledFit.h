#pragma once
#include "PacketRestricted.h"

// The proposal sees the target and its legal training neighbours only.
// Calibration, withheld examples and the physical project are separate.
namespace NMSDK::TimeLearner::ShortPacket::Limits {
struct Fit {
    Baseline::Model model;
    Calibration initial,final;
    std::pair<int,int> coincident{-1,-1};
    int proposals=0;
};
inline Calibration measure(const Baseline::Model& m,const Panel& p) {
    Calibration bounds;
    int index=0;
    for(const auto& e:p.rows)
        observeLabelled(bounds,index++,e.expected,Baseline::signal(m,e.ticks,DevelopmentSamples));
    check(bounds.positives && bounds.negatives,"packet_missing_class");
    return bounds;
}
inline double margin(const Calibration& b) {
    check(b.high+b.low>0,"packet_no_signal");
    return (b.high-b.low)/(b.high+b.low);
}
inline Fit fit(Packet target,Rule rule,bool axon,int family) {
    check(family==1 || family==2,"packet_labelled_family");
    const auto p=neighbours(target,rule);
    Fit result;
    auto& m=result.model;
    if(axon) {
        const auto ref=stem(target,m.a).rise;
        for(int i=0;i<4;++i)m.a.delays[i]=40+ref[3]-ref[i];
        result.coincident=Restricted::opposingFronts(p,m.a);
    } else m=Baseline::structuralDSeed(target);
    result.initial=result.final=measure(m,p);
    // One directed structural move per path on A. D compares only adjacent
    // edits of the current topology. Stop as soon as the score ceases to rise.
    auto step=[&](bool electrical) {
        Baseline::Model best=m;
        Calibration bounds=result.final;
        auto tryModel=[&](const Baseline::Model& trial) {
            ++result.proposals;
            auto tested=measure(trial,p);
            if(margin(tested)>margin(bounds)){best=trial;bounds=tested;}
        };
        if(!electrical && axon) {
            const auto upper=stem(p.rows.at(bounds.upperRow).ticks,m.a).rise;
            const auto lower=stem(p.rows.at(bounds.lowerRow).ticks,m.a).rise;
            const auto shift=onsetCorrection(upper,lower,bounds.high<=bounds.low);
            if(!shift[1] && !shift[2])return false;
            auto trial=m;
            auto& d=trial.a.delays;
            for(int i:{1,2})d[i]+=shift[i];
            if(d[0]>d[1] && d[1]>d[2] && d[2]>d[3])tryModel(trial);
        } else if(!electrical) {
            for(int i=0;i<4;++i)for(int delta:{-1,1}) {
                if(i==2 && !m.b.extension)continue;
                auto trial=m;
                auto& b=trial.b;
                std::array<int*,4> edit{&b.site,&b.length,&b.extension,&b.contacts};
                *edit[i]+=delta;
                if(b.site<=1 || b.site>=b.length || b.length>512 ||
                   (b.extension && (b.extension<=b.length || b.extension>512)) ||
                   b.contacts<1 || b.contacts>2)continue;
                tryModel(trial);
            }
        } else if(axon) {
            for(int i=0;i<4;++i) {
                auto trial=m;
                trial.resistance[i]*=.99;
                tryModel(trial);
            }
        } else {
            // Fixed geometry. A separate distal attachment retains its nominal resistance.
            auto trial=m;
            trial.b.resistance=int(std::round(.99*m.b.resistance));
            tryModel(trial);
            if(!m.b.extension) {
                trial=m;
                trial.b.sharedResistance=int(std::round(.99*m.b.sharedResistance));
                tryModel(trial);
            }
            for(int delta:{-1,1})for(int region:{0,1}) {
                trial=m;
                (region ? trial.b.distal : trial.b.middle)+=delta*.001;
                tryModel(trial);
            }
        }
        if(!(margin(bounds)>margin(result.final)))return false;
        m=best;
        ++m.acceptedEdits;
        result.final=bounds;
        return true;
    };
    if(result.coincident.first<0) {
        for(int i=0;i<(axon?1:3);++i)if(!step(false))break;
        if(family==2)for(int i=0;i<3;++i)if(!step(true))break;
    }
    return result;
}
} // namespace NMSDK::TimeLearner::ShortPacket::Limits
