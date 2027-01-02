#pragma once
#include "StructuralTrainingWorkspace.h"
#include "TrainingCatalog.h"
#include "../../../../../Rdk/GUI/Qt/Scenario.h"
#include <QStackedWidget>
#include <QSettings>
#include <QApplication>
#include <cstdint>
#include <QListWidget>

namespace NMSDK::structural::ui {
QString copyTrainingProject(RDK::UApplication*,const QString& source,const QString& key);
QString copyTrainingTemplate(RDK::UApplication*,const QString& key);
QString trainingConfigPath(RDK::UApplication*);
scenarios::ScenarioDescriptor trainingScenario();
class StructuralTrainingMainWindow final : public QMainWindow,public scenarios::IScenario,public experiments::IExperimentLauncher {
public:
    explicit StructuralTrainingMainWindow(RDK::UApplication&);
    QMainWindow* mainWindow() override {return this;}
    bool activate(const scenarios::ScenarioContext&) override;
    void suspend() override;
    bool canExit() override;
    void openExperiment(const QString& directory);
    QJsonArray courseEvidence() const {
        if(!work || stack->currentWidget()!=work || !work->isVisible() || !sameOpening())return {};
        return work->courseEvidence();
    }
protected:
    void closeEvent(QCloseEvent*) override;
private:
    RDK::UApplication& app;
    scenarios::ScenarioContext context;
    QSettings settings{qApp->property("uiTestIni").toString().isEmpty()?QSettings::NativeFormat:QSettings::IniFormat,
                       QSettings::UserScope,"NeuroModeler",QCoreApplication::applicationName()};
    QStackedWidget* stack;
    experiments::ExperimentHomeWidget* home;
    TrainingCatalog library;
    QSettings browserSettings{settings.format(),QSettings::UserScope,"NeuroModeler",
                              QCoreApplication::applicationName()+"/StructuralTraining"};
    void launch(const QJsonObject&,QString,QString) override;
    void openStudy(QString path) override {
        if(QFileInfo(path).fileName()=="experiment.json")openExperiment(QFileInfo(path).absolutePath());
        else load(path);
    }
    QListWidget* recent;
    QPushButton* resume;
    StructuralTrainingWorkspace* work=nullptr;
    QByteArray suspended,archiveRetry;
    QString currentFile;
    std::uint64_t currentOpening=0;
    bool sameOpening() const;
    bool dirty=false,first=true;
    void run(std::function<void()>);
    void landing();
    void wizard(QString);
    void load(QString file,QString archive={},bool confirmed=false);
    void attach(UComponentGuiContext requested={});
    void remember(QString);
    bool confirm();
    void save();
    void clear();
};
}
