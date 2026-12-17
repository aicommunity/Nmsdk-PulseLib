#pragma once
#include "NNeuronAxoneTimeLearner.h"
#include "NNeuronTimeLearnerBranch.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

namespace NMSDK::TimeLearner::PacketFit {
using namespace NMSDK::TimeLearner::ShortPacket;

inline QJsonObject train(const QString& method, Packet t, std::vector<Projection>* history=nullptr) {
    QJsonArray ticks,isi;
    int previous=0;
    for(int tick:t) {
        ticks.append(tick);
        isi.append((tick-previous)/20000.);
        previous=tick;
    }
    if(method=="stem") {
        auto fit=NMSDK::NNeuronAxoneTimeLearner::TrainShortPacket(t);
        QJsonArray delays;
        for(int tick:fit.delays) delays.append(tick);
        QJsonObject input{{"expected_source_ticks",ticks},{"isi_s",isi}};
        QJsonObject request{{"center",ticks},{"input",input},{"source","stem"},
                            {"preflight",true},{"gain",fit.gain},{"turn_on",fit.turnOn},
                            {"delays",delays},{"threshold",fit.threshold}};
        return {{"request",request}};
    }
    check(method=="branch","expected branch or stem");
    auto fit=NMSDK::NNeuronTimeLearnerBranch::TrainShortPacket(t,history);
    QJsonObject request{{"ticks",ticks},{"site",fit.site},{"length",fit.length},
                        {"resistance",fit.resistance},{"middle_scale",fit.middle},
                        {"distal_scale",fit.distal},{"threshold",fit.threshold}};
    if(fit.contacts==1) request["middle_contacts"]=1;
    if(fit.extension) request["tip"]=fit.extension;
    else request["shared_resistance"]=fit.sharedResistance;
    return {{"request",request},{"isolated_offset_ticks",fit.isolatedOffset},
            {"isolated_amplitude_error",fit.amplitudeError},
            {"isolated_timing_ok",std::abs(fit.isolatedOffset)<=2}};
}
}
