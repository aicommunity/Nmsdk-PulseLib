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
class StructuralTrainingStartPage final : public QWidget {
public:
    using QWidget::QWidget;
};
}
scenarios::ScenarioDescriptor trainingScenario()
{
    return {"structural-training",trText("Структурное обучение и классификация","Structural training and classification"),
        trText("Задавайте паттерны, обучайте нейроны и классификаторы. Сравнивайте структуры и отклики, подбирайте порог и сохраняйте результаты опытов.",
               "Edit patterns and train neurons or classifiers. Compare structures and responses, calibrate thresholds and save experiments."),neuron};
}

StructuralTrainingMainWindow::StructuralTrainingMainWindow(RDK::UApplication& a):app(a)
{
    setObjectName("structuralMain");setWindowTitle("NeuroModeler  ·  "+trainingScenario().title);
    resize(1200,780);
    stack=new QStackedWidget;setCentralWidget(stack);
    home=new StructuralTrainingStartPage;home->setObjectName("trainingHome");
    auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(home);stack->addWidget(scroll);
    auto* form=new QVBoxLayout(home);form->setContentsMargins(24,16,24,16);form->setSpacing(10);
    auto heading=[&](QString text,int size){
        auto* label=new QLabel(text);label->setWordWrap(true);
        label->setStyleSheet(QString("font-size:%1px;font-weight:600;").arg(size));form->addWidget(label);
    };
    heading(trainingScenario().title,25);
    heading(trText("Новый эксперимент","New experiment"),17);
    auto* row=new QHBoxLayout;form->addLayout(row);
    auto make=[&](QHBoxLayout* box,QString id,QString title,std::function<void()> action){
        auto* btn=new QPushButton(title);btn->setObjectName(id);btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(qMax(38,btn->fontMetrics().height()+16));
        btn->setMinimumWidth(btn->sizeHint().width()+10);
        btn->setToolTip(title);box->addWidget(btn,1);
        connect(btn,&QPushButton::clicked,this,[this,action]{run(action);});return btn;
    };
    QStringList labels{trText("Обучение нейрона","Neuron training")+"\nNNeuronLearner / Trainer",
        trText("Мультиклассовая сеть","Multiclass network")+"\nNClassifier",
        trText("Спайковая сеть","Spiking network")+"\nNSpikeClassifier"};
    for(int i=0;i<3;i++){
        auto key=modelKeys()[i];
        auto* tile=make(row,"create"+key,labels[i],[this,key]{wizard(key);});
        tile->setMinimumHeight(88);
        tile->setStyleSheet("QPushButton{font-size:15px;font-weight:600;border:1px solid #769cac;border-radius:10px;padding:8px;}"
                            "QPushButton:hover,QPushButton:focus{border:1px solid #128780;background:rgba(35,160,150,28);}");
    }
    auto open=[this]{
        auto path=QFileDialog::getOpenFileName(this,trText("Открыть проект","Open project"),trainingConfigPath(&app),"Project (*.ini)");
        if(!path.isEmpty())load(path);
    };
    auto archive=[this]{
        auto path=QFileDialog::getOpenFileName(this,trText("Открыть опыт","Open experiment"),trainingConfigPath(&app),"experiment.json (experiment.json)");
        if(!path.isEmpty()){
            auto dir=QFileInfo(path).absolutePath();
            openExperiment(dir);
        }
    };
    auto* actions=new QHBoxLayout;form->addLayout(actions);
    const auto projectText=trText("Открыть проект…","Open project…");
    const auto archiveText=trText("Открыть опыт…","Open experiment…");
    make(actions,"openProject",projectText,open);
    make(actions,"openArchive",archiveText,archive);
    resume=make(actions,"currentProject",trText("Текущий проект","Current project"),[this]{
        if(work && work->ready())stack->setCurrentWidget(work);
        else attach();
    });
    heading(trText("Демонстрационные примеры","Examples"),17);
    auto* demos=new QHBoxLayout;form->addLayout(demos);
    make(demos,"quickIris","Iris 22  ·  Learner",[this]{load(copyTrainingTemplate(&app,"Learner"));});
    make(demos,"quickMC","Iris 3/7/3  ·  NClassifier",[this]{load(copyTrainingTemplate(&app,"MC03Learner"));});
    make(demos,"allExamples",trText("Все примеры…","All examples…"),[this]{
        QDir dir(trainingConfigPath(&app)+"/StructuralTraining");
        QStringList names;
        for(auto name:dir.entryList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name))
            if(QFileInfo::exists(dir.filePath(name+"/project.ini")))names<<name;
        auto name=QInputDialog::getItem(this,windowTitle(),trText("Пример","Example"),names,0,false);
        if(name.isEmpty())return;
        load(copyTrainingTemplate(&app,name));
    });
    heading(trText("Последние эксперименты","Recent experiments"),17);
    recent=new QListWidget;recent->setObjectName("trainingRecent");
    recent->setAlternatingRowColors(true);recent->setMinimumHeight(68);form->addWidget(recent,1);
    connect(recent,&QListWidget::itemActivated,this,[this](QListWidgetItem* item){
        if(!item->flags().testFlag(Qt::ItemIsEnabled))return;
        const auto path=item->data(Qt::UserRole).toString();
        run([this,path]{load(path);});
    });
    auto* file=menuBar()->addMenu(trText("Файл","File"));
    auto* toolbar=addToolBar(trText("Эксперимент","Experiment"));toolbar->setMovable(false);
    toolbar->setObjectName("trainingTools");
    auto add=[&](QMenu* menu,QString label,QString id,std::function<void()> fn,QKeySequence shortcut={}){
        auto* act=menu->addAction(label,this,[this,fn]{run(fn);});act->setObjectName(id);
        act->setShortcut(shortcut);return act;
    };
    toolbar->addAction(add(file,trText("На главную","Home"),"trainingHomeAction",[this]{landing();},QKeySequence("Alt+Home")));
    toolbar->addAction(add(file,projectText,"openProjectAction",open,QKeySequence::Open));
    add(file,archiveText,"openArchiveAction",archive);
    toolbar->addAction(add(file,trText("Сохранить проект","Save project"),"saveTraining",[this]{save();},QKeySequence::Save));
    add(file,trText("Выход","Exit"),"exitTraining",[this]{close();},QKeySequence::Quit);
    auto* exp=menuBar()->addMenu(trText("Эксперимент","Experiment"));
    for(auto key:modelKeys())add(exp,key,"wizard"+key,[this,key]{wizard(key);});
    add(exp,trText("Сохранить результаты","Save results"),"exportRuns",[this]{
        require(work && !work->busy() && !work->results().empty(),trText("Нет завершённых опытов","No completed runs"));
        work->savePendingRuns();statusBar()->showMessage(trText("Результаты сохранены","Results saved"),4500);
    });
    auto* view=menuBar()->addMenu(trText("Вид","View"));
    NMSDK::Gui::UiDensityController::instance()->addMenu(view,trText("ru","en")=="ru");
    view->addAction(toolbar->toggleViewAction());
    toolbar->addSeparator();
    toolbar->addAction(add(view,trText("Открыть в проектировании","Open in Design"),"toDesigner",[this]{context.switchTo("designer");}));
    add(menuBar()->addMenu(trText("Справка","Help")),trText("Работа со структурным обучением","Training guide"),"trainingHelp",[this]{
        QMessageBox::information(this,trainingScenario().title,trText(
            "Создай эксперимент или открой пример Iris. На вкладке параметров выбери начальную структуру. Выдели обучающий паттерн и нажми «Обучить». Для сети используются все основные строки обучения.\n\nДля подбора порога используй калибровочные строки, затем проверь на тестовых. «Отчёт» сохраняет результаты. Команда «Открыть в проектировании» приостанавливает расчёт и показывает схему.\n\nF10 — итерация, F8 — пауза или продолжение, Shift+F8 — остановка, Ctrl+Enter — обучение.",
            "Create an experiment or open Iris. Choose the initial structure, select training rows and click Train. Networks use all target training rows. Calibrate on a separate split and evaluate the test set. Report saves the run. Open in Design pauses the experiment.\n\nF10 steps once, F8 pauses or resumes, Shift+F8 stops, Ctrl+Enter trains."));});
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
    resume->setEnabled(app.GetProjectOpenFlag());
    recent->clear();
    for(auto path:settings.value("StructuralTraining/Recent").toStringList()){
        auto* item=new QListWidgetItem(QFileInfo(path).dir().dirName()+"    ·    "+QFileInfo(path).fileName(),recent);
        item->setData(Qt::UserRole,path);item->setToolTip(path);
        if(!QFileInfo::exists(path))item->setFlags(Qt::NoItemFlags);
    }
    if(!recent->count()){
        auto* placeholder=new QListWidgetItem(trText("Здесь появятся открытые проекты","Projects will appear here"),recent);
        placeholder->setFlags(Qt::NoItemFlags);
    }
}
void StructuralTrainingMainWindow::remember(QString file)
{
    auto list=settings.value("StructuralTraining/Recent").toStringList();
    list.removeAll(file);list.prepend(file);settings.setValue("StructuralTraining/Recent",QStringList(list.mid(0,12)));
}
void StructuralTrainingMainWindow::wizard(QString key)
{
    QDialog dialog(this);dialog.setObjectName("newExperiment");dialog.setWindowTitle(trText("Новый эксперимент","New experiment"));
    QFormLayout form(&dialog);
    form.setRowWrapPolicy(QFormLayout::WrapLongRows);
    TrainingChoice backend;backend.addItems({"NNeuronLearner","NNeuronTrainer"});
    QSpinBox inputs;inputs.setRange(2,64);inputs.setValue(5);
    TrainingChoice dataSource;dataSource.addItems({trText("Iris • 5 входов","Iris • 5 inputs"),trText("Новые паттерны","New patterns"),trText("Файл CSV, TSV или JSON","CSV, TSV or JSON")});
    inputs.setEnabled(false);
    connect(&dataSource,QOverload<int>::of(&QComboBox::currentIndexChanged),&dialog,[&](int i){inputs.setEnabled(i==1);});
    form.addRow(trText("Тип нейрона","Neuron type"),&backend);
    form.addRow(trText("Данные","Dataset"),&dataSource);
    form.addRow(trText("Входы с калибровочным","Inputs incl. calibration"),&inputs);
    QDoubleSpinBox threshold;threshold.setDecimals(6);threshold.setRange(.000001,100.);threshold.setValue(.0115);
    form.addRow(trText("Рабочий порог, В","Recognition threshold, V"),&threshold);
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
        dataset.rows.resize(key.startsWith("MC")||key.startsWith("Spike")?3:1);
        int i=0;
        for(auto& row:dataset.rows){
            row.label=row.id=std::to_string(++i);row.seconds.assign(inputs.value(),.01*i);
            row.seconds.back()=.2;
        }
    }else if(dataSource.currentIndex()==2){
        auto src=QFileDialog::getOpenFileName(this,trText("Набор данных","Dataset"),{},"Data (*.json *.csv *.tsv)");
        if(src.isEmpty())return;
        dataset=decodeDataset(readFile(src),.001);
    }
    dataset.validate();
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
    require(work && work->ready() && !work->busy(),trText("Заверши или останови опыт","Finish or stop the run"));
    require(app.SaveProject(),trText("Не удалось сохранить проект","Cannot save project"));
    auto path=QFileInfo(currentFile).dir().filePath("patterns.json");
    QJsonObject preferences;
    for(auto* field:work->findChild<QWidget*>("neuronParameters")->findChildren<QLineEdit*>())
        if(!field->objectName().isEmpty())preferences[field->objectName()]=field->text();
    writeFile(QFileInfo(currentFile).dir().filePath("training-settings.json"),QJsonDocument(preferences).toJson());
    writeFile(path,QJsonDocument(encodeDataset(work->findChild<PatternDatasetWidget*>()->data())).toJson());
    work->savePendingRuns();dirty=false;
    statusBar()->showMessage(trText("Проект сохранён","Project saved"),5000);
}
bool StructuralTrainingMainWindow::confirm()
{
    if(!work){
        if(!isVisible() || !app.GetProjectOpenFlag())return true;
        auto answer=QMessageBox::question(this,windowTitle(),trText("Сохранить текущий проект?","Save the current project?"),
            QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
        return answer==QMessageBox::Discard || (answer==QMessageBox::Save && app.SaveProject());
    }
    if(work->busy()){
        work->suspendForDesign();
        if(QMessageBox::question(this,windowTitle(),trText("Остановить текущий опыт?","Stop this experiment?"),
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return false;
        work->stopExperiment();dirty=true;
    }
    if(!dirty)return true;
    const auto answer=QMessageBox::question(this,windowTitle(),trText("Сохранить изменения и результаты?","Save changes and results?"),
        QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
    if(answer==QMessageBox::Cancel)return false;
    if(answer==QMessageBox::Save){
        if(work->ready() && currentFile==fileName(app))save();
        else{
            work->savePendingRuns();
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
void StructuralTrainingMainWindow::openExperiment(const QString& directory)
{
    load(directory+"/final/project.ini",directory);
}
void StructuralTrainingMainWindow::load(QString file,QString archive)
{
    require(QFileInfo(file).isFile() && QFileInfo(file).isReadable(),file);
    const auto source=QFileInfo(file).dir();
    if(!archive.isEmpty()){
        loadExperiment(archive);
        file=copyTrainingProject(&app,source.absolutePath(),"Restored");
        // Early archives used a singular root. Only migrate the working copy.
        const auto xml=QFileInfo(file).dir().filePath("Interface.xml");
        if(readFile(xml).trimmed()=="<Interface />")writeFile(xml,"<Interfaces />\n");
    }else if(QDir(source.absolutePath()+"/..")==QDir(trainingConfigPath(&app)+"/StructuralTraining")){
        file=copyTrainingTemplate(&app,source.dirName());
    }
    if(!confirm())return;
    clear();
    auto history=app.GetLastProjectsList();
    RDK::TProjectLoadDiagnostics diagnostics;
    bool ok=app.OpenProject(QDir::fromNativeSeparators(file).toLocal8Bit().constData(),&diagnostics);
    app.SetLastProjectsList(history);app.SaveProjectsHistory();
    landing();
    require(ok && app.GetProjectOpenFlag() && diagnostics.isValid && diagnostics.channelsLoaded==diagnostics.channelsTotal,
        trText("Не удалось загрузить проект. Проверь журнал.","Cannot load project. Check the log."));
    attach();
    if(work && !archive.isEmpty())work->openReport(archive);
}
void StructuralTrainingMainWindow::attach()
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
    if(names.size()>1){
        index=names.indexOf(QInputDialog::getItem(this,windowTitle(),trText("Компонент","Component"),names,0,false));
        if(index<0){landing();return;}
    }
    clear();
    work=new StructuralTrainingWorkspace(stack,&app);
    stack->addWidget(work);stack->setCurrentWidget(work);
    currentFile=fileName(app);
    work->setComponentContext(subjects[index]);
    require(work->ready(),trText("Компонент не готов","Component unavailable"));
    auto preferences=QFileInfo(currentFile).dir().filePath("training-settings.json");
    auto* settingsPane=work->findChild<QWidget*>("neuronParameters");
    QJsonObject saved;
    if(QFileInfo::exists(preferences))saved=QJsonDocument::fromJson(readFile(preferences)).object();
    for(auto* field:settingsPane->findChildren<QLineEdit*>()){
        if(saved.contains(field->objectName()))field->setText(saved[field->objectName()].toString());
        connect(field,&QLineEdit::textEdited,this,[this]{dirty=true;});
    }
    remember(currentFile);
    setWindowTitle("NeuroModeler  ·  "+trainingScenario().title+"  —  "+QFileInfo(currentFile).dir().dirName());
    connect(work->findChild<PatternDatasetWidget*>(),&PatternDatasetWidget::changed,this,[this]{dirty=true;});
    connect(work,&StructuralTrainingWorkspace::stateChanged,this,[this](const QString& state){
        if(state=="running" || state=="stopped" || state=="ready")dirty=true;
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
            if(std::find(list.begin(),list.end(),std::make_pair(subject.componentLongName.toStdString(),
                    subject.componentClassName.toStdString()))!=list.end()){
                if(work->rebindIfChanged(suspended))dirty=true;
                stack->setCurrentWidget(work);return;
            }
            work->AClearInterface();
        }
        if(work && !confirm()){success=false;hide();return;}
        clear();landing();attach();
    });
    if(success && (!work || !work->ready()))landing();
    return success;
}
void StructuralTrainingMainWindow::suspend()
{
    if(work && work->ready())suspended=work->suspendForDesign();
    settings.setValue("StructuralTraining/Geometry",saveGeometry());hide();
}
}
