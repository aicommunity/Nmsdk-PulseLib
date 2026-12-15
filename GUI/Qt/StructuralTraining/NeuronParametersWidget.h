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
    std::function<void(double)> stepChanged;
    QComboBox* start;
    QComboBox* backend;
private:
    ModelKind kind=ModelKind::Learner;
    QCheckBox *lateral,*equal;
    QComboBox *normalization;
    QMap<QString,QLineEdit*> fields;
    QTableWidget* manual;
    QWidget *trainerBox,*manualBox,*classifierBox;
    void visibility();
    double read(const QString& key) const;
};
}
