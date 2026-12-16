#include "NeuronLabWorkspace.h"
#include <QSvgGenerator>
#include <QPdfWriter>
#include <QDesktopServices>
namespace NMSDK::lab {
namespace {
void writeTrace(QString path,const Trace& t){
    if(!t.count())return;
    auto header=t.meta;header["origin"]=t.origin;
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
    QJsonObject metrics,changes;
    for(int i=0;i<cmp.results->rowCount();++i)metrics[cmp.results->item(i,0)->text()]=cmp.results->item(i,1)->text();
    for(auto path:paths(model.model)){
        auto props=node(model.model,path).firstChildElement("Parameters");
        for(auto x=props.firstChildElement();!x.isNull();x=x.nextSiblingElement()){
            auto id=path+"."+x.tagName();
            if(original.get(id)!=model.get(id))changes[id]=model.get(id);
        }
    }
    data["metrics"]=metrics;data["changes"]=changes;return data;
}
void NeuronLabWorkspace::archive(QString dir,QString state){
    bool copy=dir.isEmpty();
    if(copy)dir=home()+"/"+stamp();
    require(QDir().mkpath(dir),dir);auto meta=snapshot();
    if(copy&&!model.file.isEmpty())model.publish(dir+"/model");
    if(copy)writeTrace(dir+"/trace",record);
    if(!original.file.isEmpty())original.publish(dir+"/base");
    if(reference.count())writeTrace(dir+"/reference",reference);
    meta["state"]=state.isEmpty()?trLab("Сохранено","Saved"):state;
    save(dir+"/experiment.json",QJsonDocument(meta).toJson());changed=false;setStatus(dir);
}
void NeuronLabWorkspace::openFile(QString file,QString selected){
    require(!process,"Running");
    if(QFileInfo(file).isDir())file=QFile::exists(file+"/experiment.json")?file+"/experiment.json":childFile(file,"project.ini");
    auto dir=QFileInfo(file).absolutePath();auto suffix=QFileInfo(file).suffix().toLower();
    if(suffix=="json"){
        auto meta=json(file);
        if(meta["format"].toString()!="NeuronLab/1"){
            if(meta.contains("columns")){importData(file,false);return;}
            require(false,"Unknown archive");
        }
        Project p;if(QFile::exists(dir+"/model/project.ini"))p.open(dir+"/model/project.ini");
        attach(p,meta["card"].toObject(),meta["node"].toString());
        if(QFile::exists(dir+"/base/project.ini"))original.open(dir+"/base/project.ini");
        if(QFile::exists(dir+"/reference.bin"))reference.open(dir+"/reference");
        if(QFile::exists(dir+"/trace.bin")){record.open(dir+"/trace");record.origin=record.meta["origin"].toString(trLab("Запись пользователя","User recording"));}
        duration->setValue(meta["duration"].toDouble());cmp.left->setValue(meta["start"].toDouble()*1000);cmp.right->setValue(meta["end"].toDouble()*1000);
        editor.watch->setText(meta["keys"].toString());notes->setPlainText(meta["notes"].toString());
        bindTrace();cmp.signal->setCurrentText(meta["column"].toString());cmp.other->setCurrentText(meta["reference"].toString());
        cmp.input->setCurrentText(meta["stimulus"].toString());cursor->setValue(meta["cursor"].toInt());cmp.zoom->setChecked(meta["zoom"].toBool());
        view->setCurrentIndex(meta["view"].toInt());cmp.overlay->setChecked(meta["overlay"].toBool());directory=dir;
        if(meta.contains("series")){
            auto& s=series;s.folder=dir;s.plan=meta["series"].toObject();
            s.x->setCurrentText(s.plan["x"].toString());s.y->setCurrentText(s.plan["y"].toString());s.metric->setCurrentIndex(s.plan["metric"].toInt());
            view->setCurrentIndex(3);seriesRows();
        }
        changed=false;metrics();buttons();setStatus(file);return;
    }
    if(suffix!="ini"&&suffix!="xml"){importData(file,false);return;}
    Project p;
    if(suffix=="xml"&&!QFile::exists(childFile(dir,"project.ini"))){
        p.open(assets()+"/../SpikeSamples/NM-Neurons/"+findCard("Fig5")["path"].toString());
        p.model=Project::parse(load(file));p.params=p.model.cloneNode(true).toDocument();p.params.documentElement().setTagName("SaveProperties");
        auto e=root(p.params);e.removeChild(e.firstChildElement("Links"));p.file=file;
        auto params=childFile(dir,"parameters.xml");if(QFile::exists(params))p.params=Project::parse(load(params));
    }else p.open(suffix=="ini"?file:childFile(dir,"project.ini"));
    if(QFile::exists(dir+"/selection.txt"))selected=QString::fromUtf8(load(dir+"/selection.txt"));
    auto key=QFileInfo(dir).fileName();
    auto entry=findCard(key);
    if(entry.isEmpty())entry={{"name",key},{"seconds",.2},{"kind","user"}};
    attach(p,entry,selected);
}
void NeuronLabWorkspace::setReference(QString file){
    if(file.endsWith(".json",Qt::CaseInsensitive)){
        auto obj=json(file);
        auto path=QFileInfo(file).absolutePath();
        auto prefix=obj.contains("columns")?file.left(file.size()-5):path+"/trace";
        Trace t;t.open(prefix,QFile::exists(prefix+".dat"));reference=t;refPath=prefix;
    }else importData(file,true);
    bindTrace();cmp.overlay->setChecked(true);
}
void NeuronLabWorkspace::importData(QString file,bool ref){
    Trace out;
    if(file.endsWith(".json",Qt::CaseInsensitive)){
        auto prefix=file.left(file.size()-5);out.open(prefix,QFile::exists(prefix+".dat"));
    }else{
        auto lines=textOf(load(file)).split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts);
        require(lines.size()>1,"No data");
        QRegularExpression sep(lines.first().contains(';')?";":lines.first().contains('\t')?"\\t":lines.first().contains(',')?",":"\\s+");
        auto header=lines.first().trimmed().split(sep);bool numeric=false;header.first().toDouble(&numeric);
        if(numeric){for(int k=0;k<header.size();++k)header[k]="c"+QString::number(k+1);}else lines.takeFirst();
        bool ok=false;
        auto fields=QInputDialog::getText(this,"CSV / StatisticLog",trLab("Столбцы с 1. Время, множитель в секунды, сигнал, единица, имя","Columns from 1. Time, seconds multiplier, value, unit, name")+"\n"+header.join("   "),
            QLineEdit::Normal,QString("1 1 %1 a.u. %2").arg(header.size()).arg(header.last()),&ok);
        if(!ok)return;
        auto parts=fields.simplified().split(' ');int col=parts.value(0).toInt()-1,c=parts.value(2).toInt()-1;auto scale=parts.value(1).toDouble();
        require(col>=0&&c>=0&&scale>0&&parts.size()>=5,"Invalid mapping");
        auto key=parts.mid(4).join("_");
        QVector<double> time,values;
        for(auto line:lines){
            auto tokens=line.trimmed().split(sep);bool a,b;auto t=tokens.value(col).replace(',','.').toDouble(&a)*scale,v=tokens.value(c).replace(',','.').toDouble(&b);
            require(a&&b&&std::isfinite(t)&&std::isfinite(v)&&(time.isEmpty()||t>time.last()),"Invalid time series");time<<t;values<<v;
        }
        require(time.size()>=2,"Need ≥ 2 samples");
        out.init({{"columns",QJsonArray{"t0","t1",key}},{"hz",1./(time[1]-time[0])},{"units",QJsonObject{{key,parts[3]}}},{"file",QFileInfo(file).fileName()}});
        for(int i=0;i<time.size();++i)out.data<<(i?time[i-1]:time[0]-1./out.hz)<<time[i]<<values[i];
        out.origin="CSV · "+QFileInfo(file).fileName();
    }
    if(ref){reference=out;refPath=file;}else{
        attach(Project{},{{"name",QFileInfo(file).fileName()}});
        record=out;cmp.right->setValue(1000*out.val(out.count()-1,1));changed=true;
    }
    bindTrace();buttons();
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
        auto list=series.plan["points"].toArray();bool seriesMode=!list.isEmpty()&&view->currentIndex()==3;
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
    }else{
        auto report=QString("<!doctype html><meta charset='utf-8'><style>body{font:15px sans-serif;max-width:970px;margin:auto;color:#183748}img{max-width:100%}td,th{padding:4px 10px;border-bottom:1px solid #cdd}pre{white-space:pre-wrap}</style><h1>")+name->text().toHtmlEscaped()+"</h1>";
        report+="<p>NeuroModeler "+QCoreApplication::applicationVersion()+" · "+num(t.hz)+" Hz · "+num(t.count())+" · "+num(left())+" … "+num(right())+" s</p>";
        report+="<p>"+notes->toPlainText().toHtmlEscaped()+"</p><p>"+cmp.signal->currentText().toHtmlEscaped()+" / "+cmp.other->currentText().toHtmlEscaped()+"</p>";
        report+=image(scheme)+image(plot)+htmlTable(cmp.results);
        report+="<p>t0 → t1 · RMSE · Δt ±0.25 ms · ISI ≤ 20 ms</p>";
        report+="<pre>"+article.text->toPlainText().toHtmlEscaped()+"</pre>";
        if(!series.plan.isEmpty()){
            report+="<h2>"+series.plan["label"].toString()+"</h2>"+image(series.chart)+htmlTable(series.rows);
            for(auto point:series.plan["points"].toArray()){
                auto entry=point.toObject();if(!entry["done"].toBool())continue;
                auto url=QUrl::fromLocalFile(childFile(series.folder,entry["folder"].toString())+"/experiment.json");
                report+="<a href='"+url.toString(QUrl::FullyEncoded)+"'>"+entry["folder"].toString()+"</a> ";
            }
        }
        report+="<pre>"+QString::fromUtf8(QJsonDocument(snapshot()).toJson()).toHtmlEscaped()+"</pre>";
        report+="<pre>"+QString::fromUtf8(model.params.toByteArray()).toHtmlEscaped()+"</pre>";
        if(type=="PDF"){
            QPdfWriter pdf(target);pdf.setResolution(96);QTextDocument doc;doc.setHtml(report);doc.print(&pdf);
        }else save(target,report.toUtf8());
    }
    require(QFileInfo(target).size()>0,target);setStatus(target);
    if(!qEnvironmentVariableIsSet("NMSDK_LAB_TEST"))QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(target).absolutePath()));
}
}
