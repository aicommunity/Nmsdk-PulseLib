#pragma once
#include "PatternDatasetWidget.h"
#include <QJsonArray>
namespace NMSDK::structural::ui
{
struct SavedExperiment
{
    ExperimentResult result;
    PatternDataset dataset;
    SessionView trained;
    QByteArray before, after, initialModel, finalModel;
    QJsonObject study,conditions;
    QJsonArray stages,console;
    QVector<QByteArray> checks;
    Rule testRule=Rule::Native;
    QString subject;
    QString path;
};
QByteArray compressTrace(const std::vector<Sample>&);
std::vector<Sample> expandTrace(const QByteArray&);
void saveExperiment(SavedExperiment& run, const QString& directory, bool traces);
SavedExperiment loadExperiment(const QString& path);
}
