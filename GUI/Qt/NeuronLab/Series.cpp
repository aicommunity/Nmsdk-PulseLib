#include "NeuronLabWorkspace.h"
namespace NMSDK::lab {
namespace {
QVector<double> range(QString data,int kind){
    QVector<double> out;
    for(auto number:data.trimmed().split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts)){
        bool ok=false;double x=number.toDouble(&ok);require(ok&&std::isfinite(x),number);out.append(x);
    }
    require(!out.empty(),"Empty range");
    if(kind==1||kind==2){
        require(out.size()==3 && out[2]>=2 && out[2]<=10000 && std::floor(out[2])==out[2],trLab("Диапазон задаётся тремя числами. Начало, конец и число точек.","Enter start, end and number of points."));
        auto first=out[0],last=out[1];int n=int(out[2]);out.clear();
        require(kind==1||(first>0&&last>0),"Log range > 0");
        for(int i=0;i<n;++i){double a=double(i)/(n-1);out.append(kind==1?first+a*(last-first):first*std::pow(last/first,a));}
    }
    return out;
}
class SeriesChart final:public QWidget{
    NeuronLabWorkspace& w;
    QVector<QPointF> points;
public:
    explicit SeriesChart(NeuronLabWorkspace& host):w(host){setMinimumHeight(124);}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),palette().base());p.setRenderHint(QPainter::Antialiasing);
        points.clear();auto list=w.series.plan["points"].toArray();if(list.isEmpty())return;
        double low=INFINITY,high=-INFINITY;QVector<double> xs,ys;
        for(auto elem:list){
            auto obj=elem.toObject();double x=obj["x"].toDouble(),y=obj["y"].toDouble();
            if(!xs.contains(x))xs<<x;if(!ys.contains(y))ys<<y;
            if(obj["value"].isDouble()){auto v=obj["value"].toDouble();low=qMin(low,v);high=qMax(high,v);}
        }
        if(!std::isfinite(low))return;
        std::sort(xs.begin(),xs.end());std::sort(ys.begin(),ys.end());
        int dx=width()-64,dy=height()-41;
        p.setPen(palette().text().color());
        p.drawText(4,16,num(high,4));p.drawText(4,height()-23,num(low,4));
        p.drawText(45,height()-4,num(xs.first(),4));p.drawText(width()-56,height()-4,num(xs.last(),4));
        bool heat=ys.size()>1;
        p.setPen(QPen(QColor("#128985"),1.8));QPointF prev;
        for(auto elem:list){
            auto obj=elem.toObject();double x=obj["x"].toDouble(),y=obj["y"].toDouble(),v=obj["value"].toDouble();
            double norm=high>low?(v-low)/(high-low):.5;
            if(!obj["value"].isDouble()){points<<QPointF(-100,-100);continue;}
            if(heat){
                double a=double(dx)/xs.size(),b=double(dy)/ys.size();
                QRectF cell(48+a*xs.indexOf(x),12+b*(ys.size()-1-ys.indexOf(y)),a,b);
                p.fillRect(cell,QColor::fromHsvF(.55-.48*norm,.77,.85));points<<cell.center();
                if(a>48&&b>18){p.setPen(Qt::white);p.drawText(cell,Qt::AlignCenter,num(v,4));}
            }else{
                QPointF q(48+dx*(xs.last()>xs.first()?(x-xs.first())/(xs.last()-xs.first()):.5),12+(1-norm)*dy);
                if(!prev.isNull())p.drawLine(prev,q);p.setBrush(QColor("#128985"));p.drawEllipse(q,4,4);prev=q;points<<q;
            }
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(w.process||points.empty())return;
        int idx=-1;double best=1e9;
        for(int i=0;i<points.size();++i){auto d=QLineF(points[i],e->pos()).length();if(d<best&&points[i].x()>0){best=d;idx=i;}}
        if(idx>=0)w.guard([&]{w.openPoint(idx);});
    }
};
}
void NeuronLabWorkspace::setupSeries(){
    auto l=panel(tabs,trLab("Серия","Series"));auto& s=series;
    s.preset=combo({trLab("Свой план","Custom"),trLab("Задержка возбуждения","Latency"),trLab("Пространственная суммация","Spatial summation"),
        trLab("Временная суммация","Temporal summation"),trLab("Размер нейрона","Size"),trLab("Частотный ответ","Frequency response"),
        trLab("Торможение","Inhibition"),trLab("Пейсмекер","Pacemaker"),trLab("Кабель","Cable"),trLab("Сходимость","Convergence"),trLab("Связанные клетки","Coupled cells")});
    l->addWidget(s.preset);
    s.kind=combo({trLab("Списки X × Y","Lists X × Y"),trLab("Линейно · от до N","Linear · min max N"),trLab("Логарифм · от до N","Log · min max N"),trLab("Согласованные пары","Paired rows")});
    l->addWidget(s.kind);
    s.x=combo();s.y=combo();s.xs=new QLineEdit;s.ys=new QLineEdit;
    for(int i=0;i<2;++i){
        auto h=line(l);h->addWidget(new QLabel(i?"Y":"X"));h->addWidget(i?s.y:s.x,3);h->addWidget(i?s.ys:s.xs,2);
    }
    s.metric=combo({"max","min","t max, ms","N","Hz","ISI, ms","Latency, ms","RMSE","φ, °","ΔV / ΔV ref"});
    auto options=line(l);options->addWidget(s.metric);options->addWidget(new QLabel(trLab("Повторы","Repeats")));
    s.repeats=new QSpinBox;s.repeats->setRange(1,1000);options->addWidget(s.repeats);
    auto h=line(l);
    button(h,trLab("Начать","Start"),[this]{startSeries();},"startSeries");
    button(h,trLab("Продолжить","Continue"),[this]{runPoint();},"continueSeries");
    button(h,trLab("Повтор точки","Repeat point"),[this]{openPoint(series.rows->currentRow());launch();});
    s.rows=grid({"X","Y","№",trLab("Итог","Value")});s.rows->setMinimumHeight(110);s.rows->horizontalHeader()->setDefaultSectionSize(64);l->addWidget(s.rows,2);
    s.chart=new SeriesChart(*this);l->addWidget(s.chart,2);
    connect(s.rows,&QTableWidget::cellDoubleClicked,this,[this](int i,int){guard([&]{openPoint(i);});});
    connect(s.preset,qOverload<int>(&QComboBox::activated),this,[this]{guard([this]{seriesPreset();});});
}
void NeuronLabWorkspace::seriesPreset(){
    auto& s=series;
    struct Spec{QString x,xs,y,ys;int metric;};
    const QVector<Spec> specs={{},{".Nd","0 1 2 4","","",6},{".Nsyn","1 2 4","","",0},
        {".Frequency","5 10 20",".Capacity","1e-9 2e-9",0},{".Ns","1 2 4",".Nd","0 1 2",0},
        {".Frequency","2 5 10 20","","",4},{".InhSynapse1.Weight","0.1 0.5 1",".Delay","0.01 0.05",3},
        {".FeedbackCoefficient","1 1.5 2","","",4},{".ModelMaxLength","0.0002 0.0005 0.001",".dx","0.0001 0.00005",2},
        {"@hz","2000 4000 8000 16000","","",7},{".ExcSynapse1.Resistance","1e7 2e7 4e7","","",8}};
    if(!s.preset->currentIndex())return;
    auto spec=specs[s.preset->currentIndex()];s.kind->setCurrentIndex(0);
    for(auto box:{s.x,s.y}){
        auto suffix=box==s.x?spec.x:spec.y;int i=suffix.isEmpty()?0:box->findText(suffix,Qt::MatchEndsWith);
        box->setCurrentIndex(qMax(0,i));(box==s.x?s.xs:s.ys)->setText(box==s.x?spec.xs:spec.ys);
        require(i>=0,trLab("Выберите проект с параметром ","Choose a project containing ")+suffix);
    }
    s.metric->setCurrentIndex(spec.metric);
    if(spec.metric==3||spec.metric==4||spec.metric==6||spec.metric==8){
        for(int i=0;i<cmp.signal->count();++i)if(cmp.signal->itemText(i).endsWith(".Signal")||cmp.signal->itemText(i).endsWith("LTZone.Output")){cmp.signal->setCurrentIndex(i);break;}
    }
}
void NeuronLabWorkspace::startSeries(){
    auto& s=series;
    require(!process&&!s.x->currentText().isEmpty()&&s.x->currentText()!=s.y->currentText()&&channel()>=2,trLab("Выберите параметры и сигнал.","Select independent axes and a signal."));
    int kind=s.kind->currentIndex();auto x=range(s.xs->text(),kind);
    bool two=!s.y->currentText().isEmpty();auto y=two?range(s.ys->text(),kind):QVector<double>{0};
    require(kind!=3||(two&&x.size()==y.size()),"X / Y");
    require(qint64(x.size())*(kind==3?1:y.size())*s.repeats->value()<=10000,"Maximum 10000 runs");
    QJsonArray rows;
    for(int i=0;i<x.size();++i)for(int j=0;j<(kind==3?1:y.size());++j)for(int r=1;r<=s.repeats->value();++r)
        rows.append(QJsonObject{{"x",x[i]},{"y",y[kind==3?i:j]},{"repeat",r}});
    s.folder=home()+"/Series-"+stamp();model.publish(s.folder+"/model");
    s.plan={{"x",s.x->currentText()},{"y",s.y->currentText()},{"metric",s.metric->currentIndex()},{"label",s.metric->currentText()},
        {"channel",cmp.signal->currentText()},{"reference",cmp.other->currentText()},{"stimulus",cmp.input->currentText()},
        {"start",left()},{"end",right()},{"duration",duration->value()},{"points",rows}};
    seriesRows();runPoint();
}
void NeuronLabWorkspace::seriesRows(){
    auto& s=series;s.rows->setRowCount(0);s.chart->update();
    for(auto v:s.plan["points"].toArray()){
        auto obj=v.toObject();
        row(s.rows,{num(obj["x"].toDouble()),s.plan["y"].toString().isEmpty()?"":num(obj["y"].toDouble()),QString::number(obj["repeat"].toInt()),
            obj["done"].toBool()?num(obj["value"].toDouble(NAN)):"…"});
    }
}
void NeuronLabWorkspace::runPoint(){
    auto& s=series;require(!process&&!s.folder.isEmpty(),"Open series");
    auto list=s.plan["points"].toArray();s.index=-1;
    auto data=snapshot();data["series"]=s.plan;data["state"]=trLab("Серия","Series");
    save(s.folder+"/experiment.json",QJsonDocument(data).toJson());
    for(int i=0;i<list.size();++i)if(!list[i].toObject()["done"].toBool()){
        auto point=list[i].toObject();Project base;base.open(s.folder+"/model/project.ini");
        for(auto axis:{"x","y"}){
            auto key=s.plan[axis].toString();if(key.isEmpty())continue;
            double v=point[axis].toDouble();
            if(key=="@hz"){require(v>=1&&v<=1e7&&v==std::floor(v),"Hz");base.hz=int(v);}
            else{require(!base.get(key).isEmpty(),key);base.set(key,num(v,16));}
        }
        model=base;duration->setValue(s.plan["duration"].toDouble());rebuild(selection);
        s.index=i;s.rows->selectRow(i);launch({},s.folder+"/"+QString::number(i)+"-"+stamp());return;
    }
    model.open(s.folder+"/model/project.ini");rebuild(selection);clearRun();bindTrace();
    setStatus(trLab("Серия завершена","Series complete")+" · "+s.folder);
}
void NeuronLabWorkspace::pointFinished(bool ok){
    auto& s=series;int i=s.index;s.index=-1;
    if(!ok){setStatus(trLab("Серия приостановлена","Series paused")+" · "+stderrText.right(240));return;}
    auto list=s.plan["points"].toArray();auto point=list[i].toObject();
    int idx=record.col(s.plan["channel"].toString());
    require(idx>=2,"Unrecorded channel");
    auto m=measure(record,idx,s.plan["start"].toDouble(),s.plan["end"].toDouble()+1e-13,&reference,
        reference.col(s.plan["reference"].toString()),record.col(s.plan["stimulus"].toString()));
    QVector<double> values={m.maximum,m.minimum,m.peak*1000,double(m.count),m.frequency,m.interval*1000,m.latency*1000,m.rms,m.phase,m.attenuation};
    point["value"]=values.value(s.plan["metric"].toInt(),NAN);point["folder"]=QFileInfo(directory).fileName();point["done"]=true;
    list[i]=point;s.plan["points"]=list;seriesRows();
    QTimer::singleShot(0,this,[this]{guard([this]{runPoint();});});
}
void NeuronLabWorkspace::openPoint(int i){
    auto list=series.plan["points"].toArray();require(!process&&i>=0&&i<list.size()&&list[i].toObject()["done"].toBool(),trLab("Нет записи","Point not recorded"));
    auto folder=childFile(series.folder,list[i].toObject()["folder"].toString());
    Project p;p.open(folder+"/model/project.ini");Trace t;t.open(folder+"/trace");
    model=p;record=t;directory=folder;rebuild(selection);bindTrace();series.rows->selectRow(i);buttons();
    cmp.signal->setCurrentText(series.plan["channel"].toString());scheme->show();
    setStatus(folder);
}
}
