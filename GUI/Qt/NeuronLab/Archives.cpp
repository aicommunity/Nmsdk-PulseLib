#include "NeuronLabWorkspace.h"
#include "SeriesPoint.h"
#include <QSvgGenerator>
#include <QPdfWriter>
#include <QDesktopServices>
namespace NMSDK::lab {
namespace {
void writeTrace(QString path,const Trace& t){
    if(!t.count())return;
    auto header=t.meta;header["origin"]=t.origin;header["traceId"]=t.id;
    save(path+".json",QJsonDocument(header).toJson());
    save(path+".bin",QByteArray::fromRawData(reinterpret_cast<const char*>(t.data.constData()),int(t.data.size()*8)));
}
QString image(QWidget* widget){
    auto pix=widget->grab();QByteArray png;QBuffer buf(&png);buf.open(QIODevice::WriteOnly);pix.save(&buf,"PNG");
    return "<p><img width='650' src='data:image/png;base64,"+QString::fromLatin1(png.toBase64())+"'></p>";
}
QString htmlTable(QTableWidget* grid){
    QString out="<table><tr>";
    for(int i=0;i<grid->columnCount();++i)out+="<th>"+grid->horizontalHeaderItem(i)->text().toHtmlEscaped()+"</th>";
    out+="</tr>";
    for(int r=0;r<grid->rowCount();++r){
        out+="<tr>";for(int c=0;c<grid->columnCount();++c)if(auto v=grid->item(r,c))out+="<td>"+v->text().toHtmlEscaped()+"</td>";
        out+="</tr>";
    }
    return out+"</table>";
}
}
QJsonObject NeuronLabWorkspace::snapshot()const{
    QJsonObject data{{"format","NeuronLab/1"},{"name",card["name"]},{"card",card},{"version",QCoreApplication::applicationVersion()},
        {"duration",duration->value()},{"hz",model.hz},{"start",left()},{"end",right()},{"notes",notes->toPlainText()},
        {"keys",editor.watch->text()},{"column",cmp.signal->currentText()},{"reference",cmp.other->currentText()},
        {"stimulus",cmp.input->currentText()},{"node",selection},{"cursor",cursor->value()},{"zoom",cmp.zoom->isChecked()},
        {"view",view->currentIndex()},{"overlay",cmp.overlay->isChecked()},{"cpuNs",double(cpu)}};
    data["coverage"]=cmp.coverage->text();
    data["channelSettings"]=channelSettings;
    data["seriesPreset"]=series.preset->currentIndex();
    data["seriesNeedsY"]=series.needsY;
    data["group"]=cmp.group->currentIndex();
    data["pinned"]=QJsonArray::fromStringList(plot->pinnedLanes);
    data["stableY"]=plot->stableY;
    data["difference"]=cmp.difference->isChecked();
    data["runId"]=current().id;data["referenceId"]=reference.id;
    data["columnIndex"]=channel();data["referenceIndex"]=referenceChannel(channel());
    QJsonObject pairs;
    for(auto it=cmp.references.cbegin();it!=cmp.references.cend();++it)pairs[it.key()]=it.value();
    data["pairs"]=pairs;
    QJsonObject metrics,changes;
    for(int i=0;i<cmp.results->rowCount();++i)metrics[cmp.results->item(i,0)->text()]=cmp.results->item(i,1)->text();
    for(auto path:paths(model.model)){
        auto props=node(model.model,path).firstChildElement("Parameters");
        for(auto x=props.firstChildElement();!x.isNull();x=x.nextSiblingElement()){
            auto id=path+"."+x.tagName();
            if(original.get(id)!=model.get(id))changes[id]=model.get(id);
        }
    }
    data["diagram"]=diagram->state();
    data["metrics"]=metrics;data["changes"]=changes;return data;
}
void NeuronLabWorkspace::RunArchive::publish(bool retry) const{
    require(QDir().mkpath(dir),dir);
    // Keep a clean console recording intact. A forced stop uses a separate
    // directory so the worker's unacknowledged tail is never published.
    const QFileInfo raw(dir+"/trace.bin");
    if(!raw.exists())writeTrace(dir+"/trace",samples);
    else{
        const auto error=trLab("Запись эксперимента неполна или изменилась. ","Recording incomplete or changed. ")+dir;
        require(raw.isFile()&&raw.size()==8LL*samples.data.size()&&QFileInfo(dir+"/trace.json").isFile(),error);
        if(retry){
            // A user may have recovered files manually. Never certify a different
            // trace just because its file is the same size as the original.
            Trace header;header.init(json(dir+"/trace.json"));
            QFile input(raw.filePath());
            require(header.hz==samples.hz&&header.names==samples.names&&input.open(QIODevice::ReadOnly),error);
            const auto* expected=reinterpret_cast<const char*>(samples.data.constData());
            while(input.pos()<raw.size()){
                const auto offset=input.pos();
                const auto chunk=input.read(65536);
                require(!chunk.isEmpty()&&offset+chunk.size()<=raw.size()&&
                        chunk==QByteArray::fromRawData(expected+offset,int(chunk.size())),error);
            }
        }
    }
    active.publish(dir+"/model");
    if(!base.file.isEmpty())base.publish(dir+"/base");
    writeTrace(dir+"/reference",comparison);
    save(dir+"/experiment.json",QJsonDocument(meta).toJson());
}
void NeuronLabWorkspace::archiveRun(){
    auto meta=snapshot();
    meta["state"]=requestedStop?trLab("Прервано","Stopped"):trLab("Готово","Complete");
    RunArchive item{portalRun.id,requestedStop?"cancelled":"completed",directory,meta,model,original,record,reference};
    try{
        item.publish();
    }catch(...){
        // QDomDocument shares edits. Trace buffers and metadata detach on write.
        item.active=model.clone();
        item.base=original.clone();
        unpublished.append(item);
        throw;
    }
    changed=false;setStatus(directory);
}
void NeuronLabWorkspace::retryArchives(){
    while(!unpublished.isEmpty()){
        const auto& item=unpublished.first();
        item.publish(true);
        if(!process&&portalRun.id==item.id)portalRun.transition(item.phase);
        unpublished.removeFirst();
    }
}
void NeuronLabWorkspace::archive(QString dir,QString state){
    bool copy=dir.isEmpty();
    if(copy)dir=home()+"/"+stamp();
    require(QDir().mkpath(dir),dir);auto meta=snapshot();
    const bool portableSeries=dir!=directory&&!series.plan.isEmpty()&&!series.folder.isEmpty()&&view->currentIndex()==3;
    if(portableSeries){
        Project base;base.open(series.folder+"/model/project.ini");base.publish(dir+"/model");meta["series"]=series.plan;
        meta["seriesConditions"]=series.conditions;
        // Continue needs the base project and its own trace at the root. Keep
        // the inspected point (including a repeat) together with its model.
        if(record.count()&&record.id!=series.originalRun.id){
            model.publish(dir+"/active/model");writeTrace(dir+"/active/trace",record);
            if(!directory.isEmpty()&&QFile::exists(directory+"/assembled.xml"))
                save(dir+"/active/assembled.xml",load(directory+"/assembled.xml"));
            meta["activeRecording"]=true;
        }
        // A portable copy preserves both the current comparison and the
        // reference that the series was started with, if they diverged.
        if(series.originalReference.id!=reference.id||series.originalReference.meta!=reference.meta||
                series.originalReference.data!=reference.data){
            writeTrace(dir+"/comparison",reference);
            meta["separateComparison"]=true;
        }
        for(auto row:series.plan["points"].toArray()){
            auto item=row.toObject();if(!item["done"].toBool())continue;
            auto leaf=item["folder"].toString(),source=childFile(series.folder,leaf),dest=childFile(dir,leaf);
            checkedPoint(source,item).publish(dest+"/model");
            for(QString file:{"trace.json","trace.bin","experiment.json","assembled.xml","reference.bin","reference.json"}){
                if(file=="trace.json"||file=="trace.bin"||QFile::exists(source+"/"+file))
                    require(QFile::copy(source+"/"+file,dest+"/"+file),source+"/"+file);
            }
        }
    }
    if(!portableSeries&&!model.file.isEmpty()&&(!QFile::exists(dir+"/model/project.ini")||dir==directory))model.publish(dir+"/model");
    // The projected channels may exist only in the working recording, never
    // in the reference borrowed from a different model.
    if(!QFile::exists(dir+"/trace.bin"))writeTrace(dir+"/trace",portableSeries?series.originalRun:record);
    if(!portableSeries&&!directory.isEmpty()&&dir!=directory&&QFile::exists(directory+"/assembled.xml"))save(dir+"/assembled.xml",load(directory+"/assembled.xml"));
    if(!original.file.isEmpty())original.publish(dir+"/base");
    // Continue always writes the series manifest against this original file.
    writeTrace(dir+"/reference",portableSeries?series.originalReference:reference);
    meta["state"]=state.isEmpty()?trLab("Сохранено","Saved"):state;
    save(dir+"/experiment.json",QJsonDocument(meta).toJson());changed=false;setStatus(dir);
}
void NeuronLabWorkspace::openFile(QString file,QString selected){
    require(!process,"Running");
    if(QFileInfo(file).isDir())file=QFile::exists(file+"/experiment.json")?file+"/experiment.json":childFile(file,"project.ini");
    auto dir=QFileInfo(file).absolutePath();auto suffix=QFileInfo(file).suffix().toLower();
    if(suffix=="json"){
        auto meta=json(file);
        auto kind=experiments::archiveKind(meta);
        require(kind!=experiments::ArchiveKind::Training,trLab("Этот архив открывается в сценарии структурного обучения.","Open this archive in Structural training."));
        if(kind!=experiments::ArchiveKind::Neuron){
            if(meta.contains("columns")){importData(file,false);return;}
            require(false,"Unknown archive");
        }
        // A missing child must not replace the user's current experiment.
        if(meta.contains("series")){
            const auto points=meta["series"].toObject()["points"].toArray();
            require(!points.isEmpty(),file);
            for(auto row:points){
                const auto point=row.toObject();
                if(point["done"].toBool())checkedPoint(childFile(dir,point["folder"].toString()),point);
            }
            require(QFileInfo(dir+"/model/project.ini").isFile(),dir+"/model/project.ini");
            for(const auto& key:{"/trace","/reference","/comparison"})
                if(QFile::exists(dir+key+".json"))require(QFileInfo(dir+key+".bin").isFile(),dir+key+".bin");
        }
        Project p,orig;Trace refTrace,recTrace,seriesRef,baseTrace;QDomDocument assembledDoc;
        const bool active=meta.contains("series")&&meta.value("activeRecording").toBool();
        QString recordingDir=active?dir+"/active":dir;
        const bool separate=meta.contains("series")&&meta.value("separateComparison").toBool();
        const auto activeRef=dir+(separate?"/comparison":"/reference");
        if(separate&&QFile::exists(dir+"/reference.bin"))seriesRef.open(dir+"/reference");
        if(active){
            Project base;base.open(dir+"/model/project.ini");
            if(QFile::exists(dir+"/trace.bin"))baseTrace.open(dir+"/trace");
        }
        if(QFile::exists(dir+"/base/project.ini"))orig.open(dir+"/base/project.ini");
        if(QFile::exists(activeRef+".bin"))refTrace.open(activeRef);
        if(active||QFile::exists(dir+"/trace.bin")){recTrace.open(recordingDir+"/trace");recTrace.origin=recTrace.meta["origin"].toString(trLab("Запись пользователя","User recording"));}
        // Older portable copies stored the selected trace at the root. Only
        // recover a point when its saved identity matches this recording.
        if(!active&&meta.contains("series")&&recTrace.count()&&recTrace.meta.contains("traceId")){
            for(auto row:meta["series"].toObject()["points"].toArray()){
                const auto point=row.toObject();
                if(point["done"].toBool()&&point["runId"].toString()==recTrace.id){
                    recordingDir=childFile(dir,point["folder"].toString());break;
                }
            }
        }
        if(recordingDir!=dir||QFile::exists(dir+"/model/project.ini"))p.open(recordingDir+"/model/project.ini");
        if(recTrace.count()&&QFile::exists(recordingDir+"/assembled.xml"))assembledDoc=Project::parse(load(recordingDir+"/assembled.xml"));
        replay.stop();
        attach(p,meta["card"].toObject(),meta["node"].toString());
        if(!orig.file.isEmpty())original=std::move(orig);
        if(meta.contains("series")&&!refTrace.count()){reference={};refPath.clear();}
        if(refTrace.count()){
            reference=std::move(refTrace);refPath=activeRef;
            if(!reference.meta.contains("traceId"))reference.id=meta["referenceId"].toString(reference.id);
        }
        if(recTrace.count()){
            record=std::move(recTrace);
            // The console writes trace.json before the GUI allocates the run ID.
            if(!record.meta.contains("traceId"))record.id=meta["runId"].toString(record.id);
        }
        duration->setValue(meta["duration"].toDouble());cmp.left->setValue(meta["start"].toDouble()*1000);cmp.right->setValue(meta["end"].toDouble()*1000);
        editor.watch->setText(meta["keys"].toString());notes->setPlainText(meta["notes"].toString());
        channelSettings=meta.value("channelSettings").toObject();
        if(record.count()&&meta.contains("channelSettings"))record.configure(channelSettings);
        plot->stableY=meta.value("stableY").toBool();
        for(const auto& item:meta.value("pinned").toArray()){
            const auto key=item.toString();
            const bool available=current().col(key)>=2||(meta.contains("series")&&!key.isEmpty());
            if(available&&plot->pinnedLanes.size()<6&&!plot->pinnedLanes.contains(key))
                plot->pinnedLanes.append(key);
        }
        const int group=meta.value("group").toInt();
        cmp.group->setCurrentIndex(group>=0&&group<cmp.group->count()?group:0);
        bindTrace();
        const auto pairs=meta["pairs"].toObject();
        for(auto it=pairs.begin();it!=pairs.end();++it)
            if(current().col(it.key())>=2&&reference.col(it.value().toString())>=2)
                cmp.references[it.key()]=it.value().toString();
        auto restore=[&](QComboBox* box,QString key,const Trace& trace,QString id){
            int index=meta[key+"Index"].toInt(-1);
            const auto label=meta[key].toString();
            if(trace.id!=meta[id].toString()||index<2||trace.names.value(index)!=label)
                index=trace.col(label);
            box->setCurrentIndex(index>=2?box->findData(index):-1);
        };
        if(meta.contains("column"))restore(cmp.signal,"column",current(),"runId");
        selectReference();
        if(meta.contains("reference"))restore(cmp.other,"reference",reference,"referenceId");
        if(meta.contains("stimulus"))cmp.input->setCurrentIndex(cmp.input->findText(meta["stimulus"].toString()));
        cursor->setValue(meta["cursor"].toInt());cmp.zoom->setChecked(meta["zoom"].toBool());
        if(!assembledDoc.isNull())diagram->setAssembled(assembledDoc);
        diagram->restore(meta["diagram"].toObject());
        view->setCurrentIndex(meta["view"].toInt());layoutView();cmp.overlay->setChecked(meta["overlay"].toBool());directory=recordingDir;
        if(meta.contains("series")){
            auto& s=series;s.folder=dir;s.plan=meta["series"].toObject();
            const auto preset=meta.value("seriesPreset").toInt();
            s.preset->setCurrentIndex(preset>=0&&preset<s.preset->count()?preset:0);
            s.needsY=meta.value("seriesNeedsY").toBool();
            s.originalRun=recordingDir==dir?record:baseTrace;
            s.conditions=meta.contains("seriesConditions")?meta.value("seriesConditions").toObject():seriesConditions();
            if(!meta.contains("seriesConditions")&&meta.contains("referenceId"))
                s.conditions["referenceId"]=meta.value("referenceId");
            if(separate)s.originalReference=std::move(seriesRef);
            else if(!s.conditions.value("referenceId").toString().isEmpty())s.originalReference=reference;
            s.x->setCurrentText(s.plan["x"].toString());s.y->setCurrentText(s.plan["y"].toString());s.metric->setCurrentIndex(s.plan["metric"].toInt());
            s.response->setCurrentText(s.plan["channel"].toString());s.kind->setCurrentIndex(s.plan["kind"].toInt());s.repeats->setValue(s.plan["repeats"].toInt(1));
            s.xs->setText(s.plan["xs"].toString());s.ys->setText(s.plan["ys"].toString());
            view->setCurrentIndex(3);seriesRows();
        }
        metrics();
        cmp.difference->setChecked(cmp.difference->isEnabled()&&meta.value("difference").toBool());
        changed=false;buttons();setStatus(file);return;
    }
    if(suffix!="ini"&&suffix!="xml"){importData(file,false);return;}
    if(QFile::exists(dir+"/selection.txt"))selected=QString::fromUtf8(load(dir+"/selection.txt"));
    auto key=QFileInfo(dir).fileName();
    auto entry=findCard(key);
    const bool catalogueFile=!entry.isEmpty()&&suffix=="ini"&&
        QFileInfo(file)==QFileInfo(assets()+"/../SpikeSamples/NM-Neurons/"+entry["path"].toString());
    if(!catalogueFile)entry={{"name",key},{"seconds",.2},{"kind","user"}};
    else if(selected.isEmpty()){
        openCatalogExperiment(entry);
        return;
    }
    Project p;
    if(suffix=="xml"&&!QFile::exists(childFile(dir,"project.ini"))){
        p.open(assets()+"/../SpikeSamples/NM-Neurons/"+findCard("Fig5")["path"].toString());
        p.model=Project::parse(load(file));p.params=p.model.cloneNode(true).toDocument();p.params.documentElement().setTagName("SaveProperties");
        auto e=root(p.params);e.removeChild(e.firstChildElement("Links"));p.file=file;
        auto params=childFile(dir,"parameters.xml");if(QFile::exists(params))p.params=Project::parse(load(params));
    }else p.open(suffix=="ini"?file:childFile(dir,"project.ini"));
    attach(p,entry,selected);
}
void NeuronLabWorkspace::setReference(QString file){
    require(!process||series.index<0,trLab("Дождитесь окончания серии.","Wait until the series finishes."));
    replay.stop();
    if(file.endsWith(".json",Qt::CaseInsensitive)){
        auto obj=json(file);
        auto path=QFileInfo(file).absolutePath();
        auto prefix=obj.contains("columns")?file.left(file.size()-5):path+"/trace";
        Trace t;t.open(prefix,QFile::exists(prefix+".dat"));reference=t;refPath=prefix;
    }else importData(file,true);
    bindTrace();cmp.overlay->setChecked(true);changed=true;
}
void NeuronLabWorkspace::importData(QString file,bool ref){
    Trace out;
    if(file.endsWith(".json",Qt::CaseInsensitive)){
        auto prefix=file.left(file.size()-5);out.open(prefix,QFile::exists(prefix+".dat"));
    }else{
        auto bytes=load(file);
        auto lines=textOf(bytes).split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts);
        require(lines.size()>1,"No data");
        QRegularExpression sep(lines.first().contains(';')?";":lines.first().contains('\t')?"\\t":lines.first().contains(',')?",":"\\s+");
        auto header=lines.first().trimmed().split(sep);for(auto& part:header)part.remove(QChar(34));bool numeric=false;header.first().toDouble(&numeric);
        if(numeric){for(int k=0;k<header.size();++k)header[k]="c"+QString::number(k+1);}else lines.takeFirst();
        int tcol=0;double scale=1;
        QVector<int> columns;QStringList labels,unitNames;QJsonObject units;
        const bool native=!numeric&&header.size()>2&&header[0]=="t0"&&header[1]=="t1";
        if(native){
            tcol=1;
            for(int i=2;i<header.size();++i){columns<<i;labels<<header[i];}
        }else{
            QDialog map(this);map.setWindowTitle("CSV / StatisticLog");map.resize(510,410);
            auto form=new QVBoxLayout(&map);
            form->addWidget(wrap(trLab("Выберите время, единицы и нужные ряды. Для разрядов укажите pulse.","Select time, units and signals. Use pulse for spikes.")));
            auto timeRow=line(form);auto when=combo(header);auto factor=combo({"s","ms","µs"});
            timeRow->addWidget(when);timeRow->addWidget(factor);
            auto table=grid({trLab("Взять","Use"),trLab("Название","Name"),trLab("Единица","Unit")});
            table->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed);
            for(int i=0;i<header.size();++i){
                row(table,{QString::number(i+1),header[i],"a.u."});table->item(i,0)->setCheckState(i?Qt::Checked:Qt::Unchecked);
            }
            table->setColumnWidth(0,86);table->setColumnWidth(1,234);form->addWidget(table);
            auto accept=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
            connect(accept,&QDialogButtonBox::accepted,&map,&QDialog::accept);connect(accept,&QDialogButtonBox::rejected,&map,&QDialog::reject);form->addWidget(accept);
            if(!map.exec())return;
            tcol=when->currentIndex();scale=std::pow(1.e-3,factor->currentIndex());
            for(int i=0;i<header.size();++i)if(i!=tcol&&table->item(i,0)->checkState()==Qt::Checked){
                auto key=table->item(i,1)->text().trimmed();
                require(!key.isEmpty(),trLab("Укажите название столбца.","Enter a column name."));
                columns<<i;labels<<key;unitNames<<table->item(i,2)->text().trimmed();
            }
            labels=Trace::uniqueLabels(labels);
            for(int i=0;i<labels.size();++i)units[labels[i]]=unitNames[i];
        }
        require(!columns.isEmpty()&&lines.size()>=2,"Need time and values");
        auto fields=[&](QString text){
            auto parts=text.trimmed().split(sep);
            for(auto& part:parts)part=part.trimmed().remove('"').replace(',','.');
            return parts;
        };
        auto sample=[&](QStringList parts,int c){bool ok=false;double v=parts.value(c).toDouble(&ok);require(ok&&std::isfinite(v),"Invalid numeric field "+QString::number(c+1));return v;};
        auto first=sample(fields(lines[0]),tcol)*scale,delta=sample(fields(lines[1]),tcol)*scale-first;
        require(delta>0,"Time must increase");
        auto names=QStringList{"t0","t1"}+labels;
        out.init({{"columns",QJsonArray::fromStringList(names)},{"hz",1./delta},{"units",units},{"irregular",true},{"file",QFileInfo(file).fileName()}});
        // A modified CSV must never silently inherit stale thresholds or units.
        const auto sidecar=file+".metadata.json";
        if(native&&QFile::exists(sidecar)){
            const auto desc=QJsonDocument::fromJson(load(sidecar)).object();
            if(desc.value("format")=="NeuronLabCSV/1"&&desc.value("columns")==out.meta.value("columns")&&
               desc.value("sha256").toString()==QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())){
                out.meta["units"]=desc.value("units").toObject();
                out.meta["components"]=desc.value("components").toObject();
                out.configure(desc.value("channelSettings").toObject());
            }
        }
        double last=first-delta;
        for(auto raw:lines){
            auto parts=fields(raw);
            double instant=sample(parts,tcol)*scale;
            require(instant>last,"Time must increase");
            out.data<<(header.value(0)=="t0"&&tcol==1?sample(parts,0):last)<<instant;
            for(auto c:columns)out.data<<sample(parts,c);
            last=instant;
        }
        out.origin="CSV · "+QFileInfo(file).fileName();
    }
    if(ref){reference=out;refPath=file;}else{
        attach(Project{},{{"name",QFileInfo(file).fileName()},{"kind","user"}});
        channelSettings=out.meta.value("channelSettings").toObject();
        record=out;cmp.right->setValue(1000*out.val(out.count()-1,1));changed=true;
    }
    bindTrace();buttons();
    if(!file.endsWith(".json",Qt::CaseInsensitive))
        setStatus(trLab("CSV · проверьте тип, единицу и порог в «Дорожки → Настроить канал».",
                        "CSV · check type, unit and threshold in Lanes → Configure channel."));
}
void NeuronLabWorkspace::designer(){
    require(!model.file.isEmpty(),"No project");auto path=model.publish(home()+"/Designer-"+stamp());
    require(QProcess::startDetached(QCoreApplication::applicationFilePath(),{"--scenario","designer","--config",path}),path);
}
void NeuronLabWorkspace::exportData(QString type){
    require(!process,"Running");auto& t=current();
    auto base=home()+"/Report-"+stamp();auto target=base+"."+(type=="Excel XML"?QString("xml"):type.toLower());
    if(type=="project.ini"){
        require(!model.file.isEmpty(),"No project");target=model.publish(base);
    }else if(type=="PNG")require(plot->grab().save(target),target);
    else if(type=="SVG"){
        QSvgGenerator gen;gen.setFileName(target);gen.setSize(plot->size());gen.setViewBox(plot->rect());QPainter p(&gen);
        require(p.isActive(),target);plot->render(&p);
    }else if(type=="CSV"||type=="Excel XML"){
        bool excel=type!="CSV";QSaveFile file(target);require(file.open(QIODevice::WriteOnly),target);QTextStream stream(&file);
#if QT_VERSION < QT_VERSION_CHECK(6,0,0)
        stream.setCodec("UTF-8");
#endif
        if(excel)stream<<"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Workbook xmlns=\"urn:schemas-microsoft-com:office:spreadsheet\" xmlns:ss=\"urn:schemas-microsoft-com:office:spreadsheet\">";
        auto list=series.plan.value("points").toArray();bool seriesMode=!list.isEmpty()&&view->currentIndex()==3;
        int n=seriesMode?list.size():t.count();auto headers=seriesMode?QStringList{series.plan["x"].toString(),series.plan["y"].toString(),"repeat",series.plan["label"].toString(),"folder"}:t.names;
        require(!excel||headers.size()<=256,trLab("Более 256 столбцов. Выберите CSV.","Over 256 columns. Use CSV."));
        for(int i=0;i<qMax(n,1);++i){
            auto cell=[&](QString text,int j,bool number){
                if(excel){
                    if(!j)stream<<"<Row>";
                    stream<<"<Cell><Data ss:Type=\""<<(number?"Number":"String")<<"\">"<<text.toHtmlEscaped()<<"</Data></Cell>";
                    if(j==headers.size()-1)stream<<"</Row>\n";
                }else{if(j)stream<<",";stream<<"\""<<text.replace("\"","\"\"")<<"\"";if(j==headers.size()-1)stream<<"\n";}
            };
            if(!i||(excel&&i%65000==0)){
                if(excel){if(i)stream<<"</Table></Worksheet>";stream<<"<Worksheet ss:Name=\"Data"<<(i/65000+1)<<"\"><Table>";}
                for(int j=0;j<headers.size();++j)cell(headers[j],j,false);
            }
            if(!n)break;
            if(seriesMode){
                auto obj=list[i].toObject();QStringList keys={"x","y","repeat","value","folder"};
                for(int j=0;j<keys.size();++j){auto value=obj[keys[j]];cell(value.isDouble()?num(value.toDouble(),17):value.toString(),j,value.isDouble());}
            }else for(int j=0;j<t.names.size();++j)cell(num(t.val(i,j),17),j,std::isfinite(t.val(i,j)));
        }
        if(excel)stream<<"</Table></Worksheet></Workbook>";
        stream.flush();require(file.commit(),target);
        if(!excel&&!seriesMode){
            QFile csv(target);require(csv.open(QIODevice::ReadOnly),target);
            QCryptographicHash hash(QCryptographicHash::Sha256);require(hash.addData(&csv),target);
            const QJsonObject description{{"format","NeuronLabCSV/1"},{"columns",t.meta.value("columns")},
                {"components",t.meta.value("components")},{"units",t.meta.value("units")},
                {"channelSettings",t.meta.value("channelSettings")},{"sha256",QString::fromLatin1(hash.result().toHex())}};
            save(target+".metadata.json",QJsonDocument(description).toJson());
            if(isVisible())observe([&]{practice.exported(t,description);});
        }
    }else{
        auto report=QString("<!doctype html><meta charset='utf-8'><style>body{font:15px sans-serif;max-width:970px;margin:auto;color:#183748}img{max-width:100%}td,th{padding:4px 10px;border-bottom:1px solid #cdd}pre{white-space:pre-wrap}</style><h1>")+name->text().toHtmlEscaped()+"</h1>";
        report+="<p>NeuroModeler "+QCoreApplication::applicationVersion()+" · "+num(t.hz)+" Hz · "+num(t.count())+" · "+num(left())+" … "+num(right())+" s</p>";
        const int c=channel(),r=referenceChannel(c);
        report+="<p>"+notes->toPlainText().toHtmlEscaped()+"</p><p>"+t.names.value(c).toHtmlEscaped();
        if(r>=2)report+=" / "+reference.names.value(r).toHtmlEscaped();
        report+="</p>";
        report+="<p>"+cmp.coverage->text().toHtmlEscaped().replace("\n","<br>")+"</p>";
        report+=diagram->report()+image(plot)+htmlTable(cmp.results);
        report+="<p>t0 → t1 · RMSE · Δt ±0.25 ms · ISI ≤ 20 ms</p>";
        report+="<pre>"+article.text->toPlainText().toHtmlEscaped()+"</pre>";
        if(!series.plan.isEmpty()){
            report+="<h2>"+series.plan["label"].toString().toHtmlEscaped()+"</h2>"+image(series.chart)
                +"<p>"+series.resultSummary->toPlainText().toHtmlEscaped()+"</p>"+htmlTable(series.rows);
            for(auto point:series.plan["points"].toArray()){
                auto entry=point.toObject();if(!entry["done"].toBool())continue;
                auto url=QUrl::fromLocalFile(childFile(series.folder,entry["folder"].toString())+"/experiment.json");
                report+="<a href='"+url.toString(QUrl::FullyEncoded)+"'>"+entry["folder"].toString()+"</a> ";
            }
        }
        report+="<h2>"+trLab("Методика и условия","Method and conditions")+"</h2><p>"+
            trLab("Вход регистрируется на левой границе такта. Потенциал относится к правой границе. Разряды сопоставлены по времени с допуском 0,25 мс. Линейная интерполяция применяется только к непрерывной опоре. Прохождение проверки сохранённой конфигурации не устанавливает совпадение с экспериментом статьи.",
                  "Inputs use the left tick edge and potentials the right edge. Spike matching tolerance is 0.25 ms. Only continuous reference signals are linearly interpolated. A configuration replay does not establish agreement with a publication.")+"</p>";
        auto changes=snapshot()["changes"].toObject();
        report+="<p>"+t.origin.toHtmlEscaped()+" · "+reference.origin.toHtmlEscaped()+" · "+t.meta.value("build").toString().toHtmlEscaped()+"</p>";
        report+="<table><tr><th>"+trLab("Элемент","Component")+"</th><th>"+trLab("Условия и параметры","Conditions and parameters")+"</th></tr>";
        for(auto path:paths(model.model)){
            auto elem=node(model.model,path);
            auto settings=elem.firstChildElement("Parameters");
            QStringList present;
            for(auto x=settings.firstChildElement();!x.isNull();x=x.nextSiblingElement()){
                auto key=x.tagName();auto id=path+"."+key;
                if(key=="Coord"||key.contains("Debug")||key.contains("CalculationDuration")||key=="MemoryMonitor"||x.firstChildElement().isElement())continue;
                auto val=model.get(id);
                if(val.size()>240)val=val.left(240)+"…";
                auto label=key.toHtmlEscaped()+" = "+val.toHtmlEscaped();
                if(changes.contains(id))label="<b>"+label+" ("+original.get(id).left(80).toHtmlEscaped()+" → "+val.toHtmlEscaped()+")</b>";
                present<<label;
            }
            report+="<tr><td>"+path.toHtmlEscaped()+"<br>"+elem.attribute("Class").toHtmlEscaped()+"</td><td>"+present.join(" · ")+"</td></tr>";
        }
        report+="</table>";
        if(type=="PDF"){
            QPdfWriter pdf(target);pdf.setResolution(96);QTextDocument doc;doc.setHtml(report);doc.print(&pdf);
        }else save(target,report.toUtf8());
    }
    require(QFileInfo(target).size()>0,target);setStatus(target);
    if(!qEnvironmentVariableIsSet("NMSDK_LAB_TEST"))QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(target).absolutePath()));
}
}
