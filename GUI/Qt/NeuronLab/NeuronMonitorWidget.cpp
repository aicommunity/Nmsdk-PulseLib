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
    if(scheme){
        for(auto& hit:targets)if(hit.first.contains(e->pos())){
            auto item=hit.second;
            if(item.contains(".Channels[")){
                w.cmp.group->setCurrentIndex(0);w.cmp.signal->setCurrentText(item);return;
            }
            w.editor.nodes->setCurrentText(item);w.selection=item;
            for(int i=0;i<w.cmp.signal->count();++i)if(under(w.cmp.signal->itemText(i),item)){w.cmp.signal->setCurrentIndex(i);break;}
            update();break;
        }
    }else if(w.current().count()){anchor=e->pos().x();w.seek(at(anchor));}
}
void NeuronMonitorWidget::mouseMoveEvent(QMouseEvent* e){
    if(!scheme&&anchor>=0)w.seek(at(e->pos().x()));
    for(auto& hit:targets)if(hit.first.contains(e->pos())){QToolTip::showText(e->globalPos(),hit.second,this);return;}
}
void NeuronMonitorWidget::mouseReleaseEvent(QMouseEvent* e){
    auto x=e->pos().x();
    if(anchor>=0&&std::abs(x-anchor)>6){
        auto a=at(qMin(x,anchor)),b=at(qMax(x,anchor));
        w.cmp.left->setValue(a*1e3);w.cmp.right->setValue(b*1e3);update();
    }
    anchor=-1;
}
void NeuronMonitorWidget::mouseDoubleClickEvent(QMouseEvent*){
    if(!scheme)w.scheme->setVisible(!w.scheme->isVisible());
}
void NeuronMonitorWidget::paintEvent(QPaintEvent*){
    QPainter p(this);p.fillRect(rect(),palette().base());p.setRenderHint(QPainter::Antialiasing);
    p.setPen(palette().text().color());targets.clear();
    if(scheme)drawCells(p);else drawGraph(p);
}
void NeuronMonitorWidget::drawCells(QPainter& p){
    const auto& t=w.current();
    if(w.model.file.isEmpty()){p.drawText(rect(),Qt::AlignCenter,trLab("Запись без схемы","Recording without a diagram"));return;}
    auto doc=w.model.model;
    QStringList names;QHash<QString,int> group,channels;
    auto all=paths(doc);
    for(auto key:all){
        auto type=node(doc,key).attribute("Class");
        if(type.contains("Statistic")||type.contains("Mux"))continue;
        if(!key.contains('.')||type.contains("Membr")||type.contains("Synapse")||key.endsWith("LTZone")){
            names.append(key);group[key]=(type.contains("Generator")||type=="NPulseSchedule")?0:type.contains("Synapse")?1:type.contains("Membr")?2:key.endsWith("LTZone")?3:4;
        }
    }
    if(!names.size())return;
    // Collapse synapses first in the overview. Keep the selected branch inspectable.
    const auto selected=w.selection;
    const auto cell=selected.section('.',0,0);
    int fh=fontMetrics().height();
    auto collapse=[&](int column){
        int limit=qMax(2,(height()-fh-10)/(fh+8));
        QStringList set;
        for(auto n:names)if(group[n]==column)set<<n;
        if(set.size()<=limit)return;
        for(auto n:set)if(n!=selected&&!under(selected,n))names.removeOne(n);
        if(column==2){
            for(auto n:set)if(under(n,cell)&&!names.contains(n)&&--limit>0)names<<n;
        }
    };
    collapse(1);collapse(2);collapse(3);
    if(names.size()>18){
        QStringList subset;
        for(auto n:names)if(under(n,cell))subset<<n;
        for(auto n:names)if(!subset.contains(n)&&subset.size()<12)subset<<n;
        names=subset;
    }
    const QSet<QString> visible(names.begin(),names.end());
    auto parent=[&](QString key){
        while(!key.isEmpty()&&!visible.contains(key))key=key.contains('.')?key.section('.',0,-2):QString{};
        return key;
    };
    QSet<QString> active;
    for(int col=2;col<t.names.size();++col){
        auto key=t.names[col],part=parent(key.section('.',0,-2));
        if(part.isEmpty())continue;
        if((t.spikes(col)||t.input(col))&&t.val(w.cursor->value(),col)>0)active.insert(part);
        if(key==part+".Output"||key==part+".SumPotential"||key==part+".Output[0]"||key==part+".ExcChannel.Output"||key==part+".Signal")
            if(!channels.contains(part)||key.endsWith("SumPotential")||key.endsWith("Output[0]"))channels[part]=col;
    }
    QVector<int> sizes(5),rows(5);QMap<QString,QRect> boxes;
    for(auto key:names)++sizes[group[key]];
    int cols=5-sizes.count(0);
    const auto article=node(doc,cell).attribute("Class")=="NArticleNeuron" && w.model.get(cell+".Mode")!="2";
    const auto parts=article?w.model.get(cell+".Ns").toInt()+w.model.get(cell+".Nd").toInt():0;
    int preview=parts>0&&height()>120?fh+15:0;
    int cw=(width()-12)/qMax(cols,1),ymax=height()-fh-9-preview;
    for(auto key:names){
        int g=group[key],column=g;
        for(int i=0;i<g;++i)if(!sizes[i])--column;
        int pitch=qMax(5,ymax/sizes[g]),h=qMin(fh+13,qMax(4,pitch-4));
        boxes[key]=QRect(12+column*cw,6+rows[g]++*pitch+(pitch-h)/2,cw-16,h);
    }
    auto lines=links(doc);QSet<QString> seen;
    for(auto a:links(doc))if(node(doc,a.b).attribute("Class").contains("Mux")){
        for(auto b:links(doc))if(b.a==a.b)lines.append({a.a,a.port,b.b,b.input});
    }
    for(auto pair:lines){
        auto a=parent(pair.a),b=parent(pair.b);
        if(!boxes.contains(a)||!boxes.contains(b)||a==b||seen.contains(a+"|"+b))continue;
        seen.insert(a+"|"+b);
        auto u=boxes[a].center(),v=boxes[b].center();
        int col=t.col(pair.a+"."+pair.port);bool fire=col>=2&&(t.spikes(col)||t.input(col))&&t.val(w.cursor->value(),col)>0;
        p.setPen(QPen(fire?QColor("#eb8c48"):QColor("#8b9fad"),fire?3:1.45));
        QPainterPath edge;edge.moveTo(u);
        if(u.x()==v.x())edge.quadTo(u.x()+cw*.58,(u.y()+v.y())*.5,v.x(),v.y());
        else edge.cubicTo((u.x()+v.x())/2,u.y(),(u.x()+v.x())/2,v.y(),v.x(),v.y());
        p.drawPath(edge);
        QLineF arrow(edge.pointAtPercent(.5),edge.pointAtPercent(.46));
        if(arrow.length()>0){
            arrow.setLength(6);arrow.setAngle(arrow.angle()+28);p.drawLine(arrow);
            arrow.setAngle(arrow.angle()-56);p.drawLine(arrow);
        }
        if(fire){p.setBrush(QColor("#eb8c48"));p.drawEllipse(edge.pointAtPercent(.5),4,4);}
    }
    for(auto key:names){
        auto r=boxes[key];int col=channels.value(key,-1);
        auto v=t.val(w.cursor->value(),col);
        auto color=active.contains(key)?QColor("#f0a445"):activeColor(v,t.unit(col)=="pulse"?1.:.1,palette());
        bool selected=key==w.selection;
        p.setBrush(color);p.setPen(QPen(selected?QColor("#e0793b"):color.darker(125),selected?2.5:1));
        p.drawRoundedRect(r,6,6);
        if(r.height()>=fh){
            p.setPen(color.lightness()>145?Qt::black:Qt::white);
            auto text=key.section('.',-1)+"  "+num(v,4);
            p.drawText(r.adjusted(4,0,-4,0),Qt::AlignCenter,fontMetrics().elidedText(text,Qt::ElideRight,qMax(1,r.width()-8)));
        }
        targets.append({r,key});
    }
    p.setPen(palette().text().color());
    if(preview){
        auto prefix=cell+".Channels[";
        int drawn=qMin(parts,qMax(1,(width()-24)/20)),n=w.model.get(cell+".Nd").toInt();
        for(int i=0;i<drawn;++i){
            int span=(width()-16)/drawn;QRect tile(8+span*i,ymax+7,span-3,preview-6);
            for(int polarity=0;polarity<2;++polarity){
                QString port=prefix+QString::number(i+parts*polarity)+"]";int c=t.col(port);
                auto v=t.val(w.cursor->value(),c);
                QRect half=tile;half.setHeight(tile.height()/2);half.translate(0,polarity*half.height());
                p.fillRect(half,activeColor(v,1.,palette()));targets.append({half,port});
            }
            if(span>42){
                auto label=(i<n?"D":"S")+QString::number(i<n?i+1:i-n+1);
                p.setPen(palette().base().color().lightness()>145?Qt::black:Qt::white);p.drawText(tile,Qt::AlignCenter,label);
            }
        }
        p.setPen(palette().text().color());
    }
    QString caption=trLab("Серый — нет записи","Grey means unavailable")+"   ·   "+w.selection;
    if(preview)caption+=trLab(" · Каналы − / +, от конца к соме"," · Channels − / +, tip to soma");
    if(names.size()<group.size())caption+="  ·  "+QString::number(names.size())+"/"+QString::number(group.size());
    p.drawText(QRect(8,height()-fh-3,width()-16,fh),Qt::AlignLeft,caption);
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
    QVector<int> lanes{primary};
    int input=t.col(w.cmp.input->currentText()),capacity=qMax(1,(height()-fh-6)/(fh*3+12));
    auto add=[&](int c){if(c>=2&&!lanes.contains(c)&&lanes.size()<capacity)lanes.append(c);};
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
    const auto ink=palette().text().color();auto grid=ink;grid.setAlpha(45);
    double scale=dx/(to-from);
    auto xpos=[&](double v){return x0+(v-from)*scale;};
    int yend=height()-fh-5,dy=yend/lanes.size();
    int ticks=qBound(2,dx/92,10);
    for(int j=0;j<=ticks;++j){
        double x=x0+dx*j/double(ticks);
        p.setPen(grid);p.drawLine(QPointF(x,1),QPointF(x,yend));
        p.setPen(ink);p.drawText(QRect(int(x)-45,yend,90,fh+3),j==ticks?Qt::AlignLeft:Qt::AlignCenter,num((from+(to-from)*j/ticks)*1000,5)+(j==ticks?" ms":""));
    }
    p.save();p.setClipRect(x0,0,dx,yend);
    p.fillRect(QRectF(xpos(w.left()),0,(w.right()-w.left())*scale,yend),QColor(20,155,145,18));p.restore();
    for(int i=0;i<lanes.size();++i){
        int c=lanes[i],r=i?ref.col(t.names[c]):ref.col(w.cmp.other->currentText());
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
        QString label=(diff?"Δ ":"")+t.names[c]+"  ["+t.unit(c)+"]"+(overlay?"    ·    "+ref.names[r]:"");
        p.drawText(QRect(margin+4,i*dy+1,dx,fh+2),Qt::AlignLeft,fontMetrics().elidedText(label,Qt::ElideMiddle,dx-8));
        if(t.spikes(c)||t.input(c)){
            p.setPen(QPen(QColor("#dd7951"),1.4));
            for(auto time:t.events(c,from,to))p.drawLine(QPointF(xpos(time),top),QPointF(xpos(time),top+6));
        }
    }
    double x=xpos(w.timeAt());p.setPen(QPen(QColor("#b16eab"),1.4));
    if(x>=x0&&x<width()-8)p.drawLine(QPointF(x,1),QPointF(x,yend));
}
}
