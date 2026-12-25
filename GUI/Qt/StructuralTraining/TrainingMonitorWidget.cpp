#include "TrainingMonitorWidget.h"
#include <QSplitter>
#include "UiDensity.h"
#include <QTabBar>
#include <QTimer>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <map>

namespace NMSDK::structural::ui
{
namespace
{
class TrainingTabBar final : public QTabBar
{
protected:
    QSize tabSizeHint(int index) const override
    {
        auto hint=QTabBar::tabSizeHint(index);
        // Keep glyph bearings clear of the selected tab's style margins.
        hint.rwidth()+=qMax(10,fontMetrics().horizontalAdvance("M"));
        return hint;
    }
};
class TrainingTabs final : public QTabWidget
{
public:
    TrainingTabs(){setTabBar(new TrainingTabBar);}
};
QVBoxLayout* page(QTabWidget* t,const QString& title)
{
    auto* w=new QWidget;
    auto* l=new QVBoxLayout(w);
    l->setContentsMargins(5,6,5,4);
    t->addTab(w,title);
    return l;
}
QStringList ids(const std::vector<std::string>& labels)
{
    QStringList names;
    for(const auto& l:labels) names<<qs(l);
    return names;
}
}
void TrainingMonitorWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateNavigation();
}
void TrainingMonitorWidget::updateNavigation()
{
    auto* bar=tabs->tabBar();
    const bool narrow=width()<bar->sizeHint().width()+16;
    bar->setVisible(!narrow);
    navigation->setVisible(narrow);
    if(!narrow)return;
    QSignalBlocker guard(navigation);
    navigation->clear();
    for(int i=0;i<tabs->count();++i)
        if(tabs->isTabVisible(i) && tabs->isTabEnabled(i))navigation->addItem(tabs->tabText(i),i);
    navigation->setCurrentIndex(navigation->findData(tabs->currentIndex()));
    navigation->setToolTip(navigation->currentText());
}
TrainingMonitorWidget::TrainingMonitorWidget(QWidget* parent):QWidget(parent)
{
    networkMap=new ClassifierMap;
    networkMap->selected=[this](int index,int group){
        auto* parent=tree->topLevelItem(group);
        if(!parent) return;
        for(int j=0;j<parent->childCount();++j)
            if(parent->child(j)->data(0,Qt::UserRole).toInt()==index)
            {
                tree->setCurrentItem(parent->child(j));
                tabs->setCurrentIndex(1);
                if(structureSubTabs)structureSubTabs->setCurrentIndex(0);
                break;
            }
    };
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    tabs=new TrainingTabs;
    tabs->setObjectName("trainingTabs");
    tabs->setUsesScrollButtons(true);
    navigation=choice("trainingSection",{});
    navigation->setAccessibleName(trText("Раздел результатов","Results section"));
    layout->addWidget(navigation);
    layout->addWidget(tabs);
    connect(navigation,QOverload<int>::of(&QComboBox::activated),this,[this](int i){
        tabs->setCurrentIndex(navigation->itemData(i).toInt());
    });
    connect(tabs,&QTabWidget::currentChanged,this,[this]{updateNavigation();});
    auto* l=page(tabs,trText("Сигналы","Signals"));
    auto* top=new QGridLayout;
    signalsBox=choice("signalKind",{trText("Сомы и сумма","Somas and sum"),trText("Импульсы на входах","Input pulses"),
        trText("Дендриты","Dendrites"),trText("Сомы","Somas"),trText("Потенциал НПЗ и порог","LTZ potential and threshold"),
        trText("Выход нейрона","Neuron output"),trText("Классы • растр","Class raster"),
        trText("Прототипы • растр","Prototype raster"),trText("Потенциалы классов","Class potentials")});
    input=choice("inputSelector",{trText("Все входы","All inputs")});
    overlay=new QCheckBox(trText("Сравнить","Overlay"));
    overlay->setObjectName("overlayFirst");
    overlay->setToolTip(trText("Наложить первую итерацию","Overlay the first iteration"));
    detail=new QCheckBox(trText("Пики","Peaks"));
    detail->setChecked(true);
    detail->setToolTip(trText("Выделить положительные пики в устойчивом режиме. Маркеры показывают отсечённые минимумы.",
                             "Focus on positive peaks in stable mode. Markers show clipped minima."));
    connect(detail,&QCheckBox::toggled,this,[this]{draw();});
    scale=choice("axisRange",{trText("Y · Устойчиво","Y · Stable"),trText("Y · Показать всё","Y · Show all"),trText("Y · Зафиксировать","Y · Lock")});
    auto* legend=button("signalLegend",trText("Легенда","Legend"),trText("Каналы и выходы за границы. F2 на графике.","Channels and clipped values. Press F2 in a plot."));
    top->addWidget(scale,0,2);top->addWidget(legend,1,2);
    scale->setMinimumWidth(scale->fontMetrics().horizontalAdvance(scale->itemText(2))+45);
    top->addWidget(signalsBox,0,0);top->addWidget(detail,0,1);
    top->addWidget(input,1,0);top->addWidget(overlay,1,1);
    top->setColumnStretch(0,1);
    prototype=choice("tracePrototype",{});
    prototype->hide();
    l->addLayout(top);
    l->addWidget(prototype);
    auto* panes=new QSplitter(Qt::Vertical);
    wave=new TrainingPlot("waveform");
    panes->addWidget(wave);
    auto* bottom=new QWidget;
    auto* b=new QVBoxLayout(bottom);
    b->setContentsMargins(0,2,0,0);
    convergence=choice("progressMetric",{trText("Рассогласование и амплитуда","Peak errors"),
        trText("Длины дендритов","Dendrite lengths"),trText("Число синапсов","Synapse counts"),
        trText("Времена максимумов","Peak times"),trText("Амплитуды","Amplitudes")});
    progress=new TrainingPlot("convergence");
    progress->emptyText=trText("Нет завершённых итераций","No completed iterations");
    amplitude=new TrainingPlot("convergenceAmplitude");
    for(QWidget* plot:QList<QWidget*>{progress,amplitude,convergence})
        plot->setProperty("helpTopic","training-plots.html#errors");
    for(QWidget* item:QList<QWidget*>{detail,scale,legend})
        item->setProperty("helpTopic","training-plots.html#scale");
    wave->setProperty("helpTopic","training-plots.html#signal0");
    convergence->addItems({trText("Только Δt","Δt only"),trText("Только ΔU","ΔU only")});
    b->setSpacing(1);
    b->addWidget(convergence); b->addWidget(progress,1);b->addWidget(amplitude,1);
    connect(scale,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int i){
        detail->setEnabled(!i);
        for(auto* plot:{wave,progress,amplitude})plot->scaleMode(i);
    });
    connect(legend,&QPushButton::clicked,wave,&TrainingPlot::showLegend);
    panes->addWidget(bottom);
    panes->setSizes({260,190}); panes->setChildrenCollapsible(false);
    NMSDK::Gui::UiDensityController::rememberSplitter(panes,"TrainingSignals");
    l->addWidget(panes,1);
    stats=new QLabel;
    stats->setWordWrap(true);
    stats->setObjectName("runMetrics");
    l->addWidget(stats);

    l=page(tabs,trText("Структура","Structure"));
    l->setContentsMargins(2,3,2,2);
    structureSubTabs=new QTabWidget;
    structureSubTabs->setObjectName("structureViews");
    structureSubTabs->setDocumentMode(true);
    l->addWidget(structureSubTabs,1);
    auto* dendritePage=new QWidget;
    auto* dl=new QVBoxLayout(dendritePage);
    dl->setContentsMargins(3,4,3,2);
    auto* controls=new QHBoxLayout;
    expanded=new QCheckBox(trText("Все прототипы","Expand classes"));
    expanded->setChecked(true);
    auto* trainOne=button("trainPrototype",trText("Обучить выбранное","Train selected"));
    classSummary=new QLabel;
    classSummary->setWordWrap(true);
    controls->addWidget(expanded); controls->addWidget(trainOne);
    auto* cluster=new QWidget;
    auto* stack=new QVBoxLayout(cluster);
    stack->setContentsMargins(0,0,0,0);
    stack->addLayout(controls);
    tree=new QTreeWidget;
    tree->setObjectName("prototypeTree");
    tree->setHeaderLabels({trText("Класс и прототип","Class and prototype"),trText("Сегменты","Segments"),trText("Синапсы","Synapses")});
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->header()->setStretchLastSection(false);
    tree->setMinimumHeight(72);
    tree->setAlternatingRowColors(false);
    stack->addWidget(tree);
    stack->addWidget(classSummary);
    auto* graphPane=new QSplitter(Qt::Vertical);
    graphPane->addWidget(cluster);
    structure=new TrainingPlot("neuronStructure");
    graphPane->addWidget(scroller(structure));
    details=grid("inputStructure",{trText("Вход","Input"),"D","S","R, MΩ","C, nF",trText("R синапсов, МОм","Synapse R, MΩ"),
        trText("Веса","Weights"),trText("Целевой U","Target U")});
    details->verticalHeader()->hide();
    details->setSelectionBehavior(QAbstractItemView::SelectRows);
    graphPane->addWidget(details);
    graphPane->setSizes({185,188,140});
    NMSDK::Gui::UiDensityController::rememberSplitter(graphPane,"TrainingStructure");
    dl->addWidget(graphPane,1);
    structureSummary=new QLabel; structureSummary->setWordWrap(true);
    dl->addWidget(structureSummary);
    structureSubTabs->addTab(dendritePage,trText("Дендриты","Dendrites"));
    auto* topology=new QWidget;
    topology->setProperty("helpTopic","training-results.html#network");
    auto* mapLayout=new QVBoxLayout(topology);
    mapLayout->setContentsMargins(3,4,3,2);
    auto* mapLegend=new QLabel(trText("Нажми на прототип, чтобы открыть его структуру. Выбери выход, чтобы увидеть его тормозные связи. Цветом отмечен последний ответ.",
        "Select a prototype for its structure or an output for its inhibitory links. Filled nodes fired in the last response."));
    mapLegend->setWordWrap(true);
    mapLayout->addWidget(mapLegend);
    mapLayout->addWidget(scroller(networkMap),1);
    structureSubTabs->addTab(topology,trText("Карта сети","Network map"));
    structureSubTabs->setTabVisible(1,false);
    structureSubTabs->tabBar()->setVisible(false);
    connect(expanded,&QCheckBox::toggled,this,[this](bool on){if(on) tree->expandAll(); else tree->collapseAll();});
    connect(tree,&QTreeWidget::currentItemChanged,this,[this]{selectNode();});
    connect(trainOne,&QPushButton::clicked,this,[this]{
        auto* item=tree->currentItem();
        if(item && retrain) retrain(item->data(0,Qt::UserRole).toInt(),item->data(1,Qt::UserRole).toInt());
    });
    structure->selected=[this](int i){details->selectRow(i);};

    l=page(tabs,trText("Итерации","Iterations"));
    history=grid("trainingHistory",{trText("Время, с","Time, s"),trText("Действие","Action"),
        "D","S","Δt, ms","ΔU"});
    history->setSelectionBehavior(QAbstractItemView::SelectRows);
    l->addWidget(history);
    auto* note=new QLabel(trText("Двойной щелчок открывает сигналы итерации. Оранжевый цвет отмечает конечную пробу или откат.",
        "Double-click for waveforms. Orange marks a terminal probe or rollback."));
    note->setWordWrap(true); l->addWidget(note);
    connect(history,&QTableWidget::cellDoubleClicked,this,[this](int row,int){ showHistory(row);tabs->setCurrentIndex(0); });
    connect(history,&QTableWidget::currentCellChanged,this,[this](int r,int,int,int){showHistory(r);});

    l=page(tabs,trText("Распознавание","Recognition"));
    l->setContentsMargins(2,3,2,2);
    recognitionSubTabs=new QTabWidget;
    recognitionSubTabs->setObjectName("recognitionViews");
    recognitionSubTabs->setDocumentMode(true);
    l->addWidget(recognitionSubTabs,1);
    auto* respPage=new QWidget;
    auto* rl=new QVBoxLayout(respPage);
    rl->setContentsMargins(3,4,3,2);
    decision=choice("decisionRule",{trText("Все сработавшие классы","All active classes"),
        trText("Первый импульс","First spike"),trText("Больше импульсов","Most spikes"),
        trText("Максимум потенциала","Peak potential")});
    rl->addWidget(decision);
    auto* replyPane=new QSplitter(Qt::Vertical);
    responses=grid("recognitionRows",{"ID",trText("Класс","Class"),trText("Ответ","Response"),trText("Этап","Stage"),
        trText("Число импульсов","Spikes"),trText("Первый, мс","First, ms"),trText("Пики U","Peak U")});
    responses->setSelectionBehavior(QAbstractItemView::SelectRows);
    replyPane->addWidget(responses);
    confusion=grid("confusion"); replyPane->addWidget(confusion);
    replyPane->setSizes({270,155});
    NMSDK::Gui::UiDensityController::rememberSplitter(replyPane,"TrainingRecognition");
    rl->addWidget(replyPane,1);
    responseSummary=new QLabel;
    responseSummary->setWordWrap(true); rl->addWidget(responseSummary);
    recognitionSubTabs->addTab(respPage,trText("Ответы","Responses"));
    connect(responses,&QTableWidget::cellDoubleClicked,this,[this](int r,int) {
        if(responsePicked) responsePicked(r);
        tabs->setCurrentIndex(0);
    });
    for(auto* box:{signalsBox,input,prototype}) connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{draw();});
    connect(overlay,&QCheckBox::toggled,this,[this]{draw();});
    connect(convergence,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{plotProgress();});
}
void TrainingMonitorWidget::resetRanges()
{
    for(auto* plot:{wave,progress,amplitude})plot->resetRanges();
    window=0;processed=0;presenting=false;records.clear();
}
void TrainingMonitorWidget::status(const QString& text) { stats->setText(text); }
void TrainingMonitorWidget::showTrace(const std::vector<Sample>& trace,double v,
    const PatternResponse* inputRecord,const TrainingConfiguration* settings)
{
    inputDescriptions.clear();
    // Describe recorded conditions, never the current editor contents. A
    // profile estimate is distinct from observing the sampled generator.
    if(inputRecord && settings){
        for(double original:inputRecord->pattern.seconds){
            double effective=settings->compatibility==2?std::round(original*10000.)/10000.:original;
            inputDescriptions<<trText(" · задано %1 мс · по профилю %2 мс · с общей задержкой %3 мс",
                                       " · requested %1 ms · profile %2 ms · including offset %3 ms")
                .arg(num(1000*original,17),num(1000*effective,17),num(1000*(settings->delay+effective),17));
        }
    }
    samples=trace;
    threshold=v;
    if(!trace.empty() && input->count()!=int(trace.front().somas.size())+1)
    {
        QSignalBlocker block(input);
        input->clear(); input->addItem(trText("Все входы","All inputs"));
        for(int i=1;i<=int(trace.front().somas.size());++i)
            input->addItem(i==int(trace.front().somas.size())?trText("Калибровка","Calibration"):QString::number(i));
    }
    draw();
}
void TrainingMonitorWidget::draw()
{
    using Line=TrainingPlot::Line;
    std::vector<Line> lines;
    auto mode=signalsBox->currentIndex();
    const auto topic=QString("training-plots.html#signal%1").arg(mode);
    wave->setProperty("helpTopic",topic);signalsBox->setProperty("helpTopic",topic);
    const bool raster=mode==6 || mode==7;
    const bool potential=mode==0 || mode==2 || mode==3 || mode==4 || mode==8;
    const int selected=std::max(0,prototype->currentIndex());
    prototype->setVisible(!samples.empty() && !samples.front().details.empty() && mode<6);
    input->setVisible(mode<4);
    detail->setVisible(potential);
    int lanes=0;
    auto add=[&](const std::vector<Sample>& trace,bool dashed) {
        if(trace.empty()) return;
        auto& first=trace.front();
        const int stride=2+3*int(first.somas.size());
        const int base=selected*stride;
        const bool full=base+stride<=int(first.details.size());
        if(selected && !full && mode<6) return;
        auto series=[&](QString title,auto f) {
            Line line{title,{},dashed};
            using Extent=RDK::Plot::Extent;
            if(title=="Σ"){line.role=Extent::Aggregate;line.description=trText("Сумма потенциалов сом U","Sum of soma potentials U");}
            else if(title=="θ"){line.role=Extent::Guide;line.description=trText("Порог НПЗ","LTZ threshold");}
            else if(title=="LTZ")line.description=mode==5?trText("Выходной импульс нейрона","Neuron output pulse"):trText("Потенциал низкопороговой зоны","Low-threshold zone potential");
            else {
                const QStringList roles={trText("Сома","Soma"),trText("Вход","Input"),trText("Дендрит","Dendrite"),trText("Сома","Soma"),{},{},
                    trText("Класс","Class"),trText("Прототип","Prototype"),trText("Потенциал класса","Class potential")};
                line.description=roles.value(mode)+" "+title;
                if(mode<4 && title.toInt()==int(first.somas.size()))line.description+=trText(" · калибровочный вход"," · calibration input");
            }
            if(full && mode<6)line.description+=" · "+prototype->currentText().section("   ",0,0);
            line.points.reserve(int(trace.size()));
            for(const auto& frame:trace) line.points<<QPointF(1000*(frame.time-first.time),f(frame));
            if(title=="θ" && !line.points.isEmpty())line.description+=" = "+num(line.points.first().y(),17);
            if(mode==1){
                if(!dashed)line.description+=inputDescriptions.value(title.toInt()-1);
                auto it=std::find_if(line.points.cbegin(),line.points.cend(),[](QPointF pt){return pt.y()>1e-5;});
                if(it!=line.points.cend())line.description+=trText(" · первый активный отсчёт от начала записи "," · first active sample from record start ")+num(it->x(),12)+trText(" мс"," ms");
                else line.description+=trText(" · активных отсчётов нет"," · no active samples");
            }
            lines.push_back(std::move(line));
        };
        if(mode==0 || mode==4)
        {
            if(mode==0) series("Σ",[&](const auto& f){return full?f.details.at(base+1):f.sum;});
            if(!first.potentials.empty() || full){
                series("LTZ",[&](const auto& f){return full?f.details.at(base):f.potentials.front();});
                const double th=dashed?historyThreshold:threshold;
                if(th>0 && std::isfinite(th))
                    series("θ",[&](const auto&){return th;});
                else lines.back().description+=trText(" · порог не записан"," · threshold unavailable");
            }
        }
        if(mode==5) series("LTZ",[&](const auto& f){return full?f.prototypes.at(selected):f.output;});
        if(mode==5 || mode==4) return;
        auto field=mode==1?&Sample::sources:mode==2?&Sample::dendrites:mode==6?&Sample::classes:
            mode==7?&Sample::prototypes:mode==8?&Sample::potentials:&Sample::somas;
        if(raster)lanes=std::max(lanes,int((first.*field).size()));
        for(int i=0;i<int((first.*field).size());++i)
        {
            if(mode<6 && input->currentIndex() && input->currentIndex()!=i+1) continue;
            series(QString::number(i+1),[&](const auto& f) {
                auto v=full && mode<4 ? f.details.at(base+2+3*i+(mode==1?2:mode==2?1:0)) : (f.*field).at(i);
                return raster ? i+(v>1e-5?.8:0.) : v;
            });
        }
    };
    add(samples,false);
    wave->emptyText=samples.empty()?trText("Нет записи. Выбери итерацию или запусти расчёт.","No recording. Select an iteration or start a run."):
        trText("В этой записи нет выбранного сигнала.","The selected signal is missing from this recording.");
    if(!lines.empty() && overlay->isChecked() && !records.empty()) add(records.front().trace,true);
    if(potential && detail->isChecked())
    {
        // Preserve the full bipolar trace. Only change the displayed axis range.
        wave->focusPositive=true;
    }
    else wave->focusPositive=false;
    wave->showLines(std::move(lines),trText("мс","ms"),potential?QStringLiteral("U"):raster?
        trText("Канал","Channel"):trText("Импульсы","Spikes"),
        QString(potential?"analog":"digital")+QString("/%1/%2/%3/%4/%5").arg(mode).arg(selected).arg(input->currentIndex()).arg(overlay->isChecked()).arg(lanes),window,lanes,presenting);
}
void TrainingMonitorWidget::showResult(const ExperimentResult& data,const std::vector<Sample>* live)
{
    historyThreshold=data.config.trainingThreshold;
    presenting=false;
    window=live && !live->empty()?0:int(data.history.size());
    if(data.history.empty() || records.size()>data.history.size() ||
       (!records.empty() && records.front().structure.lengths!=data.history.front().structure.lengths))
        {records.clear();processed=0;}
    if(data.complete || !live) records=data.history;
    else for(auto i=records.size();i<data.history.size();++i) records.push_back(data.history[i]);
    QSignalBlocker block(history);
    history->setRowCount(int(records.size()));
    for(int i=0;i<int(records.size());++i)
    {
        const auto& r=records[i];
        cell(history,i,0,num(r.time));
        QString action;
        if(!i) action=trText("Начало","Start");
        if(r.probe) action+=trText("Проба ","Probe ");
        if(r.rollback) action+=trText("Откат ","Rollback ");
        if(r.effective) action+=trText("Изменение","Change");
        if(action.isEmpty()) action=trText("Проверка","Check");
        cell(history,i,1,action);
        if(r.probe || r.rollback) history->item(i,1)->setForeground(TrainingPlot::color(1));
        cell(history,i,2,numbers(r.structure.lengths)); cell(history,i,3,numbers(r.structure.synapses));
        cell(history,i,4,num(1000*r.maxTimeError())); cell(history,i,5,num(r.maxAmplitudeError()));
    }
    if(!records.empty()) history->resizeColumnsToContents();
    // Update hysteresis exactly once for each completed presentation, even
    // when the live trace already contains the next partial presentation.
    if(live && !records.empty() && processed<int(records.size())){
        for(int i=processed;i<int(records.size());++i){
            window=i+1;showTrace(records[i].trace,historyThreshold);
        }
        processed=int(records.size());window=0;
    }
    plotProgress();
    if(live && !live->empty()) showTrace(*live,data.config.trainingThreshold);
    else if(!records.empty()) showHistory(int(records.size()-1));
    else showTrace({},0);
}
void TrainingMonitorWidget::showHistory(int i)
{
    if(i<0 || i>=int(records.size())) return;
    presenting=false;
    window=i+1;
    showTrace(records[i].trace,historyThreshold);
    showGraph(records[i].structure,records[std::max(0,i-1)].structure);
    const auto& r=records[i];
    status(trText("Итерация %1   •   Δt %2 мс   •   ΔU %3","Iteration %1   •   Δt %2 ms   •   ΔU %3")
        .arg(i+1).arg(num(r.maxTimeError()*1000)).arg(num(r.maxAmplitudeError())));
}
void TrainingMonitorWidget::plotProgress()
{
    const int choiceIndex=convergence->currentIndex();
    int kind=choiceIndex>=5?0:choiceIndex;
    amplitude->setVisible(choiceIndex==0);
    progress->setMinimumHeight(choiceIndex?100:68);
    amplitude->setMinimumHeight(68);
    std::vector<TrainingPlot::Line> lines;
    if(!records.empty())
    {
        int n=kind?int(records.front().peaks.size()):2;
        for(int i=0;i<n;++i)
        {
            TrainingPlot::Line line{kind?QString::number(i+1):i?QStringLiteral("ΔU"):trText("Δt, мс","Δt, ms"),{}};
            line.description=kind?convergence->currentText()+trText(" · вход "," · input ")+line.name:
                i?trText("Максимум |амплитуда − цель|","Maximum |amplitude − target|"):
                  trText("Максимум |время пика − время пика калибровочного входа|","Maximum absolute peak time offset from the calibration input");
            int j=0;
            for(const auto& r:records)
            {
                double y=0;
                switch(kind)
                {
                case 0:y=i?r.maxAmplitudeError():1000*r.maxTimeError();break;
                case 1:y=r.structure.lengths.at(i);break;
                case 2:y=r.structure.synapses.at(i);break;
                case 3:y=1000*(r.times.at(i)-(r.trace.empty()?0:r.trace.front().time));break;
                case 4:y=r.peaks.at(i);break;
                }
                line.points<<QPointF(++j,y);
            }
            lines.push_back(std::move(line));
        }
    }
    const int n=int(records.size());
    const QString key=QString::number(choiceIndex);
    if(!kind && lines.size()==2){
        if(choiceIndex==0)amplitude->showLines({std::move(lines[1])},"№",QStringLiteral("U"),key,n);
        if(choiceIndex==6)lines.erase(lines.begin());
        else lines.pop_back();
    }else if(!kind)amplitude->showLines({},"№",QStringLiteral("U"));
    progress->showLines(std::move(lines),"№",QStringList{choiceIndex==6?QStringLiteral("U"):trText("мс","ms"),"D","S",trText("мс","ms"),QStringLiteral("U")}[kind],key,n);
}

void TrainingMonitorWidget::showGraph(const NeuronStructureSnapshot& graph,const NeuronStructureSnapshot& prior)
{
    structure->showStructure(graph,prior);
    details->setRowCount(int(graph.lengths.size()));
    for(int i=0;i<details->rowCount();++i)
    {
        cell(details,i,0,QString::number(i+1));
        cell(details,i,1,QString::number(graph.lengths[i]));
        cell(details,i,2,QString::number(graph.synapses[i]));
        for(int j=0;j<4;++j)
        {
            auto& data=j<2 ?graph.membrane.at(i):graph.transmission.at(i);
            QStringList values;
            double scale=j==1?1e9:j==3?1.:1e-6;
            for(int k=j%2;k<int(data.size());k+=2) values<<num(data[k]*scale);
            QStringList grouped;
            for(int k=0;k<values.size();){
                int m=k+1;
                while(m<values.size() && values[m]==values[k])++m;
                const int run=m-k;
                grouped<<(run>1?values[k]+" × "+QString::number(run):values[k]);
                k=m;
            }
            const auto text=grouped.join(", ");
            cell(details,i,j+3,text);
            details->item(i,j+3)->setToolTip(values.join("  "));
        }
        cell(details,i,7,num(graph.target.at(i)));
    }
    details->resizeColumnsToContents();
    structureSummary->setText("D   "+numbers(graph.lengths)+"     •     S   "+numbers(graph.synapses));
}
void TrainingMonitorWidget::selectNode()
{
    auto* item=tree->currentItem();
    if(!item) return;
    int index=item->data(0,Qt::UserRole).toInt();
    if(index<0 && item->childCount()) index=item->child(0)->data(0,Qt::UserRole).toInt();
    if(index>=0 && index<int(graphs.size()))
    {
        showGraph(graphs[index],{});
        prototype->setCurrentIndex(index);
    }
}
void TrainingMonitorWidget::showNetwork(const SessionView& view,const ExperimentResult* result)
{
    QSignalBlocker block(tree);
    graphs=view.structures;
    tree->clear();
    const bool multi=view.kind==ModelKind::Multiclass;
    const bool network=multi || view.kind==ModelKind::Spike || view.kind==ModelKind::PCA;
    tree->parentWidget()->setVisible(network);
    tree->parentWidget()->findChild<QPushButton*>("trainPrototype")->setVisible(multi);
    if(structureSubTabs){
        structureSubTabs->setTabVisible(1,network);
        structureSubTabs->tabBar()->setVisible(network);
        if(!network)structureSubTabs->setCurrentIndex(0);
    }
    if(graphs.empty()) return;
    showGraph(graphs[0],result?result->initial:NeuronStructureSnapshot{});
    if(!network) return;
    auto* top=static_cast<QTreeWidgetItem*>(nullptr);
    std::string last;
    int group=-1;
    for(int i=0;i<int(graphs.size());++i)
    {
        const auto& row=view.dataset.rows.at(i);
        if(!top || last!=row.label)
        {
            last=row.label; ++group;
            auto id=result && group<int(result->labels.size()) ? qs(result->labels[group]) : qs(last);
            top=new QTreeWidgetItem(tree,{trText("Класс ","Class ")+id+
                (multi?trText("  →  ИЛИ ","  →  OR ")+QString::number(group+1):"")});
            top->setData(0,Qt::UserRole,-1);top->setData(1,Qt::UserRole,group);
        }
        auto id=result && i<int(result->prototypeIds.size()) ? qs(result->prototypeIds[i]) : qs(row.id);
        auto* child=new QTreeWidgetItem(top,{"#"+id,numbers(graphs[i].lengths),numbers(graphs[i].synapses)});
        child->setData(0,Qt::UserRole,i); child->setData(1,Qt::UserRole,group);
        top->setText(1,QString::number(top->childCount())+trText(" прот."," proto."));
    }
    QStringList classes,items;
    std::vector<int> counts;
    for(int i=0;i<tree->topLevelItemCount();++i)
    {
        auto* item=tree->topLevelItem(i);
        classes<<(result && i<int(result->labels.size()) ? qs(result->labels[i]) : QString::number(i+1));
        counts.push_back(item->childCount());
        for(int j=0;j<item->childCount();++j) items<<item->child(j)->text(0);
    }
    networkMap->setNetwork(classes,items,counts,multi,multi?view.inhibitoryLinks:int(view.config.lateral));
    QSignalBlocker blockSelection(prototype);
    int prior=prototype->currentIndex();
    prototype->clear();
    for(auto& id:items)
        prototype->addItem(trText("Сигналы прототипа ","Prototype signals ")+id+
            trText("   •   история итераций по первому прототипу","   •   iteration history for the first prototype"));
    prototype->setCurrentIndex(std::clamp(prior,0,std::max(0,prototype->count()-1)));
    if(expanded->isChecked()) tree->expandAll();
    tree->resizeColumnToContents(0);
    tree->setCurrentItem(tree->topLevelItem(0));
    classSummary->setText(trText("%1 классов   •   %2 прототипов   •   торможение %3",
                                 "%1 classes   •   %2 prototypes   •   inhibition %3")
        .arg(group+1).arg(graphs.size()).arg(view.config.lateral?trText("вкл.","on"):trText("выкл.","off"))+
        (multi ? trText("   •   связи +%1 / −%2","   •   links +%1 / −%2").arg(view.excitatoryLinks).arg(view.inhibitoryLinks) : ""));
}
void TrainingMonitorWidget::showResponses(const ExperimentResult& data)
{
    if(!data.responses.empty()) networkMap->showResponse(data.responses.back());
    auto classes=ids(data.labels);
    const bool single=data.prototypeIds.size()<=1 && classes.size()<=1;
    if(single) classes=QStringList{trText("Цель","Target"),trText("Фон","Distractor")};
    const int n=classes.size();
    QStringList header=classes;
    if(!single) header<<trText("Тишина","Silent")<<trText("Несколько","Multiple");
    QStringList actual=classes;
    if(!single) actual<<trText("Фон","Distractor");
    confusion->setRowCount(actual.size());confusion->setColumnCount(header.size());
    confusion->setHorizontalHeaderLabels(header);confusion->setVerticalHeaderLabels(actual);
    std::vector<std::vector<int>> counts(actual.size(),std::vector<int>(header.size()));
    int correct=0,total=0,silent=0,ambiguous=0;
    std::map<std::string,int> latest;
    for(int k=0;k<int(data.responses.size());++k)
    {
        const auto& row=data.responses[k];
        if(row.pattern.split==Split::Test) latest[row.pattern.id]=k;
    }
    responses->setRowCount(int(data.responses.size()));
    for(int i=0;i<int(data.responses.size());++i)
    {
        const auto& row=data.responses[i];
        auto winners=row.decision(single?Rule::Native:Rule(decision->currentIndex()));
        auto target=single?int(row.pattern.role==Role::Distractor ||
            (!data.labels.empty() && row.pattern.label!=data.labels[0])):classes.indexOf(qs(row.pattern.label));
        if(!single && (row.pattern.role==Role::Distractor || target<0)) target=n;
        int predicted=single ? int(winners.empty()) : winners.empty()?n:winners.size()>1?n+1:winners.front();
        if(predicted>=header.size()) continue;
        cell(responses,i,0,qs(row.pattern.id));cell(responses,i,1,qs(row.pattern.label));
        cell(responses,i,2,header[predicted]);
        cell(responses,i,3,stageName(row.stage));
        QStringList countsText,times,peaks;
        for(auto& output:row.outputs)
        {
            countsText<<QString::number(output.rises.size());
            times<<(output.rises.empty()?"—":num(output.rises.front()*1000));
            peaks<<num(output.peak);
        }
        cell(responses,i,4,countsText.join(" / "));cell(responses,i,5,times.join(" / "));
        cell(responses,i,6,peaks.join(" / "));
        if(row.pattern.split!=Split::Test || latest[row.pattern.id]!=i || target<0) continue;
        ++counts[target][predicted];
        ++total; correct+=predicted==target; silent+=winners.empty();ambiguous+=winners.size()>1;
        responses->item(i,2)->setForeground(TrainingPlot::color(target==predicted?0:1));
    }
    for(int i=0;i<actual.size();++i) for(int j=0;j<header.size();++j)
    {
        cell(confusion,i,j,QString::number(counts[i][j]));
        if(counts[i][j]) confusion->item(i,j)->setForeground(TrainingPlot::color(i==j?0:1));
    }
    confusion->resizeColumnsToContents();
    responses->resizeColumnsToContents();
    decision->setVisible(!single);
    confusion->setVisible(total>0);
    // Showing the confusion matrix changes the viewport height on the next layout pass.
    QTimer::singleShot(0,responses,&QTableWidget::scrollToBottom);
    if(!total)
    {
        if(data.responses.size()>=3 && data.responses.front().stage=="before" &&
           data.responses[1].stage=="prior" && !data.responses[0].outputs.empty() && !data.responses[1].outputs.empty())
        {
            auto& first=data.responses[0].outputs.front();
            auto& after=data.responses[1].outputs.front();
            QString status=first.rises.empty()?trText("До дообучения ответ отсутствовал","Silent before continuation"):
                after.rises.empty()?trText("Первый ответ утрачен","First response lost"):
                trText("Первый ответ сохранён","First response retained");
            responseSummary->setText(status+trText("   •   Изменение пика U на %1","   •   Change in peak U %1").arg(num(after.peak-first.peak)));
        }
        else responseSummary->setText(trText("Двойной щелчок по строке открывает сигналы. Матрица ошибок появится после проверки тестовых строк.",
                "Double-click for signals. Evaluate test examples to populate the confusion matrix."));
        return;
    }
    responseSummary->setText(trText("Только тест • верно %1 из %2   /   тишина %3   /   несколько %4",
        "Test only • correct %1 of %2   /   silent %3   /   multiple %4").arg(correct).arg(total).arg(silent).arg(ambiguous));
}
}
