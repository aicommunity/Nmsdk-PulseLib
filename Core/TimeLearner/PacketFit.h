#pragma once
#include "NNeuronAxoneTimeLearner.h"
#include "NNeuronTimeLearnerBranch.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
#include "PacketStability.h"

namespace NMSDK::TimeLearner::PacketFit {
using namespace NMSDK::TimeLearner::ShortPacket;

inline QJsonObject stabilityRecord(const Stability& s) {
    return {{"initial_low",s.initial.low},{"initial_high",s.initial.high},
            {"low",s.final.low},{"high",s.final.high},{"limiter",s.final.worst},
            {"initial_margin",Stability::margin(s.initial)},{"margin",Stability::margin(s.final)},
            {"proposals",s.proposals}};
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
