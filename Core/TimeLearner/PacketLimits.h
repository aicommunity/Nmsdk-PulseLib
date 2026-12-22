#pragma once
#include "AutonomousShortPacket.h"
#include <limits>
#include <tuple>

// Version 2 uses labels on development data and unlabelled physical events
// for inference. Never reinterpret the seven historical stability controls.
namespace NMSDK::TimeLearner::ShortPacket::Limits {
constexpr int Frequency=20000, Width=20, MinInterval=40;
constexpr int Accept=10, Reject=30, ResponseWindow=500;
constexpr int MaxEvents=256;
enum class Rule { Exact, Tolerant };
enum class Label { Positive, Negative, Unscored };
using Events=std::vector<int>;

inline bool physical(const Events& t) {
    if(t.empty() || t.size()>MaxEvents)return false;
    int previous=0;
    for(int tick:t) {
        // Require an observable low sample between pulses and after the last.
        if(tick<1 || tick>Samples-Width-1 || (previous && tick-previous<=Width))return false;
        previous=tick;
    }
    return true;
}

inline Label label(Packet goal,Packet input,Rule rule) {
    check(valid(goal) && valid(input),"packet_grid");
    const int d=std::max(std::abs(input[1]-goal[1]),std::abs(input[2]-goal[2]));
    if(rule==Rule::Exact)return d==0 ? Label::Positive : Label::Negative;
    return d<=Accept ? Label::Positive : d>=Reject ? Label::Negative : Label::Unscored;
}

struct Example {Packet ticks; Label expected;};
struct Skipped {Packet ticks; const char* reason;};
struct Panel {
    std::vector<Example> rows;
    std::vector<Skipped> skipped;
};

inline Panel neighbours(Packet goal,Rule rule) {
    check(valid(goal),"packet_grid");
    Panel p;
    auto append=[&](Packet row) {
        if(!valid(row)) {p.skipped.push_back({row,"interval"});return;}
        for(const auto& item:p.rows)if(item.ticks==row) {
            p.skipped.push_back({row,"duplicate"});return;
        }
        p.rows.push_back({row,label(goal,row,rule)});
    };
    append(goal);
    auto ring=[&](int radius) {
        for(int x:{-radius,0,radius})for(int y:{-radius,0,radius})
            if(x || y)append({20,goal[1]+x,goal[2]+y,520});
    };
    if(rule==Rule::Exact)ring(1);
    else {ring(Accept);ring(Reject);}
    return p;
}

// One entry per physical presentation, no dependence on its position in the
// panel. A zero or negative interval is a measured failure, not a bad input.
struct Calibration {
    double low=-std::numeric_limits<double>::infinity();
    double high=std::numeric_limits<double>::infinity();
    int lowerRow=-1,upperRow=-1;
    int positives=0,negatives=0;
    void observe(int row,Label expected,double early,double late) {
        check(row>=0 && std::isfinite(early) && std::isfinite(late),"invalid measurement");
        check(expected!=Label::Unscored,"unscored calibration input");
        double forbidden=early;
        if(expected==Label::Positive) {
            ++positives;
            if(late<high){high=late;upperRow=row;}
        } else {
            ++negatives;
            forbidden=std::max(early,late);
        }
        if(forbidden>low){low=forbidden;lowerRow=row;}
    }
    double threshold() const {
        check(positives && negatives && low<high,"no calibration gap");
        const double value=(low+high)*.5;
        check(0<value && value<1 && low<value && value<high,"invalid threshold");
        return value;
    }
};

// Sensitivity to omitting a small neighbourhood of observed training inputs.
// Neither the centre of the task nor final calibration rows are required.
struct TrainingPeak {
    Packet ticks;
    Label label;
    double before, after;
};
struct BoundShift {
    double negative=0, positive=0;
    bool supported=false;

    double choose(double low,double high) const {
        const double a=low+negative,b=high-positive;
        const double proposed=(a+b)*.5;
        if(supported && a<proposed && proposed<b && proposed>0 && proposed<1)
            return proposed;
        return (low+high)*.5;
    }
};

inline BoundShift estimateShift(const std::vector<TrainingPeak>& rows) {
    Calibration full;
    for(int j=0;j<int(rows.size());++j) {
        const auto& row=rows[j];
        full.observe(j,row.label,row.before,row.after);
    }
    BoundShift shift;
    if(full.positives<2 || full.negatives<2)return shift;
    for(const auto& anchor:rows) {
        Calibration kept;
        for(int j=0;j<int(rows.size());++j) {
            const auto& row=rows[j];
            if(std::max(std::abs(row.ticks[1]-anchor.ticks[1]),
                        std::abs(row.ticks[2]-anchor.ticks[2]))<=Accept/2)continue;
            kept.observe(j,row.label,row.before,row.after);
        }
        if(!kept.positives || !kept.negatives)continue;
        shift.supported=true;
        shift.negative=std::max(shift.negative,full.low-kept.low);
        shift.positive=std::max(shift.positive,kept.high-full.high);
    }
    return shift;
}

// A diagnostic operating point never changes the strict separation verdict.
// before is always forbidden. For negative rows after includes the tail.
enum class Priority { None, FewFalse, FewMissed, Balanced };

// Two eligible circuits vote on a small unlabeled pool. If their predictions
// agree, prefer inputs near an operating point. Each label is requested once.
struct QueryVote {
    int total=0,fired=0;
    double distance=std::numeric_limits<double>::infinity();
    void observe(double early,double late,double tail,double t) {
        check(total<2 && 0<t && t<1 && std::isfinite(early) && std::isfinite(late) &&
              std::isfinite(tail),"invalid query observation");
        const double peak=std::max({early,late,tail});
        fired+=int(peak>=t);
        distance=std::min(distance,std::abs(peak-t)/t);
        ++total;
    }
};
inline std::vector<int> selectQueries(const std::vector<QueryVote>& votes,int limit) {
    check(limit>0 && limit<=2 && int(votes.size())>=limit && votes.size()<=12,"invalid query budget");
    std::vector<int> order;
    for(int k=0;k<int(votes.size());++k) {
        check(votes[k].total && votes[k].total==votes.front().total,"incomplete votes");
        order.push_back(k);
    }
    auto key=[&](int i) {
        const auto& v=votes[i];
        return std::make_tuple(v.fired==0 || v.fired==v.total,v.distance,i);
    };
    std::sort(order.begin(),order.end(),[&](int a,int b){return key(a)<key(b);});
    order.resize(limit);
    return order;
}

struct OperatingPoint {
    double theta=0;
    int positives=0, negatives=0;
};

inline OperatingPoint operatingPoint(const std::vector<TrainingPeak>& rows,Priority priority) {
    int positives=0,negatives=0;
    std::vector<double> levels{0.,1.};
    for(const auto& row:rows) {
        check(row.label!=Label::Unscored,"unlabelled operating point");
        if(row.label==Label::Positive)++positives;else ++negatives;
        for(double v:{row.before,row.after}) {
            check(std::isfinite(v),"invalid operating point peak");
            if(v>0. && v<1.)levels.push_back(v);
        }
    }
    check(positives && negatives && priority!=Priority::None,"operating point classes");
    std::sort(levels.begin(),levels.end());
    OperatingPoint best;
    std::tuple<int,int,double,double> bestCost;
    for(size_t i=1;i<levels.size();++i) {
        const double lo=levels[i-1],hi=levels[i];
        if(lo==hi)continue;
        double theta=(lo+hi)*.5;
        if(!(lo<theta && theta<hi))theta=hi;
        if(theta>=1.)continue;
        OperatingPoint point{theta};
        for(const auto& r:rows) {
            if(r.label==Label::Positive)
                point.positives+=int(r.before>=theta || r.after<theta);
            else point.negatives+=int(std::max(r.before,r.after)>=theta);
        }
        // Integer numerators of rates with a common denominator.
        const int p=point.positives*negatives,n=point.negatives*positives;
        const int first=priority==Priority::FewFalse ? n :
                        priority==Priority::FewMissed ? p : std::max(p,n);
        const auto cost=std::make_tuple(first,p+n,lo-hi,theta);
        if(!best.theta || cost<bestCost){bestCost=cost;best=point;}
    }
    check(best.theta>0 && best.theta<1,"no operating point");
    return best;
}
}
