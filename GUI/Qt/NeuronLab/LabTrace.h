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
    QString origin,id;
    // Keep an unambiguous key for every data column, including legacy archives.
    // Avoid collisions with literal headings such as "U [1]" and the time axes.
    static QStringList uniqueLabels(QStringList labels){
        QHash<QString,int> count,next;
        QSet<QString> taken{"t0","t1"};
        for(const auto& key:labels){++count[key];taken.insert(key);}
        for(auto& key:labels){
            if(count.value(key)==1 && !key.isEmpty() && key!="t0" && key!="t1")continue;
            const auto base=key.isEmpty()?trLab("Столбец","Column"):key;
            QString label;
            do{label=base+" ["+QString::number(++next[base])+"]";}while(taken.contains(label));
            taken.insert(label);key=label;
        }
        return labels;
    }
    int count() const{return names.empty()?0:int(data.size()/names.size());}
    double val(int r,int c) const{
        return r<0||r>=count()||c<0||c>=names.size()?NAN:data[r*names.size()+c];
    }
    int col(QString key) const{return names.indexOf(key);}
    void init(QJsonObject obj){
        meta=obj;names=meta["columns"].toVariant().toStringList();hz=meta["hz"].toDouble();
        require(names.size()>=3 && names[0]=="t0" && names[1]=="t1" && hz>0,"Invalid trace");
        id=meta.value("traceId").toString();
        if(id.isEmpty())id=QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto labels=uniqueLabels(names.mid(2));
        if(labels!=names.mid(2)){
            meta["sourceColumns"]=meta["columns"];
            auto units=meta["units"].toObject();
            for(int i=2;i<names.size();++i){
                if(units.contains(names[i]))units[labels[i-2]]=units.value(names[i]);
                names[i]=labels[i-2];
            }
            meta["columns"]=QJsonArray::fromStringList(names);meta["units"]=units;
        }
        configure(meta.value("channelSettings").toObject());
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
    QJsonObject settings(int c)const{return meta.value("channelSettings").toObject().value(names.value(c)).toObject();}
    QString role(int c)const{return settings(c).value("role").toString();}
    QString assigned(QString roleName)const{
        for(int i=2;i<names.size();++i)if(role(i)==roleName)return names[i];
        return {};
    }
    void configure(QJsonObject channels){
        if(!channels.isEmpty())meta["channelSettings"]=channels;
        else meta.remove("channelSettings");
        timeColumns.resize(names.size());
        for(int i=0;i<names.size();++i){
            const auto time=settings(i).value("clock").toInt(-1);
            timeColumns[i]=time==0||time==1?time:(generator(i)?0:1);
        }
    }
    bool generator(int c) const{
        const auto key=names.value(c),cl=meta["components"].toObject().value(key.section('.',0,0)).toString();
        return !key.section('.',0,0).contains("Neuron") && (cl.contains("Generator")||cl=="NPulseSchedule"||cl=="NPulseRestSource"||key.contains("PGenerator"))&&key.endsWith(".Output");
    }
    bool input(int c)const{
        if(settings(c).value("type")=="continuous")return false;
        return role(c)=="stimulus"||generator(c);
    }
    bool customEdge(int c)const{return settings(c).value("type")=="edge";}
    bool crossing(int i,int c)const{
        const auto cfg=settings(c);
        const auto v=val(i,c),prior=i?val(i-1,c):0,threshold=cfg.value("threshold").toDouble();
        return cfg.value("falling").toBool()?prior>threshold&&v<=threshold:v>threshold&&prior<=threshold;
    }
    bool counter(int c)const{return settings(c).value("type").toString().isEmpty()&&names.value(c).endsWith(".EventCount");}
    bool spikes(int c) const{
        auto key=names.value(c);
        const auto mode=settings(c).value("type").toString();
        if(!mode.isEmpty())return mode=="edge";
        bool article=isArticleProfile(meta.value("components").toObject().value(key.section('.',0,-2)).toString());
        return meta.value("units").toObject().value(key)=="pulse"||key.endsWith(".Signal")||(article&&key.endsWith(".Output[1]"))||key.endsWith("LTZone.Output")||key.endsWith(".EventCount");
    }
    QString unit(int c) const{
        auto key=names.value(c);
        const auto chosen=settings(c).value("unit").toString();
        if(!chosen.isEmpty())return chosen;
        auto custom=meta["units"].toObject().value(key).toString();
        if(!custom.isEmpty())return custom;
        if(key.contains("Offset")||key.endsWith(".Output[2]"))return "s";
        if(key.contains("Conductance"))return "S";
        if(key.endsWith(".Output")&&meta.value("components").toObject().value(key.section('.',0,-2)).toString().contains("ChannelCable"))return "V";
        if(spikes(c)||input(c))return "pulse";
        return "a.u.";
    }
    double time(int i,int col) const {return val(i,timeColumns.value(col,1));}
    int offsetColumn(int c,bool end=false)const{
        if(!spikes(c)||customEdge(c))return -1;
        auto path=names.value(c).section('.',0,-2);
        int off=col(path+QString(".SwitchOffset[%1]").arg(end?1:0));
        return off<0&&!end?col(path+".Output[2]"):off;
    }
    double observedFrom(int c)const{return offsetColumn(c)>=2?val(0,0):time(0,c);}
    double observedTo(int c)const{return time(count()-1,c);}
    QString clockName(int c)const{
        return offsetColumn(c)>=2?"t0 + δ":names.value(timeColumns.value(c,1));
    }
    QVector<double> events(int c,double from,double to,bool end=false,QVector<int>* rows=nullptr) const {
        QVector<double> result;
        if(c<2||c>=names.size()||(!input(c)&&!spikes(c)))return result;
        const auto key=names[c];
        const int off=offsetColumn(c,end);
        const auto cfg=settings(c);
        const bool explicitEdge=customEdge(c);
        const bool falling=cfg.value("falling").toBool();
        const double threshold=cfg.value("threshold").toDouble();
        const bool flag=key.endsWith(".Output[1]") || key.endsWith(".EventCount");
        for(int i=0;i<count();++i){
            const auto v=val(i,c),prior=i?val(i-1,c):0;
            double t;
            if(explicitEdge){
                if(falling!=end ? !(prior>threshold&&v<=threshold) : !(v>threshold&&prior<=threshold))continue;
                t=time(i,c);
            }else if(off>=2){
                if(!(val(i,off)>=0))continue;
                t=val(i,0)+val(i,off);
            }else{
                if(flag?(end||v<=0):(end?!(prior>0&&v<=0):!(v>0&&prior<=0)))continue;
                t=time(i,c);
            }
            if(t>=from && t<to){result.append(t);if(rows)rows->append(i);}
        }
        return result;
    }
    int firstInput() const{
        const int chosen=col(assigned("stimulus"));
        if(chosen>=2&&input(chosen))return chosen;
        int found=-1;
        for(int i=2;i<names.size();++i)if(input(i)){
            if(found>=2)return -1;
            found=i;
        }
        return found;
    }
};
}
