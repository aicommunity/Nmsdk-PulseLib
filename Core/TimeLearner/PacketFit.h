#pragma once
#include "NNeuronAxoneTimeLearner.h"
#include "NNeuronTimeLearnerBranch.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
#include "PacketStability.h"
#include "PacketRestricted.h"
#include "PacketLabelledFit.h"
#include "PacketSelective.h"
#include "PacketTransfer.h"

namespace NMSDK::TimeLearner::PacketFit {
using namespace NMSDK::TimeLearner::ShortPacket;

inline QJsonObject stabilityRecord(const Stability& s) {
    return {{"initial_low",s.initial.low},{"initial_high",s.initial.high},
            {"low",s.final.low},{"high",s.final.high},{"limiter",s.final.worst},
            {"initial_margin",Stability::margin(s.initial)},{"margin",Stability::margin(s.final)},
            {"proposals",s.proposals}};
}

// D355. One structural fit, then a single balance of the two opposite
// one-tick shifts at each interior pulse. Keep every contact and resistance.
inline Baseline::Proposal balanceScales(Packet t) {
    auto f=Baseline::fit(t,false,1);
    auto& q=f.quality;
    const auto& b=f.model.b;
    // D358. Shared terminal sites obey the same fixed-geometry equations.
    if(q.final.high-q.final.low>2*Reserve)return f;
    const auto panel=stabilityPanel(t);
    const auto gaps=[&](double x,double y){
        auto a=b;
        a.middle+=x;
        a.distal+=y;
        return Restricted::gaps(a,panel);
    };
    constexpr double eps=1.e-5;
    const auto initial=gaps(0,0),u=gaps(eps,0),v=gaps(0,eps);
    const auto second=[](const Restricted::Losses& a){return a[1]-a[3];};
    const auto third=[](const Restricted::Losses& a){return a[4]-a[2];};
    const double s=second(initial),h=third(initial);
    const double j11=(second(u)-s)/eps,j12=(second(v)-s)/eps;
    const double j21=(third(u)-h)/eps,j22=(third(v)-h)/eps;
    const double det=j11*j22-j12*j21;
    if(!(std::abs(det)>1.e-16))return f;
    const double x=(j12*h-j22*s)/det,y=(j21*s-j11*h)/det;
    if(!(std::abs(x)<=.02 && std::abs(y)<=.04))return f;
    auto trial=f.model;
    trial.b.middle+=x;
    trial.b.distal+=y;
    ++q.proposals;
    auto measured=Baseline::measure(trial,t,Samples);
    if(measured.high-measured.low<=2*Reserve)return f;
    const auto guard=earlyMaximum(panel[6],trial.b);
    measured.observe(Baseline::signal(trial,guard),8);
    const double omitted=prefixFit(t,trial.b).omitted;
    if(omitted>measured.low){measured.low=omitted;measured.worst=11;}
    if(measured.high-measured.low<=2*Reserve)return f;
    trial.b.threshold=measured.threshold();
    f.model=trial;
    q.final=measured;
    return f;
}

// D437. Restricted to two close internal pulses. Estimate the geometry
// from the proximal signal before tuning either of the two capacitances.
inline Baseline::Proposal closeCapacitances(Packet t) {
    check(t[2]-t[1]<=60,"packet_close_interval");
    Branch proximal;
    proximal.site=1;
    auto y=response(proximal,transmitter(t,1400),true);
    const int anchor=peak(y,t[3]),third=peak(y,t[2],t[3]);
    check(third>t[2] && third+1<t[3] && y[third]>std::max(y[third-1],y[third+1]),
          "unresolved third reference");
    Baseline::Proposal result;
    auto& m=result.model;
    auto& s=result.quality;
    m.dendrite=true;
    m.b=balanceInnerContacts(t,anchor,third,y[third],PairedFit::Capacitances,&s.proposals);
    auto nominal=m;
    nominal.b.middle=nominal.b.distal=1.;
    s.initial=Baseline::measure(nominal,t,Samples);
    s.final=Baseline::measure(m,t,Samples);
    const auto guard=earlyMaximum(stabilityPanel(t)[6],m.b);
    s.final.observe(Baseline::signal(m,guard),8);
    const double omitted=prefixFit(t,m.b).omitted;
    if(omitted>s.final.low){s.final.low=omitted;s.final.worst=11;}
    s.finish();
    m.b.threshold=s.final.threshold();
    return result;
}

inline QJsonObject baselineRequest(const Baseline::Model& m,Packet t,bool axon,double threshold,
                                   const Selective::Banks& banks={}) {
    QJsonArray ticks;
    for(int k:t)ticks.append(k);
    QJsonObject request{{"threshold",threshold}};
    if(axon) {
        QJsonArray links,resistances;
        for(int i=0;i<4;i++) {
            links.append(m.a.delays[i]);
            resistances.append(m.resistance[i]);
        }
        request["center"]=ticks;
        request["gain"]=m.a.gain;
        request["turn_on"]=m.a.turnOn;
        request["unit_links"]=links;
        request["synapse_ohms"]=resistances;
    } else {
        const auto& b=m.b;
        request["ticks"]=ticks;
        request["site"]=b.site;
        request["length"]=b.length;
        request["resistance"]=b.resistance;
        request["middle_scale"]=b.middle;
        request["distal_scale"]=b.distal;
        if(banks[0]) {
            QJsonArray counts;
            for(int n:banks)counts.append(n);
            request["branch_counts"]=counts;
        } else if(b.contacts==1)request["middle_contacts"]=1;
        if(b.extension)request["tip"]=b.extension;
        else request["shared_resistance"]=b.sharedResistance;
    }
    return request;
}

inline QJsonObject trainLabelled(bool axon, Packet t, int family, Limits::Rule rule,
                                 const Limits::Options& options={}) {
    const auto fit=Limits::fit(t,rule,axon,family,options);
    const auto& b=fit.final;
    QJsonObject score{{"initial_low",fit.initial.low},{"initial_high",fit.initial.high},
                      {"low",b.low},{"high",b.high},{"limiter",b.lowerRow},
                      {"weakest",b.upperRow},{"proposals",fit.proposals},
                      {"opposing_fronts",QJsonArray{fit.coincident.first,fit.coincident.second}}};
    if(options.customStem)score["custom_stem"]=true;
    if(options.firstContact)score["first_contact"]=true;
    if(fit.inheritedTip)score["inherited_tip"]=fit.inheritedTip;
    if(options.fixedGeometry)score["fixed_geometry"]=true;
    if(!options.additional.empty())score["additional_training"]=int(options.additional.size());
    // The estimated separating interval never sets the working threshold.
    return {{"baseline",family},{"label_version",2},{"stability",score},
            {"edits",fit.model.acceptedEdits},{"request",baselineRequest(fit.model,t,axon,.99)}};
}

inline QJsonObject trainSingle(bool axon, Packet t, int family,Baseline::Proposal* initial=nullptr) {
    Restricted::Fit extra;
    Baseline::Proposal proposal;
    int fallbackStep=0;
    Selective::Banks banks{};
    if(family==20) {
        check(!axon,"packet_baseline");
        proposal=closeCapacitances(t);
    } else if(axon && family==8) {
        proposal=Selective::joint(t,true).proposal;
    } else if(family==12) {
        check(!axon,"packet_baseline");
        proposal=Selective::directBranch(t).proposal;
    } else if(family==11) {
        check(!axon,"packet_baseline");
        proposal=balanceScales(t);
    } else if(family==9) {
        check(!axon,"packet_baseline");
        proposal=Selective::splitContacts(t,banks);
        if(initial)*initial=proposal;
    } else if(family>=6 && family<=8) {
        if(axon) {
            extra=family==7 ? Selective::routedStem(t) : Selective::coupledStem(t);
            proposal={extra.model,extra.quality};
        } else {
            const auto mode=family==6 ? Coupling::Saturated : Coupling::Early;
            const auto fit=Selective::coupledBranch(t,mode,family==8);
            proposal=fit.proposal;
            fallbackStep=fit.fallbackStep;
        }
    } else if(family==4 || family==5) {
        const auto fit=family==5 ?
            (axon ? Selective::joint(t) : Selective::protectedBranch(t)) :
            (axon ? Selective::synchronous(t) : Selective::separatedBranch(t));
        proposal=fit.proposal;
        fallbackStep=fit.fallbackStep;
    } else if(family==3) {
        extra=axon ? Restricted::conditional(t) : Restricted::resistive(t);
        proposal={extra.model,extra.quality};
    } else proposal=Baseline::fit(t,axon,family);
    auto& m=proposal.model;
    const auto& s=proposal.quality;
    const bool separated=s.final.high-s.final.low>2*Reserve;
    QJsonObject result{{"baseline",family},{"stability",stabilityRecord(s)},
                       {"edits",m.acceptedEdits},{"separated",separated}};
    if(((family>=4 && family<=8) || family==12) && !axon) {
        result["fallback_step"]=fallbackStep;
        result["isolated_offset_ticks"]=m.b.isolatedOffset;
        result["isolated_amplitude_error"]=m.b.amplitudeError;
        result["isolated_timing_ok"]=std::abs(m.b.isolatedOffset)<=2;
    }
    if(((family>=6 && family<=8) || family==12) && !axon)result["paired_contacts"]=m.b.paired;
    if((family==3 || family==6 || family==7) && axon) {
        result["collision"]=extra.collision;
        QJsonArray original,other;
        for(int k:extra.original)original.append(k);
        if(extra.collision)for(int k:extra.competing)other.append(k);
        result["nominal_starts"]=original;
        result["collision_input"]=other;
    }
    const auto request=baselineRequest(m,t,axon,separated?s.final.threshold():.99,banks);
    result["request"]=request;
    return result;
}

// D395. Decide before calibration. Only exhaustion of the original
// projection budget can open the paired construction after a failed fit.
inline QJsonObject train(const QString&,Packet,std::vector<Projection>*,bool);

inline QJsonObject continueStaged(Packet t,const QJsonObject& simple) {
    auto result=simple;
    int stage=9;
    std::vector<Projection> history;
    if(!simple["separated"].toBool()) {
        try {
            result=train("branch",t,&history,true);
            stage=0;
            const auto stats=result["stability"].toObject();
            check(stats["high"].toDouble()-stats["low"].toDouble()>2*Reserve,
                  "unseparated full fit");
            result["separated"]=true;
            result["edits"]=0;
        } catch(const ProjectionBudget&) {
            if(history.size()!=14 || !Selective::hasMiddlePair(t))throw;
            result=trainSingle(false,t,12);
            stage=12;
        }
    }
    result["baseline"]=13;
    result["selected_baseline"]=stage;
    result["structural_trial"]=simple["stability"].toObject();
    result["structural_edits"]=simple["edits"].toInt();
    result["projection_steps"]=int(history.size());
    return result;
}

inline QJsonObject trainStaged(Packet t) {
    return continueStaged(t,trainSingle(false,t,9));
}

// D400. Determine attachments once, without changing any RC value.
inline QJsonObject trainTransfer(Packet t,int family,const Baseline::Proposal* initial=nullptr) {
    Transfer::Translation r;
    if(family==16)r=initial?Transfer::translate(t,*initial):Transfer::translate(t);
    const auto f=family==16 ? r.fit : family==15 ? Transfer::halfStep(t) :
        initial ? Transfer::fit(t,*initial) : Transfer::fit(t);
    const auto& b=f.layout;
    const auto& s=f.quality.final;
    const bool separated=s.high-s.low>2*Reserve;
    QJsonArray ticks;
    for(int k:t)ticks.append(k);
    QJsonObject request{{"ticks",ticks},{"site",b.site},{"length",b.length},
        {"direction",b.direction},{"moved",b.moved},{"resistance",b.nominal()},
        {"threshold",separated?s.threshold():.99}};
    if(family==16)request.insert("middle_moved",b.mid());
    QJsonObject result{{"baseline",family},{"stability",stabilityRecord(f.quality)},{"separated",separated},
            {"request",request},{"original_edits",f.originalEdits},
            {"edits",b.mid()+(family==16?b.units:b.moved)},
            {"transfer_min",f.lower},{"transfer_max",f.upper}};
    if(family==16) {
        result.insert("initial_length",r.origin);
        result.insert("tip_estimate",r.tip);
        result.insert("middle_estimate",r.middle);
        result.insert("tip_steps",r.steps);
        result.insert("corrected",r.corrected);
    }
    return result;
}

// D424. One signed placement after a failed single-contact transfer.
inline QJsonObject trainDisplaced(Packet t,const Baseline::Proposal& initial) {
    auto f=Transfer::displace(t,initial);
    const auto& b=f.layout;
    const auto& s=f.quality.final;
    const bool separated=s.high-s.low>2*Reserve;
    QJsonArray ticks;
    for(int k:t)ticks.append(k);
    QJsonObject request{{"ticks",ticks},{"length",b.tip.pos},{"site",b.mid.pos},
        {"tip_quarters",b.tip.quarters},{"middle_quarters",b.mid.quarters},
        {"resistance",b.nominal()},{"threshold",separated?s.threshold():.99}};
    return {{"stability",stabilityRecord(f.quality)},{"separated",separated},
            {"request",request},{"original_edits",initial.model.acceptedEdits},
            {"edits",b.edits()},{"tip_estimate",f.tip},{"middle_estimate",f.middle}};
}

// D421. Only contact locations can change. Decide before calibration.
inline QJsonObject trainFixed(Packet t,int family,bool keepRejected=false) {
    Baseline::Proposal initial;
    auto first=trainSingle(false,t,9,&initial);
    auto result=first;
    int selected=9;
    if(!first["separated"].toBool() && Transfer::jointShift(t,initial)) {
        selected=14;
        try {
            result=trainTransfer(t,14,&initial);
        } catch(const Transfer::EmptyInterval&) {
            selected=16;
            result=trainTransfer(t,16,&initial);
        }
    }
    if(family==18 && selected==9 && Transfer::singleShift(initial)) {
        result=trainDisplaced(t,initial);
        selected=18;
    }
    // A failed training proposal can be used as evidence without
    // constructing its physical twelve-contact representation.
    if(selected==9 && !(keepRejected && !result["separated"].toBool())) {
        auto q=result["request"].toObject();
        if(!q.contains("branch_counts")) {
            check(q["middle_contacts"].toInt()==1 && !q.contains("tip") &&
                  q["resistance"].toDouble()==86e6 && q["shared_resistance"].toDouble()==86e6,
                  "packet_fixed_geometry");
            q.remove("middle_contacts");
            q.remove("shared_resistance");
            q["resistance"]=Selective::UnitResistance;
            q["branch_counts"]=QJsonArray{0,4,4,4};
            result["request"]=q;
        }
    }
    result["selected_baseline"]=selected;
    result["structural_trial"]=first["stability"];
    result["structural_edits"]=first["edits"];
    result["baseline"]=family;
    return result;
}

// D430/A357. Policy 19 chooses before calibration, using the same
// training controls and parameters as the individual rules.
inline QJsonObject trainStructuralFirst(bool axon,Packet t) {
    QJsonObject result;
    if(axon) {
        Packet original{},competing{};
        const int collision=Restricted::collision(t,original,competing);
        result=trainSingle(true,t,collision ? 7 : 8);
        check(result["collision"].toInt()==collision,"packet_policy_collision");
    } else {
        const auto fixed=trainFixed(t,18,true);
        if(fixed["separated"].toBool()) {
            result=fixed;
        } else {
            // Do not run the split or the two-site fit a second time.
            result=continueStaged(t,fixed);
            result["failed_rule"]=fixed["selected_baseline"];
            result["first_trial"]=fixed["structural_trial"];
            result["first_edits"]=fixed["structural_edits"];
        }
    }
    result["policy_source"]=result["baseline"];
    result["baseline"]=19;
    return result;
}

inline QJsonObject trainCloseGroups(Packet t) {
    auto f=Transfer::closeStructural(t);
    const auto& b=f.layout;
    const auto& s=f.quality.final;
    const bool separated=s.high-s.low>2*Reserve;
    QJsonArray ticks;
    for(int k:t)ticks.append(k);
    QJsonObject request{{"ticks",ticks},{"length",b.length},{"site",b.site},
        {"tip_eighths",b.tip},{"middle_eighths",b.mid},{"resistance",b.nominal()},
        {"threshold",separated?s.threshold():.99}};
    return {{"baseline",21},{"stability",stabilityRecord(f.quality)},{"separated",separated},
            {"request",request},{"edits",b.edits()},
            {"tip_estimate",f.tip},{"middle_estimate",f.middle}};
}

// D349. Make the choice once, using only the training panel. The
// calibration and test stages are never a reason to try another family.
inline QJsonObject trainBaseline(bool axon, Packet t, int family) {
    if(family==21) {
        check(!axon,"packet_baseline");
        return trainCloseGroups(t);
    }
    if(family==19)return trainStructuralFirst(axon,t);
    if(family==14 || family==15 || family==16) {
        check(!axon,"packet_baseline");
        return trainTransfer(t,family);
    }
    if(family==17 || family==18) {
        check(!axon,"packet_baseline");
        return trainFixed(t,family);
    }
    if(family==13) {
        check(!axon,"packet_baseline");
        return trainStaged(t);
    }
    if(family!=10)return trainSingle(axon,t,family);
    check(!axon,"packet_baseline");
    auto simple=trainSingle(false,t,9);
    const bool structural=simple["separated"].toBool();
    auto result=structural?simple:trainSingle(false,t,8);
    result["selected_baseline"]=structural?9:8;
    result["baseline"]=10;
    result["structural_trial"]=simple["stability"].toObject();
    result["structural_edits"]=simple["edits"].toInt();
    return result;
}

inline QJsonObject train(const QString& method, Packet t, std::vector<Projection>* history=nullptr,
                         bool robust=false) {
    QJsonObject result;
    QJsonArray ticks,isi;
    int previous=0;
    for(int tick:t) {
        ticks.append(tick);
        isi.append((tick-previous)/20000.);
        previous=tick;
    }
    if(method=="stem") {
        auto fit=NMSDK::NNeuronAxoneTimeLearner::TrainShortPacket(t,robust);
        if(robust)result["stability"]=stabilityRecord(refineAxon(t,fit));
        QJsonArray delays;
        for(int tick:fit.delays) delays.append(tick);
        QJsonObject input{{"expected_source_ticks",ticks},{"isi_s",isi}};
        QJsonObject request{{"center",ticks},{"input",input},{"source","stem"},
                            {"preflight",true},{"gain",fit.gain},{"turn_on",fit.turnOn},
                            {"delays",delays},{"threshold",fit.threshold}};
        result["request"]=request;
        return result;
    }
    check(method=="branch","expected branch or stem");
    auto fit=NMSDK::NNeuronTimeLearnerBranch::TrainShortPacket(t,history,robust);
    if(robust) {
        PrefixFit cue;
        result["stability"]=stabilityRecord(refineBranch(t,fit,&cue));
        result["prefix"]=QJsonObject{{"ticks",QJsonArray{PrefixFit::first,PrefixFit::second}},
            {"v1",cue.v1},{"v2",cue.v2},{"radius",cue.radius},
            {"omitted_peak",cue.omitted},{"omitted_tick",cue.omittedTick}};
    }
    QJsonObject request{{"ticks",ticks},{"site",fit.site},{"length",fit.length},
                        {"resistance",fit.resistance},{"middle_scale",fit.middle},
                        {"distal_scale",fit.distal},{"threshold",fit.threshold}};
    if(fit.contacts==1) request["middle_contacts"]=1;
    if(fit.extension) request["tip"]=fit.extension;
    else request["shared_resistance"]=fit.sharedResistance;
    result["request"]=request;
    if(fit.paired)result["paired_contacts"]=true;
    result["isolated_offset_ticks"]=fit.isolatedOffset;
    result["isolated_amplitude_error"]=fit.amplitudeError;
    result["isolated_timing_ok"]=std::abs(fit.isolatedOffset)<=2;
    return result;
}
}
