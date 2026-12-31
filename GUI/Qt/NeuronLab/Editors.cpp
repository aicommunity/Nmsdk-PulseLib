#include "NeuronLabWorkspace.h"
#include "UContextHelp.h"
#include "../../../Core/NNeuronOde.h"
#include "../../../../../Rdk/Deploy/Include/rdk_cpp_init.h"

namespace NMSDK::lab {
namespace {
// Read defaults from each registered prototype. The XML may only contain
// overrides, and different registrations of the same type have distinct defaults.
void expandArticle(Project& p){
    for(const auto& path:paths(p.model)){
        const auto key=node(p.model,path).attribute("Class");
        if(!isArticleProfile(key))continue;
        Article2022::Parameters defaults;
        if(key!="NArticleNeuron"){
            auto storage=RDK::GetStorage();
            if(!storage || !storage->CheckClass(key.toStdString()))continue;
            auto instance=storage->TakeObject<NNeuronOde>(key.toStdString());
            if(!instance)continue;
            defaults=instance->parameters();
        }
        auto fill=[&](QString key,double v,QString type){
            auto id=path+"."+key;
            if(p.get(id).isEmpty())p.set(id,num(v,17),type);
        };
        fill("Ns",defaults.Ns,"int");
        fill("Nd",defaults.Nd,"int");
        fill("Nsyn",defaults.Nsyn,"int");
        fill("Mode",defaults.Mode,"int");
        fill("Gain",defaults.Gain,"double");
        fill("ModelVariant",defaults.ModelVariant,"int");
        fill("PositiveRestPotential",defaults.PositiveRestPotential,"double");
        fill("NegativeRestPotential",defaults.NegativeRestPotential,"double");
        fill("IntegrationMethod",defaults.IntegrationMethod,"int");
        fill("Substeps",defaults.Substeps,"int");
        fill("DendriteFeedbackDepth",defaults.DendriteFeedbackDepth,"int");
        fill("LocateEvents",defaults.LocateEvents,"bool");
        fill("EnableSpikeGeneration",defaults.EnableSpikeGeneration,"bool");
        fill("UseInitialPotential",defaults.UseInitialPotential,"bool");
        fill("UseGeneratorInertia",defaults.UseGeneratorInertia,"bool");
        fill("ZeroInitialChannels",defaults.ZeroInitialChannels,"bool");
        fill("UseAveragePotential",defaults.UseAveragePotential,"bool");
        fill("LocateConductanceCuts",defaults.LocateConductanceCuts,"bool");
        fill("UsePresynapticInhibition",defaults.UsePresynapticInhibition,"bool");
        for(auto item:std::initializer_list<std::pair<QString,double>>{
            {"SynapseResistance",defaults.SynapseResistance},{"SynapseWeight",defaults.SynapseWeight},
            {"SecretionTC",defaults.SecretionTC},{"DissociationTC",defaults.DissociationTC},
            {"MembraneResistance",defaults.MembraneResistance},{"MembraneCapacity",defaults.MembraneCapacity},
            {"FeedbackResistance",defaults.FeedbackResistance},{"FeedbackCoefficient",defaults.FeedbackCoefficient},
            {"ThresholdOn",defaults.ThresholdOn},{"ThresholdOff",defaults.ThresholdOff},
            {"InitialPotential",defaults.InitialPotential},{"GeneratorTimeConstant",defaults.GeneratorTimeConstant},
            {"IaFThreshold",defaults.IaFThreshold},{"IaFTauM",defaults.IaFTauM},{"IaFCm",defaults.IaFCm},
            {"IaFRestPotential",defaults.IaFRestPotential},{"IaFResetPotential",defaults.IaFResetPotential},
            {"PulseAmplitude",defaults.PulseAmplitude},{"InhibitionCoeff",defaults.InhibitionCoeff}})
            fill(item.first,item.second,"double");
    }
}
QString category(QString key){
    if(key.contains("Method")||key.contains("Substeps")||key.startsWith("Locate")||key=="dx"||key=="dt")return trLab("Метод","Solver");
    if(key.contains("Initial")||key.contains("RestPotential"))return trLab("Начало","Initial");
    if(key.contains("Synap")||key.endsWith("TC")||key.contains("Weight")||key.contains("Inhib"))return trLab("Синапсы","Synapses");
    if(key.contains("Threshold")||key.contains("Pulse")||key.contains("Frequency")||key=="Delay"||key.contains("Generator"))return trLab("Генерация","Spikes");
    if(key=="Ns"||key=="Nd"||key.contains("Num")||key=="D"||key=="ModelMaxLength")return trLab("Геометрия","Geometry");
    return trLab("Мембрана","Membrane");
}
QString typeOf(const Project& p,QString path){return node(p.model,path).attribute("Class");}
QString unitOf(QString key){
    if(key.contains("Resistance")||key=="Rm"||key=="Ri")return "Ω";
    if(key.contains("Capacity")||key=="Cm"||key=="IaFCm")return "F";
    if(key=="D"||key=="dx"||key=="ModelMaxLength")return "m";
    if(key.contains("Frequency"))return "Hz";
    if(key.contains("Delay")||key.endsWith("TC")||key.contains("TimeConstant")||key=="dt"||key=="PulseLength")return "s";
    if(key=="EL")return "V";return "—";
}
bool numeric(QDomElement x){
    return QStringList{"d","i","j","b","double","int","bool","unsigned int","f"}.contains(x.attribute("Type"))&&!x.hasAttribute("Size");
}
bool internal(QString key){
    return key.startsWith("Debug")||key.contains("CalculationDuration")||key=="StructureBuildMode"||key=="DefaultComponentClassId";
}
QString description(QString name){
    static const QMap<QString,QString> labels={
        {"Ns",trLab("Участки сомы","Soma sections")},{"Nd",trLab("Сегменты дендрита","Dendrite sections")},
        {"Nsyn",trLab("Число синапсов","Synapse count")},{"Gain",trLab("Усиление","Gain")},
        {"Mode",trLab("Режим модели","Cell mode")},{"dx",trLab("Шаг сетки","Grid spacing")},
        {"ModelVariant",trLab("Вариант модели","Model variant")},
        {"PositiveRestPotential",trLab("Потенциал покоя (+)","Rest potential (+)")},
        {"NegativeRestPotential",trLab("Потенциал покоя (−)","Rest potential (−)")},
        {"GeneratorTimeConstant",trLab("τ генератора","Generator time constant")},
        {"ThresholdOff",trLab("Порог выключения","Off threshold")},
        {"D",trLab("Диаметр","Diameter")},{"ModelMaxLength",trLab("Длина кабеля","Cable length")},
        {"Frequency",trLab("Частота импульсов","Input frequency")},{"Delay",trLab("Задержка","Delay")},
        {"PulseLength",trLab("Длительность","Pulse width")},{"Capacity",trLab("Ёмкость","Capacitance")},
        {"Resistance",trLab("Сопротивление","Resistance")},{"ThresholdOn",trLab("Порог включения","On threshold")},
        {"FeedbackGain",trLab("Обратная связь","Feedback gain")},{"Weight",trLab("Вес синапса","Synaptic weight")}
    };
    return labels.value(name,name);
}
void validNumber(QString key,QString val,QString type){
    bool ok=false;auto n=val.toDouble(&ok);
    bool integer=type=="i"||type=="j"||type=="int"||type=="b"||type=="bool"||type=="unsigned int";
    require(ok&&std::isfinite(n)&&(!integer||(n==std::floor(n)&&std::abs(n)<=2147483647)),key+" · "+val);
    if(type=="b"||type=="bool")require(n==0||n==1,key+" ∈ {0, 1}");
    if(key.contains("Resistance")||key.contains("Capacity")||key=="dx"||key=="Ns"||key=="D"||key=="PulseLength"||key=="ModelMaxLength")require(n>0,key+" > 0");
    if(key=="Nsyn"||key=="Ns"||key=="Substeps")require(n>=1&&n<=65536,key+" ∈ [1,65536]");
    if(key=="Nd"||key=="Nsyn"||key.contains("Delay")||type=="j")require(n>=0,key+" ≥ 0");
}
QStringList editable(const Project& p,QString path,bool full){
    QStringList out;
    auto e=node(p.model,path).firstChildElement("Parameters");
    for(auto x=e.firstChildElement();!x.isNull();x=x.nextSiblingElement()){
        auto key=x.tagName();
        if(internal(key)||(!numeric(x)&&!x.hasAttribute("elemType")))continue;
        if(!full && (key.startsWith("Use")||key.startsWith("Num")||key=="Coord"||key=="Activity"||key=="Type"||key.contains("Layer")))continue;
        out<<key;
    }
    return out;
}
void synchronize(Project& p,QString path,QString key,QString v){
    QString top=path.section('.',0,0);
    bool native=top.startsWith("N") && isArticleProfile(typeOf(p,top.mid(1)));
    QString target=native?top.mid(1):"N"+top;
    static const QMap<QString,QString> aliases={{"MembraneCapacity","Capacity"},{"MembraneResistance","Resistance"},
        {"SynapseResistance","Resistance"},{"FeedbackCoefficient","FeedbackGain"},{"SecretionTC","SecretionTC"},{"DissociationTC","DissociationTC"}};
    for(auto it=aliases.begin();it!=aliases.end();++it){
        if((native?it.value():it.key())!=key)continue;
        bool syn=it.key().contains("Synapse")||it.key().endsWith("TC");
        if(native){
            if(path.contains("Synapse")!=syn)continue;
            if(!p.get(target+"."+it.key()).isEmpty())p.set(target+"."+it.key(),v);
        }else for(auto dest:paths(p.model,target)){
            if(dest.contains("Synapse")!=syn||(!syn&&it.value()=="Resistance"&&!dest.endsWith("Channel")))continue;
            if(!p.get(dest+"."+it.value()).isEmpty())p.set(dest+"."+it.value(),v);
        }
    }
}
QString clonePart(Project& p,QString from,QString parent,QString label){
    int i=1;auto prefix=parent.isEmpty()?QString():parent+".";
    while(!node(p.model,prefix+label+QString::number(i)).isNull())++i;
    auto name=label+QString::number(i),to=prefix+name;
    for(auto doc:{&p.model,&p.params}){
        auto x=node(*doc,from).cloneNode(true).toElement();require(!x.isNull(),from);
        auto list=node(*doc,parent).firstChildElement("Components");require(!list.isNull(),"Components");
        x.setTagName(name);list.appendChild(x);list.setAttribute("Size",list.childNodes().count());

    }
    placeNewComponent(p,to,from);
    for(auto pair:links(p.model))if(under(pair.a,from)&&under(pair.b,from)){
        pair.a=to+pair.a.mid(from.size());pair.b=to+pair.b.mid(from.size());wire(p.model,pair);
    }
    return to;
}
void removePart(Project& p,QString path){
    require(!path.isEmpty()&&!node(p.model,path).isNull(),path);
    for(auto doc:{&p.model,&p.params}){
        auto el=node(*doc,path),list=el.parentNode().toElement();
        list.removeChild(el);list.setAttribute("Size",list.childNodes().count());
    }
    disconnectIf(p.model,[&](Link l){return under(l.a,path)||under(l.b,path);});
}
}
QString cloneInhibitor(Project& p){return clonePart(p,"PGenerator",{},"Inhibitor");}
void expandArticleProperties(Project& p){expandArticle(p);}
void NeuronLabWorkspace::setupEditor(){
    auto l=panel(tabs,trLab("Модель","Model"));auto& ed=editor;
    l->parentWidget()->setProperty("helpTopic","neuron-lab.html#model");
    auto searchable=[](QComboBox* box,const QString& placeholder){
        box->setEditable(true);
        box->setInsertPolicy(QComboBox::NoInsert);
        if(auto* le=box->lineEdit())le->setPlaceholderText(placeholder);
        if(auto* comp=box->completer()){
            comp->setCompletionMode(QCompleter::PopupCompletion);
            comp->setFilterMode(Qt::MatchContains);
            comp->setCaseSensitivity(Qt::CaseInsensitive);
        }
    };
    ed.nodes=combo();searchable(ed.nodes,trLab("Компонент модели…","Model component…"));l->addWidget(ed.nodes);
    ed.find=new QLineEdit;ed.find->setPlaceholderText(trLab("Найти параметр","Find parameter"));auto search=line(l);search->addWidget(ed.find);
    ed.more=new QCheckBox(trLab("Все","All"));search->addWidget(ed.more);
    ed.props=grid({trLab("Параметр","Parameter"),trLab("Значение","Value"),trLab("Ед.","Unit")});ed.props->setMinimumHeight(155);
    ed.props->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed);
    ed.props->setColumnWidth(0,172);ed.props->setColumnWidth(1,100);ed.props->horizontalHeader()->setMinimumSectionSize(34);l->addWidget(ed.props,2);
    ed.hint=wrap();ed.hint->setMaximumHeight(55);l->addWidget(ed.hint);
    ed.pair=new QCheckBox(trLab("Синхронизировать параметры пары","Link compatible cell parameters"));
    ed.pair->setToolTip("MembraneCapacity, MembraneResistance, SynapseResistance, FeedbackCoefficient, SecretionTC, DissociationTC");l->addWidget(ed.pair);
    auto h=line(l);
    auto* undoBtn=button(h,"↶",[this]{undo(false);},"undoModel");
    undoBtn->setFixedWidth(44);undoBtn->setToolTip(trLab("Отменить правку модели","Undo model edit"));
    auto* redoBtn=button(h,"↷",[this]{undo(true);},"redoModel");
    redoBtn->setFixedWidth(44);redoBtn->setToolTip(trLab("Повторить правку модели","Redo model edit"));
    auto* resetAll=button(h,trLab("Сбросить всё","Reset all"),[this]{change([&](Project& p){p=original.clone();});});
    resetAll->setToolTip(trLab("Вернуть все параметры и структуру к исходной копии","Restore all parameters and structure to the original copy"));
    auto* resetVal=button(h,trLab("Сбросить","Reset"),[&]{
        int i=ed.props->currentRow();if(i<0)return;auto key=ed.props->item(i,0)->data(Qt::UserRole).toString();
        auto v=original.get(key);if(!v.isEmpty())change([&](Project& p){p.set(key,v);});
    });
    UContextHelp::assign("neuron-lab.html#model",{undoBtn,redoBtn,resetAll,resetVal});
    resetVal->setToolTip(trLab("Вернуть выбранный параметр к исходному значению","Restore the selected parameter to its original value"));
    ed.action=combo({trLab("Копировать клетку или генератор","Duplicate cell or source"),trLab("Удлинить / добавить ветвь","Extend / branch"),
        trLab("Добавить участок сомы","Add soma section"),trLab("Добавить возбуждающий синапс","Add excitatory synapse"),
        trLab("Добавить тормозной синапс","Add inhibitory synapse"),trLab("Удалить выбранный элемент","Remove selected item"),
        trLab("Химическая связь →","Chemical connection →"),trLab("Взаимное возбуждение ↔","Reciprocal excitation ↔"),
        trLab("Тормозная связь →","Inhibitory connection →"),trLab("Электрическая связь →","Electrical connection →"),
        trLab("Разорвать связь →","Disconnect →")});
    l->addWidget(ed.action);
    ed.targetNote=new QLabel;ed.targetNote->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    l->addWidget(ed.targetNote);
    ed.linkRow=new QWidget;auto link=new QHBoxLayout(ed.linkRow);link->setContentsMargins(0,0,0,0);
    ed.source=combo();ed.dest=combo();
    searchable(ed.source,trLab("Источник…","Source…"));
    searchable(ed.dest,trLab("Цель…","Target…"));
    link->addWidget(ed.source);link->addWidget(new QLabel("→"));link->addWidget(ed.dest);
    l->addWidget(ed.linkRow);
    UContextHelp::assign("neuron-lab.html#structure",{ed.action,ed.linkRow});
    auto syncActionMode=[this]{
        const bool binary=editor.action->currentIndex()>=6;
        editor.linkRow->setVisible(binary);
        editor.targetNote->setVisible(!binary);
        const auto target=editor.nodes->currentText();
        const auto txt=trLab("Цель: ","Target: ")+(target.isEmpty()?trLab("не выбрана","none"):target);
        editor.targetNote->setText(editor.targetNote->fontMetrics().elidedText(txt,Qt::ElideMiddle,qMax(120,editor.targetNote->width())));
        editor.targetNote->setToolTip(txt);
    };
    connect(ed.action,qOverload<int>(&QComboBox::currentIndexChanged),this,[syncActionMode]{syncActionMode();});
    button(l,trLab("Применить к копии","Apply on copy"),[this]{transform();},"applyStructure")
        ->setProperty("helpTopic","neuron-lab.html#structure");
    ed.watch=new QLineEdit;ed.watch->setPlaceholderText(trLab("Доп. выходы через |","Additional outputs, separated by |"));l->addWidget(ed.watch);
    connect(ed.nodes,&QComboBox::currentTextChanged,this,[this,syncActionMode](QString key){
        if(editor.nodes->findText(key)<0)return;
        selection=key;syncActionMode();properties();scheme->update();
        if(diagram){diagram->canvas->selectPath(key);diagram->pin->setEnabled(diagram->canvas->nodes.contains(key));
            diagram->pin->setChecked(diagram->pinned.contains(key));diagram->readout();}});
    syncActionMode();
    connect(ed.more,&QCheckBox::toggled,this,[this]{properties();});
    connect(ed.find,&QLineEdit::textChanged,this,[this]{properties();});
    connect(ed.props,&QTableWidget::currentCellChanged,this,[&](int i,int,int,int){
        if(i>=0&&ed.props->item(i,0))ed.hint->setText(ed.props->item(i,0)->toolTip());
    });
    connect(ed.props,&QTableWidget::cellChanged,this,[&](int i,int j){
        if(j!=1)return;
        auto id=ed.props->item(i,0)->data(Qt::UserRole).toString(),val=ed.props->item(i,1)->text().trimmed().replace(',','.');
        QTimer::singleShot(0,this,[=]{guard([&]{
            const auto previous=model;
            change([&](Project& p){
                auto path=id.section('.',0,-2),key=id.section('.',-1);
                auto x=node(p.model,path).firstChildElement("Parameters").firstChildElement(key);
                require(!x.isNull(),id);
                for(auto v:val.simplified().split(' '))validNumber(key,v,x.attribute("Type"));
                p.set(id,val);if(ed.pair->isChecked())synchronize(p,path,key,val);
            });
            if(isVisible())observe([&]{practice.changed(id,previous,model);});
        });properties();});
    });
}
void NeuronLabWorkspace::properties(){
    auto& e=editor;QSignalBlocker lock(e.props);e.props->setRowCount(0);auto path=e.nodes->currentText();
    e.hint->setText(typeOf(model,path));
    for(auto key:editable(model,path,e.more->isChecked()||!e.find->text().isEmpty())){
        if(isArticleProfile(typeOf(model,path))&&!e.more->isChecked()&&e.find->text().isEmpty()){
            bool iaf=model.get(path+".Mode")=="2";
            if(iaf&&!key.startsWith("IaF")&&key!="Mode"&&key!="IntegrationMethod"&&key!="Gain")continue;
            if(!iaf&&key.startsWith("IaF"))continue;
        }
        if(!(category(key)+" "+key+" "+description(key)).contains(e.find->text(),Qt::CaseInsensitive))continue;
        auto id=path+"."+key;auto v=model.get(id);auto base=original.get(id);
        int i=e.props->rowCount();row(e.props,{description(key),v,unitOf(key)});
        auto cell=e.props->item(i,0);cell->setData(Qt::UserRole,id);
        cell->setToolTip(category(key)+" · "+key+"   ·   "+description(key)+"   ·   "+trLab("Исходное ","Original ")+base);
        e.props->item(i,1)->setToolTip(v+" "+unitOf(key)+"\n"+cell->toolTip());
        for(int j:{0,2})e.props->item(i,j)->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
        if(base!=v)e.props->item(i,1)->setForeground(QColor("#de8547"));
    }
}
void NeuronLabWorkspace::rebuild(QString path){
    auto list=paths(model.model);
    auto generator=stim.source->currentText();
    auto oldx=series.x->currentText(),oldy=series.y->currentText();
    QSignalBlocker a(editor.nodes),b(stim.source);
    for(auto box:{editor.nodes,editor.source,editor.dest,stim.source,series.x,series.y})box->clear();
    for(auto box:{series.x,series.y}){box->addItem("");box->addItem("@hz");}
    for(auto key:list){
        auto type=typeOf(model,key);
        editor.nodes->addItem(key);
        if(!key.contains('.')||type.contains("Membr")||type.contains("Synapse")){
            editor.source->addItem(key);editor.dest->addItem(key);
        }
        if(!key.contains('.')&&(type=="NPGenerator"||type=="NPulseSchedule"))stim.source->addItem(key);
        for(auto name:editable(model,key,true)){
            bool ok=false;model.get(key+"."+name).toDouble(&ok);
            if(ok)for(auto box:{series.x,series.y})box->addItem(key+"."+name);
        }
    }
    series.x->setCurrentText(oldx);series.y->setCurrentText(oldy);
    if(path.isEmpty())for(auto key:list)if(isArticleProfile(typeOf(model,key))&&model.get(key+".Mode")!="2"){path=key;break;}
    if(path.isEmpty())for(auto key:list)if(isArticleProfile(typeOf(model,key))||key.endsWith("Soma1")){path=key;break;}
    editor.nodes->setCurrentText(path);selection=editor.nodes->currentText();editor.dest->setCurrentText(path);
    stim.source->setCurrentText(generator);properties();readStimulus();scheme->update();
    if(model.hz>0)rate->setValue(model.hz);
    diagram->rebuild();
}
void NeuronLabWorkspace::change(std::function<void(Project&)> op,QString selected){
    require(!process&&!model.file.isEmpty(),"Model unavailable");
    auto next=model.clone();op(next);
    for(auto pair:links(next.model))require(!node(next.model,pair.a).isNull()&&!node(next.model,pair.b).isNull(),"Disconnected endpoint");
    editor.undo.push_back(model);if(editor.undo.size()>30)editor.undo.removeFirst();
    editor.redo.clear();model=next;changed=true;clearRun();rebuild(selected.isEmpty()?selection:selected);bindTrace();buttons();
    setStatus(trLab("Изменения на копии. Пуск проверит сборку.","Edited copy. Run to validate the build."));
}
void NeuronLabWorkspace::undo(bool redo){
    auto& from=redo?editor.redo:editor.undo;auto& to=redo?editor.undo:editor.redo;
    if(process||from.isEmpty())return;
    to.push_back(model);model=from.takeLast();changed=true;clearRun();rebuild(selection);bindTrace();buttons();
}
void NeuronLabWorkspace::transform(){
    auto key=editor.nodes->currentText(),src=editor.source->currentText(),dst=editor.dest->currentText();
    auto top=key.section('.',0,0);int op=editor.action->currentIndex();QString selected;
    change([&](Project& p){
        auto& doc=p.model;
        auto check=[&](bool ok){require(ok,trLab("Выберите совместимый элемент составной модели. Для NArticleNeuron используйте Ns, Nd и Nsyn.","Select a compatible composite part. Edit Ns, Nd and Nsyn on NArticleNeuron."));};
        auto manual=[&](QString cell){
            check(typeOf(p,cell)=="NSPNeuronBio"||typeOf(p,cell)=="NSPNeuronBio2"||typeOf(p,cell)=="NPulseNeuron");
            p.set(cell+".StructureBuildMode","0","i");
        };
        auto adjust=[&](QString param,int delta){p.set(param,QString::number(qMax(0,p.get(param).toInt()+delta)),"i");};
        if(op==0){check(!key.contains('.'));selected=clonePart(p,key,{},typeOf(p,key).contains("Generator")?"Source":"Cell");return;}
        if(op==5){
            if(key.contains('.')){
                manual(top);
                auto part=key.section('.',-1);
                check(part.startsWith("Dendrite")||part.startsWith("ExcSynapse")||part.startsWith("InhSynapse")||(part.startsWith("Soma")&&part!="Soma1"));
                for(auto l:links(doc))if(under(l.b,key)&&!under(l.a,key)&&l.input=="ChannelInputs"&&l.a.contains("Dendrite"))check(false);
                if(part.contains("Synapse"))adjust(key.section('.',0,-2)+(part.startsWith("Exc")?".NumExcitatorySynapses":".NumInhibitorySynapses"),-1);
                if(part.startsWith("Soma"))adjust(top+".NumSomaMembraneParts",-1);
            }
            removePart(p,key);check(!paths(doc).empty());return;
        }
        if(op<=4){
            manual(top);if(!key.contains('.'))key+=".Soma1";
            check(typeOf(p,key).contains("Membr"));
            if(op<=2){
                selected=clonePart(p,key,top,op==1?"Dendrite1_":"Soma");
                for(QString side:{"Exc","Inh"}){
                    auto ch="."+side+"Channel";
                    if(op==1)wire(doc,{selected+ch,"Output",key+ch,"ChannelInputs"});
                    else{
                        wire(doc,{selected+ch,"Output",top+".LTZone","Inputs"});
                        wire(doc,{top+(side=="Exc"?".NegGenerator":".PosGenerator"),"Output",selected+ch,"ChannelInputs"});
                    }
                }
                if(op==2){wire(doc,{top+".LTZone","Output",selected,"InputFeedbackSignal"});adjust(top+".NumSomaMembraneParts",1);}
            }else{
                QString side=op==3?"Exc":"Inh";
                selected=clonePart(p,key+"."+side+"Synapse1",key,side+"Synapse");
                wire(doc,{selected,"Output",key+"."+side+"Channel","SynapticInputs"});
                adjust(key+(op==3?".NumExcitatorySynapses":".NumInhibitorySynapses"),1);
            }
            return;
        }
        check(!src.isEmpty()&&!dst.isEmpty());
        if(op==10){disconnectIf(doc,[&](Link l){return under(l.a,src)&&under(l.b,dst);});return;}
        auto connectParts=[&](QString a,QString b){
            if(op==9){
                if(!a.contains('.'))a+=".Soma1";if(!b.contains('.'))b+=".Soma1";
                for(QString side:{".ExcChannel",".InhChannel"})wire(doc,{a+side,"Output",b+side,"ChannelInputs"});
                return;
            }
            QString port="Output",input="Input";
            if(isArticleProfile(typeOf(p,a)))port="Signal";
            else if(!node(doc,a+".LTZone").isNull())a+=".LTZone";
            if(isArticleProfile(typeOf(p,b))){if(op==8)input="ReturnInput";}
            else {
                if(!b.contains('.'))b+=".Soma1";
                if(!typeOf(p,b).contains("Synapse"))b+=op==8?".InhSynapse1":".ExcSynapse1";
                check(typeOf(p,b).contains("Synapse"));
            }
            disconnectIf(doc,[&](Link l){return l.b==b&&l.input==input;});
            wire(doc,{a,port,b,input});
        };
        connectParts(src,dst);if(op==7)connectParts(dst,src);
    });
    if(!selected.isEmpty())diagram->select(selected,true);
}
namespace {
class Timeline final:public QWidget{
    NeuronLabWorkspace& w;
    int drag=-1;
public:
    explicit Timeline(NeuronLabWorkspace& parent):w(parent){setMinimumHeight(72);}
    void paintEvent(QPaintEvent*) override{
        QPainter p(this);p.fillRect(rect(),palette().base());p.setPen(QPen(QColor("#128985"),2));
        if(width()<=0 || w.duration->value()<=0)return;
        auto table=w.stim.pulses;
        for(int i=0;i<table->rowCount();++i){
            if(!table->item(i,0)||!table->item(i,1))continue;
            double scale=width()/w.duration->value();
            auto x=table->item(i,0)->text().toDouble()*scale;
            p.drawRect(QRectF(x,8,qMax(1.,table->item(i,1)->text().toDouble()*scale),24));
        }
        auto& t=w.current();int col=t.col(w.stim.source->currentText()+".Output");
        p.setPen(QPen(QColor("#e38235"),2));for(auto v:t.events(col,0,w.duration->value()*.001)){
            int x=int(width()*1000*v/w.duration->value());p.drawLine(x,40,x,62);
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        drag=-1;if(width()<=0 || w.duration->value()<=0)return;
        auto table=w.stim.pulses;
        for(int i=0;i<table->rowCount();++i)if(table->item(i,0)&&std::abs(e->pos().x()-table->item(i,0)->text().toDouble()*width()/w.duration->value())<8){drag=i;break;}
        if(drag<0){drag=table->rowCount();row(table,{num(w.duration->value()*e->pos().x()/width()),num(w.stim.width->value()),num(w.stim.amplitude->value())});}
        update();
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        if(drag>=0&&drag<w.stim.pulses->rowCount()&&w.stim.pulses->item(drag,0)&&width()>0&&w.duration->value()>0)
            w.stim.pulses->item(drag,0)->setText(num(w.duration->value()*qBound(0,e->pos().x(),width())/width()));
    }
    void mouseReleaseEvent(QMouseEvent*)override{drag=-1;}
};
}
void NeuronLabWorkspace::setupStimulus(){
    auto l=panel(tabs,trLab("Стимул","Stimulus"));auto& s=stim;
    l->parentWidget()->setProperty("helpTopic","neuron-lab.html#stimulus");
    s.source=combo();l->addWidget(s.source);
    auto form=new QFormLayout;l->addLayout(form);
    s.start=number(5);s.width=number(1,.0001);s.amplitude=number(1,-1000000);s.period=number(10);
    s.count=new QSpinBox;s.count->setRange(1,50000);
    form->addRow(trLab("Начало, мс","Start, ms"),s.start);form->addRow(trLab("Ширина, мс","Width, ms"),s.width);
    form->addRow(trLab("Амплитуда","Amplitude"),s.amplitude);form->addRow(trLab("Период, мс","Period, ms"),s.period);
    form->addRow(trLab("В пачке","Count"),s.count);
    auto buttons=line(l);
    s.pulses=grid({"t, ms","Δt, ms","A"});s.pulses->setEditTriggers(QAbstractItemView::AllEditTriggers);s.pulses->setMinimumHeight(102);
    s.line=new Timeline(*this);
    button(buttons,trLab("Добавить","Append"),[&]{
        for(int i=0;i<s.count->value();++i)row(s.pulses,{num(s.start->value()+i*s.period->value(),15),num(s.width->value(),15),num(s.amplitude->value(),15)});
    })->setProperty("helpTopic","neuron-lab.html#stimulus");
    button(buttons,"−",[&]{s.pulses->removeRow(s.pulses->currentRow());s.line->update();})->setProperty("helpTopic","neuron-lab.html#stimulus");
    button(buttons,trLab("Очистить","Clear"),[&]{s.pulses->setRowCount(0);s.line->update();})->setProperty("helpTopic","neuron-lab.html#stimulus");
    l->addWidget(s.line);l->addWidget(wrap(trLab("Задано сверху, фронты записи снизу. Щелчок добавляет импульс.","Plan above, recorded edges below. Click to insert.")));
    l->addWidget(s.pulses,2);
    auto files=line(l);button(files,"CSV ↓",[&]{
        auto f=QFileDialog::getOpenFileName(this,"CSV",home(),"*.csv");if(f.isEmpty())return;
        auto lines=textOf(load(f)).split('\n',Qt::SkipEmptyParts);
        for(auto raw:lines){
            auto cols=raw.trimmed().split(QRegularExpression("[,;\\t]"));if(cols.size()!=3||cols.first().startsWith("t"))continue;
            row(s.pulses,cols);
        }
    })->setProperty("helpTopic","neuron-lab.html#stimulus");
    button(files,"CSV ↑",[&]{
        auto f=QFileDialog::getSaveFileName(this,"CSV",home()+"/pulses.csv","*.csv");if(f.isEmpty())return;
        QByteArray data="t_ms,width_ms,amplitude\n";
        for(int i=0;i<s.pulses->rowCount();++i)for(int j=0;j<3;++j)data+=s.pulses->item(i,j)->text().toUtf8()+(j==2?"\n":",");
        save(f,data);
    })->setProperty("helpTopic","neuron-lab.html#stimulus");
    auto* stimUndo=button(files,"↶",[this]{undo(false);},"undoStim");
    stimUndo->setProperty("helpTopic","neuron-lab.html#stimulus");
    stimUndo->setFixedWidth(44);stimUndo->setToolTip(trLab("Отменить изменение стимула","Undo stimulus change"));
    button(files,trLab("Применить","Apply"),[this]{applyStimulus();},"applyStim")->setProperty("helpTopic","neuron-lab.html#stimulus");
    connect(s.source,&QComboBox::currentTextChanged,this,[this]{readStimulus();});
    connect(s.pulses,&QTableWidget::cellChanged,this,[&]{s.line->update();});
    connect(duration,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[&]{s.line->update();});
}
void NeuronLabWorkspace::readStimulus(){
    auto& s=stim;auto path=s.source->currentText();s.pulses->setRowCount(0);s.line->update();
    if(path.isEmpty())return;
    if(typeOf(model,path)=="NPulseSchedule"){
        auto fields=model.get(path+".Pulses").simplified().split(' ');
        for(int i=0;i+2<fields.size();i+=3)row(s.pulses,{num(1e3*fields[i].toDouble(),15),num(1e3*fields[i+1].toDouble(),15),fields[i+2]});
    }else{
        s.start->setValue(1e3*model.get(path+".Delay").toDouble());s.width->setValue(1e3*model.get(path+".PulseLength").toDouble());
        s.amplitude->setValue(model.get(path+".Amplitude").toDouble());auto hz=model.get(path+".Frequency").toDouble();
        if(hz>0)s.period->setValue(1000/hz);
    }
}
void NeuronLabWorkspace::applyStimulus(){
    auto source=stim.source->currentText();require(!source.isEmpty()&&stim.pulses->rowCount()>0,trLab("Выберите генератор и добавьте импульсы","Select a generator and add pulses"));
    for(auto pair:links(model.model))if(pair.a==source)require(pair.port=="Output","Generator has other output ports");
    QStringList values;bool warning=false;
    for(int i=0;i<stim.pulses->rowCount();++i)for(int j=0;j<3;++j){
        bool ok=false;double v=stim.pulses->item(i,j)->text().trimmed().replace(',','.').toDouble(&ok);
        require(ok&&std::isfinite(v)&&(j==2||(j==0?v>=0:v>0)),QString("Pulse %1").arg(i+1));
        if(j<2){
            v*=.001;warning|=std::abs(v*model.hz-std::round(v*model.hz))>1e-8;
        }
        values<<num(v,17);
    }
    if(typeOf(model,source)!="NPulseSchedule" && !qEnvironmentVariableIsSet("NMSDK_LAB_TEST")){
        if(QMessageBox::question(this,trLab("Замена генератора стимула","Replace stimulus generator"),
            trLab("Применение расписания заменит %1 (%2) на NPulseSchedule на рабочей копии. Изменение можно отменить кнопкой ↶. Продолжить?",
                  "Applying a pulse schedule will replace %1 (%2) with NPulseSchedule on the working copy. You can undo with ↶. Continue?")
                .arg(source,typeOf(model,source)),
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Yes)!=QMessageBox::Yes)return;
    }
    change([&](Project& p){
        for(auto doc:{&p.model,&p.params}){
            auto e=node(*doc,source);e.setAttribute("Class","NPulseSchedule");
            auto list=e.firstChildElement("Parameters");
            for(auto x=list.firstChildElement();!x.isNull();){
                auto next=x.nextSiblingElement();if(x.tagName()!="Coord"&&x.tagName()!="Activity")list.removeChild(x);x=next;
            }
            put(e,"Pulses",values.join(" "),"simplevector");
            list.firstChildElement("Pulses").setAttribute("IoType","33");
        }
    },source);
    if(warning)setStatus(trLab("Импульсы не кратны такту. Короткий стимул может быть пропущен.","Pulse timing is off-grid. A short pulse can be lost."));
}
}
