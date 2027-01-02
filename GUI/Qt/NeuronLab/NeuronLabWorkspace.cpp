#include "NeuronLabWorkspace.h"
#include "UContextHelp.h"
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
namespace NMSDK::lab {
NeuronLabWorkspace::NeuronLabWorkspace(QWidget* parent):QWidget(parent){
    auto l=new QVBoxLayout(this);l->setContentsMargins(2,2,2,2);l->setSpacing(2);
    stack=new QStackedWidget;l->addWidget(stack);
    landing=&catalog;work=new QWidget;stack->addWidget(landing);stack->addWidget(work);
    auto h=line(l);status=new QLabel;time=new QLabel;status->setMinimumWidth(60);status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    h->addWidget(status,1);h->addWidget(time);
    setupCatalog();setupWork();
    auto refreshControls=[this]{
        for(auto b:findChildren<QPushButton*>()){
            if(b->maximumWidth()<=44)continue;
            const auto text=b==play?trLab("Продолжить","Resume"):b->text();
            auto font=b->font();
            if(b==play){
                font.setBold(true);
                // The native disabled button and the highlighted Run button
                // have different height hints on Windows.
                b->setFixedHeight(qMax(pause->sizeHint().height(),QFontMetrics(font).height()+10));
            }
            b->setMinimumWidth(qMax(b->sizeHint().width(),QFontMetrics(font).horizontalAdvance(text)+(b==play?34:28)));
        }
    };
    QTimer::singleShot(0,this,refreshControls);
    connect(qApp,&QApplication::fontChanged,this,[this,refreshControls](const QFont&){QTimer::singleShot(0,this,refreshControls);});
    connect(&replay,&QTimer::timeout,this,[this]{
        int step=qMax(1,int(current().hz/1500.));
        cursor->setValue(cursor->value()+step);if(cursor->value()==cursor->maximum())replay.stop();
    });
    if(!catalog.data.isEmpty())setStatus(trLab("Доступно офлайн · Статьи %1 · Темы %2 · Конфигурации %3","Offline · Articles %1 · Topics %2 · Configurations %3")
        .arg(catalog.data["publications"].toArray().size()).arg(catalog.data["articles"].toArray().size()).arg(catalog.data["projects"].toArray().size()));
}
NeuronLabWorkspace::~NeuronLabWorkspace(){
    if(process){process->disconnect(this);process->closeWriteChannel();if(!process->waitForFinished(1800)){process->kill();process->waitForFinished(1800);}}
}
QJsonObject NeuronLabWorkspace::portalState() const{
    // The scenario may be hidden. Its selected page and live child still
    // belong to this workspace, independently of the active Designer.
    const bool opened=stack->currentWidget()==work;
    const bool project=opened&&!model.file.isEmpty();
    QJsonObject state{{"view",opened?(project?"project":"record"):"catalog"},
                      {"project",opened?portalProject:QString()},
                      {"label",project?portalLabel:QString()},{"run",QJsonValue::Null}};
    if(!project||portalRun.id.isEmpty()||portalRun.hz<=0)return state;
    QString pid,phase=portalRun.phase;
    if(phase=="running"){
        const auto child=process&&process->state()==QProcess::Running?process->processId():0;
        if(child>0){
            pid=QString::number(child);
            if(paused)phase=busy?"pausing":"paused";
        }else phase="stopping";
    }
    state["run"]=QJsonObject{{"id",portalRun.id},{"pid",pid},{"phase",phase},
                             {"ticks",portalRun.ticks},{"hz",portalRun.hz},
                             {"point",portalRun.point},{"points",portalRun.points}};
    return state;
}
QJsonObject NeuronLabWorkspace::portalCommand(const QJsonObject& request){
    const auto fail=[](const QString& code){return QJsonObject{{"ok",false},{"error",code}};};
    // The presence endpoint owns the instance ID and command receipts. Only
    // this GUI thread can validate the current project, child and controls.
    const auto action=request.value("action").toString();
    const auto id=request.value("id").toString();
    const auto instance=id.toULongLong();
    const bool readingStatus=action=="labStatus";
    if(QThread::currentThread()!=thread()||!instance||QString::number(instance)!=id||
       request.value("pid")!=QString::number(QCoreApplication::applicationPid())||
       request.size()!=(readingStatus?5:7))return fail("unavailable");
    if(stack->currentWidget()!=work||model.file.isEmpty())return fail("lab_unavailable");
    if(request.value("project")!=portalProject)return fail("project_changed");
    if(portalRun.id.isEmpty()||request.value("runId")!=portalRun.id)return fail("run_changed");
    if(portalRun.hz<=0||portalRun.point||series.index>=0)return fail("unsupported_model");
    auto run=portalState().value("run").toObject();
    if(!readingStatus){
        const auto token=request.value("command").toString();
        const QUuid uuid(token);
        if(uuid.isNull()||uuid.toString(QUuid::WithoutBraces)!=token)return fail("unavailable");
        if(request.value("control")!=portalRun.control)return fail("revision_conflict");
        const auto phase=run.value("phase").toString();
        if(!process||process->state()==QProcess::NotRunning||requestedStop||phase=="stopping")
            return fail("invalid_transition");
        if(action=="labStep"||action=="labResume"){
            if(phase!="paused"||busy||atEnd())return fail("invalid_transition");
            resumeWorker(action=="labStep",{},token);
        }else if(action=="labPause"){
            if(phase!="running")return fail("invalid_transition");
            pauseWorker(token);
        }else if(action=="labCancel"){
            if(phase!="starting"&&phase!="running"&&phase!="pausing"&&phase!="paused")
                return fail("invalid_transition");
            stopWorker(token);
        }else return fail("unavailable");
        run=portalState().value("run").toObject();
    }
    return {{"ok",true},{"project",portalProject},{"runId",portalRun.id},{"control",portalRun.control},
            {"command",portalRun.command},{"actor",portalRun.command.isEmpty()?"desktop":"portal"},
            {"phase",run.value("phase")},{"ticks",portalRun.ticks},{"hz",portalRun.hz},{"childPid",run.value("pid")}};
}
void NeuronLabWorkspace::setupWork(){
    auto l=new QVBoxLayout(work);l->setContentsMargins(4,2,4,0);l->setSpacing(2);
    tool=new QWidget;auto bar=new QHBoxLayout(tool);bar->setContentsMargins(0,0,0,0);bar->setSpacing(4);
    back=button(bar,trLab("Каталог","Catalog"),[this]{showHome();},"home");
    back->setProperty("helpTopic","neuron-lab.html#catalog");
    back->setShortcut(QKeySequence("Alt+Home"));
    back->setToolTip(trLab("Вернуться в каталог (Alt+Home)","Return to the catalog (Alt+Home)"));
    saveButton=button(bar,trLab("Сохранить","Save"),[this]{archive();},"archive");
    saveButton->setProperty("helpTopic","neuron-lab.html#archive");
    reset=button(bar,trLab("Сброс","Reset"),[this]{clearRun();bindTrace();buttons();},"reset");
    play=button(bar,trLab("Пуск","Run"),[this]{launchFromBar(false);},"run");
    play->setStyleSheet("QPushButton:enabled{background:#087d79;color:white;border:1px solid #086966;border-radius:4px;padding:4px 14px;font-weight:bold;}");
    // Reserve room for both labels so pausing does not move adjacent commands.
    play->setText(trLab("Продолжить","Resume"));
    play->setMinimumWidth(qMax(80,play->sizeHint().width()));
    play->setText(trLab("Пуск","Run"));
    pause=button(bar,trLab("Пауза","Pause"),[this]{pauseWorker({});},"pause");
    pause->setToolTip(trLab("Приостановить после текущего блока отсчётов. Для остановки на событии используйте «До…».",
                           "Pause after the current sample block. Use Until… to stop on an event."));
    step=button(bar,trLab("Шаг","Step"),[this]{launchFromBar(true);},"step");
    stop=button(bar,trLab("Стоп","Stop"),[this]{
        if(isVisible()&&process&&!requestedStop&&series.index>=0)practice.series.stop(portalRun.id);
        if(isVisible()&&process&&paused&&!busy&&!requestedStop)practice.userStop();
        cancel();
    },"stop");
    UContextHelp::assign("neuron-lab.html#run",{tool,reset,play,pause,step,stop});
    stop->setToolTip(trLab("Принять последний блок, остановить расчёт и сохранить полученную запись.",
                          "Receive the last block, stop the run and save the recorded samples."));
    auto until=new LabMenuButton(trLab("До…","Until…"));
    until->setProperty("helpTopic","neuron-lab.html#until");
    until->setObjectName("untilMenu");
    auto commands=new QMenu(until);until->setMenu(commands);bar->addWidget(until);
    commands->addAction(trLab("Фронт входа","Input edge"),this,[this]{guard([&]{launch("input");});})
        ->setProperty("helpTopic","neuron-lab.html#until");
    commands->addAction(trLab("Разряд выбранного канала","Spike on selected channel"),this,[this]{guard([&]{launch("edge");});})
        ->setProperty("helpTopic","neuron-lab.html#until");
    duration=number(400,.001,3600000,3);duration->setSuffix(" ms");duration->setToolTip(trLab("Остановить по модельному времени","Stop at model time"));
    rate=new QSpinBox;rate->setRange(1,10000000);rate->setSuffix(" Hz");
    bar->addWidget(duration);bar->addWidget(rate);
    speed=combo({trLab("Быстро","Fast"),"1×","0.1×","0.01×"});speed->setMinimumWidth(96);bar->addWidget(speed);
    connect(speed,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{practice.changedTempo();});
    auto report=new LabMenuButton(trLab("Отчёт","Export"));
    report->setProperty("helpTopic","neuron-lab.html#export");
    report->setObjectName("exportMenu");
    auto formats=new QMenu(report);report->setMenu(formats);
    for(QString ext:{"HTML","PDF","CSV","Excel XML","SVG","PNG","project.ini"})formats->addAction(ext,this,[this,ext]{guard([&]{exportData(ext);});})
        ->setProperty("helpTopic","neuron-lab.html#export");
    connect(formats,&QMenu::aboutToShow,this,[this,formats]{
        const bool hasModel=!model.file.isEmpty();
        const bool hasData=current().count()>0;
        for(auto* act:formats->actions())
            act->setEnabled(!process && (act->text()=="project.ini"?hasModel:(hasData||hasModel)));
    });
    // Keep reports accessible even when the time fields need a scrollbar.
    bar->addStretch();
    auto toolbar=line(l);
    toolbar->addWidget(strip(tool),1);
    toolbar->addWidget(report,0,Qt::AlignTop);
    auto header=line(l);name=new QLabel;name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);header->addWidget(name,1);
    view=combo({trLab("Эксперимент","Experiment"),trLab("Наблюдение","Monitor"),trLab("Сравнение","Compare"),trLab("Исследование","Research"),trLab("Разбор статьи","Article"),trLab("Схема","Diagram")});
    view->setMinimumWidth(175);view->setMaximumWidth(250);header->addWidget(view);
    panelButton=button(header,trLab("Панель","Panel"),[this]{showPanel(panelButton->isChecked());},"togglePanel");
    panelButton->setCheckable(true);
    panelButton->setToolTip(trLab("Показать или скрыть боковую панель","Show or hide the side panel"));
    diagramButton=button(header,trLab("Схема","Diagram"),[this]{
        if(diagram->parentWidget()==diagram->floating)diagram->popout(false);
        else view->setCurrentIndex(view->currentIndex()==5?previousView:5);
    },"showDiagram");
    UContextHelp::assign("neuron-lab.html#views",{work,panelButton,diagramButton});
    diagramButton->setCheckable(true);
    diagramButton->setToolTip(trLab("Развернуть схему или вернуться к предыдущему виду","Open diagram or return to the previous view"));
    for(auto button:{diagramButton,panelButton})
        button->setStyleSheet("QPushButton:checked{background:#087d79;color:white;}");
    panels=new QSplitter;l->addWidget(panels,1);tabs=new QTabWidget;panels->addWidget(tabs);tabs->setUsesScrollButtons(true);tabs->setMinimumWidth(250);
    // Keep the five pages reachable at the default pane width without
    // changing tab width when the current page changes.
    tabs->tabBar()->setStyleSheet("QTabBar::tab, QTabBar::tab:selected { padding-left: 6px; padding-right: 6px; }");
    setupEditor();setupStimulus();
    auto lesson=panel(tabs,trLab("Статья","Article"));
    lesson->parentWidget()->setProperty("helpTopic","neuron-lab.html#article");
    article.lesson=combo();lesson->addWidget(article.lesson);
    article.text=new QTextBrowser;article.text->setOpenExternalLinks(true);article.text->setMinimumHeight(190);lesson->addWidget(article.text,1);
    connect(article.lesson,qOverload<int>(&QComboBox::activated),this,[this]{explain();});
    connect(article.text,&QTextBrowser::anchorClicked,this,[this](QUrl url){
        if(url.scheme()=="lab")guard([&]{
            auto key=url.path();auto e=findCard(key);if(e.isEmpty())return;
            openCatalogExperiment(e,article.lesson->currentData().toString());
        });
    });
    article.text->setOpenLinks(false);
    auto evidence=line(lesson);
    evidence->addWidget(new QLabel(trLab("Опора:","Reference:")));
    button(evidence,"NeuroModeler",[this]{
        const auto key=card["name"].toString();
        require(card.value("kind")!="user"&&!findCard(key).isEmpty(),"No reference");
        setReference(assets()+"/References/"+key+".json");
    },"articleReference")->setProperty("helpTopic","neuron-lab.html#article");
    button(evidence,"Simulink",[this]{
        require(!card["companion"].toObject().isEmpty(),trLab("Нет подтверждённого ряда Simulink","No matched Simulink series"));
        setReference(assets()+"/References/"+card["name"].toString()+"-sim.json");
    },"matlab")->setProperty("helpTopic","neuron-lab.html#article");
    auto* repeatBtn=button(lesson,trLab("Повторить расчёт","Repeat calculation"),[this]{if(!process)launch();},"repeatArticle");
    repeatBtn->setProperty("helpTopic","neuron-lab.html#article");
    repeatBtn->setToolTip(trLab("Запустить расчёт текущей рабочей копии и сравнить с опорой","Run the working copy and compare with reference"));
    setupSeries();
    auto results=panel(tabs,trLab("Итоги","Results"));
    results->parentWidget()->setProperty("helpTopic","neuron-lab.html#compare");
    cmp.results=grid({trLab("Показатель","Metric"),trLab("Значение","Value")});
    cmp.results->horizontalHeader()->resizeSection(0,200);cmp.results->setMinimumHeight(220);results->addWidget(cmp.results,3);
    cmp.coverage=wrap();cmp.coverage->setTextFormat(Qt::PlainText);cmp.coverage->setObjectName("comparisonCoverage");
    cmp.coverage->hide();results->addWidget(cmp.coverage);
    notes=new QPlainTextEdit;notes->setPlaceholderText(trLab("Комментарии исследователя…","Notes…"));results->addWidget(notes,1);
    connect(notes,&QPlainTextEdit::textChanged,this,[this]{changed=true;});
    forms=new QWidget;auto body=new QVBoxLayout(forms);body->setContentsMargins(0,0,0,0);body->setSpacing(3);panels->addWidget(forms);
    signalsBar=new QWidget;auto controls=new QVBoxLayout(signalsBar);
    controls->setContentsMargins(0,0,0,0);controls->setSpacing(2);
    auto choose=line(controls);cmp.group=combo({trLab("Все сигналы","All signals"),trLab("Входы","Inputs"),trLab("Потенциалы","Potentials"),trLab("Разряды","Spikes"),trLab("Синапсы","Synapses"),trLab("Ионы","Ions"),trLab("Генератор","Generator")});
    cmp.signal=combo();cmp.signal->setObjectName("trace");choose->addWidget(cmp.group,1);choose->addWidget(cmp.signal,3);
    cmp.overlay=new QCheckBox(trLab("Опора","Reference"));cmp.overlay->setChecked(true);choose->addWidget(cmp.overlay);
    cmp.difference=new QCheckBox("Δ");choose->addWidget(cmp.difference);
    auto* lanesBtn=new LabMenuButton(trLab("Дорожки","Lanes"));
    lanesBtn->setProperty("helpTopic","neuron-lab.html#lanes");
    lanesBtn->setObjectName("plotLanes");
    lanesBtn->setToolTip(trLab("Закрепить до 6 дорожек на графике или включить устойчивую ось Y","Pin up to 6 plot lanes or enable stable Y scaling"));
    auto* lanesMenu=new QMenu(lanesBtn);lanesBtn->setMenu(lanesMenu);
    connect(lanesMenu,&QMenu::aboutToShow,this,[this,lanesMenu]{
        lanesMenu->clear();
        auto* edit=lanesMenu->addAction(trLab("Настроить канал…","Configure channel…"),this,[this]{guard([this]{configureChannel();});});
        edit->setProperty("helpTopic","neuron-lab.html#channel");
        edit->setObjectName("configureLane");
        edit->setEnabled(!process&&current().count());
        lanesMenu->addSeparator();
        const auto cur=cmp.signal->currentText();
        if(!cur.isEmpty()){
            const bool pinned=plot->pinnedLanes.contains(cur);
            auto* toggle=lanesMenu->addAction(pinned?trLab("Открепить «%1»","Unpin '%1'").arg(cur):
                                                     trLab("Закрепить «%1» (+ дорожка)","Pin '%1' (+ lane)").arg(cur),this,[this,cur,pinned]{
                if(pinned)plot->pinnedLanes.removeAll(cur);
                else if(plot->pinnedLanes.size()<6)plot->pinnedLanes.append(cur);
                changed=true;plot->update();
            });
            toggle->setProperty("helpTopic","neuron-lab.html#lanes");
            toggle->setEnabled(pinned || plot->pinnedLanes.size()<6);
        }
        if(!plot->pinnedLanes.isEmpty()){
            lanesMenu->addSeparator();
            for(const auto& ch:plot->pinnedLanes){
                auto* a=lanesMenu->addAction("✓ "+ch,this,[this,ch]{plot->pinnedLanes.removeAll(ch);plot->update();changed=true;});
                a->setProperty("helpTopic","neuron-lab.html#lanes");
                a->setToolTip(trLab("Нажмите, чтобы открепить дорожку","Click to unpin lane"));
            }
            lanesMenu->addAction(trLab("Автоподбор дорожек","Automatic lanes"),this,[this]{
                plot->pinnedLanes.clear();plot->update();changed=true;
            })->setProperty("helpTopic","neuron-lab.html#lanes");
        }
        lanesMenu->addSeparator();
        auto* stable=lanesMenu->addAction(trLab("Устойчивая ось Y","Stable Y axis"));
        stable->setProperty("helpTopic","neuron-lab.html#lanes");
        stable->setCheckable(true);stable->setChecked(plot->stableY);
        connect(stable,&QAction::toggled,this,[this](bool on){
            plot->stableY=on;plot->resetRanges();plot->update();changed=true;
        });
    });
    choose->addWidget(lanesBtn);
    auto choices=line(controls);cmp.input=combo();cmp.other=combo();
    cmp.other->setPlaceholderText(trLab("Выберите канал опоры","Select a reference channel"));
    choices->addWidget(new QLabel(trLab("Стимул","Input")));choices->addWidget(cmp.input,2);
    choices->addWidget(new QLabel(trLab("Опора","Reference")));choices->addWidget(cmp.other,3);
    cmp.pinRef=button(choices,trLab("В опору","Pin ref."),[this]{
        require(record.count()>0,trLab("Сначала выполните расчёт","Run a calculation first"));
        reference=record;
        reference.origin=trLab("Закреплённый расчёт","Pinned run");changed=true;
        refPath=directory;
        if(isVisible())observe([&]{practice.pinned(reference);});
        bindTrace();cmp.overlay->setChecked(true);
        setStatus(trLab("Текущий расчёт назначен опорой для сравнения","Current run pinned as reference"));
    },"pinReference");
    cmp.pinRef->setProperty("helpTopic","neuron-lab.html#compare");
    cmp.pinRef->setToolTip(trLab("Назначить текущий расчёт опорой для сравнения следующих прогонов","Pin the current run as reference for comparing subsequent runs"));
    button(choices,trLab("Выбрать…","Choose…"),[this]{
        auto f=QFileDialog::getOpenFileName(this,labScenario().title,home(),"*.json *.csv *.tsv *.log *.txt");
        if(!f.isEmpty())setReference(f);
    },"chooseReference")->setProperty("helpTopic","neuron-lab.html#compare");
    charts=new QSplitter(Qt::Vertical);body->addWidget(charts,1);scheme=new NeuronMonitorWidget(*this,true);
    plot=new NeuronMonitorWidget(*this,false);charts->addWidget(scheme);
    diagram=new NeuronLabDiagram(*this);charts->addWidget(diagram);diagram->hide();charts->addWidget(plot);
    charts->setChildrenCollapsible(false);panels->setChildrenCollapsible(false);
    charts->setSizes({180,0,280});panels->setSizes({355,770});panels->setStretchFactor(1,1);
    // The signal selectors belong to the bottom plot. Their visibility
    // must not change the origin of the diagram or its toolbar.
    for(auto box:{cmp.group,cmp.signal,cmp.input,cmp.other})box->setMinimumWidth(48);
    body->addWidget(signalsBar);
    cmp.other->setProperty("helpTopic","neuron-lab.html#compare");
    cmp.input->setProperty("helpTopic","neuron-lab.html#until");
    info=new QLabel;info->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);body->addWidget(info);
    connect(editor.watch,&QLineEdit::textChanged,this,[this]{if(!series.plan.isEmpty())series.refreshPreview();});
    for(auto* box:{series.metric,series.response})connect(box,&QComboBox::currentTextChanged,this,[this]{updateSeriesMetrics();});
    auto scrub=line(body);cursor=new QSlider(Qt::Horizontal);
    button(scrub,"◀",[this]{moveEvent(-1);})
        ->setProperty("helpTopic","neuron-lab.html#signals");
    scrub->addWidget(cursor,1);
    button(scrub,"▶",[this]{moveEvent(1);})
        ->setProperty("helpTopic","neuron-lab.html#signals");
    button(scrub,"▷ / Ⅱ",[this]{if(replay.isActive())replay.stop();else if(!process && cursor->maximum()>0){if(cursor->value()==cursor->maximum())cursor->setValue(0);replay.start(25);}},"replayToggle")
        ->setProperty("helpTopic","neuron-lab.html#signals");
    limitsBar=new QWidget;body->addWidget(limitsBar);
    UContextHelp::assign("neuron-lab.html#signals",{signalsBar,plot,cursor,limitsBar});
    auto limits=new QHBoxLayout(limitsBar);limits->setContentsMargins(0,0,0,0);limits->addWidget(new QLabel(trLab("Окно, мс","Window, ms")));
    cmp.left=number(0,0,3600000);cmp.right=number(400,0,3600000);
    limits->addWidget(cmp.left);limits->addWidget(cmp.right);cmp.zoom=new QCheckBox(trLab("Увеличить","Zoom"));limits->addWidget(cmp.zoom);
    button(limits,"↔",[this]{cmp.left->setValue(0);cmp.right->setValue(current().val(current().count()-1,1)*1000.);cmp.zoom->setChecked(false);})
        ->setProperty("helpTopic","neuron-lab.html#signals");
    cmp.summary=new QLabel;cmp.summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);body->addWidget(cmp.summary);
    connect(cursor,&QSlider::valueChanged,this,[this]{
        auto& t=current();int c=channel(),i=cursor->value();
        auto text="t = "+num(t.val(i,0)*1000)+" … "+num(t.val(i,1)*1000)+" ms    "+t.names.value(c)+"   "+num(t.val(i,c))+" "+t.unit(c);
        info->setText(text);info->setToolTip(text);plot->update();scheme->update();diagram->readout();
    });
    connect(view,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{layoutView();});
    connect(cmp.group,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{bindTrace(true);});
    connect(cmp.signal,&QComboBox::currentTextChanged,this,[this](QString key){
        cmp.preferredSignal=key;selectReference();metrics();diagram->readout();
    });
    connect(cmp.other,&QComboBox::currentTextChanged,this,[this](QString key){
        if(channel()>=2)cmp.references[cmp.signal->currentText()]=key;
        cmp.other->setToolTip(key);metrics();
    });
    connect(cmp.input,&QComboBox::currentTextChanged,this,[this]{metrics();});
    for(auto box:{cmp.left,cmp.right})connect(box,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this]{metrics();});
    for(auto box:{cmp.zoom,cmp.difference})connect(box,&QCheckBox::toggled,this,[this]{
        if(!cmp.difference->isEnabled())cmp.difference->setChecked(false);
        plot->update();
    });
    connect(cmp.overlay,&QCheckBox::toggled,this,[this]{metrics();});
    connect(duration,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double stop){
        if(process){invalidateControl();practice.invalidate();}
        if(!process&&stop>0 && series.index<0){cmp.right->setValue(stop);if(cmp.left->value()>=stop)cmp.left->setValue(0);}
    });
    connect(rate,qOverload<int>(&QSpinBox::valueChanged),this,[this](int hz){if(!model.file.isEmpty()&&model.hz!=hz)guard([&]{change([&](Project& m){m.hz=hz;});});});
    panels->restoreState(prefs.value("panels").toByteArray());charts->restoreState(prefs.value("charts3").toByteArray());
}
void NeuronLabWorkspace::showPanel(bool visible){
    panelButton->setChecked(visible);
    tabs->setVisible(visible);
    if(visible && panels->sizes().value(0)<20)panels->setSizes({355,700});
}
void NeuronLabWorkspace::showDiagramPlot(){
    if(view->currentIndex()!=5||diagram->parentWidget()!=charts)return;
    const bool graph=diagram->withPlot->isChecked();
    if(!graph&&plot->isVisible()&&diagram->isVisible()&&charts->sizes().value(2)>0)
        prefs.setValue("diagramSplit",charts->saveState());
    signalsBar->setVisible(graph);
    plot->setVisible(graph);
    cmp.summary->setVisible(graph);
    limitsBar->setVisible(graph && height()>=700);
    if(graph){
        if(!charts->restoreState(prefs.value("diagramSplit").toByteArray())||
           charts->sizes().value(1)<50||charts->sizes().value(2)<60){
            forms->layout()->activate();
            const int h=qMax(1,charts->height()-charts->handleWidth());
            // Aim for three traces on a fresh layout. Keep at least half
            // of the chart area for the diagram on small screens.
            const int fh=plot->fontMetrics().height();
            const int lower=qBound(h*29/100,fh+8+3*plot->laneHeight(),h/2);
            charts->setSizes({0,h-lower,lower});
        }
    }
}
void NeuronLabWorkspace::layoutView(){
    const int index=view->currentIndex();
    const bool dedicated=index==5;
    const bool floating=diagram->parentWidget()==diagram->floating;
    if(floating&&dedicated){diagram->popout(false);return;}
    const int from=activeView;
    activeView=index;
    // Diagram is a temporary view. Going back is not a request to
    // reapply the article's interval or the comparison's default overlay.
    const bool resume=from==5 && (index==previousView || floating);
    diagramButton->setChecked(dedicated||floating);
    const bool showPlot=!dedicated || diagram->withPlot->isChecked();
    limitsBar->setVisible(!dedicated || (showPlot && height()>=700));
    cmp.summary->setVisible(showPlot);info->setVisible(!dedicated);
    if(dedicated){
        if(from>=0&&from!=5){
            previousView=from;
            if(scheme->isVisible()&&charts->sizes().value(0)>50)prefs.setValue("charts3",charts->saveState());
        }else if(from<0){
            previousView=qBound(0,prefs.value("previousView",0).toInt(),4);
            tabs->setCurrentIndex(qBound(0,prefs.value("diagramTab",0).toInt(),tabs->count()-1));
            showPanel(prefs.value("diagramPanel",false).toBool()&&width()>=850);
        }
        scheme->hide();
        if(from!=5)plot->hide();
        diagram->show();
        showDiagramPlot();
        diagram->stack->currentWidget()->setFocus();
        return;
    }
    if(!floating){
        if(from==5){
            diagram->rememberView();
            if(diagram->withPlot->isChecked())prefs.setValue("diagramSplit",charts->saveState());
        }
        diagram->hide();
    }
    previousView=index;
    signalsBar->show();plot->show();scheme->setVisible(index!=2 && index!=3);
    if(floating)charts->setSizes({180,280});
    else if(!charts->restoreState(prefs.value("charts3").toByteArray())||
            (scheme->isVisible() && charts->sizes().value(0)<50) || charts->sizes().value(2)<60)
        charts->setSizes({180,0,280});
    if(resume)return;
    showPanel(index!=1 && (width()>=850||index>=2));
    if(index!=1)tabs->setCurrentIndex(index==2?4:index==4?2:index==3?3:0);
    if(index==3)panels->setSizes({qMax(340,width()/2),width()/2});
    else if(index!=1 && !panels->restoreState(prefs.value("panels").toByteArray()))panels->setSizes({398,730});
    if(index==2)cmp.overlay->setChecked(true);
    if(index==4)explain();
}
void NeuronLabWorkspace::saveLayout(){
    if(stack->currentWidget()==work){
        if(tabs->isVisible())prefs.setValue("panels",panels->saveState());
        if(scheme->isVisible() && diagram->parentWidget()==charts)prefs.setValue("charts3",charts->saveState());
        if(view->currentIndex()==5){
            prefs.setValue("diagramPanel",!tabs->isHidden());
            prefs.setValue("diagramTab",tabs->currentIndex());
            prefs.setValue("previousView",previousView);
            if(diagram->withPlot->isChecked())prefs.setValue("diagramSplit",charts->saveState());
        }
        prefs.setValue("diagramPlot",diagram->withPlot->isChecked());
        diagram->rememberView();
        prefs.setValue("view",view->currentIndex());
    }
}
void NeuronLabWorkspace::resizeEvent(QResizeEvent* e){
    QWidget::resizeEvent(e);
    if(width()<850 && e->oldSize().width()>=850 && work->isVisible())showPanel(false);
    if(catalog.search)catalog.search->setPlaceholderText(width()<1000?trLab("Поиск","Search"):catalog.search->toolTip());
    if(auto title=findChild<QLabel*>("catalogTitle")){
        auto label=labScenario().title;
        if(title->fontMetrics().horizontalAdvance(label)>title->width())label=trLab("Лаборатория","Lab");
        title->setText(title->fontMetrics().horizontalAdvance(label)>title->width()?QString():label);
    }
}
void NeuronLabWorkspace::saveDraft(){
    if(!changed||stack->currentWidget()!=work)return;
    require(canSave(),trLab("Нет данных для сохранения черновика.","There is no data to save as a draft."));
    archive({},trLab("Черновик","Draft"));
}
void NeuronLabWorkspace::showHome(){
    require(!process,"Running");saveDraft();diagram->popout(false);saveLayout();replay.stop();
    recent();stack->setCurrentWidget(landing);time->clear();
    window()->setWindowTitle(labScenario().title+" · NeuroModeler");
    setStatus(trLab("Доступно офлайн · Статьи %1 · Темы %2 · Конфигурации %3","Offline · Articles %1 · Topics %2 · Configurations %3")
        .arg(catalog.data["publications"].toArray().size()).arg(catalog.data["articles"].toArray().size()).arg(catalog.data["projects"].toArray().size()));
}
void NeuronLabWorkspace::setStatus(QString text){
    // Do not let a transient message hide the pending stop while the last
    // worker packet is in flight. finish() clears process before reporting.
    if(process&&requestedStop)
        text=busy?trLab("Остановка расчёта · ожидаем последний блок…","Stopping · waiting for the last block…"):
                  trLab("Остановка расчёта…","Stopping the run…");
    status->setText(text.simplified());status->setToolTip(text);
}
void NeuronLabWorkspace::attach(Project p,QJsonObject entry,QString selected,int initialView){
    require(!process,"Running");
    saveDraft();
    diagram->reset();clearRun();series.family->setChecked(false);series.response->clear();series.plan={};series.folder.clear();series.rows->setRowCount(0);
    series.rows->setHorizontalHeaderLabels({"X","Y","№",trLab("Итог","Value")});series.chart->update();
    for(int col:{0,1,3})series.rows->horizontalHeaderItem(col)->setToolTip({});
    series.resultSummary->clear();series.resultSummary->hide();
    series.index=-1;series.originalRun={};series.originalReference={};series.conditions={};series.preset->setCurrentIndex(0);series.needsY=false;
    for(auto box:{series.x,series.y})box->setCurrentText("");
    channelSettings={};cmp.difference->setChecked(false);cmp.overlay->setChecked(true);
    expandArticleProperties(p);
    practice.detached();
    portalProject=QUuid::createUuid().toString(QUuid::WithoutBraces);
    portalLabel.clear();
    original=p.clone();model=p.clone();card=entry;notes->clear();editor.watch->clear();cmp.input->clear();cmp.signal->clear();cmp.zoom->setChecked(false);editor.undo.clear();editor.redo.clear();
    rate->setValue(model.hz);duration->setValue(card["seconds"].toDouble(.2)*1000);
    cmp.left->setValue(0);cmp.right->setValue(duration->value());reference={};refPath.clear();
    article.lesson->clear();
    const bool catalogueEntry=card.value("kind")!="user"&&!findCard(card.value("name").toString()).isEmpty();
    findChild<QPushButton*>("articleReference")->setEnabled(catalogueEntry);
    for(auto obj:catalog.data["articles"].toArray()){
        auto t=obj.toObject();
        if(catalogueEntry&&t["models"].toArray().contains(card["name"]))article.lesson->addItem(t["title"].toString(),t["id"].toString());
    }
    const bool hasLesson=article.lesson->count()>0;
    article.lesson->setVisible(hasLesson);
    tabs->setTabText(2,hasLesson?trLab("Статья","Article"):trLab("Описание","Description"));
    auto key=card["name"].toString();
    if(catalogueEntry){
        const auto root=assets();
        refPath=root+"/References/"+key;reference.open(refPath,true);
        // Opening an archive can restore a catalogue card verbatim. The
        // actual project must also be the original catalogue entry.
        const auto config=root+"/../SpikeSamples/NM-Neurons/"+entry.value("path").toString();
        if(entry==findCard(key)&&QRegularExpression("\\A[A-Za-z0-9_-]{1,64}\\z").match(key).hasMatch()
           &&QDir::cleanPath(model.file)==QDir::cleanPath(config))portalLabel=key;
    }
    if(plot){plot->stableY=false;plot->pinnedLanes.clear();plot->resetRanges();}
    cmp.group->setCurrentIndex(0);rebuild(selected);explain();bindTrace();buttons();
    stack->setCurrentWidget(work);
    window()->setWindowTitle(labScenario().title+" · NeuroModeler"+(key.isEmpty()?QString{}:" — "+key));
    activeView=-1;
    if(initialView<0)initialView=prefs.value("view",0).toInt();
    {QSignalBlocker block(view);view->setCurrentIndex(qBound(0,initialView,5));}
    layoutView();if(width()<850)showPanel(false);changed=false;
    setStatus(trLab("Рабочая копия","Working copy")+" · "+QDir::cleanPath(model.file));
}
void NeuronLabWorkspace::explain(){
    QString html;
    for(auto o:catalog.data["articles"].toArray()){
        auto t=o.toObject();if(t["id"].toString()!=article.lesson->currentData().toString())continue;
        html+="<h3>"+t["title"].toString().toHtmlEscaped()+"</h3>";
        if(!card["variantOnly"].toBool())html+="<p>"+t["text"].toString().toHtmlEscaped()+"</p>";
        if(!card["topicOnly"].toArray().contains(t["id"]))html+="<p>"+card["variant"].toString().toHtmlEscaped()+"</p>";
        html+="<b>"+trLab("Возможности исследования","Further exploration")+
            "</b><p>"+t["task"].toString().toHtmlEscaped()+"</p>";
        for(auto key:t["models"].toVariant().toStringList())html+="<a href='lab:"+key+"'>"+key+"</a> &nbsp; ";
        html+="<p><a href='"+t["url"].toString()+"'>NeuroModeler.ru</a></p>";
        auto limits=t["window"].toArray();
        if(view->currentIndex()==4 && limits.size()==2 && limits[0].toDouble()<duration->value()){
            cmp.left->setValue(limits[0].toDouble());cmp.right->setValue(qMin(duration->value(),limits[1].toDouble()));
        }
    }
    auto companion=card.value("companion").toObject();
    findChild<QPushButton*>("matlab")->setEnabled(!companion.isEmpty());
    if(!companion.isEmpty()){
        html+="<p>Simulink · "+companion["series"].toString()+" · "+trLab("переменный шаг","variable step")+"</p>";
        auto ports=companion["ports"].toObject();
        for(auto k:ports.keys())html+="<small>"+k+" ↔ "+ports[k].toObject()["block"].toString()+" / "+ports[k].toObject()["port"].toString()+"</small><br>";
    }
    if(card["reconstruction"].toBool())html+="<p><b>"+trLab("Рабочая реконструкция","Working reconstruction")+"</b></p>";
    auto paper=card["paper"].toArray();
    if(!paper.isEmpty()){
        html+="<h4>"+trLab("Оцифровка · рисунок / модель","Digitized · paper / model")+"</h4>";
        for(auto item:paper){
            auto p=item.toObject();html+=p["case"].toString()+" · "+num(p["paper"].toString().toDouble(),6)+" / "+num(p["reference"].toString().toDouble(),6)+" "+p["unit"].toString()+"<br>";
        }
    }
    QSet<QString> sources;
    for(auto pair:card["pairs"].toArray()){
        auto entry=pair.toObject();auto source=entry["source"].toString();
        if(!sources.contains(source)){
            sources.insert(source);html+="<p><a href='"+source.toHtmlEscaped()+"'>"+entry["publication"].toString()+" · "+entry["title"].toString().toHtmlEscaped()+"</a></p>";
        }
        if(!entry["native"].toString().isEmpty())html+=entry["native"].toString()+" ↔ "+entry["reference"].toString()+"<br>";
    }
    if(!sources.isEmpty())html+="<p>"+trLab("У составной модели каналы и синапсы обновляются по тактам. У NArticleNeuron своя система уравнений, начальные условия и локализация событий. Для проверки меняйте частоту и метод интегрирования по отдельности.","Composite cells update channels and synapses at ticks. NArticleNeuron has separate equations, initialization and event localization. Vary rate and method independently.")+"</p>";
    if(article.lesson->currentData().toString()=="109"){
        auto table=textOf(load(assets()+"/Stationary.csv")).split('\n');
        html+="<p>Rs/Rm · N · Δ</p>";
        for(auto line:table.mid(1,8)){auto cols=line.split(',');html+=cols.value(1)+" · "+cols.value(2)+" · "+cols.value(3)+"<br>";}
    }
    auto path=QFileInfo(model.file).absolutePath()+"/README.md";
    if(QFile::exists(path)){
        QTextDocument doc;doc.setMarkdown(labMarkdown(path));html+="<hr>"+doc.toHtml();
    }
    const auto theme=palette().base().color().lightness()>140?"#126494":"#81d6ed";
    article.text->setHtml("<style>a { color:"+QString(theme)+"; }</style>"+html);
}
void NeuronLabWorkspace::buttons(){
    const bool active=process,ready=!model.file.isEmpty(),stopping=active&&requestedStop;
    const bool available=ready&&(!active||(paused&&!stopping));
    play->setText(active&&paused&&!stopping?trLab("Продолжить","Resume"):trLab("Пуск","Run"));
    back->setEnabled(!active);reset->setEnabled(!active&&ready);
    saveButton->setEnabled(!active&&canSave());
    if(saveCopyAction)saveCopyAction->setEnabled(saveButton->isEnabled());
    rate->setEnabled(ready&&!active);play->setEnabled(available);step->setEnabled(available);
    pause->setEnabled(active&&!paused&&!stopping);stop->setEnabled(active&&!stopping);
    if(cmp.pinRef)cmp.pinRef->setEnabled(!active&&record.count()>0);
    duration->setEnabled(!active||series.index<0);
    if(auto* b=findChild<QPushButton*>("chooseReference"))b->setEnabled(!active||series.index<0);
    if(auto* b=findChild<QToolButton*>("untilMenu"))b->setEnabled(available);
    if(auto* b=findChild<QToolButton*>("exportMenu"))b->setEnabled(!active&&(ready||current().count()>0));
    if(auto* b=findChild<QPushButton*>("repeatArticle"))b->setEnabled(ready&&!active);
    if(auto* b=findChild<QPushButton*>("replayToggle"))b->setEnabled(!active&&current().count()>1);
    if(auto* b=findChild<QPushButton*>("configureSeries"))b->setEnabled(ready&&!active&&current().count());
    if(auto* b=findChild<QPushButton*>("startSeries"))b->setEnabled(ready&&!active);
    if(auto* b=findChild<QPushButton*>("continueSeries"))b->setEnabled(ready&&!active&&!series.folder.isEmpty()&&!series.plan.isEmpty());
    if(auto* b=findChild<QPushButton*>("repeatPoint"))b->setEnabled(ready&&!active&&!series.folder.isEmpty()&&series.rows&&series.rows->currentRow()>=0);
    for(auto id:{"undoModel","undoStim"})if(auto* b=findChild<QPushButton*>(id))b->setEnabled(!active&&!editor.undo.isEmpty());
    if(auto* b=findChild<QPushButton*>("redoModel"))b->setEnabled(!active&&!editor.redo.isEmpty());
    for(auto i:{0,1,3})tabs->widget(i)->setEnabled(ready&&!active);
}
void NeuronLabWorkspace::clearRun(){
    practice.clearRun();
    portalRun={};
    replay.stop();diagram->setAssembled({});record={};directory.clear();time->clear();cpu=0;packet=256;stage.clear();
    if(plot)plot->resetRanges();
}
void NeuronLabWorkspace::pauseWorker(const QString& command){
    if(!process||paused||requestedStop)return;
    portalRun.accept(command);
    if(!command.isEmpty())practice.invalidate();
    paused=true;buttons();
    setStatus(busy?trLab("Пауза · ожидаем текущий блок…","Pausing · waiting for the current block…"):trLab("Пауза","Paused"));
}
void NeuronLabWorkspace::resumeWorker(bool one,const QString& stopAt,const QString& command){
    // Never fall back to launch() if this consumer no longer owns a child.
    if(!process||!paused||requestedStop)return;
    portalRun.accept(command);
    if(!command.isEmpty())practice.invalidate();
    single=one;edge=stopAt;paused=false;replay.stop();
    buttons();if(!busy)nextBlock();
}
void NeuronLabWorkspace::launchFromBar(bool one){
    const bool starting=!process&&isVisible()&&series.index<0&&stack->currentWidget()==work;
    launch(one?QStringLiteral("step"):QString());
    if(starting&&process&&portalRun.phase=="starting"&&portalRun.ticks==0)
        observe([&]{practice.start(portalRun.id,true,one,speed->currentIndex(),
                                  duration->value(),original,model,reference);});
}
void NeuronLabWorkspace::launch(QString mode,QString folder){
    require(!model.file.isEmpty()&&(!process||(paused&&!requestedStop)),trLab("Нет доступной модели","No ready project"));
    QString stopAt;
    if(mode=="input")stopAt=cmp.input->currentText();
    if(mode=="edge"){
        require(current().spikes(channel()),trLab("Выберите сигнал разряда","Select a spike channel"));stopAt=cmp.signal->currentText();
    }
    if(mode=="input"||mode=="edge")require(!stopAt.isEmpty(),"Select a channel");
    if(process)return resumeWorker(mode=="step",stopAt,{});
    single=mode=="step";edge=stopAt;requestedStop=false;
    paused=false;replay.stop();
    if(series.index<0&&changed){
        auto draft=home()+"/Draft-"+stamp();
        model.publish(draft+"/model");
        auto info=snapshot();info["state"]=trLab("До запуска","Pre-run");
        save(draft+"/experiment.json",QJsonDocument(info).toJson());
    }
    clearRun();directory=folder.isEmpty()?home()+"/"+stamp():folder;
    auto file=model.publish(directory+"/model");
    stage=cmp.signal->currentText();setStatus(trLab("Сборка модели…","Building model…"));
    process=new QProcess(this);auto env=QProcessEnvironment::systemEnvironment();
    portalRun.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    portalRun.transition("starting");
    portalRun.hz=model.hz;
    if(series.index>=0){
        portalRun.point=series.index+1;
        portalRun.points=int(series.plan.value("points").toArray().size());
    }
    env.insert("NMSDK_LAB_GRAPH","1");env.insert("NMSDK_LAB_OUTPUT",directory);env.insert("NMSDK_LAB_KEYS",editor.watch->text());process->setProcessEnvironment(env);
    process->setWorkingDirectory(QFileInfo(console()).absolutePath());process->setProcessChannelMode(QProcess::MergedChannels);
    auto worker=process;stderrText.clear();clock.start();busy=true;
    connect(worker,&QProcess::readyReadStandardOutput,this,[this,worker]{
        if(process!=worker)return;
        try{lines();}catch(std::exception& e){stderrText=QString::fromUtf8(e.what());worker->kill();finish(false);}
    });
    connect(worker,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,worker](int code,QProcess::ExitStatus state){
        if(process==worker)finish(code==0&&state==QProcess::NormalExit&&record.count()>0);
    });
    connect(worker,&QProcess::errorOccurred,this,[this,worker](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart&&process==worker){stderrText=worker->errorString();finish(false);}
    });
    buttons();worker->start(console(),{"-c",file,"--neuron-lab"});
}
#ifdef Q_OS_WIN
// The child can already be gone while Qt is still waiting for its exit
// notification. Only ask QProcess to drain pipes and emit finished once
// Windows confirms termination. Polling a live child via waitForFinished
// would set a spurious Timedout error.
static bool collectExitedWorker(QProcess* worker){
    if(worker->state()!=QProcess::Running)return false;
    HANDLE handle=OpenProcess(SYNCHRONIZE,FALSE,DWORD(worker->processId()));
    if(!handle)return false;
    const bool exited=WaitForSingleObject(handle,0)==WAIT_OBJECT_0;
    CloseHandle(handle);
    if(exited)worker->waitForFinished(0);
    return exited;
}
#endif
void NeuronLabWorkspace::cancel(){
    stopWorker({});
}
void NeuronLabWorkspace::stopWorker(const QString& command){
    if(!process||requestedStop)return;
    portalRun.phase="stopping";
    portalRun.accept(command);
    if(!command.isEmpty())practice.invalidate();
    requestedStop=true;paused=true;
    buttons();setStatus({});
    process->write("stop\n");process->closeWriteChannel();
    QPointer<QProcess> worker(process);
#ifdef Q_OS_WIN
    auto* check=new QTimer(process);
    connect(check,&QTimer::timeout,this,[this,worker]{
        if(worker&&process==worker)collectExitedWorker(worker);
    });
    check->start(250);
#endif
    QTimer::singleShot(3000,this,[this,worker]{
        if(!worker||process!=worker||worker->state()==QProcess::NotRunning)return;
#ifdef Q_OS_WIN
        if(collectExitedWorker(worker))return;
#endif
        worker->kill();
    });
}
void NeuronLabWorkspace::finishForExit(){
    // waitForFinished drains the pipes and runs the normal finished handler
    // synchronously, without dispatching user input or arbitrary queued work.
    QPointer<QProcess> worker(process);
    if(!worker)return;
    QScopedValueRollback<bool> draining(drainingForExit,true);
    if(portalRun.phase!="stopping")cancel();
    if(worker&&worker->state()!=QProcess::NotRunning&&!worker->waitForFinished(3000)
       &&worker&&worker->state()!=QProcess::NotRunning){
        if(process==worker)requestedStop=true;
        worker->kill();
        worker->waitForFinished(1500);
    }
    require((!worker||worker->state()==QProcess::NotRunning)&&!process,
            trLab("Консоль лаборатории ещё не завершила работу.","The laboratory console has not finished yet."));
}
bool NeuronLabWorkspace::atEnd() const{
    return record.count()&&record.val(record.count()-1,1)>=duration->value()/1000.-1e-12;
}
void NeuronLabWorkspace::nextBlock(){
    if(!process||requestedStop||busy||paused)return;
    if(atEnd()){
        portalRun.transition("stopping");
        process->write("stop\n");process->closeWriteChannel();return;
    }
    int count=single||!record.count()?1:packet;
    if(speed->currentIndex()&&series.index<0)count=qMax(1,qMin(count,int(.032*model.hz/std::pow(10.,speed->currentIndex()-1))));
    auto idx=record.col(edge);
    if(idx>=2&&record.customEdge(idx))count=1;
    if(record.count()&&!edge.isEmpty()&&idx<2){paused=true;invalidateControl();setStatus(trLab("Канал не записан","Missing channel"));buttons();return;}
    busy=true;process->write(QString("%1 %2 %3\n").arg(count).arg(duration->value()*.001,0,'g',15).arg(idx).toUtf8());
}
void NeuronLabWorkspace::lines(){
    while(process&&process->canReadLine()){
        auto line=process->readLine().trimmed();
        if(line.startsWith("LAB READY")){
            if(portalRun.phase=="starting")portalRun.transition("running");
            busy=false;nextBlock();continue;
        }
        if(!line.startsWith("LAB DATA ")){stderrText=(stderrText+"\n"+QString::fromLocal8Bit(line)).right(2500);continue;}
        busy=false;auto pieces=line.split(' ');int before=record.count();
        if(!before){
            record.init(json(directory+"/trace.json"));record.configure(channelSettings);
            record.origin=trLab("Расчёт пользователя","User run");
            auto components=record.meta["components"].toObject();
            for(auto key:paths(model.model))require(components.contains(key),"Missing component · "+key);
            require(record.hz==model.hz,"Clock mismatch");
            if(series.index>=0){
                const auto key=series.plan["channel"].toString();
                const int c=record.col(key);
                require(c>=2,trLab("Собранная модель не записывает %1.","The assembled model does not record %1.").arg(key));
                const int metric=series.plan["metric"].toInt();
                if((metric>=3&&metric<=6)||metric==8)
                    require(record.input(c)||record.spikes(c),trLab("Нужен импульсный отклик.","A spike output is required."));
            }
            auto actual=Project::parse(load(directory+"/assembled.xml"));
            diagram->setAssembled(actual);
            auto pairKey=[](Link l){return l.a+"."+l.port+" → "+l.b+"."+l.input;};
            QSet<QString> observed;
            for(auto pair:links(actual))observed.insert(pairKey(pair));
            for(auto pair:links(model.model))require(observed.contains(pairKey(pair)),"Missing physical link · "+pairKey(pair));
            for(auto key:paths(model.model)){
                auto requested=node(model.model,key).attribute("Class");
                require(components[key].toString()==requested,"Actual class differs · "+key+" "+components[key].toString()+" / "+requested);
            }
        }
        QFile data(directory+"/trace.bin");
        require(data.open(QIODevice::ReadOnly)&&data.seek(8LL*before*record.names.size()),data.fileName());
        const int total=pieces.value(2).toInt();
        const auto packetData=data.readAll();
        require(total>before&&packetData.size()==8LL*(total-before)*record.names.size(),"Partial data");
        record.append(packetData);
        portalRun.ticks=record.count();
        observe([&]{practice.accepted(portalRun.id,record,paused||single,single);});
        if(!before){
            bindTrace();
            if(series.index>=0)restoreSeriesChannels();
        }
        auto cost=pieces.value(4).toLongLong();cpu+=cost;
        if(before&&cost>0)packet=qBound(1,int(qMin(4096.,40000000.*(total-before)/cost)),4096);
        cursor->setMaximum(total-1);cursor->setValue(total-1);
        auto now=record.val(total-1,1);
        time->setText(QString("%1 ms  ·  #%2  ·  Δt %3 µs  ·  %4 Hz  ·  %5 s  ·  %6%")
           .arg(num(now*1e3)).arg(total).arg(num((now-record.val(total-1,0))*1e6)).arg(model.hz).arg(num(clock.elapsed()*.001,4))
           .arg(qMin(100,int(100000*now/duration->value()))));
        if(requestedStop){setStatus({});continue;}
        if(atEnd()){
            portalRun.transition("stopping");
            process->write("stop\n");process->closeWriteChannel();continue;
        }
        const int edgeColumn=record.col(edge);
        bool hit=pieces.value(3)=="1"||(!before&&edgeColumn>=2&&record.val(0,edgeColumn)>0);
        if(edgeColumn>=2&&record.customEdge(edgeColumn))
            hit=record.crossing(total-1,edgeColumn);
        if(single||hit)paused=true;
        // Only a confirmed boundary changes the revision, not every packet.
        if(paused)invalidateControl();
        QString phase=paused?trLab("Пауза","Paused"):trLab("Расчёт","Running");
        if(series.index>=0)phase+=QString(" %1 / %2").arg(series.index+1).arg(series.plan["points"].toArray().size());
        if(cpu>0)phase+=QString(" · %1 µs / %2 · %3 Hz").arg(num(double(cpu)/total/1e3,4)).arg(trLab("такт","tick")).arg(num(1e9*total/cpu,5));
        setStatus(phase);buttons();
        if(paused){metrics();return;}
        auto wait=speed->currentIndex()&&series.index<0 ? int((total-before)*1e3*std::pow(10.,speed->currentIndex()-1)/model.hz):0;
        QTimer::singleShot(wait,process,[this]{nextBlock();});
    }
}
void NeuronLabWorkspace::finish(bool ok){
    portalRun.transition("stopping");
    process->deleteLater();process=nullptr;paused=busy=false;buttons();
    guard([&]{
        // undo() and series restoration both clear the plotted trace. Keep
        // the acknowledged count of this worker, unless a new one took over.
        auto last=portalRun;
        last.advance();
        last.phase="failed";
        auto publish=qScopeGuard([&]{
            if(portalRun.id.isEmpty()||portalRun.id==last.id)portalRun=last;
        });
        if(ok||(requestedStop&&record.count())){
            // A forced stop can leave an incomplete tail in the worker's file.
            // Archive only acknowledged samples and leave the raw file intact.
            if(!ok)directory=home()+"/Interrupted-"+stamp();
            try{
                if(series.index>=0)restoreSeriesChannels();
                metrics();archiveRun();
                if(series.index<0)observe([&]{practice.finished(portalRun.id,ok,requestedStop,record,reference,original,model);});
            }catch(...){
                // The worker is gone but its point was never committed. Leave the
                // raw files intact and allow Continue to retry in a new folder.
                if(series.index>=0)pointFinished(false);
                throw;
            }
            const auto outcome=requestedStop?
                trLab("Остановлено · #%1 · %2 мс","Stopped · #%1 · %2 ms")
                    .arg(record.count()).arg(num(record.val(record.count()-1,1)*1000)):
                trLab("Готово","Complete");
            setStatus(outcome+(!ok?trLab(" · сохранены подтверждённые отсчёты"," · acknowledged samples saved"):QString())+"   ·   "+directory);
        }else if(requestedStop){
            // Cancellation before LAB DATA is not a failed validation.
            // In particular, keep the user's last edit available to retry.
            stderrText.clear();
            setStatus(trLab("Расчёт остановлен до первого отсчёта","Stopped before the first sample"));
        }else{
            const auto failedRun=directory; // undo() clears the active run
            const auto diagnostic=stderrText;
            record={};bindTrace();
            if(!editor.undo.empty()&&series.index<0&&changed){
                undo(false);
                stderrText=trLab("Восстановлена предыдущая копия. ","Restored the previous copy. ")+diagnostic.right(360);
            }
            QString message=trLab("Ошибка расчёта","Run failed")+" · "+stderrText.right(480);
            try{
                require(!failedRun.isEmpty(),trLab("Нет каталога расчёта","No run directory"));
                save(failedRun+"/error.log",diagnostic.toUtf8());
            }catch(const std::exception& e){
                message+=trLab(" · Журнал не сохранён. "," · Could not save log. ")+QString::fromUtf8(e.what());
            }
            setStatus(message);
        }
        if(series.index>=0)pointFinished(ok&&!requestedStop);
        if(requestedStop)last.phase="cancelled";
        else if(ok&&last.ticks>0)last.phase="completed";
    });
}
int NeuronLabWorkspace::referenceChannel(int c)const{
    const auto& t=current();
    if(c<2||c>=t.names.size()||cmp.runId!=t.id||cmp.referenceId!=reference.id)return -1;
    if(c==channel()){
        const int r=cmp.other->currentData().toInt();
        return r>=2&&reference.names.value(r)==cmp.other->currentText()?r:-1;
    }
    const auto key=t.names[c];
    return reference.col(cmp.references.value(key,key));
}
void NeuronLabWorkspace::selectReference(){
    QSignalBlocker block(cmp.other);
    const auto key=cmp.signal->currentText();
    cmp.other->setCurrentIndex(key.isEmpty()?-1:cmp.other->findText(cmp.references.value(key,key)));
    cmp.signal->setToolTip(key);
    cmp.other->setToolTip(cmp.other->currentIndex()<0?cmp.other->placeholderText():cmp.other->currentText());
}
void NeuronLabWorkspace::bindTrace(bool filterOnly){
    auto& t=current();
    const auto oldCursor=cursor->value();
    if(cmp.runId!=t.id || cmp.referenceId!=reference.id){
        if(cmp.referenceId!=reference.id)cmp.references.clear();
        cmp.runId=t.id;cmp.referenceId=reference.id;cmp.preferredSignal.clear();
    }
    auto old=cmp.preferredSignal.isEmpty()?cmp.signal->currentText():cmp.preferredSignal;
    auto stimulus=cmp.input->currentText();
    if(stimulus.isEmpty())stimulus=t.assigned("stimulus");
    if(old.isEmpty())old=t.assigned("potential");
    auto response=series.response->currentText();
    if(response.isEmpty())response=t.assigned("response");
    series.response->clear();series.response->addItem("");series.response->addItems(t.names.mid(2));series.response->setCurrentText(response);
    if(!stage.isEmpty()){old=stage;stage.clear();}
    QSignalBlocker a(cmp.signal),b(cmp.other),c(cmp.input);
    cmp.signal->clear();cmp.other->clear();cmp.input->clear();
    for(int i=2;i<reference.names.size();++i)cmp.other->addItem(reference.names[i],i);
    int initial=-1;
    for(int i=2;i<t.names.size();++i){
        auto key=t.names[i];
        if(t.input(i)||t.spikes(i))cmp.input->addItem(key);
        bool potential=t.role(i)=="potential"||(t.role(i).isEmpty()&&
            (key.contains("Potential")||key.endsWith("Output[0]")||key.endsWith("Channel.Output")));
        switch(cmp.group->currentIndex()){
            case 1:if(!t.input(i))continue;break;
            case 2:if(!potential)continue;break;
            case 3:if(!t.spikes(i))continue;break;
            case 4:if(!key.contains("Synapse")&&!key.contains("Conductance")&&!key.contains("Transmitter"))continue;break;
            case 5:if(!key.contains("Channel"))continue;break;
            case 6:if(!key.contains("Generator")&&!key.contains("LTZone"))continue;break;
        }
        if(initial<0&&(key.endsWith("Output[0]")||key.endsWith("SumPotential")||key.endsWith("ExcChannel.Output")))initial=cmp.signal->count();
        cmp.signal->addItem(key,i);
    }
    if(stimulus.isEmpty()){
        const bool preset=card.value("kind")!="user"&&cmp.input->findText("PGenerator.Output")>=0;
        stimulus=preset?QString("PGenerator.Output"):t.names.value(t.firstInput());
    }
    cmp.input->setCurrentIndex(cmp.input->findText(stimulus));
    cmp.input->setToolTip(stimulus);
    cmp.signal->setCurrentIndex(qMax(0,initial));cmp.signal->setCurrentText(old);
    if(cmp.preferredSignal.isEmpty())cmp.preferredSignal=cmp.signal->currentText();
    selectReference();
    cursor->setRange(0,qMax(0,t.count()-1));cursor->setValue(filterOnly?oldCursor:0);
    auto label=card["name"].toString()+"    ·    "+(record.count()?record.origin:trLab("Просмотр записи","Playback"))+"    ·    "+
        (reference.origin=="archive"?trLab("Архив NeuroModeler","NeuroModeler archive"):reference.origin=="current"?trLab("Контроль текущей версии","Current control"):reference.origin);
    if(card["fixed"].toInt()==32000)label+=" · 32 000 → 992 ms";
    name->setText(label);name->setToolTip(label);diagram->bind();metrics();
}
void NeuronLabWorkspace::configureChannel(){
    require(!process&&current().count(),trLab("Выполните первый расчёт или откройте запись.","Run once or open a recording."));
    QDialog d(this);d.setObjectName("channelSettings");
    d.setProperty("helpTopic","neuron-lab.html#channel");
    d.setWindowTitle(trLab("Настроить канал","Configure channel"));
    auto form=new QFormLayout(&d);
    auto field=[&](QString id,QString label,QStringList items={}){
        auto* box=combo(items);box->setObjectName(id);box->setMinimumContentsLength(24);
        form->addRow(label,box);return box;
    };
    auto* source=field("source",trLab("Запись","Recording"));
    if(record.count())source->addItem(trLab("Текущая","Current"),0);
    if(reference.count())source->addItem(trLab("Опора","Reference"),1);
    auto* component=field("component",trLab("Компонент","Component"));
    auto* property=field("property",trLab("Свойство","Property"));
    auto* index=field("index",trLab("Индекс","Index"));
    auto* selected=wrap();selected->setTextFormat(Qt::PlainText);form->addRow(selected);
    auto* role=field("role",trLab("Роль","Role"),{trLab("Без назначения","Unassigned"),trLab("Стимул","Stimulus"),
        trLab("Потенциал","Potential"),trLab("Отклик серии","Series response")});
    auto* kind=field("kind",trLab("Тип сигнала","Signal type"),{trLab("По данным записи","From recording"),
        trLab("Непрерывный","Continuous"),trLab("События по порогу","Threshold events")});
    auto* unit=field("unit",trLab("Единица","Unit"),{"a.u.","pulse","V","mV","s","ms","A","Hz"});unit->setEditable(true);
    auto* clockBox=field("time",trLab("Время","Time"),{trLab("По данным записи","From recording"),"t0","t1"});
    auto* direction=field("direction",trLab("Переход","Edge"),{trLab("Нарастание · ≤ → >","Rising · ≤ → >"),
        trLab("Спад · > → ≤","Falling · > → ≤")});
    auto* threshold=number(0,-1.e12,1.e12,10);threshold->setObjectName("threshold");form->addRow(trLab("Порог","Threshold"),threshold);
    auto* hint=wrap(trLab("Единица меняет подпись без пересчёта значений. Для пороговых событий первый отсчёт сравнивается с нулём.",
                          "The unit labels the original values without conversion. For threshold events the first sample is compared with zero."));
    hint->setMaximumWidth(440);form->addRow(hint);
    auto* actions=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    actions->button(QDialogButtonBox::Ok)->setText(trLab("Применить","Apply"));
    actions->button(QDialogButtonBox::Cancel)->setText(trLab("Отмена","Cancel"));form->addRow(actions);
    auto target=[&]() -> Trace& {return source->currentData().toInt()?reference:record;};
    const QStringList roles={"","stimulus","potential","response"},types={"","continuous","edge"};
    auto split=[](QString key){
        const int pos=key.lastIndexOf('.');
        auto prop=key.mid(pos+1);
        const auto m=QRegularExpression("\\[(\\d+)\\]$").match(prop);
        const auto idx=m.hasMatch()?m.captured(1):QString();
        if(m.hasMatch())prop.truncate(m.capturedStart());
        return QStringList{pos<0?QString():key.left(pos),prop,idx};
    };
    auto update=[&]{
        direction->setEnabled(kind->currentIndex()==2);threshold->setEnabled(kind->currentIndex()==2);
    };
    auto populate=[&](int level){
        QSignalBlocker a(component),b(property),c(index);
        auto& t=target();
        const int initial=source->currentData().toInt()&&record.count()?referenceChannel(channel()):channel();
        const auto parts=split(t.names.value(initial));
        if(level==0)component->clear();
        if(level<=1)property->clear();
        if(level<=2)index->clear();
        for(int step=level;step<3;++step){
            auto* box=step==0?component:step==1?property:index;
            for(int i=2;i<t.names.size();++i){
                const auto p=split(t.names[i]);
                if(step>=1&&p[0]!=component->currentData().toString())continue;
                if(step>=2&&p[1]!=property->currentData().toString())continue;
                const auto text=p[step].isEmpty()?QString("—"):p[step];
                if(step==2)box->addItem(text,i);
                else if(box->findData(p[step])<0)box->addItem(text,p[step]);
            }
            if(level==0){
                const int match=step==2?box->findData(initial):box->findData(parts[step]);
                if(match>=0)box->setCurrentIndex(match);
            }
        }
        const int col=index->currentData().toInt();
        const auto cfg=t.settings(col);
        role->setCurrentIndex(qMax(0,roles.indexOf(cfg.value("role").toString())));
        kind->setCurrentIndex(qMax(0,types.indexOf(cfg.value("type").toString())));
        direction->setCurrentIndex(cfg.value("falling").toBool()?1:0);
        threshold->setValue(cfg.value("threshold").toDouble());
        clockBox->setCurrentIndex(cfg.value("clock").toInt(-1)+1);
        unit->setCurrentText(t.unit(col));
        selected->setText(t.names.value(col)+" · "+t.clockName(col));
        actions->button(QDialogButtonBox::Ok)->setEnabled(col>=2);
        update();
    };
    for(auto* box:{source,component,property,index})
        connect(box,qOverload<int>(&QComboBox::currentIndexChanged),&d,[&,box]{
            populate(box==source?0:box==component?1:box==property?2:3);
        });
    connect(kind,qOverload<int>(&QComboBox::currentIndexChanged),&d,[&]{update();});
    connect(actions,&QDialogButtonBox::accepted,&d,[&]{
        const int col=index->currentData().toInt();
        const auto& t=target();
        if(unit->currentText().trimmed().isEmpty()||(role->currentIndex()==1&&
            !(kind->currentIndex()==2||(kind->currentIndex()==0&&(t.generator(col)||t.spikes(col)))))){
            hint->setText(trLab("Укажите единицу. Для стимула нужен импульсный канал или порог.",
                                "Specify a unit. A stimulus requires spikes or a threshold."));return;
        }
        d.accept();
    });
    connect(actions,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    populate(0);if(!d.exec())return;
    auto& t=target();
    const int col=index->currentData().toInt();
    const auto key=t.names.value(col),chosen=roles.at(role->currentIndex());
    auto channels=t.meta.value("channelSettings").toObject();
    if(!chosen.isEmpty())for(auto it=channels.begin();it!=channels.end();++it){
        auto setting=it.value().toObject();
        if(setting.value("role")==chosen){setting.remove("role");it.value()=setting;}
    }
    channels[key]=QJsonObject{{"role",chosen},{"type",types.at(kind->currentIndex())},
        {"unit",unit->currentText().trimmed()},{"clock",clockBox->currentIndex()-1},
        {"threshold",threshold->value()},{"falling",direction->currentIndex()==1}};
    t.configure(channels);
    if(&t==&record)channelSettings=channels;
    plot->resetRanges();changed=true;cmp.group->setCurrentIndex(0);bindTrace(true);
    if(&t==&record||!record.count()){
        cmp.signal->setCurrentText(key);
        if(chosen=="stimulus")cmp.input->setCurrentText(key);
        if(chosen=="response")series.response->setCurrentText(key);
    }else cmp.other->setCurrentText(key);
    metrics();buttons();setStatus(key+" · "+t.unit(col)+" · "+t.clockName(col));
}
void NeuronLabWorkspace::seek(double seconds){cursor->setValue(current().index(seconds));}
void NeuronLabWorkspace::moveEvent(int direction){
    auto& t=current();int c=channel();
    if(!t.spikes(c)&&!t.input(c))c=t.col(cmp.input->currentText());
    QVector<int> rows;
    t.events(c,0,1e10,false,&rows);
    if(direction<0)std::reverse(rows.begin(),rows.end());
    for(int next:rows)if(direction*(next-cursor->value())>0){cursor->setValue(next);return;}
}
void NeuronLabWorkspace::metrics(){
    auto& t=current();int c=channel();stim.line->update();cmp.results->setRowCount(0);scheme->update();plot->update();cmp.summary->clear();
    updateSeriesMetrics();
    if(series.refreshPreview)series.refreshPreview();
    cmp.coverage->clear();
    if(!t.count()||c<2||right()<=left()){
        info->clear();cmp.coverage->hide();cmp.difference->setChecked(false);cmp.difference->setEnabled(false);return;
    }
    bool events=t.spikes(c)||t.input(c);
    auto last=t.val(t.count()-1,1);auto end=qMin(last,right());
    const int r=referenceChannel(c);
    auto m=measure(t,c,left(),end+1e-13,record.count()&&r>=2?&reference:nullptr,r,t.col(cmp.input->currentText()));
    info->setText("t = "+num(timeAt()*1000)+" ms     "+t.names[c]+"  "+num(t.val(cursor->value(),c))+" "+t.unit(c));
    QString local=trLab("Окно [%1 … %2] мс, %3","Window [%1 … %2] ms, %3")
        .arg(num(left()*1000),num(end*1000),t.clockName(c));
    QString coverage,reason;
    const bool comparing=record.count()&&reference.count();
    if(comparing){
        if(r<2)reason=trLab("Выберите канал опоры.","Select a reference channel.");
        else if(t.unit(c)!=reference.unit(r))
            reason=trLab("Разные единицы (%1 и %2).","Different units (%1 and %2).").arg(t.unit(c),reference.unit(r));
        else if(events!=(reference.input(r)||reference.spikes(r)))
            reason=trLab("Разные типы сигналов.","Incompatible signal types.");
        else if(!std::isfinite(m.commonFirst))
            reason=trLab("Нет общих отсчётов в выбранном окне.","No shared samples in the selected window.");
        else{
            coverage=trLab("Общее окно [%1 … %2] мс, %3 / %4","Common window [%1 … %2] ms, %3 / %4")
                .arg(num(m.commonFirst*1000),num(m.commonLast*1000),t.clockName(c),reference.clockName(r));
            coverage+=events?trLab(" · фронты ±0,25 мс"," · edges ±0.25 ms"):
                trLab(" · пар %1, линейная интерполяция %2"," · %1 pairs, %2 linearly interpolated").arg(m.matched).arg(m.interpolated);
        }
    }
    if(!reason.isEmpty())coverage=reason;
    const QString detail=coverage.isEmpty()?local:local+"\n"+coverage;
    cmp.coverage->setText(detail);cmp.coverage->show();
    // With only an archive open, allow choosing a display mode for the next run.
    const bool delta=!record.count()||(comparing&&m.matched>0&&cmp.overlay->isChecked());
    cmp.difference->setEnabled(delta);
    if(!delta)cmp.difference->setChecked(false);
    cmp.difference->setToolTip(!reason.isEmpty()?reason:events?
        trLab("Для разрядов сравниваются события.","Spike signals use event matching."):
        trLab("Разность непрерывных сигналов при включённой опоре.","Continuous signal difference with the reference enabled."));
    auto add=[&](QString label,double v){
        if(!std::isfinite(v))return;
        row(cmp.results,{label,num(v,10)});
        cmp.results->item(cmp.results->rowCount()-1,1)->setToolTip(detail);
    };
    const bool constant=std::isfinite(m.maximum)&&m.maximum==m.minimum;
    add("Min · "+t.unit(c),m.minimum);add("Max · "+t.unit(c),m.maximum);
    const auto flat=trLab("постоянный сигнал, максимум не уникален","constant signal, non-unique maximum");
    if(constant)row(cmp.results,{"t max · ms",flat});else add("t max · ms",m.peak*1000);
    QString text="min "+num(m.minimum)+"   max "+num(m.maximum)+"  "+t.unit(c)+"   ·   "+
        (constant?flat:"t max "+num(m.peak*1000)+" ms");
    if(events){
        add(trLab("События","Events"),m.count);add("N / T · Hz",m.frequency);add("1 / ISI · Hz",m.isiRate);
        add("ISI · ms",1000*m.interval);add(trLab("В пачке ≤20 мс","Burst ≤20 ms"),m.burst);
        add(trLab("Длительность, мс","Width, ms"),1000*m.width);add(trLab("Задержка, мс","Latency, ms"),1000*m.latency);
        add("φ · °",m.phase);text+="  ·  N "+QString::number(m.count)+"   "+num(m.frequency)+" Hz";
        if(record.count()&&r>=2&&reference.unit(r)==t.unit(c)){
            add(trLab("Пропуски","Missed"),m.missed);add(trLab("Лишние","Extra"),m.extra);
        }
    }
    add("Δt max · ms",m.peakDelay*1000);add("RMSE",m.rms);add("L2 / L2 ref · %",m.relative*100);add("max |Δ|",m.maxError);add("ΔV / ΔV ref",m.attenuation);
    if(std::isfinite(m.rms))text+="   ·   RMSE "+num(m.rms,5)+(m.interpolated?trLab(" (интерполяция)"," (interpolated)"):"");
    if(!reason.isEmpty())text=reason+"   ·   "+text;
    cmp.summary->setText(text);cmp.summary->setToolTip(text+"\n"+detail);
}
}
