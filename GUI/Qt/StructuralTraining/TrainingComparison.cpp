#include "TrainingComparison.h"
#include <cmath>

namespace NMSDK::structural::ui {
namespace {
QString display(const QJsonValue& value){
    if(value.isArray()){
        QStringList items;
        for(auto item:value.toArray())items.append(display(item));
        return items.join(" ");
    }
    if(value.isDouble())return QString::number(value.toDouble(),'g',8);
    return value.toVariant().toString();
}
template<typename T> QJsonArray array(const std::vector<T>& values){
    QJsonArray a;for(auto v:values)a.append(v);return a;
}
QString delta(const QJsonValue& value,const QJsonValue& ref){
    if(value.isDouble() && ref.isDouble())return QString::number(value.toDouble()-ref.toDouble(),'g',6);
    auto a=value.toArray(),b=ref.toArray();
    if(a.isEmpty()||a.size()!=b.size())return {};
    QStringList items;
    for(int i=0;i<a.size();++i)items.append(delta(a[i],b[i]));
    return items.join(" ");
}
QJsonObject reference(const QJsonObject& study,QString kind){
    QJsonObject result;
    for(auto ref:study["references"].toArray()){
        if(ref.toObject()["kind"]!=kind)continue;
        for(auto obj:ref.toObject()["values"].toArray()){
            auto m=obj.toObject();
            result[m["key"].toString()]=m["value"];
        }
    }
    return result;
}
QVector<double> asSeries(QJsonValue v){
    QVector<double> data;for(auto i:v.toArray())data.append(i.toDouble());return data;
}
}
void writeLearnerModes(QJsonObject& values,const TrainingConfiguration& config)
{
    if(config.refinedSynapseLock)values["RefinedSynapseLock"]=*config.refinedSynapseLock;
    if(config.discreteStart)values["UseDiscreteStart"]=*config.discreteStart;
}
QString learnerModeText(const TrainingConfiguration& c)
{
    auto state=[](const std::optional<bool>& enabled){
        if(!enabled)return trText("не записано","not recorded");
        return *enabled?trText("вкл.","on"):trText("выкл.","off");
    };
    QString text=trText("Фиксация синапсов • %1, дискретный старт • %2",
                        "Refined synapse lock • %1, discrete start • %2")
        .arg(state(c.refinedSynapseLock),state(c.discreteStart));
    if(c.preset && c.discreteStart.value_or(false))
        text+=trText(" (пропущен из-за начального приближения)"," (skipped for the analytical preset)");
    return text;
}
bool comparableModes(const ExperimentResult& a,const ExperimentResult& b)
{
    if(a.backend!=b.backend || a.config.compatibility!=b.config.compatibility)return false;
    if(a.backend!="NNeuronLearner")return true;
    return a.config.refinedSynapseLock && a.config.discreteStart &&
        a.config.refinedSynapseLock==b.config.refinedSynapseLock && a.config.discreteStart==b.config.discreteStart;
}
QJsonObject conditions(const TrainingRequest& r,const PatternDataset& dataset,int protocol,const SessionView& v){
    auto c=r.config;
    QJsonObject input=encodeDataset(dataset);
    auto hash=QCryptographicHash::hash(QJsonDocument(input).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256);
    QJsonObject o{{"step",c.step},{"frequency",c.frequency},{"delay",c.delay},{"width",c.pulseLength},{"amplitude",c.amplitude},
        {"threshold",c.threshold},{"outputThreshold",c.outputThreshold},{"trainingThreshold",c.trainingThreshold},
        {"R",c.resistance},{"R+",c.addedResistance},{"weight",c.weight},{"Rm",c.membraneResistance},{"C",c.capacitance},
        {"normalization",c.normalization},{"tolerance",c.tolerance},{"maxSynapses",c.maxSynapses},{"maxLength",c.maxLength},
        {"HistoricalCompatibility",c.compatibility},{"lateral",c.lateral},{"learner",c.learner},{"protocol",protocol},{"initial",int(r.initial)},
        {"dataset",QString::fromLatin1(hash.toHex())}};
    writeLearnerModes(o,c);
    if(r.initial==Initial::Manual){
        o["D"]=array(r.lengths);o["S"]=array(r.synapses);
    }else if(r.initial==Initial::Existing && !v.structures.empty()){
        o["D"]=array(v.structures.front().lengths);o["S"]=array(v.structures.front().synapses);
    }
    return o;
}
QStringList deviations(const QJsonObject& base,const QJsonObject& actual){
    QStringList errors;
    for(const auto key:{"RefinedSynapseLock","UseDiscreteStart"}){
        if(base.contains(key)!=actual.contains(key))
            errors.append(QString(key)+trText(" • не записано"," • not recorded"));
    }
    if(!base.contains("HistoricalCompatibility") && actual["HistoricalCompatibility"].toInt()!=0)
        errors.append("HistoricalCompatibility");
    for(auto it=base.constBegin();it!=base.constEnd();++it){
        auto v=actual.value(it.key());
        if(v.isUndefined() && (it.key()=="RefinedSynapseLock" || it.key()=="UseDiscreteStart"))continue;
        if(v==it.value())continue;
        if(v.isDouble() && it.value().isDouble() && qFuzzyCompare(v.toDouble(),it.value().toDouble()))continue;
        errors.append(it.key()=="dataset"?trText("набор паттернов","dataset"):
            it.key()+" "+display(it.value())+" → "+display(v));
    }
    return errors;
}
QJsonObject epochResult(int epoch,const QJsonArray& bits,const QJsonArray& lengths,const QJsonArray& synapses){
    require(bits.size()==150 && lengths.size()==5 && synapses.size()==5,"Incomplete Iris trial");
    int fp=0,fn=0;
    for(int i=0;i<150;++i){
        auto bit=bits[i].toInt(-1);require(bit==0 || bit==1,"Invalid response");
        if(i>=50 && i<100)fn+=!bit;else fp+=bit;
    }
    return {{"epoch",epoch},{"D",lengths},{"S",synapses},{"bits",bits},{"fp",fp},{"fn",fn},
            {"errors",fp+fn},{"51",bits[50]},{"61",bits[60]}};
}

experiments::ComparisonData compareStudy(const SavedExperiment& run){
    using experiments::ComparisonPlot;
    experiments::ComparisonData out;
    auto study=run.study;
    auto published=reference(study,"paper"),archive=reference(study,"archive"),control=reference(study,"control");
    auto labels=study["metrics"].toObject();
    // The catalog and older saved studies carry Russian metric names.
    // Localize by stable key when rendering, without rewriting the study.
    if(trText("ru","en")=="en"){
        labels={{"D","Dendrite lengths"},{"S","Synapses"},{"seconds","Training, s"},
                {"steps","Iterations"},{"effective","Effective steps"},{"tail","Final phase"},
                {"max_ms","Peak shift, ms"},{"error_pct","Amplitude error, %"},
                {"errors","Errors"},{"fp","False positives"},{"fn","Misses"},
                {"correct","Correct"},{"wrong","Incorrect"},{"silent","No response"},
                {"multiple","Multiple classes"},{"n","Tested"},{"spikes","Spikes"},
                {"series","Errors by stage"},{"first_effective","Effective steps for the first prototype"}};
    }
    auto& r=run.result;
    bool native=study["action"]=="epochs";
    auto changes=deviations(study["baseline"].toObject(),run.conditions);
    if(run.subject=="NNeuronLearner" && (!r.config.refinedSynapseLock || !r.config.discreteStart))
        changes.append(learnerModeText(r.config));
    bool comparable=changes.isEmpty() && !run.conditions.isEmpty();
    out.note=changes.isEmpty()?trText("Δ относительно контрольного расчёта. Пустая ячейка означает отсутствие данных.",
        "Δ from the control run. A blank cell indicates missing data."):
        trText("Условия изменены. Различия ","Changed conditions. Differences ")+changes.join(", ");
    if(native){
        out.columns=QStringList{trText("Этап","Stage"),trText("Статья","Paper"),trText("Контроль","Control"),
            trText("Консоль","Console"),trText("Виджет","Interactive"),"Δ","FP","FN","№ 51","№ 61","D","S",
            trText("D контроля","Control D"),trText("S контроля","Control S"),trText("Δ ответов","Different bits"),
            trText("№ 51 контр.","#51 ref."),trText("№ 61 контр.","#61 ref.")};
        const auto authorStages=study["authorStages"].toArray();
        const bool fromUnit=study["fromUnit"].toBool();
        if(fromUnit){
            out.columns[2]=trText("Архив","Archive");
            out.columns[12]=trText("D архива","Archive D");
            out.columns[13]=trText("S архива","Archive S");
            if(changes.isEmpty())out.note=study["protocol"].toInt()==5?
                trText("Средний паттерн. У авторов доступны только итоговые ошибки.",
                       "Mean pattern. Only aggregate errors were published."):
                trText("Обучение с нуля. Δ относительно архивных данных.",
                       "Cold start. Differences relative to archived data.");
        }
        if(!authorStages.isEmpty() && !fromUnit)
            out.columns<<trText("D авторов","Author D")<<trText("S авторов","Author S")
                       <<trText("Δ ответов со статьёй","Different vs. authors");
        if(study["reconstruction"]=="activity")
            out.note+=trText(" Контроль старой загрузки. На первом дендрите должны работать только синапсы 1–4.",
                             " Legacy load control. Only synapses 1–4 on branch 1 should be active.");
        if(study["reconstruction"]=="timing" && changes.isEmpty())
            out.note=trText("Стимулы учитывают время передачи. Δ относительно авторских данных.",
                            "Stimuli include propagation delays. Δ relative to author records.");
        if(study["reconstruction"]=="shape")
            out.note+=trText(" Архивный этап %1. Контроль — авторские ответы. Выполняется только распознавание.",
                             " Archive stage %1. Reference is the authors' response vector. Recognition only.")
                             .arg(study["sourceStage"].toInt());
        auto series=published["series"].toArray(),baseline=control["series"].toArray();
        if(series.isEmpty()){series.append(published["errors"]);baseline.append(control["errors"]);}
        auto table=run.stages,other=run.console;
        ComparisonPlot graph{trText("Ошибки на выборке Iris по этапам","Iris errors per stage"),
            {out.columns[1],out.columns[2]}, {asSeries(series),asSeries(baseline)}};
        for(auto pair:{qMakePair(other,3),qMakePair(table,4)}){
            if(pair.first.isEmpty())continue;
            QVector<double> values;
            for(auto epoch:pair.first)values.push_back(epoch.toObject()["errors"].toDouble());
            graph.series.append(values);graph.names.append(out.columns[pair.second]);
        }
        if(series.size()>1)out.plots.append(graph);
        else if(study["recorded"].toArray().isEmpty()){
            // A published confusion matrix is not a per-object reference.
            ComparisonPlot totals{trText("Ошибки · 1 ложные, 2 пропуски","Errors · 1 false positives, 2 misses"),{},{}};
            auto first=[](const QJsonArray& rows){return rows.isEmpty()?QJsonObject{}:rows.first().toObject();};
            for(auto pair:{qMakePair(control,2),qMakePair(first(other),3),qMakePair(first(table),4)}){
                if(!pair.first["fp"].isDouble() || !pair.first["fn"].isDouble())continue;
                totals.names<<out.columns[pair.second];
                totals.series<<QVector<double>{pair.first["fp"].toDouble(),pair.first["fn"].toDouble()};
            }
            out.plots.append(totals.names.isEmpty()?graph:totals);
        }
        bool match=true;
        int compared=0, identical=0, matchedAnswers=0;
        for(int i=0;i<series.size();++i){
            auto a=table.at(i).toObject(),b=other.at(i).toObject(),m=a.isEmpty()?b:a;
            if(!a.isEmpty()&&!b.isEmpty())match&=a==b;
            const auto records=study["recorded"].toArray();
            const auto prior=i<records.size()?records.at(i).toObject():QJsonObject{};
            const auto bits=prior["bits"].toString();
            QString n;
            if(comparable && bits.size()==150 && m["bits"].toArray().size()==150){
                int different=0;
                for(int j=0;j<150;++j)different+=bits[j].digitValue()!=m["bits"].toArray().at(j).toInt();
                n=QString::number(different);
                ++compared;
                if(m["D"]==prior["D"] && m["S"]==prior["S"])++identical;
                matchedAnswers+=150-different;
            }
            const auto responses=m["bits"].toArray();
            if(series.size()==1 && bits.size()==150){
                ComparisonPlot errors{trText("Накопленные ошибки по номеру Iris · 51–100 целевые",
                    "Cumulative errors by Iris ID · 51–100 positive"),{},{}};
                auto curve=[&](QString label,const QString& decisions){
                    if(decisions.size()!=150)return;
                    QVector<double> counts;
                    int count=0;
                    for(int j=0;j<150;++j){
                        count+=decisions.at(j).digitValue()!=int(j>=50 && j<100);
                        counts<<count;
                    }
                    errors.names<<label;
                    errors.series<<counts;
                };
                curve(out.columns[2],bits);
                for(auto pair:{qMakePair(b,3),qMakePair(a,4)}){
                    QString decisions;
                    for(auto value:pair.first["bits"].toArray())decisions+=QString::number(value.toInt());
                    curve(out.columns[pair.second],decisions);
                }
                out.plots.append(errors);
            }
            out.rows.append({QString::number(study["sourceStage"].toInt(i+1)),display(series[i]),display(baseline[i]),display(b["errors"]),
                display(a["errors"]),comparable?delta(m["errors"],baseline[i]):QString{},display(m["fp"]),display(m["fn"]),
                display(m["51"]),display(m["61"]),display(m["D"]),display(m["S"]),display(prior["D"]),
                display(prior["S"]),n,bits.mid(50,1),bits.mid(60,1)});
            if(!authorStages.isEmpty() && !fromUnit){
                const auto source=authorStages.at(i).toObject();
                auto sourceBits=source["bits"].toString();
                QString diff;
                if(comparable && sourceBits.size()==150 && responses.size()==150){
                    int changed=0;
                    for(int j=0;j<150;++j)changed+=sourceBits.at(j).digitValue()!=responses.at(j).toInt();
                    diff=QString::number(changed);
                }
                out.rows.last()<<display(source["D"])<<display(source["S"])<<diff;
            }
        }
        if(fromUnit && compared)
            out.note+=trText(" Совпало структур %1/%2, ответов %3/%4."," Matching structures %1/%2, responses %3/%4.")
                .arg(identical).arg(compared).arg(matchedAnswers).arg(150*compared);
        if(!table.isEmpty() && !other.isEmpty())out.note+=
            (match?trText(" Совпали структура и ответы общих этапов, всего "," Matching graphs and responses across shared stages "):
                   trText(" Расхождение ответов или структуры. Общих этапов "," Response or structure mismatch. Shared stages "))+QString::number(qMin(table.size(),other.size()));
        if(study["consoleStopped"].toBool())
            out.note+=trText(" Консоль остановлена. Получено %1 из %2 ответов. В таблице только полные этапы.",
                             " Console stopped. Received %1 of %2 responses. Only complete stages are in the table.")
                .arg(150*other.size()+study["consolePartial"].toArray().size()).arg(150*study["stages"].toInt());
        const int partial=study["partial"].toArray().size();
        if(partial)out.note+=trText(" Этап %1 прерван после %2 из 150 ответов.",
            " Stage %1 stopped after %2 of 150 responses.").arg(table.size()+1).arg(partial);
        const auto old=study["recorded"].toArray();
        if(!old.isEmpty()){
            ComparisonPlot prior{trText("Контроль · сохранение реакций","Control · retention"),{"№ 51","№ 61"},{{},{}}};
            for(auto obj:old){
                const auto bits=obj.toObject()["bits"].toString();
                if(bits.size()!=150)continue;
                prior.series[0]<<bits[50].digitValue();prior.series[1]<<bits[60].digitValue();
            }
            out.plots<<prior;
        }
        auto results=table.isEmpty()?other:table;
        if(!results.isEmpty()){
            ComparisonPlot recall{trText("Сохранение реакций на примеры","Retention"),{"№ 51","№ 61"},{{},{}}};
            ComparisonPlot shapes{trText("Длины дендритов по этапам","Lengths by stage"),{},{}};
            ComparisonPlot counts{trText("Числа синапсов по этапам","Synapses by stage"),{},{}};
            for(int j=0;j<5;++j){
                shapes.names.append(QString("D%1").arg(j+1));counts.names.append(QString("S%1").arg(j+1));
                shapes.series.append(QVector<double>());counts.series.append(QVector<double>());
            }
            for(auto result:results){
                auto obj=result.toObject();
                recall.series[0]<<obj["51"].toDouble();recall.series[1]<<obj["61"].toDouble();
                for(int j=0;j<5;++j){
                    shapes.series[j]<<obj["D"].toArray().at(j).toDouble();
                    counts.series[j]<<obj["S"].toArray().at(j).toDouble();
                }
            }
            out.plots<<recall<<shapes<<counts;
        }
        if(fromUnit && study["protocol"].toInt()==5){
            // Only totals are known for the mean input. Do not offer columns
            // for a graph or individual decisions absent from the source.
            while(out.columns.size()>12)out.columns.removeLast();
            out.columns<<trText("FP архива","Archive FP")<<trText("FN архива","Archive FN");
            for(auto& row:out.rows){
                while(row.size()>12)row.removeLast();
                row<<display(control["fp"])<<display(control["fn"]);
            }
        }
        return out;
    }
    out.columns=QStringList{trText("Характеристика","Metric"),trText("Публикация","Paper"),trText("Архив","Archive"),
        trText("Контроль","Control"),trText("Мой запуск","My run"),"Δ"};
    QJsonObject actual;
    if(study.contains("pcaSpikes"))actual["spikes"]=study["pcaSpikes"];
    if(!r.finalStructure.lengths.empty()&&!r.id.empty() && !study.contains("pcaSpikes")){
        actual={{"D",array(r.finalStructure.lengths)},{"S",array(r.finalStructure.synapses)},
                {"seconds",r.seconds},{"steps",int(r.history.size())}};
        if(r.counts.size()>1)actual["first_effective"]=r.effective;
        else{
            actual["effective"]=r.effective;
            actual["tail"]=int(r.history.size())-r.effective;
            if(!r.history.empty()){
                int probes=0,rollbacks=0;
                for(auto& step:r.history){probes+=step.probe;rollbacks+=step.rollback;}
                labels["probes"]=trText("Итерации с пробой","Trial iterations");
                labels["rollbacks"]=trText("Итерации с откатом","Rollback iterations");
                actual["probes"]=probes;actual["rollbacks"]=rollbacks;
            }
        }
        if(!r.complete){comparable=false;out.note+=trText(" Расчёт не завершён."," Incomplete run.");}
    }
    if(!r.history.empty()){
        ComparisonPlot dt{trText("Сдвиг пиков по итерациям, мс","Peak shifts by iteration, ms"),{"|Δt|"},{{}}};
        ComparisonPlot du{trText("Ошибка ΔU по итерациям","Amplitude error ΔU by iteration"),{"|ΔU|"},{{}}};
        for(auto& step:r.history){
            dt.series[0]<<1000*step.maxTimeError();du.series[0]<<step.maxAmplitudeError();
        }
        out.plots<<dt<<du;
        labels["training_ms"]=trText("Сдвиг на последней итерации, мс","Last training offset, ms");
        actual["training_ms"]=dt.series[0].last();
        labels["training_U"]=trText("Итоговая ошибка ΔU","Last amplitude error ΔU");
        actual["training_U"]=du.series[0].last();
    }
    int right=0,wrong=0,silent=0,multiple=0;
    auto panel=study["panel"].toArray();
    int position=0,mismatches=0;
    bool samePanel=!panel.isEmpty();
    QVector<const PatternResponse*> evaluation;
    for(const auto& response:r.responses){
        if(response.stage=="neutral" && !response.trace.empty() && qs(response.pattern.id)==study["target"].toString()){
            QVector<double> maxima(5,-1.e100),times(5);
            const double unit=study["neutral"].toObject()["unit"].toDouble();
            bool valid=unit>0;
            for(const auto& frame:response.trace){
                if(frame.somas.size()!=5){valid=false;break;}
                for(int j=0;j<5;++j)if(frame.somas[j]>maxima[j]){
                    maxima[j]=frame.somas[j];times[j]=frame.time;
                }
            }
            if(valid && *std::min_element(maxima.begin(),maxima.end())>0){
                double dt=0,du=0;
                for(int i=0;i<4;++i){
                    dt=qMax(dt,1000*std::abs(times[i]-times[4]));
                    du=qMax(du,100*std::abs(maxima[i]/unit-1));
                }
                actual["max_ms"]=dt;actual["error_pct"]=du;
            }
        }
        if(!response.outputs.empty() && (response.stage=="control" || response.stage=="check"))
            actual["spikes"]=int(response.outputs.front().rises.size());
        if(response.stage=="panel"){
            if(position==0 || qs(response.pattern.id)==panel.at(0).toObject()["id"].toString()){
                position=0;evaluation.clear();samePanel=!panel.isEmpty();
            }
            auto entry=panel.at(position++).toObject();
            samePanel&=qs(response.pattern.id)==entry["id"].toString() && qs(response.pattern.label)==entry["label"].toString();
            evaluation.append(&response);
        }else if(!position && (response.stage=="test" || response.stage=="check"))
            evaluation.append(&response);
    }
    samePanel&=position==panel.size();
    for(auto* sample:evaluation){
        const auto& response=*sample;
        const auto decision=response.decision(Rule::Native);
        if(samePanel && array(decision)!=panel.at(right+wrong+silent+multiple).toObject()["native"].toArray())++mismatches;
        bool positive=response.pattern.role==Role::Target;
        if(r.labels.size()>1){
            if(decision.empty())++silent;
            else if(decision.size()>1)++multiple;
            else if(positive && decision.front()>=0 && decision.front()<int(r.labels.size()) &&
                    r.labels.at(decision.front())==response.pattern.label)++right;
            else ++wrong;
        }else{
            positive &= r.labels.empty() || response.pattern.label==r.labels.front();
            if(positive==!decision.empty())++right;else ++wrong;
        }
    }
    for(auto it=r.responses.rbegin();it!=r.responses.rend();++it){
        if(it->stage!="neutral" || it->trace.empty() || it->trace.front().somas.size()!=5)continue;
        ComparisonPlot graph{trText("Потенциалы сом U · отсчёты контроля","Soma potentials U · control samples"),{},{}};
        for(int i=0;i<5;++i){
            graph.names<<QString("U%1").arg(i+1);
            QVector<double> values;
            for(auto& f:it->trace)if(f.somas.size()==5)values<<f.somas[i];
            graph.series<<values;
        }
        out.plots<<graph;
        break;
    }
    if(int n=right+wrong+silent+multiple){
        actual["n"]=n;actual["correct"]=right;actual["wrong"]=wrong;actual["silent"]=silent;actual["multiple"]=multiple;
        out.plots.append({trText("Исходные ответы по категориям","Native response counts"),
              {trText("Верно / неверно / нет ответа / несколько","Correct / wrong / silent / multiple")},
              {{double(right),double(wrong),double(silent),double(multiple)}}});
    }
    for(QString key:{"D","S","seconds","steps","effective","first_effective","tail","probes","rollbacks","max_ms","training_ms","training_U","error_pct",
                     "spikes","n","correct","wrong","silent","multiple"}){
        if(!actual.contains(key)&&!control.contains(key)&&!archive.contains(key)&&!published.contains(key))continue;
        bool alignment=comparable;
        // Final learning peaks and a separate, frozen high-threshold probe
        // have different observation windows. Never subtract those numbers.
        if(key=="spikes"||(!samePanel && (key=="n"||key=="correct"||key=="wrong"||key=="silent"||key=="multiple")))alignment=false;
        out.rows.append({labels[key].toString(key),display(published[key]),display(archive[key]),
                         display(control[key]),display(actual[key]),alignment?delta(actual[key],control[key]):QString{}});
    }
    if(samePanel)out.note+=trText(" Отличий в сработавших классах на архивной выборке — %1 из %2.",
        " Different firing classes on the archived panel — %1 of %2.").arg(mismatches).arg(position);
    else if(control.contains("n"))out.note+=trText(" Ответы зависят от состава проверочной панели."," Response counts depend on the evaluation panel.");
    if(study.value("neutral").toObject().value("unit").toDouble()>0){
        auto value=study["neutral"].toObject()["unit"].toDouble();
        out.note+=trText(" Контроль 666,5 мс при пороге 100. Эталон одной секции U = %1.",
                         " 666.5 ms control at threshold 100. One-segment reference U = %1.").arg(num(value));
    }
    return out;
}
QString studyReport(const SavedExperiment& run){
    if(run.study.isEmpty())return {};
    auto paper=run.study["publication"].toObject(),topic=run.study["topic"].toObject();
    auto esc=[](QJsonValue v){return v.toString().toHtmlEscaped();};
    QString s="<h2>"+esc(run.study["title"])+"</h2><p>"+esc(topic["text"])+"</p><p>"+esc(run.study["variant"])+"</p>";
    if(!paper.isEmpty())s+="<p>"+esc(paper["citation"])+"</p><p>"+esc(paper["url"])+"</p>";
    for(auto item:run.study["references"].toArray()){
        auto ref=item.toObject();
        s+="<p><b>"+esc(ref["source"])+"</b> · "+esc(ref["note"])+"</p>";
    }
    s+="<h2>"+trText("Сравнение","Comparison")+"</h2>"+compareStudy(run).html();
    if(run.study.contains("modelSeconds"))s+="<p>"+trText("Полное модельное время, с","Total model time, s")+" · "+
        display(run.study["modelSeconds"])+" · "+trText("Из них обучение, с","Training, s")+" · "+num(run.result.seconds)+"</p>";
    if(!run.stages.isEmpty()||!run.console.isEmpty())s+="<p>"+trText("FP — ложные срабатывания, FN — пропуски. За один этап проверяются 150 примеров, положительный класс — № 51–100.",
        "FP denotes false positives, FN false negatives. Each stage tests 150 items. IDs 51–100 are positive.")+"</p>";
    return s;
}
}
