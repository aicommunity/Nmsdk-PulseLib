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

// One bounded comparison on an admitted four-contact graph. The group is
// specified by physical rank (longest paths first), never by a target ID.
// A single address is the limit of releasing a tied pair. Other elements
// retain nominal values. A second pair can be tested by selecting rank 2.
inline QJsonObject scoped(const QJsonObject& p,bool axon,int dr,int dc,int width,int first) {
    check(width==4 || width==2 || width==1,"packet_scope_size");
    check(first>=0 && first+width<=4 && first%width==0,"packet_scope_rank");
    auto r=change(p,axon,dr,dc);
    for(const auto key:{axon?"synapse_ohms":"contact_ohms","receiver_scales"}) {
        if(!r.contains(key))continue;
        auto a=r[key].toArray();
        check(a.size()==4,"packet_scope_locations");
        for(int i=0;i<4;i++) {
            const int rank=axon?i:3-i;
            if(rank<first || rank>=first+width)
                a[i]=key==QLatin1String("receiver_scales") ? 1. : 86e6;
        }
        r[key]=a;
    }
    return r;
}
inline QJsonObject move(const QJsonObject& source,bool axon,int path,int step) {
    check((path==1 || path==2) && std::abs(step)==1,"packet_continuation_move");
    auto trial=source;
    if(axon) {
        auto links=source["unit_links"].toArray();
        const int to=links[path].toInt()+step;
        if(to>=links[path-1].toInt() || to<=links[path+1].toInt())return {};
        links[path]=to;
        trial["unit_links"]=links;
    } else {
        const QString key=path==1?"length":"site";
        trial[key]=source[key].toInt()+step;
        if(trial["site"].toInt()<=1 || trial["site"].toInt()>=trial["length"].toInt() ||
           trial["length"].toInt()>=trial["tip"].toInt())return {};
    }
    return trial;
}
inline bool validStep(const QJsonObject& start,const QJsonObject& q,bool axon,const QString& rule,
                      int width,int first) {
    if(q==start)return true;
    if(rule=="single") {
        for(int i:{1,2})for(int step:{-1,1})
            if(move(start,axon,i,step)==q)return true;
        return false;
    }
    if(rule=="structure") {
        // At most one neighbouring move on either interior address.
        for(int a=-1;a<=1;++a)for(int b=-1;b<=1;++b) {
            auto t=a?move(start,axon,1,a):start;
            if(t.isEmpty())continue;
            if(b)t=move(t,axon,2,b);
            if(t==q)return true;
        }
        return false;
    }
    for(int dr:{0,-1})for(int dc:{0,-1,1}) {
        const auto base=scoped(start,axon,dr,dc,width,first);
        if(base==q)return true;
        if(rule=="joint")for(int i:{1,2})for(int step:{-1,1})
            if(move(base,axon,i,step)==q)return true;
    }
    return false;
}
} // namespace NMSDK::TimeLearner::PacketElectrical
