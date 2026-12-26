#include "TrainingComparison.h"
#include "TrainingEvaluation.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTextStream>

namespace NMSDK::structural::ui
{
namespace
{
template<class T> QJsonArray array(const std::vector<T>& values)
{
    QJsonArray a;
    for(const auto& v:values)
    {
        if constexpr(std::is_same_v<T,std::string>) a.append(qs(v));
        else if constexpr(std::is_same_v<T,Values>) a.append(array(v));
        else a.append(v);
    }
    return a;
}
template<class T> std::vector<T> decode(QJsonValue v)
{
    std::vector<T> out;
    for(auto x:v.toArray())
    {
        if constexpr(std::is_same_v<T,std::string>) out.push_back(x.toString().toStdString());
        else if constexpr(std::is_same_v<T,Values>) out.push_back(decode<double>(x));
        else out.push_back(T(x.toDouble()));
    }
    return out;
}
QJsonObject graph(const NeuronStructureSnapshot& s)
{
    return {{"lengths",array(s.lengths)},{"synapses",array(s.synapses)},{"target",array(s.target)},
            {"membrane",array(s.membrane)},{"transmission",array(s.transmission)}};
}
NeuronStructureSnapshot graph(QJsonObject o)
{
    NeuronStructureSnapshot s{decode<int>(o["lengths"]),decode<int>(o["synapses"]),decode<double>(o["target"]),
        decode<Values>(o["membrane"]),decode<Values>(o["transmission"])};
    require(s.lengths.size()==s.synapses.size() && s.lengths.size()==s.membrane.size() &&
        s.lengths.size()==s.transmission.size() && s.lengths.size()==s.target.size(),"Inconsistent graph");
    return s;
}
QByteArray digest(const QByteArray& data)
{
    return QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex();
}
QString csv(QString s) {return '"'+s.replace("\"","\"\"")+'"';}
QString list(const Values& v)
{
    QStringList items;
    for(auto x:v)items<<num(x,17);
    return items.join(' ');
}
QString svg(const Values& y,QString title,const QString& color)
{
    if(y.empty()) return {};
    auto high=*std::max_element(y.begin(),y.end());
    auto low=*std::min_element(y.begin(),y.end());
    QString points;
    for(size_t i=0;i<y.size();++i)
        points+=num(55+530.*i/std::max<size_t>(1,y.size()-1),6)+","+num(153-123.*(y[i]-low)/std::max(1e-15,high-low),6)+" ";
    return QString("<figure><figcaption>%1</figcaption><svg viewBox='0 0 605 182' width='100%'>"
        "<path stroke='#ddd' fill='none' d='M55 30H585M55 91H585M55 153H585'/>"
        "<g font-size='12' fill='#516375'><text x='1' y='34'>%2</text><text x='1' y='154'>%3</text>"
        "<text x='55' y='174'>1</text><text x='580' y='174' text-anchor='end'>%4</text></g>"
        "<polyline fill='none' stroke='%5' stroke-width='2' points='%6'/></svg></figure>")
        .arg(title,num(high,4),num(low,4),QString::number(y.size()),color,points);
}
void serializeTrace(QDataStream& stream,const std::vector<Sample>& trace)
{
    stream<<quint32(trace.size());
    for(const auto& frame:trace)
    {
        stream<<frame.time<<frame.sum<<frame.output;
        for(auto* v:{&frame.sources,&frame.dendrites,&frame.somas,&frame.classes,&frame.potentials,&frame.prototypes,&frame.details})
        {
            stream<<quint32(v->size());
            for(double d:*v) stream<<d;
        }
    }
}
void readTrace(QDataStream& stream,std::vector<Sample>& trace,bool expanded)
{
    quint32 size;
    stream>>size;
    require(size<=10000000 && stream.status()==QDataStream::Ok,"Invalid trace");
    for(quint32 i=0;i<size;++i)
    {
        Sample frame;
        stream>>frame.time>>frame.sum>>frame.output;
        for(auto* v:{&frame.sources,&frame.dendrites,&frame.somas,&frame.classes,&frame.potentials,&frame.prototypes,&frame.details})
        {
            if(!expanded && v==&frame.details) continue;
            quint32 count=0;stream>>count;
            require(count<100000 && stream.status()==QDataStream::Ok,"Invalid trace width");
            v->resize(count);
            for(double& d:*v) stream>>d;
        }
        require(stream.status()==QDataStream::Ok,"Truncated trace");
        trace.push_back(std::move(frame));
    }
}
void project(const QString& path,const QByteArray& model,const QByteArray& dataset,const TrainingConfiguration& config)
{
    require(QDir().mkpath(path),path);
    writeFile(path+"/Model_00.xml",model);
    auto params=model;
    params.replace("<Save ","<SaveProperties ").replace("</Save>","</SaveProperties>");
    writeFile(path+"/Parameters_00.xml",params);
    writeFile(path+"/Interface.xml","<Interfaces />\n");
    writeFile(path+"/patterns.json",dataset);
    writeFile(path+"/README.md",trText("# Структурное обучение\n\nПараметры, история обучения и ответы сохранены в соседнем отчёте report.html.",
        "# Structural training\n\nSee report.html in the parent folder for parameters, iterations and responses.").toUtf8());
    const auto xml=QString("<Project Version=\"2.1\"><MultiGeneral><NumEngines>1</NumEngines><EnginesMode>1</EnginesMode>"
        "<CalculationTimeSourceMode>0</CalculationTimeSourceMode></MultiGeneral><General>"
        "<ProjectDescriptionFileName>README.md</ProjectDescriptionFileName><InterfaceFileName>Interface.xml</InterfaceFileName>"
        "<ProjectAutoSaveFlag>0</ProjectAutoSaveFlag><ProjectMode>1</ProjectMode><ProjectName>Structural training</ProjectName>"
        "</General><Channels><00><ModelFileName>Model_00.xml</ModelFileName><ParametersFileName>Parameters_00.xml</ParametersFileName>"
        "<DefaultTimeStep>%1</DefaultTimeStep><GlobalTimeStep>%1</GlobalTimeStep><CalculationMode>1</CalculationMode>"
        "<InitAfterLoadFlag>1</InitAfterLoadFlag><ResetAfterLoadFlag>1</ResetAfterLoadFlag></00></Channels></Project>")
        .arg(qRound(1./config.step));
    writeFile(path+"/project.ini",xml.toUtf8());
}
}

QByteArray compressTrace(const std::vector<Sample>& trace){
    QByteArray bytes;QDataStream out(&bytes,QIODevice::WriteOnly);out.setVersion(QDataStream::Qt_5_12);
    serializeTrace(out,trace);return qCompress(bytes,1);
}
std::vector<Sample> expandTrace(const QByteArray& buffer){
    QDataStream header(buffer);quint32 length=0;header>>length;
    require(length>0 && length<16777216,"Invalid trace size");
    QDataStream in(qUncompress(buffer));in.setVersion(QDataStream::Qt_5_12);
    std::vector<Sample> trace;readTrace(in,trace,true);
    return trace;
}
void saveExperiment(SavedExperiment& run,const QString& directory,bool traces)
{
    const auto& r=run.result;
    const auto& cfg=r.config;
    require(!QFileInfo::exists(directory+"/experiment.json"),trText("Эксперимент уже существует","Experiment already exists"));
    require(QDir().mkpath(directory),directory);
    QJsonObject hashes;
    auto save=[&](QString name,QByteArray bytes){
        writeFile(directory+"/"+name,bytes);
        hashes.insert(name,QString::fromLatin1(digest(bytes)));
    };
    auto data=QJsonDocument(encodeDataset(run.dataset)).toJson();
    save("dataset.json",data);
    save("before.xml",run.before);save("after.xml",run.after);
    project(directory+"/initial",run.initialModel,data,cfg);
    project(directory+"/final",run.finalModel,data,cfg);
    hashes.insert("initial/Model_00.xml",QString::fromLatin1(digest(run.initialModel)));
    hashes.insert("final/Model_00.xml",QString::fromLatin1(digest(run.finalModel)));
    QJsonObject params{{"step",cfg.step},{"frequency",cfg.frequency},{"delay",cfg.delay},{"threshold",cfg.threshold},
        {"trainingThreshold",cfg.trainingThreshold},{"outputThreshold",cfg.outputThreshold},{"limit",cfg.limit},
        {"pulseLength",cfg.pulseLength},{"amplitude",cfg.amplitude},{"firstR",cfg.resistance},{"addedR",cfg.addedResistance},
        {"weight",cfg.weight},{"Rm",cfg.membraneResistance},{"C",cfg.capacitance},{"maxLength",cfg.maxLength},
        {"compatibility",cfg.compatibility},{"preset",cfg.preset},{"learner",cfg.learner},{"lateral",cfg.lateral},{"normalization",cfg.normalization},
        {"tolerance",cfg.tolerance},{"maxSynapses",cfg.maxSynapses}};
    writeLearnerModes(params,cfg);
    QJsonObject experiment{{"schema","pulse.experiment/1"},{"id",qs(r.id)},{"subject",run.subject},
        {"pattern",qs(r.pattern)},{"backend",qs(r.backend)},{"settings",params},{"labels",array(r.labels)},
        {"counts",array(r.counts)},{"prototypeIds",array(r.prototypeIds)},{"effective",r.effective},
        {"seconds",r.seconds},{"complete",r.complete},{"initial",graph(r.initial)},{"final",graph(r.finalStructure)}};
    QJsonArray graphs;
    for(const auto& item:run.trained.structures) graphs.append(graph(item));
    experiment.insert("structures",graphs);
    experiment.insert("layout",encodeDataset(run.trained.dataset));
    experiment.insert("excitatoryLinks",run.trained.excitatoryLinks);
    experiment.insert("inhibitoryLinks",run.trained.inhibitoryLinks);
    if(!run.conditions.isEmpty())experiment["conditions"]=run.conditions;
    if(!run.study.isEmpty()){
        experiment["study"]=run.study;
        experiment["stages"]=run.stages;
        experiment["console"]=run.console;
        if(!run.stages.isEmpty() || !run.checks.isEmpty())traces=true;
        if(!run.checks.isEmpty()){
            QByteArray packed;QDataStream out(&packed,QIODevice::WriteOnly);
            out.setVersion(QDataStream::Qt_5_12);
            for(const auto& block:run.checks)out<<block;
            save("iris-traces.bin",packed);
            experiment["irisTraces"]=run.checks.size();
        }
        auto comparison=compareStudy(run);
        save("comparison.csv",comparison.csv());
        save("comparison.xml",comparison.excel());
    }
    experiment.insert("traceVersion",2);
    QJsonArray records,results;
    QByteArray binary;
    QDataStream stream(&binary,QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_12);
    QString table="iteration,time_s,effective,probe,rollback,D,S,peak_times_s,amplitudes_U,max_time_error_s,max_amplitude_error_U\n";
    Values dt,du,potential;
    int index=0;
    for(const auto& record:r.history)
    {
        dt.push_back(1e3*record.maxTimeError());du.push_back(record.maxAmplitudeError());
        records.append(QJsonObject{{"seconds",record.time},{"graph",graph(record.structure)},{"peaks",array(record.peaks)},
            {"times",array(record.times)},{"effective",record.effective},{"probe",record.probe},{"rollback",record.rollback}});
        if(traces) serializeTrace(stream,record.trace);
        table+=QStringList{QString::number(++index),num(record.time,17),QString::number(record.effective),
            QString::number(record.probe),QString::number(record.rollback),csv(numbers(record.structure.lengths)),
            csv(numbers(record.structure.synapses)),csv(list(record.times)),csv(list(record.peaks)),
            num(record.maxTimeError(),17),num(record.maxAmplitudeError(),17)}.join(',')+"\n";
    }
    save("iterations.csv",table.toUtf8());
    auto outputs=[](const std::vector<SpikeTrain>& spikes) {
        QJsonArray a;
        for(auto& train:spikes) a.append(QJsonObject{{"rises",array(train.rises)},{"peak",train.peak}});
        return a;
    };
    const auto test=evaluateTest(r,run.testRule);
    const auto rule=QStringList{"native","first","most_spikes","potential"}.at(int(test.rule));
    const QJsonObject testMetrics{{"rule",rule},{"split","test"},{"unit","latest_per_id"},
        {"correct",test.correct},{"total",test.total},{"silent",test.silent},{"multiple",test.ambiguous}};
    experiment.insert("test",testMetrics);
    save("test.csv",QString("split,unit,rule,correct,total,silent,multiple\ntest,latest_per_id,%1,%2,%3,%4,%5\n")
        .arg(rule).arg(test.correct).arg(test.total).arg(test.silent).arg(test.ambiguous).toUtf8());
    QString responses="id,class,stage,threshold_U,or_threshold_U,window_s,output,spike_times_s,peak_U\n";
    QString classification="id,stage,expected,native,first,most_spikes,potential,rule,counted_in_test\n";
    QString htmlRows;
    for(const auto& response:r.responses)
    {
        auto id=qs(response.pattern.id);
        auto label=qs(response.pattern.label);
        auto stage=qs(response.stage);
        auto predicted=[&](Rule rule) {
            QStringList out;
            for(int k:response.decision(rule)) out<<(k<int(r.labels.size())?qs(r.labels[k]):QString::number(k+1));
            return out.join(" + ");
        };
        const auto& score=test.rows.at(results.size());
        auto answer=predicted(test.rule);
        results.append(QJsonObject{{"pattern",encodeDataset({{response.pattern}})},{"stage",stage},
            {"seconds",response.seconds},{"threshold",response.threshold},{"outputThreshold",response.outputThreshold},{"outputs",outputs(response.outputs)},
            {"prototypes",outputs(response.prototypes)}});
        if(traces) serializeTrace(stream,response.trace);
        if(potential.empty()) for(auto& f:response.trace) potential.push_back(f.sum);
        QStringList peaks;
        for(int i=0;i<int(response.outputs.size());++i)
        {
            auto& out=response.outputs[i];peaks<<num(out.peak,5);
            responses+=QStringList{csv(id),csv(label),csv(stage),num(response.threshold,17),num(response.outputThreshold,17),num(response.seconds,17),
                QString::number(i+1),csv(list(out.rises)),num(out.peak,17)}.join(',')+"\n";
        }
        classification+=QStringList{csv(id),csv(stage),csv(label),csv(predicted(Rule::Native)),csv(predicted(Rule::First)),
            csv(predicted(Rule::MostSpikes)),csv(predicted(Rule::Potential)),rule,QString::number(int(score.counted))}.join(',')+"\n";
        htmlRows+=QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td></tr>")
            .arg(id.toHtmlEscaped(),label.toHtmlEscaped(),stageName(response.stage).toHtmlEscaped(),answer.isEmpty()?"—":answer.toHtmlEscaped(),peaks.join(" / "));
    }
    save("responses.csv",responses.toUtf8());save("classification.csv",classification.toUtf8());
    if(traces) save("traces.bin",binary);
    experiment.insert("history",records);experiment.insert("responses",results);
    experiment.insert("fullTraces",traces);
    save("metrics.json",QJsonDocument(QJsonObject{{"complete",r.complete},{"iterations",int(r.history.size())},
        {"effective",r.effective},{"training_s",r.seconds},{"presentations",int(r.responses.size())},{"test",testMetrics}}).toJson());
    QString html=QString("<!doctype html><meta charset='utf-8'><title>%1</title>"
        "<style>body{margin:4% auto;max-width:980px;font:15px Segoe UI,sans-serif;color:#17364a}h1{font-size:30px}"
        "h2{font-size:19px;color:#007a75}section{display:flex;flex-wrap:wrap}figure{width:46%;margin:1% 3% 1% 0}"
        "table{width:100%;border-collapse:collapse;font-variant-numeric:tabular-nums}td,th{padding:7px;text-align:left;border-bottom:1px solid #d5e0e5}"
        "tr:nth-child(even){background:#f4f8fa}small{color:#48677b}@media print{body{margin:0}figure,tr{break-inside:avoid}}</style>"
        "<small>NEUROMODELER   /   %1</small><h1>%2</h1><p>%3 · %4 · %5 Hz · Δt %6 ms · θ %7</p>"
        "<h2>%8</h2><p>%9 s   •   %10   •   %11</p><p>D &nbsp; %12 → %13<br>S &nbsp; %14 → %15</p>"
        "<section>%16</section><h2>%17</h2><table><thead><tr><th>ID</th><th>%18</th><th>%19</th><th>%20</th><th>U</th></tr></thead>"
        "<tbody>%21</tbody></table><p><small>%22</small></p>")
        .arg(qs(r.id).toHtmlEscaped(),trText("Структурное обучение","Structural training"),qs(r.backend).toHtmlEscaped(),
             qs(r.pattern).toHtmlEscaped(),num(cfg.frequency),num(cfg.step*1000),num(cfg.threshold),
             run.study.value("consoleStopped").toBool()?trText("Контроль в консоли остановлен","Console control stopped"):
             r.complete?trText("Итог обучения","Training outcome"):trText("Обучение не завершилось","Training incomplete"))
        .arg(num(r.seconds),trText("Итераций ","Iterations ")+QString::number(r.history.size()),
            trText("Эффективных ","Effective ")+QString::number(r.effective),numbers(r.initial.lengths),numbers(r.finalStructure.lengths),
            numbers(r.initial.synapses),numbers(r.finalStructure.synapses))
        .arg(svg(dt,trText("Рассогласование по итерациям, мс","Timing error by iteration, ms"),"#007e82")+
            svg(du,trText("Ошибка амплитуды ΔU","Amplitude error ΔU"),"#ce701a")+
            svg(potential,trText("Первая проверка • сумма U по тактам","First trial • sum of soma U by tick"),"#4564a3"),
            trText("Ответы сети","Network responses")+" · "+test.summary().toHtmlEscaped(),trText("Класс","Class"),trText("Этап","Stage"),
            test.name().toHtmlEscaped(),htmlRows,
            trText("Для сети графики обучения и D, S относятся к первому прототипу. Время измерено на общем канале.",
                   "For networks, training plots and D, S refer to the first prototype. Time is measured on the shared channel."));
    if(run.subject=="NNeuronLearner")html+="<p>"+learnerModeText(cfg).toHtmlEscaped()+"</p>";
    if(cfg.compatibility)
        html+="<p>"+trText("Режим Learner","Learner mode")+" · "+
            (cfg.compatibility==2?trText("Реконструкция 2022 · задержки до 0,1 мс, целое число тактов",
                "2022 reconstruction · delays rounded to 0.1 ms, whole ticks"):
                trText("Сомы первыми","Somas first"))+"</p>";
    QString tableHtml;
    QString topology="prototype,class,D,S\n";
    for(int k=0;k<int(run.trained.structures.size());++k)
    {
        auto id=k<int(r.prototypeIds.size())?qs(r.prototypeIds[k]):QString::number(k+1);
        auto& snap=run.trained.structures[k];
        auto index=std::stoi(run.trained.dataset.rows.at(k).label)-1;
        auto label=index>=0 && index<int(r.labels.size())?qs(r.labels[index]):QString::number(index+1);
        tableHtml+="<tr><td>"+id.toHtmlEscaped()+"</td><td>"+label.toHtmlEscaped()+
            "</td><td>"+numbers(snap.lengths)+"</td><td>"+numbers(snap.synapses)+"</td></tr>";
        topology+=QStringList{csv(id),csv(label),csv(numbers(snap.lengths)),csv(numbers(snap.synapses))}.join(',')+"\n";
    }
    save("structures.csv",topology.toUtf8());
    save("report.html",(html+studyReport(run)+"<h2>"+trText("Структуры","Structures")+"</h2><table><tr><th>ID</th><th>"+
        trText("Класс","Class")+"</th><th>D</th><th>S</th></tr>"+tableHtml+"</table>").toUtf8());
    experiment.insert("sha256",hashes);
    writeFile(directory+"/experiment.json",QJsonDocument(experiment).toJson());
    run.path=directory;
}

SavedExperiment loadExperiment(const QString& path)
{
    SavedExperiment record;
    record.path=path;
    auto& r=record.result;
    auto root=QJsonDocument::fromJson(readFile(path+"/experiment.json")).object();
    require(root["schema"]=="pulse.experiment/1","Unsupported experiment version");
    auto read=[&](QString name) {
        auto bytes=readFile(path+"/"+name);
        require(root["sha256"].toObject()[name].toString().toLatin1()==digest(bytes),"SHA-256 • "+name);
        return bytes;
    };
    record.study=root["study"].toObject();
    record.conditions=root["conditions"].toObject();
    record.stages=root["stages"].toArray();record.console=root["console"].toArray();
    int count=root["irisTraces"].toInt();
    require(count>=0&&count<=2100,"Invalid number of Iris traces");
    if(count){
        QDataStream in(read("iris-traces.bin"));in.setVersion(QDataStream::Qt_5_12);
        for(int i=0;i<count;++i){
            QByteArray bytes;in>>bytes;
            require(!bytes.isEmpty() && in.status()==QDataStream::Ok,"Truncated Iris trace");
            record.checks.append(bytes);
        }
    }
    record.subject=root["subject"].toString();
    const QString testRule=root["test"].toObject()["rule"].toString("native");
    const int ruleIndex=QStringList{"native","first","most_spikes","potential"}.indexOf(testRule);
    require(ruleIndex>=0,trText("Неизвестное правило решения","Unknown decision rule"));
    record.testRule=Rule(ruleIndex);
    record.dataset=decodeDataset(read("dataset.json"));
    record.before=read("before.xml");record.after=read("after.xml");
    record.initialModel=read("initial/Model_00.xml");record.finalModel=read("final/Model_00.xml");
    r.id=root["id"].toString().toStdString();
    r.pattern=root["pattern"].toString().toStdString();
    r.backend=root["backend"].toString().toStdString();
    r.labels=decode<std::string>(root["labels"]);
    r.prototypeIds=decode<std::string>(root["prototypeIds"]);
    r.counts=decode<int>(root["counts"]);
    r.complete=root["complete"].toBool();r.effective=root["effective"].toInt();
    r.seconds=root["seconds"].toDouble();
    r.initial=graph(root["initial"].toObject()); r.finalStructure=graph(root["final"].toObject());
    const auto settings=root["settings"].toObject();
    auto& c=r.config;
    c.step=settings["step"].toDouble(); c.frequency=settings["frequency"].toDouble();
    c.delay=settings["delay"].toDouble(); c.threshold=settings["threshold"].toDouble();
    c.trainingThreshold=settings["trainingThreshold"].toDouble(); c.outputThreshold=settings["outputThreshold"].toDouble();
    c.limit=settings["limit"].toDouble();c.pulseLength=settings["pulseLength"].toDouble();
    c.amplitude=settings["amplitude"].toDouble();c.resistance=settings["firstR"].toDouble();
    c.addedResistance=settings["addedR"].toDouble();c.weight=settings["weight"].toDouble();
    c.membraneResistance=settings["Rm"].toDouble();c.capacitance=settings["C"].toDouble();
    c.maxLength=settings["maxLength"].toInt();c.preset=settings["preset"].toBool();
    c.learner=settings["learner"].toBool();c.lateral=settings["lateral"].toBool();
    c.normalization=settings["normalization"].toInt();c.tolerance=settings["tolerance"].toDouble();
    c.maxSynapses=settings["maxSynapses"].toInt();
    c.compatibility=settings["compatibility"].toInt();
    if(settings["RefinedSynapseLock"].isBool())c.refinedSynapseLock=settings["RefinedSynapseLock"].toBool();
    if(settings["UseDiscreteStart"].isBool())c.discreteStart=settings["UseDiscreteStart"].toBool();
    require(c.compatibility>=0 && c.compatibility<=2,"Invalid HistoricalCompatibility");
    const bool traces=root["fullTraces"].toBool();
    const bool expanded=root["traceVersion"].toInt()==2;
    auto& view=record.trained;
    view.kind=record.subject=="NClassifier"?ModelKind::Multiclass:record.subject=="NSpikeClassifier"?ModelKind::Spike:
        record.subject=="NNeuronTrainer"?ModelKind::Trainer:ModelKind::Learner;
    view.config=c;
    view.training=!r.complete;
    view.excitatoryLinks=root["excitatoryLinks"].toInt();
    view.inhibitoryLinks=root["inhibitoryLinks"].toInt();
    for(auto item:root["structures"].toArray()) view.structures.push_back(graph(item.toObject()));
    if(!view.structures.empty())
    {
        view.dataset=decodeDataset(QJsonDocument(root["layout"].toObject()).toJson());
        require(view.dataset.rows.size()==view.structures.size(),"Inconsistent prototype layout");
    }
    QDataStream stream(traces?read("traces.bin"):QByteArray());
    stream.setVersion(QDataStream::Qt_5_12);
    for(auto item:root["history"].toArray())
    {
        auto obj=item.toObject();
        TrainingIterationRecord h;
        h.structure=graph(obj["graph"].toObject());h.time=obj["seconds"].toDouble();
        h.peaks=decode<double>(obj["peaks"]);h.times=decode<double>(obj["times"]);
        require(h.peaks.size()==h.structure.lengths.size() && h.peaks.size()==h.times.size(),
            "Invalid history dimensions");
        h.probe=obj["probe"].toBool();h.rollback=obj["rollback"].toBool();h.effective=obj["effective"].toBool();
        if(traces)readTrace(stream,h.trace,expanded);
        r.history.push_back(std::move(h));
    }
    auto outputs=[](QJsonArray array) {
        std::vector<SpikeTrain> result;
        for(auto item:array)
        {
            auto obj=item.toObject();
            result.push_back({decode<double>(obj["rises"]),obj["peak"].toDouble()});
        }
        return result;
    };
    for(auto item:root["responses"].toArray())
    {
        auto obj=item.toObject();
        PatternResponse row;
        row.pattern=decodeDataset(QJsonDocument(obj["pattern"].toObject()).toJson()).rows.at(0);
        row.seconds=obj["seconds"].toDouble();row.threshold=obj["threshold"].toDouble();
        row.stage=obj["stage"].toString().toStdString();
        row.outputThreshold=obj["outputThreshold"].toDouble();
        row.outputs=outputs(obj["outputs"].toArray());row.prototypes=outputs(obj["prototypes"].toArray());
        if(traces)readTrace(stream,row.trace,expanded);
        r.responses.push_back(std::move(row));
    }
    return record;
}
}
