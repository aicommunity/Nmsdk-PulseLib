#pragma once
#include "LabModel.h"
namespace NMSDK::lab {
struct Trace {
    QJsonObject meta;
    QStringList names;
    QVector<double> data;
    double hz=0;
    QString origin;
    int count() const{return names.empty()?0:int(data.size()/names.size());}
    double val(int r,int c) const{
        return r<0||r>=count()||c<0||c>=names.size()?NAN:data[r*names.size()+c];
    }
    int col(QString key) const{return names.indexOf(key);}
    void init(QJsonObject obj){
        meta=obj;names=meta["columns"].toVariant().toStringList();hz=meta["hz"].toDouble();
        require(names.size()>=3 && names[0]=="t0" && names[1]=="t1" && hz>0,"Invalid trace");
        data.clear();
    }
    void append(QByteArray bytes){
        require(bytes.size()%(8*names.size())==0 && qint64(bytes.size())+8LL*data.size()<1536LL*1024*1024,"Invalid or oversized trace");
        auto n=data.size();data.resize(n+bytes.size()/8);
        if(!bytes.isEmpty())std::memcpy(data.data()+n,bytes.constData(),bytes.size());
    }
    void open(QString path,bool compressed=false){
        init(json(path+".json"));
        auto bytes=load(path+(compressed?".dat":".bin"));
        append(compressed?qUncompress(bytes):bytes);
        require(count()>0,"Empty recording");
        origin=meta.value("origin").toString(meta.value("kind").toString(meta.value("build").toString()));
    }
    int index(double t) const{
        int a=0,b=count();
        while(a<b){int mid=(a+b)/2;if(val(mid,1)<t)a=mid+1;else b=mid;}
        return qMin(a,count()-1);
    }
    bool input(int c) const{
        const auto key=names.value(c),cl=meta["components"].toObject().value(key.section('.',0,0)).toString();
        return !key.section('.',0,0).contains("Neuron") && (cl.contains("Generator")||cl=="NPulseSchedule"||cl=="NPulseRestSource"||key.contains("PGenerator"))&&key.endsWith(".Output");
    }
    bool spikes(int c) const{
        auto key=names.value(c);
        return meta.value("units").toObject().value(key)=="pulse"||key.endsWith(".Signal")||key.endsWith(".Output[1]")||key.endsWith("LTZone.Output")||key.endsWith(".EventCount");
    }
    QString unit(int c) const{
        auto key=names.value(c);
        auto custom=meta["units"].toObject().value(key).toString();
        if(!custom.isEmpty())return custom;
        if(key.contains("Offset")||key.endsWith(".Output[2]"))return "s";
        if(key.contains("Conductance"))return "S";
        if(key.endsWith(".Output")&&meta.value("components").toObject().value(key.section('.',0,-2)).toString().contains("ChannelCable"))return "V";
        if(spikes(c)||input(c))return "pulse";
        return "a.u.";
    }
    double time(int i,int col) const {return val(i,input(col)?0:1);}
    QVector<double> events(int c,double from,double to,bool end=false) const {
        QVector<double> result;
        if(c<2||c>=names.size()||(!input(c)&&!spikes(c)))return result;
        const auto key=names[c],path=key.section('.',0,-2);
        int off=spikes(c)?col(path+QString(".SwitchOffset[%1]").arg(end?1:0)):-1;
        if(!end && off<0 && spikes(c))off=col(path+".Output[2]");
        const bool flag=key.endsWith(".Output[1]") || key.endsWith(".EventCount");
        for(int i=0;i<count();++i){
            const auto v=val(i,c),prior=i?val(i-1,c):0;
            double t;
            if(off>=2){
                if(!(val(i,off)>=0))continue;
                t=val(i,0)+val(i,off);
            }else{
                if(flag?(end||v<=0):(end?!(prior>0&&v<=0):!(v>0&&prior<=0)))continue;
                t=time(i,c);
            }
            if(t>=from && t<to)result.append(t);
        }
        return result;
    }
    int firstInput() const{for(int i=2;i<names.size();++i)if(input(i))return i;return -1;}
};
struct Measurement {
    double minimum=NAN,maximum=NAN,peak=NAN,latency=NAN,frequency=NAN,isiRate=NAN,width=NAN,
        rms=NAN,maxError=NAN,relative=NAN,interval=NAN,attenuation=NAN,phase=NAN;
    int count=0,missed=0,extra=0,burst=0;
};
inline Measurement measure(const Trace& a,int c,double from,double to,const Trace* other=nullptr,
                           int ref=-1,int stimulus=-1,double tolerance=.00025,double gap=.02){
    Measurement r;
    if(c<2||to<=from)return r;
    auto times=a.events(c,from,to),off=a.events(c,from,to,true);
    if(stimulus<2)stimulus=a.firstInput();
    auto input=a.events(stimulus,from,to);
    r.count=times.size();
    if(a.names[c].endsWith(".EventCount")){
        r.count=0;for(int i=0;i<a.count();++i)if(a.val(i,0)>=from && a.val(i,0)<to)r.count+=int(a.val(i,c));
    }
    r.frequency=r.count/(to-from);
    if(times.size()>1){
        r.interval=(times.last()-times.first())/(times.size()-1);
        if(r.interval>0)r.isiRate=1./r.interval;
    }
    if(!input.empty())for(auto t:times)if(t>=input.first()){
        r.latency=t-input.first();
        if(input.size()>1 && input[1]>input[0])r.phase=std::fmod(360*r.latency/(input[1]-input[0]),360.);
        break;
    }
    double width=0;int pairs=0,j=0,burst=0;
    for(int k=0;k<times.size();++k){
        burst=k && times[k]-times[k-1]<=gap?burst+1:1;
        r.burst=qMax(r.burst,burst);
        while(j<off.size() && off[j]<=times[k])++j;
        if(j<off.size() && (k+1==times.size()||off[j]<=times[k+1])){width+=off[j++]-times[k];++pairs;}
    }
    if(pairs)r.width=width/pairs;
    const bool compare=other&&ref>=2&&a.unit(c)==other->unit(ref);
    double sum=0,norm=0,maxErr=0,lo=INFINITY,hi=-INFINITY;int matched=0;
    const bool binary=a.input(c)||a.spikes(c);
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
        lo=qMin(lo,w);hi=qMax(hi,w);
        maxErr=qMax(maxErr,std::abs(v-w));sum+=(v-w)*(v-w);norm+=w*w;++matched;
    }
    if(matched){
        r.rms=std::sqrt(sum/matched);r.maxError=maxErr;
        if(norm>0)r.relative=std::sqrt(sum/norm);
        if(hi>lo)r.attenuation=(r.maximum-r.minimum)/(hi-lo);
    }
    if(compare&&binary){
        auto ev=other->events(ref,from,to);int p=0;
        for(auto t:times){
            while(p<ev.size()&&ev[p]<t-tolerance){++p;++r.missed;}
            if(p<ev.size() && ev[p]<=t+tolerance)++p;else ++r.extra;
        }
        r.missed+=ev.size()-p;
    }
    return r;
}
}
