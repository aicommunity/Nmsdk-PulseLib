#pragma once
#include <QtWidgets>
#include <QtXml>
#include <QTextCodec>
#include <cmath>
#include <algorithm>
#include <stdexcept>
#include <cstring>
#include "NeuronLabMainWindow.h"
namespace NMSDK::lab {
inline bool russian(){
    auto lang=qEnvironmentVariable("NMSDK_TRAINING_LANGUAGE");
    if(lang.isEmpty()){
        static const QString saved=QSettings("NeuroModeler","NeuroModeler").value("Startup/Language").toString();
        lang=saved;
    }
    return lang=="ru" || (lang.isEmpty() && QLocale().language()==QLocale::Russian);
}
inline QString trLab(const char* ru,const char* en){return QString::fromUtf8(russian()?ru:en);}
inline void require(bool ok,QString reason){
    if(!ok)throw std::runtime_error(reason.toUtf8().constData());
}
inline QByteArray load(QString path){
    QFile f(path);
    const bool opened=f.open(QIODevice::ReadOnly);
    require(opened,path+" · "+f.errorString());
    auto data=f.readAll();
    require(f.error()==QFileDevice::NoError,path+" · "+f.errorString());
    return data;
}
inline void save(QString path,QByteArray bytes){
    QSaveFile f(path);
    // Evaluate the operation before asking Qt for its diagnostic.
    const bool saved=f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.commit();
    require(saved,path+" · "+f.errorString());
}
inline QJsonObject json(QString file){
    auto doc=QJsonDocument::fromJson(load(file));require(doc.isObject(),file);return doc.object();
}
inline QString num(double v,int digits=8){return std::isfinite(v)?QString::number(v,'g',digits):QStringLiteral("—");}
inline QString stamp(){return QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+"-"+QUuid::createUuid().toString().mid(1,5);}
inline QString home(){
    return qEnvironmentVariable("NMSDK_LAB_HOME",QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/NeuroModeler/NeuronLab");
}
inline QString assets(){
    auto path=QCoreApplication::applicationDirPath();
    for(auto root:{qEnvironmentVariable("NMSDK_LAB_ASSETS"),path+"/../../Configs/NeuronLab",path+"/../../../Bin/Configs/NeuronLab",QDir::currentPath()+"/Bin/Configs/NeuronLab"})
        if(!root.isEmpty()&&QFile::exists(root+"/catalog.json"))return QDir(root).absolutePath();
    return {};
}
inline QString console(){
    auto name=QString("NeuroModelerConsole");
#ifdef Q_OS_WIN
    name+=".exe";
#endif
    for(auto path:{QCoreApplication::applicationDirPath(),assets()+"/../../Platform/Win",assets()+"/../../Platform/Linux"})
        if(QFile::exists(path+"/"+name))return QDir(path).absoluteFilePath(name);
    return name;
}
inline QString childFile(QString dir,QString name){
    require(!name.isEmpty() && QFileInfo(name).fileName()==name && name!=".." && name!=".",name);
    for(auto f:QDir(dir).entryList(QDir::Files|QDir::NoSymLinks))
        if(f.compare(name,Qt::CaseInsensitive)==0)return dir+"/"+f;
    return dir+"/"+name;
}
inline QString textOf(QByteArray data){
    auto s=QString::fromUtf8(data);
    return s.contains(QChar::ReplacementCharacter)?QTextCodec::codecForName("Windows-1251")->toUnicode(data):s;
}
inline QString labMarkdown(const QString& path){
    auto md=textOf(load(path));
    md.remove(QRegularExpression("<!--.*?-->",QRegularExpression::DotMatchesEverythingOption));
    return md;
}

inline QString value(QString ini,QString name,QString fallback={}){
    auto m=QRegularExpression("<"+name+">([^<]+)</"+name+">").match(ini);
    return m.hasMatch()?m.captured(1):fallback;
}
inline QDomElement root(const QDomDocument& doc){return doc.documentElement().firstChildElement("Model");}
inline QDomElement node(const QDomDocument& doc,QString path){
    auto e=root(doc);
    if(!path.isEmpty())for(auto part:path.split('.'))e=e.firstChildElement("Components").firstChildElement(part);
    return e;
}
inline QString prop(QDomElement e,QString key,QString fallback={}){
    auto p=e.firstChildElement("Parameters").firstChildElement(key);
    return p.isNull()?fallback:p.text();
}
inline void replaceText(QDomElement p,QString v){
    while(!p.firstChild().isNull())p.removeChild(p.firstChild());
    p.appendChild(p.ownerDocument().createTextNode(v));
}
inline void put(QDomElement e,QString key,QString v,QString type="d"){
    auto params=e.firstChildElement("Parameters");
    require(!params.isNull(),"No parameters · "+key);
    auto p=params.firstChildElement(key);
    if(p.isNull()){
        p=e.ownerDocument().createElement(key);p.setAttribute("Type",type);
        p.setAttribute("PType","257");p.setAttribute("IoType","17");params.appendChild(p);
    }
    if(p.hasAttribute("Size")||type=="simplevector"){
        p.setAttribute("Size",v.simplified().split(' ',Qt::SkipEmptyParts).size());
        if(type=="simplevector")p.setAttribute("elemType","double");
    }
    replaceText(p,v);
}
inline QStringList paths(const QDomDocument& doc,QString prefix={}){
    QStringList out;
    auto list=node(doc,prefix).firstChildElement("Components");
    for(auto e=list.firstChildElement();!e.isNull();e=e.nextSiblingElement()){
        auto key=prefix.isEmpty()?e.tagName():prefix+"."+e.tagName();
        out<<key;out+=paths(doc,key);
    }
    return out;
}
inline bool under(QString key,QString path){return key==path||key.startsWith(path+".");}
struct Link {QString a,port,b,input;};
inline QVector<Link> links(const QDomDocument& doc){
    QVector<Link> out;
    for(auto l=root(doc).firstChildElement("Links").firstChildElement("elem");!l.isNull();l=l.nextSiblingElement("elem")){
        auto a=l.firstChildElement("Item");
        for(auto b=l.firstChildElement("Connector");!b.isNull();b=b.nextSiblingElement("Connector"))
            out.push_back({a.text(),a.attribute("Name"),b.text(),b.attribute("Name")});
    }
    return out;
}
inline void wire(QDomDocument& doc,Link pair){
    auto list=root(doc).firstChildElement("Links");
    require(!list.isNull() && !node(doc,pair.a).isNull() && !node(doc,pair.b).isNull(),"Invalid link "+pair.a+" → "+pair.b);
    QDomElement row;
    for(auto l=list.firstChildElement();!l.isNull();l=l.nextSiblingElement()){
        auto a=l.firstChildElement("Item");
        if(a.text()==pair.a&&a.attribute("Name")==pair.port){row=l;break;}
    }
    auto side=[&](QString tag,QString path,QString port){
        auto x=doc.createElement(tag);x.setAttribute("Type","ULinkSide");x.setAttribute("Index","-1");
        x.setAttribute("Name",port);replaceText(x,path);row.appendChild(x);
    };
    if(row.isNull()){
        row=doc.createElement("elem");row.setAttribute("Type","ULink");list.appendChild(row);
        side("Item",pair.a,pair.port);list.setAttribute("Size",list.childNodes().count());
    }
    for(auto b=row.firstChildElement("Connector");!b.isNull();b=b.nextSiblingElement())
        if(b.text()==pair.b&&b.attribute("Name")==pair.input)return;
    side("Connector",pair.b,pair.input);
}
inline void disconnectIf(QDomDocument& doc,std::function<bool(Link)> match){
    auto list=root(doc).firstChildElement("Links");
    for(auto row=list.firstChildElement();!row.isNull();){
        auto next=row.nextSiblingElement(),a=row.firstChildElement("Item");
        for(auto b=row.firstChildElement("Connector");!b.isNull();){
            auto after=b.nextSiblingElement();
            if(match({a.text(),a.attribute("Name"),b.text(),b.attribute("Name")}))row.removeChild(b);
            b=after;
        }
        if(row.firstChildElement("Connector").isNull())list.removeChild(row);
        row=next;
    }
    list.setAttribute("Size",list.childNodes().count());
}
struct Project {
    QString file,ini,modelFile,paramFile;
    int hz=0;
    QDomDocument model,params;
    static QDomDocument parse(QByteArray data){
        QDomDocument doc;QString reason;int line=0;
        require(!data.toUpper().contains("<!DOCTYPE"),"DTD");
        bool ok=doc.setContent(textOf(data),false,&reason,&line);
        require(ok && !root(doc).isNull(),reason+" Model @"+QString::number(line));return doc;
    }
    void open(QString path,QByteArray* sourceDigest=nullptr){
        QByteArray hashes;
        auto input=[&](const QString& name){
            const auto bytes=load(name);
            if(sourceDigest)hashes+=QCryptographicHash::hash(
                QByteArray(bytes).replace("\r\n","\n"),QCryptographicHash::Sha256);
            return bytes;
        };
        file=QFileInfo(path).absoluteFilePath();
        auto dir=QFileInfo(file).absolutePath();
        ini=textOf(input(file));
        require(value(ini,"NumEngines","1")=="1",trLab("Поддерживается один канал","One channel required"));
        hz=value(ini,"GlobalTimeStep","2000").toInt();
        modelFile=value(ini,"ModelFileName","Model_00.xml");
        paramFile=value(ini,"ParametersFileName","Parameters_00.xml");
        model=parse(input(childFile(dir,modelFile)));
        params=parse(input(childFile(dir,paramFile)));
        if(sourceDigest)*sourceDigest=QCryptographicHash::hash(hashes,QCryptographicHash::Sha256).toHex();
    }
    Project clone() const {
        Project r=*this;r.model=model.cloneNode(true).toDocument();r.params=params.cloneNode(true).toDocument();return r;
    }
    QString get(QString key) const {
        auto path=key.section('.',0,-2),name=key.section('.',-1);
        return prop(node(params,path),name,prop(node(model,path),name));
    }
    void set(QString key,QString val,QString type="d"){
        auto path=key.section('.',0,-2),name=key.section('.',-1);
        for(auto* doc:{&model,&params})put(node(*doc,path),name,val,type);
    }
    QString publish(QString dir) const {
        require(QDir().mkpath(dir),dir);
        auto src=QFileInfo(file).absolutePath();
        auto text=ini;
        for(auto key:{"GlobalTimeStep","DefaultTimeStep","ProjectAutoSaveFlag","ProjectAutoSaveStateFlag","MinInterstepsInterval"}){
            auto tag=QString(key);
            text.replace(QRegularExpression("<"+tag+">[^<]*</"+tag+">"),"<"+tag+">"+QString::number(tag.endsWith("TimeStep")?hz:0)+"</"+tag+">");
        }
        for(auto key:{"InterfaceFileName","ProjectDescriptionFileName"}){
            auto name=value(ini,key);
            if(name.isEmpty())continue;
            auto p=childFile(src,name);
            if(QFile::exists(p))save(childFile(dir,name),load(p));
        }
        if(QFile::exists(src+"/README.md"))save(dir+"/README.md",load(src+"/README.md"));
        save(childFile(dir,modelFile),model.toByteArray(2));
        save(childFile(dir,paramFile),params.toByteArray(2));
        save(dir+"/project.ini",text.toUtf8());
        return dir+"/project.ini";
    }
};
}
