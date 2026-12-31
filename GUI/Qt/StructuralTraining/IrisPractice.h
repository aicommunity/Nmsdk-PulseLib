#pragma once

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTableWidget>
#include <QUuid>

namespace NMSDK::structural::ui {

// This object belongs to one workspace. It is not part of SavedExperiment
// and is never initialized by loading an archive or a console log.
class IrisPractice final {
    QString instance_;
    QString opening_;
    QJsonArray sealed_;
    QJsonObject proof_;
    unsigned selected_ = 0;

    static QString digest(const QJsonArray& value) {
        return QString::fromLatin1(QCryptographicHash::hash(
            QJsonDocument(value).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex());
    }

    static QString dimensions(const QJsonValue& value) {
        const auto array=value.toArray();
        if (array.size()!=5) return {};
        QStringList items;
        for (auto v:array) {
            if (v.toInt(-1)<1) return {};
            items.append(QString::number(v.toInt()));
        }
        return items.join(' ');
    }

    static bool validStage(int epoch, const QJsonObject& stage) {
        const auto bits=stage.value("bits").toArray();
        if (stage.value("epoch").toInt()!=epoch || bits.size()!=150 ||
            dimensions(stage.value("D")).isEmpty() || dimensions(stage.value("S")).isEmpty() ||
            stage.value("51")!=bits.at(50) || stage.value("61")!=bits.at(60)) return false;
        int fp=0,fn=0;
        for (int i=0;i<150;++i) {
            const int v=bits.at(i).toInt(-1);
            if (v!=0 && v!=1) return false;
            if (i>=50 && i<100) fn+=1-v; else fp+=v;
        }
        return stage.value("fp").toInt(-1)==fp && stage.value("fn").toInt(-1)==fn &&
               stage.value("errors").toInt(-1)==fp+fn;
    }

    static bool cell(const QTableWidget& table, int column, const QString& heading, const QString& value) {
        const auto* title=table.horizontalHeaderItem(column);
        const auto* item=table.item(5,column);
        return title && title->text()==heading && item && item->text()==value && !table.isColumnHidden(column);
    }

public:
    // Called only after beginHistorical, the checks of the project files and
    // creation of a fresh native run. A separate UUID avoids time-based keys.
    void begin(const QJsonObject& card,const QString& id) {
        *this=IrisPractice{};
        const auto hashes=card.value("files").toObject();
        if (id.isEmpty() || card.value("name")!="Iris2022" || card.value("action")!="epochs" ||
            card.value("target")!="51" || card.value("additional")!="61" || card.value("fromUnit")!=true ||
            card.value("protocol")!=4 || card.value("compatibility")!=2 || card.value("limit")!=1462 ||
            card.value("stages")!=14 || card.value("sourceStage").toInt()!=0 ||
            hashes.value("input_data.txt")!="6d159c091b6d4c0c7f5345d303bb04f194bbff076af4f66ce6e056d05e154e75" ||
            hashes.value("Model_00.xml")!="91d1aee3487423cc0946adf4a27097b4c8720363e261ce46cd900983048c224f" ||
            hashes.value("Parameters_00.xml")!="7f999ab0d81f5c804327d66d606147dd31edf540a64ddb526105ff55035de4ef") return;
        instance_=id;
        opening_=QUuid::createUuid().toString(QUuid::WithoutBraces);
    }

    // Only the transition to pause at the last response of a Stage command
    // can seal the rows. No observations are inferred from the table itself.
    void boundary(const QString& id,const QJsonArray& stages,int answers,int primary,int iterations,
                  const QJsonArray& lengths,const QJsonArray& synapses) {
        if (opening_.isEmpty() || id!=instance_ || !sealed_.isEmpty() || stages.size()!=6 ||
            answers!=900 || primary!=22 || iterations!=primary+6*5) return;
        for(int i=0;i<6;++i) if(!validStage(i+1,stages.at(i).toObject())) return;
        const auto last=stages.at(5).toObject();
        if(last.value("D")!=lengths || last.value("S")!=synapses) return;
        sealed_=stages;
    }

    // QTableWidget::cellClicked or cellActivated (Enter). Selection changes
    // caused by redraws, an archive preview or the reference cells do not count.
    void inspect(const QTableWidget& table,int row,int column,const QString& id,const QJsonArray& stages) {
        if (row!=5 || column<8 || column>11 || !table.isVisible() || !table.isEnabled() ||
            table.currentRow()!=row || table.currentColumn()!=column || table.isRowHidden(row) ||
            table.rowCount()<6 || table.columnCount()<12 || id!=instance_ || !proof_.isEmpty() ||
            sealed_.size()!=6 || sealed_!=stages) return;
        const auto last=sealed_.at(5).toObject();
        if (!table.item(5,0) || table.item(5,0)->text()!="6" ||
            !cell(table,8,QString::fromUtf8("№ 51"),QString::number(last.value("51").toInt())) ||
            !cell(table,9,QString::fromUtf8("№ 61"),QString::number(last.value("61").toInt())) ||
            !cell(table,10,"D",dimensions(last.value("D"))) ||
            !cell(table,11,"S",dimensions(last.value("S")))) return;
        selected_|=1u<<(column-8);
        if (selected_!=15) return;
        const auto run=digest({"course-evidence/1","structural-training",QJsonArray{opening_}});
        const auto proof=digest({"course-proof/1","05","iris-stage",run,sealed_,QJsonArray{51,61,"D","S"}});
        proof_={{"topic","05"},{"skill","desktop"},{"action","iris-stage"},{"interface","window"},
                {"runKey",run},{"proofKey",proof},{"completedAt",double(QDateTime::currentMSecsSinceEpoch())}};
    }

    QJsonArray evidence(const QString& id,const QJsonArray& stages) const {
        if (proof_.isEmpty() || id!=instance_ || stages!=sealed_) return {};
        return {proof_};
    }
};
} // namespace NMSDK::structural::ui
