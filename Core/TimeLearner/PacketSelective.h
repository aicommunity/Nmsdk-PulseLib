#pragma once
#include "PacketBaselines.h"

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

// C17R. Decisions use the known, reset training panel only. Recognition
// sees a static graph and a calibrated threshold, never a future state.
inline Fit joint(Packet t) {
    auto fit=synchronous(t);
    auto& m=fit.proposal.model;
    auto& s=fit.proposal.quality;
    if(s.initial.high-s.initial.low>2*Reserve || !s.initial.worst)return fit;
    const auto ref=stem(t,m.a).rise;
    const auto other=stem(stabilityPanel(t)[s.initial.worst],m.a).rise;
    if(other==ref || other[0]!=ref[0] || other[3]!=ref[3])return fit;
    // The existing one-step rule moves both paths only for a common
    // one-tick offset. Otherwise retain its single-path direction.
    const auto step=onsetCorrection(ref,other,true);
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
}
