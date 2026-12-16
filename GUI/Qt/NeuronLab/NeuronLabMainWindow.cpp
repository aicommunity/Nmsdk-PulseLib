#include "NeuronLabWorkspace.h"
#include "UiDensity.h"
#include "../../../../../Rdk/Deploy/Include/rdk_init.h"
#include "../../../../../Rdk/Deploy/Include/rdk_cpp_init.h"
#include "../../../../../Rdk/Core/Application/UApplication.h"
#include "../../../../../Rdk/GUI/Qt/UModernDiagramNodeItem.h"
namespace NMSDK::lab {
scenarios::ScenarioDescriptor labScenario(){
    return {"neuron-lab",trLab("Нейронные эксперименты","Neuron experiments"),
        trLab("Повторите опыт из статьи, измените устройство клетки и сравните отклики нейронов на общих графиках.",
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
        }};
}
void installLabMenu(QMainWindow& w,RDK::UApplication& app,std::function<void(QString)> start){
    auto menu=w.menuBar()->addMenu(trLab("Лаборатория","Laboratory"));
    menu->addAction(labScenario().title,&w,[start]{start({});});
    auto study=menu->addAction(trLab("Исследовать выделение или схему на копии","Study selection or diagram on a copy"),&w,[&w,&app,start]{
        try{
            using namespace RDK;
            require(app.GetProjectOpenFlag()&&!app.IsChannelStarted(0),trLab("Откройте проект и остановите расчёт.","Open a project and stop the simulation."));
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
    auto view=menuBar()->addMenu(trLab("Вид","View"));
    Gui::UiDensityController::instance()->addMenu(view,russian());
    auto experiments=menuBar()->addMenu(trLab("Эксперимент","Experiment"));
    experiments->addAction(trLab("Папка исследований","Research folder"),this,[]{QDesktopServices::openUrl(QUrl::fromLocalFile(home()));});
    experiments->addAction(trLab("Открыть архив или проект…","Open archive or project…"),workspace->findChild<QPushButton*>("open"),&QPushButton::click,QKeySequence::Open);
    experiments->addAction(trLab("Сохранить копию","Save copy"),workspace->saveButton,&QPushButton::click,QKeySequence::Save);
    experiments->addAction(trLab("Архив с данными…","Export archive…"),this,[this]{
        workspace->guard([this]{
            if(workspace->process)return;
            auto dest=QFileDialog::getExistingDirectory(this,labScenario().title,home());
            if(!dest.isEmpty())workspace->archive(dest+"/NeuronLab-"+stamp(),trLab("Экспорт","Export"));
        });
    });
}
bool NeuronLabMainWindow::activate(const scenarios::ScenarioContext& ctx){
    context=ctx;
    if(first){first=false;if(!restoreGeometry(workspace->prefs.value("geometry").toByteArray()))showMaximized();}
    show();raise();activateWindow();
    if(!ctx.config.isEmpty())workspace->guard([&]{workspace->openFile(ctx.config);});
    return true;
}
void NeuronLabMainWindow::suspend(){
    workspace->saveLayout();workspace->prefs.setValue("geometry",saveGeometry());hide();
}
bool NeuronLabMainWindow::canExit(){
    if(workspace->process && QMessageBox::question(this,windowTitle(),trLab("Остановить расчёт перед выходом?","Stop calculation before exiting?"))!=QMessageBox::Yes)return false;
    workspace->saveLayout();workspace->prefs.setValue("geometry",saveGeometry());
    if(workspace->changed && !workspace->model.file.isEmpty()){
        try{workspace->archive({},trLab("Черновик","Draft"));}catch(std::exception& e){QMessageBox::warning(this,windowTitle(),QString::fromUtf8(e.what()));return false;}
    }
    return true;
}
void NeuronLabMainWindow::closeEvent(QCloseEvent* e){e->ignore();if(context.exit)context.exit();}
void NeuronLabWorkspace::guard(std::function<void()> f){
    try{f();}catch(const std::exception& e){
        setStatus(QString::fromUtf8(e.what()));
        if(!qEnvironmentVariableIsSet("NMSDK_LAB_TEST"))QMessageBox::warning(this,labScenario().title,QString::fromUtf8(e.what()));
        else qWarning()<<e.what();
    }
}
QPushButton* NeuronLabWorkspace::button(QLayout* l,QString title,std::function<void()> f,QString id){
    auto b=new QPushButton(title);b->setObjectName(id);b->ensurePolished();b->setMinimumWidth(qMax(b->sizeHint().width(),b->fontMetrics().horizontalAdvance(title)+24));
    b->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Fixed);
    connect(b,&QPushButton::clicked,this,[this,f]{guard(f);});l->addWidget(b);return b;
}
void NeuronLabWorkspace::setupCatalog(){
    auto& c=catalog;
    auto l=new QVBoxLayout(landing);l->setContentsMargins(22,14,22,10);
    auto title=new QLabel(labScenario().title);auto font=title->font();font.setBold(true);font.setPointSizeF(qMax(16.,font.pointSizeF()*1.7));title->setFont(font);
    auto header=line(l);header->addWidget(title);header->addStretch();
    auto count=new QLabel(trLab("18 статей   ·   68 проектов","18 articles   ·   68 projects"));header->addWidget(count);
    auto nav=new QWidget;auto actions=new QHBoxLayout(nav);actions->setContentsMargins(0,0,0,0);
    button(actions,trLab("Исторические эксперименты","Historical experiments"),[&]{c.kind->setCurrentIndex(0);c.search->clear();c.filter->setCurrentIndex(0);c.list->setFocus();});
    button(actions,trLab("+ Новый эксперимент","+ New experiment"),[this]{newProject();},"new");
    button(actions,trLab("Открыть…","Open…"),[this]{
        auto f=QFileDialog::getOpenFileName(this,labScenario().title,home(),"NeuroModeler (*.ini *.xml *.json *.csv *.tsv *.txt *.log);;* (*)");
        if(!f.isEmpty())openFile(f);
    },"open");
    button(actions,trLab("Мои исследования","My research"),[&]{recent();c.history->setFocus();if(c.history->count())c.history->setCurrentRow(0);else QDesktopServices::openUrl(QUrl::fromLocalFile(home()));});
    actions->addStretch();l->addWidget(strip(nav));
    auto find=line(l);
    c.search=new QLineEdit;c.search->setPlaceholderText(trLab("Поиск по явлению, модели или рисунку…","Search phenomenon, model or figure…"));
    c.filter=combo({trLab("Все разделы","All topics")});
    c.kind=combo({trLab("Статьи","Articles"),trLab("Проекты","Projects"),trLab("Избранное","Favourites")});
    find->addWidget(c.kind,2);find->addWidget(c.filter,4);find->addWidget(c.search,5);
    auto split=new QSplitter;c.list=new QListWidget;c.list->setAlternatingRowColors(false);c.list->setWordWrap(true);
    c.list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);c.list->setSpacing(3);
    split->addWidget(c.list);auto rightPane=new QWidget;auto rightLayout=new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(4,0,0,0);c.detail=new QTextBrowser;c.detail->setOpenExternalLinks(true);
    rightLayout->addWidget(c.detail,3);
    auto choice=line(rightLayout);
    button(choice,trLab("Открыть опыт","Explore"),[this]{openEntry();},"explore")->setDefault(true);
    button(choice,trLab("★ Избранное","★ Favourites"),[&]{
        if(!c.list->currentItem())return;
        auto key=c.list->currentItem()->data(Qt::UserRole).toMap()["name"].toString();
        auto fav=prefs.value("favorites").toStringList();if(!fav.removeAll(key))fav.append(key);
        prefs.setValue("favorites",fav);if(c.kind->currentIndex()==2)refreshCatalog();else preview();
    });
    rightLayout->addWidget(new QLabel(trLab("Последние исследования и черновики","Recent experiments and drafts")));
    c.history=new QListWidget;rightLayout->addWidget(c.history,1);
    split->addWidget(rightPane);split->setSizes({530,550});l->addWidget(split,1);
    connect(c.history,&QListWidget::itemActivated,this,[this](auto item){guard([&]{openFile(item->data(Qt::UserRole).toString());});});
    connect(c.list,&QListWidget::currentRowChanged,this,[this]{preview();});
    connect(c.list,&QListWidget::itemActivated,this,[this]{guard([&]{openEntry();});});
    connect(c.search,&QLineEdit::textChanged,this,[this]{refreshCatalog();});
    for(auto box:{c.kind,c.filter})connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{refreshCatalog();});
    guard([&]{
        c.data=json(assets()+"/catalog.json");c.filter->addItems(c.data["sections"].toVariant().toStringList());
        count->setText(QString(trLab("%1 статей   ·   %2 проектов","%1 articles   ·   %2 projects")).arg(c.data["articles"].toArray().size()).arg(c.data["projects"].toArray().size()));
        refreshCatalog();recent();
    });
}
QJsonObject NeuronLabWorkspace::findCard(QString key)const{
    for(auto v:catalog.data["projects"].toArray())if(v.toObject()["name"].toString()==key)return v.toObject();
    return {};
}
void NeuronLabWorkspace::recent(){
    catalog.history->clear();
    QDir().mkpath(home());
    for(auto run:QDir(home()).entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Time)){
        auto file=run.absoluteFilePath()+"/experiment.json";
        if(!QFile::exists(file))continue;
        auto meta=QJsonDocument::fromJson(load(file)).object();
        auto label=meta["name"].toString()+"  ·  "+meta["state"].toString()+"  ·  "+run.lastModified().toString("dd.MM.yy HH:mm");
        auto item=new QListWidgetItem(label,catalog.history);item->setData(Qt::UserRole,file);item->setToolTip(file);
    }
}
void NeuronLabWorkspace::refreshCatalog(){
    auto& c=catalog;c.list->clear();bool byArticle=c.kind->currentIndex()==0;
    for(auto v:c.data[byArticle?"articles":"projects"].toArray()){
        auto obj=v.toObject();
        auto names=obj["models"].toVariant().toStringList();
        if(byArticle)obj["name"]=names.value(0);
        auto key=obj["name"].toString();
        if(c.kind->currentIndex()==2&&!prefs.value("favorites").toStringList().contains(key))continue;
        QString query=QString::fromUtf8(QJsonDocument(obj).toJson());
        bool group=c.filter->currentIndex()==0;
        if(byArticle || obj["topics"].toArray().isEmpty())group|=obj["group"].toInt()==c.filter->currentIndex()-1;
        for(auto t:c.data["articles"].toArray()){
            auto topic=t.toObject();
            if(!byArticle && obj["topics"].toArray().contains(topic["id"])){
                group|=topic["group"].toInt()==c.filter->currentIndex()-1;query+=topic["title"].toString();
            }
        }
        for(auto n:names)query+=QJsonDocument(findCard(n)).toJson();
        if(!group || !query.contains(c.search->text(),Qt::CaseInsensitive))continue;
        auto title=obj["title"].toString();
        auto item=new QListWidgetItem((byArticle?obj["id"].toString()+"   ":key+"    ")+title,c.list);
        item->setData(Qt::UserRole,obj.toVariantMap());item->setToolTip(title);
    }
    if(c.list->count())c.list->setCurrentRow(0);else c.detail->setPlainText(trLab("Нет совпадений","No matches"));
}
void NeuronLabWorkspace::preview(){
    auto item=catalog.list->currentItem();if(!item)return;
    auto obj=QJsonObject::fromVariantMap(item->data(Qt::UserRole).toMap());
    auto key=obj["name"].toString();auto e=findCard(key);
    QString html="<h2>"+QString(prefs.value("favorites").toStringList().contains(key)?"★ ":"")+obj["title"].toString().toHtmlEscaped()+"</h2>";
    html+="<p>"+obj["text"].toString().toHtmlEscaped()+"</p><p><b>"+key+"</b>  ·  "+num(e["hz"].toDouble())+" Hz  ·  "+num(e["seconds"].toDouble()*1000)+" ms</p>";
    if(obj.contains("id"))html+="<p>"+obj["models"].toVariant().toStringList().join(" · ")+"</p><i>"+obj["task"].toString()+"</i>";
    else {
        auto file=QFileInfo(assets()+"/../SpikeSamples/NM-Neurons/"+e["path"].toString()).absolutePath()+"/README.md";
        if(QFile::exists(file))html+="<p>"+textOf(load(file)).left(980).toHtmlEscaped().replace("\n","<br>")+"</p>";
    }
    catalog.detail->setHtml(html);
}
void NeuronLabWorkspace::openEntry(){
    if(!catalog.list->currentItem())return;
    auto obj=QJsonObject::fromVariantMap(catalog.list->currentItem()->data(Qt::UserRole).toMap());
    auto entry=findCard(obj["name"].toString());Project p;
    p.open(assets()+"/../SpikeSamples/NM-Neurons/"+entry["path"].toString());
    attach(p,entry);
    if(obj.contains("id")){article.lesson->setCurrentIndex(article.lesson->findData(obj["id"].toString()));view->setCurrentIndex(4);explain();}
}
void NeuronLabWorkspace::newProject(){
    QStringList names={"SingleComparison","Fig5","N02Six","N05Return","N02Tree","N02Electric","IaFComparison","CableNeuronMulti"};
    QStringList titles={trLab("Составной нейрон и его аналог","Cell and equivalent"),"IaF + CSNM",trLab("Взаимное возбуждение","Reciprocal excitation"),trLab("Возвратное торможение","Recurrent inhibition"),trLab("Ветвление дендрита","Branch"),trLab("Электрический вход","Electrical input"),"IaF","Cable"};
    names<<"SingleComparison"<<"SingleComparison"<<"Fig5";
    titles<<trLab("Одна составная клетка","Single composite cell")<<trLab("Цепочка из двух клеток","Two-cell chain")<<trLab("Один NArticleNeuron","Single NArticleNeuron");
    bool ok=false;auto title=QInputDialog::getItem(this,labScenario().title,trLab("Шаблон","Template"),titles,0,false,&ok);if(!ok)return;
    auto e=findCard(names[titles.indexOf(title)]);Project p;p.open(assets()+"/../SpikeSamples/NM-Neurons/"+e["path"].toString());
    attach(p,e);changed=true;view->setCurrentIndex(0);tabs->setCurrentIndex(0);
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
