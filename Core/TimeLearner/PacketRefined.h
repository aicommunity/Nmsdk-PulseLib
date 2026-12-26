#pragma once
#include "PacketPresentation.h"
#include "PacketRefinedSettings.h"
#include <functional>
#include <map>
#include <optional>
#include <string>

// Refined training on one temporal pattern.
//
// A structure is retained only after a measurement of the complete training
// panel. The two limiting patterns suggest what to try first, nothing more.
// The caller owns the network: it presents the patterns and reads the potential.
namespace NMSDK::TimeLearner::ShortPacket::Refined {
using namespace Limits;
using Numbers=std::array<int,4>;

// Relative margin at which no other set of synapse counts is tried.
constexpr double Goal=.003;
constexpr int Rounds=4;
constexpr int MaximumSection=512, MaximumLinks=1023, LastCounted=130;

// Dendrites: sections of the synapses and their numbers, in the order of the
// pulses. Axon: relay links of the branches, the synapses of every branch are
// on the same section of its own dendrite.
struct Structure {
    Numbers place{}, synapses{1,1,1,1};
    int section=1;
    bool operator==(const Structure& x) const {
        return place==x.place && synapses==x.synapses && section==x.section;
    }
};

// Shifts of the second and third pulses which must be accepted and rejected.
struct Range { int accept=Accept,reject=Reject; };
static_assert(NominalTolerance==Accept && 3*NominalTolerance==Reject,"nominal tolerance");
inline Label label(const Packet& goal,const Packet& input,const Range& range) {
    check(ShortPacket::valid(goal) && ShortPacket::valid(input),"packet_grid");
    const int d=std::max(std::abs(input[1]-goal[1]),std::abs(input[2]-goal[2]));
    return d<=range.accept ? Label::Positive : d>=range.reject ? Label::Negative : Label::Unscored;
}
enum class Kind { Common, Independent, Axon };

inline bool valid(const Structure& s,Kind kind) {
    for(int i=0;i<4;++i) {
        const int least=kind==Kind::Axon ? (i<3 ? 41 : 40) : 1;
        const int most=kind==Kind::Axon ? MaximumLinks : MaximumSection;
        if(s.place[i]<least || s.place[i]>most || s.synapses[i]<1 || s.synapses[i]>4)return false;
        if(kind!=Kind::Independent && i && s.place[i-1]<=s.place[i])return false;
    }
    return s.section==1 || (kind==Kind::Axon && s.section>1 && s.section<=LastCounted);
}

// Smallest number of synapses whose isolated response is not weaker than the
// response to one synapse on the first section (R=86 MOhm, C=25 pF, 20 kHz).
inline int normalizedCount(int section) {
    check(section>=1 && section<=LastCounted,"packet_refined_section");
    return section==1 ? 1 : section<=28 ? 2 : section<=74 ? 3 : 4;
}

// Sections tried by the joint scheme and the widths of the response to one
// pulse in ticks: sqrt(h/|h''|) at the maximum, with the normalized number of
// synapses (R=86 MOhm, C=25 pF, 20 kHz).
struct Width { int section; double ticks; };
constexpr std::array<Width,10> Widths{{{1,12.304},{3,15.169},{5,16.835},{10,20.437},{15,23.329},
    {20,25.844},{25,27.821},{30,29.808},{35,31.752},{40,33.350}}};

// The width of 1.4 of the tolerance is where the search begins.
inline int initialWidth(int accept) {
    int best=0;
    for(int i=1;i<int(Widths.size());++i)
        if(std::abs(Widths[i].ticks-1.4*accept)<std::abs(Widths[best].ticks-1.4*accept))best=i;
    return best;
}

// Admissible pattern of the required class closest to the desired shift.
inline std::optional<Packet> nearest(const Packet& goal,int x,int y,Label expected,const Range& range={}) {
    const bool positive=expected==Label::Positive;
    const int span=positive ? range.accept : range.reject+12;
    std::optional<Packet> best;
    std::tuple<int,int,int,int> cost;
    for(int u=-span;u<=span;++u)for(int v=-span;v<=span;++v) {
        const Packet row{20,goal[1]+u,goal[2]+v,520};
        if(!ShortPacket::valid(row) || label(goal,row,range)!=expected)continue;
        const auto now=std::make_tuple((u-x)*(u-x)+(v-y)*(v-y),std::abs(u-x)+std::abs(v-y),u,v);
        if(!best || now<cost){best=row;cost=now;}
    }
    return best;
}

// The target, corners of its tolerance, the nearest distractors in eight
// directions, pairs of merging pulses and the two shortest patterns.
inline Limits::Panel hardPanel(const Packet& goal,const Range& range={}) {
    check(ShortPacket::valid(goal),"packet_grid");
    Limits::Panel p;
    auto append=[&](const std::optional<Packet>& row,Label expected) {
        if(!row || label(goal,*row,range)!=expected)return;
        for(const auto& item:p.rows)if(item.ticks==*row) {
            p.skipped.push_back({*row,"duplicate"});return;
        }
        p.rows.push_back({*row,expected});
    };
    append(goal,Label::Positive);
    const int accept=range.accept,reject=range.reject;
    for(int x:{-accept,accept})for(int y:{-accept,accept})
        append(nearest(goal,x,y,Label::Positive,range),Label::Positive);
    const auto distractor=[&](int x,int y){append(nearest(goal,x,y,Label::Negative,range),Label::Negative);};
    for(int s:{-1,1}) {
        distractor(s*reject,s*(reject/3));
        distractor(s*(reject/3),s*reject);
        distractor(s*reject,0);
        distractor(0,s*reject);
    }
    for(int t:{goal[1],goal[2]}) {
        const int first=std::min(std::max(t-27,60),440);
        append(Packet{20,first,first+MinInterval,520},Label::Negative);
    }
    append(Packet{20,60,100,520},Label::Negative);
    append(Packet{20,440,480,520},Label::Negative);
    return p;
}

// Second and third pulses at the least interval, over the whole pattern.
inline std::vector<Packet> closePairs(const Packet& goal,const std::vector<Packet>& training,
                                      const Range& range={}) {
    std::vector<Packet> rows;
    for(int first=60;first<=440;first+=10) {
        const Packet row{20,first,first+MinInterval,520};
        if(label(goal,row,range)==Label::Negative &&
           std::find(training.begin(),training.end(),row)==training.end())rows.push_back(row);
    }
    return rows;
}

struct Pass {
    Structure structure;
    Calibration bounds;
    // Intervals to the last pulse in the two limiting patterns.
    std::array<int,3> weakest{},strongest{};
    int index=0;
    void add(int row,const std::array<int,3>& lag,Label expected,double early,double late) {
        bounds.observe(row,expected,early,late);
        if(bounds.upperRow==row)weakest=lag;
        if(bounds.lowerRow==row)strongest=lag;
    }
    double margin() const {
        check(bounds.positives && bounds.negatives && bounds.high+bounds.low>0,"presentation_classes");
        return (bounds.high-bounds.low)/(bounds.high+bounds.low);
    }
};

// Neighbouring structures in the order of trial. First the pulse whose
// interval differs most between the limiting patterns, away from the
// distractor, then both together, then the remaining neighbours.
inline std::vector<Structure> neighbours(const Pass& p,int step,Kind kind) {
    std::array<int,3> contrast{};
    for(int i:{1,2})contrast[i]=p.weakest[i]-p.strongest[i];
    std::array<int,2> order{1,2};
    if(std::abs(contrast[2])>std::abs(contrast[1]))order={2,1};
    const auto sign=[&](int i){return (contrast[i]>0)-(contrast[i]<0);};
    std::vector<Structure> result;
    auto move=[&](std::initializer_list<std::pair<int,int>> shifts) {
        auto trial=p.structure;
        for(const auto& [i,direction]:shifts)trial.place[i]+=direction*step;
        if(valid(trial,kind))result.push_back(trial);
    };
    for(int i:order)if(sign(i))move({{i,sign(i)}});
    if(sign(1) && sign(2))move({{1,sign(1)},{2,sign(2)}});
    for(int i:order) {
        if(sign(i))move({{i,-sign(i)}});
        else {move({{i,1}});move({{i,-1}});}
    }
    move({{1,1},{2,-1}});
    move({{1,-1},{2,1}});
    move({{1,1},{2,1}});
    move({{1,-1},{2,-1}});
    move({{0,1}});
    move({{0,-1}});
    return result;
}

// Sections from the mean intervals of the accepted patterns, 0.2 ms each.
inline Numbers sections(const std::vector<Example>& rows) {
    std::array<double,3> sum{};
    int count=0;
    for(const auto& row:rows)if(row.expected==Label::Positive) {
        ++count;
        for(int i=0;i<3;++i)sum[i]+=row.ticks[3]-row.ticks[i];
    }
    check(count>0,"presentation_no_positive");
    Numbers place{1,1,1,1};
    for(int i=0;i<3;++i)place[i]=1+int(std::round(sum[i]/count/4.));
    return place;
}

inline std::vector<Numbers> countVariants(int scheme,const Numbers& place) {
    std::vector<Numbers> all;
    if(scheme==Previous)all={{1,1,1,1}};
    else if(scheme==Common)all={{1,2,2,1},{1,3,2,1},{2,3,3,1},{1,1,1,1},{2,4,3,1}};
    else all={{1,normalizedCount(place[1]),normalizedCount(place[2]),1},
              {1,2,2,1},{1,3,3,1},{2,3,3,1},{1,1,1,1}};
    std::vector<Numbers> result;
    for(const auto& row:all)
        if(std::find(result.begin(),result.end(),row)==result.end())result.push_back(row);
    return result;
}

// The network is reached through two calls only: measure presents the whole
// current training panel, scan presents the close pairs, adds the strongest
// one to the panel if it exceeds the lower bound, and tells whether it did.
struct Trainer {
    Kind kind=Kind::Common;
    Settings settings;
    std::function<Pass(const Structure&,const char*)> measure;
    std::function<bool(const Pass&)> scan;

    // Change one place at a time as long as the margin grows.
    Pass climb(Pass best) const {
        int used=0;
        for(int step:{4,1}) {
            if(step!=1 && kind!=Kind::Axon)continue;
            std::vector<Structure> seen{best.structure};
            for(bool improved=true;improved && used<settings.transfers;) {
                improved=false;
                for(const auto& trial:neighbours(best,step,kind)) {
                    if(std::find(seen.begin(),seen.end(),trial)!=seen.end())continue;
                    if(used>=settings.transfers)break;
                    seen.push_back(trial);
                    ++used;
                    const auto pass=measure(trial,"transfer");
                    if(pass.margin()>best.margin()){best=pass;improved=true;break;}
                }
            }
        }
        return best;
    }
    // The panel can grow, so the retained structure is measured again.
    Pass search(const Structure& start,const char* purpose) const {
        auto best=measure(start,purpose);
        for(int round=0;round<Rounds;++round) {
            best=climb(best);
            if(best.margin()<=0 || !settings.hardPanel || !scan(best))break;
            best=measure(best.structure,"extended");
        }
        return best;
    }
    struct Result {
        Pass best;
        int variants=0;
    };
    Result dendrites(const Numbers& place) const {
        std::vector<Pass> found;
        for(const auto& synapses:countVariants(settings.scheme,place)) {
            const Structure start{place,synapses};
            check(valid(start,kind),"packet_refined_start");
            found.push_back(search(start,"calculated"));
            if(found.back().margin()>=Goal)break;
        }
        // Variants are compared on the final panel, common to all of them.
        const int variants=int(found.size());
        if(variants>1)for(auto& pass:found)pass=measure(pass.structure,"variant");
        const auto best=std::max_element(found.begin(),found.end(),[](const Pass& a,const Pass& b){
            return a.margin()<b.margin();
        });
        return {*best,variants};
    }
    // Lengths that align the arrivals are given. A late intermediate pulse
    // costs more than an early one, hence the shorter branches.
    Result axon(const Numbers& aligned,int section=1) const {
        Structure start{aligned};
        start.section=section;
        start.synapses.fill(normalizedCount(section));
        for(int i:{1,2})start.place[i]-=settings.trim;
        if(!valid(start,kind))start.place=aligned;
        return {search(start,"trimmed"),1};
    }
};

// The joint scheme: the lengths are found again for every section, each time
// from the same panel. The neighbouring sections are tried as long as the
// margin on the training panel grows. Returns the index of the chosen width.
inline int chooseWidth(int accept,const std::function<double(int)>& margin) {
    std::map<int,double> known;
    const auto at=[&](int i) {
        const auto found=known.find(i);
        return found!=known.end() ? found->second : known[i]=margin(i);
    };
    int best=initialWidth(accept);
    double score=at(best);
    for(;;) {
        int next=-1;
        double value=0;
        for(int i:{best-1,best+1})if(i>=0 && i<int(Widths.size())) {
            const double x=at(i);
            if(next<0 || x>value){next=i;value=x;}
        }
        if(value<=score)return best;
        best=next;score=value;
    }
}
} // namespace NMSDK::TimeLearner::ShortPacket::Refined
