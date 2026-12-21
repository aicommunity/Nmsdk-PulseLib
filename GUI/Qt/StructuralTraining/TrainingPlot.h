#pragma once
#include "TrainingUi.h"
#include <QPolygonF>
#include <QMap>
#include "../../../../../Rdk/GUI/Qt/Plot/StableRange.h"

namespace NMSDK::structural::ui
{
class TrainingPlot : public QWidget
{
public:
    struct Line {
        QString name;
        QPolygonF points;
        bool dashed = false;
        QString description;
        RDK::Plot::Extent::Role role=RDK::Plot::Extent::Primary;
    };
    void resetRanges(){ranges.clear();xZoomed=false;xDragging=false;plotImage=QPixmap();}
    void scaleMode(int mode);
    void showLegend();
    QString emptyText;
    double yLow() const { return range.lo; }
    double yHigh() const { return range.hi; }
    QStringList readings() const;
    explicit TrainingPlot(const QString& name, QWidget* parent = nullptr);
    void showLines(std::vector<Line> lines, const QString& x, const QString& y,QString key={},int window=0,
                   int lanes=0,bool presentation=false);
    void showRaster(const std::vector<SpikePattern>& patterns, double step);
    void showStructure(const NeuronStructureSnapshot& graph, const NeuronStructureSnapshot& prior);
    std::function<void(int,double)> moved;
    std::function<void(int,int)> picked;
    void highlight(int row,int input){ activeRow=row;activeInput=input;update(); }
    QPoint spikePoint(int row,int input) const;
    std::function<void(int)> selected;
    int seriesCount() const { return int(lines.size()); }
    bool focusPositive=false;
    static QColor color(int i);
protected:
    bool event(QEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    QSize minimumSizeHint() const override { return {155,objectName().startsWith("convergence")?68:116}; }
private:
    struct State {
        RDK::Plot::StableRange automatic;
        RDK::Plot::Range fixed;
        bool locked=false;
        int lastTraining=0,lastPresentation=0;
    };
    QMap<QString,State> ranges;
    RDK::Plot::Range range;
    std::vector<RDK::Plot::Extent> extents;
    struct Marker { int line; QPointF peak; bool top; };
    std::vector<Marker> markers;
    QVector<QPair<QRectF,int>> captions;
    QString key;
    QPixmap plotImage;
    void paintData(QPainter& painter);
    int mode=0,rasterLanes=0;
    bool checking=false;
    QString describe(int i) const;
    QString markerText(const Marker&) const;
    void recalculate(int window);
    std::vector<Line> lines;
    std::vector<SpikePattern> rows;
    NeuronStructureSnapshot structure, before;
    QRectF bounds;
    QString xLabel, yLabel;
    double xMax = 1, xMin = 0, step = 0;
    bool xZoomed = false, xDragging = false;
    double viewXMin = 0, viewXMax = 1;
    int zoomStartX = -1, zoomEndX = -1;
    int drag = -1, activeRow=0, activeInput=0;
    QPoint pressed;
    bool pending=false;
    double dragTime = 0;
    QPoint cursor{-1,-1};
    double activeXMin() const { return xZoomed ? std::max(xMin,viewXMin) : xMin; }
    double activeXMax() const { return xZoomed ? std::min(xMax,viewXMax) : xMax; }
    double xValue(int x) const;
    QStringList sampleAt(double x, int limit = 4) const;
};
}
