#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include "../../../../../Rdk/GUI/Qt/Scenario.h"
namespace RDK {class UApplication;}
namespace NMSDK::lab {
scenarios::ScenarioDescriptor labScenario();
class NeuronLabWorkspace;
class NeuronLabMainWindow final:public QMainWindow,public scenarios::IScenario {
    NeuronLabWorkspace* workspace;
    bool first=true;
    scenarios::ScenarioContext context;
public:
    NeuronLabMainWindow();
    QJsonObject portalState() const;
    QJsonArray courseEvidence() const;
    QJsonObject portalCommand(const QJsonObject& request);
    QMainWindow* mainWindow() override{return this;}
    bool activate(const scenarios::ScenarioContext&) override;
    void suspend() override;
    bool canExit() override;
    void closeEvent(QCloseEvent*) override;
};
void installLabCopyAction(QMainWindow&,RDK::UApplication&,std::function<void(QString)>);
}
