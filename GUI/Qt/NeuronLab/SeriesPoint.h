#pragma once
#include "LabTrace.h"

namespace NMSDK::lab {
// Read the header and check row boundaries without loading every trace in
// a potentially large series. Older manifests have no exact sample count.
inline void checkRecording(const QString& path,int samples=-1){
    Trace header;header.init(json(path+".json"));
    QFile f(path+".bin");
    require(f.open(QIODevice::ReadOnly),f.fileName());
    const qint64 bytes=f.size(),row=8LL*header.names.size();
    require(bytes>0&&bytes<1536LL*1024*1024&&bytes%row==0&&
            (samples<0||bytes/row==samples),f.fileName());
}
inline Project checkedPoint(const QString& dir,const QJsonObject& point,QJsonObject* metadata=nullptr){
    Project model;model.open(dir+"/model/project.ini");
    if(point.contains("samples"))require(point.value("samples").toInt()>0,dir+"/trace.bin");
    checkRecording(dir+"/trace",point.value("samples").toInt(-1));
    if(QFile::exists(dir+"/reference.bin")||QFile::exists(dir+"/reference.json"))
        checkRecording(dir+"/reference");
    const auto manifest=dir+"/experiment.json";
    const bool counted=point.contains("samples");
    if(counted||QFile::exists(manifest)){
        const auto info=json(manifest);
        const auto id=point.value("runId").toString();
        // Early series may have neither identifier. New points must match
        // their own manifest even when a different point has the same size.
        if(counted||(!id.isEmpty()&&info.contains("runId")))
            require(!id.isEmpty()&&info.value("runId").toString()==id,manifest);
        if(metadata)*metadata=info;
    }
    return model;
}
}
