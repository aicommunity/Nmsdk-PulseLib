#include "UContextHelp.h"
#include "PatternDatasetWidget.h"
#include <QToolTip>
#include <QKeyEvent>
#include <QClipboard>
#include <QMimeData>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace NMSDK::structural::ui
{
namespace
{
QStringList roles() { return {trText("Основной","Target"),trText("Отвлекающий","Distractor")}; }
QStringList splits() { return {trText("Обучение","Training"),trText("Калибровка","Calibration"),trText("Тест","Test")}; }
QJsonArray array(const Values& v)
{
    QJsonArray a;
    for (double d:v) a.append(d);
    return a;
}
Values vectorOf(QJsonValue v)
{
    Values result;
    for (auto item:v.toArray())
    {
        require(item.isDouble(),trText("Нет числового значения","Missing numeric value"));
        result.push_back(item.toDouble());
    }
    return result;
}
class CategoryEditor : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget* createEditor(QWidget* p,const QStyleOptionViewItem&,const QModelIndex& idx) const override
    {
        auto* box=new QComboBox(p);
        box->addItems(idx.column()==2?roles():splits());
        return box;
    }
    void setEditorData(QWidget* widget,const QModelIndex& idx) const override
    {
        static_cast<QComboBox*>(widget)->setCurrentText(idx.data().toString());
    }
    void setModelData(QWidget* widget,QAbstractItemModel* model,const QModelIndex& idx) const override
    {
        model->setData(idx,static_cast<QComboBox*>(widget)->currentText());
    }
};
QStringList fields(const QString& text, QChar sep)
{
    if(sep.isNull()) return text.simplified().split(' ');
    QStringList cells;
    QString current;
    bool quoted=false;
    for (int i=0;i<text.size();++i)
    {
        if (text[i]=='"')
        {
            if (quoted && i+1<text.size() && text[i+1]=='"') { current+='"'; ++i; }
            else quoted=!quoted;
        }
        else if(text[i]==sep && !quoted) {cells<<current.trimmed(); current.clear();}
        else current+=text[i];
    }
    require(!quoted,trText("Незакрытые кавычки","Unclosed quotes"));
    return cells << current.trimmed();
}
}
QByteArray readFile(const QString& path)
{
    QFile f(path);
    require(f.open(QFile::ReadOnly),f.errorString()+" "+path);
    return f.readAll();
}
void writeFile(const QString& path,const QByteArray& data)
{
    QSaveFile f(path);
    require(f.open(QFile::WriteOnly) && f.write(data)==data.size() && f.commit(),f.errorString()+" "+path);
}
QJsonObject encodeDataset(const PatternDataset& data)
{
    QJsonArray rows;
    for(auto& row:data.rows)
        rows.append(QJsonObject{{"id",qs(row.id)},{"class",qs(row.label)},{"role",int(row.role)},
            {"split",int(row.split)},{"pattern",array(row.seconds)},{"features",array(row.features)}});
    const auto& p=data.profile;
    return {{"schema","pulse.patterns/1"},{"units","s"},{"dataset",rows},
        {"profile",QJsonObject{{"min",array(p.minimum)},{"max",array(p.maximum)},{"first",array(p.first)},
          {"last",array(p.last)},{"calibration",p.calibration},{"clamp",p.clamp}}}};
}

PatternDataset decodeDataset(const QByteArray& buffer,double secondsPerUnit,bool features,DatasetImport* info,double sourceTick)
{
    bool explicitSplit=false;
    PatternDataset data;
    const auto text=QString::fromUtf8(buffer).trimmed();
    require(!text.isEmpty(),trText("Пустой файл","Empty file"));
    if(text.startsWith('{'))
    {
        const auto root=QJsonDocument::fromJson(text.toUtf8()).object();
        require((!root.contains("schema") || root["schema"]=="pulse.patterns/1") &&
            root["dataset"].isArray(),trText("Неизвестный формат JSON","Unknown JSON schema"));
        require(!root.contains("units") || root["units"]=="s","JSON delays must be in seconds");
        secondsPerUnit=1.;
        auto obj=root["profile"].toObject();
        data.profile={vectorOf(obj["min"]),vectorOf(obj["max"]),vectorOf(obj["first"]),vectorOf(obj["last"]),
            obj["calibration"].toDouble(.2),obj["clamp"].toBool()};
        for(auto item:root["dataset"].toArray())
        {
            auto row=item.toObject();
            explicitSplit|=row.contains("split");
            int role=row["role"].toInt(),split=row["split"].toInt();
            require(role>=0 && role<=1 && split>=0 && split<=2,"role / split");
            data.rows.push_back({row["id"].toVariant().toString().toStdString(),
                row["class"].toVariant().toString().toStdString(),Role(role),Split(split),
                vectorOf(row["pattern"]),vectorOf(row["features"])});
        }
    }
    else
    {
        auto lines=text.split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts);
        require(!lines.isEmpty(),trText("Нет строк","No rows"));
        QChar sep;
        for(QChar c:QString("\t;,")) if(lines.first().contains(c)) {sep=c;break;}
        auto header=fields(lines.first(),sep);
        bool hasId=header.first().toLower()=="id";
        bool hasMeta=hasId && header.size()>3 && header[2]=="role" && header[3]=="split";
        if(hasId)
        {
            lines.removeFirst();
            explicitSplit=hasMeta;
            if(!features){
                // Unit declarations override the current editor scale. Tick counts
                // have no physical meaning without the source channel period.
                const int start=hasMeta?4:2;
                for(int col=start;col<header.size();++col){
                    const QString unit=header[col].section('_',-1);
                    double value=secondsPerUnit;
                    if(unit=="s")value=1.;
                    else if(unit=="ms")value=.001;
                    else if(unit=="ticks" || unit.startsWith("ticks@")){
                        value=unit=="ticks"?sourceTick:number(unit.mid(6));
                        require(value>0 && qIsFinite(value),
                            trText("Не указан шаг исходных тактов. Задай его в секундах, например t1_ticks@0.0005.",
                                   "Missing source tick period. Specify seconds, e.g. t1_ticks@0.0005."));
                    }
                    require(col==start || value==secondsPerUnit,
                        trText("Разные единицы времени в столбцах","Mixed delay units in the same table"));
                    secondsPerUnit=value;
                }
            }
        }
        for(const auto& line:lines)
        {
            if(line.startsWith('#')) continue;
            auto entries=fields(line,sep);
            auto first=hasMeta?4:hasId?2:0;
            require(entries.size()>=first+(features?1:2),trText("Мало столбцов","Too few columns")+" • "+line);
            SpikePattern row;
            row.id=hasId ? entries[0].toStdString() : std::to_string(data.rows.size()+1);
            row.label=hasId?entries[1].toStdString():"1";
            if(hasMeta)
            {
                const auto role=QStringList{"target","distractor"}.indexOf(entries[2]);
                const auto split=QStringList{"train","calibration","test"}.indexOf(entries[3]);
                require(role>=0 && split>=0,"role / split • "+line);
                row.role=Role(role); row.split=Split(split);
            }
            for(int j=first;j<entries.size();++j)
            {
                double d=number(entries[j]);
                if(features) row.features.push_back(d);
                else row.seconds.push_back(d*secondsPerUnit);
            }
            if(features) row.seconds.assign(row.features.size()+1,0.);
            data.rows.push_back(std::move(row));
        }
    }
    data.validate(false);
    if(info)*info={explicitSplit,secondsPerUnit};
    return data;
}

QByteArray tabular(const PatternDataset& data,double secondsPerUnit,QChar separator)
{
    QStringList lines;
    QStringList header{"id","class","role","split"};
    const QString unit=secondsPerUnit==1 ? QStringLiteral("_s") : secondsPerUnit==.001 ?
        QStringLiteral("_ms") : QStringLiteral("_ticks@")+num(secondsPerUnit,17);
    if(!data.rows.empty()) for(int i=1;i<=int(data.rows[0].seconds.size());++i)
        header<<("t"+QString::number(i)+unit);
    lines<<header.join(separator);
    auto quote=[&](QString token) {
        return token.contains(separator) || token.contains('"') ? '"'+token.replace("\"","\"\"")+'"' : token;
    };
    for(auto& row:data.rows)
    {
        QStringList line{quote(qs(row.id)),quote(qs(row.label)),row.role==Role::Target?"target":"distractor",
            QStringList{"train","calibration","test"}[int(row.split)]};
        for(auto d:row.seconds) line<<num(d/secondsPerUnit,17);
        lines<<line.join(separator);
    }
    return lines.join("\r\n").toUtf8();
}

PatternDatasetWidget::PatternDatasetWidget(QWidget* parent): QWidget(parent)
{
    setObjectName("patternDataset");setProperty("helpTopic","training-data.html#rows");
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(3);
    auto* top=new QHBoxLayout;
    auto* add=button("addPattern","+",trText("Новый паттерн","New pattern"));
    auto* edit=button("editPattern",trText("Изменить","Edit"));
    auto* actions=button("datasetMenu",trText("Данные","Data"));
    units=choice("delayUnit",{trText("мс","ms"),trText("с","s"),trText("Такты","Ticks")});
    auto* menu=new QMenu(actions);
    actions->setMenu(menu);
    // Keep room for the drop-down indicator when the parent style changes
    // the font or reapplies its own minimum width after reparenting.
    actions->setStyleSheet("min-width: 4em; padding: 3px 20px 3px 6px;");
    add->setStyleSheet("min-width: 20px; padding: 4px;");
    add->setFixedWidth(qMax(34,add->fontMetrics().horizontalAdvance("+")+16));
    units->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    top->addWidget(add); top->addWidget(edit); top->addWidget(actions); top->addWidget(units,1);
    layout->addLayout(top);
    table=grid("patterns");
    UContextHelp::assign("training-data.html#rows",{table,add,actions});
    UContextHelp::assign("training-data.html#spikes",{edit,units});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setItemDelegateForColumn(2,new CategoryEditor(table));
    table->setItemDelegateForColumn(3,new CategoryEditor(table));
    table->verticalHeader()->setVisible(false);
    table->setMinimumSize(142,64);
    raster=new TrainingPlot("spikeEditor");
    auto* split=new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    split->addWidget(table); split->addWidget(scroller(raster));
    split->setSizes({185,175});
    layout->addWidget(split,1);
    auto* entry=new QHBoxLayout;
    entry->setSpacing(3);
    spikeRow=choice("spikeRow",{});
    spikeInput=choice("spikeInput",{});
    spikeRow->setAccessibleName(trText("Паттерн","Pattern"));
    spikeInput->setAccessibleName(trText("Вход","Input"));
    for(auto* box:{spikeRow,spikeInput}){
        // Both the three-digit Iris ID and the calibration label must
        // fit alongside the native arrow at the active font and density.
        box->setMinimumWidth(box->fontMetrics().horizontalAdvance(box==spikeRow?"999":trText("Кал.","Cal."))+40);
        box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        entry->addWidget(box,2);
        connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{syncSpike();});
    }
    delay=new QLineEdit;
    delay->setObjectName("spikeDelay");delay->setProperty("helpTopic","training-data.html#spikes");
    delay->setAccessibleName(trText("Задержка импульса","Spike delay"));
    delay->setMinimumWidth(74);
    delay->installEventFilter(this);
    entry->addWidget(delay,4);
    auto* symbol=new QLabel(units->currentText());
    symbol->setBuddy(delay);
    entry->addWidget(symbol);
    connect(units,&QComboBox::currentTextChanged,symbol,&QLabel::setText);
    for(auto* item:QList<QWidget*>{spikeInput,spikeRow,raster})
        item->setProperty("helpTopic","training-data.html#spikes");
    applyDelay=button("applyDelay",trText("Задать","Apply"),trText("Применить задержку (Enter). Esc отменяет ввод.","Apply delay (Enter). Esc cancels input."));
    applyDelay->setProperty("helpTopic","training-data.html#spikes");
    // The global sheet resets explicit minimum widths on reparenting. Keep
    // enough space in the style itself, including the heavier Linux font.
    applyDelay->setStyleSheet("min-width: 4em; padding: 3px 4px;");
    entry->addWidget(applyDelay);
    layout->addLayout(entry);
    connect(delay,&QLineEdit::returnPressed,applyDelay,&QPushButton::click);
    connect(applyDelay,&QPushButton::clicked,this,[this]{
        if(!delay->isModified())return;
        try{
            changeSpike(spikeInput->currentIndex(),number(delay->text())*scale());
        }catch(const std::exception& e){
            const auto reason=QString::fromUtf8(e.what());
            delay->setProperty("invalidDelay",true);
            delay->setAccessibleDescription(reason);
            delay->setToolTip(reason);
            delay->setFocus();delay->selectAll();
            QToolTip::showText(delay->mapToGlobal(QPoint(0,delay->height())),reason,delay);
        }
    });
    status=new QLabel;
    status->setObjectName("datasetStatus");
    status->setWordWrap(true);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
    status->setMinimumHeight(status->fontMetrics().lineSpacing()*2+4);
    layout->addWidget(status);

    auto action=[this,menu](const QString& name,std::function<void()> fn,QKeySequence key={}){
        auto* a=menu->addAction(name);
        if (!key.isEmpty())
        {
            a->setShortcut(key);
            a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
            addAction(a);
        }
        connect(a,&QAction::triggered,this,[this,fn]{ act(fn); });
        return a;
    };
    auto append=[this](SpikePattern row) {
        mutate([&](auto& data){ data.rows.push_back(row); });
        selectRows({int(dataset.rows.size())-1});
    };
    connect(add,&QPushButton::clicked,this,[this,append] {
        auto count=dataset.rows.empty()?5:dataset.rows[0].seconds.size();
        SpikePattern row{uniqueId("P"),"1"};
        row.seconds.assign(count,0);
        row.seconds.back()=.2;
        append(row);
        editRow(table->currentRow());
    });
    connect(edit,&QPushButton::clicked,this,[this]{ editRow(table->currentRow()); });
    connect(units,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{display(table->currentRow());});
    connect(table,&QTableWidget::itemSelectionChanged,this,[this]{ preview(); emit picked(); });
    connect(table,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){
        const int row=item->row(),col=item->column();
        auto text=item->text().trimmed();
        if(row<0 || row>=int(dataset.rows.size())) return;
        try
        {
            auto data=dataset;
            auto& target=data.rows.at(row);
            if(col==0) target.id=text.toStdString();
            else if(col==1) target.label=text.toStdString();
            else if(col==2) target.role=Role(roles().indexOf(text));
            else if(col==3) target.split=Split(splits().indexOf(text));
            else
            {
                if(!target.features.empty()){
                    // Resolve confirmation after the cell delegate has closed.
                    const int input=col-4;
                    const double v=number(text)*scale();
                    QSignalBlocker block(table);
                    item->setText(num(target.seconds.at(input)/scale(),10));
                    QTimer::singleShot(0,this,[this,row,input,v,original=dataset.rows.at(row)]{
                        if(row>=int(dataset.rows.size()))return;
                        const auto& now=dataset.rows.at(row);
                        if(now.id!=original.id || now.seconds!=original.seconds || now.features!=original.features)return;
                        act([&]{
                            if(detach(dataset.rows[row]))mutate([&](auto& d){
                                auto& s=d.rows.at(row);s.seconds.at(input)=v;s.features.clear();
                            });
                        });
                    });
                    return;
                }
                target.seconds.at(col-4)=number(text)*scale();
                target.features.clear();
            }
            data.validate(false);
            if(undo.size()==40) undo.erase(undo.begin());
            undo.push_back(std::move(dataset));
            dataset=std::move(data);
            QSignalBlocker blocker(table);
            item->setData(Qt::ToolTipRole,col<4?text:num(dataset.rows[row].seconds[col-4],17)+" s");
            preview(); emit changed();
        }
        catch(const std::exception& e)
        {
            // Defer restoration until the cell editor has closed. Showing a
            // modal dialog from itemChanged reenters the delegate.
            auto reason=QString::fromUtf8(e.what());
            QTimer::singleShot(0,this,[this,row,reason]{
                display(row);
                status->setText(trText("Изменение отменено • ","Edit rejected • ")+reason);
                status->setStyleSheet("color:#b24b16;font-weight:bold");
            });
        }
    });
    raster->picked=[this](int row,int input){
        spikeRow->setCurrentIndex(row);
        spikeInput->setCurrentIndex(input);
        syncSpike();
        delay->setFocus();delay->selectAll();
    };
    raster->moved=[this](int i,double seconds){
        if(readOnly)return;
        act([&]{changeSpike(i,seconds);});
    };
    auto open=[this](bool raw){
        const auto path=QFileDialog::getOpenFileName(this,raw?trText("Признаки • id, class, x1, …","Features • id, class, x1, …"):
            trText("Задержки в выбранных единицах","Delays in selected units"),directory,"Data (*.json *.csv *.tsv *.txt)");
        if(path.isEmpty())return;
        if(raw)openFile(path,true);
        else{
            auto next=dataset;
            if(previewPatternImport(this,readFile(path),scale(),next))replace(next);
        }
    };
    action(trText("Открыть паттерны…","Open patterns…"),[open]{open(false);},QKeySequence("Ctrl+Shift+O"))
        ->setProperty("helpTopic","training-data.html#encoding");
    action(trText("Загрузить Iris · 150","Load Iris · 150"),[this]{openFile(directory+"/StructTrainClassic/Prepared/manifest.json");})
        ->setProperty("helpTopic","training-data.html#rows");
    action(trText("Импорт признаков…","Import features…"),[open]{open(true);})
        ->setProperty("helpTopic","training-data.html#encoding");
    auto* actEncode=action(trText("Кодирование признаков…","Feature encoding…"),[this]{
        require(!dataset.rows.empty() && !dataset.rows.front().features.empty(),
            trText("В текущем наборе нет исходных признаков. Используй «Импорт признаков…».","No source features in this dataset. Use Import features…"));
        editFeatures(dataset);
    });
    auto* actSplit=action(trText("Разбить по классам…","Stratified split…"),[this]{
        require(!dataset.rows.empty(),trText("Таблица паттернов пуста","Pattern table is empty"));
        editSplit();
    });
    auto* actSave=action(trText("Сохранить набор…","Save dataset…"),[this] {
        require(!dataset.rows.empty(),trText("Таблица паттернов пуста","Pattern table is empty"));
        auto path=QFileDialog::getSaveFileName(this,trText("Набор","Dataset"),"patterns.json","JSON (*.json);;CSV (*.csv);;TSV (*.tsv)");
        if(path.isEmpty())return;
        if(!projectDirectory.isEmpty()){
            const QFileInfo target(path);
            for(const auto* name:{"patterns.json","training-settings.json"}){
                const QFileInfo owned(QDir(projectDirectory).filePath(name));
                require(target!=owned && !(target.dir()==owned.dir() && target.fileName()==owned.fileName()),
                        trText("Для этого файла используйте сохранение проекта. Для экспорта выберите другое имя.",
                               "Use Save project for this file. Choose a different name for export."));
            }
        }
        writeFile(path,path.endsWith(".json",Qt::CaseInsensitive)?
            QJsonDocument(encodeDataset(dataset)).toJson():tabular(dataset,1.,path.endsWith(".csv")?',':'\t'));
    });
    menu->addSeparator();
    auto* actCopy=action(trText("Копировать","Copy"),[this]{copy();},QKeySequence::Copy);
    action(trText("Вставить строки","Paste rows"),[this]{clipboardPaste();},QKeySequence::Paste)
        ->setProperty("helpTopic","training-data.html#rows");
    auto* actUndo=action(trText("Отменить правку","Undo edit"),[this] {
        if(undo.empty()) return;
        dataset=std::move(undo.back()); undo.pop_back(); display(table->currentRow()); emit changed();
    },QKeySequence::Undo);
    auto* actDup=action(trText("Дублировать","Duplicate"),[this,append] {
        const int r=table->currentRow();
        require(r>=0 && r<int(dataset.rows.size()),trText("Выбери строку паттерна","Select a pattern row"));
        auto row=dataset.rows.at(r); row.id=uniqueId(qs(row.id)+"-"); append(row);
    });
    auto* actMean=action(trText("Средний паттерн","Mean pattern"),[this,append] {
        auto sel=selection();
        require(!sel.empty(),trText("Выбери хотя бы одну строку","Select at least one row"));
        append(dataset.average(sel,uniqueId("mean-")));
    });
    auto* actJitter=action(trText("Разброс задержек…","Jitter…"),[this,append] {
        const int r=table->currentRow();
        require(r>=0 && r<int(dataset.rows.size()),trText("Выбери строку паттерна","Select a pattern row"));
        bool ok;
        auto radius=QInputDialog::getDouble(this,"Jitter",trText("Радиус, мс","Radius, ms"),1,0,1e5,5,&ok);
        if(!ok) return;
        auto seed=QInputDialog::getInt(this,"Jitter","Seed",42,0,2147483647,1,&ok);
        if(ok) append(dataset.jitter(r,radius*.001,seed,uniqueId("j"+QString::number(seed)+"-")));
    });
    QList<QAction*> rowActions{actCopy,actDup,actMean,actJitter};
    for(int delta : {-1,1})
        rowActions.append(action(delta<0?trText("Выше","Up"):trText("Ниже","Down"),[this,delta] {
            auto i=table->currentRow();
            if(i<0 || i+delta<0 || i+delta>=int(dataset.rows.size())) return;
            mutate([&](auto& d){std::swap(d.rows[i],d.rows[i+delta]);});
            selectRows({i+delta});
        }));
    auto* actInputs=action(trText("Число входов…","Number of inputs…"),[this] {
        require(!dataset.rows.empty(),trText("Таблица паттернов пуста","Pattern table is empty"));
        bool ok;
        const int n=QInputDialog::getInt(this,trText("Все строки","All rows"),trText("Включая калибровочный","Including calibration"),
            dataset.rows.empty()?5:int(dataset.rows.front().seconds.size()),2,1024,1,&ok);
        if(ok) mutate([&](auto& d){
            for(auto& row:d.rows) {
                double ref=row.seconds.back(); row.seconds.pop_back(); row.seconds.resize(n-1); row.seconds.push_back(ref); row.features.clear();
            }
        });
    });
    auto* actDel=action(trText("Удалить выбранные","Delete selected"),[this]{
        auto rows=selection();
        if(rows.empty())return;
        mutate([&](auto& d){ for(auto i=rows.rbegin();i!=rows.rend();++i) d.rows.erase(d.rows.begin()+*i);});
    },QKeySequence::Delete);
    rowActions.append(actDel);
    menu->addSeparator();
    for(int i=0;i<5;++i)
        rowActions.append(action(trText("Назначить • ","Assign • ")+(i<2?roles()[i]:splits()[i-2]),[this,i] {
            auto rows=selection();
            if(rows.empty())return;
            mutate([&](auto& d){ for(int r:rows) if(i<2) d.rows[r].role=Role(i); else d.rows[r].split=Split(i-2); });
            selectRows(rows);
        }));
    UContextHelp::assign("training-data.html#encoding",{actEncode,actSplit,actSave});
    UContextHelp::assign("training-data.html#rows",{actUndo,actInputs});
    for(auto* item:rowActions)item->setProperty("helpTopic","training-data.html#rows");
    connect(menu,&QMenu::aboutToShow,this,[this,actEncode,actSplit,actSave,actUndo,actInputs,rowActions]{
        const bool hasRows=!dataset.rows.empty();
        const bool hasSel=!selection().empty() && hasRows;
        actEncode->setEnabled(hasRows && !dataset.rows.front().features.empty());
        actSplit->setEnabled(hasRows);
        actSave->setEnabled(hasRows);
        actInputs->setEnabled(hasRows);
        actUndo->setEnabled(!undo.empty());
        for(auto* a:rowActions)a->setEnabled(hasSel);
    });
}

bool PatternDatasetWidget::eventFilter(QObject* obj,QEvent* ev)
{
    if(obj==delay && ev->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(ev)->key()==Qt::Key_Escape){
        syncSpike();return true;
    }
    return QWidget::eventFilter(obj,ev);
}
bool PatternDatasetWidget::detach(const SpikePattern& row)
{
    if(row.features.empty())return true;
    auto* modal=QApplication::activeModalWidget();
    QDialog confirm(modal?modal:this);
    confirm.setObjectName("detachPattern");
    confirm.setProperty("helpTopic","training-data.html#spikes");
    confirm.setWindowTitle(trText("Изменить задержки","Change delays"));
    QVBoxLayout layout(&confirm);
    auto* note=new QLabel(trText(
        "Паттерн %1. При ручном изменении задержек исходные признаки этой строки будут удалены. Ctrl+Z в таблице восстановит их.",
        "Pattern %1. Editing delays manually removes the source features from this row. Ctrl+Z in the table restores them.").arg(qs(row.id)));
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    layout.addWidget(note);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(trText("Изменить","Change"));
    auto* cancel=buttons->button(QDialogButtonBox::Cancel);
    cancel->setText(trText("Отмена","Cancel"));
    layout.addWidget(buttons);
    // Set the default after reparenting the button box into the dialog.
    auto* apply=buttons->button(QDialogButtonBox::Ok);
    apply->setAutoDefault(false);apply->setDefault(false);
    cancel->setDefault(true);cancel->setFocus();
    connect(buttons,&QDialogButtonBox::accepted,&confirm,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&confirm,&QDialog::reject);
    return confirm.exec()==QDialog::Accepted;
}
void PatternDatasetWidget::setReadOnly(bool ro)
{
    readOnly=ro;
    table->setEditTriggers(ro?QAbstractItemView::NoEditTriggers:
        (QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed|QAbstractItemView::AnyKeyPressed));
    const auto roTip=trText("Редактирование заблокировано (идёт расчёт или активен исторический протокол). Останови расчёт или нажми «Исследовать свободно».",
                            "Editing is locked during calculation or historical protocol. Stop the run or click Explore freely.");
    const bool hasSelection=!selection().empty();
    for(auto id:{"addPattern","editPattern","datasetMenu"})
        if(auto* b=findChild<QPushButton*>(id)){
            if(b->property("baseTip").isNull())b->setProperty("baseTip",b->toolTip());
            b->setEnabled(!ro && (QString(id)!="editPattern" || hasSelection));
            b->setToolTip(ro?roTip:b->property("baseTip").toString());
        }
    if(applyDelay){
        if(applyDelay->property("baseTip").isNull())applyDelay->setProperty("baseTip",applyDelay->toolTip());
        applyDelay->setToolTip(ro?roTip:applyDelay->property("baseTip").toString());
    }
    syncSpike();
}
void PatternDatasetWidget::syncSpike()
{
    delay->setProperty("invalidDelay",false);
    delay->setAccessibleDescription({});
    const int i=spikeInput->currentIndex();
    const bool ok=i>=0 && spikeRow->currentIndex()>=0;
    delay->setEnabled(ok && !readOnly);applyDelay->setEnabled(ok && !readOnly);
    raster->highlight(spikeRow->currentIndex(),i);
    if(!ok){delay->clear();return;}
    const auto& row=dataset.rows.at(spikeRow->currentData().toInt());
    const double v=row.seconds.at(i);
    spikeRow->setToolTip(trText("Паттерн ","Pattern ")+qs(row.id));
    spikeInput->setToolTip(i+1==int(row.seconds.size())?trText("Калибровочный вход","Calibration input"):
        trText("Вход ","Input ")+QString::number(i+1));
    delay->setText(num(v/scale(),17));
    delay->setCursorPosition(0);
    delay->setToolTip(trText("Задержка","Delay")+" • "+num(v/scale(),17)+" "+units->currentText()+
        trText("\nОценка по сетке, мс • ","\nGrid estimate, ms • ")+num(std::round(v/step)*step*1000,12));
}
void PatternDatasetWidget::changeSpike(int input,double value)
{
    if(readOnly || input<0 || spikeRow->currentIndex()<0)return;
    int i=spikeRow->currentData().toInt();
    require(qIsFinite(value) && value>=0,trText("Задержка должна быть неотрицательной","Delay must be nonnegative"));
    const auto& row=dataset.rows.at(i);
    if(value==row.seconds.at(input) || !detach(row)){syncSpike();return;}
    mutate([&](auto& data){auto& changed=data.rows.at(i);changed.seconds.at(input)=value;changed.features.clear();});
}
void PatternDatasetWidget::act(const std::function<void()>& fn)
{
    if(readOnly)return;
    try {fn();} catch (const std::exception& e){alert(this,e);}
}
void PatternDatasetWidget::setStep(double seconds)
{
    if(seconds>0 && step!=seconds){step=seconds;display(table->currentRow());}
}
double PatternDatasetWidget::scale() const
{
    return units->currentIndex()==0?.001:units->currentIndex()==1?1.:step;
}
std::string PatternDatasetWidget::uniqueId(QString prefix) const
{
    for(int i=1;;++i)
    {
        const auto candidate=(prefix+QString::number(i)).toStdString();
        if(std::none_of(dataset.rows.begin(),dataset.rows.end(),[&](const auto& r){return r.id==candidate;}))
            return candidate;
    }
}
void PatternDatasetWidget::mutate(const std::function<void(PatternDataset&)>& fn)
{
    auto updated=dataset;
    fn(updated);
    replace(updated);
}
void PatternDatasetWidget::replace(const PatternDataset& data,bool undoable)
{
    data.validate(false);
    if(undoable)
    {
        if(undo.size()==40) undo.erase(undo.begin());
        undo.push_back(std::move(dataset));
    }
    else undo.clear();
    dataset=data;
    display(undoable?table->currentRow():0);
    emit changed();
}
namespace
{
constexpr auto patternMime="application/x-nmsdk-patterns+json";

QString splitSummary(const PatternDataset& data,bool details=false)
{
    QStringList rows[3];
    for(const auto& r:data.rows)rows[int(r.split)].append(qs(r.id));
    const auto names=splits();
    QStringList lines;
    for(int i=0;i<3;++i){
        QString line=names.at(i)+" "+QString::number(rows[i].size());
        if(details && !rows[i].isEmpty())line+="  •  "+rows[i].join(", ");
        lines.append(line);
    }
    return lines.join(details?"\n":"  /  ");
}
QString splitChanges(const PatternDataset& current,const PatternDataset& next,bool details=false)
{
    return trText("Сейчас  •  ","Current  •  ")+splitSummary(current,details)+"\n"+
           trText("После импорта  •  ","After import  •  ")+splitSummary(next,details);
}
bool decodeDelays(QWidget* parent,const QByteArray& bytes,double scale,PatternDataset& data,DatasetImport& info)
{
    const auto first=QString::fromUtf8(bytes).trimmed().section('\n',0,0);
    double tick=0;
    if(first.startsWith("id",Qt::CaseInsensitive) && first.contains(QRegularExpression("_ticks(?=[,;\\s]|$)"))){
        bool ok=false;
        tick=.001*QInputDialog::getDouble(parent,trText("Импорт тактов","Import ticks"),
            trText("Шаг исходного канала, мс","Source channel period, ms"),.5,.001,1000,9,&ok);
        if(!ok)return false;
    }
    data=decodeDataset(bytes,scale,false,&info,tick);
    return true;
}
}
bool previewPatternImport(QWidget* parent,const QByteArray& bytes,double scale,PatternDataset& current)
{
    PatternDataset next;
    DatasetImport info;
    if(!decodeDelays(parent,bytes,scale,next,info))return false;
    QMessageBox preview(QMessageBox::Question,trText("Импорт паттернов","Import patterns"),
        splitChanges(current,next),QMessageBox::Ok|QMessageBox::Cancel,parent);
    preview.setObjectName("importPreview");
    preview.setTextFormat(Qt::PlainText);
    preview.setInformativeText(trText("Единица исходных задержек • %1 мс. Разверни подробности для сверки ID.",
        "Source delay unit • %1 ms. Expand details to review IDs.").arg(num(1000*info.secondsPerUnit,12)));
    preview.setDetailedText(splitChanges(current,next,true));
    if(preview.exec()!=QMessageBox::Ok)return false;
    current=std::move(next);
    return true;
}
void PatternDatasetWidget::openFile(const QString& path,bool raw)
{
    DatasetImport info;
    auto data=decodeDataset(readFile(path),scale(),raw,&info);
    if(raw) editFeatures(std::move(data),!info.explicitSplit);
    else replace(data);
}
void PatternDatasetWidget::display(int row)
{
    auto keep=selection();
    QSignalBlocker block(table);
    table->setUpdatesEnabled(false);
    table->clearContents();
    QStringList headers{"ID",trText("Класс","Class"),trText("Роль","Role"),trText("Выборка","Split")};
    const int width=dataset.rows.empty()?0:int(dataset.rows[0].seconds.size());
    for(int i=0;i<width;++i) headers<<(i+1==width?trText("Калибр.","Cal."):QString("t%1").arg(i+1));
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->setRowCount(int(dataset.rows.size()));
    for(int r=0;r<table->rowCount();++r)
    {
        auto& pattern=dataset.rows[r];
        cell(table,r,0,qs(pattern.id),true);
        cell(table,r,1,qs(pattern.label),true);
        cell(table,r,2,roles()[int(pattern.role)],true);
        cell(table,r,3,splits()[int(pattern.split)],true);
        for(int j=0;j<width;++j)
        {
            double t=pattern.seconds[j];
            cell(table,r,j+4,num(t/scale(),10),true);
            table->item(r,j+4)->setToolTip(num(t,17)+" s → "+num(std::round(t/step)*step*1000,10)+" ms");
        }
    }
    const int widths[]={58,62,107,102};
    for(int i=0;i<table->columnCount();++i) table->setColumnWidth(i,qMax(i<4?widths[i]:96,table->horizontalHeader()->sectionSizeHint(i)));
    table->setUpdatesEnabled(true);
    if(table->rowCount()>0)
    {
        const int chosen=std::clamp(row,0,table->rowCount()-1);
        table->setCurrentCell(chosen,0);
        table->selectRow(chosen);
        if(keep.size()>1 && row>=0 && keep.back()<table->rowCount()){
            table->clearSelection();
            for(int i:keep)table->selectionModel()->select(table->model()->index(i,0),
                QItemSelectionModel::Rows|QItemSelectionModel::Select);
        }
    }
    preview();
}
std::vector<int> PatternDatasetWidget::selection() const
{
    std::vector<int> result;
    for(auto& row:table->selectionModel()->selectedRows()) result.push_back(row.row());
    std::sort(result.begin(),result.end());
    return result;
}
void PatternDatasetWidget::selectRows(const std::vector<int>& rows)
{
    QSignalBlocker block(table);
    table->clearSelection();
    if(!rows.empty()) table->setCurrentCell(rows.front(),0);
    for(auto r:rows) table->selectionModel()->select(table->model()->index(r,0),
        QItemSelectionModel::Rows|QItemSelectionModel::Select);
    preview();
    emit picked();
}
void PatternDatasetWidget::preview()
{
    auto indices=selection();
    std::vector<SpikePattern> rows;
    for(int i:indices) if(i>=0 && i<int(dataset.rows.size())) rows.push_back(dataset.rows[i]);
    raster->showRaster(rows,step);
    const auto id=spikeRow->currentText();
    const int input=spikeInput->currentIndex();
    QSignalBlocker a(spikeRow),b(spikeInput);
    spikeRow->clear();spikeInput->clear();
    for(auto i:indices)spikeRow->addItem(qs(dataset.rows[i].id),i);
    if(!rows.empty()){
        spikeRow->setCurrentIndex(std::max(0,spikeRow->findText(id)));
        const int n=int(rows.front().seconds.size());
        for(int i=1;i<=n;++i)spikeInput->addItem(i==n?trText("Кал.","Cal."):QString::number(i));
        if(n)spikeInput->setCurrentIndex(std::clamp(input,0,n-1));
    }
    syncSpike();
    if(auto* edit=findChild<QPushButton*>("editPattern"))edit->setEnabled(!readOnly && !rows.empty());
    status->setStyleSheet({});
    int counts[3]={};
    for(auto& row:dataset.rows) ++counts[int(row.split)];
    status->setText(trText("Выбрано %1 из %2   •   Обучение %3   /   Калибровка %4   /   Тест %5",
                           "%1 of %2 selected   •   Train %3   /   Calibration %4   /   Test %5")
        .arg(rows.size()).arg(dataset.rows.size()).arg(counts[0]).arg(counts[1]).arg(counts[2]));
    try {dataset.validate(); status->setStyleSheet({});}
    catch (const std::exception& e) {status->setText(QString::fromUtf8(e.what()));status->setStyleSheet("color:#b75025");}
}
void PatternDatasetWidget::copy()
{
    PatternDataset selected;
    for(auto i:selection()) selected.rows.push_back(dataset.rows.at(i));
    auto* mime=new QMimeData;
    mime->setText(QString::fromUtf8(tabular(selected,scale())));
    mime->setData(patternMime,QJsonDocument(encodeDataset(selected)).toJson(QJsonDocument::Compact));
    QApplication::clipboard()->setMimeData(mime);
}
void PatternDatasetWidget::clipboardPaste()
{
    const auto* mime=QApplication::clipboard()->mimeData();
    require(mime && (mime->hasFormat(patternMime) || mime->hasText()),trText("Буфер обмена пуст","Clipboard is empty"));
    PatternDataset added;
    DatasetImport info;
    if(mime->hasFormat(patternMime))added=decodeDataset(mime->data(patternMime));
    else if(!decodeDelays(this,mime->text().toUtf8(),scale(),added,info))return;
    require(!added.rows.empty(),trText("В буфере обмена не найдено строк паттернов","No pattern rows found in clipboard"));
    mutate([&](auto& all){
        int next=1;
        for(auto& row:added.rows)
        {
            while(std::any_of(all.rows.begin(),all.rows.end(),[&](auto& r){return r.id==row.id;}))
                row.id="P"+std::to_string(next++);
            all.rows.push_back(row);
        }
    });
    selectRows({int(dataset.rows.size()-added.rows.size())});
}

void PatternDatasetWidget::editRow(int index)
{
    if(index<0 || index>=int(dataset.rows.size())) return;
    auto row=dataset.rows[index];
    QDialog d(this);
    d.setObjectName("spikePatternEditor");d.setProperty("helpTopic","training-data.html#spikes");
    d.setWindowTitle(trText("Времена импульсов","Spike times")+" • "+qs(row.id));
    d.resize(590,480);
    auto* layout=new QVBoxLayout(&d);
    auto* top=new QHBoxLayout;
    auto* id=new QLineEdit(qs(row.id));
    auto* label=new QLineEdit(qs(row.label));
    auto* role=choice("patternRole",roles()); role->setCurrentIndex(int(row.role));
    auto* split=choice("patternSplit",splits()); split->setCurrentIndex(int(row.split));
    top->addWidget(new QLabel("ID")); top->addWidget(id); top->addWidget(new QLabel(trText("Класс","Class")));
    top->addWidget(label); top->addWidget(role); top->addWidget(split);
    layout->addLayout(top);
    auto* graph=new TrainingPlot("individualRaster");
    graph->showRaster({row},step);
    layout->addWidget(scroller(graph),1);
    auto* values=grid("inputDelays",{trText("Вход","Input"),units->currentText(),trText("Такт","Tick"),
                                    trText("Оценка на сетке, мс","Grid estimate, ms")});
    layout->addWidget(values,1);
    values->setRowCount(int(row.seconds.size()));
    values->verticalHeader()->hide();
    auto refresh=[&](int i) {
        QSignalBlocker block(values);
        double t=row.seconds[i];
        cell(values,i,0,i+1==values->rowCount()?trText("Калибровка","Calibration"):QString::number(i+1));
        cell(values,i,1,num(t/scale(),17),true);
        cell(values,i,2,num(std::round(t/step)));
        cell(values,i,3,num(1000*std::round(t/step)*step,12));
        graph->showRaster({row},step);
    };
    for(int i=0;i<values->rowCount();++i) refresh(i);
    values->resizeColumnsToContents();
    graph->picked=[&](int,int i){values->setCurrentCell(i,1);};
    connect(values,&QTableWidget::currentCellChanged,&d,[graph](int i,int,int,int){graph->highlight(0,i);});
    graph->moved=[&](int i,double t){ row.seconds[i]=t;refresh(i); };
    connect(values,&QTableWidget::cellChanged,&d,[&](int i,int col) {
        if(col!=1) return;
        act([&]{
            auto t=number(values->item(i,1)->text())*scale();
            require(t>=0,trText("Задержка должна быть неотрицательной","Delay must be nonnegative"));
            row.seconds[i]=t;
        });
        QTimer::singleShot(0,&d,[&,i]{refresh(i);});
    });
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&d,[&]{
        act([&]{
            row.id=id->text().trimmed().toStdString(); row.label=label->text().trimmed().toStdString();
            row.role=Role(role->currentIndex()); row.split=Split(split->currentIndex());
            if(row.seconds!=dataset.rows[index].seconds){
                if(!detach(row)) return;
                row.features.clear();
            }
            mutate([&](auto& data){data.rows[index]=row;});
            d.accept();
        });
    });
    connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    d.exec();
}
void PatternDatasetWidget::editSplit()
{
    bool ok;
    auto cal=QInputDialog::getInt(this,trText("Разбиение","Split"),trText("Калибровка, %","Calibration, %"),20,0,99,1,&ok);
    if(!ok) return;
    auto test=QInputDialog::getInt(this,trText("Разбиение","Split"),trText("Тест, %","Test, %"),std::min(20,99-cal),0,99-cal,1,&ok);
    if(!ok) return;
    int seed=QInputDialog::getInt(this,trText("Разбиение","Split"),"Seed",42,0,2147483647,1,&ok);
    if(ok) mutate([&](auto& d){
        d.stratify(.01*cal,.01*test,seed);
        if(!d.profile.minimum.empty())
        {
            d.profile.fit(d.rows);
            for(auto& row:d.rows) row.seconds=d.profile.encode(row.features);
        }
        d.validate();
    });
}

QString spikePrototypeHint()
{
    return trText("NSpikeClassifier обучается на одном основном паттерне каждого класса. "
                  "Другие примеры оставь для калибровки и теста. Для нескольких прототипов выбери NClassifier.",
                  "NSpikeClassifier trains on one target per class. "
                  "Keep other examples for calibration or testing. For multiple prototypes choose NClassifier.");
}

void requireSpikePrototypes(const PatternDataset& data)
{
    QSet<QString> labels;
    for(const auto& row:data.rows){
        if(row.role!=Role::Target || row.split!=Split::Train)continue;
        const QString label=qs(row.label);
        require(!label.trimmed().isEmpty(),trText("Укажи класс обучающей строки ","Set the class for training row ")+qs(row.id));
        if(labels.contains(label))
            throw std::invalid_argument((trText("Повторяется класс %1 в обучении. ",
                                                "Duplicate training class %1. ").arg(label)+spikePrototypeHint()).toStdString());
        labels.insert(label);
    }
    require(!labels.isEmpty(),trText("Нет основных обучающих строк. ","No training targets. ")+spikePrototypeHint());
}

void PatternDatasetWidget::editFeatures(PatternDataset data,bool autoSplit)
{
    if(previewFeatureEncoding(this,dataset,data,autoSplit))replace(data);
}

bool previewFeatureEncoding(QWidget* parent,const PatternDataset& current,PatternDataset& data,bool autoSplit)
{
    auto& p=data.profile;
    if(autoSplit)data.stratify(.2,.2,42);
    if(p.minimum.empty()) {p.calibration=.2; p.clamp=true;}
    p.fit(data.rows);
    QDialog dialog(parent);
    dialog.setObjectName("featureEncoding");dialog.setProperty("helpTopic","training-data.html#encoding");
    dialog.setWindowTitle(trText("Кодирование признаков","Feature encoding"));
    dialog.resize(640,485);
    auto* layout=new QVBoxLayout(&dialog);
    auto* info=new QLabel(trText("Границы вычислены на обучающей выборке. Для обратной шкалы поменяй времена местами. Постоянный признак попадает в середину интервала.",
                                "Training bounds only. Swap times to reverse the scale. Constant features use the midpoint."));
    info->setWordWrap(true);
    layout->addWidget(info);
    auto* previewSplit=new QLabel((autoSplit?
        trText("Автоматическое разбиение 60/20/20 • ","Automatic 60/20/20 split • "):
        trText("Разбиение сохранено • ","Existing split retained • "))+splitChanges(current,data));
    previewSplit->setObjectName("featureSplitPreview");
    previewSplit->setWordWrap(true);
    layout->addWidget(previewSplit);
    auto* ids=new QPushButton(trText("Сверить ID выборок…","Review split IDs…"));
    UContextHelp::assign("training-data.html#ticks",{ids,previewSplit});
    QObject::connect(ids,&QPushButton::clicked,&dialog,[&]{
        QMessageBox detail(QMessageBox::Information,trText("Выборки","Splits"),splitChanges(current,data),
                           QMessageBox::Ok,&dialog);
        detail.setDetailedText(splitChanges(current,data,true));
        detail.exec();
    });
    layout->addWidget(ids);
    auto* ranges=grid("featureRanges",{"Min","Max",trText("При min, мс","At min, ms"),trText("При max, мс","At max, ms")});
    ranges->setRowCount(int(p.first.size()));
    for(int i=0;i<ranges->rowCount();++i)
    {
        cell(ranges,i,0,num(p.minimum[i])); cell(ranges,i,1,num(p.maximum[i]));
        cell(ranges,i,2,num(p.first[i]*1000,17),true); cell(ranges,i,3,num(p.last[i]*1000,17),true);
    }
    layout->addWidget(ranges);
    auto* clamp=new QCheckBox(trText("Ограничивать выбросы границами обучения","Clamp outside training range"));
    clamp->setChecked(p.clamp);
    auto* ref=new QLineEdit(num(p.calibration*1000,17));
    auto* form=new QFormLayout;
    form->addRow(trText("Калибровочный импульс, мс","Calibration spike, ms"),ref);
    layout->addLayout(form); layout->addWidget(clamp);
    auto* preview=new QLabel;
    preview->setWordWrap(true);
    layout->addWidget(preview);
    auto apply=[&]{
        p.calibration=number(ref->text())*.001;p.clamp=clamp->isChecked();
        for(int i=0;i<ranges->rowCount();++i)
        {
            p.first[i]=number(ranges->item(i,2)->text())*.001;
            p.last[i]=number(ranges->item(i,3)->text())*.001;
        }
        for(auto& row:data.rows) row.seconds=p.encode(row.features);
        QStringList delays;
        for(auto v:data.rows.at(0).seconds) delays<<num(v*1000);
        preview->setText(qs(data.rows[0].id)+" → "+delays.join("  ·  ")+" ms");
    };
    auto updatePreview=[&]{try{apply();}catch(const std::exception& e){preview->setText(QString::fromUtf8(e.what()));}};
    QObject::connect(ref,&QLineEdit::textChanged,&dialog,updatePreview);
    QObject::connect(clamp,&QCheckBox::toggled,&dialog,updatePreview);
    QObject::connect(ranges,&QTableWidget::cellChanged,&dialog,updatePreview);
    updatePreview();
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        try {apply();data.validate();dialog.accept();}
        catch(const std::exception& e){alert(&dialog,e);}
    });
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    layout->addWidget(buttons);
    return dialog.exec()==QDialog::Accepted;
}
}
