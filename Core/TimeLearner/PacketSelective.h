#pragma once
#include "PacketRestricted.h"

// C16R. No calibration or recognition stimuli are inputs to either procedure.
namespace NMSDK::TimeLearner::ShortPacket::Selective {
struct Fit {
    Baseline::Proposal proposal;
    int fallbackStep=0;
};

// A266. Construct paths to synchronise the four corresponding arrivals.
// This is the initial structural design, without any subsequent local edit.
inline Fit synchronous(Packet t) {
    Fit result;
    auto& m=result.proposal.model;
    const auto starts=stem(t,m.a).rise;
    for(int j=0;j<4;++j)m.a.delays[j]=40+starts[3]-starts[j];
    auto& s=result.proposal.quality;
    s.initial=s.final=Baseline::measure(m,t,Samples);
    return result;
}

// D325. The strict construction has priority. On a projection budget failure
// only, recover the first separating state just outside the two-tick goal.
// The position must still use the original reference geometry.
inline Branch recoverState(Packet t,const std::vector<Projection>& history,int& step) {
    const auto src=transmitter(t,1400);
    const auto base=initial(t,src,true);
    for(size_t i=0;i<history.size();++i) {
        const auto& p=history[i];
        if(p.site!=base.start.site)break;
        if(std::abs(p.isolatedOffset)!=3 || p.gap<=2*Reserve)continue;
        Branch b=layout(base,src,p.position);
        const auto isolated=response(b,src,true);
        const int k=peak(isolated,base.anchor-6,base.anchor+7);
        b.isolatedOffset=k-base.anchor;
        b.amplitudeError=isolated[k]-base.reference;
        check(b.isolatedOffset==p.isolatedOffset && std::abs(b.amplitudeError)<=1.e-5,
              "isolated response mismatch");
        check(std::abs(b.middle-1)<=.020000001 && std::abs(b.distal-1)<=.040000001 &&
              std::abs(double(base.start.resistance)/b.resistance-1)<=.0200001,
              "region correction exceeds limits");
        step=int(i)+1;
        return b;
    }
    throw ProjectionBudget();
}

inline Fit finishSeparated(Packet t,Fit result) {
    auto& m=result.proposal.model;
    auto& s=result.proposal.quality;
    s.initial=s.final=Baseline::measure(m,t,Samples);
    if(s.final.high-s.final.low<=2*Reserve)return result; // native limiting pair
    const auto guard=earlyMaximum(stabilityPanel(t)[6],m.b);
    s.final.observe(Baseline::signal(m,guard),8);
    const double omitted=prefixFit(t,m.b).omitted;
    if(omitted>s.final.low){s.final.low=omitted;s.final.worst=11;}
    // Extra guards have no index in the standard native two-window pair.
    s.finish();
    m.b.threshold=s.final.threshold();
    return result;
}

inline Fit separatedBranch(Packet t) {
    Fit result;
    auto& m=result.proposal.model;
    m.dendrite=true;
    std::vector<Projection> history;
    try {
        m.b=trainBranch(t,&history,true);
    } catch(const ProjectionBudget&) {
        m.b=recoverState(t,history,result.fallbackStep);
    }
    return finishSeparated(t,result);
}

// C17R. Decisions use the known, reset training panel only. Recognition
// sees a static graph and a calibrated threshold, never a future state.
inline Fit joint(Packet t,bool coupledLast=false) {
    auto fit=synchronous(t);
    auto& m=fit.proposal.model;
    auto& s=fit.proposal.quality;
    if(s.initial.high-s.initial.low>2*Reserve || !s.initial.worst)return fit;
    const auto ref=stem(t,m.a).rise;
    const auto other=stem(stabilityPanel(t)[s.initial.worst],m.a).rise;
    if(other==ref || other[0]!=ref[0])return fit;
    Packet step{};
    if(other[3]==ref[3]) {
        step=onsetCorrection(ref,other,true);
    } else {
        // A295. The last two stem onsets can follow the same one-tick
        // shift. Use the existing trainAxon direction on physical links,
        // keeping the last path and the stem parameters fixed.
        const int delta=other[2]-ref[2];
        if(!coupledLast || other[1]!=ref[1] || std::abs(delta)!=1 ||
           other[3]-ref[3]!=delta)return fit;
        step[2]=delta;
    }
    auto q=m;
    for(int i:{1,2})q.a.delays[i]+=step[i];
    const auto& d=q.a.delays;
    if(!(d[0]>d[1] && d[1]>d[2] && d[2]>d[3]))return fit;
    ++s.proposals;
    const auto next=Baseline::measure(q,t,Samples);
    if(next.high-next.low>2*Reserve) {
        q.acceptedEdits=1;
        s.final=next;
        m=q;
    }
    return fit;
}

// D327. Use the same slope and conductance cap as the full algorithm.
// Once the branch has been constructed, keep both cable scales fixed.
inline Fit protectedBranch(Packet t) {
    auto fit=separatedBranch(t);
    auto& m=fit.proposal.model;
    auto& s=fit.proposal.quality;
    if(s.final.high-s.final.low<=2*Reserve)return fit;
    auto& b=m.b;
    const auto previous=b.sharedResistance;
    protectMiddlePair(t,b,s,false);
    if(b.sharedResistance!=previous) {
        ++m.acceptedEdits;
        const double omitted=prefixFit(t,b).omitted;
        if(omitted>s.final.low){s.final.low=omitted;s.final.worst=11;}
        s.finish();
        check(Stability::margin(s.final)>=Stability::margin(s.initial),"protected branch margin");
    }
    b.threshold=s.final.threshold();
    return fit;
}

// D331. Keep the two original projection steps in the audit. On opposite
// saturated scales the remaining budget can be spent on a paired design.
inline Fit coupledBranch(Packet t,Coupling mode=Coupling::Saturated,bool restore=false) {
    Fit f;
    auto& m=f.proposal.model;
    m.dendrite=true;
    std::vector<Projection> history;
    try {
        m.b=trainBranch(t,&history,true,mode);
    } catch (const ProjectionBudget&) {
        // D336. Only reuse the existing history on exhaustion. Never replace
        // a completed fit or repeat the projection with a different policy.
        if(!restore || history.size()!=14)throw;
        m.b=recoverState(t,history,f.fallbackStep);
        return finishSeparated(t,f);
    }
    f.fallbackStep=m.b.paired && history.size()==2 ? 2 : 0;
    f.proposal.quality=refineBranch(t,m.b);
    return f;
}

// D384. Direct paired construction, with no attempt to recover an
// earlier solution. The isolated response remains a diagnostic. Separation
// must hold for the entire training panel, including the middle pair.
inline bool hasMiddlePair(Packet t) {
    const auto probe=middlePair(t);
    return valid(probe) && t[1]-t[0]<t[2]-t[1] && probe[1]-t[1]>20;
}
inline Fit directBranch(Packet t) {
    check(hasMiddlePair(t),"no distinct middle pair");
    const auto probe=middlePair(t);
    Branch proximal;
    proximal.site=1;
    const auto y=response(proximal,transmitter(t,1400),true);
    const int anchor=peak(y,t[3]),third=peak(y,t[2],t[3]);
    check(third>t[2] && third+1<t[3] && y[third]>std::max(y[third-1],y[third+1]),
          "unresolved third reference");
    Fit fit;
    auto& p=fit.proposal;
    p.model.dendrite=true;
    auto& b=p.model.b;
    b=balanceInnerContacts(t,anchor,third,y[third]);
    p.quality=refineBranch(t,b);
    auto& s=p.quality;
    s.final.observe(Baseline::signal(p.model,probe),12);
    s.finish();
    check(Stability::margin(s.final)>=Stability::margin(s.initial),"paired guard margin");
    b.threshold=s.final.threshold();
    return fit;
}

// D341: subdivide each structural contact into four identical synapses.
// A transferred synapse changes attachment only. Group size is fixed by
// the four-tick nominal lag of one cable section at 20 kHz.
using Banks=std::array<int,4>;
constexpr double UnitResistance=344e6;

inline Curve bankResponse(const Branch& b,const Banks& banks,Packet input) {
    auto signal=transmitter(input,Samples);
    Curve y(signal.size());
    const Banks sites{b.extension,b.length,b.site,1};
    for(int j=b.extension;j>=0;--j) {
        double g=0.;
        for(int i=0;i<4;i++)if(j==sites[i])g=banks[i]*1.e7/UnitResistance;
        double v=0;
        for(size_t k=0;k<signal.size();++k) {
            const double z=g*signal[k], h=1.+z;
            v+=.2*h*(y[k]+z-h*v);
            y[k]=v;
        }
    }
    return y;
}

inline Baseline::Proposal splitContacts(Packet t,Banks& banks) {
    auto f=Baseline::fit(t,false,1);
    auto& q=f.quality;
    auto& b=f.model.b;
    const auto p=stabilityPanel(t);
    const int index=q.initial.worst;
    banks={};
    // Four distinct banks can represent at most one split group.
    if(q.initial.high-q.initial.low>2*Reserve || index<1 || index>4 ||
       b.contacts!=1 || b.extension)return f;
    const int dx=p[index][1]-t[1],dy=p[index][2]-t[2];
    if(std::abs(dx)+std::abs(dy)!=1)return f;
    Branch trial=b;
    Banks counts{};
    if(dx) {
        trial.extension=b.length+std::max(dx,0);
        trial.length=b.length+std::min(dx,0);
        counts=dx>0 ? Banks{1,3,4,4} : Banks{3,1,4,4};
    } else {
        trial.extension=b.length;
        trial.length=b.site+std::max(dy,0);
        trial.site=b.site+std::min(dy,0);
        counts=dy>0 ? Banks{4,1,3,4} : Banks{4,3,1,4};
    }
    if(trial.site<=1 || trial.site>=trial.length || trial.length>=trial.extension ||
       trial.extension>512)return f;
    trial.resistance=trial.sharedResistance=int(UnitResistance);
    ++q.proposals;
    Separation measured;
    for(int i=0;i<8;i++)measured.observe(bankResponse(trial,counts,p[i]),i);
    if(measured.high-measured.low>2*Reserve) {
        b=trial;
        banks=counts;
        q.final=measured;
        ++f.model.acceptedEdits;
    }
    return f;
}

// A272. Resolve a transferred collision. Constrain both second-onset
// neighbours as well as both third-onset neighbours in the same polygon.
// The suffix beyond the constrained prefix is always checked by simulation.
inline StemRegion jointRegion(const Panel& p,const std::array<Spikes,7>& lines) {
    StemRegion region={{1.6,.016},{2.4,.016},{2.4,.024},{1.6,.024}};
    for(int i:{0,1,3,2,4}) {
        const bool second=i==1 || i==3;
        const int j=second?1:2;
        preservePrefix(region,p[i],lines[i],lines[0].rise[j]+p[i][j]-p[0][j],second);
        if(region.empty())break;
    }
    return region;
}

inline Restricted::Fit coupledStem(Packet t) {
    Restricted::Fit f;
    f.collision=Restricted::collision(t,f.original,f.competing);
    if(!f.collision || f.collision==7 || std::abs(f.competing[1]-t[1])!=1)
        return Restricted::conditional(t);
    const auto p=panel(t);
    auto& a=f.model.a;
    const double edge=stem(f.competing[1]>t[1]?f.competing:t,a).secondLimit;
    double upper=.024;
    for(const auto& row:p)upper=std::min(upper,stem(row,a,edge).nextLimit);
    if(!(a.turnOn<edge && edge<upper))return Restricted::conditional(t);
    a.turnOn=(edge+upper)/2;
    std::array<Spikes,7> lines;
    for(int i=0;i<7;++i)lines[i]=stem(p[i],a);
    const bool early=lines[4].rise==lines[0].rise, late=lines[2].rise==lines[0].rise;
    if(early==late)return Restricted::conditional(t);
    auto region=jointRegion(p,lines);
    if(region.empty()) {
        // Less time under feedback advances the early neighbour. Apply
        // the opposite change for the late neighbour, once only.
        for(int i:{0,2,4}) {
            lines[i].fall[1]+=early?-1:1;
            check(lines[i].fall[1]>lines[i].rise[1],"empty second pulse");
        }
        region=jointRegion(p,lines);
    }
    check(!region.empty(),"incompatible joint stem history");
    StemSetting center{};
    for(auto v:region) {
        center.gain+=v.gain/region.size();
        center.threshold+=v.threshold/region.size();
    }
    const auto best=robustStemCenter(region,center);
    a.gain=best.gain;
    a.turnOn=best.threshold;
    for(int i:{0,1,3,2,4}) {
        const auto v=stem(p[i],a);
        const auto& ref=lines[i];
        check(v.rise[0]==ref.rise[0] && v.fall[0]==ref.fall[0] &&
              v.rise[1]==lines[0].rise[1]+p[i][1]-t[1],"joint second onset");
        if(i!=1 && i!=3)
            check(v.fall[1]==ref.fall[1] && v.rise[2]==lines[0].rise[2]+p[i][2]-t[2],
                  "joint third onset");
    }
    const auto goal=stem(t,a).rise;
    for(int j=0;j<4;++j)a.delays[j]=40+goal[3]-goal[j];
    const auto initial=a.delays;
    f.quality=refineAxon(t,a);
    f.model.acceptedEdits=a.delays!=initial;
    return f;
}

// A273. Choose once from the unmodified training signals. An onset
// collision cannot be removed by editing the downstream paths alone.
inline Restricted::Fit routedStem(Packet t) {
    Restricted::Fit f;
    if(Restricted::collision(t,f.original,f.competing))
        return coupledStem(t);
    const auto fixed=joint(t);
    f.model=fixed.proposal.model;
    f.quality=fixed.proposal.quality;
    return f;
}
}
