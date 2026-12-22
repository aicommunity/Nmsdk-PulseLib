#pragma once
#include "PacketElectrical.h"
#include <algorithm>
#include <vector>

// A fixed classroom clock applies to every labelled fragment. Nothing
// identifies the four relevant edges inside the observed train. The
// generator and receiver continue evolving throughout the fragment.
namespace NMSDK::TimeLearner::PacketHistory {
using PacketElectrical::check;
using ShortPacket::Limits::ResponseWindow;
constexpr int Boundary=920;
struct Fragment {
    ShortPacket::Limits::Events expected;
    bool positive=false;
    bool calibration=false;
};

struct Recording {
    bool raised=false;
    int tick=0;
    QJsonArray edges;
    double early=0,late=0,tail=0;
    void sample(bool level,bool spike,double value) {
        check(!spike && std::isfinite(value),"packet_history_signal");
        if(level && !raised)edges.append(tick);
        raised=level;
        auto& peak=tick<Boundary?early:tick<=Boundary+ResponseWindow?late:tail;
        peak=std::max(peak,value);
        ++tick;
    }
    QJsonObject finish(const Fragment& task) const {
        check(tick==ShortPacket::DevelopmentSamples && int(edges.size())==int(task.expected.size()),
              "packet_history_count");
        for(int i=0;i<edges.size();++i)
            check(edges[i].toInt()==task.expected.at(i),"packet_history_input");
        return {{"source",edges},{"accept",task.positive},{"calibration",task.calibration},
                {"early",early},{"late",late},{"tail",tail}};
    }
};

// Score only first crossings. For each constant-decision interval prefer
// its interior point with maximum relative clearance. Confirm the final
// model again with the spike mechanism enabled.
struct Point {
    double theta=0,margin=-1;
    int missed=0,extra=0,cost=100000;
    bool better(const Point& other) const {
        return cost<other.cost || (cost==other.cost && margin>other.margin);
    }
};
inline Point choose(double lo,double hi,const QJsonArray& rows,int penalty,bool calibration) {
    Point best;
    if(lo>=hi)return best;
    std::vector<double> levels{lo,hi};
    for(auto raw:rows) {
        const auto row=raw.toObject();
        if(row["calibration"].toBool()!=calibration)continue;
        for(auto key:{"early","late","tail"}) {
            const double x=row[key].toDouble();
            if(x>lo && x<hi)levels.push_back(x);
        }
    }
    std::sort(levels.begin(),levels.end());
    for(size_t i=1;i<levels.size();++i) {
        Point p;
        const double a=levels[i-1],b=levels[i];
        p.theta=(a+b)*.5;
        if(p.theta<=a || p.theta>b)continue;
        p.margin=(b-a)/(a+b);
        for(auto raw:rows) {
            const auto row=raw.toObject();
            if(row["calibration"].toBool()!=calibration)continue;
            const bool early=row["early"].toDouble()>=p.theta;
            const bool late=row["late"].toDouble()>=p.theta;
            const bool tail=row["tail"].toDouble()>=p.theta;
            if(row["accept"].toBool()) {
                p.missed+=early || !late;
                p.extra+=early || (!late && tail);
            } else p.extra+=early || late || tail;
        }
        p.cost=p.missed+penalty*p.extra;
        if(p.better(best))best=p;
    }
    return best;
}
inline QJsonObject move(const QJsonObject& start,bool axon,int step) {
    if(axon)return PacketElectrical::move(start,true,1,step);
    auto q=start;
    q["site"]=q["site"].toInt()+step;
    return q["site"].toInt()>1 && q["site"].toInt()<q["length"].toInt()?q:QJsonObject{};
}
}
