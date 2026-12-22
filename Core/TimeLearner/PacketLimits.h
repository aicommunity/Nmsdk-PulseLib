#pragma once
#include "AutonomousShortPacket.h"
#include <limits>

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
}
