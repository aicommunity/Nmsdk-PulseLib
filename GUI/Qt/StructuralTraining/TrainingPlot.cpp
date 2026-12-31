#include "TrainingPlot.h"
#include <QPainter>
#include <QMouseEvent>
#include <QPainterPath>
#include <cmath>
#include <QHelpEvent>
#include <QToolTip>
#include <QTextBrowser>
#include <QKeyEvent>

namespace NMSDK::structural::ui
{
TrainingPlot::TrainingPlot(const QString& name, QWidget* parent) : QWidget(parent)
{
    setObjectName(name);
    setMouseTracking(true);
    if(name=="waveform" || name.startsWith("convergence")){
        setFocusPolicy(Qt::StrongFocus);
        setContextMenuPolicy(Qt::CustomContextMenu);
        connect(this,&QWidget::customContextMenuRequested,this,[this]{showLegend();});
    }
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
}
QColor TrainingPlot::color(int i)
{
    static const char* palette[] = {"#007e82","#d76c18","#426ac0","#9b49aa","#638a19","#bf3455","#54677b"};
    return QColor(palette[i%7]);
}
void TrainingPlot::showLines(std::vector<Line> data, const QString& x, const QString& y,QString id,int window,int lanes,bool presentation)
{
    rasterLanes=lanes;
    checking=presentation;
    rows.clear();
    structure = {};
    lines = std::move(data);
    xLabel=x; yLabel=y;
    const QString nextKey=id+"|"+y;
    if(nextKey!=key){xZoomed=false;xDragging=false;}
    key=nextKey;
    xMin=1e300;xMax=-1e300;
    extents.clear();
    for(const auto& l:lines){
        RDK::Plot::Extent e;
        e.role=l.role;
        for(auto pt:l.points)if(std::isfinite(pt.x())){
            xMin=std::min(xMin,pt.x());xMax=std::max(xMax,pt.x());e.add(pt.y());
        }
        extents.push_back(e);
    }
    if(xZoomed && (viewXMin>=xMax || viewXMax<=xMin || viewXMax<=viewXMin))xZoomed=false;
    recalculate(window);
    setAccessibleName(y+" / "+x);
    update();
}
void TrainingPlot::scaleMode(int next)
{
    if(mode==next)return;
    mode=next;
    for(auto& state:ranges)state.locked=false;
    if(next==2 && !lines.empty()){
        ranges[key].fixed=range;
        ranges[key].locked=true;
    }
    recalculate(0);update();
}
void TrainingPlot::recalculate(int window)
{
    markers.clear(); captions.clear();plotImage=QPixmap();
    if(lines.empty())return;
    auto& state=ranges[key];
    auto& last=checking?state.lastPresentation:state.lastTraining;
    const bool complete=window>last;
    if(complete)last=window;
    auto full=RDK::Plot::StableRange::fit(extents,false);
    if(full.lo==full.hi)full.hi=1;
    if(rasterLanes>0){
        // A lane exists even if no neuron in it fired. Each trace uses
        // [i, i + 0.8], including the last lane and optional overlays.
        range={0.,double(rasterLanes)};
    }else if(key.startsWith("digital/")){
        // Silence must not reset a pulse scale. Keep room for the first
        // unit pulse, and retain any larger measured extrema for this run.
        range=state.automatic.update(extents,false);
        if(range.hi==1. && range.lo==0.)
            range=RDK::Plot::StableRange::fit({{RDK::Plot::Extent::Primary,0.,1.}},false);
        if(mode==1)range=full;
    }else{
        range=state.automatic.update(extents,complete,yLabel=="U"?1.e-9:0.);
        if(mode==1)range=full;
    }
    if(yLabel=="D" || yLabel=="S")range.hi=std::ceil(range.hi);
    if(focusPositive && mode==0 && range.hi>0 && range.lo<-.1*range.hi)
        range.lo=-.1*range.hi;
    if(mode==2){
        if(!state.locked){state.fixed=range;state.locked=true;}
        range=state.fixed;
    }
    for(int i=0;i<int(lines.size());++i){
        if(extents[i].lo>=range.lo && extents[i].hi<=range.hi) continue;
        int direction=0;
        for(auto pt:lines[i].points){
            int d=(!std::isfinite(pt.x()) || !std::isfinite(pt.y()))?0:pt.y()>range.hi?1:pt.y()<range.lo?-1:0;
            if(d && direction!=d)markers.push_back({i,pt,d>0});
            else if(d && d*pt.y()>d*markers.back().peak.y())markers.back().peak=pt;
            direction=d;
        }
    }
    setAccessibleDescription(trText("F2 — легенда. Выходов за границы • ","F2 for legend. Clipped intervals • ")+QString::number(markers.size()));
}
QString TrainingPlot::describe(int i) const
{
    const auto& l=lines.at(i);
    return l.name+" · "+l.description+" ["+yLabel+"]"+
        (l.dashed?trText(" · первая итерация, пунктир"," · first iteration, dashed"):trText(" · сплошная"," · solid"));
}
QString TrainingPlot::markerText(const Marker& m) const
{
    const auto value=num(m.peak.y(),17);
    return describe(m.line)+(m.top?" ↑ ":" ↓ ")+(yLabel=="U"?"U = "+value:value+" "+yLabel)+
        " · "+num(m.peak.x(),17)+" "+xLabel;
}
QStringList TrainingPlot::readings() const
{
    QStringList values;
    for(int i=0;i<int(lines.size());++i)values<<describe(i);
    for(const auto& m:markers)values<<markerText(m);
    return values;
}
void TrainingPlot::showLegend()
{
    auto* dialog=new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(trText("Сигналы и выходы за границы","Signals and clipped values"));
    dialog->resize(580,310);
    auto* layout=new QVBoxLayout(dialog);
    auto* text=new QTextBrowser;
    layout->addWidget(text);
    for(int i=0;i<int(lines.size());++i)
        text->append("<span style='color:"+color(objectName()=="convergenceAmplitude"?1:i).name()+"'>■</span> "+describe(i).toHtmlEscaped());
    for(const auto& m:markers)text->append(markerText(m).toHtmlEscaped());
    if(lines.empty())text->setPlainText(emptyText);
    text->moveCursor(QTextCursor::Start);
    dialog->show();
}
bool TrainingPlot::event(QEvent* e)
{
    if(e->type()==QEvent::PaletteChange || e->type()==QEvent::FontChange ||
       e->type()==QEvent::StyleChange || e->type()==QEvent::Resize)plotImage=QPixmap();
    if(e->type()==QEvent::Leave || e->type()==QEvent::FocusOut){cursor=QPoint(-1,-1);xDragging=false;update();}
    if(e->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key()==Qt::Key_F2 && !lines.empty()){
        showLegend();return true;
    }
    if(e->type()==QEvent::ToolTip && !lines.empty()){
        auto* ev=static_cast<QHelpEvent*>(e);
        QStringList tips;
        for(auto& c:captions)if(c.first.contains(ev->pos()))tips<<describe(c.second);
        const double vxMin=activeXMin(),vxMax=activeXMax();
        for(auto& m:markers){
            if(m.peak.x()<vxMin || m.peak.x()>vxMax)continue;
            const auto x=bounds.left()+bounds.width()*(m.peak.x()-vxMin)/(vxMax==vxMin?1.:vxMax-vxMin);
            if(std::abs(x-ev->pos().x())<9 && std::abs((m.top?bounds.top():bounds.bottom())-ev->pos().y())<12)
                tips<<markerText(m);
        }
        if(tips.isEmpty() && ev->pos().y()<bounds.top())tips=readings();
        if(tips.isEmpty() && bounds.contains(ev->pos())){
            const double xv=xValue(ev->pos().x());
            tips<<num(xv,6)+" "+xLabel;
            tips<<sampleAt(xv,8);
            if(xZoomed)tips<<trText("Двойной щелчок — сбросить масштаб X","Double-click — reset X zoom");
        }
        if(!tips.isEmpty()){
            QToolTip::showText(ev->globalPos(),tips.mid(0,10).join("\n")+trText("\nF2 — все сигналы","\nF2 — all signals"),this);
            return true;
        }
    }
    return QWidget::event(e);
}
void TrainingPlot::showRaster(const std::vector<SpikePattern>& patterns, double dt)
{
    showLines({},trText("мс","ms"),trText("Вход","Input"));
    rows = patterns; pending=false;drag=-1;
    xMin=0;xMax=10;
    for(const auto& row:rows)for(double v:row.seconds)xMax=std::max(xMax,1100*v);
    step = dt;
    const int fh=fontMetrics().height();
    setMinimumHeight(std::max(84, int(rows.empty()?0:rows.front().seconds.size())*(fh+1)+2*fh+10));
    update();
}
void TrainingPlot::showStructure(const NeuronStructureSnapshot& graph, const NeuronStructureSnapshot& prior)
{
    showLines({},{},trText("Дендриты и синапсы","Dendrites and synapses"));
    structure = graph; before = prior;
    setMinimumHeight(std::max(150,int(graph.lengths.size())*28+46));
    update();
}
double TrainingPlot::xValue(int x) const
{
    const double lo=activeXMin(),hi=activeXMax();
    return std::clamp((x-bounds.left())/std::max(1.,bounds.width()),0.,1.)*(hi-lo)+lo;
}
QStringList TrainingPlot::sampleAt(double x, int limit) const
{
    QStringList out;
    if(rasterLanes>0)return out;
    for(const auto& l:lines){
        if(out.size()>=limit)break;
        if(l.points.isEmpty())continue;
        int best=-1;double dist=1e300;
        for(int i=0;i<l.points.size();++i){
            const auto& pt=l.points[i];
            if(!std::isfinite(pt.x()) || !std::isfinite(pt.y()))continue;
            const double d=std::abs(pt.x()-x);
            if(d<dist){dist=d;best=i;}
        }
        if(best>=0){
            double y=l.points[best].y();
            // Linearly interpolate between adjacent samples when bracketing x.
            if(best+1<l.points.size() && l.points[best].x()<=x && l.points[best+1].x()>x &&
               std::isfinite(l.points[best+1].y())){
                const double t=(x-l.points[best].x())/(l.points[best+1].x()-l.points[best].x());
                y+=t*(l.points[best+1].y()-y);
            }else if(best>0 && l.points[best-1].x()<x && l.points[best].x()>=x &&
                     std::isfinite(l.points[best-1].y())){
                const double t=(x-l.points[best-1].x())/(l.points[best].x()-l.points[best-1].x());
                y=l.points[best-1].y()+t*(y-l.points[best-1].y());
            }
            out<<(l.name+": "+num(y,5)+(yLabel.isEmpty()?"":" "+yLabel));
        }
    }
    return out;
}
void TrainingPlot::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    if(lines.empty()){paintData(p);return;}
    // Cursor motion should only composite a cached image and the cursor.
    // Allocate at device resolution, including fractional screen scales.
    const auto ratio=devicePixelRatioF();
    const QSize pixels(int(std::ceil(width()*ratio)),int(std::ceil(height()*ratio)));
    if(plotImage.size()!=pixels || plotImage.devicePixelRatioF()!=ratio){
        plotImage=QPixmap(pixels);
        plotImage.setDevicePixelRatio(ratio);
        plotImage.fill(palette().base().color());
        QPainter imagePainter(&plotImage);
        imagePainter.setFont(font());
        paintData(imagePainter);
    }
    p.drawPixmap(0,0,plotImage);
    if(xDragging && std::abs(zoomEndX-zoomStartX)>=4){
        const double x0=std::clamp(double(std::min(zoomStartX,zoomEndX)),bounds.left(),bounds.right());
        const double x1=std::clamp(double(std::max(zoomStartX,zoomEndX)),bounds.left(),bounds.right());
        QColor sel=palette().highlight().color();sel.setAlpha(42);
        p.fillRect(QRectF(x0,bounds.top(),x1-x0,bounds.height()),sel);
        p.setPen(QPen(palette().highlight().color(),1));
        p.drawRect(QRectF(x0,bounds.top(),x1-x0,bounds.height()));
    }
    if(xZoomed){
        const QString badge=trText("× масштаб X (2× клик — сброс)","X zoom (double-click to reset)");
        const double bw=fontMetrics().horizontalAdvance(badge)+12;
        const double bh=fontMetrics().height()+2;
        QRectF pill(bounds.right()-bw-4,bounds.top()+3,bw,bh);
        QColor bg=palette().alternateBase().color();bg.setAlpha(215);
        p.fillRect(pill,bg);p.setPen(palette().mid().color());p.drawRect(pill);
        p.setPen(palette().text().color());p.drawText(pill,Qt::AlignCenter,badge);
    }
    if(bounds.contains(cursor)){
        p.setPen(QPen(palette().text().color(),1,Qt::DotLine));
        p.drawLine(QPointF(cursor.x(),bounds.top()),QPointF(cursor.x(),bounds.bottom()));
        const double xv=xValue(cursor.x());
        const QString value=num(xv,6)+" "+xLabel;
        const double w=fontMetrics().horizontalAdvance(value)+12;
        QRectF tip(std::clamp(cursor.x()-w/2,0.,std::max(0.,width()-w)),
                   bounds.bottom()+2,w,fontMetrics().height()+2);
        p.fillRect(tip,palette().base());p.drawText(tip,Qt::AlignCenter,value);
        const auto vals=sampleAt(xv,3);
        if(!vals.isEmpty() && bounds.height()>fontMetrics().height()*3){
            const QString readout=vals.join("   ·   ");
            const double rw=std::min(bounds.width()-8,double(fontMetrics().horizontalAdvance(readout)+12));
            const double rh=fontMetrics().height()+2;
            const double rx=(cursor.x()<bounds.center().x())?bounds.right()-rw-4:bounds.left()+4;
            const double ry=bounds.top()+(xZoomed?rh+6:3);
            QRectF box(rx,ry,rw,rh);
            QColor bg=palette().base().color();bg.setAlpha(220);
            p.fillRect(box,bg);p.setPen(palette().mid().color());p.drawRect(box);
            p.setPen(palette().text().color());
            p.drawText(box.adjusted(4,0,-4,0),Qt::AlignVCenter|Qt::AlignLeft,
                       fontMetrics().elidedText(readout,Qt::ElideRight,int(rw-8)));
        }
    }
}
void TrainingPlot::paintData(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(),palette().base());
    const auto ink = palette().text().color();
    auto faint = ink; faint.setAlpha(36);
    p.setPen(ink);
    const bool metric=!lines.empty() && xLabel=="№" && lines.size()==1 && lines.front().name.startsWith("Δ");
    auto font=p.font();
    if(metric && height()<110){
        font.setPixelSize(std::clamp(height()/5,11,15));
        p.setFont(font);
    }
    const int fh = p.fontMetrics().height();
    auto label = [&](const QRectF& r, const QString& text, int align = Qt::AlignCenter) {
        p.drawText(r,align,p.fontMetrics().elidedText(text,Qt::ElideRight,int(r.width())));
    };
    if (!structure.lengths.empty())
    {
        const int n = int(structure.lengths.size());
        const int longest = std::max(1,*std::max_element(structure.lengths.begin(),structure.lengths.end()));
        const double soma = width()-36;
        p.setPen(QPen(color(0),3));
        p.drawLine(QPointF(soma,31),QPointF(soma,height()-16));
        p.setPen(ink);
        label({6,2,double(width()-10),double(fh)},trText("Вход      Синапсы           Сегменты дендрита","Input      Synapses           Dendrite segments"),Qt::AlignLeft);
        for (int i=0; i<n; ++i)
        {
            const int d=structure.lengths[i], s=structure.synapses[i];
            const bool changed = int(before.lengths.size())>i && (before.lengths[i]!=d || before.synapses[i]!=s);
            const double y=32+(height()-46.)*(i+.5)/n;
            const double dx=(width()-158.)/longest;
            p.setPen(ink);
            label({2,y-12,44,24}, i==n-1 ? trText("Кал.","Cal.") : QString::number(i+1));
            const double start = soma-d*dx;
            p.setPen(QPen(changed ? color(1) : color(0),1.6));
            p.drawLine(QPointF(47,y),QPointF(soma,y));
            p.setBrush(palette().base());
            for(int j=0;j<d;++j)
                p.drawRoundedRect(QRectF(start+j*dx+1,y-6,std::max(.5,dx-3),12),2,2);
            p.setBrush(changed ? color(1) : color(0));
            p.drawEllipse(QPointF(start-6,y),4,4);
            p.drawEllipse(QPointF(soma,y),6,6);
            p.fillRect(QRectF(49,y-10,46,20),palette().base());
            label({49,y-12,46,24},QString::fromUtf8("×")+QString::number(s));
            label({soma+7,y-12,29,24},QString::number(d));
        }
        return;
    }
    const bool raster=!rows.empty() && !rows.front().seconds.empty();
    if (!raster && lines.empty())
    {
        p.setPen(palette().placeholderText().color());
        if(objectName()=="convergenceAmplitude")return;
        p.drawText(rect().adjusted(12,10,-12,-10), Qt::AlignCenter|Qt::TextWordWrap,
            emptyText.isEmpty()?trText("Выбери паттерн и запусти эксперимент","Select a pattern and start an experiment"):emptyText);
        return;
    }

    const double lo=range.lo, hi=range.hi;
    const double vxMin=activeXMin(),vxMax=activeXMax();
    if(vxMax<vxMin)return;
    const bool integers=xLabel=="№";
    int ny=std::clamp((height()-2*fh-20)/std::max(28,fh+6),1,6);
    if(yLabel=="D" || yLabel=="S"){
        ny=std::min(ny,std::max(1,int(hi)));
        while(ny>1 && int(hi)%ny)--ny;
    }
    int left=raster?fontMetrics().horizontalAdvance(trText("Кал.","Cal."))+8:
        fontMetrics().horizontalAdvance("-8.888e+08")+8;
    left=std::max(left,fontMetrics().horizontalAdvance(xLabel)+30);
    const int metricWidth=metric?p.fontMetrics().horizontalAdvance(trText("Δt, мс","Δt, ms"))+12:0;
    if(metric){
        left=metricWidth+p.fontMetrics().horizontalAdvance("-8.88e+08")+8;
        bounds=QRectF(left,fh/2+2,width()-left-18,height()-2*fh-6);
        ny=std::clamp(int(bounds.height()/(fh+3)),1,6);
    }else bounds=QRectF(left,fh+7,width()-left-12,height()-2*fh-18);
    if(bounds.width()<5 || bounds.height()<5 || width()<68)return;
    auto X=[&](double v){return bounds.left()+bounds.width()*(v-vxMin)/(vxMax==vxMin?1.:vxMax-vxMin);};
    auto Y=[&](double v){return bounds.bottom()-bounds.height()*(v-lo)/(hi-lo);};
    const int nx=std::clamp(int(bounds.width()/82),1,8);
    const double span=vxMax-vxMin;
    if(span>0){
        const double raw=span/nx;
        const double mag=std::pow(10.,std::floor(std::log10(raw)));
        const double norm=raw/mag;
        double stepX=(norm<=1.?1.:norm<=2.?2.:norm<=2.5?2.5:norm<=5.?5.:10.)*mag;
        if(integers)stepX=std::max(1.,std::ceil(stepX));
        const double first=std::ceil((vxMin-1e-12*span)/stepX)*stepX;
        double previous=-1e300;
        auto drawTick=[&](double v){
            if(std::abs(v)<1e-12*stepX)v=0.;
            if(integers)v=std::round(v);
            if(v<vxMin-1e-9*span || v>vxMax+1e-9*span || std::abs(v-previous)<1e-9*stepX)return;
            previous=v;
            p.setPen(faint);
            p.drawLine(QPointF(X(v),bounds.top()),QPointF(X(v),bounds.bottom()));
            p.setPen(ink);
            double tx=std::clamp(X(v)-33,0.,double(width()-67));
            label({tx,bounds.bottom()+5,66,double(fh)},num(v,4));
        };
        for(double v=first;v<=vxMax+1e-9*span;v+=stepX)drawTick(v);
        if(previous<vxMin)drawTick(vxMin);
    }else{
        p.setPen(faint);p.drawLine(QPointF(X(vxMin),bounds.top()),QPointF(X(vxMin),bounds.bottom()));
        p.setPen(ink);label({std::clamp(X(vxMin)-33,0.,double(width()-67)),bounds.bottom()+5,66,double(fh)},num(vxMin,4));
    }
    p.setPen(ink);
    if(metric){
        QRectF box(3,0,metricWidth-4,bounds.bottom());
        p.setPen(color(objectName()=="convergenceAmplitude"?1:0));
        label(box,lines.front().name,Qt::AlignLeft|Qt::AlignVCenter);
        p.setPen(ink);
    }else label({3,2,double(std::max(width()/3,82)),double(fh)},yLabel,Qt::AlignLeft);
    label({4,bounds.bottom()+4,38,double(fh)},xLabel);
    if(raster)
    {
        const int n=int(rows.front().seconds.size());
        for(int i=0;i<n;++i)
        {
            double y=bounds.top()+bounds.height()*(i+.5)/n;
            p.setPen(faint);
            p.drawLine(QPointF(bounds.left(),y),QPointF(bounds.right(),y));
            p.setPen(ink);
            label({0,y-fh*.5,double(left-4),double(fh)},i==n-1?trText("Кал.","Cal."):QString::number(i+1));
            for(int j=int(rows.size())-1;j>=0;--j)
            {
                if (i>=int(rows[j].seconds.size())) continue;
                const double t=drag==i && j==activeRow ? dragTime : rows[j].seconds[i];
                auto c=color(j);
                c.setAlpha(j!=activeRow ? 140 : 255);
                p.setPen(QPen(c,j!=activeRow?1.6:3));
                if(i==activeInput && j==activeRow)
                    p.drawEllipse(QPointF(X(1000*t),y),5,5);
                p.drawLine(QPointF(X(1000*t),y-7),QPointF(X(1000*t),y+7));
            }
        }
        p.setPen(color(0));
        label({bounds.left()+38,2,bounds.width()-38,double(fh)},drag<0 ?
              "ID "+qs(rows.at(std::clamp(activeRow,0,int(rows.size())-1)).id)+" · "+
              (activeInput==n-1?trText("Кал.","Cal."):trText("Вход ","Input ")+QString::number(activeInput+1))+
              " · "+num(rows.at(std::clamp(activeRow,0,int(rows.size())-1)).seconds.at(std::clamp(activeInput,0,n-1))*1000,9)+" "+xLabel :
              num(dragTime*1e3)+" → "+num(std::round(dragTime/step)*step*1e3),Qt::AlignRight);
        return;
    }

    for (int i=0;i<=ny;++i)
    {
        const double v=lo+(hi-lo)*i/ny;
        p.setPen(faint);
        p.drawLine(QPointF(bounds.left(),Y(v)),QPointF(bounds.right(),Y(v)));
        p.setPen(ink);
        label({double(metricWidth),Y(v)-fh*.5,double(left-metricWidth-5),double(fh)},num(v,4),Qt::AlignRight|Qt::AlignVCenter);
    }
    captions.clear();
    if(metric)captions.append(qMakePair(QRectF(0,0,metricWidth,bounds.bottom()),0));
    int lx=width()-6;
    for(int i=0;i<int(lines.size());++i)
    {
        const auto& l=lines[i];
        p.setPen(QPen(color(objectName()=="convergenceAmplitude"?1:i),1.65,l.dashed?Qt::DashLine:Qt::SolidLine));
        QPolygonF scaled;
        scaled.reserve(l.points.size());
        auto flush=[&]{
            if(scaled.size()==1)p.drawEllipse(scaled.front(),3,3);
            else if(!scaled.isEmpty())p.drawPolyline(scaled);
            scaled.clear();
        };
        p.save(); p.setClipRect(bounds.adjusted(-2,-2,2,2));
        for(const auto& pt:l.points){
            if(std::isfinite(pt.x()) && std::isfinite(pt.y()))scaled<<QPointF(X(pt.x()),Y(pt.y()));
            else flush();
        }
        flush();
        p.restore();
        if(metric)continue;
        int lw=fontMetrics().horizontalAdvance(l.name)+14;
        if(lx-lw>width()/3)
        {
            lx-=lw;
            QRectF box(double(lx),1,double(lw),double(fh+2));
            captions.append(qMakePair(box,i));
            label(box,l.name);
        }else if(lx>width()/3){
            label({double(width()/3),0,double(lx-width()/3),double(fh+2)},"…");
            lx=0;
        }
    }
    for(const auto& m:markers){
        if(m.peak.x()<vxMin || m.peak.x()>vxMax)continue;
        double x=X(m.peak.x()),y=m.top?bounds.top():bounds.bottom(),h=m.top?8:-8;
        p.setBrush(color(objectName()=="convergenceAmplitude"?1:m.line));p.setPen(ink);
        p.drawPolygon(QPolygonF()<<QPointF(x,y)<<QPointF(x-5,y+h)<<QPointF(x+5,y+h));
    }

}
void TrainingPlot::mousePressEvent(QMouseEvent* e)
{
    if (!structure.lengths.empty() && selected)
        selected(std::clamp(int((e->y()-32)*int(structure.lengths.size())/(height()-46.)),0,int(structure.lengths.size())-1));
    if (!lines.empty() && bounds.contains(e->pos()) && e->button()==Qt::LeftButton){
        xDragging=true;zoomStartX=zoomEndX=e->x();
        return;
    }
    if (rows.empty() || rows.front().seconds.empty() || !bounds.contains(e->pos()) || e->button()!=Qt::LeftButton) return;
    const int count=int(rows.front().seconds.size());
    const int input=std::clamp(int((e->y()-bounds.top())*count/bounds.height()),0,count-1);
    QList<int> hits;
    for(int row=0; row<int(rows.size()); ++row)
        if(std::abs(spikePoint(row,input).x()-e->x())<=6) hits.append(row);
    if(hits.isEmpty())return;
    int row=hits.first();
    if(hits.size()>1){
        QMenu menu(this);
        for(int index:hits){
            auto* action=menu.addAction(qs(rows[index].id)+" · "+num(rows[index].seconds[input]*1000,12)+" "+xLabel);
            action->setProperty("helpTopic","training-data.html#spikes");
            action->setData(index);
        }
        auto action=menu.exec(mapToGlobal(e->pos()));
        if(!action)return;
        row=action->data().toInt();
    }
    highlight(row,input);
    if(picked)picked(row,input);
    pressed=e->pos();pending=hits.size()==1;
}
QPoint TrainingPlot::spikePoint(int row,int input) const
{
    const auto& times=rows.at(row).seconds;
    return QPointF(bounds.left()+bounds.width()*1000*times.at(input)/xMax,
                   bounds.top()+bounds.height()*(input+.5)/times.size()).toPoint();
}
void TrainingPlot::mouseMoveEvent(QMouseEvent* e)
{
    cursor=e->pos();
    if(xDragging && (e->buttons()&Qt::LeftButton)){
        zoomEndX=e->x();
        update();
        return;
    }
    if(pending && (e->buttons()&Qt::LeftButton) &&
       (cursor-pressed).manhattanLength()>=QApplication::startDragDistance())drag=activeInput;
    if(drag>=0)dragTime=xValue(e->x())*.001;
    update();
}
void TrainingPlot::mouseReleaseEvent(QMouseEvent* e)
{
    if(e->button()!=Qt::LeftButton)return;
    if(xDragging){
        xDragging=false;
        if(std::abs(zoomEndX-zoomStartX)>=10 && xMax>xMin){
            const double a=xValue(std::min(zoomStartX,zoomEndX));
            const double b=xValue(std::max(zoomStartX,zoomEndX));
            if(b>a){viewXMin=a;viewXMax=b;xZoomed=true;plotImage=QPixmap();}
        }
        update();
        return;
    }
    const int input=drag;
    drag=-1;pending=false;
    if(input>=0 && moved)moved(input,xValue(e->x())*.001);
    update();
}
void TrainingPlot::mouseDoubleClickEvent(QMouseEvent* e)
{
    if(e->button()==Qt::LeftButton && !lines.empty() && xZoomed){
        xZoomed=false;xDragging=false;plotImage=QPixmap();update();
        e->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}
}
