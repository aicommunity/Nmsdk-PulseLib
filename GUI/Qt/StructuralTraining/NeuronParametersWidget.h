#pragma once
#include "TrainingUi.h"
#include <QMap>

namespace NMSDK::structural::ui
{
class NeuronParametersWidget : public QWidget
{
public:
    explicit NeuronParametersWidget(QWidget* parent=nullptr);
    void load(const SessionView& view);
    TrainingRequest request() const;
    void resizeInputs(int count);
    void threshold(double v);
    double limit() const;
    double threshold() const;
    double outputThreshold() const;
    void outputThreshold(double v);
    double window() const;
    void setReadOnly(bool ro);
    void setProtocol(const QString& name);
    std::function<void(double)> stepChanged;
    QComboBox* start;
    QComboBox* backend;
    QComboBox* compatibility;
private:
    ModelKind kind=ModelKind::Learner;
    bool readOnly=false,modelTraining=true;
    QCheckBox *lateral,*equal,*refinedLock,*discreteStart;
    QLabel* discreteHint;
    QString protocol;
    void updateDiscreteHint();
    QComboBox *normalization;
    QMap<QString,QLineEdit*> fields;
    QTableWidget* manual;
    QWidget *trainerBox,*manualBox,*classifierBox,*compatibilityBox;
    void visibility();
    double read(const QString& key) const;
};
}
