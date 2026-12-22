#pragma once
// Autonomous four-pulse learner for the fixed 20 kHz, 25 pF receiver.
// The only observation supplied by the caller is the target packet.
// All state is per invocation. Failures never return a partial classifier.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace NMSDK { namespace TimeLearner { namespace ShortPacket {
using Packet = std::array<int,4>;
using Panel = std::array<Packet,7>;
using Curve = std::vector<double>;
constexpr int Samples = 30001;
// Search and labelled development measurements only. Frozen recognition
// retains the original full 30001-sample recording, including the tail.
constexpr int DevelopmentSamples = 1600;
constexpr double Reserve = 4e-10;

inline void check(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(message);
}
inline bool valid(const Packet& t) {
    return t[0]==20 && t[3]==520 && t[1]>=60 && t[2]<=480 && t[2]-t[1]>=40;
}
inline Panel panel(Packet t) {
    check(valid(t), "invalid 20 kHz target");
    Panel p;
    p.fill(t);
    --p[1][1]; ++p[2][2]; ++p[3][1]; --p[4][2];
    --p[5][1]; --p[5][2];
    p[6]={20,60,std::max(100,560-t[2]),520};
    for (size_t i=1;i<p.size();++i) {
        check(valid(p[i]), "unresolved neighbour");
        check(std::find(p.begin(),p.begin()+i,p[i])==p.begin()+i,"duplicate control");
    }
    return p;
}
inline int peak(const Curve& v, int lo=0, int end=Samples) {
    return int(std::max_element(v.begin()+lo,v.begin()+std::min(end,int(v.size())))-v.begin());
}
struct Separation {
    double low=0,high=0;
    int tick=0,worst=0;
    void observe(const Curve& v,int index) {
        if (!index) {
            tick=peak(v,520);
            high=v[tick];
            low=v[peak(v,0,520)];
        } else {
            const double x=v[peak(v)];
            if (x>low) { low=x; worst=index; }
        }
    }
    double threshold() const {
        const double t=low+(high-low)/2;
        check(low+Reserve<t && t<high-Reserve && t<1,"insufficient separation");
        return t;
    }
};

// The axon has one active stem and four pairs of delay elements.
struct Axon {
    double gain=2.1598832842500046, turnOn=.019279869369902336;
    Packet delays{};
    double threshold=0;
};
struct Spikes {
    Packet rise{}, fall{};
    double gainMin=1.6,gainMax=2.4;
    double thirdGain=0, previousGain=0;
    double secondLimit=0, nextLimit=.024;
};
inline Spikes stem(const Packet& t, const Axon& a, double edge=.024) {
    Spikes result;
    double state=0,exc=-1,inh=1,potential=0,drive=0,feedback=0,c=0,x=0,y=0;
    bool previous=false,older=false;
    int count=0;
    for (int k=0;k<Samples;++k) {
        bool pulse=false;
        for (int j:t) pulse |= j<=k && k<j+20;
        state+=(pulse-state)/(older && !pulse ? 5. : 20.);
        exc+=(state-1.-a.gain*older-exc)/5.;
        inh+=(1.-a.gain*older-inh)/5.;
        potential+=((previous ? -a.turnOn : exc+inh)-potential)/(.00144*20000);
        const bool high=potential>=a.turnOn || (previous && potential>=0);
        // Follow the same two-tick recovery history for the affine boundary.
        if (count<3) {
            drive+=(state-drive)/5.;
            feedback+=(-2.*older-feedback)/5.;
            c+=((previous ? 0. : drive)-c)/28.8;
            x+=((previous ? 0. : feedback)-x)/28.8;
            y+=(-double(previous)-y)/28.8;
            const double den=y-double(!previous);
            if (den!=0) {
                if ((count<2 || (count==2 && previous)) && x<0) {
                    const double crossing=-(c+den*a.turnOn)/x;
                    if(high) result.gainMax=std::min(result.gainMax,crossing);
                    else result.gainMin=std::max(result.gainMin,crossing);
                }
                const double bound=-(c+x*a.gain)/den;
                if (count<2 && bound>edge) result.nextLimit=std::min(result.nextLimit,bound);
                if (high && !previous && count==1) result.secondLimit=bound;
                if(count==2 && !previous && x<0) {
                    result.previousGain=result.thirdGain;
                    result.thirdGain=-(c+den*a.turnOn)/x;
                }
            }
        }
        if (high && !previous) {
            check(count<4,"extra stem pulse");
            result.rise[count++]=k;
        }
        if(!high && previous)result.fall[count-1]=k;
        older=previous;
        previous=high;
    }
    check(count==4 && !previous,"unresolved stem train");
    return result;
}
inline Curve soma(const Packet& starts,const Packet& delays) {
    Curve v(Samples);
    for (int delay:delays) {
        double transmitter=0,dendrite=0,body=0;
        for (int k=0;k<Samples;++k) {
            bool pulse=false;
            for (int j:starts) pulse |= j+delay+40<=k && k<j+delay+60;
            transmitter+=(pulse-transmitter)/20.;
            const double load=(1./86e6)*transmitter*1e7;
            dendrite+=.2*(1+load)*(load-(1+load)*dendrite);
            body+=.2*(dendrite-body);
            v[k]+=body/4;
        }
    }
    return v;
}
// For a prescribed sequence of stem states, the switching potential is
// affine in feedback gain and firing threshold. Intersect the permitted
// half-planes through the third onset. No sweep of parameters or timings.
struct StemSetting { double gain, threshold; };
using StemRegion=std::vector<StemSetting>;
inline void constrainStem(StemRegion& region, double c,double x,double y) {
    StemRegion kept;
    auto distance=[&](StemSetting p){return c+x*p.gain+y*p.threshold-1.e-12;};
    auto a=region.back();
    double da=distance(a);
    for(auto b:region) {
        const double db=distance(b);
        if((da<0)!=(db<0)) {
            const double f=da/(da-db);
            kept.push_back({a.gain+f*(b.gain-a.gain),a.threshold+f*(b.threshold-a.threshold)});
        }
        if(db>=0)kept.push_back(b);
        a=b;
        da=db;
    }
    region.swap(kept);
}
inline void preservePrefix(StemRegion& region,Packet t,const Spikes& ref,int onset,bool second=false) {
    double state=0,drive=0,feedback=0,c=0,x=0,y=0;
    bool previous=false,older=false;
    check(onset>ref.fall[second?0:1] && onset<Samples,"invalid requested onset");
    for(int k=0;k<=onset;++k) {
        bool pulse=false;
        for(int j:t)pulse|=j<=k && k<j+20;
        state+=(pulse-state)/(older && !pulse ? 5. : 20.);
        drive+=(state-drive)/5.;
        feedback+=(-2.*older-feedback)/5.;
        c+=((previous ? 0. : drive)-c)/28.8;
        x+=((previous ? 0. : feedback)-x)/28.8;
        y+=(-double(previous)-y)/28.8;
        const bool high=(k>=ref.rise[0] && k<ref.fall[0]) ||
                        (!second && k>=ref.rise[1] && k<ref.fall[1]) || k==onset;
        const double sign=high?1.:-1.;
        constrainStem(region,sign*c,sign*x,sign*(y-double(!previous)));
        if(region.empty())return;
        older=previous;
        previous=high;
    }
}
inline StemRegion stemRegion(const Panel& p,const std::array<Spikes,7>& lines) {
    StemRegion region={{1.6,.016},{2.4,.016},{2.4,.024},{1.6,.024}};
    for(int i:{0,2,4}) {
        preservePrefix(region,p[i],lines[i],lines[0].rise[2]+p[i][2]-p[0][2]);
        if(region.empty())break;
    }
    return region;
}
// Largest simultaneous fractional changes about a candidate setting:
// |dg|<=r*g and |dh|<=r*h. Each oriented supporting line of the convex
// prefix polygon must also contain the worst corner of this rectangle.
inline double stemSlack(const StemRegion& region,StemSetting p) {
    double r=1.;
    auto a=region.back();
    for(auto b:region) {
        const double x=a.threshold-b.threshold, y=b.gain-a.gain;
        const double weight=std::abs(x)*p.gain+std::abs(y)*p.threshold;
        if(weight>0)r=std::min(r,(x*(p.gain-a.gain)+y*(p.threshold-a.threshold))/weight);
        a=b;
    }
    return r;
}
inline StemSetting robustStemCenter(const StemRegion& region,StemSetting fallback) {
    auto best=fallback;
    if(region.size()<3 || stemSlack(region,best)<=0)return best;
    double lo=stemSlack(region,best),hi=1.;
    for(int pass=0;pass<40;++pass) {
        const double r=(lo+hi)/2;
        auto inner=region;
        auto a=region.back();
        for(auto b:region) {
            double x=a.threshold-b.threshold,y=b.gain-a.gain;
            const double scale=std::abs(x)+std::abs(y)*.01;
            if(scale>0) {
                x/=scale;y/=scale;
                constrainStem(inner,-x*a.gain-y*a.threshold,x-r*std::abs(x),y-r*std::abs(y));
                if(inner.empty())break;
            }
            a=b;
        }
        if(inner.empty()){hi=r;continue;}
        lo=r;
        StemSetting q{};
        for(auto p:inner){q.gain+=p.gain;q.threshold+=p.threshold;}
        q.gain/=inner.size();q.threshold/=inner.size();
        if(stemSlack(region,q)>stemSlack(region,best))best=q;
    }
    return best;
}
inline StemSetting fitStemEdges(const Panel& p,std::array<Spikes,7>& lines,int direction=0) {
    auto region=stemRegion(p,lines);
    const bool changedFall=region.empty() && direction;
    if(changedFall) {
        // More feedback is needed to delay a late neighbour, less to
        // advance an early one. Move only the second falling edge by
        // one tick. Rebuild the recovery history for all three packets.
        check(std::abs(direction)==1,"invalid stem correction");
        auto shifted=lines;
        for(int i:{0,2,4}) {
            shifted[i].fall[1]+=direction;
            check(shifted[i].fall[1]>shifted[i].rise[1],"empty second pulse");
        }
        region=stemRegion(p,shifted);
        if(!region.empty())lines=shifted;
    }
    check(!region.empty(),"incompatible stem edge constraints");
    StemSetting center{};
    for(auto q:region){center.gain+=q.gain;center.threshold+=q.threshold;}
    auto centroid=StemSetting{center.gain/region.size(),center.threshold/region.size()};
    if(!changedFall)return centroid;
    // The slack applies to the constrained prefix only. Preserve every
    // trained onset (including the fourth) before adopting a new point.
    const auto candidate=robustStemCenter(region,centroid);
    if(stemSlack(region,candidate)<=stemSlack(region,centroid))return centroid;
    Axon before,after;
    before.gain=centroid.gain;before.turnOn=centroid.threshold;
    after.gain=candidate.gain;after.turnOn=candidate.threshold;
    auto joint=p[0];++joint[1];++joint[2];
    try {
        for(int i=0;i<8;++i) {
            const auto t=i<7?p[i]:joint;
            const auto q=stem(t,after);
            if(q.rise!=stem(t,before).rise)return centroid;
            if((i==0 || i==2 || i==4) &&
               (q.fall[0]!=lines[i].fall[0] || q.fall[1]!=lines[i].fall[1]))return centroid;
        }
    } catch(const std::invalid_argument&) { return centroid; }
    return candidate;
}
// If the threshold alone cannot separate a second-onset collision,
// preserve the first rise and fall. Intersect the three prefix regions
// through the desired second rise. The next fall remains free.
inline StemSetting fitSecondOnset(const Panel& p,const Spikes& ref) {
    StemRegion region={{1.6,.016},{2.4,.016},{2.4,.024},{1.6,.024}};
    for(int i:{0,1,3}) {
        preservePrefix(region,p[i],ref,ref.rise[1]+p[i][1]-p[0][1],true);
        check(!region.empty(),"incompatible second onset constraints");
    }
    StemSetting center{};
    for(auto q:region){center.gain+=q.gain;center.threshold+=q.threshold;}
    return robustStemCenter(region,{center.gain/region.size(),center.threshold/region.size()});
}
inline Axon trainAxon(Packet target,bool recover=false) {
    const auto p=panel(target);
    Axon a;
    std::array<Spikes,7> lines;
    int twin=0;
    bool correctedSecond=false;
    for (int i=0;i<7;++i) {
        lines[i]=stem(p[i],a);
        if (i && lines[i].rise==lines[0].rise) {
            check(!twin && (std::abs(p[i][1]-target[1])==1 || (recover && (i==2 || i==4))),"unresolved onset collision");
            twin=i;
        }
    }
    if(recover && !twin && target[2]-target[1]<=60 &&
       (lines[0].rise[2]==lines[2].rise[2] || lines[0].rise[2]==lines[4].rise[2])) twin=2;
    if(recover && (twin==2 || twin==4)) {
        // With the first two rises fixed, the third crossing is affine
        // in feedback gain up to the next change of recovery history.
        const auto& goal=lines[0];
        const auto& early=lines[4];
        const auto& late=lines[2];
        const int tick=goal.rise[2];
        check(early.rise[2]>=tick-1 && early.rise[2]<=tick &&
              late.rise[2]>=tick && late.rise[2]<=tick+1,"unresolved third timing");
        const double lower=std::max({1.6,goal.previousGain,
            late.rise[2]==tick ? late.thirdGain : late.previousGain});
        const double upper=std::min({2.4,goal.thirdGain,
            early.rise[2]==tick ? early.previousGain : early.thirdGain});
        const double low=std::max(lower,goal.gainMin);
        const double high=std::min(upper,goal.gainMax);
        if(low<high) {
            double mid=(lower+upper)/2;
            a.gain=mid>low && mid<high ? mid : (low+high)/2;
        } else {
            const int direction=lower>goal.gainMax ? 1 : upper<goal.gainMin ? -1 : 0;
            auto setting=fitStemEdges(p,lines,direction);
            a.gain=setting.gain;
            a.turnOn=setting.threshold;
        }
        for(int i=0;i<7;++i) {
            const auto prior=lines[i].rise, fall=lines[i].fall;
            lines[i]=stem(p[i],a);
            check(!i || lines[i].rise!=lines[0].rise,"third-rise collision");
            if(i==0 || i==2 || i==4) {
                check(lines[i].rise[0]==prior[0] && lines[i].rise[1]==prior[1]
                      && lines[i].fall[0]==fall[0] && lines[i].fall[1]==fall[1]
                      && lines[i].rise[2]==tick+p[i][2]-target[2],"third-rise history changed");
            }
        }
    } else if (twin) {
        const double edge=lines[p[twin][1]>target[1]?twin:0].secondLimit;
        double upper=.024;
        for (const auto& t:p) upper=std::min(upper,stem(t,a,edge).nextLimit);
        const auto ref=lines[0];
        if(a.turnOn<edge && edge<upper) {
            a.turnOn=(edge+upper)/2;
        } else {
            check(recover,"no admissible switch");
            const auto setting=fitSecondOnset(p,ref);
            a.gain=setting.gain;
            a.turnOn=setting.threshold;
            correctedSecond=true;
        }
        for (int i=0;i<7;++i) {
            lines[i]=stem(p[i],a);
            if(correctedSecond && (i==0 || i==1 || i==3))
                check(lines[i].rise[0]==ref.rise[0] && lines[i].fall[0]==ref.fall[0] &&
                      lines[i].rise[1]==ref.rise[1]+p[i][1]-target[1],"second-rise history changed");
            check(!i || lines[i].rise!=lines[0].rise,"unresolved onset collision");
        }
    }
    const auto& goal=lines[0].rise;
    for (int j=0;j<4;++j) a.delays[j]=40+goal[3]-goal[j];
    auto assess=[&]() {
        Separation s;
        for (int i=0;i<7;++i) s.observe(soma(lines[i].rise,a.delays),i);
        return s;
    };
    auto s=assess();
    if (s.high-s.low<=2*Reserve) {
        const auto& other=lines[s.worst].rise;
        // The joint early control can displace both interior onsets.
        // Shift the corresponding delays together once and remeasure all rows.
        if(correctedSecond && other[3]==goal[3] && other[1]-goal[1]==other[2]-goal[2]
           && std::abs(other[1]-goal[1])==1) {
            for(int i:{1,2})a.delays[i]+=other[i]-goal[i];
            s=assess();
            a.threshold=s.threshold();
            return a;
        }
        int j=0;
        // A late third pulse can move the fourth rise by the same
        // tick. Keep the final delay fixed and move only the third.
        const bool coupled=other[3]!=goal[3] && other[3]-goal[3]==other[2]-goal[2];
        for(int i=0;i<(coupled?3:4);++i) if(other[i]!=goal[i]) {
            check(!j && (i==1 || i==2) && std::abs(other[i]-goal[i])==1,
                  "no directed delay correction");
            j=i;
        }
        check(j!=0,"unresolved early maximum");
        a.delays[j]+=other[j]-goal[j];
        s=assess();
    }
    a.threshold=s.threshold();
    return a;
}

// The recorder supplies measured amplitudes only after a silent pass.
inline double calibratedThreshold(double early,double late,const std::array<double,16>& foils) {
    check(std::isfinite(early) && std::isfinite(late),"invalid target measurement");
    for(double value:foils) {
        check(std::isfinite(value),"invalid foil measurement");
        early=std::max(early,value);
    }
    const double level=(early+late)/2;
    check(0<level && level<1 && early<level && level<late,"no calibration gap");
    return level;
}

// Branch lengths count sections from the soma. In shared mode the first
// two logical inputs excite one physical contact at the tip.
struct Branch {
    int length=0, site=0, contacts=1, resistance=86000000, sharedResistance=86000000;
    int extension=0, isolatedOffset=0;
    double amplitudeError=0;
    double middle=1, distal=1, threshold=0;
    bool paired=false;
};
inline Curve transmitter(Packet t,int size) {
    Curve z(size);
    double v=0;
    for(int k=0;k<size;++k) {
        bool on=false;
        for(int x:t) on |= x<=k && k<x+20;
        v+=(double(on)-v)/20.;
        z[k]=v;
    }
    return z;
}
inline Curve response(const Branch& b, const Curve& signal, bool solo=false, bool distalOnly=false,
                      bool disableMiddle=false, bool disableTip=false) {
    Curve v(signal.size());
    const int end=solo ? b.site : (b.extension ? b.extension : b.length);
    for(int j=end;j>=0;--j) {
        double scale=j>=2 && j<=b.site ? b.middle : j>b.site && j<=b.length ? b.distal : 1;
        double gain=j==b.site ? b.contacts*1.e7/b.resistance :
            j==end ? 1.e7/b.sharedResistance : !solo && (j==1 || j==b.length) ? 1.e7/86.e6 : 0.;
        // Removing a contact eliminates both drive and shunt. Keep the
        // physical cable and the proximal synapse for the ablation test.
        if((disableMiddle && j==b.site) || (disableTip && j==end))gain=0.;
        double x=0;
        for(size_t k=0;k<v.size();++k) {
            double z=gain*signal[k], h=1+z;
            x+=(.2/scale)*h*(v[k]+(distalOnly && j!=end ? 0. : z)-h*x);
            v[k]=x;
        }
    }
    return v;
}
inline void matchAmplitude(Branch& b,const Curve& src,int anchor,double reference) {
    double r=b.resistance;
    for(int i=0;i<8;++i) {
        auto y=response(b,src,true);
        const int k=peak(y,anchor-6,anchor+7);
        const double err=y[k]-reference;
        if(std::abs(err)<1.e-8) return;
        auto probe=b;
        probe.resistance+=1000;
        const double slope=(response(probe,src,true)[k]-y[k])/1000;
        check(slope<0,"nonpositive middle sensitivity");
        r=std::max(8600000.,std::min(86000000.,b.resistance-err/slope));
        b.resistance=int(std::round(r));
    }
    throw std::invalid_argument("unresolved amplitude");
}

struct Design {
    Branch start;
    int anchor;
    double reference;
    int thirdTick=0;
    bool corrected=false;
};

// The narrow search returns an endpoint if the maximum lies outside.
// Follow the rising side to the first actual maximum, never a remote peak.
inline int localMaximum(const Curve& y,int anchor) {
    int k=peak(y,anchor-6,anchor+7);
    int direction=k<anchor ? -1 : 1;
    while(std::abs(k-anchor)<40 && y[k+direction]>y[k])k+=direction;
    check(std::abs(k-anchor)<40 && y[k]>std::max(y[k-1],y[k+1]),"unresolved local maximum");
    return k;
}
// Interpolate only inside a measured crossing. Never extrapolate again.
inline int bracketedSite(int site1,int tick1,int site2,int tick2,int anchor) {
    check((tick1-anchor)*(tick2-anchor)<0 && (site2-site1)*(tick2-tick1)>0,
          "unbracketed middle maximum");
    const int low=std::min(site1,site2)+1,high=std::max(site1,site2)-1;
    check(low<=high,"no intermediate site");
    int step=int(std::round(double(anchor-tick1)*(site2-site1)/(tick2-tick1)));
    return std::clamp(site1+step,low,high);
}
inline Design initial(Packet t,const Curve& src,bool recover=false) {
    Branch b;
    b.site=1;
    auto y=response(b,src,true);
    Packet refs{};
    for(int i=0;i<4;++i) {
        const int end=i<3?t[i+1]:int(y.size());
        const int k=refs[i]=peak(y,t[i],end);
        check(k>t[i] && k+1<end && y[k]>std::max(y[k-1],y[k+1]),"unresolved reference");
    }
    int anchor=refs[3];
    b.site=1+(anchor-refs[2]+1)/4;
    auto single=response(b,src,true);
    int k=peak(single,anchor-6,anchor+7);
    bool corrected=false;
    if(std::abs(k-anchor)>2) {
        const int direction=k>anchor?-1:1;
        b.site+=direction;
        auto next=response(b,src,true);
        k=peak(next,anchor-6,anchor+7);
        if(recover && std::abs(k-anchor)>2) {
            const int first=localMaximum(single,anchor);
            const int second=localMaximum(next,anchor);
            const int slope=(second-first)*direction;
            check(slope>0,"invalid peak displacement");
            const int from=b.site;
            b.site+=int(std::round(double(anchor-second)/slope));
            check(b.site>1 && b.site<512,"invalid projected site");
            next=response(b,src,true);
            k=localMaximum(next,anchor);
            if(std::abs(k-anchor)>2 && (k-anchor)*(second-anchor)<0) {
                b.site=bracketedSite(from,second,b.site,k,anchor);
                next=response(b,src,true);
                k=localMaximum(next,anchor);
            }
            corrected=true;
        }
        single.swap(next);
    }
    check(b.site>1 && std::abs(k-anchor)<=2,"middle peak outside timing tolerance");
    const double reference=y[refs[2]];
    b.contacts=int(std::floor(reference/single[k]));
    check(b.contacts==1 || b.contacts==2,"unsupported contact count");
    matchAmplitude(b,src,anchor,reference);
    if(corrected) {
        auto matched=response(b,src,true);
        const int actual=localMaximum(matched,anchor);
        check(std::abs(actual-anchor)<=2 && std::abs(matched[actual]-reference)<1e-8,
              "projected contact mismatch");
    }
    b.length=b.site+1;
    const auto drive=response(b,src,false,true);
    b.length+=(anchor-peak(drive,0,520)+2)/4;
    if(b.contacts==1 && anchor-4*(b.length-1)<(refs[0]+refs[1])/2.-2) {
        b.extension=b.length;
        b.length=1+int(std::nearbyint((anchor-refs[1])/4.));
    }
    check(b.site<b.length && b.length<=512 && (!b.extension ||
          (b.extension>b.length && b.extension<=512)),"invalid branch geometry");
    return {b,anchor,reference,refs[2],corrected};
}

// The isolated response eliminates the middle gain from the local
// constraints. The remaining coordinates are section delays and tip gain.
using Point = std::array<double,3>;
struct Plane { Point normal; double offset; };
inline double dot(Point a, Point b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
inline Branch layout(const Design& design,const Curve& src,Point x) {
    auto b=design.start;
    const int move=b.extension ? std::max(b.length-b.extension+1,std::min(b.length-b.site-1,int(std::round(-x[1])))) : std::min(b.length-b.site-1,std::max(0,int(std::round(-x[1]))));
    b.length-=move;
    b.middle+=x[0]*.8/(b.site-1);
    b.distal+=(x[1]+move)*.8/(b.length-b.site);
    b.sharedResistance=int(std::round(86e6/(1+x[2])));
    matchAmplitude(b,src,design.anchor,design.reference);
    return b;
}
inline Packet earlyMaximum(Packet early,const Branch& b) {
    auto amplitude=[&](int delta) {
        Packet q=early;
        q[2]+=delta;
        auto y=response(b,transmitter(q,1200));
        return y[peak(y)];
    };
    double y=amplitude(0), right=amplitude(1);
    double left=early[2]>100 ? amplitude(-1) : y;
    if(y>=std::max(left,right)) return early;
    int direction=right>=left ? 1 : -1;
    if(direction<0 && early[2]==101) {early[2]=100;return early;}
    double secondAmplitude=amplitude(2*direction);
    double curvature=y-2*std::max(left,right)+secondAmplitude;
    int step=curvature<0 ? int(std::round(std::min(8.,std::max(1.,1+(y-secondAmplitude)/(2*curvature))))) : 2;
    int best=0;
    for(int shift: {direction,2*direction,direction*(step-1),direction*step,direction*(step+1)}) {
        if(early[2]+shift<100 || early[2]+shift>480) continue;
        double a=amplitude(shift);
        if(a>y) {best=shift;y=a;}
    }
    early[2]+=best;
    return early;
}

inline Branch innerContactGeometry(Packet t,int anchor,int ref) {
    const int gap=t[2]-t[1];
    // Initial spacing estimate only. A unit cable section contributes
    // 20 ticks^2 of variance, the transmitter and pulse about 380+33.
    // Approximate two nearby maxima by a symmetric pair of broadened
    // responses. All decisions below use the original nonlinear response.
    double center=1+(anchor-ref)/4.;
    double span=std::sqrt(4*(20*center+413)+gap*gap/3.);
    Branch base;
    base.site=int(std::round(center-(span-gap)/8));
    base.length=int(std::round(center+(span+gap)/8));
    check(base.site>1 && base.site<base.length && base.length<=512,"invalid paired geometry");
    check(valid({20,t[1]+1,t[2]+1,520}),"invalid paired neighbour");
    return base;
}

// D437. The restricted paired fit varies only cable capacitances.
enum class PairedFit { Full, Capacitances };
inline Branch balanceInnerContacts(Packet t, int anchor, int ref, double amplitude,
                                   PairedFit mode=PairedFit::Full, int* acceptedStep=nullptr) {
    const bool capacitive=mode==PairedFit::Capacitances;
    check(!capacitive || t[2]-t[1]<=60,"packet_close_interval");
    auto p=panel(t);
    const int gap=t[2]-t[1];
    Branch base=innerContactGeometry(t,anchor,ref);
    // Ratio of the middle and distal conductances, keeping one at baseline.
    auto make=[&](Point x){
        Branch b=base;
        b.middle+=x[0]*.01;
        b.distal+=x[1]*.02;
        if(gap>60) {
            // Express excess group delay as whole sections, leaving only
            // the fractional part in the membrane time constants.
            const int m=base.site-1, n=base.length-base.site;
            const double dm=x[0]*.01*m/.8, dn=x[1]*.02*n/.8;
            const int jm=int(std::round(dm)), jn=int(std::round(dn));
            b.site+=jm;
            b.length+=jm+jn;
            check(b.site>1 && b.length>b.site && b.length<=512,"invalid paired step");
            b.middle=1+.8*(dm-jm)/(m+jm);
            b.distal=1+.8*(dn-jn)/(n+jn);
            check(std::abs(b.middle-1)<=.02 && std::abs(b.distal-1)<=.04,
                  "paired section scales");
        }
        if(capacitive)return b;
        b.resistance=int(std::round(86e6/(1+.08*std::max(0.,x[2]))));
        b.sharedResistance=int(std::round(86e6/(1+.08*std::max(0.,-x[2]))));
        return b;
    };
    Point x{};
    for(int pass=0;pass<12;++pass){
        auto b=make(x);
        std::array<Packet,9> panel9;
        std::copy(p.begin(),p.end(),panel9.begin());
        panel9[7]=t; ++panel9[7][1];++panel9[7][2];
        panel9[8]=earlyMaximum(p[6],b);
        auto gaps=[&](Branch q){
            std::array<double,9> v{}; double high=0;
            for(int i=0;i<9;++i) {
                auto y=response(q,transmitter(panel9[i],1400));
                if(!i)high=y[peak(y,520)];
                v[i]=high-y[peak(y,0,i?1400:520)];
            }
            return v;
        };
        auto v=gaps(b);
        if(*std::min_element(v.begin(),v.end())>2*Reserve) {
            Separation s;
            for(int i=0;i<9;++i)s.observe(response(b,transmitter(panel9[i],Samples)),i);
            b.threshold=s.threshold();
            b.paired=true;
            auto solo=response(b,transmitter(t,1400),true);
            int k=peak(solo,anchor-60,anchor+61);
            check(k>anchor-60 && k<anchor+60,"paired peak not localized");
            b.isolatedOffset=k-anchor;
            b.amplitudeError=solo[k]-amplitude;
            if(acceptedStep)*acceptedStep=pass;
            return b;
        }
        // Project the deficits of all active peaks onto the three
        // physical coordinates. Remeasure after each bounded correction.
        std::array<Point,9> slopes{};
        // The unused derivative is zero and the third coordinate stays zero.
        for(int j=0;j<(capacitive?2:3);++j) {
            auto q=x; q[j]+=.001;
            auto next=gaps(make(q));
            for(int i=0;i<9;++i)slopes[i][j]=(next[i]-v[i])/.001;
        }
        Point delta{};
        for(int sweep=0;sweep<50;++sweep) {
            for(int i=0;i<9;++i) {
                auto a=slopes[i];
                auto deficit=2.e-7-v[i]-dot(a,delta);
                double norm=dot(a,a);
                if(deficit>0 && norm>1e-25)
                    for(int j=0;j<3;++j)delta[j]+=deficit*a[j]/norm;
            }
            for(int j=0;j<3;++j){
                double limit=j==2?6.:(gap>60?8.:1.999);
                delta[j]=std::clamp(delta[j],-limit-x[j],limit-x[j]);
            }
        }
        for(int j=0;j<3;++j)x[j]+=delta[j];
    }
    throw std::invalid_argument("unresolved paired peaks");
}

struct Projection {
    int site, peakTick, limitingPanel, limitingTick, projectedTick, isolatedOffset;
    double gap, amplitudeError;
    Point position, step;
    double thirdGap=0;
};

struct ProjectionBudget : std::invalid_argument {
    ProjectionBudget():std::invalid_argument("branch projection budget"){}
};

enum class Coupling { Off, Saturated, Early };
inline Branch trainBranch(Packet t, std::vector<Projection>* history=nullptr,bool recover=false,
                          Coupling mode=Coupling::Off) {
    auto p=panel(t);
    const auto src=transmitter(t,1400);
    Design base=initial(t,src,recover);
    if(base.corrected && t[2]-t[1]<=60) {
        Separation probe;
        for(int i=0;i<7;++i)probe.observe(response(base.start,transmitter(p[i],Samples)),i);
        if(probe.high-probe.low<=2*Reserve)
            return balanceInnerContacts(t,base.anchor,base.thirdTick,base.reference);
    }

    Point x{};
    bool moved=false;
    for(int pass=0;pass<14;++pass) {
        const int m=base.start.site, length=base.start.length;
        auto b=layout(base,src,x);
        std::vector<Packet> probes(p.begin(),p.end());
        auto worst=earlyMaximum(p[6],b);
        if(worst!=p[6]) probes.push_back(worst);
        auto evaluate=[&](Branch model) {
            std::vector<Curve> values;
            for(auto q:probes) values.push_back(response(model,transmitter(q,1400)));
            return values;
        };
        const auto values=evaluate(b);
        Separation s;
        for(size_t i=0;i<values.size();++i) s.observe(values[i],int(i));
        // When the later third impulse limits separation at the anchor,
        // project onto the next sample. Final checks use the actual peak.
        const int natural=s.tick;
        // Relocation precludes another move, but does not remove a competing
        // peak. Follow the actual next tick even if the contact has moved.
        if (s.worst==2 && pass>=2 && s.high<=s.low &&
            (moved || s.tick+1==base.anchor) && peak(values[2])==s.tick+1) {
            ++s.tick;
            s.high=values[0][s.tick];
        } else if ((b.extension || (!moved && s.worst==2)) && pass>=2 && s.high<=s.low && s.tick==base.anchor) {
            ++s.tick;
            s.high=values[0][s.tick];
        }
        const auto solo=response(b,src,true);
        if(history) {
            const int k=peak(solo,base.anchor-6,base.anchor+7);
            history->push_back({m,natural,s.worst,peak(values[s.worst],0,s.worst?1400:520),
                s.tick,k-base.anchor,values[0][natural]-s.low,solo[k]-base.reference,x,{},
                values[0][natural]-values[4][peak(values[4])]});
        }
        // D331. Neither endpoint of this correction separates the early
        // third neighbour. Both scale limits are active and the isolated
        // peak has left tolerance. Relocate the pair instead of cycling.
        if(mode!=Coupling::Off && pass==1 && history && history->size()==2 &&
           b.contacts==2 && !b.extension && t[2]-t[1]>60 &&
           history->front().limitingPanel>=6 && history->front().gap<=0 &&
           history->front().thirdGap<=0 && x[1]>=.04998*(length-m)) {
            const auto& current=history->back();
            // D333. Check the actual early-third deficit even if another
            // peak masks it. Do not require the middle scale to saturate.
            const bool redirect=mode==Coupling::Early
                ? current.thirdGap<=0 && current.isolatedOffset < -2
                : s.worst==4 && s.high<=s.low && x[0]<=-.02498*(m-1) &&
                  std::abs(current.isolatedOffset)>2;
            if(redirect)return balanceInnerContacts(t,base.anchor,base.thirdTick,base.reference);
        }
        const int center=peak(solo,base.anchor-2,base.anchor+3);
        double violation=0;
        int outside=0;
        for(int k: {base.anchor-3,base.anchor+3}) {
            if(solo[k]-solo[center]+1.e-9>violation) {
                violation=solo[k]-solo[center]+1.e-9;
                outside=k;
            }
        }
        if((!outside || moved) && s.high-s.low>2*Reserve) {
            const auto isolated=response(b,src,true);
            int k=peak(isolated,base.anchor-6,base.anchor+7);
            // A relocated contact can retain a recognition margin while
            // missing the original +/-2 tick objective. Report both facts.
            b.isolatedOffset=k-base.anchor;
            b.amplitudeError=isolated[k]-base.reference;
            check(std::abs(b.isolatedOffset)<=6 && std::abs(b.amplitudeError)<=1.e-5,
                  "isolated response mismatch");
            check(std::abs(b.middle-1)<=.020000001 && std::abs(b.distal-1)<=.040000001 &&
                  std::abs(double(base.start.resistance)/b.resistance-1)<=.0200001,
                  "region correction exceeds limits");
            Separation full;
            for(size_t i=0;i<probes.size();++i)
                full.observe(response(b,transmitter(probes[i],Samples)),int(i));
            b.threshold=full.threshold();
            return b;
        }
        // Keep the limiting peak on each response and recompute it after
        // every projection. Never substitute the linear prediction for a trial.
        const Point step={.002,.002,.0001};
        std::array<std::vector<Curve>,3> perturbed;
        for(int j=0;j<3;++j) {
            auto q=x; q[j]+=step[j];
            perturbed[j]=evaluate(layout(base,src,q));
        }
        std::vector<Plane> planes;
        for(size_t i=0;i<values.size();++i) {
            int k=peak(values[i],0,i?1400:520);
            double diff=s.high-values[i][k];
            Point slope;
            for(int j=0;j<3;++j)
                slope[j]=(perturbed[j][0][s.tick]-perturbed[j][i][k]-diff)/step[j];
            planes.push_back({slope,diff});
        }
        if(outside && !moved) {
            auto q=x; q[0]+=step[0];
            auto z=response(layout(base,src,q),src,true);
            planes.push_back({{(z[center]-z[outside]-solo[center]+solo[outside])/step[0],0,0},-violation});
        }
        Point delta{};
        for(int sweep=0;sweep<28;++sweep) {
            for(const auto& plane:planes) {
                auto a=plane.normal;
                const double deficit=2.e-7-plane.offset-dot(a,delta);
                if(deficit<=0) continue;
                // Scale the gain axis separately from both delay axes.
                auto normal=a;
                normal[2]*=.0025;
                const double norm=dot(a,normal);
                if(norm>1.e-25)
                    for(int j=0;j<3;++j) delta[j]+=deficit*normal[j]/norm;
            }
            const double bound=.02499*(m-1);
            const Point low={-bound,-double(std::min(8,length-m-1)),0};
            const Point high={bound,b.extension?double(b.extension-length-1):.04999*(length-m),b.extension?0.:2.};
            for(int j=0;j<3;++j)
                delta[j]=std::max(low[j]-x[j],std::min(high[j]-x[j],delta[j]));
        }
        if(history)history->back().step=delta;
        // A saturated middle delay with a still dominant late third
        // neighbour warrants one new site and a fresh isolated fit.
        if(pass>=4 && !moved && s.worst==2 && x[0]>=.02498*(m-1) && delta[0]>=-1.e-6
           && m+1<length) {
            moved=true;
            ++base.start.site;
            matchAmplitude(base.start,src,base.anchor,base.reference);
            x[0]=-.02499*m;
            continue;
        }
        check(dot(delta,delta)>1.e-16,"incompatible region constraints");
        for(int j=0;j<3;++j) x[j]+=delta[j];
    }
    // A long branch with a double middle contact can alternate between
    // an early competing peak and the early third neighbour at the distal
    // scale bound. Only after exhaustion of the original fit, allow the
    // pair to move together, with rounding compensated in both groups.
    if(base.corrected && base.start.contacts==2 && !base.start.extension &&
       !moved && t[2]-t[1]>60)
        return balanceInnerContacts(t,base.anchor,base.thirdTick,base.reference);
    throw ProjectionBudget();
}

}}} // NMSDK::TimeLearner::ShortPacket
