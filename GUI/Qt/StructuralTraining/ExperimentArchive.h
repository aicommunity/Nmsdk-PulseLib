#pragma once
#include "PatternDatasetWidget.h"
namespace NMSDK::structural::ui
{
struct SavedExperiment
{
    ExperimentResult result;
    PatternDataset dataset;
    SessionView trained;
    QByteArray before, after, initialModel, finalModel;
    QString subject;
    QString path;
};
void saveExperiment(SavedExperiment& run, const QString& directory, bool traces);
SavedExperiment loadExperiment(const QString& path);
}
