#include "NeuronLabWorkspace.h"
#include "UiDensity.h"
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
        }};
}
void installLabMenu(QMainWindow& w,RDK::UApplication& app,std::function<void(QString)> start){
    auto menu=w.menuBar()->addMenu(trLab("Лаборатория","Laboratory"));
    menu->addAction(labScenario().title,&w,[start]{start({});});
    auto study=menu->addAction(trLab("Исследовать выделение или схему на копии","Study selection or diagram on a copy"),&w,[&w,&app,start]{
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
    auto view=menuBar()->addMenu(trLab("Вид","View"));
    Gui::UiDensityController::instance()->addMenu(view,russian());
    auto experiments=menuBar()->addMenu(trLab("Эксперимент","Experiment"));
    experiments->addAction(trLab("Папка исследований","Research folder"),this,[]{QDesktopServices::openUrl(QUrl::fromLocalFile(home()));});
    experiments->addAction(trLab("Открыть архив или конфигурацию…","Open archive or configuration…"),workspace->findChild<QPushButton*>("open"),&QPushButton::click,QKeySequence::Open);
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
    workspace->diagram->popout(false);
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
namespace {
enum CatalogPage { Papers, Topics, Configs, Favourites };
QString esc(const QJsonObject& o,const char* key){return o[key].toString().toHtmlEscaped();}
QStringList strings(QJsonValue v){return v.toVariant().toStringList();}
QString link(const QString& url,const QString& caption){
    return "<a href=\""+url.toHtmlEscaped()+"\">"+caption.toHtmlEscaped()+"</a>";
}
QString styleFor(QWidget* w){
    const QString accent=w->palette().base().color().lightness()>140?"#126494":"#81d6ed";
    return "<style>a {color:"+accent+";} p {margin: 6px 0 11px;} h3 {margin: 3px 0 9px;} </style>";
}
QJsonObject currentItem(const QListWidget* list){
    return list->currentItem()?QJsonObject::fromVariantMap(list->currentItem()->data(Qt::UserRole).toMap()):QJsonObject{};
}
QJsonObject topicFor(const ExperimentCatalogWidget& c,QString id){
    for(auto v:c.data["articles"].toArray())if(v.toObject()["id"].toString()==id)return v.toObject();
    return {};
}
QJsonObject selectedTopic(const ExperimentCatalogWidget& c){
    if(c.kind->currentIndex()==Topics)return currentItem(c.list);
    if(c.kind->currentIndex()==Papers){
        auto item=c.experiments->item(c.experiments->currentRow(),0);
        if(item)return topicFor(c,item->data(Qt::UserRole).toString());
    }
    return {};
}
QString selectedName(const ExperimentCatalogWidget& c){
    if(c.kind->currentIndex()<=Topics)return c.variant->currentData().toString();
    auto item=c.configs->item(c.configs->currentRow(),2);
    return item?item->text():QString{};
}
QTextBrowser* reader(){
    auto view=new QTextBrowser;
    view->setOpenExternalLinks(true);
    view->document()->setDocumentMargin(9);
    view->setMinimumSize(100,65);
    view->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    return view;
}
QString indexed(const QJsonObject& card){
    return QString("%1").arg(card["number"].toInt(),2,10,QChar('0'));
}
QString searchText(const QJsonObject& o){
    QStringList classes;for(auto val:o["classes"].toObject())classes.append(val.toString());
    return o["name"].toString()+" "+o["title"].toString()+" "+o["authors"].toString()+" "+
        o["citation"].toString()+" "+o["abstract"].toString()+" "+o["text"].toString()+" "+
        o["task"].toString()+" "+o["variant"].toString()+" "+o["path"].toString()+" "+
        o["classes"].toObject().keys().join(" ")+" "+classes.join(" ");
}
bool containsQuery(QString text,QString term){
    auto normalize=[](QString s){
        return s.toLower().replace(QChar(0x451),QChar(0x435)).replace("рисунок","рис.").replace("рис. ","рис.").simplified();
    };
    return normalize(text).contains(normalize(term));
}
// Qt's default item layout may elide the second line of a wrapped title.
// Measure and paint with the same width, including identifiers without spaces.
class CatalogueText final : public QStyledItemDelegate {
    QAbstractItemView* host;
    QTableWidget* table;
    int content(QPainter* painter,const QModelIndex& idx,const QStyleOptionViewItem& opt) const {
        const int width=table?table->columnWidth(idx.column()):host->viewport()->width()-6;
        int y=5;
        auto text=idx.data().toString();
        if(table && idx.column()==2)text.replace("_",QString("_")+QChar(0x200b));
        const auto lines=text.split('\n');
        for(int i=0;i<lines.size();++i){
            QFont f=opt.font;
            if(!table && lines.size()>1){
                if(!i)f.setWeight(QFont::DemiBold);
                else if(f.pointSizeF()>0)f.setPointSizeF(qMax(8.,f.pointSizeF()-.75));
            }
            QTextLayout layout(lines[i],f);
            QTextOption option;option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            layout.setTextOption(option);
            layout.beginLayout();
            while(true){
                auto line=layout.createLine();if(!line.isValid())break;
                line.setLineWidth(qMax(20,width-18));line.setPosition({8.,qreal(y)});
                y+=qCeil(line.height());
            }
            layout.endLayout();
            if(painter)layout.draw(painter,opt.rect.topLeft());
            if(!table)y+=2;
        }
        return y+5;
    }
public:
    explicit CatalogueText(QAbstractItemView* view):QStyledItemDelegate(view),host(view),table(qobject_cast<QTableWidget*>(view)){}
    QSize sizeHint(const QStyleOptionViewItem& opt,const QModelIndex& idx) const override {
        int width=host->viewport()->width()-6;
        if(table)width=idx.column()?table->columnWidth(idx.column()):opt.fontMetrics.horizontalAdvance("000")+18;
        return {qMax(1,width),content(nullptr,idx,opt)};
    }
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& idx) const override {
        auto style=opt;initStyleOption(&style,idx);
        style.text.clear();
        p->save();p->setClipRect(opt.rect);
        host->style()->drawControl(QStyle::CE_ItemViewItem,&style,p,host);
        p->setPen(style.palette.color(style.state&QStyle::State_Selected?QPalette::HighlightedText:QPalette::Text));
        content(p,idx,opt);p->restore();
    }
};
void setupTable(QTableWidget* table,int endWidth){
    table->setItemDelegate(new CatalogueText(table));
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setWordWrap(true);
    table->setShowGrid(false);
    table->horizontalHeader()->setStretchLastSection(false);
    table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    table->setColumnWidth(2,endWidth);
    table->setMinimumSize(100,76);
    auto refresh=new QTimer(table);
    refresh->setSingleShot(true);
    QObject::connect(refresh,&QTimer::timeout,table,[table]{table->resizeRowsToContents();});
    QObject::connect(table->horizontalHeader(),&QHeaderView::sectionResized,table,[refresh](int,int,int){refresh->start(30);});
}
void finishTable(QTableWidget* table,int index){
    if(table->rowCount()){
        table->setCurrentCell(qMax(0,index),1);
        table->resizeRowsToContents();
        table->scrollToItem(table->currentItem());
    }
}
}
void NeuronLabWorkspace::setupCatalog(){
    auto& c=catalog;
    auto l=new QVBoxLayout(landing);l->setContentsMargins(12,7,12,8);
    auto title=new QLabel(labScenario().title);title->setObjectName("catalogTitle");title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto font=title->font();font.setBold(true);font.setPointSizeF(qMax(15.,font.pointSizeF()*1.55));title->setFont(font);
    auto header=line(l);header->addWidget(title,1);
    auto nav=new QWidget;auto actions=new QHBoxLayout(nav);actions->setContentsMargins(0,0,0,0);
    button(actions,trLab("+ Новый эксперимент","+ New experiment"),[this]{newProject();},"new");
    button(actions,trLab("Открыть…","Open…"),[this]{
        auto f=QFileDialog::getOpenFileName(this,labScenario().title,home(),"NeuroModeler (*.ini *.xml *.json *.csv *.tsv *.txt *.log);;* (*)");
        if(!f.isEmpty())openFile(f);
    },"open");
    c.recentButton=button(actions,trLab("Мои исследования","My research"),[this]{
        recent();auto& c=catalog;
        if(!c.history->count()){c.recentButton->setChecked(false);QDesktopServices::openUrl(QUrl::fromLocalFile(home()));return;}
        c.history->setVisible(c.recentButton->isChecked());
        if(c.history->isVisible()){c.history->setFocus();c.history->setCurrentRow(0);}
    });
    c.recentButton->setCheckable(true);header->addWidget(nav);
    c.kind=new QTabBar;
    c.kind->setUsesScrollButtons(true);c.kind->setExpanding(false);c.kind->setDrawBase(false);
    for(auto label:{trLab("Статьи","Articles"),trLab("Темы","Topics"),trLab("Конфигурации","Configurations"),trLab("Избранное","Favourites")})c.kind->addTab(label);
    c.kind->setAccessibleName(trLab("Раздел каталога","Catalogue page"));
    c.filter=combo({trLab("Все разделы","All topics")});
    c.filter->setMinimumWidth(fontMetrics().horizontalAdvance(trLab("Все разделы","All topics"))+42);
    c.search=new QLineEdit;c.search->setClearButtonEnabled(true);
    c.search->setPlaceholderText(trLab("Поиск по названию, автору, модели или рисунку","Search by title, author, model or figure"));
    c.search->setToolTip(c.search->placeholderText());
    auto find=line(l);find->addWidget(c.kind);find->addWidget(c.filter,2);find->addWidget(c.search,3);
    auto split=new QSplitter;split->setChildrenCollapsible(false);c.split=split;
    auto left=new QWidget;auto ll=new QVBoxLayout(left);ll->setContentsMargins(0,0,0,0);
    c.heading=new QLabel;c.heading->setTextFormat(Qt::PlainText);ll->addWidget(c.heading);
    c.list=new QListWidget;c.list->setItemDelegate(new CatalogueText(c.list));
    c.list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    c.list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    c.list->setResizeMode(QListView::Adjust);c.list->setWordWrap(true);c.list->setTextElideMode(Qt::ElideNone);
    c.list->setMinimumSize(100,65);c.list->setSpacing(1);
    c.list->setAccessibleName(trLab("Публикации и темы","Publications and topics"));
    auto papers=new QSplitter(Qt::Vertical);papers->setChildrenCollapsible(false);papers->addWidget(c.list);
    auto metadata=new QWidget;c.metadata=metadata;auto ml=new QVBoxLayout(metadata);ml->setContentsMargins(0,0,0,0);
    c.abstractText=reader();ml->addWidget(c.abstractText,1);
    c.copy=button(ml,trLab("Копировать для цитирования","Copy citation"),[this]{
        auto paper=currentItem(catalog.list);
        if(paper.isEmpty())return;
        auto citation=paper["citation"].toString();
        if(!citation.contains("DOI"))citation+=" "+paper["url"].toString();
        QApplication::clipboard()->setText(citation);setStatus(trLab("Ссылка скопирована","Citation copied"));
    },"copyCitation");
    papers->addWidget(metadata);papers->setSizes({265,240});c.papers=papers;ll->addWidget(papers,1);
    c.configs=grid({"№",trLab("Эксперимент","Experiment"),trLab("Конфигурация","Configuration")});
    setupTable(c.configs,fontMetrics().horizontalAdvance("CableNeuronMulti_II_Lengths")+28);
    c.configs->setAccessibleName(trLab("Конфигурации","Configurations"));
    ll->addWidget(c.configs,1);
    auto rightPane=new QWidget;auto rl=new QVBoxLayout(rightPane);rl->setContentsMargins(4,0,0,0);
    c.paperTitle=new QLabel(trLab("Эксперименты по статье","Experiments for this paper"));rl->addWidget(c.paperTitle);
    c.experiments=grid({"№",trLab("Эксперимент","Experiment"),trLab("В статье","In paper")});
    setupTable(c.experiments,fontMetrics().horizontalAdvance(trLab("Связанная модель","Related model"))+24);
    c.experiments->setAccessibleName(c.paperTitle->text());
    rl->addWidget(c.experiments,2);
    auto variants=line(rl);
    c.variantTitle=new QLabel(trLab("Конфигурация","Configuration"));variants->addWidget(c.variantTitle);
    c.variant=combo();c.variantTitle->setBuddy(c.variant);variants->addWidget(c.variant,1);
    c.variant->setMaxVisibleItems(12);c.variant->setMinimumContentsLength(1);
    c.details=new QTabWidget;c.details->setUsesScrollButtons(true);
    c.detail=reader();c.readme=reader();
    c.details->addTab(c.detail,trLab("Об эксперименте","Overview"));
    c.details->addTab(c.readme,trLab("Описание конфигурации","Configuration details"));
    rl->addWidget(c.details,4);
    auto choice=line(rl);
    c.explore=button(choice,trLab("Открыть эксперимент","Open experiment"),[this]{openEntry();},"explore");
    c.explore->setDefault(true);
    c.favourite=button(choice,trLab("★ В избранном","★ Favourite"),[this]{
        auto key=selectedName(catalog);if(key.isEmpty())return;
        auto fav=prefs.value("favorites").toStringList();if(!fav.removeAll(key))fav.append(key);
        prefs.setValue("favorites",fav);if(catalog.kind->currentIndex()==Favourites)refreshCatalog();else preview();
    },"favourite");
    c.history=new QListWidget;c.history->setMaximumHeight(fontMetrics().height()*6);rl->addWidget(c.history);
    c.history->hide();
    split->addWidget(left);split->addWidget(rightPane);l->addWidget(split,1);
    connect(c.history,&QListWidget::itemActivated,this,[this](auto item){guard([&]{openFile(item->data(Qt::UserRole).toString());});});
    connect(c.list,&QListWidget::currentRowChanged,this,[this]{selectPaper();});
    connect(c.list,&QListWidget::itemActivated,this,[this]{if(catalog.kind->currentIndex()==Papers)catalog.experiments->setFocus();else guard([this]{openEntry();});});
    connect(c.configs,&QTableWidget::currentCellChanged,this,[this]{preview();});
    connect(c.experiments,&QTableWidget::currentCellChanged,this,[this]{selectTopic();});
    for(auto table:{c.experiments,c.configs})connect(table,&QTableWidget::cellActivated,this,[this]{guard([this]{openEntry();});});
    connect(c.variant,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{preview();});
    connect(c.search,&QLineEdit::textChanged,this,[this]{refreshCatalog();});
    connect(c.search,&QLineEdit::returnPressed,this,[this]{guard([this]{openEntry();});});
    connect(c.filter,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{refreshCatalog();});
    connect(c.kind,&QTabBar::currentChanged,this,[this]{
        auto& c=catalog;
        c.split->setSizes(c.kind->currentIndex()>=Configs?QList<int>{610,485}:QList<int>{420,670});
        c.details->setCurrentIndex(0);refreshCatalog();
    });
    connect(c.details,&QTabWidget::currentChanged,this,[this]{preview();});
    guard([&]{
        c.data=json(assets()+"/catalog.json");
        require(!c.data["publications"].toArray().isEmpty(),trLab("Обновите каталог лаборатории.","Update the laboratory catalogue."));
        c.filter->addItems(strings(c.data["sections"]));
        split->setSizes({420,670});refreshCatalog();recent();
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
    auto& c=catalog;
    const int mode=c.kind->currentIndex();
    QSignalBlocker listBlock(c.list),configBlock(c.configs);
    const auto old=currentItem(c.list)["id"].toString(), oldName=selectedName(c);
    c.list->clear();c.configs->setRowCount(0);
    c.configs->setVisible(mode>=Configs);c.papers->setVisible(mode<Configs);
    c.metadata->setVisible(mode==Papers);
    c.paperTitle->setVisible(mode==Papers);c.experiments->setVisible(mode==Papers);
    c.variant->setVisible(mode<Configs);c.variantTitle->setVisible(mode<Configs);
    const auto query=c.search->text().trimmed();
    const int section=c.filter->currentIndex()-1;
    auto fav=prefs.value("favorites").toStringList();
    int selected=-1;
    if(mode>=Configs){
        for(auto v:c.data["projects"].toArray()){
            auto config=v.toObject();const auto key=config["name"].toString();
            if(mode==Favourites&&!fav.contains(key))continue;
            bool group=section<0 || (config["topics"].toArray().isEmpty() && config["group"].toInt()==section);
            QString keywords=searchText(config)+" "+indexed(config);
            for(auto id:strings(config["topics"])){
                auto topic=topicFor(c,id);
                if(topic["group"].toInt()==section)group=true;
                keywords+=" "+topic["title"].toString();
                for(auto paper:c.data["publications"].toArray()){
                    const auto item=paper.toObject();
                    auto refs=item["experiments"].toObject();
                    if(refs.contains(id))keywords+=" "+item["citation"].toString()+" "+refs[id].toString();
                }
            }
            if(!group||!containsQuery(keywords,query))continue;
            if(key==oldName)selected=c.configs->rowCount();
            row(c.configs,{indexed(config),config["title"].toString(),key});
        }
        finishTable(c.configs,selected);
    }else{
        const auto all=c.data["articles"].toArray();
        for(auto v:c.data[mode==Papers?"publications":"articles"].toArray()){
            auto obj=v.toObject();auto id=obj["id"].toString();
            auto refs=obj["experiments"].toObject();
            QJsonArray filtered;
            for(auto tv:all){
                auto topic=tv.toObject();auto tid=topic["id"].toString();
                if(mode==Papers?!refs.contains(tid):tid!=id)continue;
                if(section>=0&&topic["group"].toInt()!=section)continue;
                QString common=searchText(obj)+" "+searchText(topic)+" "+tid+" "+refs[tid].toString();
                QStringList names;
                for(auto key:strings(topic["models"])){
                    auto config=findCard(key);
                    if(containsQuery(common+" "+searchText(config)+" "+indexed(config),query))names.append(key);
                }
                if(names.isEmpty())continue;
                topic["models"]=QJsonArray::fromStringList(names);
                topic["relation"]=refs[tid].toString();filtered.append(topic);
            }
            if(filtered.isEmpty())continue;
            if(id==old)selected=c.list->count();
            if(mode==Papers)obj["filtered"]=filtered;
            else obj=filtered.first().toObject();
            auto label=obj["title"].toString();
            if(mode==Papers)label+="\n"+obj["authors"].toString()+"  ·  "+QString::number(obj["year"].toInt());
            auto item=new QListWidgetItem(label,c.list);
            item->setData(Qt::UserRole,obj.toVariantMap());item->setToolTip(label);
        }
        if(c.list->count())c.list->setCurrentRow(qMax(0,selected));
    }
    const auto total=mode>=Configs?c.configs->rowCount():c.list->count();
    c.heading->setText(c.kind->tabText(mode)+"   ·   "+QString::number(total));
    if(mode<Configs)selectPaper();else preview();
}
void NeuronLabWorkspace::selectPaper(){
    auto& c=catalog;
    QSignalBlocker blocker(c.experiments);
    auto paper=currentItem(c.list);c.experiments->setRowCount(0);
    c.copy->setEnabled(!paper.isEmpty());
    c.abstractText->clear();
    if(c.kind->currentIndex()==Papers&&!paper.isEmpty()){
        auto caption=paper["related"].toString();
        c.abstractText->setHtml(styleFor(this)+"<b>"+trLab("Аннотация","Abstract")+"</b><p>"+esc(paper,"abstract")+
            "</p><b>"+trLab("Для цитирования","Citation")+"</b><p>"+esc(paper,"citation")+"</p>"+
            link(paper["url"].toString(),caption.isEmpty()?trLab("Открыть публикацию","Open publication"):caption));
        int n=0;
        for(auto v:paper["filtered"].toArray()){
            auto topic=v.toObject();
            row(c.experiments,{QString::number(++n),topic["title"].toString(),topic["relation"].toString()});
            c.experiments->item(n-1,0)->setData(Qt::UserRole,topic["id"].toString());
        }
        finishTable(c.experiments,0);
    }
    selectTopic();
}
void NeuronLabWorkspace::selectTopic(){
    auto& c=catalog;
    QSignalBlocker guard(c.variant);c.variant->clear();
    auto topic=selectedTopic(c);
    if(c.kind->currentIndex()==Papers){
        auto rows=currentItem(c.list)["filtered"].toArray();auto i=c.experiments->currentRow();
        if(i>=0&&i<rows.size())topic=rows[i].toObject();
    }
    for(auto key:strings(topic["models"])){
        auto config=findCard(key);
        auto option=config["choice"].toString();
        QString label=indexed(config)+"  ·  "+key+(strings(topic["models"]).size()>1?"  ·  "+(option.isEmpty()?config["title"].toString():option):QString{});
        c.variant->addItem(label,key);c.variant->setItemData(c.variant->count()-1,label,Qt::ToolTipRole);
    }
    c.variant->setEnabled(c.variant->count()>0);
    c.variant->view()->setMinimumWidth(qMin(600,qMax(c.variant->width(),c.variant->view()->sizeHintForColumn(0)+40)));
    preview();
}
void NeuronLabWorkspace::preview(){
    auto& c=catalog;auto key=selectedName(c);auto config=findCard(key);
    bool active=!config.isEmpty();
    c.explore->setEnabled(active);c.favourite->setEnabled(active);
    c.favourite->setText(prefs.value("favorites").toStringList().contains(key)?trLab("★ В избранном","★ Favourite"):trLab("☆ В избранное","☆ Favourite"));
    c.variant->setToolTip(c.variant->currentText());
    c.readme->clear();c.detail->clear();
    c.details->setTabEnabled(1,active);
    if(!active){
        c.detail->setPlainText(c.kind->currentIndex()==Favourites && prefs.value("favorites").toStringList().isEmpty()?
            trLab("Здесь появятся конфигурации, отмеченные звёздочкой.","Star a configuration to see it here."):
            trLab("Нет совпадений. Можно изменить запрос или раздел.","No matches. Try another section or search term."));
        return;
    }
    auto topic=selectedTopic(c);
    if(topic.isEmpty())topic=topicFor(c,strings(config["topics"]).value(0));
    QString html=styleFor(this)+"<h3>"+esc(config,"title")+"</h3>";
    if(!topic.isEmpty() && !config["variantOnly"].toBool())html+="<p>"+esc(topic,"text")+"</p>";
    if(!config["topicOnly"].toArray().contains(topic["id"]))html+="<p>"+esc(config,"variant")+"</p>";
    auto suggestion=topic.isEmpty()?esc(config,"suggestion"):esc(topic,"task");
    html+="<b>"+trLab("Возможности исследования","Further exploration")+"</b><p>"+suggestion+"</p>";
    if(config["reconstruction"].toBool())html+="<p>"+trLab("Рабочая реконструкция. Изменения описаны на вкладке конфигурации.","Working reconstruction. See the configuration details for changes.")+"</p>";
    if(!topic.isEmpty())html+=link(topic["url"].toString(),trLab("Материал на NeuroModeler.ru","Read on NeuroModeler.ru"));
    if(c.kind->currentIndex()>=Configs)html+="<p>"+trLab("Конфигурация","Configuration")+" "+indexed(config)+" · "+key.toHtmlEscaped()+"</p>";
    c.detail->setHtml(html);
    if(c.details->currentIndex()==1){
        auto dir=QFileInfo(assets()+"/../SpikeSamples/NM-Neurons/"+config["path"].toString()).absolutePath();
        auto path=dir+"/README.md";
        if(!QFileInfo(path).isReadable()){c.readme->setPlainText(trLab("Описание недоступно","Description unavailable"));return;}
        c.readme->document()->setBaseUrl(QUrl::fromLocalFile(dir+"/"));
        c.readme->setMarkdown(labMarkdown(path));
    }
}
void NeuronLabWorkspace::openEntry(){
    auto obj=selectedTopic(catalog);
    auto entry=findCard(selectedName(catalog));if(entry.isEmpty())return;
    openCatalogExperiment(entry,obj["id"].toString());
}
void NeuronLabWorkspace::openCatalogExperiment(const QJsonObject& entry,QString topicId){
    Project p;p.open(assets()+"/../SpikeSamples/NM-Neurons/"+entry["path"].toString());
    // Start from the article so its measurement window is applied and
    // switching the diagram off returns to the same explanation.
    attach(p,entry,{},4);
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
    attach(p,e,{},0);changed=true;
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
