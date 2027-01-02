#include "TrainingEvaluation.h"
#include "UiDensity.h"
#include "StructuralTrainingMainWindow.h"
#include "UContextHelp.h"
#include <QCryptographicHash>
#include "../../../../../Rdk/GUI/Qt/UGEngineControlWidget.h"
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QMenuBar>
#include <QPointer>
#include <QHash>
#include <QScreen>
#include <QShortcut>
#include <QStyleOptionButton>
#include <QToolBar>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <map>

namespace NMSDK::structural::ui
{
namespace
{
// Sessions are driven exclusively from the GUI event loop. A paused
// experiment still owns its model, including during a single-step request.
QHash<int,QPointer<StructuralTrainingWorkspace>> owners;

// Model snapshots identify the outputs by position. Recover the user's names
// only if the grouped dataset still describes the actual input patterns.
void describeLayout(ExperimentResult& result,const SessionView& view,const PatternDataset& data)
{
    std::vector<std::string> labels;
    std::map<std::string,std::vector<const SpikePattern*>> groups;
    for(const auto& row:data.rows)
        if(row.role==Role::Target && row.split==Split::Train)
        {
            if(groups[row.label].empty()) labels.push_back(row.label);
            groups[row.label].push_back(&row);
        }
    std::vector<const SpikePattern*> ordered;
    for(const auto& label:labels)
        for(auto* row:groups.at(label)) ordered.push_back(row);
    const auto& physical=view.dataset.rows;
    bool matched=ordered.size()==physical.size();
    for(size_t i=0;matched && i<physical.size();++i)
        matched=ordered[i]->seconds==physical[i].seconds &&
            (!i || (ordered[i-1]->label==ordered[i]->label)==(physical[i-1].label==physical[i].label));
    for(size_t i=0;i<physical.size();++i)
    {
        const auto& row=matched?*ordered[i]:physical[i];
        if(!i) result.pattern=row.id;
        if(!i || physical[i].label!=physical[i-1].label)
        {
            result.labels.push_back(row.label);
            result.counts.push_back(0);
        }
        ++result.counts.back();
        result.prototypeIds.push_back(row.id);
    }
}

// A row can move between splits or be reimported with a new ID after a run.
// Check the actual training inputs and previous presentations, not just the editor.
void validateEvaluation(const PatternDataset& data,const SessionView& view,const SavedExperiment* live)
{
    data.validate();
    std::map<Values,Split> delays,features;
    auto remember=[&](const SpikePattern& row) {
        delays.emplace(row.seconds,row.split);
        if(!row.features.empty()) features.emplace(row.features,row.split);
    };
    for(const auto& row:view.dataset.rows) remember(row);
    if(live)
    {
        const auto& ids=live->result.prototypeIds;
        for(const auto& row:live->dataset.rows)
            if(row.split==Split::Train && std::find(ids.begin(),ids.end(),row.id)!=ids.end()) remember(row);
        for(const auto& response:live->result.responses) remember(response.pattern);
    }
    for(const auto& row:data.rows)
    {
        if(row.split==Split::Train) continue;
        auto conflict=[&](const auto& seen,const auto& key) {
            const auto it=seen.find(key);
            return it!=seen.end() && it->second!=row.split;
        };
        require(!conflict(delays,row.seconds) && !conflict(features,row.features),
            trText("Паттерн %1 уже использован в другой выборке этого эксперимента",
                   "Pattern %1 was already used in another split in this run").arg(qs(row.id)));
    }
}

QString projectPath(RDK::UApplication* app)
{
    return QDir::cleanPath(QString::fromLocal8Bit(app->GetProjectPath().c_str()));
}
QString configPath(RDK::UApplication* app)
{
    auto path=QString::fromLocal8Bit(app->GetConfigsMainPath().c_str());
    if(path.isEmpty()) path=QCoreApplication::applicationDirPath()+"/../../Configs";
    if(QDir(path+"/StructuralTraining").exists()) return QDir(path).absolutePath();
    auto here=QDir(QCoreApplication::applicationDirPath());
    for(int i=0;i<7;++i)
    {
        for(auto relative:{"Configs","Bin/Configs"})
        {
            auto dir=here.filePath(relative);
            if(QFileInfo::exists(dir+"/StructuralTraining/Learner/project.ini")) return dir;
        }
        if(!here.cdUp()) break;
    }
    return QDir(path).absolutePath();
}
QString runId() {return QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");}
QString elapsedText(double t) {return num(t,7)+trText(" с"," s");}
QString filePath(const QString& dir,const QString& name) {return QDir(dir).filePath(name);}
}

StructuralTrainingWorkspace::StructuralTrainingWorkspace(QWidget* parent,RDK::UApplication* application)
 : UVisualControllerWidget(parent,application),app(application)
{
    setObjectName("structuralTraining");
    setProperty("helpTopic","training-controls.html#navigation");
    new UContextHelp(this,app,"training.html",trText("ru","en"));
    setAccessibleName(trText("Структурное обучение","Structural training"));
    setMinimumSize(320,270);
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(8,7,8,7);
    layout->setSpacing(6);
    headline=new QGridLayout;
    headline->setSpacing(4);
    title=new QLabel;
    title->setObjectName("experimentTitle");
    title->setProperty("helpTopic","training-controls.html#status");
    title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    title->setStyleSheet("font-weight:600;font-size:14px");
    protocol=choice("protocol",{trText("Один паттерн","One pattern"),
        trText("Независимые эксперименты","Independent runs"),trText("Только приближение","Preset only"),
        trText("Сравнить три режима","Compare three modes"),
        trText("Второй паттерн • 1 + 4","Second pattern • 1 + 4"),
        trText("Инкрементное обучение","Incremental training")});
    headline->addWidget(title,0,0);
    headline->addWidget(protocol,0,1);
    headline->setColumnStretch(0,1);
    layout->addLayout(headline);

    actions=new QWidget;
    actions->setObjectName("trainingCommands");
    actions->setFocusPolicy(Qt::ClickFocus);
    actions->setAccessibleName(trText("Управление обучением","Training controls"));
    layout->addWidget(actions);
    historicalBar=new QWidget;
    historicalBar->setObjectName("historicalBanner");
    historicalBar->setProperty("helpTopic","training-history.html#steps");
    historicalBar->hide();
    layout->addWidget(historicalBar);
    auto tool=[this](const char* id, const QString& text, const QString& help={}) {
        auto* b=button(id,text,help);
        b->setAutoRepeat(false);
        b->setParent(actions);
        b->setStyleSheet("QPushButton{min-width:0;padding:4px 8px;border-radius:5px;}"
                        "QPushButton:focus{border:1px solid #3184d3;}"
                        "QPushButton#train:enabled{color:white;background:#087d79;}"
                        "QPushButton#train:hover:enabled{background:#096763;}");
        commands.append(b);
        return b;
    };
    train=tool("train",trText("Обучить","Train"));
    pause=tool("pause",trText("Пауза","Pause"));
    step=tool("step",trText("Итерация","Step"),trText("До следующей границы итерации","Advance one training iteration"));
    stopButton=tool("stop",trText("Стоп","Stop"));

    checkButton=tool("verify",trText("Проверить","Check"),trText("Предъявить выбранные строки без обучения","Present selected rows without training"));
    repeat=tool("repeat",trText("Повторить","Repeat"));
    restore=tool("undoRebuild",trText("Вернуть","Restore"),trText("Вернуть снимок перед последней операцией","Restore the previous snapshot"));
    report=tool("report",trText("Отчёт","Report"));
    datasetButton=tool("datasetTab",trText("Паттерны","Patterns"),trText("Перейти к таблице паттернов","Focus the pattern table"));
    more=tool("more",trText("Ещё","More"));
    UContextHelp::assign("training-controls.html#keys",{actions,train,pause,step,stopButton,checkButton,repeat,restore,report});
    datasetButton->setProperty("helpTopic","training-controls.html#navigation");
    more->setToolTip(trText("Сброс, чтение модели и открытие эксперимента","Reset, read model or open experiment"));
    auto* menu=new QMenu(more);more->setMenu(menu);
    QWidget* previous=protocol;
    for(auto* b:commands){
        QWidget::setTabOrder(previous,b);
        previous=b;
    }
    auto shortcut=[this](QPushButton* b,QString key,QString help){
        auto* active=new QShortcut(QKeySequence(key),this);
        active->setContext(Qt::WidgetWithChildrenShortcut);
        active->setAutoRepeat(false);
        active->setProperty("helpTopic",b->property("helpTopic"));
        connect(active,&QShortcut::activated,b,&QPushButton::click);
        b->setAccessibleDescription(help+" ("+key+")");
        b->setToolTip(b->accessibleDescription());
    };
    shortcut(train,"Ctrl+Return",trText("Начать обучение","Start training"));
    shortcut(step,"F10",step->toolTip());
    shortcut(pause,"F8",trText("Приостановить или продолжить","Pause or resume"));
    shortcut(stopButton,"Shift+F8",trText("Остановить текущий эксперимент","Stop the current run"));
    shortcut(checkButton,"Ctrl+Shift+Return",checkButton->toolTip());
    shortcut(repeat,"Ctrl+Shift+R",trText("Повторить исходное обучение со снимком данных и параметров. Для текущих правок нажми «Обучить».","Repeat the original training with saved inputs and settings. Use Train for current edits."));
    shortcut(restore,"Ctrl+Shift+Z",restore->toolTip());
    shortcut(report,"Ctrl+Alt+R",trText("Сохранить эксперимент и открыть отчёт","Save experiment and open report"));
    for(auto* b:commands)b->setProperty("help",b->toolTip());
    auto* reset=menu->addAction(trText("Сбросить модель","Reset model"));
    auto* read=menu->addAction(trText("Обновить из модели","Read from model"));
    auto* open=menu->addAction(trText("Открыть эксперимент…","Open experiment…"));
    UContextHelp::assign("training-controls.html#more",{more,reset,read,open});


    panes=new QSplitter;
    panes->setObjectName("trainingPanes");
    patterns=new PatternDatasetWidget;
    leftPanel=patterns;
    panes->addWidget(leftPanel);
    monitor=new TrainingMonitorWidget;
    panes->addWidget(monitor);
    panes->setChildrenCollapsible(false);
    panes->setStretchFactor(0,0); panes->setStretchFactor(1,1);
    panes->setSizes({380,670});
    NMSDK::Gui::UiDensityController::rememberSplitter(panes,"TrainingWorkspace");
    splitSizes=panes->sizes();
    auto* body=scroller(panes);
    body->setObjectName("trainingBody");
    body->setMinimumHeight(72);
    layout->addWidget(body,1);
    connect(panes,&QSplitter::splitterMoved,this,[this]{splitSizes=panes->sizes();});
    params=new NeuronParametersWidget;
    params->stepChanged=[this](double step){patterns->setStep(step);};
    monitor->tabs->addTab(scroller(params),trText("Параметры","Parameters"));
    auto* thresholdPage=new QWidget;
    auto* t=new QVBoxLayout(thresholdPage);
    criterion=choice("criterion",{trText("Сбалансированная точность","Balanced accuracy"),
        trText("Меньше ошибок","Fewest errors"),trText("Ограничить ложные срабатывания","Limit false positives")});
    fpr=new QDoubleSpinBox;
    fpr->setObjectName("maxFpr");
    fpr->setRange(0,100); fpr->setSuffix("%"); fpr->setValue(5);
    auto* form=new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->addRow(trText("Критерий","Criterion"),criterion);
    form->addRow(trText("Ложные срабатывания ≤","False positives ≤"),fpr);
    sweepAxis=choice("sweepAxis",{trText("Порог прототипов","Prototype threshold"),trText("Порог ИЛИ","OR threshold")});
    sweepAxis->setMinimumContentsLength(19);
    sweepFactors=new QLineEdit("0.8 0.9 1 1.1 1.2");
    sweepFactors->setObjectName("sweepFactors");
    sweepFactors->setToolTip(trText("Множители текущего порога через пробел","Space-separated factors of the current threshold"));
    auto* options=new QWidget;
    options->setObjectName("networkSweep");
    auto* row=new QHBoxLayout(options);
    row->setContentsMargins(0,0,0,0);
    row->addWidget(sweepAxis);row->addWidget(new QLabel("×"));row->addWidget(sweepFactors);
    criterion->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    t->addLayout(form);t->addWidget(options);
    auto* choose=button("calibrate",trText("Подобрать и перепроверить порог","Find and verify threshold"));
    apply=button("applyThreshold",trText("Применить","Apply"));
    auto* test=button("testSplit",trText("Проверить на тесте","Evaluate test split"));
    UContextHelp::assign("training-results.html#threshold",{choose,apply,test});
    t->addWidget(choose);
    thresholdInfo=new QLabel(trText("Используется только калибровочная выборка. Тестовые строки зарезервированы для проверки.",
        "Calibration rows only. Test rows are reserved for evaluation."));
    thresholdInfo->setWordWrap(true);
    t->addWidget(thresholdInfo);
    scores=grid("thresholdSweep",{"θ","TP","TN","FP","FN","BA"});
    // The verified candidate is the only applicable row, not a cursor selection.
    scores->setSelectionMode(QAbstractItemView::NoSelection);
    thresholdInfo->setObjectName("thresholdInfo");
    auto invalidate=[this]{discardCandidate();};
    connect(sweepAxis,qOverload<int>(&QComboBox::currentIndexChanged),this,invalidate);
    connect(criterion,qOverload<int>(&QComboBox::currentIndexChanged),this,invalidate);
    connect(fpr,qOverload<double>(&QDoubleSpinBox::valueChanged),this,invalidate);
    connect(sweepFactors,&QLineEdit::textChanged,this,invalidate);
    for(auto key:{"FixedLTZThreshold","OrThreshold","Window"})
        connect(params->findChild<QLineEdit*>(key),&QLineEdit::textChanged,this,invalidate);
    t->addWidget(scores,1);
    t->addWidget(apply); t->addWidget(test);
    thresholdPage->setProperty("helpTopic","training-results.html#threshold");
    monitor->recognitionSubTabs->addTab(scroller(thresholdPage),trText("Порог","Threshold"));

    auto* results=new QWidget;
    auto* rl=new QVBoxLayout(results);
    auto* runsSplit=new QSplitter(Qt::Vertical);
    saved=grid("experiments",{trText("Паттерн","Pattern"),trText("Модель","Model"),
        trText("Старт","Initial"),trText("Время, с","Time, s"),"N",trText("Эфф.","Eff."),"D","S"});
    saved->setSelectionBehavior(QAbstractItemView::SelectRows);
    saved->setSelectionMode(QAbstractItemView::ExtendedSelection);
    runsSplit->addWidget(saved);
    runsComparison=new experiments::ExperimentComparisonWidget(trText("ru","en")=="ru");
    runsComparison->setObjectName("runsComparison");
    runsComparison->setProperty("helpTopic","training-results.html#archive");
    runsComparison->table->setObjectName("runsComparisonRows");
    if(auto* b=runsComparison->findChild<QPushButton*>("enlargeComparison"))b->setObjectName("enlargeRunsComparison");
    runsComparison->hide();
    runsSplit->addWidget(runsComparison);
    runsSplit->setSizes({180,240});
    rl->addWidget(runsSplit,1);
    comparison=new QLabel;
    comparison->setWordWrap(true);
    rl->addWidget(comparison);
    fullTraces=new QCheckBox(trText("Сохранить полные трассы","Include full traces"));
    fullTraces->setObjectName("fullTraces");
    fullTraces->setChecked(true);
    rl->addWidget(fullTraces);
    auto* recover=button("restoreRun",trText("Загрузить выбранную структуру","Load selected structure"));
    UContextHelp::assign("training-results.html#archive",{saved,recover});
    rl->addWidget(recover);
    auto* archivePage=new QWidget;
    auto* al=new QVBoxLayout(archivePage);
    al->setContentsMargins(2,3,2,2);
    archiveSubTabs=createTrainingTabs();
    archiveSubTabs->setObjectName("archiveViews");
    archiveSubTabs->setDocumentMode(true);
    archiveSubTabs->addTab(scroller(results),trText("Запуски","Runs"));
    archiveSubTabs->tabBar()->setVisible(false);
    al->addWidget(archiveSubTabs,1);
    monitor->tabs->addTab(archivePage,trText("Эксперименты","Experiments"));
    auto* footer=new QHBoxLayout;
    statusLabel=new QLabel;statusLabel->setObjectName("trainingStatus");
    statusLabel->setWordWrap(true);
    statusLabel->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    progress=new QProgressBar;progress->setRange(0,1000);progress->setTextVisible(false);
    progress->setFixedSize(95,6);
    footer->addWidget(statusLabel,1);footer->addWidget(progress);
    layout->addLayout(footer);

    timer=new QTimer(this);
    timer->setInterval(1);
    connect(timer,&QTimer::timeout,this,[this]{guard([this]{tick();});});
    connect(protocol,&QComboBox::currentTextChanged,this,[this]{if(loaded)describeProtocol();});
    connect(protocol,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{if(loaded)controls();});
    connect(train,&QPushButton::clicked,this,[this]{guard([this]{training();});});
    connect(repeat,&QPushButton::clicked,this,[this]{guard([this]{
        ensureIdleChannel();
        if(protocol->currentData()=="native"){startHistorical(0);return;}
        require(!lastTraining.jobs.empty() && queue.empty(),"No previous request");
        snapshot();
        session->restore(lastTraining.before.toStdString(),lastTraining.step);
        view=session->inspect();
        queue.assign(lastTraining.jobs.begin(),lastTraining.jobs.end());
        discardCandidate();
        monitor->tabs->setCurrentIndex(0);
        schedule();
        repeating=true;
    });});
    connect(pause,&QPushButton::clicked,this,[this]{
        if(!nativeRunning)showSteps(true);
        paused=!paused;
        nativeUntil=0;stepping=false;
        if(paused)timer->stop();else timer->start();
        setStatus(paused?"paused":"running",paused?trText("Пауза","Paused"):trText("Расчёт","Running"));
        controls();
    });
    connect(step,&QPushButton::clicked,this,[this]{
        if(stepping || (busy() && !paused))return;
        if(protocol->currentData()=="native"){guard([this]{startHistorical(1);});return;}
        returnStepFocus=step->hasFocus();
        if(returnStepFocus)actions->setFocus(Qt::OtherFocusReason);
        guard([this]{
            if(queue.empty()) training();
            if(queue.empty()) return;
            stepFrom=started?int(session->result().history.size()):0;
            stepping=true; paused=false;setStatus("running",trText("Расчёт","Running"));timer->start();controls();
        });
    });
    connect(stopButton,&QPushButton::clicked,this,&StructuralTrainingWorkspace::cancel);
    connect(checkButton,&QPushButton::clicked,this,[this]{guard([this]{verify();});});
    connect(test,&QPushButton::clicked,this,[this]{guard([this]{verify(true);});});
    connect(choose,&QPushButton::clicked,this,[this]{guard([this]{calibrate();});});
    connect(apply,&QPushButton::clicked,this,[this]{guard([this]{
        ensureIdleChannel();
        require(candidate.has_value(),trText("Сначала выполни проверку","Verify first"));
        require(liveRun>=0 && liveRun==currentRun,trText("Выбери текущий эксперимент","Select the live experiment"));
        require(candidateRun==liveRun && tuneOutput==(networkCalibration && sweepAxis->currentIndex()==1) &&
                candidateBase==(tuneOutput?params->outputThreshold():params->threshold()),
                trText("Условия изменились. Подбери порог заново.","Settings changed. Recalculate the threshold."));
        const auto change=thresholdChange();
        const auto threshold=*candidate;
        snapshot();
        session->applyThreshold(threshold,candidateOutput);
        auto& run=runs.at(liveRun);
        run.path.clear();
        run.result.config.threshold=*candidate;
        run.result.config.outputThreshold=candidateOutput;
        run.after=QByteArray::fromStdString(session->save());
        run.finalModel=QByteArray::fromStdString(session->save(true));
        view=session->inspect();
        run.trained=view;
        candidate.reset();
        if(tuneOutput) params->outputThreshold(candidateOutput);
        else params->threshold(threshold);
        thresholdInfo->setText(trText("Порог применён","Threshold applied")+" • "+change);
        setStatus("ready",thresholdInfo->text());
        controls();
    });});
    connect(reset,&QAction::triggered,this,[this]{guard([this]{
        ensureIdleChannel();
        if(protocol->currentData()=="native" && study["action"]=="epochs"){
            if(!nativeInitial.isEmpty()){
                snapshot();
                session->restore(nativeInitial.toStdString(),view.config.step);
                reload();
                setStatus("ready",trText("Исходная модель исторического протокола восстановлена.","Initial historical model restored."));
                return;
            }
            emit relatedExperiment(study["name"].toString());
            return;
        }
        snapshot();session->reset();reload();
    });});
    connect(read,&QAction::triggered,this,[this]{guard([this]{ensureIdleChannel();snapshot();reload();});});
    connect(restore,&QPushButton::clicked,this,[this]{guard([this]{
        ensureIdleChannel();
        undoSnapshot();
    });});
    connect(recover,&QPushButton::clicked,this,[this]{guard([this]{
        ensureIdleChannel();
        const auto selected=saved->selectionModel()->selectedRows();
        require(selected.size()==1,trText("Выбери один запуск","Select a single run"));
        const int i=selected.first().row();
        const auto& run=runs.at(i);
        require(run.subject==context.componentClassName,trText("Другой тип компонента","Different component type"));
        require(!run.after.isEmpty(),trText("Нет конечной структуры","No final graph"));
        if(!run.dataset.rows.empty() && !confirmInputChange(patterns->data(),run.dataset.rows.front().seconds.size()))return;
        snapshot();session->restore(run.after.toStdString(),run.result.config.step);
        reload();patterns->replace(run.dataset);
        liveRun=i;
        displayRun(i);
        if(protocol->currentData()=="native"){
            const int frozenIdx=protocol->findData("frozen");
            protocol->setCurrentIndex(frozenIdx>=0?frozenIdx:0);
            setStatus("ready",trText("Загружена сохранённая структура · переключено из исторического протокола (для повтора с нуля нажми «Сначала»).",
                                     "Saved structure loaded · switched out of historical protocol (use Reopen to replay from scratch)."));
        }
    });});
    connect(report,&QPushButton::clicked,this,[this]{guard([this]{
        const auto path=filePath(filePath(project,"Experiments"),runId());
        saveReport(path);
        setStatus("saved",QDir::toNativeSeparators(path));
        QDesktopServices::openUrl(QUrl::fromLocalFile(path+"/report.html"));
    });});
    connect(open,&QAction::triggered,this,[this]{ guard([this]{
        ensureIdleChannel();
        const auto path=QFileDialog::getOpenFileName(this,trText("Эксперимент","Experiment"),project,"experiment.json (experiment.json)");
        if(!path.isEmpty()) openReport(QFileInfo(path).absolutePath());
    });});
    connect(patterns,&PatternDatasetWidget::changed,this,[this]{
        if(!patterns->data().rows.empty()) params->resizeInputs(int(patterns->data().rows.front().seconds.size()));
        discardCandidate();controls();
    });
    connect(patterns,&PatternDatasetWidget::picked,this,[this]{if(!busy())controls();});
    connect(saved,&QTableWidget::cellDoubleClicked,this,[this](int i,int){displayRun(i);monitor->tabs->setCurrentIndex(0);});
    auto compareRuns=[this]{
        auto selected=saved->selectionModel()->selectedRows();
        if(selected.size()==1) displayRun(selected.first().row());
        else controls();
        if(selected.size()<2){
            comparison->setText(trText("Выбери 2 или более запуска (Ctrl/Shift) для подробного сравнения и графиков сходимости",
                                       "Select 2 or more runs (Ctrl/Shift) for side-by-side metrics and convergence plots"));
            if(runsComparison)runsComparison->hide();
            return;
        }
        std::vector<int> idx;
        for(const auto& item:selected)idx.push_back(item.row());
        std::sort(idx.begin(),idx.end());
        const auto& base=runs.at(idx.front()).result;
        const auto& last=runs.at(idx.back()).result;
        const bool differentModes=std::any_of(idx.begin(),idx.end(),[&](int i){
            return !comparableModes(base,runs.at(i).result);
        });
        const auto caution=trText("Режимы обучения различаются или не записаны. Для таких пар Δ не вычисляется.",
            "Training modes differ or were not recorded. No delta for such pairs.");
        comparison->setText(differentModes?caution:trText("Сравнение %1 запусков   •   Δ времени %2 с   •   Δ итераций %3   •   Δ эффективных %4",
            "Comparing %1 runs   •   Δ time %2 s   •   Δ iterations %3   •   Δ effective %4")
            .arg(idx.size()).arg(num(last.seconds-base.seconds))
            .arg(int(last.history.size())-int(base.history.size())).arg(last.effective-base.effective));
        if(!runsComparison)return;
        experiments::ComparisonData data;
        QStringList rules;
        data.note=trText("Δ относительно запуска № %1.","Δ relative to run #%1.").arg(idx.front()+1);
        if(differentModes)data.note+=" "+caution;
        data.columns=QStringList{trText("Запуск","Run"),trText("Модель","Model"),trText("Время, с","Time, s"),
                      trText("Δ время, с","Δ time, s"),"N",trText("Эфф.","Eff."),"D","S",trText("Тест • по ID","Test by ID"),
                      trText("Правило","Rule")};
        const bool hasLearner=std::any_of(idx.begin(),idx.end(),[&](int i){return runs.at(i).subject=="NNeuronLearner";});
        if(hasLearner)data.columns<<trText("Режим Learner","Learner mode");
        experiments::ComparisonPlot dtPlot,duPlot;
        dtPlot.title=trText("Сходимость: ошибка времени Δt, мс","Convergence: timing error Δt, ms");
        duPlot.title=trText("Сходимость: ошибка амплитуды ΔU","Convergence: amplitude error ΔU");
        for(int rIndex:idx){
            const auto& r=runs.at(rIndex).result;
            const QString tag=QString("#%1 ").arg(rIndex+1)+qs(r.pattern.empty()?r.id:r.pattern);
            const auto test=evaluateTest(r,Rule(monitor->decision->currentIndex()));
            if(test.total && !rules.contains(test.name()))rules.append(test.name());
            const auto deltaText=comparableModes(base,r)?num(r.seconds-base.seconds):QString();
            data.rows.append(QStringList{tag,qs(r.backend),num(r.seconds),deltaText,
                              QString::number(r.history.size()),QString::number(r.effective),
                              numbers(r.finalStructure.lengths),numbers(r.finalStructure.synapses),test.score(),test.name()});
            if(hasLearner)data.rows.last()<<(runs.at(rIndex).subject=="NNeuronLearner"?learnerModeText(r.config):QString());
            if(!r.history.empty()){
                QVector<double> dt,du;
                dt.reserve(int(r.history.size()));du.reserve(int(r.history.size()));
                for(const auto& h:r.history){dt.append(1000.*h.maxTimeError());du.append(h.maxAmplitudeError());}
                dtPlot.names.append(tag);dtPlot.series.append(dt);
                duPlot.names.append(tag);duPlot.series.append(du);
            }
        }
        if(!dtPlot.series.empty()){data.plots.append(dtPlot);data.plots.append(duPlot);}
        if(!rules.isEmpty())
            data.note+=trText(" Тест • последний ответ каждого ID • "," Test • latest response per ID • ")+rules.join(" / ");
        runsComparison->display(data);
        runsComparison->show();
    };
    connect(saved,&QTableWidget::itemSelectionChanged,this,compareRuns);
    connect(monitor->decision,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,compareRuns]{
        if(currentRun<0)return;
        auto& run=runs.at(currentRun);
        run.testRule=Rule(monitor->decision->currentIndex());
        monitor->showResponses(run.result);
        if(saved->selectionModel()->selectedRows().size()>1)compareRuns();
    });
    monitor->responsePicked=[this](int i) {
        if(currentRun<0 || i<0 || i>=int(runs.at(currentRun).result.responses.size())) return;
        const auto& row=runs.at(currentRun).result.responses[i];
        if(row.trace.empty()){
            setStatus("ready",trText("Для этой записи не сохранены трассы (открой архив с включёнными полными трассами).",
                                     "No waveforms were saved for this response (save with full traces enabled)."));
            return;
        }
        monitor->setPresentation(true);monitor->setAcquisition(0);
        monitor->showTrace(row.trace,row.threshold,&row,&runs.at(currentRun).result.config);
        monitor->networkMap->showResponse(row);
    };
    monitor->retrain=[this](int row,int group){guard([&]{training(row,group);});};
    connect(datasetButton,&QPushButton::clicked,this,[this]{
        if(monitor->tabs->indexOf(leftPanel)>=0)monitor->tabs->setCurrentWidget(leftPanel);
        if(studyTabs)studyTabs->setCurrentIndex(0);
        patterns->findChild<QTableWidget*>("patterns")->setFocus();
    });
    const QStringList topics{"training-plots.html","training-results.html#structure","training-results.html#iterations",
        "training-results.html#recognition","training-parameters.html","training-results.html#archive"};
    for(int i=0;i<topics.size() && i<monitor->tabs->count();++i)
        monitor->tabs->widget(i)->setProperty("helpTopic",topics[i]);
    connect(monitor->tabs,&QTabWidget::currentChanged,this,[this](int i){
        if(i>=0)monitor->tabs->setProperty("helpTopic",monitor->tabs->widget(i)->property("helpTopic"));
    });
    monitor->tabs->setCurrentIndex(1);
    controls();
}
bool StructuralTrainingWorkspace::event(QEvent* e)
{
    if(e->type()==QEvent::Show && window()->objectName()=="ComponentGuiSecondaryHostWindow")
        QTimer::singleShot(0,this,[this]{
            auto* host=window();
            if(host->objectName()!="ComponentGuiSecondaryHostWindow" || host->property("structuralSized").toBool()) return;
            host->setProperty("structuralSized",true);
            if(host->width()<800 || host->height()<540)
            {
                auto bounds=QGuiApplication::primaryScreen()->availableGeometry().adjusted(0,0,-12,-46);
                host->resize(QSize(1160,730).boundedTo(bounds.size()));
                host->move(bounds.center()-host->rect().center());
            }
        });
    if(e->type()==QEvent::StyleChange || e->type()==QEvent::FontChange || e->type()==QEvent::ScreenChangeInternal ||
       e->type()==QEvent::Show || (e->type()==QEvent::DynamicPropertyChange && property("componentGuiQuickActionsHost").toBool()))
        QTimer::singleShot(0,this,[this]{arrange();});
    return UVisualControllerWidget::event(e);
}
void StructuralTrainingWorkspace::resizeEvent(QResizeEvent* event)
{
    UVisualControllerWidget::resizeEvent(event);
    arrange();
}
void StructuralTrainingWorkspace::arrange()
{
    auto* host=findChild<QWidget*>("ComponentGuiQuickActionsPanel");
    const int reserved=host ? qMax(host->width(),host->sizeHint().width())+14 : 0;
    const int top=host && width()-reserved<128 ? qMax(host->height(),host->sizeHint().height())+6 : 0;
    const int right=top?0:reserved;
    int selector=0;
    for(int i=0;i<protocol->count();++i)
        selector=qMax(selector,protocol->fontMetrics().horizontalAdvance(protocol->itemText(i))+54);
    const int available=width()-16;
    const bool stacked=available-right<selector+125;
    if(stacked!=stackedHeader){
        headline->removeWidget(protocol);
        headline->addWidget(protocol,stacked?1:0,stacked?0:1,1,stacked?2:1);
        stackedHeader=stacked;
    }
    headline->setContentsMargins(0,top,stacked?0:right,0);
    protocol->setFixedWidth(stacked?available:qMin(selector,available-right-90));
    const auto fullName=study.isEmpty()?context.componentClassName+"   /   "+context.componentLongName:
        study["title"].toString()+"   ·   "+context.componentClassName+"   /   "+context.componentLongName;
    title->setToolTip(fullName);
    title->setText(title->fontMetrics().elidedText(fullName,Qt::ElideMiddle,
                   qMax(40,available-right-(stacked?0:protocol->width()+8))));
    const int headHeight=qMax(32,protocol->sizeHint().height());
    title->setFixedHeight(headHeight);
    protocol->setFixedHeight(headHeight);
    describeProtocol();
    headline->invalidate();
    bool compact=width()<810;
    if(compact && monitor->tabs->indexOf(leftPanel)<0)
    {
        previousTab=monitor->tabs->currentIndex();
        monitor->tabs->addTab(leftPanel,trText("Паттерны","Patterns"));
    }
    if(!compact && monitor->tabs->indexOf(leftPanel)>=0)
    {
        if(monitor->tabs->currentWidget()==leftPanel) monitor->tabs->setCurrentIndex(monitor->tabs->isTabVisible(previousTab)?previousTab:1);
        monitor->tabs->removeTab(monitor->tabs->indexOf(leftPanel));
        panes->insertWidget(0,leftPanel);
        leftPanel->show();
        panes->setSizes(splitSizes.isEmpty()?QList<int>{380,width()-400}:splitSizes);
    }
    datasetButton->setVisible(compact);
    monitor->updateNavigation();
    // Geometry depends on available width and font metrics only. Never pack by
    // current caption, enabled state or progress of a running experiment.
    const int space=width()-16, gap=5;
    int lineHeight=32;
    QVector<int> widths;
    int visibleCount=0;
    for(auto* b:commands){
        if(b->isHidden()){widths<<0;continue;}
        ++visibleCount;
        b->ensurePolished();
        auto fm=b->fontMetrics();
        int label=fm.horizontalAdvance(b->text());
        if(b==pause)label=qMax(fm.horizontalAdvance(trText("Продолжить","Resume")),
                                fm.horizontalAdvance(trText("Пауза","Pause")));
        int arrow=b->menu()?b->style()->pixelMetric(QStyle::PM_MenuButtonIndicator,nullptr,b)+6:0;
        widths<<qMax(56,label+26+arrow);
        lineHeight=qMax(lineHeight,fm.height()+16);
    }
    int total=qMax(0,visibleCount-1)*gap+10;
    for(auto w:widths)total+=w;
    int x=0,y=0;
    // Keep the four run controls together; put results and utility
    // commands on a new line as a group when the full row does not fit.
    for(int i=0;i<commands.size();++i){
        if(commands[i]->isHidden())continue;
        const int group=i==4?8:i==8?10:i;
        int span=0;
        for(int j=i;j<group;++j)if(!commands[j]->isHidden())span+=widths[j]+(span?gap:0);
        if(x && ((i==4 && total>space) || (span<=space && x+span>space) || x+widths[i]>space)){
            x=0;y+=lineHeight+gap;
        }
        commands[i]->setGeometry(x,y,widths[i],lineHeight);
        x+=widths[i]+gap;
        if(i==3 || i==7)x+=5;
    }
    actions->setFixedHeight(y+lineHeight);
    int histHeight=0;
    if(historicalBar && historicalBar->isVisible()){
        int hx=0,hy=0,hLine=30;
        QList<QPushButton*> visibleHist;
        QVector<int> hw;
        for(auto* b:historicalCommands){
            if(b->isHidden())continue;
            b->ensurePolished();
            auto fm=b->fontMetrics();
            hw<<qMax(56,fm.horizontalAdvance(b->text())+24);
            hLine=qMax(hLine,fm.height()+14);
            visibleHist.append(b);
        }
        for(int i=0;i<visibleHist.size();++i){
            if(hx && hx+hw[i]>space){hx=0;hy+=hLine+gap;}
            visibleHist[i]->setGeometry(hx,hy,hw[i],hLine);
            hx+=hw[i]+gap;
        }
        histHeight=visibleHist.isEmpty()?0:(hy+hLine);
        historicalBar->setFixedHeight(histHeight);
    }
    // Keep room for a scrollable viewport even in a small dock. Qt otherwise
    // compresses the space between fixed widgets when a status message wraps.
    const int footerHeight=fontMetrics().lineSpacing()*2+6;
    statusLabel->setFixedHeight(footerHeight);
    setMinimumHeight(qMax(270,top+headHeight+(stacked?headHeight+4:0)+
                          actions->height()+histHeight+footerHeight+72+32));

}

QString StructuralTrainingWorkspace::componentGuiId() const { return "pulse.structural.training"; }
void StructuralTrainingWorkspace::setComponentContext(const UComponentGuiContext& value)
{
    if(loaded && context.channelIndex==value.channelIndex &&
       context.componentLongName==value.componentLongName && context.componentClassName==value.componentClassName &&
       project==projectPath(app)) return;
    if(!queue.empty()) cancel();
    loaded=false;
    rollback.clear();rollbackRun=-1;
    nativeInitial.clear();nativeStep=0;nativeRan=false;
    currentRun=liveRun=-1;
    runs.clear();
    saved->setRowCount(0);
    context=value;
    project=projectPath(app);configs=configPath(app);
    patterns->setDirectory(configs);
    patterns->setProjectDirectory(project);
    lastTraining={};
    session=std::make_unique<StructuralTrainingSession>(context.channelIndex,context.componentLongName.toStdString());
    guard([&]{
        reload();
        const auto file=filePath(project,"patterns.json");
        if(QFileInfo::exists(file)){
            // reload() already marked the model ready. A failed import must
            // not leave the default data enabled for saving over a bad file.
            loaded=false;
            patterns->openFile(file);
            loaded=true;
        }
        if(view.kind==ModelKind::Multiclass || view.kind==ModelKind::Spike)
        {
            ExperimentResult mapping;
            describeLayout(mapping,view,patterns->data());
            if(mapping.prototypeIds.size()==view.structures.size()) monitor->showNetwork(view,&mapping);
        }
    });
}
// First-generation study archives embedded personal attribution and internal
// file names. Update their presentation only, retaining the actual references,
// values, input hashes and study conditions captured at the time.
static QJsonObject displayStudy(QJsonObject card,const QString& configs)
{
    if(card.isEmpty() || card.contains("presentationVersion"))return card;
    auto paper=card["publication"].toObject();
    paper.remove("authors");
    paper["citation"]=paper["title"].toString()+" · "+paper["issue"].toString();
    if(!paper["doi"].toString().isEmpty())paper["citation"]=paper["citation"].toString()+" · DOI "+paper["doi"].toString();
    if(!paper["title"].toString().isEmpty())card["publication"]=paper;
    auto topic=card["topic"].toObject();
    topic.remove("text");
    card["topic"]=topic;
    card.remove("variant");
    TrainingCatalog installed;installed.root=configs;
    const auto catalog=installed.catalogue();
    for(auto item:catalog["articles"].toArray()){
        const auto current=item.toObject();
        if(current["id"]==topic["id"]){card["topic"]=current;break;}
    }
    for(auto item:catalog["projects"].toArray()){
        const auto current=item.toObject();
        if(current["name"]==card["name"] && current["protocol"]==card["protocol"]){
            card["variant"]=current["variant"];
            break;
        }
    }
    QJsonArray sources;
    for(const auto& item:card["references"].toArray()){
        auto ref=item.toObject();
        ref["source"]=ref["kind"]=="paper"?trText("Публикация","Publication"):
            ref["kind"]=="archive"?trText("Архивные данные","Archived data"):trText("Контрольный расчёт","Control run");
        ref.remove("note");
        sources.append(ref);
    }
    card["references"]=sources;
    return card;
}

void StructuralTrainingWorkspace::configureStudy(const QJsonObject& saved)
{
    if(saved.isEmpty())return;
    const auto card=displayStudy(saved,configs);
    study=card;
    study.remove("consoleStopped");
    study.remove("consolePartial");
    const auto paper=card["publication"].toObject(),topic=card["topic"].toObject();
    auto label=paper.isEmpty()?trText("Описание","Description"):trText("Статья","Article");
    if(!studyTabs){
        const int index=monitor->tabs->indexOf(patterns);
        auto sizes=panes->sizes();
        auto tabs=studyTabs=new QTabWidget;
        tabs->setObjectName("studyTabs");tabs->setProperty("helpTopic","training-history.html");
        if(index>=0)monitor->tabs->removeTab(index);
        else panes->replaceWidget(0,tabs);
        tabs->addTab(patterns,trText("Паттерны","Patterns"));
        tabs->addTab(new experiments::ExperimentArticleWidget,label);
        tabs->addTab(new experiments::ExperimentReferenceWidget,trText("Архив","Archive"));
        leftPanel=tabs;
        // QTabWidget owns the visibility of compact pages. Forcing show()
        // here leaves a second page painted over the current one.
        if(index>=0)monitor->tabs->addTab(tabs,trText("Паттерны","Patterns"));
        else {panes->setSizes(sizes);tabs->show();}
    }
    studyTabs->setTabText(1,label);
    auto article=static_cast<experiments::ExperimentArticleWidget*>(studyTabs->widget(1));
    article->setOpenLinks(false);
    article->setOpenExternalLinks(false);
    auto e=[](QJsonValue v){return v.toString().toHtmlEscaped();};
    auto html="<h3>"+e(card["title"])+"</h3><p>"+e(topic["text"])+"</p><p>"+e(card["variant"])+
        "</p><h4>"+trText("Возможности исследования","Further exploration")+"</h4><p>"+e(topic["task"])+"</p>";
    if(!paper.isEmpty()){
        html+="<h4>"+e(paper["title"])+"</h4><p>"+e(paper["abstract"])+"</p><p>"+e(paper["citation"])+
              "</p><p><a href='"+e(paper["url"])+"'>"+trText("Источник","Source")+"</a> · "+
              e(paper["experiments"].toObject()[topic["id"].toString()])+"</p>";
    }
    html+="<p><a href='"+e(card["bibliography"])+"'>NeuroModeler.ru</a></p>";
    if(card["protocol"].toInt()>0)html+="<p><a href='study:epoch-51-61'>Iris 51 → 61</a> · <a href='study:iris-mean'>"+
        trText("Средний паттерн","Mean pattern")+"</a></p>";
    if(card["protocol"].toInt()>0)
        html+="<p>"+trText("Обучение с нуля","Cold start")+
            " · <a href='study:Iris2022'>51 → 61</a> · <a href='study:IrisMean2022'>"+
            trText("Средний паттерн","Mean pattern")+"</a></p>";
    const auto readme=project+"/README.md";
    article->document()->setBaseUrl(QUrl::fromLocalFile(project+"/"));
    if(card.contains("presentationVersion") && QFileInfo::exists(readme)){
        QTextDocument doc;
        QString md=QString::fromUtf8(readFile(readme));
        md.remove(QRegularExpression("<!--.*?-->",QRegularExpression::DotMatchesEverythingOption));
        doc.setMarkdown(md);
        html+="<hr>"+doc.toHtml();
    }
    article->setHtml(html);
    article->disconnect(this);
    connect(article,&QTextBrowser::anchorClicked,this,[this](QUrl url){
        if(url.scheme()=="study")emit relatedExperiment(url.path());
        if(url.scheme()=="https" || url.scheme()=="http")QDesktopServices::openUrl(url);
    });
    static_cast<experiments::ExperimentReferenceWidget*>(studyTabs->widget(2))->display(card,trText("ru","en")=="ru");
    auto action=card["action"].toString();
    if(action=="pair"){
        protocol->setCurrentIndex(card["managed"].toInt()==2?4:5);
        patterns->selectRows({0,1});
    }else{
        if(!patterns->data().rows.empty())patterns->selectRows({0});
        if(action=="presetOnly")protocol->setCurrentIndex(2);
        if(action=="preset" || action=="presetOnly")params->start->setCurrentIndex(int(Initial::Analytical));
        if(action=="continue" || action=="check")params->start->setCurrentIndex(int(Initial::Existing));
    }
    if(action=="check")setStatus("ready",trText("Готовая структура. «Проверить» предъявит паттерн без обучения.",
                                                "Prepared neuron. Check presents the pattern without training."));
    if(action=="epochs" || action=="check"){
        QString key=action=="epochs"?"native":"frozen";
        if(protocol->findData(key)<0)
            protocol->addItem(action=="epochs"?trText("Исторический протокол","Historical protocol"):
                                               trText("Без изменения структуры","Frozen structure"),key);
        protocol->setCurrentIndex(protocol->findData(key));
    }
    setupComparison();
    if(action=="epochs" && session && session->modelTick()==0){
        nativeInitial=QByteArray::fromStdString(session->save());
        nativeStep=view.config.step;
        nativeRan=false;
    }
    if(!study.contains("baseline")){
        study["baseline"]=conditions(params->request(),patterns->data(),protocol->currentIndex(),view);
        auto link=project+"/catalog-link.json";
        if(QFileInfo::exists(link))writeFile(link,QJsonDocument(study).toJson());
    }
    updateComparison();controls();
    if(action=="epochs"||action=="pca"){monitor->tabs->setCurrentIndex(5);archiveSubTabs->setCurrentWidget(comparisonPage);}
    if(card["fromUnit"].toBool())setStatus("ready",trText("С единичной структуры · ","Unit graph · ")+
        params->compatibility->currentText()+trText(" · «Обучить» выполняет весь протокол"," · Train runs the full protocol"));
    title->setToolTip(card["title"].toString());
    arrange();monitor->updateNavigation();
}
void StructuralTrainingWorkspace::refreshFromModel(bool force)
{
    if(!session || !force || !queue.empty() || !app || !app->GetProjectOpenFlag()) return;
    if(!loaded) guard([this]{reload();});
}
void StructuralTrainingWorkspace::reload()
{
    const bool initialLoad=!loaded;
    stageProgress.clear();progress->setValue(0);
    liveRun=-1;
    view=session->inspect();
    arrange();

    params->load(view);
    patterns->setStep(view.config.step);
    if(initialLoad || patterns->data().rows.empty())
        patterns->replace(view.dataset,false);
    monitor->resetRanges();
    monitor->showNetwork(view);
    bool network=view.kind==ModelKind::Multiclass || view.kind==ModelKind::Spike || view.kind==ModelKind::PCA;
    if (initialLoad && (network || view.kind==ModelKind::Trainer))
    {
        if(network) {protocol->clear();protocol->addItem(trText("Все прототипы","All prototypes"));}
        else while(protocol->count()>2) protocol->removeItem(protocol->count()-1);
    }
    monitor->recognitionSubTabs->setTabEnabled(1,view.kind!=ModelKind::PCA);
    monitor->tabs->setTabEnabled(4,view.kind!=ModelKind::PCA);
    findChild<QWidget*>("networkSweep")->setVisible(network);
    sweepAxis->setEnabled(view.kind==ModelKind::Multiclass);
    if(view.kind!=ModelKind::Multiclass) sweepAxis->setCurrentIndex(0);
    monitor->updateNavigation();
    if(initialLoad && network)
    {
        monitor->signalsBox->setCurrentIndex(6);
        monitor->tabs->setCurrentIndex(1);
        monitor->structureSubTabs->setCurrentIndex(1);
    }
    loaded=true;
    candidate.reset();
    setStatus("ready",view.training?trText("Готово к обучению","Ready to train"):trText("Структура готова к проверке","Ready to verify"));
    controls();
}
void StructuralTrainingWorkspace::ensureIdleChannel() const
{
    require(app && session && app->GetProjectOpenFlag() && project==projectPath(app),
            trText("Конфигурация изменилась. Открой форму заново.","Project changed. Reopen this form."));
    auto owner=owners.value(context.channelIndex);
    require(!owner || owner==this,trText("В этом канале уже идёт другой эксперимент","Another experiment owns this channel"));
    require(!app->IsChannelStarted(context.channelIndex),
            trText("Сначала приостанови канал NeuroModeler","Pause the NeuroModeler channel first"));
}
void StructuralTrainingWorkspace::guard(const std::function<void()>& operation)
{
    try {operation();}
    catch(const std::exception& e){cancel();setStatus("error",QString::fromUtf8(e.what()));}
    catch(...){cancel();setStatus("error",trText("Сбой модели. Проверь журнал событий.","Model error. See the event log."));}
}
void StructuralTrainingWorkspace::describeProtocol()
{
    const QStringList ids{"single","independent","preset","compare","second","incremental"};
    const QStringList descriptions{
        trText("Одна основная обучающая строка. Обучение с выбранной начальной структуры и контрольный ответ.",
               "One target training row. Train from the selected initial structure, then check the response."),
        trText("Каждая выделенная обучающая строка запускается отдельно. Текущая структура заменяется единичной, перенос между строками исключён.",
               "One independent run per selected training row. An existing start is replaced by a unit structure."),
        trText("Один паттерн. Аналитическая начальная структура и проверка без дообучения.",
               "One pattern. Compute the analytical structure and check it without further training."),
        trText("Один паттерн. A — с единичной структуры, B — только приближение, C — приближение с обучением. После каждого варианта — проверка.",
               "One pattern. A trains from unit, B checks the preset alone, C continues training from the preset. Each has a control presentation."),
        trText("Две основные обучающие строки в порядке таблицы. Обучение первой, пять предъявлений второй (1 + 4), затем проверка обеих.",
               "Two target training rows in table order. Train the first, present the second five times (1 + 4), then verify both."),
        trText("Две основные обучающие строки в порядке таблицы. Learner продолжает с первой структуры. Проверяются новый ответ и сохранение первого.",
               "Two target training rows in table order. Continue from the first learned structure and check both acquisition and retention.")};
    const bool net=view.kind==ModelKind::Multiclass || view.kind==ModelKind::Spike || view.kind==ModelKind::PCA;
    for(int i=0;i<protocol->count();++i){
        QString id=protocol->itemData(i).toString(),hint;
        if(id=="native")hint=trText("Последовательность из конфигурации. Первичное обучение, затем этапы с проверкой 150 входов. Шаг останавливается после итерации или одного ответа.",
            "Sequence from the configuration. Initial training followed by stages with 150 checks each. Step stops after an iteration or one response.");
        else if(id=="frozen")hint=trText("Сохранённая структура. Для проверки без изменений используй «Проверить».",
            "Saved structure. Use Check to present inputs without changes.");
        else if(view.kind==ModelKind::PCA){id="pca";hint=trText("Контрольное воспроизведение готовой сети PCA через консоль. Новое преобразование здесь не обучается.",
            "Console replay of a saved PCA network. This view does not train a new transform.");}
        else if(net){id="network";hint=trText("Сеть использует все основные строки обучающей выборки. Отдельные прототипы можно выбрать на вкладке структуры.",
            "The network uses all target training rows. Select individual prototypes in Structure.");}
        else if(i<ids.size()){id=ids[i];hint=descriptions[i];}
        else continue;
        const QString label=protocol->itemText(i)+"\n"+hint;
        if(protocol->itemData(i,Qt::ToolTipRole)!=label){
            protocol->setItemData(i,label,Qt::ToolTipRole);
            protocol->setItemData(i,id,Qt::UserRole+1);
        }
    }
    const auto tip=protocol->currentData(Qt::ToolTipRole).toString();
    protocol->setToolTip(tip);protocol->setAccessibleDescription(tip);
    const auto key=protocol->currentData(Qt::UserRole+1).toString();
    protocol->setProperty("helpTopic","training-protocols.html#"+key);
    params->setProtocol(key);
    if(loaded && step)step->setProperty("help",key=="native"?
        trText("До следующей итерации или ответа (F10)","Next iteration or response (F10)"):
        trText("До следующей границы итерации (F10)","Advance to the next iteration boundary (F10)"));
}
void StructuralTrainingWorkspace::showSteps(bool active)
{
    if(!plannedJobs)return;
    const int n=std::min(plannedJobs,finishedJobs+int(active));
    stageProgress=trText("Этап %1/%2","Stage %1/%2").arg(n).arg(plannedJobs);
    if(active && !queue.empty()){
        const auto& job=queue.front();
        if(!job.training)stageProgress+=" · "+stageName(job.stage.toStdString());
        else if(job.stage.size()==1)stageProgress+=" · "+job.stage;
        if(started && job.training)stageProgress+=trText(" · итераций "," · iterations ")+QString::number(session->result().history.size());
    }
    double fraction=finishedJobs;
    if(active && started && !queue.empty() && !queue.front().training && checkWindow>0)
        fraction+=std::clamp(session->elapsed()/checkWindow,0.,1.);
    progress->setValue(int(1000*fraction/plannedJobs));
    progress->setToolTip(trText("Завершено этапов %1/%2","Completed stages %1/%2").arg(finishedJobs).arg(plannedJobs));
}
void StructuralTrainingWorkspace::setStatus(QString state,QString text)
{
    if(!stageProgress.isEmpty() && (state=="paused" || state=="running" || state=="complete" ||
       state=="stopping" || state=="stopped" || state=="limit"))text=stageProgress+"   ·   "+text;
    statusLabel->setText(text);
    statusLabel->setToolTip(text);
    statusLabel->setStyleSheet(state=="error"?"color:#be5225;font-weight:bold":"");
    if(statusLabel->property("state").toString()!=state)
    {
        statusLabel->setProperty("state",state);
        emit stateChanged(state);
    }
}
void StructuralTrainingWorkspace::controls()
{
    describeProtocol();
    bool idle=!busy();
    bool canTrain=loaded && view.kind!=ModelKind::PCA &&
                  (patterns->data().rows.empty() || patterns->data().rows.front().seconds.size()>=2);
    train->setEnabled(idle && canTrain);
    pause->setEnabled(!idle);pause->setText(paused?trText("Продолжить","Resume"):trText("Пауза","Pause"));
    stopButton->setEnabled(!idle);
    step->setEnabled(canTrain && (idle || paused));
    checkButton->setEnabled(loaded && idle && !view.training && view.kind!=ModelKind::PCA);
    restore->setEnabled(idle && !rollback.isEmpty());
    report->setEnabled(idle && currentRun>=0 && !runs.at(currentRun).after.isEmpty());
    repeat->setEnabled(canTrain && idle && !lastTraining.jobs.empty());
    apply->setEnabled(idle && candidate.has_value() && candidateRun==liveRun && liveRun==currentRun);
    saved->setEnabled(idle);criterion->setEnabled(idle);fpr->setEnabled(idle);sweepFactors->setEnabled(idle);
    patterns->setEnabled(!consoleProcess); params->setEnabled(!consoleProcess);
    const bool nativeActive=protocol->currentData()=="native";
    patterns->setReadOnly(!idle || nativeActive);
    params->setReadOnly(!idle || nativeActive);
    pause->setAccessibleName(pause->text());
    if(returnStepFocus && (paused || idle) && !stepping){
        if(actions->hasFocus() && step->isEnabled())step->setFocus(Qt::OtherFocusReason);
        returnStepFocus=false;
    }
    protocol->setEnabled(idle);
    auto* recover=findChild<QPushButton*>("restoreRun");
    const auto selected=saved->selectionModel()->selectedRows();
    const int row=selected.size()==1?selected.first().row():-1;
    const auto* record=row>=0 && row<int(runs.size())?&runs[row]:nullptr;
    const bool compatible=record && record->subject==context.componentClassName;
    recover->setEnabled(idle && loaded && compatible && !record->after.isEmpty());
    recover->setToolTip(record && !compatible?
        trText("Структура %1 несовместима с текущей моделью %2. Доступен просмотр.",
               "A %1 structure cannot be loaded into %2. Inspection is available.").arg(record->subject,context.componentClassName):
        !record?trText("Выбери один запуск","Select a single run"):QString());
    for(auto id:{"trainPrototype","testSplit","calibrate"})
        if(auto* w=findChild<QPushButton*>(id)) w->setEnabled(idle && loaded);
    for(auto id:{"testSplit","calibrate"})
        findChild<QPushButton*>(id)->setEnabled(idle && loaded && !view.training);
    if(auto* tp=findChild<QPushButton*>("trainPrototype")){
        const bool ok=idle && loaded && !view.training && view.kind==ModelKind::Multiclass;
        tp->setEnabled(ok);
        tp->setToolTip(ok?trText("Пересобрать выбранный прототип или класс, сохранив остальные","Retrain the selected prototype or class while keeping others")
                         :trText("Доступно для обученного NClassifier","Available for a trained NClassifier"));
    }
    sweepAxis->setEnabled(idle && view.kind==ModelKind::Multiclass);
    more->setEnabled(loaded && idle);
    for(auto* action:more->menu()->actions())action->setEnabled(idle && loaded);
    historicalControls();
    QString trainScope,checkScope;
    if(loaded && idle){
        const auto& rows=patterns->data().rows;
        const auto sel=patterns->selection();
        const bool net=view.kind==ModelKind::Multiclass || view.kind==ModelKind::Spike;
        if(protocol->currentData()=="native"){
            trainScope=trText("Будет выполнен сохранённый исторический протокол","Will run the saved historical protocol");
        }else if(net){
            int trCount=0;QSet<QString> cls;
            for(const auto& r:rows)if(r.split==Split::Train && r.role==Role::Target){++trCount;cls.insert(qs(r.label));}
            trainScope=trText("Сеть: %1 обучающих строк / %2 кл.","Network: %1 training rows / %2 classes").arg(trCount).arg(cls.size());
        }else if(!sel.empty()){
            const int m=protocol->currentIndex();
            QStringList ids;
            for(int i=0;i<int(sel.size()) && i<3;++i)ids<<"#"+qs(rows.at(sel[i]).id);
            if(sel.size()>3)ids<<"…";
            trainScope=(m>=4 && sel.size()!=2)?trText("Для этого протокола выбери 2 строки (сейчас %1)","Select 2 rows for this protocol (now %1)").arg(sel.size()):
                       (m!=1 && m<4 && sel.size()!=1)?trText("Для этого протокола выбери 1 строку (сейчас %1)","Select 1 row for this protocol (now %1)").arg(sel.size()):
                       trText("Будет обучено: %1 (%2)","Will train: %1 (%2)").arg(sel.size()).arg(ids.join(", "));
        }else{
            trainScope=trText("Выбери строку в таблице паттернов","Select a row in the pattern table");
        }
        checkScope=sel.empty()?trText("Выбери строки в таблице паттернов","Select rows in the pattern table"):
                   trText("Будет проверено выделенных строк: %1","Will check selected rows: %1").arg(sel.size());
    }
    for(auto* b:commands){
        QString reason;
        if(!b->isEnabled()){
            if(!loaded) reason=trText("Нет активной модели","No active model");
            else if(!idle) reason=b==step?trText("Дождитесь паузы","Wait for a pause"):trText("Завершите текущий эксперимент","Finish the current run");
            else if(b==pause || b==stopButton)reason=trText("Расчёт не запущен","No running experiment");
            else if(b==report)reason=trText("Нет готового результата","No completed result");
            else if(b==repeat || b==restore)reason=trText("Нет предыдущего запуска","No previous run");
            else if(protocol->currentData()=="frozen" && (b==train || b==step))
                reason=trText("Выбран протокол «Без изменения структуры». Используй «Проверить» или выбери другой протокол сверху.",
                              "Frozen structure protocol selected. Use Check or pick another protocol above.");
            else if(view.kind==ModelKind::PCA && (b==train || b==step || b==checkButton))
                reason=trText("Для PCA используется кнопка «Контроль в консоли» ниже.","Use Run console below for PCA replay.");
            else if(nativeActive && (b==train || b==step) && session && session->modelTick()>0 && nativeInitial.isEmpty())
                reason=trText("Исторический запуск завершён или остановлен. Нажми «Сначала» для повтора или «Исследовать свободно».",
                              "Historical run finished or stopped. Click Reopen to run again or Explore freely.");
            else reason=trText("Недоступно в текущем режиме модели","Unavailable in this model state");
        }
        auto hint=b->property("help").toString();
        if(reason.isEmpty() && b==train && !trainScope.isEmpty())hint=trainScope+"\n"+hint;
        if(reason.isEmpty() && b==checkButton && !checkScope.isEmpty())hint=checkScope+"\n"+hint;
        b->setToolTip(reason.isEmpty()?hint:reason+"\n"+hint);
        b->setAccessibleDescription(b->toolTip());
    }
}
void StructuralTrainingWorkspace::releaseChannel()
{
    if(owners.value(context.channelIndex)==this) owners.remove(context.channelIndex);
}
void StructuralTrainingWorkspace::stopExperiment()
{
    if(!busy())return;
    cancel();
    // Closing a project must wait for the same final read as the Stop button.
    if(consoleProcess)consoleProcess->waitForFinished(2000);
}
void StructuralTrainingWorkspace::cancel()
{
    timer->stop();
    if(consoleProcess){
        if(consoleStopping)return;
        consoleStopping=true;
        stopButton->setEnabled(false);
        for(auto* poll:consoleProcess->findChildren<QTimer*>())poll->stop();
        setStatus("stopping",trText("Остановка консоли. Читаю последние ответы.",
                                    "Stopping the console. Reading final responses."));
        consoleProcess->kill();
        return;
    }
    if(busy())setStatus("stopping",trText("Остановка. Обновляю результаты.","Stopping. Updating results."));
    if(nativeRunning){
        try{finishHistorical(false);}
        catch(const std::exception& e){releaseChannel();nativeRunning=false;controls();setStatus("error",QString::fromUtf8(e.what()));}
        return;
    }
    if(session && (started || session->phase()==Phase::Checking) && app->GetProjectOpenFlag() && project==projectPath(app) && !app->IsChannelStarted(context.channelIndex))
    {
        try
        {
            bool interrupted=session->phase()==Phase::Training;
            session->stop();
            view=session->inspect();
            if(interrupted && liveRun>=0)
            {
                auto& run=runs.at(liveRun);
                auto id=run.result.id;
                run.result=session->result();
                run.result.id=id;
                run.trained=view;
                if(!view.structures.empty()) run.result.finalStructure=view.structures.front();
                run.after=QByteArray::fromStdString(session->save());
                run.finalModel=QByteArray::fromStdString(session->save(true));
                refreshRuns();
            }
        }
        catch(...) { loaded=false; }
    }
    if(!queue.empty()){
        // An interrupted presentation is not a response. Publish only the
        // previously completed rows, even when the last queued job never ran.
        if(loaded && finishedJobs && currentRun>=0 && !queue.front().training){
            try{completeRun();}
            catch(const std::exception& e){
                releaseChannel();queue.clear();calibration.clear();started=paused=stepping=false;
                controls();setStatus("error",QString::fromUtf8(e.what()));return;
            }
        }
        showSteps(false);
    }
    releaseChannel();
    queue.clear();calibration.clear();started=paused=stepping=false;
    thresholdInfo->setText(trText("Используется только калибровочная выборка. Тестовые строки зарезервированы для проверки.",
        "Calibration rows only. Test rows are reserved for evaluation."));
    setStatus("stopped",trText("Остановлено. Можно запустить заново или вернуть предыдущую структуру.","Stopped. You can start again or restore the previous graph."));
    controls();
}
void StructuralTrainingWorkspace::snapshot()
{
    rollback=QByteArray::fromStdString(session->save());
    rollbackDataset=patterns->data();
    rollbackStep=session->inspect().config.step;
    rollbackRun=liveRun;
}
void StructuralTrainingWorkspace::undoSnapshot()
{
    auto target=rollback;
    auto dataset=rollbackDataset;
    double step=rollbackStep;
    int index=rollbackRun;
    snapshot();
    if(study["action"]=="epochs" && protocol->currentData()=="native"){
        QDir dir(project);
        for(const auto& outFile:dir.entryList({"output_data*.txt"},QDir::Files))
            QFile::remove(dir.filePath(outFile));
    }
    session->restore(target.toStdString(),step);
    reload();
    patterns->replace(dataset,false);
    liveRun=index;
    if(index>=0) displayRun(index);
}

void StructuralTrainingWorkspace::training(int row,int group)
{
    if(protocol->currentData()=="native"){startHistorical(0);return;}
    ensureIdleChannel();
    require(queue.empty(),"Busy");
    const auto& data=patterns->data();
    const auto selected=patterns->selection();
    data.validate();
    if(view.kind==ModelKind::Spike)requireSpikePrototypes(data);
    auto request=params->request();
    discardCandidate();
    auto response=[&](const SpikePattern& p,QString stage,bool finish) {
        auto neutral=study.value("neutral").toObject();
        if(stage=="control" && !neutral.isEmpty())
            queue.push_back({{},p,"neutral",neutral["threshold"].toDouble()});
        queue.push_back({{},p,stage,request.config.threshold,finish});
    };
    if(view.kind==ModelKind::Multiclass || view.kind==ModelKind::Spike)
    {
        for(auto& pattern:data.rows)
            if(pattern.split==Split::Train && pattern.role==Role::Target) request.examples.push_back(pattern);
        require(!request.examples.empty(),trText("Нет обучающих строк","No training rows"));
        if(row>=0 || group>=0)
        {
            require(!view.training && request.config.learner==view.config.learner &&
                    request.config.addedResistance==view.config.addedResistance &&
                    request.examples.size()==view.structures.size(),
                trText("После смены структуры сети или синапсов обучи все прототипы",
                       "Retrain all prototypes after changing the network layout or synapses"));
        }
        if(row>=0) request.selectedRows={row};
        else if(group>=0)
        {
            activateLiveRun();
            auto& counts=runs.at(liveRun).result.counts;
            int first=0;
            for(int j=0;j<group;++j) first+=counts.at(j);
            for(int j=0;j<counts.at(group);++j) request.selectedRows.push_back(first+j);
        }
        queue.push_back({request,{},"network"});
        response(request.examples.front(),"control",true);
    }
    else
    {
        const int mode=protocol->currentIndex();
        if(view.kind==ModelKind::Trainer && !view.training && request.initial==Initial::Existing)
            require(false,trText("NNeuronTrainer не дообучает уже обученную структуру. Выбери «Единичная» в Параметрах или «Ещё → Сбросить модель».",
                                 "NNeuronTrainer cannot resume an already trained structure. Choose Unit in Parameters or More → Reset model."));
        require(!selected.empty(),trText("Выбери паттерн","Select a pattern"));
        if(mode>=4) require(selected.size()==2,trText("Выбери два паттерна в порядке обучения",
            "Select two patterns in training order"));
        else if(mode!=1) require(selected.size()==1,trText("Выбери один паттерн или серию экспериментов",
            "Select one pattern or choose independent runs"));
        for(int i:selected)
        {
            const auto& example=data.rows.at(i);
            require(example.split==Split::Train && example.role==Role::Target,
                trText("Для обучения нужны основные строки обучающей выборки","Use target rows of the training split"));
        }
        for(int i:selected)
        {
            const auto& example=data.rows.at(i);
            auto add=[&](Initial init,bool learn) {
                auto job=request;
                job.initial=init;
                job.train=learn;
                job.examples={example};
                job.config.preset=init==Initial::Analytical;
                queue.push_back({job,{},init==Initial::Analytical?learn?"C":"B":"A"});
                response(example,"control",true);
            };
            if(mode>=4)
            {
                add(request.initial,true);
                request.initial=Initial::Existing;
                request.additional=mode==4?2:3;
                request.examples={example,data.rows.at(selected[1])};
                queue.push_back({request,{},"continue"});
                response(example,"prior",false);
                response(request.examples.back(),"additional",true);
                break;
            }
            if(mode==3) {add(Initial::Unit,true);add(Initial::Analytical,false);add(Initial::Analytical,true);}
            else if(mode==2) add(Initial::Analytical,false);
            else add(mode==1 && request.initial==Initial::Existing?Initial::Unit:request.initial,true);
        }
    }
    snapshot();
    // Capture the complete request before the first tick. Editing the table
    // or the verification window later must not change any stage of Repeat.
    for(auto& job:queue) if(!job.training){
        job.window=job.stage=="neutral"?study["neutral"].toObject()["window"].toDouble():params->window();
        job.output=request.config.outputThreshold;
    }
    lastTraining.jobs.assign(queue.begin(),queue.end());
    lastTraining.dataset=data;
    lastTraining.before=rollback;
    lastTraining.step=rollbackStep;
    lastTraining.conditions=conditions(params->request(),data,protocol->currentIndex(),view);
    monitor->tabs->setCurrentIndex(0);
    schedule();
}
void StructuralTrainingWorkspace::validatePanel(const PatternDataset& dataset,const SavedExperiment& run) const
{
    validateEvaluation(dataset,view,&run);
}

void StructuralTrainingWorkspace::verify(bool testSet)
{
    ensureIdleChannel();
    require(view.kind!=ModelKind::Learner || view.config.compatibility==params->compatibility->currentIndex(),
            trText("После смены режима сначала выполни обучение или верни прежний режим.",
                   "Train in the new mode first or restore the original mode."));
    require(!view.training && queue.empty(),trText("Сначала закончи обучение","Finish training first"));
    validateEvaluation(patterns->data(),view,liveRun>=0?&runs.at(liveRun):nullptr);
    const auto selected=patterns->selection();
    int index=0;
    for(const auto& row:patterns->data().rows)
    {
        if(testSet?row.split==Split::Test:std::find(selected.begin(),selected.end(),index)!=selected.end())
        {
            auto neutral=study.value("neutral").toObject();
            if(!testSet && !neutral.isEmpty() && study["action"]=="check" && qs(row.id)==study["target"].toString())
                queue.push_back({{},row,"neutral",neutral["threshold"].toDouble()});
            queue.push_back({{},row,testSet?"test":"check",params->threshold()});
        }
        ++index;
    }
    require(!queue.empty(),trText("Нет строк для проверки","No patterns to check"));
    snapshot();
    activateLiveRun();
    queue.back().finish=true;
    monitor->tabs->setCurrentIndex(3);
    monitor->recognitionSubTabs->setCurrentIndex(0);
    schedule();
}
void StructuralTrainingWorkspace::calibrate()
{
    ensureIdleChannel();
    require(view.kind!=ModelKind::Learner || view.config.compatibility==params->compatibility->currentIndex(),
            trText("После смены режима сначала выполни обучение или верни прежний режим.",
                   "Train in the new mode first or restore the original mode."));
    require(!view.training && queue.empty(),trText("Сначала закончи обучение","Finish training first"));
    const auto& data=patterns->data();
    validateEvaluation(data,view,liveRun>=0?&runs.at(liveRun):nullptr);
    calibration.clear();candidate.reset();
    scores->setRowCount(0);
    thresholdInfo->setText(trText("Измерение без выходного импульса","Measuring below firing threshold"));
    networkCalibration=view.kind==ModelKind::Multiclass || view.kind==ModelKind::Spike;
    tuneOutput=networkCalibration && sweepAxis->currentIndex()==1;
    // A sweep must leave the other threshold on the trained model intact,
    // including when a different value has been typed for a future run.
    candidateOutput=tuneOutput?params->outputThreshold():view.config.outputThreshold;
    candidateBase=tuneOutput?candidateOutput:params->threshold();
    if(networkCalibration)
    {
        thresholdInfo->setText(trText("Проверка выходов сети на калибровочных строках","Evaluating network on the calibration split"));
        const auto base=candidateBase;
        for(const auto& token:sweepFactors->text().simplified().split(' '))
        {
            double v=number(token)*base;
            require(v>0 && qIsFinite(v),trText("Нужен положительный множитель","Use positive factors"));
            for(auto& row:data.rows)
                if(row.split==Split::Calibration)
                    queue.push_back({{},row,"network-calibration",tuneOutput?view.config.threshold:v,false,tuneOutput?v:candidateOutput});
        }
    }
    else for(auto& row:data.rows)
        if(row.split==Split::Calibration)
            queue.push_back({{},row,"calibration",params->request().config.trainingThreshold});
    require(!queue.empty(),trText("Нет калибровочных строк","No calibration rows"));
    snapshot();
    activateLiveRun();
    candidateRun=liveRun;
    schedule();
}
void StructuralTrainingWorkspace::discardCandidate()
{
    if(!candidate)return;
    candidate.reset();
    apply->setEnabled(false);
    scores->setRowCount(0);
    thresholdInfo->setText(trText("Условия изменились. Подбери порог заново.","Settings changed. Recalculate the threshold."));
}
QString StructuralTrainingWorkspace::thresholdChange() const
{
    const QString target=networkCalibration?sweepAxis->currentText():trText("Рабочий порог","Recognition threshold");
    const auto previous=tuneOutput?view.config.outputThreshold:view.config.threshold;
    return QString("%1 • %2 → %3").arg(target,num(previous,12),num(tuneOutput?candidateOutput:*candidate,12));
}
void StructuralTrainingWorkspace::estimate()
{
    const auto& labels=runs.at(currentRun).result.labels;
    auto values=sweep(calibration,labels.empty()?"":labels.front());
    const auto best=choose(values,Criterion(criterion->currentIndex()),fpr->value()*.01);
    showScores(values,best.threshold);
    for(auto& r:calibration) queue.push_back({{},r.pattern,"confirm",best.threshold});
    queue.back().finish=true;
    thresholdInfo->setText(trText("Проверка по реальным импульсам","Verifying actual spikes")+" • "+num(best.threshold));
}
void StructuralTrainingWorkspace::showScores(const std::vector<ThresholdScore>& values,double best)
{
    scores->setRowCount(int(values.size()));
    for(int i=0;i<int(values.size());++i)
    {
        auto& v=values[i];
        cell(scores,i,0,num(v.threshold,10));cell(scores,i,1,QString::number(v.tp));
        cell(scores,i,2,QString::number(v.tn));cell(scores,i,3,QString::number(v.fp));
        cell(scores,i,4,QString::number(v.fn));cell(scores,i,5,num(v.balanced()));
        if(v.threshold==best){
            for(int j=0;j<scores->columnCount();++j){
                auto* item=scores->item(i,j);
                item->setBackground(scores->palette().highlight());
                item->setForeground(scores->palette().highlightedText());
            }
            scores->scrollToItem(scores->item(i,0));
        }
    }
    scores->resizeColumnsToContents();
 }
void StructuralTrainingWorkspace::scoreNetwork()
{
    const auto& labels=runs.at(currentRun).result.labels;
    std::vector<ThresholdScore> scores;
    for(const auto& record:calibration)
    {
        const auto value=tuneOutput?record.outputThreshold:record.threshold;
        if(scores.empty() || scores.back().threshold!=value) scores.push_back({value});
        auto& total=scores.back();
        for(int i=0;i<int(labels.size());++i)
        {
            const bool positive=record.pattern.role==Role::Target && record.pattern.label==labels[i];
            const bool spike=!record.outputs.at(i).rises.empty();
            if(spike) ++(positive?total.tp:total.fp);
            else ++(positive?total.fn:total.tn);
        }
    }
    require(!scores.empty() && scores[0].tp+scores[0].fn && scores[0].tn+scores[0].fp,
        trText("В калибровке нужны примеры классов и фон","Calibration needs positive and negative examples"));
    showScores(scores,-1);
    auto best=choose(scores,Criterion(criterion->currentIndex()),fpr->value()*.01);
    showScores(scores,best.threshold);
    candidate=tuneOutput?view.config.threshold:best.threshold;
    if(tuneOutput) candidateOutput=best.threshold;
    thresholdInfo->setText(thresholdChange()+trText(" • По каждому выходу отдельно • BA %1",
        " • One versus rest per output • BA %1").arg(num(best.balanced())));
}
void StructuralTrainingWorkspace::activateLiveRun()
{
    if(liveRun<0) addRun();
    currentRun=liveRun;
}

void StructuralTrainingWorkspace::schedule()
{
    started=false;paused=false;stepping=false;
    repeating=false;
    plannedJobs=int(queue.size());finishedJobs=0;
    if(!queue.empty() && queue.front().stage=="calibration")plannedJobs*=2;
    if(!nativeRunning){stageProgress.clear();showSteps(true);}
    owners.insert(context.channelIndex,this);
    uiTime.start();timer->start();
    setStatus("running",trText("Подготовка","Preparing"));
    controls();
}
void StructuralTrainingWorkspace::addRun()
{
    SavedExperiment record;
    const bool trainingJob=!queue.empty() && queue.front().training.has_value();
    record.dataset=trainingJob?lastTraining.dataset:patterns->data();
    if(trainingJob){
        record.conditions=lastTraining.conditions;
        record.conditions["initial"]=int(queue.front().training->initial);
    }
    if(!study.isEmpty()){
        record.study=study;record.console=consoleStages;
        if(!trainingJob)record.conditions=conditions(params->request(),record.dataset,protocol->currentIndex(),view);
        if(trainingJob){
            auto& job=*queue.front().training;
            // Only a study with a designated target can train on the wrong first example.
            const auto target=study.value("target").toString();
            if(!target.isEmpty() && !job.examples.empty() && qs(job.examples.front().id)!=target)
                record.conditions["dataset"]="other";
        }
    }
    record.testRule=Rule(monitor->decision->currentIndex());
    record.subject=context.componentClassName;
    record.before=QByteArray::fromStdString(session->save());
    record.initialModel=QByteArray::fromStdString(session->save(true));
    record.trained=view;
    record.result.id=runId().toStdString();
    record.result.backend=context.componentClassName.toStdString();
    record.result.config=view.config;
    record.result.complete=!view.training;
    describeLayout(record.result,view,record.dataset);
    if(!view.structures.empty()) record.result.initial=record.result.finalStructure=view.structures.front();
    runs.push_back(std::move(record));
    currentRun=liveRun=int(runs.size())-1;
}
void StructuralTrainingWorkspace::beginJob()
{
    auto& job=queue.front();
    if(job.training)
    {
        monitor->resetRanges();
        addRun();
        try {session->begin(*job.training);}
        catch(...)
        {
            auto failed=runs.back().before;
            runs.pop_back();
            liveRun=currentRun=-1;
            session->restore(failed.toStdString(),view.config.step);
            view=session->inspect();
            throw;
        }
        auto& run=runs.at(currentRun);
        run.initialModel=QByteArray::fromStdString(session->save(true));
        monitor->showResult(session->result());
        monitor->showNetwork(session->inspect(),&session->result());
    }
    else
    {
        const double duration=job.window>0?job.window:job.stage=="neutral"?study["neutral"].toObject()["window"].toDouble():job.stage=="panel"?.6:params->window();
        monitor->setPresentation(true);
        monitor->setAcquisition(0);
        checkWindow=duration;
        session->present(job.row,job.threshold,duration,job.stage.toStdString(),job.output>0?job.output:params->outputThreshold());
    }
    started=true;
}
void StructuralTrainingWorkspace::tick()
{
    if(nativeRunning){tickHistorical();return;}
    if(queue.empty() || paused) return;
    ensureIdleChannel();
    if(!started) beginJob();
    QElapsedTimer batch;
    batch.start();
    while(batch.elapsed()<12 && (session->phase()==Phase::Training || session->phase()==Phase::Checking))
    {
        session->tick();
        if(stepping && session->phase()==Phase::Training && int(session->result().history.size())>stepFrom)
        {
            timer->stop();stepping=false;paused=true;
            monitor->showResult(session->result(),&session->current().trace);
            showSteps(true);
            setStatus("paused",trText("Пауза после итерации ","Paused after iteration ")+QString::number(stepFrom+1));
            controls();return;
        }
    }
    if(session->phase()==Phase::Limit || session->phase()==Phase::Complete) { finishJob(); return; }
    if(uiTime.elapsed()<125) return;
    uiTime.restart();
    auto& job=queue.front();
    if(job.training)
    {
        monitor->showResult(session->result(),&session->current().trace);

    }
    else
    {
        monitor->showTrace(session->response().trace,job.threshold);

    }
    showSteps(true);
    setStatus("running",(job.training?trText("Обучение","Training"):trText("Проверка","Checking"))+
        "  •  "+(job.training?qs(job.training->examples.front().id):qs(job.row.id))+
        "  •  "+elapsedText(session->elapsed())+"  •  "+(job.training?trText("Лимит ","Limit ")+elapsedText(job.training->config.limit):elapsedText(checkWindow)));
}
void StructuralTrainingWorkspace::finishJob()
{
    const auto job=queue.front();
    queue.pop_front();started=false;
    auto& run=runs.at(currentRun);
    if(job.training)
    {
        auto id=run.result.id;
        run.result=session->result();
        run.result.id=id;
        if(job.training->additional && currentRun>0)
        {
            const auto& previous=runs.at(currentRun-1).result.responses;
            if(!previous.empty())
            {
                auto baseline=previous.front();
                baseline.stage="before";
                run.result.responses.push_back(std::move(baseline));
            }
        }
        view=session->inspect();
        run.trained=view;
        run.after=QByteArray::fromStdString(session->save());
        run.finalModel=QByteArray::fromStdString(session->save(true));
        monitor->showResult(run.result);
        monitor->showNetwork(view,&run.result);
        if(session->phase()==Phase::Limit)
        {
            cancel();refreshRuns();
            setStatus("limit",trText("Достигнут лимит. Обучение не завершилось.","Time limit reached. Training incomplete."));
            return;
        }
    }
    else
    {
        auto response=session->response();
        monitor->setAcquisition(finishedJobs+1);
        monitor->showTrace(response.trace,response.threshold,&response,&run.result.config);
        if(job.stage=="network-calibration")
        {
            calibration.push_back(response);
            if(queue.empty()) scoreNetwork();
        }
        if(job.stage=="calibration")
        {
            calibration.push_back(response);
            if(queue.empty()) estimate();
        }
        if(job.stage=="confirm" && queue.empty())
        {
            int correct=0,fp=0,negative=0;
            auto classify=[&](const PatternResponse& r) {
                const bool positive=r.pattern.role==Role::Target && (run.result.labels.empty() || r.pattern.label==run.result.labels[0]);
                const bool fired=!r.decision().empty();
                correct+=positive==fired;fp+=!positive && fired;negative+=!positive;
            };
            auto& responses=run.result.responses;
            for(size_t k=1;k<calibration.size();++k) classify(responses.at(responses.size()-k));
            classify(response);
            if(criterion->currentIndex()!=2 || fp<=negative*fpr->value()*.01) candidate=job.threshold;
            thresholdInfo->setText(trText("Реальная проверка • верно %1 из %2, ложных %3. Кандидат %4.",
                "Actual spikes • correct %1 of %2, false positives %3. Candidate %4.")
                .arg(correct).arg(calibration.size()).arg(fp).arg(num(job.threshold,10))+
                (candidate?" "+thresholdChange():QString()));
        }
        run.path.clear();
        run.result.responses.push_back(std::move(response));
        if(job.finish || queue.empty()) completeRun();
    }
    ++finishedJobs;
    showSteps(!queue.empty());
    if(queue.empty())
    {
        releaseChannel();
        timer->stop();stepping=paused=false;
        progress->setValue(1000);
        const auto& r=run.result;
        setStatus("complete",(repeating?trText("Повтор по снимку • ","Repeated from snapshot • "):QString())+
            trText("Готово   •   обучение %1   •   итераций %2   •   эффективных %3",
            "Complete   •   training %1   •   iterations %2   •   effective %3")
            .arg(elapsedText(r.seconds)).arg(r.history.size()).arg(r.effective)+
            (view.normalizationLimited?trText("   •   достигнут предел нормализации","   •   normalization limited"):""));
        controls();
        emit experimentFinished(qs(r.id));
    }
}
void StructuralTrainingWorkspace::completeRun()
{
    auto& run=runs.at(currentRun);

    if(run.after.isEmpty())
    {
        run.after=QByteArray::fromStdString(session->save());
        run.finalModel=QByteArray::fromStdString(session->save(true));
    }
    view=session->inspect();
    monitor->showResponses(run.result);
    refreshRuns();updateComparison();
}
void StructuralTrainingWorkspace::refreshRuns()
{
    QSignalBlocker block(saved);
    saved->setRowCount(int(runs.size()));
    for(int i=0;i<int(runs.size());++i)
    {
        auto& r=runs[i].result;
        cell(saved,i,0,qs(r.pattern));
        cell(saved,i,1,qs(r.backend));
        cell(saved,i,2,r.config.preset?trText("Расчёт","Preset"):numbers(r.initial.lengths));
        cell(saved,i,3,r.complete?num(r.seconds):"≥ "+num(r.seconds));
        cell(saved,i,4,QString::number(r.history.size()));cell(saved,i,5,QString::number(r.effective));
        cell(saved,i,6,numbers(r.finalStructure.lengths));cell(saved,i,7,numbers(r.finalStructure.synapses));
    }
    saved->resizeColumnsToContents();
    saved->selectRow(currentRun);
    controls();
}
void StructuralTrainingWorkspace::displayRun(int i)
{
    if(i<0 || i>=int(runs.size())) return;
    if(i!=currentRun)monitor->resetRanges();
    currentRun=i;
    const auto& r=runs[i].result;
    monitor->showResult(r);
    if(!runs[i].trained.structures.empty()) monitor->showNetwork(runs[i].trained,&r);
    monitor->showResponses(r);updateComparison();
    if(!r.responses.empty()){
        monitor->setPresentation(true);monitor->setAcquisition(0);
        monitor->showTrace(r.responses.back().trace,r.responses.back().threshold,&r.responses.back(),&r.config);
    }
    controls();
}
void StructuralTrainingWorkspace::saveReport(const QString& path)
{
    require(currentRun>=0 && !runs.at(currentRun).after.isEmpty(),trText("Нет эксперимента","No experiment"));
    runs.at(currentRun).testRule=Rule(monitor->decision->currentIndex());
    saveExperiment(runs.at(currentRun),path,fullTraces->isChecked());
    emit archiveSaved(filePath(path,"experiment.json"));
}
void StructuralTrainingWorkspace::openReport(const QString& path)
{
    runs.push_back(loadExperiment(path));
    currentRun=int(runs.size())-1;
    auto& run=runs.at(currentRun);
    run.study=displayStudy(run.study,configs);
    monitor->decision->setCurrentIndex(int(run.testRule));
    if(!run.study.isEmpty() && study.isEmpty())configureStudy(run.study);
    refreshRuns();displayRun(currentRun);
    monitor->tabs->setCurrentIndex(5);
    archiveSubTabs->setCurrentIndex(0);
    if(run.subject=="NNeuronLearner" && run.subject==context.componentClassName)
        setStatus("ready",trText("Открыт архив. ","Archive open. ")+learnerModeText(run.result.config));
    else if(run.subject!=context.componentClassName)
        setStatus("ready",trText("Открыт архив другого типа (%1). Просмотр доступен; загрузка структуры требует совместимой модели.",
            "Opened an archive of another component (%1). Inspection works; loading the structure requires a matching model.").arg(run.subject));
    else
        setStatus("ready",trText("Открыт архив. Для восстановления выбери загрузку структуры.",
            "Archive open. Use Load selected structure to restore it."));
}

QByteArray StructuralTrainingWorkspace::suspendForDesign()
{
    if(!loaded)return {};
    if((!queue.empty() || nativeRunning) && !paused)pause->click();
    auto state=QByteArray::fromStdString(session->save(true));
    state.append(QByteArray::number(session->inspect().config.step,'g',17));
    state.append(QByteArray::number(qulonglong(session->modelTick())));
    return QCryptographicHash::hash(state,QCryptographicHash::Sha256);
}

void StructuralTrainingWorkspace::AClearInterface()
{
    if(consoleProcess)stopExperiment();
    nativeRunning=false;
    timer->stop();releaseChannel();
    loaded=false;started=paused=stepping=false;
    queue.clear();lastTraining={};session.reset();
    UVisualControllerWidget::AClearInterface();
}

bool StructuralTrainingWorkspace::confirmInputChange(const PatternDataset& previous,size_t width)
{
    if(previous.rows.empty() || !width || std::all_of(previous.rows.begin(),previous.rows.end(),
        [width](const auto& pattern){return pattern.seconds.size()==width;}))return true;
    const auto path=filePath(project,"patterns-before-"+runId()+".json");
    QMessageBox prompt(QMessageBox::Question,trText("Изменилось число входов","Input count changed"),
        trText("Строк в прежнем наборе — %1. Число входов изменилось с %2 на %3. Последний вход калибровочный. Заменить набор?",
               "The current dataset has %1 rows and %2 inputs. The new structure has %3 inputs. The last is the calibration input. Replace the dataset?")
            .arg(previous.rows.size()).arg(previous.rows.front().seconds.size()).arg(width),
        QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,this);
    prompt.setObjectName("inputCountChanged");
    prompt.setTextFormat(Qt::PlainText);
    prompt.button(QMessageBox::Save)->setText(trText("Сохранить и заменить","Save and replace"));
    prompt.button(QMessageBox::Discard)->setText(trText("Заменить","Replace"));
    prompt.button(QMessageBox::Cancel)->setText(trText("Оставить прежний","Keep current"));
    prompt.setDefaultButton(QMessageBox::Cancel);
    prompt.setInformativeText(trText("Копия прежнего набора с ID и выборками будет записана при сохранении в %1",
        "Save and replace keeps a copy with the original IDs and splits in %1").arg(QDir::toNativeSeparators(path)));
    const int choice=prompt.exec();
    if(choice==QMessageBox::Save)writeFile(path,QJsonDocument(encodeDataset(previous)).toJson());
    return choice==QMessageBox::Save || choice==QMessageBox::Discard;
}
bool StructuralTrainingWorkspace::rebindIfChanged(const QByteArray& previous)
{
    if(loaded && suspendForDesign()==previous)return false;
    nativeRunning=false;
    auto dataset=patterns->data();
    if(liveRun>=0 && started && !queue.empty() && queue.front().training){
        auto& run=runs.at(liveRun);
        auto id=run.result.id;
        run.result=session->result();run.result.id=id;run.result.complete=false;
    }
    timer->stop();releaseChannel();
    started=paused=stepping=false;queue.clear();lastTraining={};
    rollback.clear();rollbackRun=-1;
    nativeInitial.clear();nativeRan=false;
    session=std::make_unique<StructuralTrainingSession>(context.channelIndex,context.componentLongName.toStdString());
    const auto model=session->inspect();
    const auto width=model.dataset.rows.empty()?size_t(0):model.dataset.rows.front().seconds.size();
    const bool mismatch=width && !dataset.rows.empty() && std::any_of(dataset.rows.begin(),dataset.rows.end(),
        [width](const auto& pattern){return pattern.seconds.size()!=width;});
    const bool replace=mismatch && confirmInputChange(dataset,width);
    reload();
    if(!dataset.rows.empty())patterns->replace(replace?view.dataset:dataset,false);
    const auto message=mismatch?(replace?
        trText(" Использован набор модели, входов %1."," Using model dataset with %1 inputs."):
        trText(" Прежний набор оставлен. Для текущей структуры нужно входов %1.",
               " Current dataset retained. This structure expects %1 inputs.")).arg(width):
        trText(" Сохранены паттерны, калибровочный вход и выборки."," Patterns, calibration input and splits retained.");
    if(protocol->currentData()=="native"){
        protocol->setCurrentIndex(0);
        setStatus("changed",trText("Модель изменена в проектировании · переключено в свободный режим (для эталона нажми «Сначала»).",
            "Model changed in Design · switched to interactive mode (use Reopen for the original historical study).")+message);
    }else
        setStatus("changed",trText("Модель изменилась. Параметры перечитаны.",
            "Model changed. Parameters refreshed.")+message);
    return true;
}

QJsonObject StructuralTrainingWorkspace::projectSettings() const
{
    // Keep the original text fields at the top level for older readers.
    QJsonObject settings{{"schema","pulse.training-settings/2"},
                         {"protocol",protocol->currentData(Qt::UserRole+1).toString()}};
    for(auto* field:params->findChildren<QLineEdit*>())
        if(!field->objectName().isEmpty())settings[field->objectName()]=field->text();
    for(auto* box:params->findChildren<QComboBox*>())
        if(!box->objectName().isEmpty())settings[box->objectName()]=box->currentIndex();
    for(auto* option:params->findChildren<QCheckBox*>())
        if(!option->objectName().isEmpty())settings[option->objectName()]=option->isChecked();
    auto* manual=params->findChild<QTableWidget*>("manualStructure");
    QJsonArray rows;
    for(int row=0;row<manual->rowCount();++row){
        QJsonArray cells;
        for(int col=0;col<manual->columnCount();++col){
            auto* item=manual->item(row,col);
            cells.append(item?item->text():QString());
        }
        rows.append(cells);
    }
    settings["manualStructure"]=rows;
    return settings;
}
void StructuralTrainingWorkspace::restoreProjectSettings(const QJsonObject& settings)
{
    if(settings.isEmpty())return;
    const auto mode=settings.value("protocol").toString();
    const int index=protocol->findData(mode,Qt::UserRole+1);
    if(!mode.isEmpty() && index>=0)protocol->setCurrentIndex(index);
    // A native historical replay takes its inputs only from the fixed model.
    if(protocol->currentData()=="native")return;
    for(auto* field:params->findChildren<QLineEdit*>()){
        const auto value=settings.value(field->objectName());
        if(value.isString())field->setText(value.toString());
    }
    for(auto* option:params->findChildren<QCheckBox*>()){
        const auto value=settings.value(option->objectName());
        if(value.isBool())option->setChecked(value.toBool());
    }
    for(auto* box:params->findChildren<QComboBox*>()){
        const int value=settings.value(box->objectName()).toInt(-1);
        if(value>=0 && value<box->count() && box->model()->flags(box->model()->index(value,0)).testFlag(Qt::ItemIsEnabled))
            box->setCurrentIndex(value);
    }
    auto* manual=params->findChild<QTableWidget*>("manualStructure");
    const auto rows=settings.value("manualStructure").toArray();
    if(rows.size()==manual->rowCount()){
        for(int i=0;i<rows.size();++i){
            const auto cells=rows.at(i).toArray();
            if(cells.size()!=manual->columnCount())continue;
            for(int j=0;j<cells.size();++j)
                if(cells.at(j).isString())cell(manual,i,j,cells.at(j).toString(),true);
        }
    }
    bool ok=false;
    const auto savedStep=params->findChild<QLineEdit*>("TimeStep")->text().replace(',','.').toDouble(&ok);
    if(ok && savedStep>0)patterns->setStep(savedStep*.001);
    controls();
}
void StructuralTrainingWorkspace::savePendingRuns()
{
    int i=0;
    for(auto& run:runs)
        if(run.path.isEmpty() && !run.after.isEmpty()){
            auto directory=filePath(filePath(project,"Experiments"),runId()+"-"+QString::number(++i));
            saveExperiment(run,directory,fullTraces->isChecked());
            emit archiveSaved(filePath(directory,"experiment.json"));
        }
}

QString trainingConfigPath(RDK::UApplication* app){return configPath(app);}
QString copyTrainingTemplate(RDK::UApplication* app,const QString& key)
{
    auto source=configPath(app)+"/StructuralTraining/"+key;
    return copyTrainingProject(app,source,key);
}
QString copyTrainingProject(RDK::UApplication* app,const QString& source,const QString& key)
{
    const auto base=trainingUserPath(configPath(app));
    require(QDir().mkpath(base),base);
    QTemporaryDir dest(base+"/"+key+"-XXXXXX");
    require(dest.isValid(),dest.errorString());
    const auto sourceNames=QDir(source).entryList(QDir::Files|QDir::NoSymLinks);
    for(const auto& file:sourceNames){
        const auto suffix=QFileInfo(file).suffix().toLower();
        if(!QStringList{"ini","xml","json","md","txt","csv","rtf"}.contains(suffix)
            ||file.startsWith("output_data")||file=="History.xml")continue;
        const auto name=file.toLower()=="project.ini"?QString("project.ini"):file;
        require(QFile::copy(filePath(source,file),dest.filePath(name)),file);
    }
    for(auto name:{"project.ini","Model_00.xml"})
        require(QFileInfo::exists(dest.filePath(name)),filePath(source,name));
    dest.setAutoRemove(false);
    return dest.filePath("project.ini");
}

void routeTrainingComponents(UGEngineControlWidget& window,std::function<void(const UComponentGuiContext&)> route)
{
    for(const auto* name:{"NNeuronLearner","NNeuronTrainer","NClassifier","NSpikeClassifier","NPCAClassifier"})
        window.componentWorkspaces.insert(name,route);
}
}
