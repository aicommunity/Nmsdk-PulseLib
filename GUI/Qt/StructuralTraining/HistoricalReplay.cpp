#include "UContextHelp.h"
#include "StructuralTrainingMainWindow.h"
#include "TrainingComparison.h"
#include <QProcess>
#include <QScopedValueRollback>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QDesktopServices>

namespace NMSDK::structural::ui {
namespace {
template<class T> QJsonArray ints(const T& v){QJsonArray r;for(auto i:v)r.append(i);return r;}
QString digestFile(const QString& path){
    return QString::fromLatin1(QCryptographicHash::hash(readFile(path).replace("\r\n","\n"),QCryptographicHash::Sha256).toHex());
}
QJsonArray parseEpochs(const QString& folder,int count,bool& invalid,QJsonArray& partial){
    QJsonArray stages;invalid=false;partial={};
    for(int stage=1;stage<=count;++stage){
        auto path=folder+QString("/output_data%1.txt").arg(stage);
        QFile file(path);
        if(!file.open(QFile::ReadOnly))break;
        auto rows=file.readAll().replace("\r","").split('\n');
        if(rows.size()<4)break;
        auto dims=rows[1].simplified().split(' ');
        if(dims.size()!=10){invalid=true;break;}
        QJsonArray d,s,bits;
        for(int i=0;i<10;++i){
            bool ok;int v=dims[i].toInt(&ok);
            if(!ok||v<=0){invalid=true;return stages;}
            (i<5?d:s).append(v);
        }
        for(int i=3;i<rows.size();++i){
            auto bit=rows[i].trimmed();if(bit.isEmpty())continue;
            if(bit!="0"&&bit!="1"){invalid=true;return stages;}
            bits.append(bit.toInt());
        }
        if(bits.size()!=150){partial=bits;if(bits.size()>150)invalid=true;break;}
        stages.append(epochResult(stage,bits,d,s));
    }
    return stages;
}
}
const SavedExperiment* StructuralTrainingWorkspace::practiceExperiment() const {
    // At the sixth native Stage boundary only. Archive browsing and the
    // separate console series can never establish this live pause.
    if(!nativeRunning || !paused || nativeUntil!=2 || !session || consoleProcess ||
       protocol->currentData()!="native" || currentRun<0 || currentRun!=liveRun ||
       currentRun>=int(runs.size()) || !epochBits.isEmpty())return nullptr;
    const auto& run=runs.at(currentRun);
    if(run.study.value("name")!="Iris2022" || run.result.config.compatibility!=2 ||
       run.stages.size()!=6 || run.checks.size()!=900 || run.result.complete)return nullptr;
    return &run;
}

QJsonArray StructuralTrainingWorkspace::courseEvidence() const {
    const auto* run=practiceExperiment();
    return run?irisPractice.evidence(QString::fromStdString(run->result.id),run->stages):QJsonArray{};
}

void StructuralTrainingWorkspace::setupComparison(){
    if(comparisonPage)return;
    comparisonPage=new experiments::ExperimentComparisonWidget(trText("ru","en")=="ru");
    comparisonPage->setObjectName("studyComparison");comparisonPage->setProperty("helpTopic","training-history.html#steps");
    archiveSubTabs->addTab(comparisonPage,trText("Сравнение с опорой","Reference comparison"));
    archiveSubTabs->tabBar()->setVisible(true);
    monitor->tabs->setTabText(5,trText("Сравнение","Comparison"));
    auto histCommand=[&](QString label,QString id,auto fn){
        auto b=new QPushButton(label,historicalBar);b->setObjectName(id);
        b->setStyleSheet("QPushButton{min-width:0;padding:3px 8px;border-radius:4px;}");
        connect(b,&QPushButton::clicked,this,[this,fn]{guard(fn);});
        historicalCommands.append(b);
        return b;
    };
    nextStage=histCommand(trText("Этап","Stage"),"stepStage",[this]{startHistorical(2);});
    nextStage->setToolTip(trText("До завершения проверки 150 объектов","Finish one evaluation of 150 items"));
    nextAnswer=histCommand(trText("Один ответ","One response"),"stepAnswer",[this]{startHistorical(3);});
    consoleButton=histCommand(trText("Контроль в консоли","Run console"),"consoleStudy",[this]{startConsole();});
    reopen=histCommand(trText("Сначала","Reopen"),"freshStudy",[this]{emit relatedExperiment(study["name"].toString());});
    unlockButton=histCommand(trText("Исследовать свободно","Explore freely"),"unlockExploration",[this]{
        if(busy())return;
        const int targetMode=(study.contains("additional") && !study["additional"].toString().isEmpty())?4:0;
        protocol->setCurrentIndex(targetMode);
        if(targetMode==4 && patterns->data().rows.size()>=2)patterns->selectRows({0,1});
        else if(!patterns->data().rows.empty())patterns->selectRows({0});
        setStatus("ready",trText("Свободный режим: параметры и паттерны разблокированы для исследования.",
                                 "Free exploration: parameters and patterns unlocked for editing."));
    });
    unlockButton->setToolTip(trText("Переключиться на интерактивный протокол, чтобы изменять параметры, паттерны и режим расчёта.",
                                    "Switch to an interactive protocol to edit parameters, patterns and computation mode."));
    auto tools=comparisonPage->controls;
    trialTools=new QWidget;
    auto row=new QHBoxLayout(trialTools);row->setContentsMargins(0,0,0,0);
    auto command=[&](QString label,QString id,auto fn){
        auto b=new QPushButton(label);b->setObjectName(id);row->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,fn]{guard(fn);});
        return b;
    };
    auto panel=command(trText("Контрольная выборка","Reference panel"),"referencePanel",[this]{
        ensureIdleChannel();
        require(!busy() && !view.training && liveRun>=0,"Train the network first");
        const auto& saved=runs.at(liveRun);
        auto conditionsNow=conditions(params->request(),patterns->data(),protocol->currentIndex(),view);
        auto changes=deviations(saved.conditions,conditionsNow);
        require(changes.isEmpty(),trText("После обучения изменены условия. ","Conditions changed after training. ")+changes.join(", "));
        PatternDataset dataset;
        for(auto item:saved.study["panel"].toArray()){
            auto row=item.toObject();
            SpikePattern pattern;
            pattern.id=row["id"].toString().toStdString();
            pattern.label=row["label"].toString().toStdString();
            pattern.split=Split::Test;
            for(auto delay:row["pattern"].toArray())pattern.seconds.push_back(delay.toDouble());
            dataset.rows.push_back(pattern);
        }
        require(!dataset.rows.empty(),"Missing reference panel");
        validatePanel(dataset,saved);
        snapshot();
        activateLiveRun();
        for(auto& pattern:dataset.rows)queue.push_back({{},pattern,"panel",params->threshold()});
        queue.back().finish=true;schedule();
    });
    panel->setToolTip(trText("После обучения проверить все объекты архивной панели без изменения структуры.",
                              "After training, present the archived panel to the frozen network."));
    row->addStretch();
    tools->addWidget(trialTools);
    // Keep this outside the command row so the step buttons cannot move.
    auto profiles=new QWidget;
    profiles->setObjectName("irisProfiles");
    auto selection=new QHBoxLayout(profiles);
    selection->setContentsMargins(0,0,0,0);
    selection->addWidget(new QLabel(trText("С нуля","Cold start")));
    auto profilesList=new TrainingChoice;
    profilesList->setObjectName("irisStudy");
    profilesList->setAccessibleName(trText("Обучение Iris с нуля","Iris cold start"));
    profilesList->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    profilesList->setMinimumContentsLength(10);
    profilesList->addItem(trText("51 → 61 · Реконструкция 2022","51 → 61 · 2022 reconstruction"),"Iris2022");
    profilesList->addItem(trText("51 → 61 · Сомы первыми","51 → 61 · Somas first"),"IrisOrder");
    profilesList->addItem(trText("51 → 61 · Современный","51 → 61 · Current"),"IrisCurrent");
    profilesList->addItem(trText("Средний паттерн · Реконструкция 2022","Mean pattern · 2022 reconstruction"),"IrisMean2022");
    selection->addWidget(profilesList,1);
    auto openProfile=new QPushButton(trText("Открыть вариант","Open variant"));
    openProfile->setObjectName("openIrisProfile");
    selection->addWidget(openProfile);
    connect(openProfile,&QPushButton::clicked,this,[this,profilesList]{
        if(!busy())emit relatedExperiment(profilesList->currentData().toString());
    });
    tools->addWidget(profiles);
    sampleTools=new QWidget;auto browse=new QHBoxLayout(sampleTools);browse->setContentsMargins(0,0,0,0);
    sampleStage=new QSpinBox;sampleStage->setRange(1,14);
    sampleStage->setPrefix(trText("Этап ","Stage "));browse->addWidget(sampleStage);
    sampleNumber=new QSpinBox;sampleNumber->setRange(1,150);sampleNumber->setPrefix("Iris № ");browse->addWidget(sampleNumber);
    auto show=new QPushButton(trText("Сигналы ответа","Response trace"));browse->addWidget(show);
    show->setObjectName("epochTrace");
    allColumns=new QCheckBox(trText("Все столбцы","All columns"));
    allColumns->setObjectName("allComparisonColumns");
    UContextHelp::assign("training-history.html#steps",{nextStage,nextAnswer,reopen,unlockButton,
        profilesList,openProfile,sampleTools,show,allColumns});
    UContextHelp::assign("training-history.html#control",{consoleButton,panel});
    allColumns->setToolTip(trText("Показать столбцы D, S и побитовых отличий","Show D, S and per-bit difference columns"));
    browse->addWidget(allColumns);
    connect(allColumns,&QCheckBox::toggled,this,[this]{
        if(!comparisonPage)return;
        auto* t=comparisonPage->table;
        if(t->columnCount()>=15)
            for(int c=10;c<t->columnCount();++c)t->setColumnHidden(c,!allColumns->isChecked());
    });
    auto label=new QLabel;label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);browse->addWidget(label,1);
    auto describe=[this,label]{
        const int i=sampleStage->value()-1, j=sampleNumber->value()-1;
        const auto prior=study["recorded"].toArray().at(i).toObject()["bits"].toString();
        QStringList values;
        if(prior.size()==150)values<<(study["fromUnit"].toBool()?trText("Архив ","Archive "):trText("Контроль ","Control "))+prior.mid(j,1);
        if(currentRun>=0 && currentRun<int(runs.size())){
            const auto& run=runs.at(currentRun);
            auto add=[&](QString tag,const QJsonArray& rows){
                auto bit=rows.at(i).toObject()["bits"].toArray().at(j);
                if(bit.isDouble())values<<tag+QString::number(bit.toInt());
            };
            add(trText("Виджет ","Interactive "),run.stages);
            add(trText("Консоль ","Console "),run.console);
            if(i==run.console.size() && run.study["consoleStopped"].toBool()){
                const auto bit=run.study["consolePartial"].toArray().at(j);
                if(bit.isDouble())values<<trText("Консоль ","Console ")+QString::number(bit.toInt());
            }
            if(i==run.stages.size()){
                const auto bits=nativeRunning?epochBits:run.study["partial"].toArray();
                if(bits.at(j).isDouble())values<<trText("Виджет ","Interactive ")+QString::number(bits[j].toInt());
            }
        }
        label->setText(values.join("   ·   "));label->setToolTip(label->text());
    };
    updateAnswer=describe;
    connect(sampleStage,qOverload<int>(&QSpinBox::valueChanged),this,[describe]{describe();});
    connect(sampleNumber,qOverload<int>(&QSpinBox::valueChanged),this,[describe]{describe();});
    connect(comparisonPage->table,&QTableWidget::cellClicked,this,[this,describe](int row,int){
        sampleStage->setValue(row+1);describe();
    });
    const auto observe=[this](int row,int column){
        const auto* run=practiceExperiment();
        if(!run || !allColumns->isChecked() || !allColumns->isVisible())return;
        irisPractice.inspect(*comparisonPage->table,row,column,QString::fromStdString(run->result.id),run->stages);
    };
    connect(comparisonPage->table,&QTableWidget::cellClicked,this,observe);
    connect(comparisonPage->table,&QTableWidget::cellActivated,this,observe);
    connect(show,&QPushButton::clicked,this,[this]{guard([this]{
        require(currentRun>=0,trText("Выбери запуск","Select a run"));
        const auto& saved=runs.at(currentRun);
        int i=(sampleStage->value()-1)*150+sampleNumber->value()-1;
        require(i<saved.checks.size(),trText("Для этого ответа нет записи сигналов. Доступны записи интерактивного расчёта.",
            "No trace for this response. Traces are recorded during interactive runs."));
        monitor->setPresentation(true);monitor->setAcquisition(0);
        monitor->showTrace(expandTrace(saved.checks[i]),saved.result.config.threshold);
        monitor->tabs->setCurrentIndex(0);
    });});
    tools->addWidget(sampleTools);
    monitor->updateNavigation();
}
void StructuralTrainingWorkspace::updateComparison(){
    if(!comparisonPage)return;
    SavedExperiment empty;
    empty.study=study;empty.conditions=study["baseline"].toObject();empty.console=consoleStages;
    const auto& run=currentRun<0?empty:runs.at(currentRun);
    comparisonPage->display(compareStudy(run));
    auto* ct=comparisonPage->table;
    const bool wideTable=ct->columnCount()>=15;
    if(allColumns){
        allColumns->setVisible(wideTable);
        if(wideTable)for(int c=10;c<ct->columnCount();++c)ct->setColumnHidden(c,!allColumns->isChecked());
    }
    bool native=study["action"]=="epochs";
    bool pca=study["action"]=="pca";
    bool panel=study.contains("panel");
    trialTools->setVisible(panel);
    auto variants=comparisonPage->findChild<QWidget*>("irisProfiles");
    variants->setVisible(native);
    auto selector=variants->findChild<QComboBox*>("irisStudy");
    const auto name=study["name"].toString();
    if(selector->property("studyName").toString()!=name){
        selector->setProperty("studyName",name);
        const int match=selector->findData(name);
        selector->setCurrentIndex(match>=0?match:study.value("target")=="mean"?3:0);
    }
    trialTools->findChild<QPushButton*>("referencePanel")->setVisible(panel);
    sampleTools->setVisible(run.study["action"]=="epochs");
    sampleStage->setMaximum(qMax(1,run.study["stages"].toInt()));
    // A frozen graph represents an author stage but has just one local response vector.
    const int sourceStage=run.study["sourceStage"].toInt();
    sampleStage->setSpecialValueText(sourceStage>0 ? trText("Этап %1","Stage %1").arg(sourceStage) : QString{});
    updateAnswer();
    historicalControls();
}
void StructuralTrainingWorkspace::historicalControls(){
    if(!comparisonPage)return;
    bool available=loaded && !busy();
    const bool nativeActive=protocol->currentData()=="native";
    const bool epochStudy=study["action"]=="epochs";
    const bool pcaActive=study["action"]=="pca";
    const bool showBar=epochStudy || pcaActive;
    if(historicalBar){
        const bool wasVisible=historicalBar->isVisible();
        const bool wasNative=unlockButton->isVisible();
        nextStage->setVisible(nativeActive);
        nextAnswer->setVisible(nativeActive);
        consoleButton->setVisible(nativeActive || pcaActive);
        reopen->setVisible(showBar);
        reopen->setText(epochStudy && !nativeActive
            ? trText("Вернуться к эталону («Сначала»)","Back to historical (Reopen)")
            : trText("Сначала","Reopen"));
        reopen->setToolTip(epochStudy && !nativeActive
            ? trText("Открыть свежую копию исходного исторического протокола","Open a fresh copy of the original historical protocol")
            : trText("Открыть исходную конфигурацию заново для чистого повтора","Open the source configuration again for a clean replay"));
        unlockButton->setVisible(nativeActive);
        if(wasVisible!=showBar || wasNative!=nativeActive){
            historicalBar->setVisible(showBar);
            arrange();
        }
    }
    patterns->setReadOnly(!available || nativeActive);
    params->setReadOnly(!available || nativeActive);
    comparisonPage->findChild<QWidget*>("irisProfiles")->setEnabled(available);
    params->compatibility->setEnabled(available && !nativeActive);
    if(nativeActive)
        params->compatibility->setToolTip(trText("Условия зафиксированы историческим протоколом. Нажми «Исследовать свободно» или выбери другой вариант.",
                                                "Conditions are fixed by the historical protocol. Click Explore freely or choose another variant."));
    else params->compatibility->setToolTip(params->compatibility->property("profileHint").toString());
    const bool canStartNative=available && (session->modelTick()==0 || !nativeInitial.isEmpty());
    bool canStep=!consoleProcess && (canStartNative || (nativeRunning && paused));
    nextStage->setEnabled(canStep);nextAnswer->setEnabled(canStep);
    consoleButton->setEnabled(available);reopen->setEnabled(available);
    unlockButton->setEnabled(available);
    trialTools->findChild<QPushButton*>("referencePanel")->setEnabled(
        available && !view.training && liveRun>=0 && liveRun==currentRun);
    if(consoleProcess){
        for(auto b:commands)b->setEnabled(b==stopButton && !consoleStopping);
        protocol->setEnabled(false);params->setEnabled(false);patterns->setEnabled(false);
    }
    if(protocol->currentData()=="frozen"){train->setEnabled(false);step->setEnabled(false);}
    if(nativeActive){
        train->setEnabled(canStartNative);step->setEnabled(canStep);
        repeat->setEnabled(canStartNative && nativeRan);
        checkButton->setEnabled(false);
    }
}
void StructuralTrainingWorkspace::startHistorical(int until){
    ensureIdleChannel();
    require(!consoleProcess && queue.empty(),"Busy");
    if(!nativeRunning){
        require(study["action"]=="epochs","Missing native study");
        auto key=study["name"].toString();
        TrainingCatalog installed;installed.root=configs;
        auto original=installed.catalogue();
        experiments::ExperimentCatalogModel model;model.assign(original);
        auto entry=model.findCard(key);
        require(entry["protocol"].toInt()>0 && entry["protocol"]==study["protocol"],"Missing native study");
        auto idx=protocol->findData("native");
        require(idx>=0,"Open the historical configuration from the catalogue");
        protocol->setCurrentIndex(idx);
        if((session->modelTick()>0 || nativeRan || QFileInfo::exists(project+"/output_data1.txt")) && !nativeInitial.isEmpty()){
            QDir dir(project);
            for(const auto& outFile:dir.entryList({"output_data*.txt"},QDir::Files))
                QFile::remove(dir.filePath(outFile));
            session->restore(nativeInitial.toStdString(),nativeStep);
            view=session->inspect();
        }
        require(entry["compatibility"].toInt()==view.config.compatibility,
            trText("Режим расчёта не совпадает с конфигурацией. Открой вариант заново.",
                   "Compatibility mode does not match the configuration. Reopen the variant."));
        auto actual=conditions(params->request(),patterns->data(),idx,view);
        auto diff=deviations(study["baseline"].toObject(),actual);
        require(diff.empty(),trText("Исходный протокол использует сохранённые условия. Для изменений выбери интерактивный протокол. ",
            "Native replay uses the original conditions. Select a managed protocol for edits. ")+diff.join(", "));
        for(QString file:{"input_data.txt","Model_00.xml","Parameters_00.xml"})
            require(digestFile(project+"/"+file)==entry["files"].toObject()[file].toString(),
                    trText("Для повтора нужна свежая копия. Нажми «Сначала». ","Use Reopen for a fresh copy. ")+file);
        require(!QFileInfo::exists(project+"/output_data1.txt"),trText("Серия уже запускалась. Нажми «Сначала».","Reopen the original to repeat."));
        snapshot();
        session->beginHistorical(entry["protocol"].toInt(),entry["limit"].toDouble());
        nativeRunning=true;nativeRan=true;
        monitor->resetRanges();progress->setValue(0);
        stageProgress=trText("Этапов 0/%1","Stages 0/%1").arg(entry["stages"].toInt());
        addRun();auto& run=runs.at(currentRun);
        irisPractice.begin(entry,QString::fromStdString(run.result.id));
        run.result.pattern=key.toStdString();run.result.complete=false;
        run.conditions=actual;
        epochBits={};iteration={};nativeTrainingTime=0;
        monitor->tabs->setCurrentIndex(0);
        schedule();
    }
    nativeUntil=until;
    paused=false;
    setStatus("running",trText("Выполняется исторический протокол","Running historical protocol"));
    timer->start();controls();
}
void StructuralTrainingWorkspace::tickHistorical(){
    if(paused)return;
    ensureIdleChannel();
    auto& run=runs.at(currentRun);
    bool primary=false;
    QElapsedTimer batch;batch.start();
    do{
        auto event=session->tickHistorical();
        primary=event.primary;
        auto& r=run.result;
        if(iteration.trace.empty())iteration.time=event.sample.time;
        auto& f=event.sample;
        f.time-=iteration.time;
        if(iteration.peaks.empty()){iteration.peaks.resize(5);iteration.times.resize(5);}
        for(int i=0;i<5;++i)if(f.somas[i]>iteration.peaks[i]){
            iteration.peaks[i]=f.somas[i];iteration.times[i]=f.time;
        }
        iteration.trace.push_back(std::move(f));
        bool stageDone=false;
        if(event.trained||event.answer>=0){
            require(event.epoch==run.stages.size()+1,"Unexpected epoch boundary");
            if(event.trained){
                nativeTrainingTime+=session->elapsed()-iteration.time;
                iteration.time=session->elapsed();
                iteration.structure=session->inspect().structures.at(0);
                r.history.push_back(std::move(iteration));
                if(event.primary)run.study["primaryIterations"]=int(r.history.size());
                monitor->showResult(r);
            }else{
                epochBits.append(event.answer);
                run.checks.append(compressTrace(iteration.trace));
                if(epochBits.size()==150){
                    run.stages.append(epochResult(event.epoch,epochBits,ints(event.structure.lengths),ints(event.structure.synapses)));
                    epochBits=QJsonArray();stageDone=true;
                    sampleStage->setValue(event.epoch);
                    updateComparison();
                }
            }
            iteration={};
            const int total=study["stages"].toInt();
            if(!event.primary){
                stageProgress=trText("Этап %1/%2 · проверено %3/150","Stage %1/%2 · checked %3/150")
                    .arg(event.epoch).arg(total).arg(stageDone?150:epochBits.size());
                int source=study["sourceStage"].toInt();
                if(source>0)stageProgress=trText("Архивный этап %1 · ","Archived stage %1 · ").arg(source)+stageProgress;
            }
            progress->setValue(1000*run.checks.size()/(total*150));
            progress->setToolTip(trText("Проверки %1/%2","Checks %1/%2").arg(run.checks.size()).arg(total*150));
            if(run.stages.size()==study["stages"].toInt()){
                finishHistorical(true);return;
            }
            if(nativeUntil==1 || (nativeUntil==2&&stageDone) || (nativeUntil==3&&event.answer>=0)){
                if(event.answer>=0){
                    monitor->setPresentation(true);monitor->setAcquisition(run.checks.size());
                    monitor->showTrace(expandTrace(run.checks.last()),r.config.threshold);
                    sampleStage->setValue(event.epoch);
                    sampleNumber->setValue((run.checks.size()-1)%150+1);
                    updateAnswer();
                }
                paused=true;timer->stop();controls();
                if(stageDone && nativeUntil==2 && event.epoch==6 && !run.result.history.empty()){
                    const auto& frames=run.result.history;
                    const auto& structure=frames.back().structure;
                    irisPractice.boundary(QString::fromStdString(run.result.id),run.stages,int(run.checks.size()),
                                          run.study.value("primaryIterations").toInt(),int(frames.size()),
                                          ints(structure.lengths),ints(structure.synapses));
                }
                if(event.primary)
                    setStatus("paused",trText("Пауза · первичное обучение · итерация %1 · %2 с",
                        "Paused · primary training · iteration %1 · %2 s").arg(r.history.size()).arg(num(session->elapsed())));
                else setStatus("paused",trText("Пауза · %1 с","Paused · %1 s").arg(num(session->elapsed())));
                return;
            }
        }
        if(session->phase()==Phase::Complete || session->phase()==Phase::Limit){finishHistorical(false);return;}
    }while(batch.elapsed()<12);
    if(uiTime.elapsed()<150)return;
    uiTime.restart();
    if(monitor->tabs->currentIndex()==0 && !iteration.trace.empty()){
        monitor->setPresentation(session->phase()==Phase::Checking);
        monitor->setAcquisition(0);
        monitor->showTrace(iteration.trace,session->phase()==Phase::Checking?run.result.config.threshold:run.result.config.trainingThreshold);
    }
    progress->setValue(1000*run.checks.size()/(study["stages"].toInt()*150));
    if(primary)
        setStatus("running",trText("Первичное обучение · итераций %1 · %2 с","Primary training · iterations %1 · %2 s")
            .arg(run.result.history.size()).arg(num(session->elapsed())));
    else {
        const auto number=run.stages.size()+1;
        stageProgress=trText("Этап %1/%2 · проверено %3/150","Stage %1/%2 · checked %3/150")
            .arg(number).arg(study["stages"].toInt()).arg(epochBits.size());
        const int source=study["sourceStage"].toInt();
        if(source>0)stageProgress=trText("Архивный этап %1 · ","Archived stage %1 · ").arg(source)+stageProgress;
        setStatus("running",trText("Итераций %1 · %2 с","Iterations %1 · %2 s")
            .arg(int(run.result.history.size())-run.study["primaryIterations"].toInt()).arg(num(session->elapsed())));
    }
}
void StructuralTrainingWorkspace::finishHistorical(bool complete){
    const bool limit=session->phase()==Phase::Limit;
    timer->stop();paused=false;started=false;
    session->stop();
    auto& run=runs.at(currentRun);
    run.result.complete=complete;run.result.seconds=nativeTrainingTime;
    run.study["modelSeconds"]=session->elapsed();
    run.study["partial"]=epochBits;
    run.result.classifySteps();
    view=session->inspect();run.trained=view;
    run.result.finalStructure=view.structures.at(0);
    run.after=QByteArray::fromStdString(session->save());
    run.finalModel=QByteArray::fromStdString(session->save(true));
    monitor->showResult(run.result);
    refreshRuns();updateComparison();
    if(complete){monitor->tabs->setCurrentIndex(5);archiveSubTabs->setCurrentWidget(comparisonPage);}
    progress->setValue(1000*run.checks.size()/(study["stages"].toInt()*150));
    const int count=study["stages"].toInt();
    stageProgress=trText("Завершено %1/%2 · ответов %3/%4","Completed %1/%2 · responses %3/%4")
        .arg(run.stages.size()).arg(count).arg(run.checks.size()).arg(150*count);
    if(!complete && !epochBits.isEmpty())stageProgress+=trText(" · этап %1 · %2/150"," · stage %1 · %2/150").arg(run.stages.size()+1).arg(epochBits.size());
    releaseChannel();nativeRunning=false;controls();
    setStatus(complete?"complete":limit?"limit":"stopped",(complete?trText("Готово","Complete"):limit?
        trText("Достигнут лимит","Limit reached"):trText("Остановлено. Можно запустить заново или вернуть предыдущую структуру.","Stopped. You can start again or restore the previous graph."))+" · "+num(session->elapsed())+trText(" с"," s"));
}
void StructuralTrainingWorkspace::startConsole(){
    ensureIdleChannel();
    require(!busy(),"Busy");
    TrainingCatalog installed;installed.root=configs;
    experiments::ExperimentCatalogModel model;model.assign(installed.catalogue());
    auto card=model.findCard(study["name"].toString());
    const bool pca=card["action"]=="pca";
    require(pca || card["protocol"].toInt()>0,"Unknown console study");
    auto exe=QCoreApplication::applicationDirPath()+"/NeuroModelerConsole";
#ifdef Q_OS_WIN
    exe+=".exe";
#endif
    if(!QFileInfo::exists(exe))exe=QFileInfo(configs+"/../Platform/Win/NeuroModelerConsole.exe").absoluteFilePath();
    require(QFileInfo::exists(exe),exe);
    auto file=installed.prepare(model.data,card,{}, {},project+"/Controls");
    auto folder=QFileInfo(file).absolutePath();
    auto process=consoleProcess=new QProcess(this);
    auto poll=new QTimer(process);poll->setInterval(500);
    process->setWorkingDirectory(folder);
    process->setStandardOutputFile(folder+"/console.log");
    process->setProcessChannelMode(QProcess::MergedChannels);
    auto collect=[this,folder,pca,card](bool final){
        QJsonArray partial;
        if(pca){
            if(consoleStopping)return;
            if(!final){setStatus("running",trText("Контроль PCA в консоли","PCA console replay"));return;}
            auto expected=QJsonDocument::fromJson(readFile(folder+"/autoPreset.json")).object();
            auto bits=readFile(folder+"/output_data.txt").simplified().split(' ');
            QJsonArray actual,edges;for(auto bit:bits)actual.append(bit.toInt());
            auto samples=readFile(folder+"/signals.csv").trimmed().split('\n');
            bool last=false;
            for(int i=1;i<samples.size();++i){
                auto row=samples[i].split(',');require(row.size()>=2,"Invalid PCA samples");
                bool high=row[1].trimmed().toDouble()>1e-5;
                if(high&&!last)edges.append(i-1);last=high;
            }
            require(actual==expected["bits"].toArray() && edges==expected["rising_steps"].toArray() &&
                    samples.size()-1==expected["samples"].toInt(),"PCA replay differs from saved control");
            study["pcaSpikes"]=edges.size();
        }else{
            bool invalid;
            auto count=card["stages"].toInt();
            auto result=parseEpochs(folder,count,invalid,partial);
            require(!invalid,"Invalid native output");
            if(result.size()!=consoleStages.size()){
                consoleStages=result;
                // Preview without overwriting an earlier completed control.
                if(!final && currentRun>=0){
                    QScopedValueRollback<QJsonArray> preview(runs.at(currentRun).console,result);
                    updateComparison();
                }else if(!final)updateComparison();
            }
            const int received=result.size()*150+partial.size();
            progress->setValue(1000*received/(count*150));
            stageProgress=trText("Завершено %1/%2 · ответов %3/%4","Completed %1/%2 · responses %3/%4")
                .arg(result.size()).arg(count).arg(received).arg(count*150);
            if(!partial.isEmpty())stageProgress+=QString(" · %1/150").arg(partial.size());
            if(!final)setStatus("running",trText("Консоль","Console"));
            if(final && !consoleStopping)require(result.size()==count,trText("Не все этапы завершены.","Incomplete stages."));
            if(consoleStopping && !received)return;
        }
        if(!final)return;
        if(consoleStopping || currentRun<0 || runs.at(currentRun).study["name"]!=study["name"] ||
           runs.at(currentRun).study.value("consoleStopped").toBool()){
            const int previous=liveRun;
            addRun();auto& r=runs.at(currentRun);
            r.after=r.before;r.finalModel=r.initialModel;
            r.result.pattern=study["name"].toString().toStdString();
            r.result.complete=!consoleStopping;r.conditions=study["baseline"].toObject();
            if(consoleStopping){
                r.study["consoleStopped"]=true;
                r.study["consolePartial"]=partial;
                r.result.pattern+=trText(" · консоль остановлена"," · console stopped").toStdString();
            }
            liveRun=previous;
        }
        auto& run=runs.at(currentRun);
        run.console=consoleStages;run.path.clear();
        if(pca)run.study["pcaSpikes"]=study["pcaSpikes"];
        refreshRuns();updateComparison();monitor->tabs->setCurrentIndex(5);archiveSubTabs->setCurrentWidget(comparisonPage);
        if(!consoleStopping)progress->setValue(1000);
    };
    connect(poll,&QTimer::timeout,this,[this,process,collect]{
        if(process!=consoleProcess || consoleStopping)return;
        try{collect(false);}
        catch(const std::exception& e){process->setProperty("readError",QString::fromUtf8(e.what()));cancel();}
    });
    connect(process,&QProcess::errorOccurred,this,[this,process](QProcess::ProcessError e){
        if(process!=consoleProcess || e!=QProcess::FailedToStart)return;
        consoleProcess=nullptr;consoleStopping=false;process->deleteLater();controls();setStatus("error",process->errorString());
    });
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,
        [this,process,poll,collect,folder](int code,QProcess::ExitStatus status){
        poll->stop();process->deleteLater();
        if(process!=consoleProcess)return;
        const bool stopped=consoleStopping;
        QString error=process->property("readError").toString();
        try{
            require(loaded && session,trText("Модель закрыта. Выходные файлы консоли сохранены в ",
                                             "Model closed. Console output remains in ")+folder);
            if(!stopped)require(status==QProcess::NormalExit && !code,"Console calculation failed");
            if(error.isEmpty())collect(true);
        }catch(const std::exception& e){error=QString::fromUtf8(e.what());}
        // Keep the workspace busy until the final files have been read.
        if(stopped || !error.isEmpty())consoleStages={};
        consoleProcess=nullptr;consoleStopping=false;
        controls();
        if(!error.isEmpty())setStatus("error",error);
        else if(stopped)setStatus("stopped",trText("Консоль остановлена. Контроль не завершён.",
                                                   "Console stopped. Control incomplete."));
        else{
            setStatus("complete",trText("Контроль завершён. ","Console completed. ")+folder);
            emit experimentFinished(study["name"].toString());
        }
    });
    QStringList args{"--config",file,"--start-calc","--calc-time",QString::number(pca?60:card["limit"].toInt()),"--exit-after-calc"};
    if(pca)args<<"--save-project";
    consoleStages={};progress->setValue(0);stageProgress=pca?"PCA":trText("Этапов 0/%1","Stages 0/%1").arg(card["stages"].toInt());
    setStatus("running",trText("Запуск консоли","Starting console"));
    process->start(exe,args);poll->start();controls();
}
}
