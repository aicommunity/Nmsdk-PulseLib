#pragma once
#include "LabTrace.h"

namespace NMSDK::lab {
// One observation belongs to a single live custom plan. A loaded plan cannot
// recreate a Start, a confirmed interruption, or a fresh Repeat point command.
class LabSeriesPractice {
    enum class Phase {Idle,Waiting,Active,Stopping,Interrupted,Saved,Ready,Repeating};
    Phase state=Phase::Idle;
    QString current,stopped;
    int next=0,picked=-1;
    QJsonObject plan;
    QJsonArray runs,rows;
    bool resumed=false;
    static double delay(int index){return index<2?.015:index<4?.06:.09;}

    static bool prescribed(const QJsonObject& p) {
        const auto points=p["points"].toArray();
        if(points.size()!=6 || QUuid(p["id"].toString()).isNull() ||
           p["x"]!="PGenerator.Delay" || p["y"]!="" || p["repeats"]!=2 ||
           p["duration"]!=160 || p["start"]!=0.0 || p["end"]!=.16 ||
           p["metric"]!=0.0 || p["kind"]!=0.0 || p["channel"]!="CSNM.Output[0]")return false;
        for(int i=0;i<points.size();++i) {
            const auto v=points.at(i).toObject();
            if(v["id"]!=p["id"].toString()+"-"+QString::number(i) || v["repeat"]!=i%2+1 ||
               v["x"]!=delay(i) || v["y"]!=0.0 || v.contains("done"))return false;
        }
        return true;
    }
    static bool configuration(const Project& model,int index) {
        return model.hz==8000 && model.get("CSNM.Gain").toDouble()==.3 &&
               model.get("IaF.Gain").toDouble()==1 && model.get("PGenerator.Delay").toDouble()==delay(index) &&
               model.get("PGenerator.Amplitude").toDouble()==1 && model.get("PGenerator.PulseLength").toDouble()==.001;
    }
    static QString projection(const Trace& t,int index,double maximum) {
        // Column order can change between children. Compare by signal name.
        const int stimulus=t.col("PGenerator.Output"),output=t.col("CSNM.Output[0]");
        if(t.hz!=8000 || t.count()!=1280 || t.names.size()<9 || t.names.size()>128 ||
           stimulus<2 || output<2 || t.id.isEmpty())return {};
        const int start=index<2?120:index<4?480:720;
        double peak=t.val(0,output);
        QByteArray data;
        for(int i=0;i<t.count();++i) {
            const auto v=t.val(i,output);
            if(!std::isfinite(v) || !std::isfinite(t.val(i,0)) || !std::isfinite(t.val(i,1)) ||
               std::abs(t.val(i,0)-double(i)/8000)>1e-12 ||
               std::abs(t.val(i,1)-double(i+1)/8000)>1e-12 ||
               t.val(i,stimulus)!=(i>=start&&i<start+8?1.:0.))return {};
            peak=qMax(peak,v);
            data.append(reinterpret_cast<const char*>(&v),sizeof(v));
        }
        if(!std::isfinite(maximum)||maximum!=peak)return {};
        return QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());
    }
    bool fresh(const QString& id)const{
        return !QUuid(id).isNull() && id!=stopped && !runs.contains(id);
    }
public:
    void reset(){*this=LabSeriesPractice{};}
    void begin(bool local,const QJsonObject& p){
        reset();
        if(local&&prescribed(p)){plan=p;state=Phase::Waiting;}
    }
    void launched(const QJsonObject& p,int index,const QString& id,const Project& model) {
        if(state==Phase::Idle)return;
        if(state!=Phase::Waiting || p!=plan || index!=next || !fresh(id) || !configuration(model,index))return reset();
        current=id;state=Phase::Active;
    }
    void stop(const QString& id){
        if(state==Phase::Active&&current==id&&next>0&&next<6&&!resumed)state=Phase::Stopping;
        else reset();
    }
    void interrupted(const QJsonObject& p,int index,const QString& id,bool requested) {
        if(state!=Phase::Stopping || plan!=p || index!=next || current!=id || !requested)return reset();
        stopped=id;current.clear();state=Phase::Interrupted;
    }
    void resume(const QJsonObject& p) {
        if(state!=Phase::Interrupted||plan!=p)return reset();
        resumed=true;
        state=Phase::Waiting;
    }
    void done(const QJsonObject& p,int index,const QString& id,const Project& model,const Trace& t) {
        if(state==Phase::Idle)return;
        if(state!=Phase::Active || index!=next || id!=current || !configuration(model,index))return reset();
        auto expected=plan["points"].toArray();
        const auto points=p["points"].toArray();
        if(expected.size()!=6||points.size()!=6)return reset();
        const auto row=points.at(index).toObject();
        auto original=row;
        for(auto key:{"done","samples","runId","value","folder"})original.remove(key);
        if(original!=expected.at(index).toObject() || row["done"]!=true || row["samples"]!=1280 ||
           row["runId"]!=t.id || !row["value"].isDouble())return reset();
        expected[index]=row;
        plan["points"]=expected;
        if(plan!=p)return reset();
        const auto digest=projection(t,index,row["value"].toDouble());
        if(digest.isEmpty())return reset();
        for(const auto previous:rows)if(previous.toObject()["trace"].toString()==t.id)return reset();
        rows.append(QJsonObject{{"trace",t.id},{"digest",digest}});
        runs.append(current);
        current.clear();
        ++next;
        state=next==6?Phase::Saved:Phase::Waiting;
    }
    void committed(const QJsonObject& p) {
        if(state==Phase::Saved){
            if(plan!=p||!resumed||stopped.isEmpty())return reset();
            state=Phase::Ready;
        }
    }
    void opened(const QJsonObject& p,int i,const Trace& t){
        picked=-1;
        if(state==Phase::Ready&&plan==p&&(i==2||i==3)&&rows.at(i).toObject()["trace"].toString()==t.id &&
           rows.at(i).toObject()["digest"].toString()==projection(t,i,p["points"].toArray().at(i).toObject()["value"].toDouble()))
            picked=i;
    }
    void repeating(const QJsonObject& p,int i,const QString& id,const Project& model){
        if(state!=Phase::Ready || plan!=p || (i!=2&&i!=3) || picked!=i ||
           !fresh(id) || !configuration(model,i))return reset();
        state=Phase::Repeating;
        current=id;
    }
    void remote(){if(state==Phase::Repeating)reset();}
    template<class Accept>
    void finish(const QString& id,bool ok,const Trace& t,const Project& model,Accept notify) {
        if(state!=Phase::Repeating)return;
        if(!ok||current!=id||!configuration(model,picked))return reset();
        const auto target=plan["points"].toArray().at(picked).toObject();
        const auto digest=projection(t,picked,target["value"].toDouble());
        if(digest.isEmpty()||digest!=rows.at(picked).toObject()["digest"].toString())return reset();
        for(const auto previous:rows)if(previous.toObject()["trace"].toString()==t.id)return reset();
        runs.append(id);
        notify(runs,QJsonArray{plan["id"],stopped,rows,picked,t.id,digest});
        reset();
    }
};
}
