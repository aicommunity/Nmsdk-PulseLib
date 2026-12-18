#include "TrainingPlot.h"
#include <QPainter>
#include <QMouseEvent>
#include <QPainterPath>
#include <cmath>

namespace NMSDK::structural::ui
{
TrainingPlot::TrainingPlot(const QString& name, QWidget* parent) : QWidget(parent)
{
    setObjectName(name);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
}
QColor TrainingPlot::color(int i)
{
    static const char* palette[] = {"#007e82","#d76c18","#426ac0","#9b49aa","#638a19","#bf3455","#54677b"};
    return QColor(palette[i%7]);
}
void TrainingPlot::showLines(std::vector<Line> data, const QString& x, const QString& y)
{
    rows.clear();
    structure = {};
    lines = std::move(data);
    xLabel=x; yLabel=y;
    setAccessibleName(y+" / "+x);
    update();
}
void TrainingPlot::showRaster(const std::vector<SpikePattern>& patterns, double dt)
{
    showLines({},trText("мс","ms"),trText("Вход","Input"));
    rows = patterns;
    step = dt;
    const int fh=fontMetrics().height();
    setMinimumHeight(std::max(96, int(rows.empty()?0:rows.front().seconds.size())*(fh+1)+2*fh+18));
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
    return std::clamp((x-bounds.left())/std::max(1.,bounds.width()),0.,1.)*(xMax-xMin)+xMin;
}
void TrainingPlot::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(),palette().base());
    const auto ink = palette().text().color();
    auto faint = ink; faint.setAlpha(36);
    p.setPen(ink);
    const int fh = fontMetrics().height();
    auto label = [&](const QRectF& r, const QString& text, int align = Qt::AlignCenter) {
        p.drawText(r,align,fontMetrics().elidedText(text,Qt::ElideRight,int(r.width())));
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
        p.drawText(rect().adjusted(12,10,-12,-10), Qt::AlignCenter|Qt::TextWordWrap,
            trText("Выбери паттерн и запусти эксперимент","Select a pattern and start an experiment"));
        return;
    }

    double lo=0, hi=0;
    xMin=1e300; xMax=-1e300;
    if (raster)
    {
        xMin=0; xMax=10;
        for(auto& row:rows) for(double v:row.seconds) xMax=std::max(xMax,1100*v);
    }
    else for(const auto& l:lines) for(const auto& pt:l.points)
    {
        xMin=std::min(xMin,pt.x()); xMax=std::max(xMax,pt.x());
        hi=std::max(hi,pt.y()); lo=std::min(lo,pt.y());
    }
    if(xMax<xMin) return;
    if(xMax==xMin) xMax=xMin+1;
    if(focusPositive && hi>0 && lo<-.1*hi) lo=-.1*hi;
    if(hi==lo) hi=lo+1;
    const int ny=std::clamp((height()-2*fh-20)/std::max(28,fh+6),1,6);
    int left=fontMetrics().horizontalAdvance(trText("Кал.","Cal."))+8;
    if(!raster)for(int i=0;i<=ny;++i)
        left=std::max(left,fontMetrics().horizontalAdvance(num(lo+(hi-lo)*i/ny,4))+8);
    left=std::max(left,fontMetrics().horizontalAdvance(xLabel)+30);
    bounds=QRectF(left,fh+7,width()-left-12,height()-2*fh-18);
    if(bounds.width()<5 || bounds.height()<5 || width()<68)return;
    auto X=[&](double v){ return bounds.left()+bounds.width()*(v-xMin)/(xMax-xMin); };
    auto Y=[&](double v){ return bounds.bottom()-bounds.height()*(v-lo)/(hi-lo); };
    const int nx=std::clamp(int(bounds.width()/82),1,8);
    for(int i=0;i<=nx;++i)
    {
        auto v=xMin+(xMax-xMin)*i/nx;
        p.setPen(faint);
        p.drawLine(QPointF(X(v),bounds.top()),QPointF(X(v),bounds.bottom()));
        p.setPen(ink);
        double tx=std::clamp(X(v)-33,0.,double(width()-67));
        label({tx,bounds.bottom()+5,66,double(fh)},num(v,4));
    }
    p.setPen(ink);
    label({3,2,double(std::max(width()/3,82)),double(fh)},yLabel,Qt::AlignLeft);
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
                const double t=drag==i && !j ? dragTime : rows[j].seconds[i];
                auto c=color(j);
                c.setAlpha(j ? 140 : 255);
                p.setPen(QPen(c,j?1.6:3));
                p.drawLine(QPointF(X(1000*t),y-7),QPointF(X(1000*t),y+7));
            }
        }
        p.setPen(color(0));
        label({bounds.left()+38,2,bounds.width()-38,double(fh)},drag<0 ?
              qs(rows.front().id)+"  "+trText("• перетащи импульс","• drag a spike") :
              num(dragTime*1e3)+" → "+num(std::round(dragTime/step)*step*1e3),Qt::AlignRight);
        return;
    }

    for (int i=0;i<=ny;++i)
    {
        const double v=lo+(hi-lo)*i/ny;
        p.setPen(faint);
        p.drawLine(QPointF(bounds.left(),Y(v)),QPointF(bounds.right(),Y(v)));
        p.setPen(ink);
        label({0,Y(v)-fh*.5,double(left-5),double(fh)},num(v,4),Qt::AlignRight|Qt::AlignVCenter);
    }
    int lx=width()-6;
    for(int i=0;i<int(lines.size());++i)
    {
        const auto& l=lines[i];
        p.setPen(QPen(color(i),1.65,l.dashed?Qt::DashLine:Qt::SolidLine));
        QPolygonF scaled;
        for (const auto& pt:l.points) scaled << QPointF(X(pt.x()),Y(pt.y()));
        p.save(); p.setClipRect(bounds.adjusted(-2,-2,2,2));
        if(scaled.size()==1) p.drawEllipse(scaled.front(),3,3);
        else p.drawPolyline(scaled);
        p.restore();
        int lw=fontMetrics().horizontalAdvance(l.name)+14;
        if(lx-lw>width()/3)
        {
            lx-=lw;
            label({double(lx),1,double(lw),double(fh+2)},l.name);
        }
    }
    if(bounds.contains(cursor))
    {
        p.setPen(QPen(ink,1,Qt::DotLine));
        p.drawLine(QPointF(cursor.x(),bounds.top()),QPointF(cursor.x(),bounds.bottom()));
        label({bounds.left(),bounds.bottom()+fh+4,bounds.width(),double(fh)},num(xValue(cursor.x()),5)+" "+xLabel);
    }
}
void TrainingPlot::mousePressEvent(QMouseEvent* e)
{
    if (!structure.lengths.empty() && selected)
        selected(std::clamp(int((e->y()-32)*int(structure.lengths.size())/(height()-46.)),0,int(structure.lengths.size())-1));
    if (rows.empty() || !bounds.contains(e->pos()) || e->button()!=Qt::LeftButton) return;
    drag=std::min(int(rows.front().seconds.size())-1,int((e->y()-bounds.top())*rows.front().seconds.size()/bounds.height()));
    dragTime=xValue(e->x())*.001;
    update();
}
void TrainingPlot::mouseMoveEvent(QMouseEvent* e)
{
    cursor=e->pos();
    if (drag>=0) dragTime=xValue(e->x())*.001;
    update();
}
void TrainingPlot::mouseReleaseEvent(QMouseEvent*)
{
    const int input=drag;
    drag=-1;
    if(input>=0 && moved) moved(input,dragTime);
    update();
}
}
