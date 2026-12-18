#pragma once
#include "LabModel.h"
#include "UModernDiagramDocumentView.h"

namespace NMSDK::lab {
class NeuronLabWorkspace;
class NeuronMonitorWidget;

class DiagramReadout final : public QLabel {
public:
    void display(QString full,QString value,QString action);
protected:
    void resizeEvent(QResizeEvent*) override;
private:
    QString value,action;
    void fitText();
};

void placeNewComponent(Project&,const QString& path,const QString& source);
class NeuronLabDiagram final : public QWidget {
public:
    explicit NeuronLabDiagram(NeuronLabWorkspace&);
    NeuronLabWorkspace& w;
    UModernDiagramDocumentView* canvas;
    NeuronMonitorWidget* sections;
    QComboBox *path,*find;
    QToolButton *detach,*withPlot,*up,*scale,*layout;
    DiagramReadout* reading;
    QStackedWidget* stack;
    QDialog* floating;
    QAction *pin,*undoMove,*redoMove,*actual;
    QString level;
    QDomDocument assembled;
    QSet<QString> pinned;
    struct Step{QString scope;UDiagramPositions before,after;};
    QVector<Step> undo,redo;
    UDiagramPositions baseline;
    QJsonObject cameras;
    QMap<QString,int> channels;
    bool awaitingFit=true;
    void reset();
    void rebuild();
    void select(QString key,bool reveal=false);
    void open(QString key);
    void goUp();
    void visit(QString scope,bool remember=true);
    void readout(bool force=false);
    void bind();
    void setAssembled(QDomDocument);
    void edit(const UDiagramPositions&);
    void history(bool forward);
    void arrange(bool collisionsOnly);
    void togglePin();
    void popout(bool);
    void rememberView();
    QJsonObject state();
    void restore(const QJsonObject&);
    void showEvent(QShowEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    QString report();
private:
    UDiagramDocument document;
    QSet<QString> containers;
    void refresh();
    void search();
    void updateActions();
    void writePositions(const UDiagramPositions&);
    void scheduleView();
    bool hasSections(const QString&)const;
};
}
