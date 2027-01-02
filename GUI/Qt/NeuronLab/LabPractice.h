#pragma once
#include "LabTrace.h"
#include "LabSeriesPractice.h"

namespace NMSDK::lab {
// Window-local observations only. No credit from presence, an imported trace,
// a reference or a Python fixture. No project names or file locations leave Qt.
class LabPractice {
    struct Sample {
        QString run, trace, digest;
        double t0=0,t1=0;
        bool original=false;
        bool matches(const Trace& t) const {
            return !run.isEmpty() && trace==t.id && t.count()==3200 && digest==recording(t);
        }
    };
    struct Flight {
        QString run;
        bool step=false, first=false, stop=false, half=false;
        int speed=-1, ticks=0;
    } flight;
    struct Transfer {
        Sample sample;
        QString destination;
        QByteArray table;
    } transfer;
    struct Session {
        bool verified=false, edited=false;
        Sample full, fast, slow, pin;
        QByteArray table;
    } session;
    QJsonArray rows;

    static QString hash(const QJsonArray& items) {
        return QString::fromLatin1(QCryptographicHash::hash(
            QJsonDocument(items).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex());
    }
    static QString recording(const Trace& t) {
        if(t.hz!=8000 || t.count()!=3200 || t.names.size()<9 || t.names.size()>128 ||
           t.data.size()!=t.names.size()*3200 || t.id.isEmpty())return {};
        const auto bytes=QByteArray::fromRawData(reinterpret_cast<const char*>(t.data.constData()),
                                                int(t.data.size()*sizeof(double)));
        return hash({QJsonArray::fromStringList(t.names),t.hz,t.meta.value("components"),
                     t.meta.value("units"),t.meta.value("channelSettings"),
                     QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())});
    }
    void accept(const QString& topic,const QString& action,const QJsonArray& runs,const QJsonArray& data) {
        const auto runKey=hash({"course-evidence/1","neuron-lab",runs});
        const auto proofKey=hash({"course-practice/1","window",topic,action,runKey,data});
        for(const auto item:rows)if(item.toObject()["proofKey"]==proofKey)return;
        if(rows.size()>=32)rows.removeFirst();
        rows.append(QJsonObject{{"topic",topic},{"skill","desktop"},{"action",action},{"interface","window"},
                                {"runKey",runKey},{"proofKey",proofKey},
                                {"completedAt",double(QDateTime::currentMSecsSinceEpoch())}});
    }
    static bool equivalent(QDomNode a,QDomNode b) {
        // Attribute order in cloned DOMs is not stable across all Qt builds.
        if(a.nodeType()!=b.nodeType() || a.nodeName()!=b.nodeName() || a.nodeValue()!=b.nodeValue())return false;
        const auto left=a.attributes(),right=b.attributes();
        if(left.count()!=right.count())return false;
        for(int i=0;i<left.count();++i) {
            const auto v=left.item(i),other=right.namedItem(v.nodeName());
            if(other.isNull() || other.nodeValue()!=v.nodeValue())return false;
        }
        auto l=a.firstChild(),r=b.firstChild();
        for(;!l.isNull()&&!r.isNull();l=l.nextSibling(),r=r.nextSibling())if(!equivalent(l,r))return false;
        return l.isNull()&&r.isNull();
    }
    static bool conditions(const Project& initial,const Project& live,bool half) {
        if(live.hz!=8000 || initial.hz!=8000 || initial.ini!=live.ini ||
           live.file!=initial.file || live.modelFile!=initial.modelFile || live.paramFile!=initial.paramFile ||
           live.get("CSNM.Gain").toDouble()!=.3 || live.get("IaF.Gain").toDouble()!=1 ||
           live.get("CSNM.Mode").toDouble()!=3 || live.get("IaF.Mode").toDouble()!=2 ||
           live.get("PGenerator.Amplitude").toDouble()!=(half?.5:1.))return false;
        auto expected=initial.clone();
        if(half)expected.set("PGenerator.Amplitude",live.get("PGenerator.Amplitude"));
        return equivalent(expected.model,live.model)&&equivalent(expected.params,live.params);
    }
    static bool valid(const Trace& t,int count,double amplitude) {
        if(t.hz!=8000 || t.id.isEmpty() || t.count()!=count || t.names.size()<9 || t.names.size()>128 ||
           t.names.at(0)!="t0" || t.names.at(1)!="t1" || t.data.size()!=count*t.names.size())return false;
        const auto components=t.meta["components"].toObject();
        if(components["PGenerator"]!="NPGenerator" || components["CSNM"]!="NArticleNeuron" ||
           components["IaF"]!="NArticleNeuron")return false;
        const int stimulus=t.col("PGenerator.Output");
        if(stimulus<2)return false;
        for(const auto& model:QStringList{"CSNM","IaF"})
            for(int j=0;j<3;++j)if(t.col(model+".Output["+QString::number(j)+"]")<2)return false;
        for(const auto value:t.data)if(!std::isfinite(value))return false;
        for(int i=0;i<count;++i) {
            const bool pulse=(i>=800&&i<808)||(i>=2400&&i<2408);
            if(std::abs(t.val(i,0)-double(i)/8000)>1e-12 ||
               std::abs(t.val(i,1)-double(i+1)/8000)>1e-12 ||
               t.val(i,stimulus)!=(pulse?amplitude:0.))return false;
        }
        return true;
    }
    static QByteArray csvDigest(const Trace& t) {
        // Recreate the expected UTF-8 table independently of the export path.
        QCryptographicHash hashCsv(QCryptographicHash::Sha256);
        auto quoted=[](QString text){return '"'+text.replace("\"","\"\"").toUtf8()+'"';};
        QByteArray line;
        for(const QString& name:t.names) {
            if(!line.isEmpty())line+=',';
            line+=quoted(name);
        }
        hashCsv.addData(line+'\n');
        for(int i=0;i<t.count();++i) {
            line.clear();
            for(int c=0;c<t.names.size();++c) {
                if(c)line+=',';
                line+=quoted(QString::number(t.val(i,c),'g',17));
            }
            hashCsv.addData(line+'\n');
        }
        return hashCsv.result().toHex();
    }

public:
    LabSeriesPractice series;
    bool initialSeries(const Project& initial,const Project& live)const{
        return session.verified&&conditions(initial,live,false);
    }
    QJsonArray evidence()const{return rows;}
    void detached(){session={};flight={};series.reset();} // keep a pending independent export until it is reopened
    void opened(const QByteArray& inputs,bool catalogue) {
        detached();
        // SHA-256 of the three normalized input digests in load order, see
        // Scripts/ResearchPortal/native_course.py for an independent calculation.
        session.verified=catalogue && inputs=="101572385bb970abbb5d974d1d2be05114efb7b34179e1755b7332a622a989ec";
    }
    void clearRun(){flight={};session.full={};session.table.clear();}
    void start(const QString& run,bool toolbar,bool step,int tempo,double duration,
               const Project& initial,const Project& live,const Trace& reference) {
        clearRun();
        if(!toolbar || !session.verified || run.isEmpty() || duration!=400)return;
        const bool half=live.get("PGenerator.Amplitude").toDouble()==.5;
        if((half&&(!session.edited||step||!session.pin.matches(reference))) ||
           !conditions(initial,live,half))return;
        flight.run=run;
        flight.step=step;
        flight.half=half;
        flight.speed=tempo;
    }
    void changedTempo(){flight.speed=-1;}
    void invalidate(){flight={};series.remote();}
    void accepted(const QString& run,const Trace& trace,bool paused,bool single) {
        if(flight.run.isEmpty())return;
        if(flight.run!=run || trace.count()<=flight.ticks || trace.count()>3200){invalidate();return;}
        flight.ticks=trace.count();
        if(flight.step) {
            if(!paused || !single || flight.ticks!=1 || !valid(trace,1,1)){invalidate();return;}
            flight.first=true;
        }
    }
    void userStop(){flight.stop=flight.first;}
    void finished(const QString& run,bool ok,bool cancelled,const Trace& record,const Trace& reference,
                  const Project& initial,const Project& live) {
        series.finish(run,ok&&!cancelled,record,live,[&](const QJsonArray& ids,const QJsonArray& details){
            accept("07","resume-series",ids,details);
        });
        const Flight f=flight;
        invalidate();
        if(!ok || f.run.isEmpty() || run!=f.run || record.count()!=f.ticks ||
           !conditions(initial,live,f.half))return;
        if(f.step) {
            if(f.stop && cancelled && f.first && valid(record,1,1))
                accept("01","first-step",{run},{record.id,record.hz,record.val(0,0),record.val(0,1)});
            return;
        }
        if(cancelled || !valid(record,3200,f.half?.5:1.))return;
        const Sample completed{run,record.id,recording(record),record.val(800,0),record.val(800,1),!f.half};
        session.full=completed;
        if(f.half) {
            const auto& pin=session.pin;
            if(session.edited && pin.matches(reference) && pin.run!=run && pin.trace!=record.id &&
               valid(reference,3200,1))
                accept("04","amplitude",{pin.run,run},{pin.digest,completed.digest,1.,.5,.3,1.});
            return;
        }
        if(f.speed!=0&&f.speed!=2)return;
        auto& current=f.speed==0?session.fast:session.slow;
        current=completed;
        const auto& fast=session.fast;
        const auto& slow=session.slow;
        if(!fast.run.isEmpty()&&!slow.run.isEmpty()&&fast.run!=slow.run&&fast.trace!=slow.trace &&
           std::abs(fast.t0-slow.t0)<=1e-12 && std::abs(fast.t1-slow.t1)<=1e-12)
            accept("02","compare-tempo",{fast.run,slow.run},
                   {fast.digest,slow.digest,800,fast.t0,fast.t1,slow.t0,slow.t1});
    }
    void pinned(const Trace& reference) {
        session.edited=false;
        session.pin=session.full.original&&session.full.matches(reference)?session.full:Sample{};
    }
    void changed(const QString& id,const Project& before,const Project& after) {
        session.edited=id=="PGenerator.Amplitude" && !session.pin.run.isEmpty() &&
                       before.get(id).toDouble()==1. && after.get(id).toDouble()==.5;
    }
    void exported(const Trace& table,const QJsonObject& metadata) {
        session.table.clear();
        if(!session.full.matches(table) || metadata["format"]!="NeuronLabCSV/1" ||
           metadata["columns"]!=QJsonArray::fromStringList(table.names) ||
           metadata["units"]!=table.meta.value("units") ||
           metadata["channelSettings"]!=table.meta.value("channelSettings") ||
           metadata["components"]!=table.meta.value("components"))return;
        const auto digest=csvDigest(table);
        if(metadata["sha256"]==QString::fromLatin1(digest))session.table=digest;
    }
    void copied(const QString& target,const Trace& trace) {
        if(session.table.isEmpty()||!session.full.matches(trace))return;
        const auto file=QFileInfo(target+"/experiment.json").canonicalFilePath();
        if(!file.isEmpty())transfer={session.full,file,session.table};
    }
    void reopened(const QString& file,const Trace& trace) {
        if(transfer.destination.isEmpty() || QFileInfo(file).canonicalFilePath()!=transfer.destination)return;
        if(transfer.sample.matches(trace))
            accept("06","readback",{transfer.sample.run},{transfer.sample.digest,QString::fromLatin1(transfer.table)});
        transfer={};
    }
};
}
