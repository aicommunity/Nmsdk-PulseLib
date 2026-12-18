#pragma once
#include "TrainingUi.h"
#include <QPolygonF>

namespace NMSDK::structural::ui
{
class TrainingPlot : public QWidget
{
public:
    struct Line { QString name; QPolygonF points; bool dashed = false; };
    explicit TrainingPlot(const QString& name, QWidget* parent = nullptr);
    void showLines(std::vector<Line> lines, const QString& x, const QString& y);
    void showRaster(const std::vector<SpikePattern>& patterns, double step);
    void showStructure(const NeuronStructureSnapshot& graph, const NeuronStructureSnapshot& prior);
    std::function<void(int,double)> moved;
    std::function<void(int)> selected;
    int seriesCount() const { return int(lines.size()); }
    bool focusPositive=false;
    static QColor color(int i);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    QSize minimumSizeHint() const override { return {155,116}; }
private:
    std::vector<Line> lines;
    std::vector<SpikePattern> rows;
    NeuronStructureSnapshot structure, before;
    QRectF bounds;
    QString xLabel, yLabel;
    double xMax = 1, xMin = 0, step = 0;
    int drag = -1;
    double dragTime = 0;
    QPoint cursor{-1,-1};
    double xValue(int x) const;
};
}
