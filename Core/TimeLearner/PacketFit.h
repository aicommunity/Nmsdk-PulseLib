#pragma once
#include "NNeuronAxoneTimeLearner.h"
#include "NNeuronTimeLearnerBranch.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
#include "PacketStability.h"
#include "PacketRestricted.h"
#include "PacketSelective.h"

namespace NMSDK::TimeLearner::PacketFit {
using namespace NMSDK::TimeLearner::ShortPacket;

inline QJsonObject stabilityRecord(const Stability& s) {
    return {{"initial_low",s.initial.low},{"initial_high",s.initial.high},
            {"low",s.final.low},{"high",s.final.high},{"limiter",s.final.worst},
            {"initial_margin",Stability::margin(s.initial)},{"margin",Stability::margin(s.final)},
            {"proposals",s.proposals}};
}

inline QJsonObject trainSingle(bool axon, Packet t, int family) {
    Restricted::Fit extra;
    Baseline::Proposal proposal;
    int fallbackStep=0;
    Selective::Banks banks{};
    if(family==9) {
        check(!axon,"packet_baseline");
        proposal=Selective::splitContacts(t,banks);
    } else if(family>=6 && family<=8) {
        check(family!=8 || !axon,"packet_baseline");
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
    if((family>=4 && family<=8) && !axon) {
        result["fallback_step"]=fallbackStep;
        result["isolated_offset_ticks"]=m.b.isolatedOffset;
        result["isolated_amplitude_error"]=m.b.amplitudeError;
        result["isolated_timing_ok"]=std::abs(m.b.isolatedOffset)<=2;
    }
    if(family>=6 && family<=8 && !axon)result["paired_contacts"]=m.b.paired;
    if((family==3 || family==6 || family==7) && axon) {
        result["collision"]=extra.collision;
        QJsonArray original,other;
        for(int k:extra.original)original.append(k);
        if(extra.collision)for(int k:extra.competing)other.append(k);
        result["nominal_starts"]=original;
        result["collision_input"]=other;
    }
    QJsonArray ticks;
    for(int k:t)ticks.append(k);
    QJsonObject request{{"threshold",separated?s.final.threshold():.99}};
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
    result["request"]=request;
    return result;
}

// D349. Make the choice once, using only the training panel. The
// calibration and test stages are never a reason to try another family.
inline QJsonObject trainBaseline(bool axon, Packet t, int family) {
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
