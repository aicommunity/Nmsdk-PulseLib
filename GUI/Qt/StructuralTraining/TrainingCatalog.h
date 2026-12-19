#pragma once
#include "../../../../../Rdk/GUI/Qt/ExperimentCatalog/ExperimentCatalog.h"
namespace NMSDK::structural::ui {
struct TrainingCatalog : experiments::IExperimentCatalogProvider {
    QString root;
    QJsonObject catalogue() const override;
    QString descriptionPath(const QJsonObject&) const override;
    // Materialize the installed version only. Never copy a path from a user archive.
    QString prepare(const QJsonObject& data,const QJsonObject& card,QString topic={},QString paper={},QString base={}) const;
};
}
