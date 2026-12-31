#pragma once
#include "TrainingComparison.h"
#include "IrisPractice.h"
#include <QProcess>
#include "NeuronParametersWidget.h"
#include "TrainingMonitorWidget.h"
#include "../../../../../Rdk/GUI/Qt/UVisualControllerWidget.h"
#include "../../../../../Rdk/GUI/Qt/IComponentControllerWidget.h"
#include "../../../../../Rdk/GUI/Qt/UComponentGuiContext.h"
#include <QElapsedTimer>
#include <QProgressBar>
#include <QTimer>
#include <deque>
#include <optional>

class UGEngineControlWidget;
namespace NMSDK::structural::ui
{
class StructuralTrainingWorkspace : public UVisualControllerWidget, public IComponentControllerWidget
{
    Q_OBJECT
public:
    explicit StructuralTrainingWorkspace(QWidget* parent, RDK::UApplication* app);
    // The accessible name is localized. Persistence requires a stable XML tag.
    std::string GetName() override {return "StructuralTraining";}
    void setComponentContext(const UComponentGuiContext& context) override;
    void refreshFromModel(bool force) override;
    QString componentGuiId() const override;
    QSize sizeHint() const override { return {1100,655}; }
    const std::vector<SavedExperiment>& results() const { return runs; }
    QJsonArray courseEvidence() const;
    void configureStudy(const QJsonObject& card);
    void saveReport(const QString& path);
    void openReport(const QString& path);
    QByteArray suspendForDesign();
    bool rebindIfChanged(const QByteArray& previous);
    void AClearInterface() override;
    bool ready() const {return loaded;}
    bool busy() const {return !queue.empty() || nativeRunning || consoleProcess;}
    bool consoleRunning() const {return consoleProcess!=nullptr;}
    void stopExperiment();
    void savePendingRuns();
    QJsonObject projectSettings() const;
    void restoreProjectSettings(const QJsonObject& settings);
    UComponentGuiContext subject() const {return context;}
signals:
    void relatedExperiment(QString name);
    void archiveSaved(QString file);
    void stateChanged(QString state);
    void experimentFinished(QString name);
private:
    bool event(QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void arrange();
    QGridLayout* headline;
    QWidget* actions=nullptr;
    QWidget* historicalBar=nullptr;
    QList<QPushButton*> commands,historicalCommands;
    QList<int> splitSizes;
    int previousTab=1;
    bool returnStepFocus=false;
    QSplitter* panes;
    QPushButton *more,*datasetButton;
    bool stackedHeader=false;
    int liveRun=-1;
    struct Job
    {
        std::optional<TrainingRequest> training;
        SpikePattern row;
        QString stage;
        double threshold=0;
        bool finish=false;
        double output=0,window=0;
    };
    RDK::UApplication* app;
    UComponentGuiContext context;
    QString project,configs;
    std::unique_ptr<StructuralTrainingSession> session;
    SessionView view;
    std::vector<SavedExperiment> runs;
    std::deque<Job> queue;
    std::vector<PatternResponse> calibration;
    std::optional<double> candidate;
    QComboBox* sweepAxis;
    QLineEdit* sweepFactors;
    double candidateOutput=0,candidateBase=0;
    int candidateRun=-1;
    bool networkCalibration=false, tuneOutput=false;
    void scoreNetwork();
    void showScores(const std::vector<ThresholdScore>& values,double best);
    void activateLiveRun();
    struct TrainingSnapshot {
        std::vector<Job> jobs;
        PatternDataset dataset;
        QByteArray before;
        double step=0;
        QJsonObject conditions;
    } lastTraining;
    bool repeating=false;
    void discardCandidate();
    QString thresholdChange() const;
    QTimer* timer;
    QElapsedTimer uiTime;
    bool started=false,paused=false,stepping=false,loaded=false;
    int stepFrom=0,currentRun=-1;
    QByteArray rollback,nativeInitial;
    PatternDataset rollbackDataset;
    double rollbackStep=0,nativeStep=0;
    int rollbackRun=-1;
    bool nativeRan=false;
    void releaseChannel();
    void undoSnapshot();
    QJsonObject study;
    QTabWidget* archiveSubTabs=nullptr;
    experiments::ExperimentComparisonWidget *comparisonPage=nullptr,*runsComparison=nullptr;
    QCheckBox* allColumns=nullptr;
    QProcess* consoleProcess=nullptr;
    bool consoleStopping=false;
    QWidget *trialTools=nullptr,*sampleTools=nullptr;
    QPushButton *nextStage=nullptr,*nextAnswer=nullptr,*consoleButton=nullptr,*reopen=nullptr,*unlockButton=nullptr;
    QSpinBox *sampleStage,*sampleNumber;
    bool nativeRunning=false;
    int nativeUntil=0;
    double nativeTrainingTime=0;
    TrainingIterationRecord iteration;
    QJsonArray epochBits,consoleStages;
    void setupComparison();
    void updateComparison();
    void startConsole();
    std::function<void()> updateAnswer;
    void historicalControls();
    void startHistorical(int until);
    void tickHistorical();
    void finishHistorical(bool complete);
    QTabWidget* studyTabs=nullptr;
    QWidget* leftPanel=nullptr;
    PatternDatasetWidget* patterns;
    NeuronParametersWidget* params;
    TrainingMonitorWidget* monitor;
    QLabel *title,*statusLabel,*thresholdInfo,*comparison;
    QProgressBar* progress;
    QPushButton *train,*pause,*stopButton,*step,*checkButton,*report,*apply,*restore,*repeat;
    QComboBox *protocol,*criterion;
    QDoubleSpinBox* fpr;
    QTableWidget *scores,*saved;
    QCheckBox* fullTraces;
    void guard(const std::function<void()>& operation);
    void training(int row=-1,int group=-1);
    void verify(bool testSet=false);
    void validatePanel(const PatternDataset&,const SavedExperiment&) const;
    void calibrate();
    void estimate();
    void beginJob();
    void tick();
    void finishJob();
    void controls();
    void setStatus(QString state,QString text);
    void cancel();
    void snapshot();
    void reload();
    bool confirmInputChange(const PatternDataset& previous,size_t width);
    void displayRun(int i);
    void refreshRuns();
    void addRun();
    void completeRun();
    void ensureIdleChannel() const;
    void schedule();
    void describeProtocol();
    void showSteps(bool active);
    int plannedJobs=0,finishedJobs=0;
    double checkWindow=0;
    QString stageProgress;
    IrisPractice irisPractice;
    const SavedExperiment* practiceExperiment() const;
};
void routeTrainingComponents(UGEngineControlWidget&,std::function<void(const UComponentGuiContext&)>);
}
