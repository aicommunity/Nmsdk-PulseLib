#pragma once
#include "LabModel.h"
#include "../../../Core/NeuronLabAnalysis.h"
namespace NMSDK::lab {
// Shared behaviour does not make parameter profiles interchangeable.
inline bool isArticleProfile(const QString& type){
    return type=="NArticleNeuron" || type=="NArticleNeuronN01"
        || type=="NArticleNeuron2015" || type=="NArticleNeuron2022Table";
}
struct Trace {
    QJsonObject meta;
    QStringList names;
    QVector<double> data;
    // Time axes are properties of columns. Resolve the component metadata
    // once, outside the per-sample plotting and comparison loops.
    QVector<quint8> timeColumns;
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
        timeColumns.resize(names.size());
        for(int i=0;i<names.size();++i)timeColumns[i]=input(i)?0:1;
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
    bool counter(int c)const{return names.value(c).endsWith(".EventCount");}
    bool spikes(int c) const{
        auto key=names.value(c);
        bool article=isArticleProfile(meta.value("components").toObject().value(key.section('.',0,-2)).toString());
        return meta.value("units").toObject().value(key)=="pulse"||key.endsWith(".Signal")||(article&&key.endsWith(".Output[1]"))||key.endsWith("LTZone.Output")||key.endsWith(".EventCount");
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
    double time(int i,int col) const {return val(i,timeColumns.value(col,1));}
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
}
