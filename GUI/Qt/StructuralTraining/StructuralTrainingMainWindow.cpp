#include "UContextHelp.h"
#include "StructuralTrainingMainWindow.h"
#include <QCloseEvent>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMenuBar>
#include "UiDensity.h"
#include <QStatusBar>
#include <QToolBar>
#include <QDateTime>
#include <QInputDialog>
#include <QDesktopServices>
#include <QUrl>

namespace NMSDK::structural::ui {
namespace {
QString fileName(RDK::UApplication& app)
{
    return QDir(QString::fromLocal8Bit(app.GetProjectPath().c_str())).filePath(
        QString::fromLocal8Bit(app.GetProjectFileName().c_str()));
}
void neuron(QPainter& painter,QRectF rect)
{
    painter.save();
    painter.translate(rect.topLeft());painter.scale(rect.width()/340,rect.height()/160);
    painter.setRenderHint(QPainter::Antialiasing);
    for(int i=0;i<5;++i){
        double y=22+29*i;
        QColor color=QColor::fromHsv(164+i*16,190,154);
        painter.setPen(QPen(color,2.4));
        QPainterPath input;input.moveTo(12,y);double t=23+(i*19)%47;
        input.lineTo(t,y);input.lineTo(t+2,y-14);input.lineTo(t+5,y+5);input.lineTo(t+8,y);input.lineTo(85,y);
        painter.drawPath(input);
        QPainterPath dendrite;dendrite.moveTo(85,y);dendrite.cubicTo(134,y,123,80,174,80);
        painter.drawPath(dendrite);painter.setBrush(Qt::white);
        for(int j=0;j<4;++j)painter.drawEllipse(dendrite.pointAtPercent(j*.22),4,4);
        painter.setBrush(Qt::NoBrush);
    }
    painter.setPen(QPen(QColor("#166972"),3));painter.setBrush(QColor("#a1dfd9"));
    painter.drawEllipse(QPointF(177,80),23,23);
    painter.setBrush(QColor("#166972"));painter.drawEllipse(QPointF(177,80),8,8);
    painter.drawLine(200,80,324,80);
    QPainterPath pulse;pulse.moveTo(216,80);pulse.cubicTo(254,80,248,27,269,27);pulse.cubicTo(289,27,287,80,318,80);
    painter.setBrush(Qt::NoBrush);painter.setPen(QPen(QColor("#c55725"),3));painter.drawPath(pulse);
    painter.setPen(QPen(QColor("#c55725"),1.5,Qt::DashLine));painter.drawLine(217,51,324,51);
    painter.restore();
}
QStringList modelKeys(){return {"Learner","MC03Learner","SpikeLearner"};}
}
scenarios::ScenarioDescriptor trainingScenario()
{
    return {"structural-training",trText("Структурное обучение и классификация","Structural training and classification"),
        trText("Задавайте паттерны, обучайте нейроны и классификаторы. Сравнивайте структуры и отклики, подбирайте порог и сохраняйте результаты экспериментов.",
               "Edit patterns and train neurons or classifiers. Compare structures and responses, calibrate thresholds and save experiments."),neuron,"Structural Training and Classification"};
}

StructuralTrainingMainWindow::StructuralTrainingMainWindow(RDK::UApplication& a):app(a)
{
    setObjectName("structuralMain");setWindowTitle("NeuroModeler  ·  "+trainingScenario().title);
    resize(1200,780);
    stack=new QStackedWidget;setCentralWidget(stack);
    connect(stack,&QStackedWidget::currentChanged,this,[this](int index){
        if(index>0 && !currentFile.isEmpty())
            setWindowTitle("NeuroModeler  ·  "+trainingScenario().title+"  —  "+QFileInfo(currentFile).dir().dirName());
    });
    library.root=trainingConfigPath(&app);
    home=new experiments::ExperimentHomeWidget;home->setObjectName("trainingHome");
    auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(home);stack->addWidget(scroll);
    home->notify=[this](QString text){statusBar()->showMessage(text,4000);};
    home->error=[this](QString text){statusBar()->showMessage(text);};
    home->setup(trainingScenario().title,browserSettings,library,*this,trText("ru","en")=="ru");
    auto row=home->commands;
    auto demos=home->shortcuts;
    auto make=[&](QHBoxLayout* box,QString id,QString title,std::function<void()> action){
        auto* btn=new QPushButton(title);btn->setObjectName(id);btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(qMax(28,btn->fontMetrics().height()+10));
        btn->setToolTip(title);box->addWidget(btn);
        btn->ensurePolished();
        btn->setMinimumWidth(qMax(btn->sizeHint().width(),btn->fontMetrics().horizontalAdvance(title)+24));
        connect(btn,&QPushButton::clicked,this,[this,action]{run(action);});return btn;
    };
    QStringList labels{trText("+ Нейрон","+ Neuron"),trText("+ Мультиклассовая сеть","+ Multiclass network"),
                       trText("+ Спайковая сеть","+ Spiking network")};
    for(int i=0;i<3;i++){
        auto key=modelKeys()[i];
        auto tile=make(row,"create"+key,labels[i],[this,key]{wizard(key);});
        tile->setToolTip(QStringList{"NNeuronLearner / NNeuronTrainer","NClassifier","NSpikeClassifier"}[i]);
    }
    auto open=[this]{
        const auto startDir=QDir(trainingUserPath(trainingConfigPath(&app))).exists()?trainingUserPath(trainingConfigPath(&app)):trainingConfigPath(&app);
        auto path=QFileDialog::getOpenFileName(this,trText("Открыть конфигурацию","Open configuration"),startDir,"Project (*.ini)");
        if(!path.isEmpty())load(path);
    };
    auto archive=[this]{
        const auto startDir=QDir(trainingUserPath(trainingConfigPath(&app))).exists()?trainingUserPath(trainingConfigPath(&app)):trainingConfigPath(&app);
        auto path=QFileDialog::getOpenFileName(this,trText("Открыть архив","Open experiment"),startDir,"experiment.json (experiment.json)");
        if(!path.isEmpty()){
            auto dir=QFileInfo(path).absolutePath();
            openExperiment(dir);
        }
    };
    auto* actions=demos;
    auto quick=[this](QString key){
        auto entry=home->findCard(key);
        if(!entry.isEmpty())launch(entry,{},{});
        else load(copyTrainingTemplate(&app,key));
    };
    make(demos,"quickIris","Iris 22 · Learner",[quick]{quick("Learner");});
    make(demos,"quickMC","Iris 3/7/3 · NClassifier",[quick]{quick("MC03Learner");});
    demos->addStretch();

    const auto projectText=trText("Открыть конфигурацию…","Open configuration…");
    const auto archiveText=trText("Открыть архив…","Open experiment…");
    make(actions,"openProject",trText("Открыть…","Open…"),open)->setToolTip(projectText);
    make(actions,"openArchive",trText("Архив…","Archive…"),archive)->setToolTip(archiveText);
    resume=make(actions,"currentProject",trText("Продолжить","Resume"),[this]{
        if(work && work->ready())stack->setCurrentWidget(work);
        else attach();
    });
    recent=home->history;recent->setObjectName("trainingRecent");
    recent->setAlternatingRowColors(false);
    auto history=make(row,"research",trText("Мои исследования","My research"),[this]{
        home->openHistoryTab(home->recentButton->isChecked());
    });
    history->setCheckable(true);home->recentButton=history;
    if(home->data.isEmpty()){
        home->detail->setText(trText("Каталог не установлен. Доступны мастера, открытие файлов и быстрый запуск.",
                                    "Catalogue missing. The wizards, open and quick launch are available."));
    }
    auto* file=menuBar()->addMenu(trText("Файл","File"));
    auto* toolbar=addToolBar(trText("Эксперимент","Experiment"));toolbar->setMovable(false);
    toolbar->setObjectName("trainingTools");
    auto add=[&](QMenu* menu,QString label,QString id,std::function<void()> fn,QKeySequence shortcut={}){
        auto* act=menu->addAction(label,this,[this,fn]{run(fn);});act->setObjectName(id);
        act->setShortcut(shortcut);return act;
    };
    auto* homeAct=add(file,trText("Каталог","Catalog"),"trainingHomeAction",[this]{landing();},QKeySequence("Alt+Home"));
    toolbar->addAction(homeAct);
    toolbar->addAction(add(file,projectText,"openProjectAction",open,QKeySequence::Open));
    add(file,archiveText,"openArchiveAction",archive);
    auto* saveAct=add(file,trText("Сохранить конфигурацию","Save configuration"),"saveTraining",[this]{save();},QKeySequence::Save);
    toolbar->addAction(saveAct);
    add(file,trText("Выход","Exit"),"exitTraining",[this]{close();},QKeySequence::Quit);
    auto* exp=menuBar()->addMenu(trText("Эксперимент","Experiment"));
    const QStringList wizardTitles{trText("Новый нейрон…","New neuron…"),
                                   trText("Новая мультиклассовая сеть…","New multiclass network…"),
                                   trText("Новая спайковая сеть…","New spiking network…")};
    for(int i=0;i<modelKeys().size();++i){
        auto key=modelKeys()[i];
        add(exp,wizardTitles[i],"wizard"+key,[this,key]{wizard(key);});
    }
    auto* templates=exp->addMenu(trText("Из шаблона","From template"));
    templates->setObjectName("experimentsMenu");
    for(QString key:{"Learner","MC03Learner","Trainer","MC03Trainer","SpikeLearner","SpikeTrainer"}){
        auto name=key.startsWith("MC")?"NClassifier 3/7/3 · "+key.mid(4):
                  key.startsWith("Spike")?"NSpikeClassifier · "+key.mid(5):"NNeuron"+key;
        add(templates,name,"new"+key,[this,key]{
            if(confirm())load(copyTrainingTemplate(&app,key),{},true);
        });
    }
    auto* exportAct=add(exp,trText("Сохранить результаты","Save results"),"exportRuns",[this]{
        require(work && !work->busy() && !work->results().empty(),trText("Нет завершённых экспериментов","No completed runs"));
        work->savePendingRuns();statusBar()->showMessage(trText("Результаты сохранены","Results saved"),4500);
    });
    add(exp,trText("Папка исследований","Research folder"),"trainingResearchFolder",[this]{
        const auto dir=trainingUserPath(trainingConfigPath(&app));
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    auto syncActions=[this,toolbar,homeAct,saveAct,exportAct]{
        const bool inWork=stack->currentIndex()>0 && work && work->ready();
        toolbar->setVisible(stack->currentIndex()>0);
        homeAct->setEnabled(stack->currentIndex()>0);
        saveAct->setEnabled(inWork && !work->busy());
        exportAct->setEnabled(inWork && !work->busy() && !work->results().empty());
    };
    connect(stack,&QStackedWidget::currentChanged,this,[syncActions](int){syncActions();});
    connect(file,&QMenu::aboutToShow,this,syncActions);
    connect(exp,&QMenu::aboutToShow,this,syncActions);
    syncActions();
    auto* view=menuBar()->addMenu(trText("Вид","View"));
    view->setObjectName("workspaceView");
    NMSDK::Gui::UiDensityController::instance()->addMenu(view,trText("ru","en")=="ru");
    view->addAction(toolbar->toggleViewAction());
    toolbar->addSeparator();
    toolbar->addAction(add(view,trText("Открыть в проектировании","Open in Design"),"toDesigner",[this]{context.switchTo("designer");}));
    auto* manual=new UContextHelp(this,&app,"training.html",trText("ru","en"));
    home->setProperty("helpTopic","training.html#catalog");
    auto* help=menuBar()->addMenu(trText("Справка","Help"));
    help->setObjectName("menuAbout");
    add(help,trText("Руководство по структурному обучению","Structural training guide"),"trainingHelp",
        [manual]{manual->open();});
    add(help,trText("Все разделы NeuroModeler","All NeuroModeler guides"),"allGuides",
        [manual]{manual->open("index.html");});
    add(help,trText("Клавиши и команды","Commands and shortcuts"),"trainingKeys",
        [manual]{manual->open("training-controls.html#keys");});
    add(help,trText("Справка по текущему элементу (F1)","Context help (F1)"),"trainingContext",
        [this,manual]{
            auto* active=focusWidget();
            while(active && active->property("helpTopic").toString().isEmpty())active=active->parentWidget();
            manual->open(active?active->property("helpTopic").toString():QString{});
        });
}
void StructuralTrainingMainWindow::run(std::function<void()> fn)
{
    try{fn();}
    catch(const std::exception& e){alert(this,e);}
    catch(...){QMessageBox::warning(this,windowTitle(),trText("Ошибка модели","Model error"));}
}
void StructuralTrainingMainWindow::landing()
{
    if(work && work->ready() && work->busy())work->suspendForDesign();
    stack->setCurrentIndex(0);
    setWindowTitle("NeuroModeler  ·  "+trainingScenario().title+"  —  "+trText("Каталог","Catalog"));
    bool supported=false;
    if(app.GetProjectOpenFlag())
        for(int i=0;i<app.GetNumChannels() && !supported;++i)supported=!trainingSubjects(i).empty();
    resume->setEnabled(supported);
    recent->clear();
    for(auto path:settings.value("StructuralTraining/Recent").toStringList()){
        const QFileInfo fi(path);
        const bool isArchive=fi.fileName()=="experiment.json";
        QString subtitle=fi.dir().dirName();
        if(isArchive && fi.exists()){
            const auto meta=QJsonDocument::fromJson(readFile(path)).object();
            const auto backend=meta["backend"].toString(),pattern=meta["pattern"].toString();
            if(!backend.isEmpty() || !pattern.isEmpty())subtitle=pattern+" · "+backend+" · "+subtitle;
        }
        const auto stamp=fi.exists()?fi.lastModified().toString("dd.MM.yy HH:mm"):trText("нет файла","missing");
        home->history->addStudy((isArchive?trText("Архив","Archive"):trText("Конфигурация","Configuration"))+
                                "   ·   "+subtitle+"   ·   "+stamp,path);
        auto* item=recent->item(recent->count()-1);
        item->setData(Qt::UserRole,path);item->setToolTip(path);
        if(!fi.exists())item->setFlags(Qt::NoItemFlags);
    }
    if(!recent->count()){
        auto* placeholder=new QListWidgetItem(trText("Здесь появятся открытые конфигурации и архивы","Opened projects and archives will appear here"),recent);
        placeholder->setFlags(Qt::NoItemFlags);
    }
    if(home->kind && home->kind->currentIndex()==4)home->refreshCatalog();
}
void StructuralTrainingMainWindow::remember(QString file)
{
    auto list=settings.value("StructuralTraining/Recent").toStringList();
    list.removeAll(file);list.prepend(file);settings.setValue("StructuralTraining/Recent",QStringList(list.mid(0,12)));
}
void StructuralTrainingMainWindow::wizard(QString key)
{
    QDialog dialog(this);dialog.setObjectName("newExperiment");dialog.setProperty("helpTopic","training.html#create");dialog.setWindowTitle(trText("Новый эксперимент","New experiment"));
    QFormLayout form(&dialog);
    form.setRowWrapPolicy(QFormLayout::WrapLongRows);
    const bool onePrototype=key.startsWith("Spike");
    const bool isNet=key.startsWith("MC")||onePrototype;
    TrainingChoice backend;backend.addItems({"NNeuronLearner","NNeuronTrainer"});
    QSpinBox inputs;inputs.setRange(2,64);inputs.setValue(5);
    QSpinBox classes;classes.setObjectName("trainingClassCount");
    classes.setRange(1,12);classes.setValue(isNet?3:1);
    QSpinBox perClass;perClass.setObjectName("trainingSamplesPerClass");
    perClass.setRange(1,onePrototype?1:50);perClass.setValue(isNet&&!onePrototype?2:1);
    TrainingChoice dataSource;dataSource.setObjectName("trainingDataSource");
    dataSource.addItems({
        trText("Iris • 5 входов","Iris • 5 inputs"),
        trText("Новые паттерны","New patterns"),
        trText("Импорт признаков (CSV/TSV)…","Import features (CSV/TSV)…"),
        trText("Файл задержек (CSV, TSV или JSON)…","Delays file (CSV, TSV or JSON)…")});
    auto syncDataFields=[&](int i){
        const bool fresh=(i==1);
        inputs.setEnabled(fresh);classes.setEnabled(fresh);perClass.setEnabled(fresh && !onePrototype);
    };
    syncDataFields(0);
    connect(&dataSource,QOverload<int>::of(&QComboBox::currentIndexChanged),&dialog,syncDataFields);
    form.addRow(trText("Тип нейрона","Neuron type"),&backend);
    form.addRow(trText("Данные","Dataset"),&dataSource);
    form.addRow(trText("Входы с калибровочным","Inputs incl. calibration"),&inputs);
    form.addRow(trText("Классы","Classes"),&classes);
    form.addRow(trText("Примеров на класс","Samples per class"),&perClass);
    if(onePrototype){
        auto* hint=new QLabel(spikePrototypeHint());
        hint->setObjectName("spikePrototypeHint");
        hint->setWordWrap(true);
        form.addRow(hint);
    }
    QDoubleSpinBox threshold;threshold.setDecimals(6);threshold.setRange(.000001,100.);threshold.setValue(.0115);
    form.addRow(trText("Рабочий порог","Recognition threshold"),&threshold);
    QDoubleSpinBox rate;rate.setDecimals(3);rate.setRange(.001,1000);rate.setValue(1.5);
    form.addRow(trText("Частота, Гц","Frequency, Hz"),&rate);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Ok)->setText(trText("Создать","Create"));
    buttons.button(QDialogButtonBox::Cancel)->setText(trText("Отмена","Cancel"));
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(!dialog.exec())return;
    if(backend.currentIndex())key.replace("Learner","Trainer");
    auto dataset=decodeDataset(readFile(trainingConfigPath(&app)+"/StructuralTraining/"+key+"/patterns.json"));
    if(dataSource.currentIndex()==1){
        dataset=PatternDataset{};
        const int nClasses=classes.value(),nPer=perClass.value(),nIn=inputs.value();
        for(int c=0;c<nClasses;++c){
            for(int s=0;s<nPer;++s){
                SpikePattern row;
                row.label=std::to_string(c+1);
                row.id=(nPer==1)?std::to_string(c+1):(QString("C%1-%2").arg(c+1).arg(s+1).toStdString());
                row.role=Role::Target;
                row.split=Split::Train;
                row.seconds.assign(nIn,.01*(c+1));
                for(int k=0;k<nIn-1;++k)
                    row.seconds[k]=0.005+0.012*((c+k)%std::max(1,nClasses+1))+0.002*s;
                row.seconds.back()=.2;
                dataset.rows.push_back(std::move(row));
            }
        }
    }else if(dataSource.currentIndex()==2){
        auto featureFile=QFileDialog::getOpenFileName(this,trText("Таблица признаков","Feature table"),{},"CSV/TSV (*.csv *.tsv *.txt)");
        if(featureFile.isEmpty())return;
        DatasetImport info;
        auto imported=decodeDataset(readFile(featureFile),1.,true,&info);
        if(!previewFeatureEncoding(this,dataset,imported,!info.explicitSplit))return;
        dataset=std::move(imported);
    }else if(dataSource.currentIndex()==3){
        auto src=QFileDialog::getOpenFileName(this,trText("Набор данных","Dataset"),{},"Data (*.json *.csv *.tsv)");
        if(src.isEmpty())return;
        if(!previewPatternImport(this,readFile(src),.001,dataset))return;
    }
    dataset.validate();
    if(onePrototype)requireSpikePrototypes(dataset);
    auto file=copyTrainingTemplate(&app,key);
    writeFile(QFileInfo(file).dir().filePath("patterns.json"),QJsonDocument(encodeDataset(dataset)).toJson());
    load(file);
    if(work && currentFile==file){
        work->findChild<QLineEdit*>("FixedLTZThreshold")->setText(QString::number(threshold.value(),'g',16));
        work->findChild<QLineEdit*>("SpikesFrequency")->setText(QString::number(rate.value(),'g',16));
        dirty=true;
    }
}
void StructuralTrainingMainWindow::clear()
{
    if(work){stack->removeWidget(work);delete work;work=nullptr;}
    currentFile.clear();dirty=false;suspended.clear();
}
void StructuralTrainingMainWindow::save()
{
    require(work && work->ready() && !work->busy(),trText("Заверши или останови эксперимент","Finish or stop the run"));
    require(app.SaveProject(),trText("Не удалось сохранить конфигурацию","Cannot save project"));
    auto path=QFileInfo(currentFile).dir().filePath("patterns.json");
    const auto preferences=work->projectSettings();
    writeFile(QFileInfo(currentFile).dir().filePath("training-settings.json"),QJsonDocument(preferences).toJson());
    writeFile(path,QJsonDocument(encodeDataset(work->findChild<PatternDatasetWidget*>()->data())).toJson());
    work->savePendingRuns();dirty=false;
    statusBar()->showMessage(trText("Конфигурация сохранена","Project saved"),5000);
}
bool StructuralTrainingMainWindow::confirm()
{
    if(!work){
        if(!isVisible() || !app.GetProjectOpenFlag())return true;
        auto answer=QMessageBox::question(this,windowTitle(),trText("Сохранить текущую конфигурацию?","Save the current project?"),
            QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
        return answer==QMessageBox::Discard || (answer==QMessageBox::Save && app.SaveProject());
    }
    if(work->busy()){
        work->suspendForDesign();
        if(QMessageBox::question(this,windowTitle(),trText("Остановить текущий эксперимент?","Stop this experiment?"),
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return false;
        if(work->busy())work->stopExperiment();
        if(work->busy())return false;
        dirty=true;
    }
    if(!dirty)return true;
    const auto answer=QMessageBox::question(this,windowTitle(),trText("Сохранить изменения и результаты?","Save changes and results?"),
        QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
    // Closing or rejecting the dialog may return NoButton. Discard requires
    // an explicit choice, even when confirm() is called during a mode switch.
    if(answer!=QMessageBox::Save && answer!=QMessageBox::Discard)return false;
    if(answer==QMessageBox::Save){
        if(work->ready() && currentFile==fileName(app))save();
        else{
            work->savePendingRuns();
            writeFile(QFileInfo(currentFile).dir().filePath("training-settings.json"),
                      QJsonDocument(work->projectSettings()).toJson());
            auto path=QFileInfo(currentFile).dir().filePath("patterns.json");
            writeFile(path,QJsonDocument(encodeDataset(work->findChild<PatternDatasetWidget*>()->data())).toJson());
        }
    }
    return true;
}
bool StructuralTrainingMainWindow::canExit()
{
    bool ok=false;run([&]{ok=confirm();});
    if(ok)settings.setValue("StructuralTraining/Geometry",saveGeometry());
    return ok;
}
void StructuralTrainingMainWindow::closeEvent(QCloseEvent* e)
{
    e->ignore();if(context.exit)context.exit();
}
void StructuralTrainingMainWindow::launch(const QJsonObject& entry,QString topic,QString paper)
{
    try{
        if(!confirm())return;
        auto file=library.prepare(home->data,entry,topic,paper);
        load(file,{},true);
    }catch(const std::exception& e){
        landing();statusBar()->showMessage(QString::fromUtf8(e.what()));
    }
}
void StructuralTrainingMainWindow::openExperiment(const QString& directory)
{
    auto meta=QJsonDocument::fromJson(readFile(directory+"/experiment.json")).object();
    require(experiments::archiveKind(meta)==experiments::ArchiveKind::Training,
        trText("Ожидается архив структурного обучения. Архив нейрона открывается в нейронных экспериментах.",
               "Expected a structural training archive. Use Neuron experiments for neuron archives."));
    load(directory+"/final/project.ini",directory);
}
void StructuralTrainingMainWindow::load(QString file,QString archive,bool confirmed)
{
    require(QFileInfo(file).isFile() && QFileInfo(file).isReadable(),file);
    const auto source=QFileInfo(file).dir();
    if(!archive.isEmpty()){
        loadExperiment(archive);
        file=copyTrainingProject(&app,source.absolutePath(),"Restored");
        // Early archives used a singular root. Only migrate the working copy.
        const auto xml=QFileInfo(file).dir().filePath("Interface.xml");
        if(readFile(xml).trimmed()=="<Interface />")writeFile(xml,"<Interfaces />\n");
    }else if(!confirmed && QFileInfo(file).isFile()){
        const auto actual=QFileInfo(file).canonicalFilePath();
        for(auto row:home->data["projects"].toArray()){
            auto item=row.toObject();
            if(QFileInfo(library.root+"/"+item["path"].toString()).canonicalFilePath()==actual){
                launch(item,{},{});return;
            }
        }
        if(QDir(source.absolutePath()+"/..")==QDir(trainingConfigPath(&app)+"/StructuralTraining"))
            file=copyTrainingTemplate(&app,source.dirName());
    }
    if(!confirmed && !confirm())return;
    clear();
    auto history=app.GetLastProjectsList();
    RDK::TProjectLoadDiagnostics diagnostics;
    bool ok=app.OpenProject(QDir::fromNativeSeparators(file).toLocal8Bit().constData(),&diagnostics);
    app.SetLastProjectsList(history);app.SaveProjectsHistory();
    landing();
    require(ok && app.GetProjectOpenFlag() && diagnostics.isValid && diagnostics.channelsLoaded==diagnostics.channelsTotal,
        trText("Не удалось загрузить конфигурацию. ","Cannot load configuration. ")+
        (diagnostics.errors.empty()?file:qs(diagnostics.errors.front())));
    attach();
    if(work && !archive.isEmpty()){
        work->openReport(archive);
        remember(archive+"/experiment.json");
    }
}
void StructuralTrainingMainWindow::attach(UComponentGuiContext requested)
{
    QList<UComponentGuiContext> subjects;QStringList names;
    for(int i=0;i<app.GetNumChannels();++i)
        for(auto& pair:trainingSubjects(i)){
            subjects.append({qs(pair.first),qs(pair.second),i});
            names<<QString("#%1   %2   ·   %3").arg(i+1).arg(qs(pair.first),qs(pair.second));
        }
    if(names.isEmpty()){
        landing();
        if(QMessageBox::question(this,windowTitle(),trText("Нет поддерживаемых компонентов. Открыть в проектировании?",
            "No supported components. Open in Design?"))==QMessageBox::Yes)
            QTimer::singleShot(0,this,[this]{context.switchTo("designer");});
        return;
    }
    int index=0;
    auto linkPath=QFileInfo(fileName(app)).dir().filePath("catalog-link.json");
    QJsonObject card;
    if(QFileInfo::exists(linkPath))card=QJsonDocument::fromJson(readFile(linkPath)).object();
    if(!requested.componentLongName.isEmpty()){
        // An internal neuron of a classifier belongs to its training session.
        index=-1;
        for(int i=0;i<subjects.size();++i){
            const auto& s=subjects[i];
            if(s.channelIndex==requested.channelIndex &&
                (s.componentLongName==requested.componentLongName ||
                 requested.componentLongName.startsWith(s.componentLongName+"."))){index=i;break;}
        }
        require(index>=0,trText("Выбранный компонент недоступен","Selected component unavailable"));
        if(subjects[index].componentLongName.section('.',-1)!=card["subject"].toString() ||
           subjects[index].componentClassName!=card["model"].toString())card={};
    }else if(!card.isEmpty()){
        index=-1;
        for(int i=0;i<subjects.size();++i)
            if(subjects[i].componentLongName.section('.',-1)==card["subject"].toString() &&
               subjects[i].componentClassName==card["model"].toString()){index=i;break;}
        require(index>=0,trText("Компонент из каталога отсутствует.","Catalogue component missing."));
    }else if(names.size()>1){
        index=names.indexOf(QInputDialog::getItem(this,windowTitle(),trText("Компонент","Component"),names,0,false));
        if(index<0){landing();return;}
    }
    clear();
    work=new StructuralTrainingWorkspace(stack,&app);
    stack->addWidget(work);stack->setCurrentWidget(work);
    currentFile=fileName(app);
    work->setComponentContext(subjects[index]);
    if(!work->ready()){
        auto reason=work->findChild<QLabel*>("trainingStatus");
        require(false,reason?reason->text():trText("Компонент не готов","Component unavailable"));
    }
    auto preferences=QFileInfo(currentFile).dir().filePath("training-settings.json");
    auto* settingsPane=work->findChild<QWidget*>("neuronParameters");
    QJsonObject saved;
    if(QFileInfo::exists(preferences))saved=QJsonDocument::fromJson(readFile(preferences)).object();
    if(!card.isEmpty())work->configureStudy(card);
    work->restoreProjectSettings(saved);
    auto modified=[this]{dirty=true;};
    for(auto* field:settingsPane->findChildren<QLineEdit*>())
        connect(field,&QLineEdit::textEdited,this,modified);
    for(auto* box:settingsPane->findChildren<QComboBox*>())
        connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,modified);
    for(auto* option:settingsPane->findChildren<QCheckBox*>())
        connect(option,&QCheckBox::toggled,this,modified);
    connect(settingsPane->findChild<QTableWidget*>("manualStructure"),&QTableWidget::cellChanged,this,modified);
    connect(work->findChild<QComboBox*>("protocol"),qOverload<int>(&QComboBox::currentIndexChanged),this,modified);
    remember(currentFile);
    connect(work,&StructuralTrainingWorkspace::archiveSaved,this,[this](QString file){remember(file);});
    setWindowTitle("NeuroModeler  ·  "+trainingScenario().title+"  —  "+QFileInfo(currentFile).dir().dirName());
    connect(work,&StructuralTrainingWorkspace::relatedExperiment,this,[this](QString id){
        auto item=home->findCard(id);
        if(!item.isEmpty())QTimer::singleShot(0,this,[this,item]{launch(item,{},{});});
    });
    connect(work->findChild<PatternDatasetWidget*>(),&PatternDatasetWidget::changed,this,[this]{dirty=true;});
    connect(work,&StructuralTrainingWorkspace::stateChanged,this,[this](const QString& state){
        if(state=="running" || state=="stopped" || state=="ready")dirty=true;
        const bool inWork=stack->currentIndex()>0 && work && work->ready();
        if(auto* a=findChild<QAction*>("saveTraining"))a->setEnabled(inWork && !work->busy());
        if(auto* a=findChild<QAction*>("exportRuns"))a->setEnabled(inWork && !work->busy() && !work->results().empty());
    });
}
bool StructuralTrainingMainWindow::activate(const scenarios::ScenarioContext& ctx)
{
    context=ctx;
    if(first){
        first=false;
        if(!restoreGeometry(settings.value("StructuralTraining/Geometry").toByteArray()))showMaximized();
    }
    show();raise();activateWindow();
    bool success=true;
    run([&]{
        if(!ctx.config.isEmpty()){load(ctx.config);return;}
        if(!app.GetProjectOpenFlag()){landing();return;}
        for(int i=0;i<app.GetNumChannels();++i){
            if(!app.IsChannelStarted(i))continue;
            if(QMessageBox::question(this,windowTitle(),trText("Приостановить моделирование для работы с обучением?",
                    "Pause simulation to open training?"),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes){
                success=false;hide();return;
            }
            app.PauseChannel(-1);
            break;
        }
        if(work && work->ready() && fileName(app)==currentFile){
            auto subject=work->subject();
            auto list=trainingSubjects(subject.channelIndex);
            const bool same=ctx.component.componentLongName.isEmpty() ||
                (ctx.component.channelIndex==subject.channelIndex &&
                 (ctx.component.componentLongName==subject.componentLongName ||
                  ctx.component.componentLongName.startsWith(subject.componentLongName+".")));
            if(same && std::find(list.begin(),list.end(),std::make_pair(subject.componentLongName.toStdString(),
                    subject.componentClassName.toStdString()))!=list.end()){
                if(work->rebindIfChanged(suspended))dirty=true;
                stack->setCurrentWidget(work);return;
            }
            if(same)work->AClearInterface();
        }
        if(work && !confirm()){success=false;hide();return;}
        clear();landing();
        // An unrelated design is not a request to train or replace that model.
        if(resume->isEnabled())attach(ctx.component);
    });
    if(success && (!work || !work->ready()))landing();
    return success;
}
void StructuralTrainingMainWindow::suspend()
{
    if(work && work->consoleRunning())
        throw std::runtime_error(trText("Сначала останови «Контроль в консоли» перед переходом в проектирование.",
                                        "Stop Run console before switching to Design.").toUtf8().constData());
    if(work && work->ready())suspended=work->suspendForDesign();
    settings.setValue("StructuralTraining/Geometry",saveGeometry());hide();
}
}
