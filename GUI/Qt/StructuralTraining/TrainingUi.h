#pragma once
#include "../../../Core/StructuralTrainingSession.h"
#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVariant>
#include <functional>
#include <stdexcept>

namespace NMSDK::structural::ui
{
inline QString trText(const char* ru, const char* en)
{
    const QString lang = qEnvironmentVariable("NMSDK_TRAINING_LANGUAGE");
    return QString::fromUtf8(lang == "en" || (lang.isEmpty() && QLocale().language()!=QLocale::Russian) ? en : ru);
}
inline QString stageName(const std::string& id)
{
    if(id=="before") return trText("Первый до обучения второму","First before continuation");
    if(id=="prior") return trText("Первый после","First after continuation");
    if(id=="additional") return trText("Второй после","Second after continuation");
    if(id=="control") return trText("Контроль","Control");
    if(id=="test") return trText("Тест","Test");
    if(id=="check") return trText("Проверка","Check");
    if(id=="confirm") return trText("Проверка порога","Threshold check");
    if(id=="network-calibration") return trText("Пороги сети","Network calibration");
    if(id=="calibration") return trText("Калибровка","Calibration");
    return QString::fromStdString(id);
}
inline QString qs(const std::string& s) { return QString::fromStdString(s); }
inline QString num(double v, int precision = 7) { return QString::number(v,'g',precision); }
inline void require(bool ok, const QString& explanation)
{
    if (!ok) throw std::invalid_argument(explanation.toStdString());
}
inline double number(QString text)
{
    bool ok = false;
    const auto value = text.trimmed().replace(',','.').toDouble(&ok);
    require(ok && qIsFinite(value),trText("Ожидается число","Expected a number")+" • "+text);
    return value;
}
inline QString numbers(const std::vector<int>& values)
{
    QStringList list;
    for (auto v : values) list << QString::number(v);
    return list.join("  ");
}
inline QPushButton* button(const char* id, const QString& title, const QString& help = {})
{
    auto* b = new QPushButton(title);
    b->setObjectName(id);
    b->setAccessibleName(help.isEmpty() ? title : help);
    b->setToolTip(help);
    return b;
}
inline QTableWidget* grid(const char* id, const QStringList& headers = {})
{
    auto* t = new QTableWidget(0,headers.size());
    t->setObjectName(id);
    t->setHorizontalHeaderLabels(headers);
    t->setAlternatingRowColors(true);
    t->setShowGrid(false);
    t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->verticalHeader()->setDefaultSectionSize(26);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}
inline void cell(QTableWidget* table, int row, int col, const QString& text, bool edit = false)
{
    auto* item = new QTableWidgetItem(text);
    if (!edit) item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    item->setToolTip(text);
    table->setItem(row,col,item);
}
inline QScrollArea* scroller(QWidget* child)
{
    auto* area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setWidget(child);
    return area;
}
inline QComboBox* choice(const char* id, const QStringList& items)
{
    auto* box = new QComboBox;
    box->setObjectName(id);
    box->addItems(items);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(4);
    return box;
}
inline void alert(QWidget* parent, const std::exception& e)
{
    QMessageBox::warning(parent,trText("Проверь данные","Check input"),QString::fromUtf8(e.what()));
}
}
