#include "NeuronLabWorkspace.h"
#include "SeriesPoint.h"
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
        for(double value:NeuronSeriesRunner::range(first,last,n,kind==2))out.append(value);
    }
    return out;
}
class SeriesChart final:public QWidget{
    NeuronLabWorkspace& w;
    struct Hit{QRectF area;QVector<int> rows;};
    QVector<Hit> hits;
    bool heat=false;
public:
    explicit SeriesChart(NeuronLabWorkspace& host):w(host){
        setMinimumHeight(124);
        setToolTip(trLab("×N — число совпадающих точек. Показан выбранный или последний повтор. Нажмите для выбора повтора.",
                         "×N marks coincident points. The selected or last repeat is shown. Click to select a repeat."));
    }
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),palette().base());p.setRenderHint(QPainter::Antialiasing);
        hits.clear();
        if(w.series.family->isChecked()&&!w.series.curves.empty()){
            const int fh=p.fontMetrics().height();
            QRectF r=rect().adjusted(48,fh+6,-14,-fh-8);
            double lo=INFINITY,hi=-INFINITY,end=0;
            for(const auto& trace:w.series.curves)for(auto point:trace){
                lo=qMin(lo,point.y());hi=qMax(hi,point.y());end=qMax(end,point.x());
            }
            if(!std::isfinite(lo)||end<=0)return;
            if(hi==lo)hi+=1;
            p.setPen(palette().text().color());p.drawText(2,fh+8,num(hi,4));p.drawText(2,height()-fh-8,num(lo,4));
            p.drawText(48,height()-3,"0");p.drawText(width()-81,height()-3,num(end*1000,5)+" ms");
            int i=0,lx=48;
            for(const auto& trace:w.series.curves){
                const auto col=QColor::fromHsv((i*131+168)%360,165,190);
                p.setPen(QPen(col,1.3));
                QPainterPath path;
                for(auto point:trace){
                    QPointF q(r.left()+point.x()/end*r.width(),r.bottom()-(point.y()-lo)/(hi-lo)*r.height());
                    if(path.elementCount()==0)path.moveTo(q);else path.lineTo(q);
                }
                p.drawPath(path);
                auto tag=w.series.curveLabels.value(i);
                if(!tag.isEmpty()){
                    const int tw=p.fontMetrics().horizontalAdvance(tag)+14;
                    if(lx+tw<width()-6){
                        p.fillRect(lx,4,8,8,col);
                        p.setPen(palette().text().color());
                        p.drawText(lx+10,fh,tag);
                        lx+=tw;
                    }
                }
                ++i;
            }
            return;
        }
        auto list=w.series.plan.value("points").toArray();if(list.isEmpty())return;
        double low=INFINITY,high=-INFINITY;QVector<double> xs,ys;
        for(auto elem:list){
            auto obj=elem.toObject();double x=obj["x"].toDouble(),y=obj["y"].toDouble();
            if(!xs.contains(x))xs<<x;if(!ys.contains(y))ys<<y;
            if(obj["value"].isDouble()){auto v=obj["value"].toDouble();low=qMin(low,v);high=qMax(high,v);}
        }
        if(!std::isfinite(low))return;
        std::sort(xs.begin(),xs.end());std::sort(ys.begin(),ys.end());
        const int fh=p.fontMetrics().height();
        const int topPad=fh+8,botPad=fh+10;
        heat=ys.size()>1;
        const int rightPad=heat?22:16;
        int dx=qMax(10,width()-48-rightPad),dy=qMax(10,height()-topPad-botPad);
        const auto xName=w.series.plan["x"].toString().section('.',-1);
        const auto yName=w.series.plan["y"].toString().section('.',-1);
        const auto metricName=w.series.plan["label"].toString();
        p.setPen(palette().text().color());
        auto title=heat?(metricName+"  ("+yName+" / "+xName+")"):metricName;
        const int selected=w.series.rows->currentRow();
        if(selected>=0 && selected<list.size() && w.series.plan["repeats"].toInt()>1)
            title+=trLab(" · повтор %1"," · repeat %1").arg(list.at(selected).toObject()["repeat"].toInt());
        p.drawText(QRect(48,1,dx,fh+2),Qt::AlignLeft,p.fontMetrics().elidedText(title,Qt::ElideRight,dx));
        p.drawText(4,topPad+fh-2,num(heat?ys.last():high,4));p.drawText(4,height()-botPad,num(heat?ys.first():low,4));
        p.drawText(48,height()-3,num(xs.first(),4));
        p.drawText(QRect(48,height()-fh-2,dx,fh+2),Qt::AlignCenter,p.fontMetrics().elidedText(xName,Qt::ElideMiddle,qMax(20,dx-90)));
        p.drawText(width()-rightPad-44,height()-3,num(xs.last(),4));
        if(heat){
            for(int k=0;k<dy;++k){
                double norm=1.-double(k)/qMax(1,dy-1);
                p.setPen(QColor::fromHsvF(.55-.48*norm,.77,.85));
                p.drawLine(width()-rightPad+6,topPad+k,width()-6,topPad+k);
            }
        }
        p.setPen(QPen(QColor("#128985"),1.8));QPointF prev;
        QMap<QPair<double,double>,QVector<int>> groups;
        for(int i=0;i<list.size();++i){
            const auto obj=list[i].toObject();
            if(!obj["value"].isDouble()||!obj["done"].toBool())continue;
            groups[qMakePair(obj["x"].toDouble(),obj[heat?"y":"value"].toDouble())].append(i);
        }
        for(int i=0;i<list.size();++i){
            auto obj=list[i].toObject();double x=obj["x"].toDouble(),y=obj["y"].toDouble(),v=obj["value"].toDouble();
            if(!obj["value"].isDouble()||!obj["done"].toBool())continue;
            const auto rows=groups.value(qMakePair(x,heat?y:v));
            if(i!=(rows.contains(selected)?selected:rows.last()))continue;
            const int repeats=rows.size();
            const auto badge=repeats>1?" ×"+QString::number(repeats):QString();
            double norm=high>low?(v-low)/(high-low):.5;
            if(heat){
                double a=double(dx)/xs.size(),b=double(dy)/ys.size();
                QRectF cell(48+a*xs.indexOf(x),topPad+b*(ys.size()-1-ys.indexOf(y)),a,b);
                p.fillRect(cell,QColor::fromHsvF(.55-.48*norm,.77,.85));hits.append(Hit{cell,rows});
                if(a>24&&b>18){
                    p.setPen(Qt::white);
                    auto label=num(v,4)+badge;
                    if(p.fontMetrics().horizontalAdvance(label)>a-4)label=badge;
                    p.drawText(cell,Qt::AlignCenter,label);
                }
            }else{
                QPointF q(48+dx*(xs.last()>xs.first()?(x-xs.first())/(xs.last()-xs.first()):.5),topPad+(1-norm)*dy);
                if(!prev.isNull())p.drawLine(prev,q);p.setBrush(QColor("#128985"));p.drawEllipse(q,4,4);prev=q;
                hits.append(Hit{QRectF(q.x()-6,q.y()-6,12,12),rows});
                if(repeats>1)p.drawText(q+QPointF(5,-3),badge);
            }
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(w.process||e->button()!=Qt::LeftButton)return;
        QVector<int> rows;
        double best=INFINITY;
        for(const auto& hit:hits){
            if(!hit.area.contains(e->pos()))continue;
            const double distance=QLineF(hit.area.center(),e->pos()).length();
            if(distance<best&&(heat||distance<=6)){rows=hit.rows;best=distance;}
        }
        if(rows.isEmpty())return;
        if(rows.size()==1){w.guard([&]{w.openPoint(rows.first());});return;}
        auto* menu=new QMenu(this);menu->setObjectName("seriesRepeats");
        menu->setProperty("helpTopic","neuron-lab.html#points");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto points=w.series.plan["points"].toArray();
        for(int i:rows){
            const auto point=points.at(i).toObject();
            const auto folder=w.series.folder;
            const auto caption=trLab("Повтор %1 · %2","Repeat %1 · %2")
                .arg(point["repeat"].toInt()).arg(num(point["value"].toDouble(),10));
            menu->addAction(caption,this,[this,i,point,folder]{
                if(w.series.folder==folder&&w.series.plan["points"].toArray().at(i).toObject()==point)
                    w.guard([&]{w.openPoint(i);});
            })->setProperty("helpTopic","neuron-lab.html#points");
        }
        menu->popup(e->globalPos());
    }
};
}
void NeuronLabWorkspace::setupSeries(){
    auto l=panel(tabs,trLab("Серия","Series"));auto& s=series;
    l->parentWidget()->setProperty("helpTopic","neuron-lab.html#series-plan");
    s.preset=combo({trLab("Свой план","Custom"),trLab("Задержка возбуждения","Latency"),trLab("Пространственная суммация","Spatial summation"),
        trLab("Временная суммация","Temporal summation"),trLab("Размер нейрона","Size"),trLab("Частотный ответ","Frequency response"),
        trLab("Торможение","Inhibition"),trLab("Пейсмекер","Pacemaker"),trLab("Кабель","Cable"),trLab("Сходимость","Convergence"),trLab("Связанные клетки","Coupled cells")});
    auto header=line(l);header->addWidget(s.preset,1);
    button(header,trLab("Канал…","Channel…"),[this]{configureChannel();},"configureSeries")->setProperty("helpTopic","neuron-lab.html#channel");
    s.kind=combo({trLab("Списки X × Y","Lists X × Y"),trLab("Линейно · от до N","Linear · min max N"),trLab("Логарифм · от до N","Log · min max N"),trLab("Согласованные пары","Paired rows")});
    l->addWidget(s.kind);
    s.x=combo();s.y=combo();s.xs=new QLineEdit;s.ys=new QLineEdit;
    for(auto* axis:{s.x,s.y}){
        axis->setEditable(true);axis->setInsertPolicy(QComboBox::NoInsert);
        if(auto* le=axis->lineEdit())le->setPlaceholderText(trLab("Параметр…","Parameter…"));
        if(auto* comp=axis->completer()){
            comp->setCompletionMode(QCompleter::PopupCompletion);
            comp->setFilterMode(Qt::MatchContains);
            comp->setCaseSensitivity(Qt::CaseInsensitive);
        }
    }
    for(int i=0;i<2;++i){
        auto h=line(l);h->addWidget(new QLabel(i?"Y":"X"));h->addWidget(i?s.y:s.x,3);h->addWidget(i?s.ys:s.xs,2);
    }
    s.response=combo();s.response->setEditable(true);
    s.response->setToolTip(trLab("Измеряемый выход. Пустое поле берёт выбранный сигнал.","Measured channel. Blank uses the selected signal."));
    s.response->lineEdit()->setPlaceholderText(trLab("Выбранный сигнал","Selected channel"));l->addWidget(s.response);
    s.metric=combo({"max","min","t max, ms","N","Hz","ISI, ms","Latency, ms","RMSE","φ, °","ΔV / ΔV ref"});
    auto options=line(l);options->addWidget(s.metric);options->addWidget(new QLabel(trLab("Повторы","Repeats")));
    s.repeats=new QSpinBox;s.repeats->setRange(1,1000);options->addWidget(s.repeats);
    s.planSummary=wrap();s.planSummary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    l->addWidget(s.planSummary);
    auto updatePreview=[this]{
        auto& s=series;
        const auto issue=seriesPlanIssue();
        if(!issue.isEmpty()){
            s.planSummary->setText((s.plan.isEmpty()?QString():trLab("План изменён. ","Edited plan. "))+issue);return;
        }
        if(s.x->currentText().isEmpty()||s.xs->text().trimmed().isEmpty()){
            s.planSummary->setText(trLab("Укажите ось X и значения для расчёта серии.","Set X axis and values to plan a series."));
            return;
        }
        try{
            const int k=s.kind->currentIndex();
            const auto xv=range(s.xs->text(),k);
            const bool two=!s.y->currentText().isEmpty();
            const auto yv=two?range(s.ys->text(),k):QVector<double>{0};
            if(k==3&&(!two||xv.size()!=yv.size())){
                s.planSummary->setText(trLab("Для парного режима X и Y должны иметь одинаковую длину.","Paired mode requires X and Y of equal length."));
                return;
            }
            const qint64 n=qint64(xv.size())*(k==3?1:yv.size())*s.repeats->value();
            const auto response=s.response->currentText().isEmpty()?cmp.signal->currentText():s.response->currentText();
            const bool edited=!s.plan.isEmpty()&&(
                s.plan["metric"].toInt()!=s.metric->currentIndex()||s.plan["kind"].toInt()!=k||
                s.plan["x"].toString()!=s.x->currentText()||s.plan["y"].toString()!=s.y->currentText()||
                s.plan["xs"].toString()!=s.xs->text()||s.plan["ys"].toString()!=s.ys->text()||
                s.plan["repeats"].toInt()!=s.repeats->value()||
                s.plan["channel"].toString()!=response||s.plan["stimulus"].toString()!=cmp.input->currentText()||
                s.plan["reference"].toString()!=reference.names.value(referenceChannel(current().col(response)))||
                s.plan["duration"].toDouble()!=duration->value()||s.plan["start"].toDouble()!=left()||
                s.plan["end"].toDouble()!=qMin(right(),duration->value()/1000.)||s.conditions!=seriesConditions());
            s.planSummary->setText((edited?trLab("План изменён. ","Edited plan. "):QString())+
                trLab("Будет запущено: %1 %2","Planned runs: %1 %2")
                .arg(n).arg(two&&k!=3?QString("(%1 × %2 × %3)").arg(xv.size()).arg(yv.size()).arg(s.repeats->value()):QString()));
        }catch(const std::exception& e){
            s.planSummary->setText(QString::fromUtf8(e.what()));
        }
    };
    for(auto box:{s.x,s.y,s.kind,s.metric,s.response})connect(box,&QComboBox::currentTextChanged,this,[updatePreview]{updatePreview();});
    for(auto edit:{s.xs,s.ys})connect(edit,&QLineEdit::textChanged,this,[updatePreview]{updatePreview();});
    connect(s.repeats,qOverload<int>(&QSpinBox::valueChanged),this,[updatePreview]{updatePreview();});
    s.refreshPreview=updatePreview;updatePreview();
    auto h=line(l);
    button(h,trLab("Начать","Start"),[this]{startSeries(isVisible());},"startSeries")->setProperty("helpTopic","neuron-lab.html#series");
    button(h,trLab("Продолжить","Continue"),[this]{
        if(isVisible())practice.series.resume(series.plan);
        runPoint();
    },"continueSeries")->setProperty("helpTopic","neuron-lab.html#series");
    button(h,trLab("Повтор точки","Repeat point"),[this]{
        const int row=series.rows->currentRow();
        openPoint(row);launch();
        if(isVisible()&&process)observe([&]{practice.series.repeating(series.plan,row,portalRun.id,model);});
    },"repeatPoint")
        ->setProperty("helpTopic","neuron-lab.html#points");
    // Keep the recorded conditions readable even when a channel path has no spaces.
    // Use a selectable, wrapping caption without a second scroll area.
    auto* caption=s.resultSummary=new QTextEdit;
    caption->setAccessibleName(trLab("Условия серии","Series conditions"));
    caption->setReadOnly(true);caption->setTabChangesFocus(true);
    caption->setStyleSheet("QTextEdit { background: transparent; border: 0; padding: 0; }");
    caption->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    caption->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    caption->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    caption->document()->setDocumentMargin(0);
    caption->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    connect(caption->document()->documentLayout(),&QAbstractTextDocumentLayout::documentSizeChanged,
            caption,[caption](QSizeF size){
        caption->setFixedHeight(qCeil(size.height())+2*caption->frameWidth());
    });
    caption->hide();l->addWidget(caption);
    s.rows=grid({"X","Y","№",trLab("Итог","Value")});s.rows->setMinimumHeight(110);
    s.rows->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    // Qt remembers the initial width of a stretched column as its minimum.
    // Set it before enabling stretch so a narrow pane can still fit all four.
    auto* columns=s.rows->horizontalHeader();
    columns->setStretchLastSection(false);
    columns->setDefaultSectionSize(64);
    columns->resizeSection(2,qMax(columns->sectionSizeHint(2)+4,columns->fontMetrics().horizontalAdvance("1000")+16));
    columns->resizeSection(3,qMax(64,columns->sectionSizeHint(3)+8));
    columns->setStretchLastSection(true);
    l->addWidget(s.rows,2);
    connect(s.rows,&QTableWidget::currentCellChanged,this,[this](int,int,int,int){buttons();});
    s.family=new QCheckBox(trLab("Семейство откликов · до 12 точек","Trace family · up to 12 points"));
    l->addWidget(s.family);
    connect(s.family,&QCheckBox::toggled,this,[this](bool show){
        series.curves.clear();series.curveLabels.clear();series.chart->update();
        if(!show)return;
        guard([&]{
            const bool two=!series.plan.value("y").toString().isEmpty();
            for(auto val:series.plan.value("points").toArray()){
                if(series.curves.size()>=12)break;
                auto obj=val.toObject();if(!obj["done"].toBool())continue;
                Trace t;t.open(childFile(series.folder,obj["folder"].toString())+"/trace");
                int c=t.col(series.plan["channel"].toString());if(c<2)continue;
                QVector<QPointF> line;
                for(int start=0,step=qMax(1,t.count()/1400);start<t.count();start+=step){
                    int a=start,b=start;
                    for(int i=start+1;i<qMin(t.count(),start+step);++i){
                        if(t.val(i,c)<t.val(a,c))a=i;if(t.val(i,c)>t.val(b,c))b=i;
                    }
                    if(a>b)std::swap(a,b);
                    line<<QPointF(t.time(a,c),t.val(a,c));if(b!=a)line<<QPointF(t.time(b,c),t.val(b,c));
                }
                series.curves.append(line);
                auto tag=num(obj["x"].toDouble(),4);
                if(two)tag+="/"+num(obj["y"].toDouble(),4);
                if(series.plan["repeats"].toInt()>1)tag+=" #"+QString::number(obj["repeat"].toInt());
                series.curveLabels.append(tag);
            }
            series.chart->update();
        });
    });
    s.chart=new SeriesChart(*this);l->addWidget(s.chart,2);
    connect(s.rows,&QTableWidget::currentCellChanged,this,[this]{series.chart->update();});
    connect(s.rows,&QTableWidget::cellDoubleClicked,this,[this](int i,int){guard([&]{
        openPoint(i);
        if(isVisible())observe([&]{practice.series.opened(series.plan,i,record);});
    });});
    connect(s.preset,qOverload<int>(&QComboBox::activated),this,[this]{guard([this]{seriesPreset();});});
}
void NeuronLabWorkspace::seriesPreset(){
    auto& s=series;
    struct Spec{QString x,xs,y,ys;int metric;};
    const QVector<Spec> specs={{},{".Nd","0 1 2 4","","",6},{".Nsyn","1 2 4","","",0},
        {".Frequency","5 10 20",".MembraneCapacity","1e-9 2e-9",0},{".Ns","1 2 4",".Nd","0 1 2",0},
        {".Frequency","2 5 10 20","","",4},{".InhSynapse1.Weight","0.1 0.5 1",".Delay","0.01 0.05",3},
        {".FeedbackCoefficient","1 1.5 2","","",4},{".ModelMaxLength","0.0002 0.0005 0.001",".dx","0.0001 0.00005",2},
        {"@hz","2000 4000 8000 16000",".IntegrationMethod","0 1",7},{".ExcSynapse1.Resistance","1e7 2e7 4e7","","",8}};
    const int preset=s.preset->currentIndex();
    s.needsY=false;setStatus({});
    if(!preset){s.refreshPreview();return;}
    auto spec=specs[preset];s.kind->setCurrentIndex(0);s.response->setCurrentText("");
    s.needsY=!spec.y.isEmpty();
    const auto sample=card.value("kind")=="user"?QString():card.value("name").toString();
    const bool historicalPair=preset==10&&sample=="N02Six";
    // Only the original examples have a prescribed choice among several
    // valid parameters. For a different project the researcher must decide.
    if(historicalPair)spec.x="NSixB.Dendrite1_2.ExcSynapse1.Resistance";
    if(sample=="CableNeuronMulti"&&preset==8){
        spec.x="CableNeuron3.Soma1.ExcChannel.ModelMaxLength";
        spec.y="CableNeuron3.Soma1.ExcChannel.dx";
    }
    if(sample=="Fig5"&&preset==9)spec.y="CSNM.IntegrationMethod";
    if(sample=="N05Return"&&preset==6&&!node(model.model,"NMotor.Dendrite1_3.InhSynapse1").isNull()){
        // Independent, delayed inhibition. Keep the historical closed-loop copy in undo history.
        if(node(model.model,"Inhibitor1").isNull()){
            if(!qEnvironmentVariableIsSet("NMSDK_LAB_TEST") &&
               QMessageBox::question(this,trLab("План «Торможение»","Inhibition preset"),
                   trLab("План «Торможение» разомкнёт возвратную связь на рабочей копии и подключит независимый тормозной генератор Inhibitor1. Продолжить?",
                         "The Inhibition preset will break the feedback loop on the working copy and connect an independent Inhibitor1 source. Continue?"),
                   QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Yes)!=QMessageBox::Yes){
                s.preset->setCurrentIndex(0);
                return;
            }
            change([&](Project& p){
                auto source=cloneInhibitor(p);
                disconnectIf(p.model,[](Link link){return link.b=="NMotor.Dendrite1_3.InhSynapse1"&&link.input=="Input";});
                wire(p.model,{source,"Output","NMotor.Dendrite1_3.InhSynapse1","Input"});
            });
        }
        spec.x="NMotor.Dendrite1_3.InhSynapse1.Weight";spec.y="Inhibitor1.Delay";spec.ys="0.15 0.155 0.16";
        setStatus(trLab("На копии вместо обратной связи подключён независимый тормозной генератор.","Independent inhibitory drive replaces feedback in this copy."));
    }
    if(sample=="Fig5"&&preset==2 && s.x->findText("CSNM.Nsyn")>=0)spec.x="CSNM.Nsyn";
    if(sample=="Fig5"&&preset==3 && s.y->findText("CSNM.MembraneCapacity")>=0)spec.y="CSNM.MembraneCapacity";
    if(sample=="N02Rate"&&preset==5&&s.x->findText("PGenerator.PatternFrequency")>=0)spec.x="PGenerator.PatternFrequency";
    if(sample=="N02Pace"&&preset==7&&s.x->findText("P14.DendriteFeedbackDepth")>=0){
        spec.x="P14.DendriteFeedbackDepth";spec.xs="0 1 2 3";
    }
    for(auto box:{s.x,s.y}){
        const auto rawSuffix=box==s.x?spec.x:spec.y;
        QStringList candidates{rawSuffix};
        if(rawSuffix==".Nd")candidates<<".NumDendriteParts"<<".DendriteLength";
        else if(rawSuffix==".Nsyn")candidates<<".NumExcitatorySynapses"<<".NumInhibitorySynapses";
        else if(rawSuffix==".Frequency")candidates<<".PatternFrequency"<<".PulseFrequency";
        else if(rawSuffix==".MembraneCapacity")candidates<<".Capacity";
        else if(rawSuffix==".FeedbackCoefficient")candidates<<".DendriteFeedbackDepth";
        else if(rawSuffix==".InhSynapse1.Weight")candidates<<".Weight"<<".InhSynapse";
        else if(rawSuffix==".ExcSynapse1.Resistance")candidates<<".SynapseResistance"<<".Resistance";
        else if(rawSuffix==".ModelMaxLength")candidates<<".Length";
        int found=0;
        for(const auto& suffix:candidates){
            if(suffix.isEmpty())break;
            QVector<int> matches;
            for(int k=1;k<box->count();++k){
                const auto id=box->itemText(k);
                if(suffix.startsWith('.')?!id.endsWith(suffix):id!=suffix)continue;
                if((suffix==".Nd"||suffix==".Ns")&&model.get(id.section('.',0,-2)+".Mode")=="2")continue;
                matches.append(k);
            }
            if(matches.size()==1)found=matches.first();
            if(!matches.isEmpty())break;
        }
        box->setCurrentIndex(found);
        (box==s.x?s.xs:s.ys)->setText(box==s.x?spec.xs:spec.ys);
        box->setToolTip(found?box->currentText():rawSuffix);
    }
    // A lesson may focus on recovery after the stimulus. Include the input
    // and the full response when selecting a new plan. The user can then
    // narrow the interval explicitly, including for a custom plan.
    cmp.left->setValue(0);
    cmp.right->setValue(duration->value());
    cmp.zoom->setChecked(false);
    s.metric->setCurrentIndex(spec.metric);
    cmp.group->setCurrentIndex(0);
    const auto component=s.x->currentText().section('.',0,0);
    const auto& t=current();
    const bool eventMetric=(spec.metric>=3&&spec.metric<=6)||spec.metric==8;
    QString target=t.assigned("response");
    if(target.isEmpty()&&!eventMetric)target=t.assigned("potential");
    if(sample=="Fig5"){
        target=eventMetric?"CSNM.Output[1]":"CSNM.Output[0]";
    }else if(sample=="CableNeuronMulti"&&preset==8)target="CableNeuron3.Soma1.ExcChannel.Output";
    else if(sample=="N02Rate"&&preset==5)target="L1P1.Signal";
    else if(sample=="N05Return"&&preset==6)target="NMotor.LTZone.Output";
    else if(sample=="N02Pace"&&preset==7)target="P14.Signal";
    else if(historicalPair){
        target="NSixB.LTZone.Output";
        cmp.input->setCurrentIndex(cmp.input->findText("NSixA.LTZone.Output"));
    }else if(target.isEmpty()){
        QStringList matches;
        for(int i=2;i<t.names.size();++i){
            if(t.input(i)||t.spikes(i)!=eventMetric)continue;
            if(eventMetric||t.names[i].contains("Potential")||t.names[i].endsWith("Output[0]"))matches<<t.names[i];
        }
        if(matches.size()==1)target=matches.first();
    }
    if(preset==10&&!historicalPair){
        const auto stimulus=t.assigned("stimulus");
        cmp.input->setCurrentIndex(cmp.input->findText(stimulus));
    }
    if(t.col(target)>=2)cmp.signal->setCurrentText(target);
    else if(!(sample=="N02Pace"&&preset==7&&component=="P14"))target.clear();
    s.response->setCurrentText(target);
    if(target.isEmpty())cmp.signal->setCurrentIndex(-1);
    s.refreshPreview();
    const auto issue=seriesPlanIssue();
    if(!issue.isEmpty())setStatus(issue);
}
QString NeuronLabWorkspace::seriesPlanIssue()const{
    const auto& s=series;
    if(!current().count())
        return trLab("Сначала нажмите «Пуск». После записи выберите канал и параметры серии.",
                     "Run once to record the channels, then select the response and axes.");
    const auto x=s.x->currentText(),y=s.y->currentText();
    if(x.isEmpty()||s.x->findText(x)<1){
        if(s.preset->currentIndex()==10)
            return trLab("Связанные клетки · выберите ось X входного синапса второй клетки.",
                         "Coupled cells · choose the input synapse of the second cell as X.");
        return trLab("Выберите ось X из параметров этой модели.","Choose X from the parameters of this model.");
    }
    if((s.needsY&&y.isEmpty())||(!y.isEmpty()&&(s.y->findText(y)<1||x==y)))
        return trLab("Выберите отдельный параметр модели для оси Y.","Choose another parameter for Y.");
    const auto response=s.response->currentText().isEmpty()?cmp.signal->currentText():s.response->currentText();
    if(s.preset->currentIndex()==10){
        const auto source=cmp.input->currentText().section('.',0,0);
        const auto receiver=response.section('.',0,0);
        const auto axis=x.section('.',0,-2);
        bool paired=false;
        if(!source.isEmpty()&&!receiver.isEmpty()&&source!=receiver&&x.section('.',0,0)==receiver)
            for(const auto& link:links(model.model)){
                if(link.a.section('.',0,0)==source&&link.b==axis&&link.input=="Input"){paired=true;break;}
            }
        if(!paired)return trLab("Связанные клетки · укажите стимул первой клетки, отклик второй и X её входного синапса.",
                                 "Coupled cells · select the first cell as stimulus, the second as response and its receiving synapse as X.");
    }
    return seriesMetricIssue(s.metric->currentIndex());
}
QString NeuronLabWorkspace::seriesMetricIssue(int metric)const{
    const auto& t=current();
    const auto key=series.response->currentText().isEmpty()?cmp.signal->currentText():series.response->currentText();
    const auto c=t.col(key);
    // Some generated outputs are only present after the first run, e.g. P14.Signal.
    const bool generated=key.endsWith(".Signal")&&!node(model.model,key.section('.',0,-2)).isNull();
    if(c<2&&!generated)return trLab("Выберите записанный отклик.","Select a recorded response.");
    const bool binary=c<2?generated:(t.input(c)||t.spikes(c));
    if((metric>=3&&metric<=6)||metric==8){
        if(!binary)return trLab("Для этого показателя нужен импульсный отклик.","This metric requires a spike signal.");
        if((metric==6||metric==8)&&t.col(cmp.input->currentText())<2)
            return trLab("Укажите канал стимула.","Select a stimulus channel.");
    }
    if(metric==7||metric==9){
        const int r=referenceChannel(c);
        if(binary||r<2||reference.input(r)||reference.spikes(r)||reference.unit(r)!=t.unit(c))
            return trLab("Нужны непрерывный отклик и опора в одинаковых единицах.",
                         "Choose a continuous response and reference with matching units.");
    }
    return {};
}
void NeuronLabWorkspace::updateSeriesMetrics(){
    auto& s=series;
    auto* items=qobject_cast<QStandardItemModel*>(s.metric->model());
    if(!items)return;
    for(int k=0;k<s.metric->count();++k){
        auto* item=items->item(k);
        const auto why=seriesMetricIssue(k);
        item->setEnabled(why.isEmpty());item->setToolTip(why);
    }
    const auto why=seriesMetricIssue(s.metric->currentIndex());
    s.metric->setToolTip(why);
}
QJsonObject NeuronLabWorkspace::seriesConditions()const{
    return {{"keys",editor.watch->text()},{"channelSettings",channelSettings},{"referenceId",reference.id},
            {"referenceSettings",reference.meta.value("channelSettings").toObject()}};
}
void NeuronLabWorkspace::restoreSeriesChannels(){
    const auto& plan=series.plan;
    cmp.group->setCurrentIndex(0);
    cmp.signal->setCurrentIndex(cmp.signal->findText(plan["channel"].toString()));
    cmp.other->setCurrentIndex(cmp.other->findText(plan["reference"].toString()));
    cmp.input->setCurrentIndex(cmp.input->findText(plan["stimulus"].toString()));
    cmp.left->setValue(plan["start"].toDouble()*1000);
    cmp.right->setValue(plan["end"].toDouble()*1000);
}
void NeuronLabWorkspace::startSeries(bool fromToolbar){
    auto& s=series;
    require(!process,trLab("Дождитесь окончания расчёта.","Wait until the run finishes."));
    const auto issue=seriesPlanIssue();require(issue.isEmpty(),issue);
    const auto response=s.response->currentText().isEmpty()?cmp.signal->currentText():s.response->currentText();
    const int responseIndex=current().col(response);
    const int referenceIndex=referenceChannel(responseIndex);
    int kind=s.kind->currentIndex();auto x=range(s.xs->text(),kind);
    require(left()<qMin(right(),duration->value()/1000.),trLab("Проверьте границы окна измерения.","Check the measurement interval."));
    bool two=!s.y->currentText().isEmpty();auto y=two?range(s.ys->text(),kind):QVector<double>{0};
    require(kind!=3||(two&&x.size()==y.size()),"X / Y");
    require(qint64(x.size())*(kind==3?1:y.size())*s.repeats->value()<=10000,"Maximum 10000 runs");
    QJsonArray rows;
    const auto planId=QUuid::createUuid().toString(QUuid::WithoutBraces);
    for(int i=0;i<x.size();++i)for(int j=0;j<(kind==3?1:y.size());++j)for(int r=1;r<=s.repeats->value();++r)
        rows.append(QJsonObject{{"x",x[i]},{"y",y[kind==3?i:j]},{"repeat",r},{"id",planId+"-"+QString::number(rows.size())}});
    s.folder=home()+"/Series-"+stamp();model.publish(s.folder+"/model");
    s.originalRun=record;s.originalReference=reference;s.conditions=seriesConditions();
    if(reference.count()){
        auto header=reference.meta;header["traceId"]=reference.id;header["origin"]=reference.origin;
        save(s.folder+"/reference.json",QJsonDocument(header).toJson());
        save(s.folder+"/reference.bin",QByteArray::fromRawData(reinterpret_cast<const char*>(reference.data.constData()),int(reference.data.size()*8)));
    }
    s.plan={{"x",s.x->currentText()},{"y",s.y->currentText()},{"metric",s.metric->currentIndex()},{"label",s.metric->currentText()},
        {"channel",response},{"reference",reference.names.value(referenceIndex)},{"stimulus",cmp.input->currentText()},
        {"unit",responseIndex>=2?current().unit(responseIndex):QString("pulse")},{"id",planId},
        {"start",left()},{"end",qMin(right(),duration->value()/1000.)},{"duration",duration->value()},{"points",rows},
        {"kind",s.kind->currentIndex()},{"xs",s.xs->text()},{"ys",s.ys->text()},{"repeats",s.repeats->value()}};
    observe([&]{practice.series.begin(fromToolbar&&s.preset->currentIndex()==0&&
        practice.initialSeries(original,model),s.plan);});
    seriesRows();runPoint();
}
void NeuronLabWorkspace::seriesRows(){
    auto& s=series;s.family->setChecked(false);s.rows->setRowCount(0);s.chart->update();
    s.refreshPreview();
    const auto x=s.plan["x"].toString(),y=s.plan["y"].toString();
    auto details=QString("%1 · %2 [%3] · %4 … %5 ms")
        .arg(s.plan["label"].toString(),s.plan["channel"].toString(),s.plan["unit"].toString("?"),
             num(1000*s.plan["start"].toDouble()),num(1000*s.plan["end"].toDouble()));
    const auto ref=s.plan["reference"].toString();
    if(!ref.isEmpty())details+=trLab(" · Опора "," · Reference ")+ref;
    if(s.resultSummary->toPlainText()!=details)s.resultSummary->setPlainText(details);
    s.resultSummary->show();
    s.rows->setHorizontalHeaderLabels({"X · "+x.section('.',-1),y.isEmpty()?"Y":"Y · "+y.section('.',-1),"№",trLab("Итог","Value")});
    auto* header=s.rows->horizontalHeader();
    header->setTextElideMode(Qt::ElideRight);
    // Size changed axes once. A manual resize must survive subsequent points.
    for(int col=0;col<2;++col){
        const auto key=col==0?x:y;
        auto* item=s.rows->horizontalHeaderItem(col);
        if(item->toolTip()!=key){
            item->setToolTip(key);
            header->resizeSection(col,qBound(64,header->sectionSizeHint(col)+8,180));
        }
    }
    s.rows->horizontalHeaderItem(3)->setToolTip(details);
    for(auto v:s.plan["points"].toArray()){
        auto obj=v.toObject();
        row(s.rows,{num(obj["x"].toDouble()),s.plan["y"].toString().isEmpty()?"":num(obj["y"].toDouble()),QString::number(obj["repeat"].toInt()),
            obj["done"].toBool()?num(obj["value"].toDouble(NAN)):"…"});
        if(obj.contains("unavailable")){
            auto* cell=s.rows->item(s.rows->rowCount()-1,3);
            cell->setText("— "+obj["unavailable"].toString());cell->setToolTip(cell->text());
        }
    }
}
void NeuronLabWorkspace::runPoint(){
    auto& s=series;require(!process&&!s.folder.isEmpty(),"Open series");
    // Check before writing the series manifest. A channel label is not a trace identity.
    const int metric=s.plan["metric"].toInt();
    require((metric!=7&&metric!=9)||s.originalReference.col(s.plan["reference"].toString())>=2,
        trLab("В архиве отсутствует исходная опора серии.","The series archive lacks the original reference."));
    require(seriesConditions()==s.conditions&&s.originalReference.id==reference.id,
        trLab("Опора или условия записи изменены. Откройте выполненную точку или исходную серию для продолжения.",
              "The reference or recording settings changed. Open a completed point or the original series to continue."));
    reference=s.originalReference;
    auto list=s.plan["points"].toArray();s.index=-1;
    auto data=snapshot();data["series"]=s.plan;data["seriesConditions"]=s.conditions;
    // The series manifest describes the base, even immediately after a point.
    data["runId"]=s.originalRun.count()?s.originalRun.id:s.originalReference.id;
    for(auto key:{"start","end","duration"})data[key]=s.plan[key];
    data["state"]=trLab("Серия","Series");
    data["column"]=s.plan["channel"];data["reference"]=s.plan["reference"];data["stimulus"]=s.plan["stimulus"];
    save(s.folder+"/experiment.json",QJsonDocument(data).toJson());
    practice.series.committed(s.plan);
    bool remaining=false;
    for(int i=0;i<list.size();++i)if(!list[i].toObject()["done"].toBool()){
        // An already completed point must reach the manifest even if the
        // user confirms exit between its last sample and QProcess::finished.
        if(drainingForExit){remaining=true;break;}
        auto point=list[i].toObject();Project base;base.open(s.folder+"/model/project.ini");
        for(auto axis:{"x","y"}){
            auto key=s.plan[axis].toString();if(key.isEmpty())continue;
            double v=point[axis].toDouble();
            if(key=="@hz"){require(v>=1&&v<=1e7&&v==std::floor(v),"Hz");base.hz=int(v);}
            else{require(!base.get(key).isEmpty(),key);base.set(key,num(v,16));}
        }
        model=base;duration->setValue(s.plan["duration"].toDouble());rebuild(selection);
        s.index=i;s.rows->selectRow(i);
        try{launch({},s.folder+"/"+QString::number(i)+"-"+stamp());}catch(...){s.index=-1;throw;}
        if(process)observe([&]{practice.series.launched(s.plan,i,portalRun.id,model);});
        return;
    }
    model.open(s.folder+"/model/project.ini");rebuild(selection);clearRun();
    record=s.originalRun;bindTrace();buttons();
    setStatus((remaining?trLab("Серия приостановлена","Series paused"):
                         trLab("Серия завершена","Series complete"))+" · "+s.folder);
}
void NeuronLabWorkspace::pointFinished(bool ok){
    auto& s=series;int i=s.index;s.index=-1;
    if(!ok){
        practice.series.interrupted(s.plan,i,portalRun.id,requestedStop);
        if(!s.folder.isEmpty() && QFile::exists(s.folder+"/model/project.ini")){
            // The interrupted point has its own archive. Never leave its trace,
            // directory or assembled graph attached to the restored base model.
            model.open(s.folder+"/model/project.ini");rebuild(selection);clearRun();
            record=s.originalRun;bindTrace();buttons();
        }
        setStatus(trLab("Серия приостановлена · исходная модель восстановлена (нажмите «Продолжить» для возобновления)","Series paused · base model restored (click Continue to resume)")+
                  (stderrText.isEmpty()?QString():" · "+stderrText.right(200)));
        return;
    }
    auto list=s.plan["points"].toArray();auto point=list[i].toObject();
    int idx=record.col(s.plan["channel"].toString());
    require(idx>=2,"Unrecorded channel");
    auto m=measure(record,idx,s.plan["start"].toDouble(),s.plan["end"].toDouble()+1e-13,&s.originalReference,
        s.originalReference.col(s.plan["reference"].toString()),record.col(s.plan["stimulus"].toString()));
    const bool pulses=record.input(idx)||record.spikes(idx);
    QVector<double> values={m.maximum,m.minimum,m.peak*1000,pulses?double(m.count):NAN,pulses?m.frequency:NAN,
                            m.interval*1000,m.latency*1000,m.rms,m.phase,m.attenuation};
    point["runId"]=record.id;point["samples"]=record.count();
    const int metric=s.plan["metric"].toInt();
    const double value=values.value(metric,NAN);
    point["value"]=std::isfinite(value)?QJsonValue(value):QJsonValue(QJsonValue::Null);
    if(!std::isfinite(value)){
        point["unavailable"]=(metric==7||metric==9)?
            trLab("Нет сопоставимых данных или размаха опоры.","No comparable data or reference range."):
            (metric>=3&&metric<=8)?trLab("Недостаточно событий в окне.","Not enough events in the window."):
            trLab("Нет отсчётов в окне.","No samples in the window.");
    }
    point["folder"]=QFileInfo(directory).fileName();point["done"]=true;
    list[i]=point;s.plan["points"]=list;
    observe([&]{practice.series.done(s.plan,i,portalRun.id,model,record);});
    seriesRows();
    // Commit this result before returning to the event loop: a queued open or
    // save can otherwise see an incomplete manifest or replace the active plan.
    // The next point starts a new asynchronous process, so this does not recurse.
    runPoint();
}
void NeuronLabWorkspace::openPoint(int i){
    auto list=series.plan["points"].toArray();require(!process&&i>=0&&i<list.size()&&list[i].toObject()["done"].toBool(),trLab("Нет записи","Point not recorded"));
    auto folder=childFile(series.folder,list[i].toObject()["folder"].toString());
    const auto item=list[i].toObject();
    QJsonObject meta;
    Project p=checkedPoint(folder,item,&meta);
    Trace t;t.open(folder+"/trace");
    t.id=item["runId"].toString(t.id);
    const auto& saved=series.conditions;
    const auto settings=meta.value("channelSettings").isObject()?meta.value("channelSettings").toObject():
                        saved.value("channelSettings").toObject();
    if(meta.contains("channelSettings")||saved.contains("channelSettings"))t.configure(settings);
    // Older series can have different references on individual points. Prefer the
    // point's own recording and fall back only to a matching series reference.
    const auto refId=meta.value("referenceId").toString(saved.value("referenceId").toString());
    const bool own=QFile::exists(folder+"/reference.bin");
    Trace ref;
    if(own){
        ref.open(folder+"/reference");
        if(!ref.meta.contains("traceId")&&!refId.isEmpty())ref.id=refId;
    }else if(!refId.isEmpty())ref=series.originalReference;
    const int metric=series.plan["metric"].toInt();
    require((refId.isEmpty()||ref.id==refId)&&((metric!=7&&metric!=9)||ref.col(series.plan["reference"].toString())>=2),
        trLab("В архиве отсутствует исходная опора точки.","The point archive lacks its original reference."));
    reference=ref;refPath=ref.count()?(own?folder:series.folder)+"/reference":QString();
    channelSettings=settings;editor.watch->setText(meta.value("keys").toString(saved.value("keys").toString()));
    duration->setValue(series.plan["duration"].toDouble(duration->value()));
    t.origin=trLab("Точка серии","Series point")+" "+QString::number(i+1);
    portalRun={};
    diagram->reset();model=p;record=t;directory=folder;rebuild(selection);
    if(QFile::exists(folder+"/assembled.xml"))diagram->setAssembled(Project::parse(load(folder+"/assembled.xml")));
    bindTrace();series.rows->selectRow(i);buttons();
    series.response->setCurrentText(series.plan["channel"].toString());
    restoreSeriesChannels();metrics();
    if(view->currentIndex()!=5 && view->currentIndex()!=2 && view->currentIndex()!=3)scheme->show();
    setStatus(folder);
}
}
