#pragma once
#include "PacketFit.h"
#include <QJsonObject>
#include <QJsonArray>
#include <cmath>
#include <stdexcept>

namespace NMSDK::TimeLearner::PacketElectrical {
// Locations are carried by the saved model. On a dendrite the order is
// proximal, intermediate, distal, tip (where present). A collocated pair
// shares one membrane, irrespective of how many synapses drive it.
inline int locations(const QJsonObject& req,bool axon) {
    return axon || req.contains("tip") ? 4 : 3;
}
inline int depth(const QJsonObject& req,int i) {
    return i==0 ? 1 : req[i==1?"site":i==2?"length":"tip"].toInt();
}
inline void check(bool accepted,const char* error) {
    if(!accepted)throw std::invalid_argument(error);
}
inline QJsonArray copies(int n,double value) {
    QJsonArray a;
    for(int i=0;i<n;++i)a.append(value);
    return a;
}
inline QJsonObject change(const QJsonObject& parent,bool axon,int dr,int dc) {
    check((dr==0 || dr==-1) && std::abs(dc)<=1,"packet_electrical_direction");
    const int count=locations(parent,axon);
    auto q=parent;
    if(dr)q[axon?"synapse_ohms":"contact_ohms"]=copies(count,86e6*(1.+.01*dr));
    if(dc)q["receiver_scales"]=copies(count,1.+.01*dc);
    return q;
}
inline void validate(const QJsonObject& req,bool axon) {
    const int count=locations(req,axon);
    check(!axon || !req.contains("contact_ohms"),"packet_electrical_address");
    for(const auto key:{axon?"synapse_ohms":"contact_ohms","receiver_scales"}) {
        if(!req.contains(key))continue;
        const auto values=req[key].toArray();
        check(values.size()==count,"packet_electrical_count");
        const bool c=key==QLatin1String("receiver_scales");
        for(const auto& item:values) {
            const double x=item.toDouble();
            check(item.isDouble() && std::isfinite(x) &&
                  (c?(x>=.98 && x<=1.02):(x>=.98*86e6 && x<=86e6)),"packet_electrical_limits");
        }
    }
}
inline void checkParent(const QJsonObject& q,bool axon,ShortPacket::Packet ticks,const QString& topology) {
    ShortPacket::Baseline::Model state;
    state.dendrite=!axon;
    if(axon) {
        const auto links=q["unit_links"].toArray();
        check(links.size()==4 && links[3]==QJsonValue(40),"packet_origin_paths");
        for(int i=0;i<4;i++) {
            state.a.delays[i]=links[i].toInt();
            check(state.a.delays[i]>=40 && state.a.delays[i]<1024 &&
                  (!i || state.a.delays[i]<state.a.delays[i-1]),"packet_origin_lengths");
        }
    } else {
        auto& b=state.b;
        b.site=q["site"].toInt();
        b.length=q["length"].toInt();
        b.extension=q["tip"].toInt();
        b.contacts=q.contains("middle_contacts")?1:2;
        check(b.site>1 && b.site<b.length && b.length<=512 &&
              (!b.extension || (b.length<b.extension && b.extension<=512)),"packet_origin_cable");
    }
    auto restored=PacketFit::baselineRequest(state,ticks,axon,.99);
    if(!topology.isEmpty())restored["topology"]=topology;
    check(q==restored,"packet_origin_geometry");
}
} // namespace NMSDK::TimeLearner::PacketElectrical
