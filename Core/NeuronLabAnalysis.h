#pragma once
#include <algorithm>
#include <vector>
#include <stdexcept>
#include <cmath>

namespace NMSDK::lab {
// Pure numerical routines shared by GUI runs and worker-produced recordings.
struct NeuronSeriesRunner {
    static std::vector<double> range(double a,double b,int count,bool logarithmic){
        if(!std::isfinite(a)||!std::isfinite(b)||count<2||count>10000||(logarithmic&&(a<=0||b<=0)))
            throw std::invalid_argument("Invalid range");
        std::vector<double> out;
        for(int i=0;i<count;++i){
            const double t=double(i)/(count-1);
            out.push_back(logarithmic?std::exp((1-t)*std::log(a)+t*std::log(b)):(1-t)*a+t*b);
        }
        out.front()=a;out.back()=b;
        return out;
    }
};
struct Measurement {
    double minimum=NAN,maximum=NAN,peak=NAN,latency=NAN,frequency=NAN,isiRate=NAN,width=NAN,
        rms=NAN,maxError=NAN,relative=NAN,interval=NAN,attenuation=NAN,phase=NAN;
    double peakDelay=NAN,commonFirst=NAN,commonLast=NAN;
    // A missing observation interval is distinct from a silent recording.
    double missed=NAN,extra=NAN;
    int count=0,burst=0,matched=0,interpolated=0;
};
template<typename Trace> Measurement measure(const Trace& a,int c,double from,double to,const Trace* other=nullptr,
                           int ref=-1,int stimulus=-1,double tolerance=.00025,double gap=.02){
    Measurement r;
    if(c<2||to<=from||!a.count())return r;
    auto times=a.events(c,from,to),off=a.events(c,from,to,true);
    if(stimulus<2)stimulus=a.firstInput();
    auto input=a.events(stimulus,from,to);
    r.count=int(times.size());
    if(a.counter(c)){
        r.count=0;for(int i=0;i<a.count();++i)if(a.val(i,0)>=from && a.val(i,0)<to)r.count+=int(a.val(i,c));
    }
    r.frequency=r.count/(to-from);
    if(times.size()>1){
        r.interval=(times.back()-times.front())/(times.size()-1);
        if(r.interval>0)r.isiRate=1./r.interval;
    }
    if(!input.empty())for(auto t:times)if(t>=input.front()){
        r.latency=t-input.front();
        if(input.size()>1 && input[1]>input[0])r.phase=std::fmod(360*r.latency/(input[1]-input[0]),360.);
        break;
    }
    double width=0;int pairs=0,j=0,burst=0;
    for(int k=0;k<int(times.size());++k){
        burst=k && times[k]-times[k-1]<=gap?burst+1:1;
        r.burst=std::max(r.burst,burst);
        while(j<int(off.size()) && off[j]<=times[k])++j;
        if(j<int(off.size()) && (k+1==int(times.size())||off[j]<=times[k+1])){width+=off[j++]-times[k];++pairs;}
    }
    if(pairs)r.width=width/pairs;
    const bool binary=a.input(c)||a.spikes(c);
    const bool compare=other&&other->count()&&ref>=2&&a.unit(c)==other->unit(ref)
        &&binary==(other->input(ref)||other->spikes(ref));
    double sum=0,norm=0,maxErr=0,lo=INFINITY,hi=-INFINITY,referencePeak=NAN;
    double pairedMin=INFINITY,pairedMax=-INFINITY,pairedPeak=NAN;
    int h=0;
    for(int i=0;i<a.count();++i){
        double t=a.time(i,c),v=a.val(i,c);
        if(t<from||t>=to||!std::isfinite(v))continue;
        if(!std::isfinite(r.maximum)||v>r.maximum){r.maximum=v;r.peak=t;}
        if(!std::isfinite(r.minimum)||v<r.minimum)r.minimum=v;
        if(!compare||binary)continue;
        while(h<other->count() && other->time(h,ref)<t-1e-12)++h;
        if(h>=other->count())continue;
        double w=other->val(h,ref),u=other->time(h,ref);
        if(u>t+1e-12){
            if(!h)continue;
            double b=other->time(h-1,ref);
            if(u<=b)continue;
            w+=(other->val(h-1,ref)-w)*(u-t)/(u-b);
        }
        if(!std::isfinite(w))continue;
        // Preserve the local extrema, but compare only the matched sample pairs.
        if(!r.matched)r.commonFirst=t;
        r.commonLast=t;
        if(u>t+1e-12)++r.interpolated;
        if(v>pairedMax)pairedPeak=t;
        pairedMin=std::min(pairedMin,v);pairedMax=std::max(pairedMax,v);
        if(w>hi)referencePeak=t;
        lo=std::min(lo,w);hi=std::max(hi,w);
        maxErr=std::max(maxErr,std::abs(v-w));sum+=(v-w)*(v-w);norm+=w*w;++r.matched;
    }
    if(r.matched){
        r.peakDelay=pairedPeak-referencePeak;
        r.rms=std::sqrt(sum/r.matched);r.maxError=maxErr;
        if(norm>0)r.relative=std::sqrt(sum/norm);
        if(hi>lo)r.attenuation=(pairedMax-pairedMin)/(hi-lo);
    }
    if(compare&&binary){
        const auto start=std::max({from,a.observedFrom(c),other->observedFrom(ref)});
        const auto end=std::min({a.observedTo(c),other->observedTo(ref),to});
        if(end<start||start>=to)return r;
        // Both traces must be observed before an unmatched event can be counted.
        r.commonFirst=start;r.commonLast=end;r.missed=r.extra=0;
        const auto limit=std::min(to,std::nextafter(end,INFINITY));
        auto ev=other->events(ref,start,limit);int p=0;
        for(auto t:times){
            if(t<start||t>=limit)continue;
            while(p<int(ev.size())&&ev[p]<t-tolerance){++p;++r.missed;}
            if(p<int(ev.size()) && ev[p]<=t+tolerance)++p;else ++r.extra;
        }
        r.missed+=int(ev.size())-p;
    }
    return r;
}
}
