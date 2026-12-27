#include "NeuronLabWorkspace.h"
namespace NMSDK::lab {
namespace {
constexpr int margin=72;
QColor activeColor(double value,double bound,const QPalette& p){
    if(!std::isfinite(value))return p.mid().color();
    int light=p.base().color().lightness()>120?190:95;
    return QColor::fromHsl(value<0?215:165,110+int(120*qMin(1.,std::abs(value)/bound)),light);
}
}
NeuronMonitorWidget::NeuronMonitorWidget(NeuronLabWorkspace& host,bool mode):w(host),scheme(mode){
    setMinimumSize(210,mode?70:98);setMouseTracking(true);
    setToolTip(scheme?trLab("Выберите участок. Серые узлы без записи.","Click a section. Grey means unrecorded."):
        trLab("Щелчок ставит курсор, перетаскивание выделяет окно. Двойной щелчок разворачивает график.","Click to seek, drag to measure. Double-click to expand."));
}
double NeuronMonitorWidget::at(int x){
    auto &t=w.current();
    double f=w.cmp.zoom->isChecked()?w.left():0,r=w.cmp.zoom->isChecked()?w.right():t.val(t.count()-1,1);
    return f+(r-f)*qBound(0.,double(x-margin)/qMax(1,width()-margin-12),1.);
}
void NeuronMonitorWidget::mousePressEvent(QMouseEvent* e){
    if(e->button()!=Qt::LeftButton){e->accept();return;}
    if(scheme){
        for(auto& hit:targets)if(hit.first.contains(e->pos())){
            auto item=hit.second;
            if(item.contains(".Channels[")){
                if(w.current().col(item)<2){w.setStatus(trLab("Канал не записан","Channel not recorded"));return;}
                int tick=w.cursor->value();w.cmp.group->setCurrentIndex(0);w.cursor->setValue(tick);w.cmp.signal->setCurrentText(item);return;
            }
            w.diagram->select(item);
            update();break;
        }
    }else if(w.current().count()){anchor=e->pos().x();w.seek(at(anchor));}
}
void NeuronMonitorWidget::mouseMoveEvent(QMouseEvent* e){
    if(!scheme&&anchor>=0)w.seek(at(e->pos().x()));
    for(auto& hit:targets)if(hit.first.contains(e->pos())){QToolTip::showText(e->globalPos(),hit.second,this);return;}
}
void NeuronMonitorWidget::mouseReleaseEvent(QMouseEvent* e){
    if(e->button()!=Qt::LeftButton){e->accept();return;}
    auto x=e->pos().x();
    if(anchor>=0&&std::abs(x-anchor)>6){
        auto a=at(qMin(x,anchor)),b=at(qMax(x,anchor));
        w.cmp.left->setValue(a*1e3);w.cmp.right->setValue(b*1e3);update();
    }
    anchor=-1;
}
void NeuronMonitorWidget::mouseDoubleClickEvent(QMouseEvent* e){
    if(e->button()==Qt::RightButton && this==w.diagram->sections){
        e->accept();
        w.diagram->goUp();
        return;
    }
    if(e->button()!=Qt::LeftButton)return;
    if(!scheme){
        if(w.view->currentIndex()==5)w.diagram->withPlot->click();
        else w.scheme->setVisible(!w.scheme->isVisible());
    }else if(this==w.scheme)w.view->setCurrentIndex(5);
}
void NeuronMonitorWidget::paintEvent(QPaintEvent*){
    QPainter p(this);p.fillRect(rect(),palette().base());p.setRenderHint(QPainter::Antialiasing);
    p.setPen(palette().text().color());targets.clear();
    if(scheme)drawCells(p);else drawGraph(p);
}
void NeuronMonitorWidget::drawCells(QPainter& p){
    const auto& t=w.current();
    if(w.model.file.isEmpty()){
        p.drawText(rect(),Qt::AlignCenter,trLab("Запись без схемы","Recording without a diagram"));return;
    }
    const auto cell=this==w.diagram->sections?w.diagram->level:w.selection.section('.',0,0);
    const int fh=fontMetrics().height();
    const auto model=node(w.model.model,cell);
    const bool article=isArticleProfile(model.attribute("Class")) && w.model.get(cell+".Mode")!="2";
    const int nd=article?w.model.get(cell+".Nd").toInt():0;
    const int count=article?nd+w.model.get(cell+".Ns").toInt():0;
    int top=fh+12;
    if(count>0 && this==w.diagram->sections && height()>fh*8){
        // Channel traces and the total output are distinct observations.
        // Old archives often contain only the latter.
        auto summary=trLab("Сегменты дендрита","Dendrite sections")+"  "+QString::number(nd)
            +"     "+trLab("Участки сомы","Soma sections")+"  "+QString::number(count-nd)
            +"     "+trLab("Синапсы","Synapses")+"  "+w.model.get(cell+".Nsyn");
        auto drawLine=[&](QString text){
            p.drawText(QRect(8,top,width()-16,fh+4),Qt::AlignVCenter|Qt::AlignLeft,
                fontMetrics().elidedText(text,Qt::ElideRight,width()-16));
            top+=fh+7;
        };
        drawLine(summary);
        int c=t.col(cell+".Output[0]");
        if(c>=2)drawLine(trLab("Выход нейрона","Neuron output")+"   "+t.names[c]+"  =  "+num(t.val(w.cursor->value(),c))+" "+t.unit(c));
        if(t.col(cell+".Channels[0]")<0)
            drawLine(trLab("В записи нет значений отдельных участков. «Пуск» запишет их для этой модели.",
                           "This record has no section values. Run the model to record them."));
    }
    const int available=qMax(fh+4,height()-top-4);
    QStringList names,labels;
    auto caption=trLab("Активность","Activity")+"   ·   "+cell;
    if(count>0){
        caption+=trLab("   ·   Дендрит → сома     − / +","   ·   Dendrite → soma     − / +");
        for(int i=0;i<count;++i){
            names<<cell+".Channels["+QString::number(i)+"]";
            labels<<(i<nd?"D":"S")+QString::number(i<nd?i+1:i-nd+1);
        }
    }else{
        // Only measurements are shown here. Component topology always lives
        // in the Rdk diagram, including when a recording has no channel.
        if(!w.selection.isEmpty())names<<w.selection;
        for(auto e=model.firstChildElement("Components").firstChildElement();!e.isNull();e=e.nextSiblingElement()){
            auto path=cell+"."+e.tagName();
            if(!names.contains(path)&&(e.attribute("Class").contains("Membr")||w.diagram->channels.contains(path)))names<<path;
        }
        if(names.size()<=1)for(auto item=w.model.model.documentElement().firstChildElement("Model").firstChildElement("Components").firstChildElement();
            !item.isNull();item=item.nextSiblingElement()){
            auto path=item.tagName();
            if(!names.contains(path)&&w.diagram->channels.contains(path))names<<path;
        }
        for(const auto& name:names)labels<<name.section('.',-1);
    }
    if(!names.size())return;
    int maxColumns=qMax(1,(width()-12)/(article?90:152));
    int columns=qMin(int(names.size()),maxColumns);
    int rows=qMax(1,qMin((int(names.size())+columns-1)/columns,available/(fh*(article?3:2)+10)));
    int total=rows*columns;
    offset=qBound(0,offset,qMax(0,int(names.size())-total));
    if(names.size()>total)caption+="    "+QString::number(offset+1)+"–"+QString::number(offset+total)+"/"+QString::number(names.size())+trLab(" · колесо"," · scroll");
    caption+=trLab("    Серый — нет записи","    Grey — unrecorded");
    p.drawText(QRect(8,3,width()-16,fh+4),Qt::AlignLeft|Qt::AlignVCenter,fontMetrics().elidedText(caption,Qt::ElideRight,width()-16));
    int span=qMin(260,(width()-12)/columns),dy=qMin(available/rows,fh*(article?4:3)+18);
    for(int k=0;k<total&&k+offset<names.size();++k){
        int i=k+offset;
        QRect tile(7+k%columns*span,top+k/columns*dy,span-5,dy-4);
        auto key=names[i];
        if(article){
            p.setPen(palette().text().color());
            p.drawText(tile.adjusted(0,0,0,0),Qt::AlignHCenter|Qt::AlignTop,labels[i]);
            tile.adjust(0,fh+2,0,0);
        }
        for(int part=0;part<(article?2:1);++part){
            QString path=part?cell+".Channels["+QString::number(i+count)+"]":key;
            int c=article?t.col(path):w.diagram->channels.value(path,-1);
            auto val=t.val(w.cursor->value(),c);
            QRect r=tile;
            if(article){r.setHeight(tile.height()/2);r.translate(0,r.height()*part);}
            if(r.height()<2)continue;
            auto color=activeColor(val,1.,palette());
            if(c>=2 && (t.spikes(c)||t.input(c)) && val>0)color=QColor("#f0a445");
            p.setBrush(color);p.setPen(QPen(w.channel()==c&&c>=2?QColor("#d68422"):color.darker(115),1.5));
            p.drawRoundedRect(r,4,4);
            p.setPen(color.lightness()>145?Qt::black:Qt::white);
            QString number=std::isfinite(val)?num(val,4)+" "+t.unit(c):QStringLiteral("—");
            if(!article)number=fontMetrics().elidedText(labels[i],Qt::ElideMiddle,r.width()-8)+(r.height()>2*fh+3?"\n":"  ")+number;
            else number=(part?"+  ":"−  ")+number;
            if(r.height()>=fh)p.drawText(r.adjusted(3,0,-3,0),Qt::AlignCenter,number.contains('\n')?number:fontMetrics().elidedText(number,Qt::ElideRight,r.width()-6));
            targets.append({r,path});
        }
    }
}
void NeuronMonitorWidget::wheelEvent(QWheelEvent* e){
    if(!scheme){QWidget::wheelEvent(e);return;}
    offset=qMax(0,offset+(e->angleDelta().y()<0?1:-1));update();e->accept();
}
int NeuronMonitorWidget::laneHeight()const{
    const int fh=fontMetrics().height();
    auto primary=w.channel();
    // Discrete pulses need room for the label, two axis values and
    // an edge marker. Retain the taller lanes for continuous signals.
    if(primary>=2 && w.cmp.group->currentIndex()==0 && w.current().spikes(primary))
        return 2*fh+14;
    return 3*fh+12;
}
int NeuronMonitorWidget::laneCapacity()const{
    return qMax(1,(height()-fontMetrics().height()-6)/laneHeight());
}
QVector<int> NeuronMonitorWidget::channels()const{
    const auto& t=w.current();
    int primary=w.channel();
    if(primary<2)return {};
    // The active measurement is always first, even with six other lanes pinned.
    QVector<int> lanes{primary};
    int input=t.col(w.cmp.input->currentText()),capacity=laneCapacity();
    auto add=[&](int c){if(c>=2&&!lanes.contains(c)&&lanes.size()<capacity)lanes.append(c);};
    if(!pinnedLanes.isEmpty()){
        for(const auto& key:pinnedLanes){
            const int c=t.col(key);
            if(c>=2 && !lanes.contains(c))lanes.append(c);
        }
    }else{
        if(w.cmp.group->currentIndex()==0){
            if(t.names[primary].endsWith("Output[0]")){
                for(int i=2;i<t.names.size();++i)if(t.names[i].endsWith("Output[0]")){add(i);if(lanes.size()>1)break;}
            }else if(t.spikes(primary)){
                for(int i=2;i<t.names.size();++i)if(t.spikes(i)&&t.names[i].section('.',0,0)!=t.names[primary].section('.',0,0)){add(i);break;}
            }
            add(input);add(t.col(t.names[primary].section('.',0,-2)+".Signal"));}
        for(int i=0;i<w.cmp.signal->count();++i){
            auto key=w.cmp.signal->itemText(i);
            if(w.cmp.group->currentIndex()||key.endsWith("Output[0]")||key.endsWith("SumPotential"))add(t.col(key));
        }
    }
    return lanes;
}
void NeuronMonitorWidget::drawGraph(QPainter& p){
    auto& t=w.current();int primary=w.channel();
    if(!t.count()||primary<2){
        p.drawText(rect(),Qt::AlignCenter,trLab("Нет записи для выбранной группы","No recordings in this group"));return;
    }
    auto& ref=w.reference;
    double from=at(margin),to=at(width());
    if(!(to>from))return;
    int x0=margin,dx=width()-margin-12,fh=fontMetrics().height();
    const auto lanes=channels();
    const auto ink=palette().text().color();auto grid=ink;grid.setAlpha(45);
    double scale=dx/(to-from);
    auto xpos=[&](double v){return x0+(v-from)*scale;};
    int yend=height()-fh-5,dy=yend/lanes.size();
    int ticks=qBound(2,dx/92,10);
    const double spanMs=(to-from)*1000.;
    const double rawStep=spanMs/ticks;
    const double mag=std::pow(10.,std::floor(std::log10(qMax(1e-12,rawStep))));
    const double norm=rawStep/mag;
    const double stepMs=(norm<=1.?1.:norm<=2.?2.:norm<=2.5?2.5:norm<=5.?5.:10.)*mag;
    const double firstMs=std::ceil((from*1000.-1e-9*spanMs)/stepMs)*stepMs;
    double lastDrawn=-1e300;
    for(double tMs=firstMs;tMs<=to*1000.+1e-9*spanMs;tMs+=stepMs){
        double v=std::abs(tMs)<1e-12*stepMs?0.:tMs;
        double x=xpos(v*.001);
        if(x<x0-1 || x>width()-10 || x-lastDrawn<48)continue;
        lastDrawn=x;
        p.setPen(grid);p.drawLine(QPointF(x,1),QPointF(x,yend));
        p.setPen(ink);
        const bool nearRight=x>width()-70;
        p.drawText(QRect(int(x)-(nearRight?66:45),yend,nearRight?68:90,fh+3),nearRight?Qt::AlignRight:Qt::AlignCenter,num(v,5));
    }
    p.setPen(ink);p.drawText(QRect(0,yend,margin-6,fh+3),Qt::AlignRight,"ms");
    p.save();p.setClipRect(x0,0,dx,yend);
    p.fillRect(QRectF(xpos(w.left()),0,(w.right()-w.left())*scale,yend),QColor(20,155,145,18));p.restore();
    for(int i=0;i<lanes.size();++i){
        int c=lanes[i],r=w.referenceChannel(c);
        int top=i*dy+fh+6,bottom=(i+1)*dy-6;
        bool overlay=w.record.count()&&w.cmp.overlay->isChecked()&&r>=2&&t.unit(c)==ref.unit(r);
        bool diff=overlay&&w.cmp.difference->isChecked()&&!t.input(c)&&!t.spikes(c);
        double lo=INFINITY,hi=-INFINITY;
        struct Bucket{double low=INFINITY,high=-INFINITY,first=0,last=0;};
        auto envelope=[&](const Trace& data,int col,bool subtract){
            QVector<Bucket> out(dx+1);
            int start=qMax(0,data.index(from)-1),end=qMin(data.count(),data.index(to)+2),h=0;
            for(int j=start;j<end;++j){
                auto time=data.time(j,col),v=data.val(j,col);
                if(time<from||time>to)continue;
                if(subtract){
                    while(h<ref.count()&&ref.time(h,r)<time-1e-12)++h;
                    if(h>=ref.count())continue;
                    double a=ref.time(h,r),b=ref.val(h,r);
                    if(a>time+1e-12){
                        if(!h)continue;
                        b+=(ref.val(h-1,r)-b)*(a-time)/(a-ref.time(h-1,r));
                    }
                    v-=b;
                }
                if(!std::isfinite(v))continue;
                auto& bin=out[qBound(0,int((time-from)*scale),dx)];
                if(bin.low>bin.high)bin.first=v;
                bin.last=v;bin.low=qMin(bin.low,v);bin.high=qMax(bin.high,v);lo=qMin(lo,v);hi=qMax(hi,v);
            }
            return out;
        };
        auto data=envelope(t,c,diff);QVector<Bucket> other;
        if(overlay&&!diff)other=envelope(ref,r,false);
        if(!std::isfinite(lo))continue;
        if(stableY && !t.input(c) && !t.spikes(c)){
            const auto sr=yRanges[t.names[c]].update({{RDK::Plot::Extent::Primary,lo,hi}},!w.process);
            lo=sr.lo;hi=sr.hi;
        }
        if(hi==lo){hi+=.5;lo-=.5;}
        auto y=[&](double v){return bottom-(bottom-top)*(v-lo)/(hi-lo);};
        auto trace=[&](QVector<Bucket>& bins,QColor color,bool secondary){
            const bool pulse=t.input(c)||t.spikes(c);
            QPainterPath path;bool first=true;
            for(int j=0;j<bins.size();++j){
                auto& bin=bins[j];if(bin.low>bin.high)continue;
                if(first){path.moveTo(x0+j,y(bin.first));first=false;}
                else {
                    if(pulse)path.lineTo(x0+j,path.currentPosition().y());
                    path.lineTo(x0+j,y(bin.first));
                }
                if(bin.high>bin.low){path.lineTo(x0+j,y(bin.low));path.lineTo(x0+j,y(bin.high));path.lineTo(x0+j,y(bin.last));}
            }
            p.setPen(QPen(color,secondary?2:1.55,secondary?Qt::DashLine:Qt::SolidLine));p.drawPath(path);
        };
        p.setPen(grid);p.drawLine(x0,bottom,width()-12,bottom);
        QColor main=palette().base().color().lightness()>130?QColor("#067c7a"):QColor("#61d3bb");
        trace(data,main,false);trace(other,QColor("#e88438"),true);
        p.setPen(ink);
        p.drawText(QRect(0,top-fh/2,margin-6,fh),Qt::AlignRight,num(hi,4));p.drawText(QRect(0,bottom-fh/2,margin-6,fh),Qt::AlignRight,num(lo,4));
        QString label=QString(i==0&&lanes.size()>1?"▶ ":"")+(diff?"Δ ":"")+t.names[c]+"  ["+t.unit(c)+"]"+(overlay?"    ·    "+ref.names[r]:"");
        int legendWidth=0;
        if(i==0 && overlay && !diff && dx>320){
            const auto a=trLab("Расчёт","Run"),b=trLab("Опора","Ref");
            legendWidth=fontMetrics().horizontalAdvance(a+"  "+b)+52;
            const int rx=width()-12-legendWidth,ry=i*dy+fh/2+2;
            p.setPen(QPen(main,2));p.drawLine(rx,ry,rx+14,ry);
            p.setPen(ink);p.drawText(rx+18,i*dy+1,fontMetrics().horizontalAdvance(a)+4,fh+2,Qt::AlignLeft,a);
            const int rx2=rx+22+fontMetrics().horizontalAdvance(a);
            p.setPen(QPen(QColor("#e88438"),2,Qt::DashLine));p.drawLine(rx2,ry,rx2+14,ry);
            p.setPen(ink);p.drawText(rx2+18,i*dy+1,fontMetrics().horizontalAdvance(b)+4,fh+2,Qt::AlignLeft,b);
        }
        p.drawText(QRect(margin+4,i*dy+1,qMax(20,dx-legendWidth-8),fh+2),Qt::AlignLeft,fontMetrics().elidedText(label,Qt::ElideMiddle,qMax(20,dx-legendWidth-8)));
        if(t.spikes(c)||t.input(c)){
            p.setPen(QPen(QColor("#dd7951"),1.4));
            for(auto time:t.events(c,from,to))p.drawLine(QPointF(xpos(time),top),QPointF(xpos(time),top+6));
        }
    }
    double x=xpos(w.timeAt());p.setPen(QPen(QColor("#b16eab"),1.4));
    if(x>=x0&&x<width()-8)p.drawLine(QPointF(x,1),QPointF(x,yend));
}
}
