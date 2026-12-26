#pragma once
#include "ExperimentArchive.h"
#include "../../../../../Rdk/GUI/Qt/ExperimentCatalog/ExperimentComparison.h"

namespace NMSDK::structural::ui {
QJsonObject conditions(const TrainingRequest&,const PatternDataset&,int protocol,const SessionView&);
void writeLearnerModes(QJsonObject&,const TrainingConfiguration&);
QString learnerModeText(const TrainingConfiguration&);
bool comparableModes(const ExperimentResult&,const ExperimentResult&);
QStringList deviations(const QJsonObject&,const QJsonObject&);
QJsonObject epochResult(int epoch,const QJsonArray& answers,const QJsonArray& lengths,const QJsonArray& synapses);
experiments::ComparisonData compareStudy(const SavedExperiment&);
QString studyReport(const SavedExperiment&);
}
