#include "NeuronLabDiagram.h"
#include "NeuronLabWorkspace.h"
#include "UContextHelp.h"
#include "UModernDiagramNodeItem.h"
#include "UModernDiagramCoordinateManager.h"
#include <cmath>

namespace NMSDK::lab {
namespace {
QPointF coord(const QString& text) {
    auto xyz=text.simplified().split(' ');
    return {xyz.value(0).toDouble(),xyz.value(1).toDouble()};
}
void position(Project& model,const QString& path,QPointF p){
    for(auto doc:{&model.model,&model.params}){
        auto e=node(*doc,path);
        if(e.isNull()) continue;
        auto z=prop(e,"Coord").simplified().split(' ').value(2,"0");
        put(e,"Coord",QString::number(p.x(),'g',16)+" "+QString::number(p.y(),'g',16)+" "+z,"MVector<d>");
        e.firstChildElement("Parameters").firstChildElement("Coord").setAttribute("Size",3);
    }
}
QString parentOf(QString key){return key.section('.',0,-2);}
UDiagramDocument snapshot(const Project& model,const QDomDocument& assembled){
    UDiagramDocument result;
    const auto& doc=assembled.isNull()?model.model:assembled;
    for(const auto& key:paths(doc)){
        auto item=node(doc,key);
        auto requested=node(model.model,key);
        result.components.push_back({key,item.attribute("Class"),
            coord(requested.isNull()?prop(item,"Coord"):model.get(key+".Coord")),!requested.isNull()});
    }
    for(const auto& pair:links(doc))result.connections.push_back({pair.a,pair.port,pair.b,pair.input});
    return result;
}
}

void placeNewComponent(Project& model,const QString& path,const QString& source){
    UModernDiagramCoordinateManager units(nullptr);
    auto parent=parentOf(path);
    auto at=units.scenePosFromKernel(coord(model.get(source+".Coord")));
    QList<QRectF> taken;
    QFont font=QApplication::font();font.setWeight(QFont::DemiBold);
    QFontMetrics fm(font);
    auto size=[&](QString key){
        auto type=node(model.model,key).attribute("Class");
        return QSizeF(qMax(180,32+qMax(fm.horizontalAdvance(key.section('.',-1)),fm.horizontalAdvance("["+type+"]")))+44,
                      qMax(53,2*fm.height()+18)+26);
    };
    for(const auto& key:paths(model.model,parent))if(key!=path&&parentOf(key)==parent){
        QRectF r(QPointF(),size(key));
        r.moveCenter(units.scenePosFromKernel(coord(model.get(key+".Coord"))));
        taken<<r;
    }
    auto free=UModernDiagramDocumentView::vacant(at,taken,size(path));
    position(model,path,units.kernelPosFromScene(free));
}

NeuronLabDiagram::NeuronLabDiagram(NeuronLabWorkspace& host):QWidget(&host),w(host){
    setObjectName("labDiagram");
    auto box=new QVBoxLayout(this);box->setContentsMargins(0,0,0,0);box->setSpacing(2);
    auto tools=line(box);tools->setSpacing(2);
    auto tool=[&](QString id,QString label,QString tip,std::function<void()> fn){
        auto t=new QToolButton;t->setText(label);t->setToolTip(tip);t->setAccessibleName(tip);
        t->setObjectName(id);t->setAutoRaise(true);
        connect(t,&QToolButton::clicked,this,[this,fn]{w.guard(fn);});
        tools->addWidget(t);return t;
    };
    up=tool("upLevel",trLab("↑ Вверх","↑ Up"),
        trLab("На уровень выше · двойной щелчок правой кнопкой или Alt+↑",
              "Up one level · double right-click or Alt+Up"),[this]{goUp();});
    up->setAutoRaise(false);
    up->setEnabled(false);
    path=combo();path->setMinimumContentsLength(1);path->setMinimumWidth(45);tools->addWidget(path,1);
    connect(path,qOverload<int>(&QComboBox::activated),this,[this](int i){visit(path->itemData(i).toString());});
    tool("searchLevel",trLab("Найти","Find"),trLab("Найти компонент (Ctrl+F)","Find component (Ctrl+F)"),[this]{search();})
        ->setProperty("helpTopic","neuron-lab.html#diagram");
    tool("zoomOut","−",trLab("Уменьшить","Zoom out"),[this]{canvas->zoom(.8);})->setProperty("helpTopic","neuron-lab.html#diagram");
    scale=tool("zoomActual","100%",trLab("Исходный размер","Actual size"),[this]{canvas->zoom(1./canvas->transform().m11());});
    scale->setFixedWidth(scale->fontMetrics().horizontalAdvance("500%")+20);
    tool("zoomIn","+",trLab("Увеличить","Zoom in"),[this]{canvas->zoom(1.25);})->setProperty("helpTopic","neuron-lab.html#diagram");
    tool("fitLevel",trLab("Вписать","Fit"),trLab("Вписать уровень (F)","Fit level (F)"),[this]{canvas->fit(true);})
        ->setProperty("helpTopic","neuron-lab.html#diagram");
    layout=new LabMenuButton(trLab("Вид","View"));
    layout->setObjectName("diagramMenu");layout->setAutoRaise(true);
    layout->setToolTip(trLab("Расстановка и переходы","Layout and navigation"));
    tools->addWidget(layout);
    auto menu=new QMenu(layout);layout->setMenu(menu);
    menu->addAction(trLab("К выделению","Center on selection"),this,[this]{select(w.selection,true);})
        ->setProperty("helpTopic","neuron-lab.html#diagram");
    menu->addAction(trLab("Вписать уровень","Fit level"),this,[this]{canvas->fit(true);})->setProperty("helpTopic","neuron-lab.html#diagram");
    menu->addAction(trLab("Исходный размер","Actual size"),this,[this]{canvas->zoom(1./canvas->transform().m11());})
        ->setProperty("helpTopic","neuron-lab.html#diagram");
    menu->addSeparator();
    pin=menu->addAction(trLab("Закрепить блок","Pin component"),this,[this]{togglePin();});
    pin->setCheckable(true);
    menu->addAction(trLab("Развести наложения…","Resolve overlaps…"),this,[this]{arrange(true);})
        ->setProperty("helpTopic","neuron-lab.html#layout");
    menu->addAction(trLab("Упорядочить уровень…","Arrange level…"),this,[this]{arrange(false);})
        ->setProperty("helpTopic","neuron-lab.html#layout");
    undoMove=menu->addAction(trLab("Отменить перемещение","Undo layout"),this,[this]{history(false);});
    redoMove=menu->addAction(trLab("Повторить перемещение","Redo layout"),this,[this]{history(true);});
    menu->addSeparator();
    actual=menu->addAction(trLab("Собранная модель записи","Assembled recording model"));
    UContextHelp::assign("neuron-lab.html#layout",{pin,undoMove,redoMove,actual});
    actual->setEnabled(false);actual->setCheckable(true);
    connect(actual,&QAction::toggled,this,[this]{rebuild();});
    menu->addAction(trLab("Найти компонент","Find component"),this,[this]{search();})->setProperty("helpTopic","neuron-lab.html#diagram");

    withPlot=tool("diagramPlot",trLab("График","Plot"),trLab("Показать выбранный сигнал","Show selected signal"),[this]{w.showDiagramPlot();});
    withPlot->setCheckable(true);withPlot->setChecked(w.prefs.value("diagramPlot",false).toBool());
    detach=tool("detachDiagram","↗",trLab("В отдельное окно / вернуть","Detach / dock"),[this]{popout(!floating->isVisible());});
    UContextHelp::assign("neuron-lab.html#views",{withPlot,detach});
    find=combo();find->setEditable(true);find->setInsertPolicy(QComboBox::NoInsert);find->hide();box->addWidget(find);
    find->lineEdit()->setPlaceholderText(trLab("Путь компонента","Component path"));
    find->completer()->setFilterMode(Qt::MatchContains);find->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    connect(find,qOverload<int>(&QComboBox::activated),this,[this](int i){
        if(i>=0){select(find->itemText(i),true);find->hide();stack->currentWidget()->setFocus();}
    });
    stack=new QStackedWidget;box->addWidget(stack,1);
    canvas=new UModernDiagramDocumentView(this);canvas->setObjectName("labCanvas");
    UContextHelp::assign("neuron-lab.html#diagram",{this,up,scale,layout,find,canvas});
    // Reserve room for the scene as well as both scroll bars above the plot.
    canvas->setMinimumHeight(100);
    sections=new NeuronMonitorWidget(w,true);
    stack->addWidget(canvas);stack->addWidget(sections);
    reading=new DiagramReadout;reading->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    reading->setMinimumHeight(fontMetrics().height()+3);box->addWidget(reading);
    canvas->selected=[this](QString key){select(key);};
    canvas->contextRequested=[this](QString key,QPoint globalPos){
        if(key.isEmpty())return;
        QMenu menu(this);
        menu.addAction(trLab("Сфокусировать параметры","Focus parameters"),this,[this,key]{
            select(key);w.showPanel(true);w.tabs->setCurrentIndex(0);
        })->setProperty("helpTopic","neuron-lab.html#model");
        if(channels.contains(key)){
            menu.addAction(trLab("Показать сигнал на графике","Show signal on plot"),this,[this,key]{
                select(key);
                if(w.view->currentIndex()==5 && !withPlot->isChecked()){withPlot->setChecked(true);w.showDiagramPlot();}
            })
                ->setProperty("helpTopic","neuron-lab.html#signals");
        }
        if(containers.contains(key)){
            menu.addAction(trLab("Открыть содержимое","Open inside"),this,[this,key]{open(key);})
                ->setProperty("helpTopic","neuron-lab.html#diagram");
        }
        menu.addSeparator();
        auto runOp=[this,key](int op){
            w.guard([&]{
                select(key);
                w.editor.action->setCurrentIndex(op);
                w.transform();
            });
        };
        const bool editable=!w.process && !w.model.file.isEmpty();
        auto modelAction=[editable](QAction* item){
            item->setProperty("helpTopic","neuron-lab.html#structure");
            item->setEnabled(editable);
        };
        if(!key.contains('.')){
            modelAction(menu.addAction(trLab("Копировать блок","Duplicate block"),this,[runOp]{runOp(0);}));
        }
        const auto top=key.section('.',0,0);
        const auto topType=node(w.model.model,top).attribute("Class");
        const bool composite=(topType=="NSPNeuronBio"||topType=="NSPNeuronBio2"||topType=="NPulseNeuron");
        if(composite){
            modelAction(menu.addAction(trLab("Удлинить / добавить ветвь","Extend / add branch"),this,[runOp]{runOp(1);}));
            modelAction(menu.addAction(trLab("Добавить возбуждающий синапс","Add excitatory synapse"),this,[runOp]{runOp(3);}));
            modelAction(menu.addAction(trLab("Добавить тормозной синапс","Add inhibitory synapse"),this,[runOp]{runOp(4);}));
        }
        if(w.editor.dest->count()>1){
            auto* linkMenu=menu.addMenu(trLab("Соединить с…","Connect to…"));
            linkMenu->setEnabled(editable);
            linkMenu->menuAction()->setProperty("helpTopic","neuron-lab.html#structure");
            const QList<QPair<int,QString>> kinds{
                {6,trLab("Химическая связь →","Chemical →")},
                {8,trLab("Тормозная связь →","Inhibitory →")},
                {9,trLab("Электрическая связь →","Electrical →")},
                {10,trLab("Разорвать связь →","Disconnect →")}};
            for(const auto& k:kinds){
                auto* sub=linkMenu->addMenu(k.second);
                sub->menuAction()->setProperty("helpTopic","neuron-lab.html#structure");
                for(int i=0;i<w.editor.dest->count();++i){
                    const auto dst=w.editor.dest->itemText(i);
                    if(dst.isEmpty() || dst==key)continue;
                    sub->addAction(dst,this,[this,key,dst,op=k.first]{
                        w.guard([&]{
                            select(key);
                            w.editor.source->setCurrentText(key);
                            w.editor.dest->setCurrentText(dst);
                            w.editor.action->setCurrentIndex(op);
                            w.transform();
                        });
                    })->setProperty("helpTopic","neuron-lab.html#structure");
                }
            }
        }
        menu.addSeparator();
        if(!node(w.model.model,key).isNull()){
            auto* lock=menu.addAction(trLab("Закрепить блок","Pin block"),this,[this,key]{select(key);togglePin();});
            lock->setProperty("helpTopic","neuron-lab.html#layout");
            lock->setCheckable(true);lock->setChecked(pinned.contains(key));
            lock->setEnabled(editable);
            modelAction(menu.addAction(trLab("Удалить элемент","Remove item"),this,[runOp]{runOp(5);}));
        }
        menu.exec(globalPos);
    };
    sections->setFocusPolicy(Qt::StrongFocus);
    canvas->upRequested=[this]{goUp();};
    canvas->opened=[this](QString key){open(key);};
    canvas->moved=[this](const UDiagramPositions& values){edit(values);};
    canvas->zoomChanged=[this]{scale->setText(QString::number(qRound(canvas->transform().m11()*100))+"%");};
    floating=new QDialog(&w,Qt::Window);
    floating->setWindowTitle(trLab("Схема эксперимента","Experiment diagram"));
    auto container=new QVBoxLayout(floating);container->setContentsMargins(4,4,4,4);
    connect(floating,&QDialog::finished,this,[this]{if(parentWidget()==floating)popout(false);});
    auto shortcut=[this](QKeySequence key,std::function<void()> fn){
        auto a=new QShortcut(key,this);a->setContext(Qt::WidgetWithChildrenShortcut);
        a->setProperty("helpTopic","neuron-lab.html#diagram");
        connect(a,&QShortcut::activated,this,fn);
    };
    shortcut(QKeySequence::Find,[this]{search();});
    shortcut(QKeySequence("Alt+Up"),[this]{goUp();});
    shortcut(QKeySequence::Undo,[this]{history(false);});
    shortcut(QKeySequence::Redo,[this]{history(true);});
    auto fitKey=new QShortcut(QKeySequence("F"),canvas);
    fitKey->setProperty("helpTopic","neuron-lab.html#diagram");
    fitKey->setContext(Qt::WidgetShortcut);
    connect(fitKey,&QShortcut::activated,this,[this]{canvas->fit(true);});
    auto escape=new QShortcut(QKeySequence("Esc"),find);
    escape->setProperty("helpTopic","neuron-lab.html#diagram");
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape,&QShortcut::activated,this,[this]{find->hide();stack->currentWidget()->setFocus();});
}
void NeuronLabDiagram::search(){
    find->show();find->setFocus();find->lineEdit()->selectAll();
}
void NeuronLabDiagram::popout(bool on){
    if(on==(parentWidget()==floating))return;
    rememberView();
    if(on){
        floating->layout()->addWidget(this);
        if(!floating->restoreGeometry(w.prefs.value("diagramWindow").toByteArray()))floating->resize(1090,680);
        detach->setText("↙");withPlot->setEnabled(false);
        show();floating->show();floating->raise();
        if(w.view->currentIndex()==5)w.view->setCurrentIndex(w.previousView);
    }else{
        w.prefs.setValue("diagramWindow",floating->saveGeometry());
        w.charts->insertWidget(1,this);
        floating->hide();detach->setText("↗");withPlot->setEnabled(true);
        if(w.view->currentIndex()==5)w.layoutView();
        else w.view->setCurrentIndex(5);
        show();
    }
    scheduleView();
}
void NeuronLabDiagram::reset(){
    if(parentWidget()==floating)popout(false);
    undo.clear();redo.clear();pinned.clear();level.clear();cameras={};assembled={};
    actual->setEnabled(false);QSignalBlocker stop(actual);actual->setChecked(false);
    find->hide();
}
void NeuronLabDiagram::setAssembled(QDomDocument doc){
    assembled=doc;
    actual->setEnabled(!doc.isNull());
    if(doc.isNull())actual->setChecked(false);
    else if(actual->isChecked())rebuild();
}
void NeuronLabDiagram::rebuild(){
    document=snapshot(w.model,actual->isChecked()?assembled:QDomDocument());
    undo.clear();redo.clear();
    find->clear();
    containers.clear();
    for(const auto& item:document.components){
        find->addItem(item.path);
        containers.insert(parentOf(item.path));
        if(isArticleProfile(item.type) && hasSections(item.path))containers.insert(item.path);
    }
    // A saved level may have disappeared after a structural edit or a
    // switch between the requested and the physically assembled model.
    while(!level.isEmpty() && !containers.contains(level))level=parentOf(level);
    visit(level,false);
}
bool NeuronLabDiagram::hasSections(const QString& key)const{
    return isArticleProfile(node(w.model.model,key).attribute("Class")) && w.model.get(key+".Mode")!="2"
        && (w.model.get(key+".Ns").toInt()>0 || w.model.get(key+".Nd").toInt()>0);
}
void NeuronLabDiagram::open(QString key){
    if(!canvas->nodes.contains(key))return;
    select(key);
    if(containers.contains(key))visit(key);
}
void NeuronLabDiagram::goUp(){
    if(!level.isEmpty())visit(parentOf(level));
}
void NeuronLabDiagram::select(QString key,bool reveal){
    if(key.isEmpty()) return;
    if(reveal&&parentOf(key)!=level){
        visit(parentOf(key));
        QTimer::singleShot(0,this,[this,key]{if(w.selection==key)canvas->selectPath(key,true);});
    }
    if(w.editor.nodes->findText(key)>=0){w.editor.nodes->setCurrentText(key);w.selection=key;}
    else w.selection=key;
    canvas->selectPath(key,reveal);
    if(channels.contains(key)){
        auto name=w.current().names.value(channels.value(key));
        if(w.cmp.signal->findText(name)<0){
            int tick=w.cursor->value();w.cmp.group->setCurrentIndex(0);w.cursor->setValue(tick);
        }
        w.cmp.signal->setCurrentText(name);
    }
    updateActions();readout();
}
void NeuronLabDiagram::visit(QString scope,bool remember){
    if(!scope.isEmpty() && !containers.contains(scope))return;
    if(remember){
        rememberView();
        if(!level.isEmpty() && (scope.isEmpty() || level.startsWith(scope+"."))){
            // Highlight the component we came out of, keeping the graph's
            // signal and time cursor unchanged.
            auto previous=level.section('.',0,scope.isEmpty()?0:scope.count('.')+1);
            w.editor.nodes->setCurrentText(previous);
            w.selection=previous;
        }
    }
    level=scope;
    path->clear();path->addItem(trLab("Модель","Model"),QString());
    QString prefix;
    for(const auto& part:scope.split('.',Qt::SkipEmptyParts)){
        prefix+=(prefix.isEmpty()?"":".")+part;
        path->addItem(prefix.split('.').join(" › "),prefix);
    }
    path->setCurrentIndex(path->count()-1);path->setToolTip(path->currentText());up->setEnabled(!level.isEmpty());
    for(QString id:{"zoomOut","zoomIn","fitLevel","zoomActual"})
        findChild<QToolButton*>(id)->setEnabled(!hasSections(scope));
    if(hasSections(scope)){
        w.editor.nodes->setCurrentText(scope);
        stack->setCurrentWidget(sections);sections->update();
    }else stack->setCurrentWidget(canvas);
    refresh();
    if(remember&&isVisible())stack->currentWidget()->setFocus();
    scheduleView();
}
void NeuronLabDiagram::refresh(){
    canvas->loadLevel(document,level,pinned);
    baseline=canvas->positions();
    canvas->selectPath(w.selection);
    updateActions();bind();
}
void NeuronLabDiagram::updateActions(){
    auto key=w.selection;
    pin->setEnabled(canvas->nodes.contains(key)&&!node(w.model.model,key).isNull());
    pin->setChecked(pinned.contains(key));
    undoMove->setEnabled(!undo.isEmpty());redoMove->setEnabled(!redo.isEmpty());
}
void NeuronLabDiagram::rememberView(){
    if(awaitingFit||canvas->nodes.isEmpty()||!canvas->isVisible())return;
    // QGraphicsView::centerOn uses half the viewport extent. QRect::center()
    // is one pixel short on even widths, accumulating drift on each return.
    auto size=canvas->viewport()->size();
    auto p=canvas->viewportTransform().inverted().map(QPointF(size.width()/2.,size.height()/2.));
    cameras[level]=QJsonArray{canvas->transform().m11(),p.x(),p.y()};
}
void NeuronLabDiagram::scheduleView(){
    awaitingFit=true;
    QTimer::singleShot(0,this,[this]{
        if(!awaitingFit || !canvas->isVisible())return;
        auto v=cameras[level].toArray();
        if(v.size()==3)canvas->restore(qBound(.01,v[0].toDouble(),5.),QPointF(v[1].toDouble(),v[2].toDouble()));
        else {
            canvas->fit();
            // The usual readable zoom floor may crop both outer rows in
            // the shorter area above a plot. Start with a complete overview.
            if(level.isEmpty() && withPlot->isChecked() && parentWidget()!=floating &&
               !canvas->mapToScene(canvas->viewport()->rect()).boundingRect().contains(canvas->extent()))
                canvas->fit(true);
        }
        awaitingFit=false;
    });
}
void NeuronLabDiagram::resizeEvent(QResizeEvent* event){
    QWidget::resizeEvent(event);
    bool compact=width()<620;
    for(QString id:{"fitLevel","zoomIn","zoomOut","searchLevel"})
        if(auto t=findChild<QToolButton*>(id))t->setVisible(!compact);
}
void NeuronLabDiagram::showEvent(QShowEvent* e){
    QWidget::showEvent(e);
    if(awaitingFit)scheduleView();
    readout();
}
QJsonObject NeuronLabDiagram::state(){
    rememberView();
    QJsonArray locks;
    for(const auto& key:pinned)locks.append(key);
    return {{"level",level},{"pinned",locks},{"cameras",cameras},{"actual",actual->isChecked()},
            {"plot",withPlot->isChecked()}};
}
void NeuronLabDiagram::restore(const QJsonObject& saved){
    cameras=saved["cameras"].toObject();level=saved["level"].toString();
    for(auto key:saved["pinned"].toArray())pinned.insert(key.toString());
    withPlot->setChecked(saved["plot"].toBool(withPlot->isChecked()));
    actual->setChecked(actual->isEnabled()&&saved["actual"].toBool());rebuild();
}
void NeuronLabDiagram::writePositions(const UDiagramPositions& values){
    for(auto& item:document.components){
        if(!values.contains(item.path)||!item.movable||values.value(item.path)==item.position)continue;
        item.position=values.value(item.path);
        position(w.model,item.path,item.position);
    }
    baseline=values;
    canvas->preview(values);
    w.changed=true;
    updateActions();
}
void NeuronLabDiagram::edit(const UDiagramPositions& values){
    if(w.process || w.model.file.isEmpty()){canvas->preview(baseline);return;}
    if(values==baseline)return;
    undo.push_back({level,baseline,values});
    if(undo.size()>60)undo.removeFirst();
    redo.clear();
    writePositions(values);
}
void NeuronLabDiagram::history(bool forward){
    auto& from=forward?redo:undo;
    auto& to=forward?undo:redo;
    if(from.isEmpty())return;
    auto step=from.takeLast();to.push_back(step);
    if(step.scope!=level)visit(step.scope);
    writePositions(forward?step.after:step.before);
}
void NeuronLabDiagram::togglePin(){
    auto key=w.selection;
    if(!canvas->nodes.contains(key))return;
    if(pinned.contains(key))pinned.remove(key);else pinned.insert(key);
    w.changed=true;refresh();
}
void NeuronLabDiagram::arrange(bool collisionsOnly){
    if(w.process || w.model.file.isEmpty() || canvas->nodes.isEmpty())return;
    auto values=canvas->arrange(collisionsOnly);
    if(values==baseline){w.setStatus(trLab("Изменения не нужны","No changes needed"));return;}
    auto center=canvas->mapToScene(canvas->viewport()->rect().center());auto z=canvas->transform().m11();
    canvas->preview(values);canvas->fit(true);
    QMessageBox prompt(QMessageBox::Question,trLab("Расстановка","Layout"),
        trLab("Применить расстановку на этом уровне?","Apply layout on this level?"),
        QMessageBox::Apply|QMessageBox::Cancel,this);
    prompt.setDefaultButton(QMessageBox::Apply);
    prompt.move(mapToGlobal(QPoint(2,2)));
    if(prompt.exec()==QMessageBox::Apply)edit(values);
    else{canvas->preview(baseline);canvas->restore(z,center);}
}
void NeuronLabDiagram::bind(){
    channels.clear();
    const auto& t=w.current();
    QHash<QString,int> indices;
    for(int col=2;col<t.names.size();++col)indices.insert(t.names[col],col);
    for(const auto& item:document.components){
        for(QString suffix:{".SumPotential",".Output[0]",".Output",".ExcChannel.Output",".LTZone.Output",".Signal",".Conductance"}){
            auto c=indices.value(item.path+suffix,-1);
            if(c>=2){channels[item.path]=c;break;}
        }
    }
    readout();
}
void NeuronLabDiagram::readout(bool force){
    if(stack->currentWidget()==sections)sections->update();
    if(!isVisible() && !force)return;
    const auto& t=w.current();
    int selectedColumn=w.channel();
    QString missing=trLab("нет записи","unrecorded");
    QString current,action;
    for(auto key:canvas->nodes.keys()){
        int c=channels.value(key,-1);
        if(selectedColumn>=2&&parentOf(t.names.value(selectedColumn))==key)c=selectedColumn;
        double v=t.val(w.cursor->value(),c);
        bool has=std::isfinite(v);
        auto color=!has?QColor("#929aa0"):v==0?QColor("#7fa8cc"):
            QColor::fromHsv(v>0?165:25,130+int(120*qMin(1.,std::abs(v))),205);
        QString text=has?t.names.value(c)+" = "+num(v)+" "+t.unit(c):key+" · "+missing;
        auto hint=containers.contains(key)?trLab("Двойной щелчок левой кнопкой — открыть","Double left-click to open"):
                                           trLab("Нет вложенных компонентов","No child components");
        canvas->mark(key,color,text+"\n"+hint);
        if(key==w.selection){current=text;action="   ·   "+hint;}
    }
    auto source=actual->isChecked()?trLab("Сборка","Assembled"):trLab("Рабочая копия","Working copy");
    if(w.model.file.isEmpty())source=trLab("Запись без схемы","Recording without a diagram");
    if(current.isEmpty()&&hasSections(level)&&selectedColumn>=2){
        current=t.names.value(selectedColumn)+" = "+num(t.val(w.cursor->value(),selectedColumn))+" "+t.unit(selectedColumn);
    }
    QString stamp=t.count()?num(w.timeAt()*1000)+" ms":QString();
    auto line=source+"  ·  "+stamp+"  "+current+action+"    "+trLab("Серый — нет записи","Grey — unrecorded");
    reading->display(line,stamp+"  "+current,action);
}

void DiagramReadout::display(QString full,QString measurement,QString hint){
    setToolTip(full);
    value=measurement;
    action=hint;
    fitText();
}
void DiagramReadout::resizeEvent(QResizeEvent* e){
    QLabel::resizeEvent(e);
    fitText();
}
void DiagramReadout::fitText(){
    // A detached window can relayout this label after the diagram has
    // already received its resize event. Measure the final text as a unit.
    const auto fm=fontMetrics();
    const int room=qMax(0,contentsRect().width()-4);
    QString line=toolTip();
    if(fm.horizontalAdvance(line)>room)line=value+action;
    if(fm.horizontalAdvance(line)>room){
        auto hint=action;
        if(fm.horizontalAdvance(hint)>room/2)hint.clear();
        line=fm.elidedText(value,Qt::ElideLeft,room-fm.horizontalAdvance(hint))+hint;
        if(fm.horizontalAdvance(line)>room)line=fm.elidedText(value,Qt::ElideLeft,room-4);
    }
    setText(line);
}
QString NeuronLabDiagram::report(){
    if(w.model.file.isEmpty())return {};
    readout(true);
    auto img=hasSections(level)?sections->grab().toImage():canvas->renderLevel();
    QByteArray png;QBuffer buf(&png);buf.open(QIODevice::WriteOnly);img.save(&buf,"PNG");
    return "<h2>"+trLab("Схема","Diagram")+" "+level.toHtmlEscaped()+(actual->isChecked()?trLab(" · сборка"," · assembled"):trLab(" · рабочая копия"," · working copy"))+"</h2><p><img width='900' src='data:image/png;base64,"+
        QString::fromLatin1(png.toBase64())+"'></p>";
}
}
