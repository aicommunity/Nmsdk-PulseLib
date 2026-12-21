#pragma once
#include "../../../Core/StructuralTrainingSession.h"
#include <QApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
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
#include <QPainter>
#include <QStyleOptionComboBox>
#include <QMouseEvent>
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
    QString lang = qEnvironmentVariable("NMSDK_TRAINING_LANGUAGE");
    if(lang.isEmpty()){
        static const QString saved = QSettings("NeuroModeler","NeuroModeler").value("Startup/Language").toString();
        lang = saved;
    }
    return QString::fromUtf8(lang == "en" || (lang.isEmpty() && QLocale().language()!=QLocale::Russian) ? en : ru);
}
inline QString trainingUserPath(const QString& fallbackConfigs={})
{
    const auto env=qEnvironmentVariable("NMSDK_TRAINING_USER_DIR");
    if(!env.isEmpty())return QDir::cleanPath(env);
    const auto docs=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if(!docs.isEmpty())return QDir::cleanPath(docs+"/NeuroModeler/StructuralTraining");
    return QDir::cleanPath((fallbackConfigs.isEmpty()?QDir::tempPath():fallbackConfigs)+"/Users/StructuralTraining");
}
inline QString stageName(const std::string& id)
{
    if(id=="before") return trText("Первый до обучения второму","First before continuation");
    if(id=="prior") return trText("Первый после","First after continuation");
    if(id=="additional") return trText("Второй после","Second after continuation");
    if(id=="neutral")return trText("Без разряда","High threshold");
    if(id=="panel")return trText("Контрольная выборка","Reference panel");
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
// Native double-click delivery must not submit a second step once the
// engine has already returned to a pause between the two mouse presses.
class TrainingButton final : public QPushButton
{
public:
    using QPushButton::QPushButton;
protected:
    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        if(objectName()=="step"){e->accept();return;}
        QPushButton::mouseDoubleClickEvent(e);
    }
};
inline QPushButton* button(const char* id, const QString& title, const QString& help = {})
{
    auto* b = new TrainingButton(title);
    b->setObjectName(id);
    b->setAccessibleName(title=="+" ? help : title);
    b->setAccessibleDescription(help);
    b->setAutoDefault(false);
    b->setMinimumHeight(qMax(30,b->fontMetrics().height()+12));
    b->setToolTip(help);
    return b;
}
inline QTableWidget* grid(const char* id, const QStringList& headers = {})
{
    auto* t = new QTableWidget(0,headers.size());
    t->setObjectName(id);
    t->setHorizontalHeaderLabels(headers);
    for(int i=0;i<headers.size();++i){
        t->setColumnWidth(i,qMax(80,t->horizontalHeader()->fontMetrics().horizontalAdvance(headers[i])+30));
        t->horizontalHeaderItem(i)->setToolTip(headers[i]);
    }
    t->setAlternatingRowColors(false);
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
// Some application styles reserve the drop-down rectangle but supply no
// indicator. Draw the same chevron for all training selectors and DPI values.
class TrainingChoice final : public QComboBox
{
public:
    explicit TrainingChoice(QWidget* parent=nullptr):QComboBox(parent)
    {
        setStyleSheet("QComboBox::down-arrow{image:none;width:0;height:0;}");
    }
protected:
    void paintEvent(QPaintEvent* e) override
    {
        QComboBox::paintEvent(e);
        QStyleOptionComboBox option;
        initStyleOption(&option);
        auto box=style()->subControlRect(QStyle::CC_ComboBox,&option,QStyle::SC_ComboBoxArrow,this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(palette().color(QPalette::Text),1.6,Qt::SolidLine,Qt::RoundCap));
        p.translate(box.center());
        p.drawLine(-4,-1,0,3);
        p.drawLine(0,3,4,-1);
    }
};
inline QComboBox* choice(const char* id, const QStringList& items)
{
    auto* box = new TrainingChoice;
    box->setObjectName(id);
    box->addItems(items);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(4);
    box->setToolTip(box->currentText());
    QObject::connect(box,&QComboBox::currentTextChanged,box,&QWidget::setToolTip);
    return box;
}
inline void alert(QWidget* parent, const std::exception& e)
{
    QMessageBox::warning(parent,trText("Проверь данные","Check input"),QString::fromUtf8(e.what()));
}
}
