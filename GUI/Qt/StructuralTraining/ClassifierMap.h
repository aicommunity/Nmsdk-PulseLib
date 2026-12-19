#pragma once
#include "TrainingPlot.h"
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>

namespace NMSDK::structural::ui
{
// One row per class. Solid lines lead to the OR cell. Dashed lines show
// inhibition from the selected output only, so large networks stay legible.
class ClassifierMap final : public QWidget
{
public:
    ClassifierMap()
    {
        setObjectName("classifierMap");
        setAccessibleName(trText("Схема классификатора","Classifier graph"));
        setMouseTracking(true);
    }
    void setNetwork(QStringList labels,QStringList names,std::vector<int> groups,bool multi,int inhibitory)
    {
        classes=std::move(labels);
        prototypes=std::move(names);
        counts=std::move(groups);
        hasOr=multi;
        lateral=inhibitory>0;
        focus=0;
        responding.clear();
        winners.clear();
        int maxCount=counts.empty()?1:*std::max_element(counts.begin(),counts.end());
        setMinimumSize(320+maxCount*68,80+int(counts.size())*82);
        update();
    }
    void showResponse(const PatternResponse& response)
    {
        responding.clear();
        for(const auto& row:response.prototypes) responding.push_back(!row.rises.empty());
        winners=response.decision();
        update();
    }
    std::function<void(int,int)> selected;
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(),palette().base());
        auto ink=palette().text().color();
        auto accent=TrainingPlot::color(0);
        auto muted=ink; muted.setAlpha(92);
        p.setPen(ink);
        p.drawText(14,24,trText("Класс","Class"));
        p.drawText(100,24,trText("Прототипы","Prototypes"));
        p.drawText(width()-174,24,hasOr?trText("ИЛИ","OR"):trText("Выход","Output"));
        nodes.clear();
        int k=0;
        int x=width()-142;
        auto y=[](int i){return 73+82*i;};
        if(lateral && focus<int(counts.size()))
        {
            for(int i=0;i<int(counts.size());++i)
            {
                if(i==focus) continue;
                p.setPen(QPen(TrainingPlot::color(1),1.6,Qt::DashLine));
                QPainterPath edge(QPointF(x+29,y(focus)));
                edge.cubicTo(x+115,y(focus),x+115,y(i),x+32,y(i));
                p.drawPath(edge);
                p.setPen(QPen(TrainingPlot::color(1),3));
                p.drawLine(x+32,y(i)-6,x+32,y(i)+6);
            }
        }
        for(int i=0;i<int(counts.size());++i)
        {
            int cy=y(i);
            p.setPen(ink);
            p.drawText(QRect(12,cy-16,84,32),Qt::AlignVCenter,fontMetrics().elidedText(classes.value(i),Qt::ElideRight,80));
            p.setPen(QPen(muted,1.3));
            p.drawLine(130,cy+23,x-52,cy+23);
            p.drawLine(x-52,cy+23,x-30,cy);
            for(int j=0;j<counts[i];++j,++k)
            {
                int cx=130+j*68;
                QRect box(cx-30,cy-23,60,30);
                nodes.push_back({box,k,i});
                bool active=k<int(responding.size()) && responding[k];
                p.setPen(QPen(accent,1.5));
                p.drawLine(cx,cy+7,cx,cy+23);
                p.setBrush(active?accent:palette().base().color());
                p.drawRoundedRect(box,6,6);
                p.setPen(active?QColor(Qt::white):ink);
                p.drawText(box,Qt::AlignCenter,fontMetrics().elidedText(prototypes.value(k),Qt::ElideRight,55));
            }
            QRect box(x-29,cy-19,58,38);
            nodes.push_back({box,-1,i});
            auto win=std::find(winners.begin(),winners.end(),i)!=winners.end();
            p.setBrush(win?accent:palette().base().color());
            p.setPen(QPen(i==focus?TrainingPlot::color(1):accent,i==focus?2.5:1.6));
            p.drawEllipse(box);
            p.setPen(win?QColor(Qt::white):ink);
            p.drawText(box,Qt::AlignCenter,hasOr?"≥ 1":QString::number(i+1));
        }
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        for(const auto& node:nodes)
            if(node.rect.contains(e->pos()))
            {
                focus=node.group;
                update();
                if(selected && node.index>=0) selected(node.index,node.group);
                return;
            }
    }
private:
    struct Node {QRect rect;int index,group;};
    std::vector<Node> nodes;
    QStringList classes,prototypes;
    std::vector<int> counts,winners;
    std::vector<bool> responding;
    int focus=0;
    bool hasOr=false,lateral=false;
};
}
