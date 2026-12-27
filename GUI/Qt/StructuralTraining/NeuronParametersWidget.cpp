#include "NeuronParametersWidget.h"
#include <QGroupBox>
#include <QDoubleValidator>
#include <cmath>
#include <QStandardItemModel>

namespace NMSDK::structural::ui
{
NeuronParametersWidget::NeuronParametersWidget(QWidget* parent):QWidget(parent)
{
    setObjectName("neuronParameters");
    auto* layout=new QVBoxLayout(this);
    auto group=[&](QString title){
        auto* box=new QGroupBox(title);
        layout->addWidget(box);
        auto* form=new QFormLayout(box);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        return form;
    };
    auto field=[&](QFormLayout* form,QString key,QString title) {
        auto* edit=new QLineEdit;
        edit->setObjectName(key);
        edit->setProperty("helpTopic","training-parameters.html#"+key);
        edit->setToolTip(title+" · "+key+trText("\nF1 — назначение и условия применения","\nF1 — meaning and constraints"));
        edit->setMinimumWidth(94);
        edit->setMaximumWidth(360);
        fields.insert(key,edit);
        form->addRow(title,edit);
    };
    auto* form=group(trText("Сеть","Network"));
    classifierBox=form->parentWidget();
    backend=choice("NeuronTrainerClassName",{"NNeuronLearner","NNeuronTrainer"});
    form->addRow(trText("Обучение прототипов","Prototype training"),backend);
    lateral=new QCheckBox(trText("Латеральное торможение","Lateral inhibition"));
    lateral->setObjectName("UseLateralInhibition");
    form->addRow(lateral);
    field(form,"OrThreshold",trText("Порог ИЛИ","OR threshold"));

    form=group(trText("Начальная структура","Initial structure"));
    start=choice("initialStructure",{trText("Единичная","Unit"),trText("Задать вручную","Manual"),
        trText("Начальное приближение","Analytical preset"),trText("Текущая структура","Existing graph")});
    start->setProperty("helpTopic","training-parameters.html#initialStructure");
    auto startHint=[this](int index){
        const QStringList hints{
            trText("Единичные ветви для обучения с нуля.","Unit branches for training from scratch."),
            trText("Задай число сегментов и синапсов для каждого входа.","Enter segment and synapse counts for each input."),
            trText("Рассчитать начальную структуру по задержкам паттерна.","Estimate the initial structure from the pattern delays."),
            trText("Сохранить параметры уже настроенных сегментов и синапсов.","Keep the configured segments and synapses.")};
        for(int i=0;i<hints.size();++i)start->setItemData(i,hints[i],Qt::ToolTipRole);
        start->setToolTip(hints.value(index));
    };
    connect(start,&QComboBox::currentTextChanged,this,[this,startHint]{startHint(start->currentIndex());});
    startHint(start->currentIndex());
    form->addRow(trText("Начать с","Start from"),start);
    compatibilityBox=new QWidget;
    auto* profileLayout=new QVBoxLayout(compatibilityBox);
    profileLayout->setContentsMargins(0,0,0,0);
    compatibility=choice("HistoricalCompatibility",{trText("Современный","Current"),
        trText("Сомы первыми","Somas first"),trText("Реконструкция 2022","2022 reconstruction")});
    compatibility->setProperty("helpTopic","training-parameters.html#HistoricalCompatibility");
    compatibility->setAccessibleName(trText("Режим расчёта Learner","Learner computation mode"));
    auto* explanation=new QLabel;
    explanation->setWordWrap(true);
    auto describe=[=](int mode){
        const auto text=mode==0?trText("От входов к соме. Исходная точность задержек.",
            "Inputs to soma. Original delay precision."):
            mode==1?trText("Сначала сомы, затем ветви от сомы к входу. Без округления.",
            "Somas first, then branches towards the inputs. No rounding."):
            trText("Сомы первыми. Задержки округляются до 0,1 мс. Число тактов в периоде округляется вниз.",
                   "Somas first. Delays rounded to 0.1 ms. Whole steps per presentation, rounded down.");
        explanation->setText(text);
        compatibility->setProperty("profileHint",text);
        compatibility->setToolTip(text);
    };
    connect(compatibility,qOverload<int>(&QComboBox::currentIndexChanged),this,describe);
    describe(0);
    profileLayout->addWidget(new QLabel(trText("Порядок расчёта и точность","Computation order and precision")));
    profileLayout->addWidget(compatibility);
    profileLayout->addWidget(explanation);
    refinedLock=new QCheckBox(trText("Уточнённая фиксация синапсов","Refined synapse locking"));
    refinedLock->setObjectName("RefinedSynapseLock");
    refinedLock->setToolTip(trText("Сравнивать измерения только при одинаковой длине дендрита.",
        "Compare measurements only at the same dendrite length."));
    discreteStart=new QCheckBox(trText("Дискретный расчёт начальной структуры","Discrete initial structure"));
    discreteStart->setObjectName("UseDiscreteStart");
    discreteHint=new QLabel;
    discreteHint->setObjectName("discreteStartHint");
    discreteHint->setWordWrap(true);
    profileLayout->addWidget(refinedLock);
    profileLayout->addWidget(discreteStart);
    profileLayout->addWidget(discreteHint);
    connect(discreteStart,&QCheckBox::toggled,this,[this]{updateDiscreteHint();});
    updateDiscreteHint();
    form->addRow(compatibilityBox);
    field(form,"MaxDendriteLength",trText("Максимум сегментов","Segment limit"));

    manualBox=new QWidget;
    auto* m=new QVBoxLayout(manualBox);
    m->setContentsMargins(0,0,0,0);
    manual=grid("manualStructure",{trText("Сегменты","Segments"),trText("Синапсы","Synapses")});
    manual->setMinimumHeight(155); m->addWidget(manual); form->addRow(manualBox);
    form=group(trText("Trainer • режим 6","Trainer • mode 6"));
    trainerBox=form->parentWidget();
    normalization=choice("AmplitudeNormalizationMode",{trText("Историческая","Legacy"),
        trText("Ближайшая амплитуда","Nearest"),trText("Не выше цели","Not above target")});
    form->addRow(trText("Нормализация","Normalization"),normalization);
    field(form,"AmplitudeNormalizationTolerance",trText("Допуск ΔU","Tolerance ΔU"));
    field(form,"MaxNormalizationSynapses",trText("Лимит синапсов • 0 без лимита","Synapse cap • 0 unlimited"));

    form=group(trText("Время и пороги","Timing and thresholds"));
    field(form,"TimeStep",trText("Шаг канала, мс","Channel step, ms"));
    field(form,"SpikesFrequency",trText("Предъявления, Гц","Presentation rate, Hz"));
    field(form,"Delay",trText("Начало, мс","Start delay, ms"));
    field(form,"Limit",trText("Лимит обучения, с","Training limit, s"));
    field(form,"Window",trText("Окно проверки, мс","Test window, ms"));
    field(form,"TrainingLTZThreshold",trText("Порог обучения","Training threshold"));
    field(form,"FixedLTZThreshold",trText("Рабочий порог","Recognition threshold"));

    form=group(trText("Генератор, синапсы и мембрана","Generator, synapses and membrane"));
    field(form,"PulseLength",trText("Импульс, мс","Pulse length, ms"));
    field(form,"Amplitude",trText("Амплитуда импульса","Pulse amplitude"));
    field(form,"Resistance",trText("Первый синапс, МОм","First synapse, MΩ"));
    equal=new QCheckBox(trText("Одинаковые синапсы","Equal synapses"));
    equal->setObjectName("equalSynapses"); form->addRow(equal);
    field(form,"SynapseResistanceStep",trText("Добавляемые синапсы, МОм","Added synapses, MΩ"));
    field(form,"Weight",trText("Вес синапса","Synaptic weight"));
    field(form,"MembraneResistance",trText("Мембрана, МОм","Membrane, MΩ"));
    field(form,"Capacity",trText("Ёмкость, нФ","Capacitance, nF"));
    auto* hint=new QLabel(trText("Начальное приближение рассчитывает параметры сегментов самостоятельно. Текущая структура сохраняет настроенные сегменты и синапсы.",
        "The analytical preset computes segment parameters. Existing graphs retain the configured segments and synapses."));
    hint->setWordWrap(true);
    form->addRow(hint);
    layout->addStretch();
    connect(fields["TimeStep"],&QLineEdit::editingFinished,this,[this]{
        bool ok=false;
        auto t=fields["TimeStep"]->text().replace(',','.').toDouble(&ok);
        if(ok && t>0 && stepChanged) stepChanged(t*.001);
    });
    connect(start,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{visibility();});
    connect(backend,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{visibility();});
    connect(equal,&QCheckBox::toggled,this,[this]{visibility();});
}
void NeuronParametersWidget::setReadOnly(bool ro)
{
    readOnly=ro;
    visibility();
}
void NeuronParametersWidget::setProtocol(const QString& name)
{
    if(protocol==name)return;
    protocol=name;
    updateDiscreteHint();
}
void NeuronParametersWidget::updateDiscreteHint()
{
    const bool mixed=protocol=="compare";
    const bool analytical=mixed || protocol=="preset" || start->currentIndex()==int(Initial::Analytical);
    discreteHint->setVisible(discreteStart->isChecked() && analytical);
    discreteHint->setText(mixed?
        trText("На этапах B и C действует начальное приближение. Дискретный расчёт выполняется только на этапе A.",
               "Stages B and C use the analytical preset. Only stage A uses discrete initialization."):
        trText("Начальное приближение имеет приоритет. Дискретный расчёт будет пропущен.",
               "Analytical preset takes priority. Discrete initialization will be skipped."));
}
void NeuronParametersWidget::visibility()
{
    const bool classifier=kind==ModelKind::Multiclass || kind==ModelKind::Spike || kind==ModelKind::PCA;
    const bool trainer=kind==ModelKind::Trainer || (classifier && backend->currentIndex()==1);
    classifierBox->setVisible(classifier);
    compatibilityBox->setVisible(kind==ModelKind::Learner);
    fields["OrThreshold"]->setEnabled(!readOnly && kind==ModelKind::Multiclass);
    trainerBox->setVisible(trainer);
    auto* model=qobject_cast<QStandardItemModel*>(start->model());
    if(model)
    {
        model->item(1)->setEnabled(kind==ModelKind::Learner);
        model->item(2)->setEnabled(!trainer);
        model->item(3)->setEnabled(!classifier && !(kind==ModelKind::Trainer && !modelTraining));
        if(!model->item(start->currentIndex())->isEnabled()) start->setCurrentIndex(0);
    }
    const auto init=Initial(start->currentIndex());
    manualBox->setVisible(init==Initial::Manual);
    const bool tunable=init==Initial::Manual || init==Initial::Unit;
    for(auto it=fields.begin();it!=fields.end();++it){
        it.value()->setReadOnly(readOnly);
        if(it.key()=="OrThreshold")continue;
        if(it.key()=="Resistance"||it.key()=="MembraneResistance"||it.key()=="Capacity")it.value()->setEnabled(!readOnly && tunable);
        else if(it.key()=="SynapseResistanceStep")it.value()->setEnabled(!readOnly && (!equal->isChecked() || !tunable));
        else if(it.key()=="Weight")it.value()->setEnabled(!readOnly && init!=Initial::Existing);
        else it.value()->setEnabled(!readOnly);
    }
    start->setEnabled(!readOnly);
    compatibility->setEnabled(!readOnly);
    refinedLock->setEnabled(!readOnly);
    discreteStart->setEnabled(!readOnly);
    updateDiscreteHint();
    backend->setEnabled(!readOnly);
    lateral->setEnabled(!readOnly);
    normalization->setEnabled(!readOnly);
    equal->setEnabled(!readOnly && tunable);
    manual->setEditTriggers(readOnly?QAbstractItemView::NoEditTriggers:
        (QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed|QAbstractItemView::AnyKeyPressed));
}
void NeuronParametersWidget::resizeInputs(int n)
{
    int old=manual->rowCount();
    manual->setRowCount(n);
    for(int i=old;i<n;++i) for(int j=0;j<2;++j) cell(manual,i,j,"1",true);
}
void NeuronParametersWidget::load(const SessionView& v)
{
    kind=v.kind;
    modelTraining=v.training;
    const auto& c=v.config;
    compatibility->setCurrentIndex(c.compatibility);
    refinedLock->setChecked(c.refinedSynapseLock.value_or(false));
    discreteStart->setChecked(c.discreteStart.value_or(false));
    auto set=[&](QString key,double value){ fields[key]->setText(num(value,15)); };
    set("TimeStep",c.step*1000); set("Delay",c.delay*1000); set("SpikesFrequency",c.frequency);
    set("TrainingLTZThreshold",c.trainingThreshold); set("FixedLTZThreshold",c.threshold);
    set("OrThreshold",c.outputThreshold); set("Limit",c.limit); set("Window",std::min(600.,1000./c.frequency));
    set("MaxDendriteLength",c.maxLength); set("PulseLength",c.pulseLength*1000); set("Amplitude",c.amplitude);
    set("Resistance",c.resistance/1e6); set("SynapseResistanceStep",c.addedResistance/1e6);
    set("Weight",c.weight); set("MembraneResistance",c.membraneResistance/1e6); set("Capacity",c.capacitance*1e9);
    set("AmplitudeNormalizationTolerance",c.tolerance); set("MaxNormalizationSynapses",c.maxSynapses);
    equal->setChecked(c.resistance==c.addedResistance);
    lateral->setChecked(c.lateral); normalization->setCurrentIndex(c.normalization);
    backend->setCurrentIndex(c.learner?0:1);
    if(!v.structures.empty())
    {
        auto& s=v.structures.front();
        resizeInputs(int(s.lengths.size()));
        for(int i=0;i<manual->rowCount();++i)
        {
            cell(manual,i,0,QString::number(s.lengths[i]),true);
            cell(manual,i,1,QString::number(s.synapses[i]),true);
        }
        const bool custom=std::any_of(s.lengths.begin(),s.lengths.end(),[](int v){return v!=1;}) ||
            std::any_of(s.synapses.begin(),s.synapses.end(),[](int v){return v!=1;});
        const bool canResume=kind!=ModelKind::Trainer || v.training;
        start->setCurrentIndex((canResume && (!v.training || (custom && !c.preset)))?3:c.preset?2:0);
    }
    visibility();
}
double NeuronParametersWidget::read(const QString& key) const { return number(fields[key]->text()); }
double NeuronParametersWidget::limit() const { return read("Limit"); }
double NeuronParametersWidget::window() const { return .001*read("Window"); }
double NeuronParametersWidget::threshold() const { return read("FixedLTZThreshold"); }
void NeuronParametersWidget::outputThreshold(double v) {fields["OrThreshold"]->setText(num(v,17));}
double NeuronParametersWidget::outputThreshold() const { return read("OrThreshold"); }
void NeuronParametersWidget::threshold(double v) {fields["FixedLTZThreshold"]->setText(num(v,17));}
TrainingRequest NeuronParametersWidget::request() const
{
    TrainingRequest r;
    auto& c=r.config;
    auto integer=[&](QString key){
        double n=read(key);
        require(n>=0 && n<=2147483647 && n==std::floor(n),key);
        return int(n);
    };
    r.initial=Initial(start->currentIndex());
    c.preset=r.initial==Initial::Analytical;
    c.compatibility=kind==ModelKind::Learner ? compatibility->currentIndex() : 0;
    if(kind==ModelKind::Learner){
        c.refinedSynapseLock=refinedLock->isChecked();
        c.discreteStart=discreteStart->isChecked();
    }
    c.learner=kind==ModelKind::Learner || (kind!=ModelKind::Trainer && backend->currentIndex()==0);
    c.lateral=lateral->isChecked(); c.normalization=normalization->currentIndex();
    c.step=.001*read("TimeStep"); c.frequency=read("SpikesFrequency"); c.delay=.001*read("Delay");
    c.threshold=threshold(); c.outputThreshold=outputThreshold(); c.trainingThreshold=read("TrainingLTZThreshold");
    c.limit=limit(); c.maxLength=integer("MaxDendriteLength");
    c.pulseLength=.001*read("PulseLength"); c.amplitude=read("Amplitude");
    c.resistance=read("Resistance")*1e6;
    c.addedResistance=equal->isEnabled() && equal->isChecked()?c.resistance:read("SynapseResistanceStep")*1e6;
    c.weight=read("Weight"); c.membraneResistance=read("MembraneResistance")*1e6; c.capacitance=read("Capacity")*1e-9;
    c.tolerance=read("AmplitudeNormalizationTolerance"); c.maxSynapses=integer("MaxNormalizationSynapses");
    if (r.initial==Initial::Manual)
        for(int i=0;i<manual->rowCount();++i)
        {
            auto* dl=manual->item(i,0);auto* ds=manual->item(i,1);
            bool okD=false,okS=false;
            const int d=dl?dl->text().trimmed().toInt(&okD):0;
            const int s=ds?ds->text().trimmed().toInt(&okS):0;
            require(okD && okS && d>0 && s>0,
                trText("Задай целые положительные D и S для входа %1","Enter positive integer D and S for input %1").arg(i+1));
            r.lengths.push_back(d);
            r.synapses.push_back(s);
        }
    return r;
}
}
