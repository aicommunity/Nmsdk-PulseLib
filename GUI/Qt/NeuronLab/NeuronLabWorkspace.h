#pragma once
#include "LabTrace.h"
#include "LabPractice.h"
#include "../../../../../Rdk/GUI/Qt/ExperimentCatalog/ExperimentCatalog.h"
#include "../../../../../Rdk/GUI/Qt/Plot/StableRange.h"
#include "NeuronLabDiagram.h"
namespace NMSDK::lab {
void expandArticleProperties(Project&);
QString cloneInhibitor(Project&);
class NeuronLabWorkspace;
class NeuronMonitorWidget:public QWidget {
public:
    NeuronLabWorkspace& w;
    bool scheme;
    QVector<QPair<QRect,QString>> targets;
    QStringList pinnedLanes;
    bool stableY=false;
    QMap<QString,RDK::Plot::StableRange> yRanges;
    void resetRanges(){yRanges.clear();}
    int anchor=-1,offset=0;
    void wheelEvent(QWheelEvent*) override;
    NeuronMonitorWidget(NeuronLabWorkspace&,bool);
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void drawGraph(QPainter&);
    QVector<int> channels() const;
    int laneHeight()const;
    int laneCapacity()const;
    void drawCells(QPainter&);
    double at(int x);
};
struct ArticleExperimentWidget {
    QTextBrowser* text;
    QComboBox* lesson;
};
struct ExperimentComparisonWidget {
    QComboBox *signal,*other,*input,*group;
    QString runId,referenceId,preferredSignal;
    QMap<QString,QString> references;
    QDoubleSpinBox *left,*right;
    QLabel *summary,*coverage;
    QCheckBox *overlay,*zoom,*difference;
    QPushButton* pinRef=nullptr;
    QTableWidget* results;
};
struct NeuronStructureEditor {
    QComboBox *nodes,*source,*action,*dest;
    QLineEdit *find,*watch;
    QTableWidget* props;
    QLabel *hint,*targetNote=nullptr;
    QWidget* linkRow=nullptr;
    QCheckBox *pair,*more;
    QVector<Project> undo,redo;
};
struct StimulusEditor {
    QTableWidget* pulses;
    QComboBox* source;
    QDoubleSpinBox *start,*width,*period,*amplitude;
    QSpinBox* count;
    QWidget* line;
};
struct ExperimentSeriesWidget {
    QComboBox *x,*y,*kind,*preset,*metric,*response;
    QLineEdit *xs,*ys;
    QSpinBox* repeats;
    QTableWidget* rows;
    QTextEdit* resultSummary;
    QJsonObject plan;
    QString folder;
    bool needsY=false;
    Trace originalRun,originalReference;
    QJsonObject conditions;
    int index=-1;
    QWidget* chart;
    QCheckBox* family;
    QLabel* planSummary=nullptr;
    std::function<void()> refreshPreview;
    QVector<QVector<QPointF>> curves;
    QStringList curveLabels;
};
// Keep the menu indicator out of the caption even with compact styles
// that center the label in the entire tool button.
class LabMenuButton final : public QToolButton {
public:
    explicit LabMenuButton(const QString& caption){
        setText(caption);
        setPopupMode(InstantPopup);
        setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
    }
    int arrowSize()const{return qMax(10,fontMetrics().height()*2/3);}
    QSize sizeHint()const override{
        return QToolButton::sizeHint().expandedTo(
            QSize(fontMetrics().horizontalAdvance(text())+arrowSize()+18,fontMetrics().height()+8));
    }
    QSize minimumSizeHint()const override{return sizeHint();}
protected:
    void paintEvent(QPaintEvent*) override{
        QStyleOptionToolButton opt;
        initStyleOption(&opt);
        opt.features=QStyleOptionToolButton::ToolButtonFeatures();
        opt.subControls=QStyle::SC_ToolButton;
        opt.text.clear();
        QStylePainter painter(this);
        painter.drawComplexControl(QStyle::CC_ToolButton,opt);
        const int side=arrowSize();
        auto caption=rect().adjusted(6,0,-side-12,0);
        auto arrow=QRect(width()-side-6,(height()-side)/2,side,side);
        painter.drawItemText(QStyle::visualRect(layoutDirection(),rect(),caption),Qt::AlignCenter,
                             opt.palette,isEnabled(),text(),QPalette::ButtonText);
        opt.rect=QStyle::visualRect(layoutDirection(),rect(),arrow);
        painter.drawPrimitive(QStyle::PE_IndicatorArrowDown,opt);
    }
};

class NeuronLabWorkspace:public QWidget, public experiments::IExperimentCatalogProvider, public experiments::IExperimentLauncher {
    // A worker can stop before it produces a trace. Conversely a visible
    // trace may be an imported record or a reference from another project.
    QString portalProject,portalLabel;
    LabPractice practice;
    // The local observer cannot change a successful calculation into a failure.
    template<class F> void observe(F action) {
        try{action();}catch(const std::exception&){practice.detached();}
    }
    struct PortalRun {
        QString id,phase,control,command;
        int ticks=0,hz=0,point=0,points=0;
        void advance(){
            if(!id.isEmpty())control=QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        void accept(const QString& token){
            command=token;
            advance();
        }
        void transition(const QString& next){
            if(phase==next)return;
            phase=next;
            advance();
        }
    } portalRun;
    friend class NeuronLabMainWindow;
    void invalidateControl(){portalRun.advance();}
    QJsonObject portalCommand(const QJsonObject& request);
    bool atEnd() const;
    void resumeWorker(bool one,const QString& stopAt,const QString& command);
    void pauseWorker(const QString& command);
    void stopWorker(const QString& command);
    // A series may restore its base model immediately after a failed write.
    // Retry from the finished point itself, independently of the visible edit.
    struct RunArchive {
        QString id,phase,dir;
        QJsonObject meta;
        Project active,base;
        Trace samples,comparison;
        void publish(bool retry=false) const;
    };
    QList<RunArchive> unpublished;
    bool checkingExit=false,drainingForExit=false;
    QString exitError;
    void archiveRun();
    void retryArchives();
    void finishForExit();
public:
    QJsonObject portalState() const;
    // A test workspace must not inherit another scenario's last diagram or
    // splitter state. Normal sessions keep their per-application preferences.
    QSettings prefs{qApp->property("uiTestIni").toString().isEmpty()
                        ? QSettings::NativeFormat : QSettings::IniFormat,
                    QSettings::UserScope,"NeuroModeler",QCoreApplication::applicationName()+"/NeuronLab"};
    experiments::ExperimentHomeWidget catalog;
    QJsonObject catalogue() const override;
    QString descriptionPath(const QJsonObject&) const override;
    void launch(const QJsonObject& card,QString topic,QString) override {openCatalogExperiment(card,topic);}
    void openStudy(QString path) override {
        const bool local=isVisible();
        openFile(path);
        if(local)observe([&]{practice.reopened(path,record);});
    }
    ArticleExperimentWidget article;
    ExperimentComparisonWidget cmp;
    NeuronStructureEditor editor;
    StimulusEditor stim;
    ExperimentSeriesWidget series;
    QStackedWidget* stack;
    QWidget *landing,*work,*forms,*tool;
    QSplitter *panels,*charts;
    QTabWidget* tabs;
    QComboBox *view,*speed;
    QSlider* cursor;
    QPlainTextEdit* notes;
    QPushButton *play,*pause,*step,*stop,*saveButton,*back,*reset;
    QAction* saveCopyAction=nullptr;
    QDoubleSpinBox* duration;
    QSpinBox* rate;
    QLabel *status,*name,*time,*info;
    NeuronMonitorWidget *scheme,*plot;
    NeuronLabDiagram* diagram=nullptr;
    QWidget *signalsBar,*limitsBar;
    QPushButton *diagramButton,*panelButton;
    int previousView=0,activeView=-1;
    QProcess* process=nullptr;
    QElapsedTimer clock;
    QTimer replay;
    Project model,original;
    QJsonObject card,channelSettings;
    Trace record,reference;
    QString directory,selection,refPath,stderrText,edge,stage;
    QJsonArray history;
    bool paused=false,single=false,busy=false,requestedStop=false,changed=false;
    int packet=256;
    qint64 cpu=0;
    explicit NeuronLabWorkspace(QWidget*);
    ~NeuronLabWorkspace();
    void guard(std::function<void()>);
    QPushButton* button(QLayout*,QString,std::function<void()>,QString id={});
    void setupCatalog();
    void recent();
    void showHome();
    bool canSave()const{return stack->currentWidget()==work&&(!model.file.isEmpty()||current().count());}
    void saveDraft();
    void openEntry(){catalog.openEntry();}
    void openCatalogExperiment(const QJsonObject& entry,QString topicId={});
    void newProject();
    QJsonObject findCard(QString key) const {return catalog.findCard(key);}
    void openFile(QString,QString selected={});
    void attach(Project,QJsonObject,QString selected={},int initialView=-1);
    void setReference(QString);
    void explain();
    void setupWork();
    void layoutView();
    void showDiagramPlot();
    void showPanel(bool visible);
    void saveLayout();
    void resizeEvent(QResizeEvent*) override;
    void buttons();
    void setStatus(QString);
    void launch(QString mode={},QString folder={});
    void launchFromBar(bool one);
    void nextBlock();
    void lines();
    void finish(bool ok);
    void cancel();
    void clearRun();
    void bindTrace(bool filterOnly=false);
    void selectReference();
    int referenceChannel(int c)const;
    void seek(double);
    void moveEvent(int);
    void metrics();
    const Trace& current()const{return record.count()?record:reference;}
    double timeAt() const{return current().val(cursor->value(),1);}
    double left()const{return cmp.left->value()/1000.;}
    double right()const{return cmp.right->value()/1000.;}
    int channel()const{
        int c=cmp.signal->currentData().toInt();
        return c>=2&&current().names.value(c)==cmp.signal->currentText()?c:-1;
    }
    void setupEditor();
    void rebuild(QString path={});
    void properties();
    void change(std::function<void(Project&)>,QString selected={});
    void undo(bool);
    void transform();
    void setupStimulus();
    void readStimulus();
    void applyStimulus();
    void configureChannel();
    void setupSeries();
    QString seriesPlanIssue()const;
    void seriesPreset();
    QString seriesMetricIssue(int metric)const;
    void updateSeriesMetrics();
    void startSeries(bool fromToolbar=false);
    QJsonObject seriesConditions()const;
    void restoreSeriesChannels();
    void runPoint();
    void pointFinished(bool);
    void seriesRows();
    void openPoint(int);
    void archive(QString dir={},QString state={});
    void exportData(QString type);
    void importData(QString file,bool ref);
    void designer();
    QJsonObject snapshot() const;
};
inline QDoubleSpinBox* number(double value,double low=0,double high=1000000,int decimals=4){
    auto box=new QDoubleSpinBox;box->setRange(low,high);box->setDecimals(decimals);box->setValue(value);
    box->setKeyboardTracking(false);box->setMinimumWidth(75);return box;
}
inline QComboBox* combo(QStringList values={}){
    auto box=new QComboBox;box->addItems(values);box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(5);box->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    return box;
}
inline QTableWidget* grid(QStringList labels){
    auto t=new QTableWidget(0,labels.size());t->setHorizontalHeaderLabels(labels);t->setAlternatingRowColors(false);
    t->verticalHeader()->setVisible(false);t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);t->horizontalHeader()->setStretchLastSection(true);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);return t;
}
inline void row(QTableWidget* table,QStringList data){
    int i=table->rowCount();table->insertRow(i);
    for(int k=0;k<data.size();++k){auto cell=new QTableWidgetItem(data[k]);cell->setToolTip(data[k]);table->setItem(i,k,cell);}
}
inline QHBoxLayout* line(QVBoxLayout* l){auto h=new QHBoxLayout;l->addLayout(h);return h;}
inline QLabel* wrap(QString text={}){auto x=new QLabel(text);x->setWordWrap(true);x->setTextInteractionFlags(Qt::TextSelectableByMouse);return x;}
inline QVBoxLayout* panel(QTabWidget* tabs,QString name){
    auto area=new QScrollArea;area->setFrameShape(QFrame::NoFrame);area->setWidgetResizable(true);
    auto body=new QWidget;area->setWidget(body);auto l=new QVBoxLayout(body);l->setContentsMargins(5,6,5,6);
    tabs->addTab(area,name);return l;
}
inline QScrollArea* strip(QWidget* w){
    auto scroll=new QScrollArea;scroll->setFrameShape(QFrame::NoFrame);scroll->setWidget(w);scroll->setWidgetResizable(true);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);scroll->setFixedHeight(w->sizeHint().height()+scroll->horizontalScrollBar()->sizeHint().height());
    return scroll;
}
}
