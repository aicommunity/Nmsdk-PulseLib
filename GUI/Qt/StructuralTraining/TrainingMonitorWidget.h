#pragma once
#include "ClassifierMap.h"
#include <QTreeWidget>
#include <QTabWidget>

namespace NMSDK::structural::ui
{
QTabWidget* createTrainingTabs();

class TrainingMonitorWidget : public QWidget
{
public:
    explicit TrainingMonitorWidget(QWidget* parent=nullptr);
    void updateNavigation();
    void resetRanges();
    void setAcquisition(int number){window=number;}
    void setPresentation(bool value){presenting=value;}
    void showResult(const ExperimentResult& data,const std::vector<Sample>* live=nullptr);
    void showTrace(const std::vector<Sample>& trace,double threshold,
                   const PatternResponse* inputRecord=nullptr,const TrainingConfiguration* settings=nullptr);
    void showNetwork(const SessionView& view,const ExperimentResult* result=nullptr);
    void showResponses(const ExperimentResult& data);
    void status(const QString& text);
    std::function<void(int)> responsePicked;
    std::function<void(int,int)> retrain;
    QTabWidget* tabs;
    QTabWidget *structureSubTabs=nullptr,*recognitionSubTabs=nullptr;
    ClassifierMap* networkMap;
    QComboBox *signalsBox,*decision;
    TrainingPlot *wave,*progress,*structure;
    QTableWidget *history,*responses,*confusion,*details;
private:
    void resizeEvent(QResizeEvent*) override;
    QComboBox* navigation;
    QComboBox *input,*convergence,*prototype;
    QTreeWidget* tree;
    QCheckBox *overlay,*expanded,*detail;
    QLabel *stats,*structureSummary,*responseSummary,*classSummary;
    std::vector<Sample> samples;
    QStringList inputDescriptions;
    std::vector<TrainingIterationRecord> records;
    std::vector<NeuronStructureSnapshot> graphs;
    TrainingPlot* amplitude;
    QComboBox* scale;
    double threshold=0,historyThreshold=0;
    int window=0,processed=0;
    bool presenting=false;
    void draw();
    void showHistory(int row);
    void showGraph(const NeuronStructureSnapshot& graph,const NeuronStructureSnapshot& previous);
    void plotProgress();
    void selectNode();
};
}
