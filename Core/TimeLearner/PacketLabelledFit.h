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
    int inheritedTip=0;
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
struct Options {
    std::vector<Packet> additional;
    bool customStem=false;
    bool firstContact=false;
    bool fixedGeometry=false;
    Axon stemSettings;
};
inline Panel trainingPanel(Packet target,Rule rule,const Options& options) {
    auto p=neighbours(target,rule);
    check(options.additional.size()<=32,"packet_training_count");
    for(auto t:options.additional) {
        const auto expected=label(target,t,rule);
        check(expected!=Label::Unscored,"packet_ungraded_fit");
        for(const auto& row:p.rows)check(t!=row.ticks,"packet_duplicate");
        p.rows.push_back({t,expected});
    }
    return p;
}
inline Fit fit(Packet target,Rule rule,bool axon,int family,const Options& options={}) {
    check(family==1 || family==2,"packet_labelled_family");
    const auto p=trainingPanel(target,rule,options);
    Fit result;
    auto& m=result.model;
    if(options.customStem) {
        const auto& a=options.stemSettings;
        check(axon && a.gain>=1.6 && a.gain<=2.4 && a.turnOn>=.016 && a.turnOn<=.024,
              "packet_stem_bounds");
        m.a.gain=a.gain;
        m.a.turnOn=a.turnOn;
    }
    // Frozen control chosen before comparing targets. The reference has
    // almost equal intervals, 167, 166 and 167 ticks. Calibration still
    // sees the assigned class labels.
    const Packet geometry=options.fixedGeometry ? Packet{20,187,353,520} : target;
    if(axon) {
        const auto ref=stem(geometry,m.a).rise;
        for(int i=0;i<4;++i)m.a.delays[i]=40+ref[3]-ref[i];
        result.coincident=Restricted::opposingFronts(p,m.a);
    } else m=Baseline::structuralDSeed(geometry);
    if(options.firstContact) {
        // structuralDSeed may already have split the distal group. In that
        // case keep its contact and its actual site as the search origin.
        check(!axon,"packet_first_contact_unavailable");
        result.inheritedTip=m.b.extension;
        if(!m.b.extension)m.b.extension=1+(target[3]-target[0]+2)/4;
        check(m.b.extension>m.b.length && m.b.extension<=512,"packet_first_contact_geometry");
    }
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
        if(!options.fixedGeometry)for(int i=0;i<(axon?1:3);++i)if(!step(false))break;
        if(family==2)for(int i=0;i<3;++i)if(!step(true))break;
    }
    return result;
}
} // namespace NMSDK::TimeLearner::ShortPacket::Limits
