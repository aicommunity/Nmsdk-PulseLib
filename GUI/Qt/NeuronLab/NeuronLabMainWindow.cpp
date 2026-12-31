#include "NeuronLabWorkspace.h"
#include "UiDensity.h"
#include "UContextHelp.h"
#include "../../../../../Rdk/Deploy/Include/rdk_init.h"
#include "../../../../../Rdk/Deploy/Include/rdk_cpp_init.h"
#include "../../../../../Rdk/Core/Application/UApplication.h"
#include "../../../../../Rdk/GUI/Qt/UModernDiagramNodeItem.h"
namespace NMSDK::lab {
scenarios::ScenarioDescriptor labScenario(){
    return {"neuron-lab",trLab("Нейронные эксперименты","Neuron experiments"),
        trLab("Повторите эксперимент из статьи, измените устройство клетки и сравните отклики нейронов на общих графиках.",
              "Replay published experiments, modify a cell and compare neural responses on shared time axes."),
        [](QPainter& p,QRectF rect){
            p.save();p.setRenderHint(QPainter::Antialiasing);p.translate(rect.topLeft());p.scale(rect.width()/330,rect.height()/160);
            p.setPen(QPen(QColor("#117b97"),5,Qt::SolidLine,Qt::RoundCap));
            for(int i=0;i<3;i++){
                QPointF base(76,38+42*i);
                p.drawLine(base,QPointF(136,80));
                for(int sign:{-1,1})p.drawLine(base,QPointF(35,base.y()+sign*15));
            }
            p.setBrush(QColor("#97dfcf"));p.drawEllipse(QPointF(136,80),23,23);
            p.setPen(QPen(QColor("#ec9455"),4));
            QPainterPath line;line.moveTo(160,80);
            for(int x:{172,221,270}){
                line.cubicTo(x,80,x,26,x+8,26);line.cubicTo(x+18,26,x+17,120,x+28,110);line.lineTo(x+41,80);
            }
            p.drawPath(line);p.restore();
        },"Neuron Experiments"};
}
void installLabCopyAction(QMainWindow& w,RDK::UApplication& app,std::function<void(QString)> start){
    auto* menu=w.findChild<QMenu*>("menuFile");
    if(!menu)return;
    auto* study=new QAction("Open Model Copy in Neuron Experiments",menu);
    study->setProperty("helpTopic","neuron-lab.html#designer");
    menu->insertAction(w.findChild<QAction*>("actionCloseConfig"),study);
    study->setToolTip(QStringLiteral("Перенести копию всей модели с текущими правками / Copy the whole model including unsaved edits"));
    study->setStatusTip(study->toolTip());
    QObject::connect(menu,&QMenu::aboutToShow,&w,[study,&app]{
        study->setEnabled(app.GetProjectOpenFlag()&&!app.IsChannelStarted(0));
    });
    QObject::connect(study,&QAction::triggered,&w,[&w,&app,start]{
        try{
            using namespace RDK;
            require(app.GetProjectOpenFlag()&&!app.IsChannelStarted(0),trLab("Откройте конфигурацию и остановите расчёт.","Open a configuration and stop the simulation."));
            Project project;project.open(QDir(QString::fromLocal8Bit(app.GetProjectPath().c_str())).filePath(QString::fromLocal8Bit(app.GetProjectFileName().c_str())));
            QByteArray xml=MModel_SaveComponent(0,"",ptPubParameter|ptPubSysParameter);
            project.model=Project::parse(xml);project.params=project.model.cloneNode(true).toDocument();
            project.params.documentElement().setTagName("SaveProperties");
            auto e=root(project.params);e.removeChild(e.firstChildElement("Links"));
            QString selected;
            for(auto view:w.findChildren<QGraphicsView*>())if(view->isVisible() && view->scene())
                for(auto obj:view->scene()->selectedItems())if(auto item=dynamic_cast<UModernDiagramNodeItem*>(obj))selected=item->nodeName;
            auto dir=home()+"/Designer-"+stamp();
            auto path=project.publish(dir);
            save(dir+"/selection.txt",selected.toUtf8());start(path);
        }catch(std::exception& e){if(qEnvironmentVariableIsSet("NMSDK_LAB_TEST"))qWarning()<<e.what();else QMessageBox::warning(&w,labScenario().title,QString::fromUtf8(e.what()));}
    });
    study->setObjectName("neuronLabCopy");
}
NeuronLabMainWindow::NeuronLabMainWindow(){
    setObjectName("NeuronLab");setWindowTitle(labScenario().title+" · NeuroModeler");
    workspace=new NeuronLabWorkspace(this);setCentralWidget(workspace);
    workspace->setProperty("helpTopic","neuron-lab.html#catalog");
    auto view=menuBar()->addMenu(trLab("Вид","View"));
    view->setObjectName("workspaceView");
    view->menuAction()->setProperty("helpTopic","neuron-lab.html#mode");
    Gui::UiDensityController::instance()->addMenu(view,russian());
    auto experiments=menuBar()->addMenu(trLab("Эксперимент","Experiment"));
    experiments->menuAction()->setProperty("helpTopic","neuron-lab.html#open");
    experiments->addAction(trLab("Папка исследований","Research folder"),this,[]{QDesktopServices::openUrl(QUrl::fromLocalFile(home()));})
        ->setProperty("helpTopic","neuron-lab.html#archive");
    experiments->addAction(trLab("Открыть архив или конфигурацию…","Open archive or configuration…"),workspace->findChild<QPushButton*>("open"),&QPushButton::click,QKeySequence::Open)
        ->setProperty("helpTopic","neuron-lab.html#open");
    auto* saveCopy=experiments->addAction(trLab("Сохранить копию","Save copy"),workspace->saveButton,&QPushButton::click,QKeySequence::Save);
    workspace->saveCopyAction=saveCopy;
    connect(workspace->stack,&QStackedWidget::currentChanged,workspace,[this]{workspace->buttons();});
    workspace->buttons();
    auto* exportArch=experiments->addAction(trLab("Архив с данными…","Export archive…"),this,[this]{
        workspace->guard([this]{
            if(workspace->process)return;
            auto dest=QFileDialog::getExistingDirectory(this,labScenario().title,home());
            if(!dest.isEmpty()){
                const auto folder=dest+"/NeuronLab-"+stamp();
                workspace->archive(folder,trLab("Экспорт","Export"));
                if(isVisible())workspace->observe([&]{workspace->practice.copied(folder,workspace->record);});
            }
        });
    });
    UContextHelp::assign("neuron-lab.html#archive",{saveCopy,exportArch});
    experiments->addSeparator();
    auto* toDesigner=experiments->addAction(trLab("Открыть копию в проектировании","Open copy in Designer"),this,[this]{
        workspace->guard([this]{workspace->designer();});
    });
    toDesigner->setProperty("helpTopic","neuron-lab.html#designer");
    connect(experiments,&QMenu::aboutToShow,this,[this,saveCopy,exportArch,toDesigner]{
        const bool available=workspace->canSave()&&!workspace->process;
        saveCopy->setEnabled(available);
        exportArch->setEnabled(available);
        toDesigner->setEnabled(available&&!workspace->model.file.isEmpty());
    });
    auto* help=menuBar()->addMenu(trLab("Справка","Help"));
    help->setObjectName("menuAbout");
    help->menuAction()->setProperty("helpTopic","neuron-lab.html#help");
    auto* manual=new UContextHelp(this,nullptr,"neuron-lab.html",russian()?"ru":"en");
    help->addAction(trLab("Нейронные эксперименты (F1)","Neuron experiments (F1)"),this,[manual]{manual->open();})
        ->setProperty("helpTopic","neuron-lab.html#help");
    help->addAction(trLab("Все разделы NeuroModeler","All NeuroModeler guides"),this,[manual]{manual->open("index.html");})
        ->setProperty("helpTopic","neuron-lab.html#help");
}
QJsonArray NeuronLabMainWindow::courseEvidence() const{
    return workspace->practice.evidence();
}
QJsonObject NeuronLabMainWindow::portalState() const{
    return workspace->portalState();
}
QJsonObject NeuronLabMainWindow::portalCommand(const QJsonObject& request){
    return workspace->portalCommand(request);
}
bool NeuronLabMainWindow::activate(const scenarios::ScenarioContext& ctx){
    workspace->invalidateControl();
    context=ctx;
    if(first){first=false;if(!restoreGeometry(workspace->prefs.value("geometry").toByteArray()))showMaximized();}
    show();raise();activateWindow();
    if(!ctx.config.isEmpty()){
        bool loaded=false;
        workspace->guard([&]{
            require(!workspace->process,trLab("Перед открытием копии остановите расчёт в нейронных экспериментах.",
                                             "Stop the running neuron experiment before opening another copy."));
            workspace->openFile(ctx.config);loaded=true;
        });
        if(!loaded){hide();return false;}
    }
    return true;
}
void NeuronLabMainWindow::suspend(){
    workspace->invalidateControl();
    workspace->diagram->popout(false);
    workspace->saveLayout();workspace->prefs.setValue("geometry",saveGeometry());hide();
}
namespace {
QWidget* visibleHost(QWidget* lab){
    if(auto* active=QApplication::activeWindow();active&&active->isVisible())return active;
    if(lab->isVisible())return lab;
    for(auto* w:QApplication::topLevelWidgets())
        if(w->isVisible()&&qobject_cast<QMainWindow*>(w))return w;
    return nullptr;
}
bool exitDialog(QWidget* lab,const QString& message,bool question){
    QDialog panel(visibleHost(lab));
    panel.setObjectName(question?"labExitQuestion":"labExitWarning");
    panel.setProperty("helpTopic","neuron-lab.html#exit");
    panel.setWindowTitle(labScenario().title);
    panel.setWindowFlag(Qt::WindowContextHelpButtonHint,false);
    auto* layout=new QVBoxLayout(&panel);
    layout->setContentsMargins(18,16,18,16);
    layout->setSpacing(18);
    auto* label=new QLabel(&panel);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setMinimumWidth(390);
    label->setText(message);
    layout->addWidget(label);
    auto* controls=new QDialogButtonBox(&panel);
    layout->addWidget(controls);
    if(question){
        auto* yes=controls->addButton(QDialogButtonBox::Yes);
        yes->setAutoDefault(false);
    }
    auto* back=controls->addButton(question?QDialogButtonBox::No:QDialogButtonBox::Ok);
    back->setDefault(true);
    back->setFocus();
    QObject::connect(controls,&QDialogButtonBox::accepted,&panel,&QDialog::accept);
    QObject::connect(controls,&QDialogButtonBox::rejected,&panel,&QDialog::reject);
    return panel.exec()==QDialog::Accepted;
}
}
bool NeuronLabMainWindow::canExit(){
    auto& w=*workspace;
    if(w.checkingExit)return false;
    QScopedValueRollback<bool> checking(w.checkingExit,true);
    w.exitError.clear();
    try{
        if(w.process){
            const auto project=w.portalProject,run=w.portalRun.id;
            const auto seriesFolder=w.series.index>=0?w.series.folder:QString();
            const auto prompt=seriesFolder.isEmpty()
                ?trLab("Остановить расчёт перед выходом?","Stop calculation before exiting?")
                :trLab("Остановить серию экспериментов перед выходом?","Stop the experiment series before exiting?");
            if(!exitDialog(this,prompt+"\n\n"+trLab("Лаборатория сохранит подтверждённые отсчёты.",
                                                   "The laboratory will save the acknowledged samples."),true))return false;
            // The modal event loop may have finished the worker, or moved
            // on to another point of the same series. Consent is not global.
            require(project==w.portalProject&&(run==w.portalRun.id||
                    (!seriesFolder.isEmpty()&&seriesFolder==w.series.folder&&(!w.process||w.series.index>=0))),
                    trLab("В лаборатории сменился эксперимент.","The laboratory experiment has changed."));
        }
        require(w.exitError.isEmpty(),w.exitError);
        w.retryArchives();
        w.saveDraft();
        w.finishForExit();
        require(w.exitError.isEmpty(),w.exitError);
        w.saveLayout();w.prefs.setValue("geometry",saveGeometry());
        return true;
    }catch(const std::exception& e){
        const auto message=trLab("Выход отменён. Устраните причину и повторите выход для сохранения эксперимента.",
                                 "Exit cancelled. Fix the problem and try exiting again to save the experiment.")
                          +"\n\n"+QString::fromUtf8(e.what());
        w.setStatus(message);
        exitDialog(this,message,false);
        return false;
    }
}
void NeuronLabMainWindow::closeEvent(QCloseEvent* e){e->ignore();if(context.exit)context.exit();}
void NeuronLabWorkspace::guard(std::function<void()> f){
    try{f();}catch(const std::exception& e){
        setStatus(QString::fromUtf8(e.what()));
        if(checkingExit)exitError=QString::fromUtf8(e.what());
        else if(!qEnvironmentVariableIsSet("NMSDK_LAB_TEST"))QMessageBox::warning(visibleHost(window()),labScenario().title,QString::fromUtf8(e.what()));
        else qWarning()<<e.what();
    }
}
QPushButton* NeuronLabWorkspace::button(QLayout* l,QString title,std::function<void()> f,QString id){
    auto b=new QPushButton(title);b->setObjectName(id);b->ensurePolished();b->setMinimumWidth(qMax(b->sizeHint().width(),b->fontMetrics().horizontalAdvance(title)+24));
    b->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Fixed);
    connect(b,&QPushButton::clicked,this,[this,f]{guard(f);});l->addWidget(b);return b;
}
QJsonObject NeuronLabWorkspace::catalogue() const {
    auto data=json(assets()+"/catalog.json");
    require(!data["publications"].toArray().isEmpty(),trLab("Обновите каталог лаборатории.","Update the laboratory catalogue."));
    return data;
}
QString NeuronLabWorkspace::descriptionPath(const QJsonObject& entry) const {
    return QFileInfo(assets()+"/../SpikeSamples/NM-Neurons/"+entry["path"].toString()).absolutePath()+"/README.md";
}
void NeuronLabWorkspace::setupCatalog(){
    auto& c=catalog;
    c.notify=[this](QString s){setStatus(s);};
    c.error=[this](QString s){guard([&]{require(false,s);});};
    c.setup(labScenario().title,prefs,*this,*this,russian());
    auto actions=c.commands;
    button(actions,trLab("+ Новый эксперимент","+ New experiment"),[this]{newProject();},"new")
        ->setProperty("helpTopic","neuron-lab.html#open");
    button(actions,trLab("Открыть…","Open…"),[this]{
        auto f=QFileDialog::getOpenFileName(this,labScenario().title,home(),"NeuroModeler (*.ini *.xml *.json *.csv *.tsv *.txt *.log);;* (*)");
        if(!f.isEmpty())openStudy(f);
    },"open")->setProperty("helpTopic","neuron-lab.html#open");
    c.recentButton=button(actions,trLab("Мои исследования","My research"),[this]{
        recent();
        catalog.openHistoryTab(catalog.recentButton->isChecked());
    });
    c.recentButton->setProperty("helpTopic","neuron-lab.html#archive");
    c.recentButton->setCheckable(true);
    recent();
}
void NeuronLabWorkspace::recent(){
    catalog.history->clear();
    QDir().mkpath(home());
    for(auto run:QDir(home()).entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Time)){
        auto file=run.absoluteFilePath()+"/experiment.json";
        if(!QFile::exists(file))continue;
        auto meta=QJsonDocument::fromJson(load(file)).object();
        auto label=meta["name"].toString()+"  ·  "+meta["state"].toString()+"  ·  "+run.lastModified().toString("dd.MM.yy HH:mm");
        catalog.history->addStudy(label,file);
    }
    if(!catalog.history->count()){
        auto* placeholder=new QListWidgetItem(trLab("Здесь появятся сохранённые расчёты и серии","Saved runs and series will appear here"),catalog.history);
        placeholder->setFlags(Qt::NoItemFlags);
    }
    if(catalog.kind && catalog.kind->currentIndex()==4)catalog.refreshCatalog();
}
void NeuronLabWorkspace::openCatalogExperiment(const QJsonObject& entry,QString topicId){
    QByteArray sourceDigest;
    Project p;p.open(assets()+"/../SpikeSamples/NM-Neurons/"+entry["path"].toString(),
                     entry["name"]=="Fig5"?&sourceDigest:nullptr);
    // Start from the article so its measurement window is applied and
    // switching the diagram off returns to the same explanation.
    attach(p,entry,{},4);
    practice.opened(sourceDigest,portalLabel=="Fig5");
    int lesson=article.lesson->findData(topicId);
    if(lesson>=0 && lesson!=article.lesson->currentIndex()){
        article.lesson->setCurrentIndex(lesson);
        explain();
    }
    showPanel(true);
    if(width()<1000)panels->setSizes({width()/3,width()*2/3});
    diagram->withPlot->setChecked(true);
    view->setCurrentIndex(5);
}
void NeuronLabWorkspace::newProject(){
    QStringList names={"SingleComparison","Fig5","N02Six","N05Return","N02Tree","N02Electric","IaFComparison","CableNeuronMulti"};
    QStringList titles={trLab("Составной нейрон и его аналог","Cell and equivalent"),"IaF + CSNM",trLab("Взаимное возбуждение","Reciprocal excitation"),trLab("Возвратное торможение","Recurrent inhibition"),trLab("Ветвление дендрита","Branch"),trLab("Электрический вход","Electrical input"),"IaF","Cable"};
    names<<"SingleComparison"<<"SingleComparison"<<"Fig5";
    titles<<trLab("Одна составная клетка","Single composite cell")<<trLab("Цепочка из двух клеток","Two-cell chain")<<trLab("Один NArticleNeuron","Single NArticleNeuron");
    bool ok=false;auto title=QInputDialog::getItem(this,labScenario().title,trLab("Шаблон","Template"),titles,0,false,&ok);if(!ok)return;
    auto e=findCard(names[titles.indexOf(title)]);Project p;p.open(assets()+"/../SpikeSamples/NM-Neurons/"+e["path"].toString());
    // A project created from a template is independent of its archived recording.
    attach(p,{{"kind","user"},{"name",title},{"template",e.value("name")},{"seconds",e.value("seconds")}}, {},0);
    changed=true;
    int which=titles.indexOf(title);
    if(which>=8){
        for(QString target:QStringList{"Recorder",which==10?"IaF":"Single"}){
            editor.nodes->setCurrentText(target);editor.action->setCurrentIndex(5);transform();
        }
        if(which==9){
            editor.nodes->setCurrentText("NSingle");editor.action->setCurrentIndex(0);transform();
            editor.source->setCurrentText("NSingle");editor.dest->setCurrentText("Cell1");editor.action->setCurrentIndex(6);transform();
        }
        editor.nodes->setCurrentText(which==10?"CSNM":"NSingle.Soma1");
    }
}
}
