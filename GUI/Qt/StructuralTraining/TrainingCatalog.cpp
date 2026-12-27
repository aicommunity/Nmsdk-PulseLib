#include "TrainingCatalog.h"
#include "PatternDatasetWidget.h"
#include <QCryptographicHash>
#include <QScopeGuard>
#include <QUuid>
namespace NMSDK::structural::ui {
QJsonObject TrainingCatalog::catalogue() const {
    const auto path=root+"/StructuralTraining/Catalog/catalog.json";
    if(!QFileInfo::exists(path))return {};
    const auto data=QJsonDocument::fromJson(readFile(path)).object();
    require(data["version"].toInt()==1 && !data["projects"].toArray().isEmpty(),
            trText("Не удалось прочитать каталог обучения.","Cannot read the training catalogue."));
    return data;
}
QString TrainingCatalog::descriptionPath(const QJsonObject& entry) const {
    return QFileInfo(root+"/"+entry["path"].toString()).absolutePath()+"/README.md";
}
namespace {
QJsonObject find(const QJsonArray& rows,QString id){
    for(auto item:rows)if(item.toObject()["id"].toString()==id)return item.toObject();
    return {};
}
QJsonArray delays(const QJsonArray& iris,QString id){
    if(id=="mean"){
        auto a=delays(iris,"51"),b=delays(iris,"61");
        QJsonArray avg;
        for(int i=0;i<5;++i)avg.append((a.at(i).toDouble()+b.at(i).toDouble())*.5);
        return avg;
    }
    return iris.at(id.toInt()-1).toObject()["pattern"].toArray();
}
QByteArray makeDataset(const QJsonObject& card,const QJsonArray& iris){
    QJsonArray rows;
    auto target=card["target"].toString(),next=card["additional"].toString();
    auto add=[&](QString id,bool train){
        const auto label=id=="mean"?2:iris.at(id.toInt()-1).toObject()["class"].toInt();
        const auto pattern=delays(iris,id);
        require(pattern.size()==5,"Invalid Iris vector");
        if(!train)for(auto row:rows)
            if(row.toObject()["split"].toInt()==0 && row.toObject()["pattern"].toArray()==pattern)return;
        rows.append(QJsonObject{{"id",id},{"class",QString::number(label)},{"pattern",pattern},
            {"split",train?0:2},{"role",0}});
    };
    add(target,true);
    if(!next.isEmpty())add(next,true);
    for(int id=1;id<=iris.size();++id)add(QString::number(id),false);
    auto raw=QJsonDocument(QJsonObject{{"schema","pulse.patterns/1"},{"units","s"},{"dataset",rows}}).toJson();
    decodeDataset(raw).validate();
    return raw;
}
}
QString TrainingCatalog::prepare(const QJsonObject& data,const QJsonObject& card,QString topic,QString paper,QString base) const {
    const auto name=card["name"].toString();
    const auto path=card["path"].toString();
    const auto source=QFileInfo(root+"/"+path).absolutePath();
    require(!name.isEmpty() && !name.contains('/') && !name.contains('\\') && !path.contains("..")
            && QDir::isRelativePath(path) && !path.isEmpty(),"Invalid catalogue entry");
    if(base.isEmpty())base=trainingUserPath(root);
    require(QDir().mkpath(base),base);
    QTemporaryDir copy(base+"/"+name+"-XXXXXX");
    QString folder=copy.path();
    bool ownShare=false;
#ifdef Q_OS_WIN
    // Qt 5.15.2 can reject an existing UNC parent in QTemporaryDir.
    if(!copy.isValid()&&QDir::fromNativeSeparators(base).startsWith("//")){
        const QDir parent(base);
        const auto leaf=name+"-"+QUuid::createUuid().toString(QUuid::Id128);
        require(!leaf.contains(':')&&QFileInfo(leaf).fileName()==leaf,"Invalid catalogue name");
        folder=parent.absoluteFilePath(leaf);
        require(parent.mkdir(leaf),trText("Не удалось создать каталог опыта. ","Cannot create experiment directory. ")+folder);
        ownShare=true;
    }
#endif
    require(copy.isValid()||ownShare,copy.errorString()+" "+base);
    const auto dest=folder+"/";
    QStringList written;
    auto cleanup=qScopeGuard([&]{
        if(!ownShare||QFileInfo(folder).isSymLink())return;
        for(const auto& leaf:written)QFile::remove(dest+leaf);
        QDir().rmdir(folder);
    });
    auto put=[&](const QString& leaf,const QByteArray& bytes){
        writeFile(dest+leaf,bytes);
        if(ownShare)written.append(leaf);
    };
    auto files=card["files"].toObject();
    for(auto i=files.constBegin();i!=files.constEnd();++i){
        auto file=i.key();
        require(QFileInfo(file).fileName()==file && !file.contains('\\'),file);
        auto bytes=readFile(source+"/"+file);
        auto actual=QCryptographicHash::hash(QByteArray(bytes).replace("\r\n","\n"),QCryptographicHash::Sha256).toHex();
        require(QString::fromLatin1(actual)==i.value().toString(),
            trText("Изменился исходный файл. Обнови каталог или открой конфигурацию отдельно. ",
                   "Source file changed. Refresh the catalogue or open the configuration separately. ")+file);
        // A legacy one-class diagram serialized a dangling lateral link.
        // Match the exact reviewed XML fragment after checking the original hash.
        if(file=="Model_00.xml" && card.contains("omitLink")){
            auto link=card["omitLink"].toString().toUtf8();
            bytes.replace("\r\n","\n");
            require(!link.isEmpty() && bytes.count(link)==1 && bytes.count("ULinksList\" Size=\"78\"")==1,
                    "Unexpected legacy link table");
            bytes.replace(link,"").replace("ULinksList\" Size=\"78\"","ULinksList\" Size=\"77\"");
        }
        put(file.toLower()=="project.ini"?QString("project.ini"):file,bytes);
    }
    require(QFileInfo::exists(dest+"project.ini"),path);
    if(!files.contains("patterns.json") && card.contains("target"))
        put("patterns.json",makeDataset(card,data["iris"].toArray()));
    if(topic.isEmpty())topic=card["topics"].toArray().first().toString();
    if(paper.isEmpty())for(auto p:data["publications"].toArray())
        if(p.toObject()["experiments"].toObject().contains(topic)){paper=p.toObject()["id"].toString();break;}
    auto context=card;
    context["topic"]=find(data["articles"].toArray(),topic);
    context["publication"]=find(data["publications"].toArray(),paper);
    context["bibliography"]=data["bibliography"];
    context["metrics"]=data["metrics"];
    if(QFileInfo::exists(dest+"patterns.json"))context["datasetHash"]=QString::fromLatin1(
        QCryptographicHash::hash(readFile(dest+"patterns.json"),QCryptographicHash::Sha256).toHex());
    put("catalog-link.json",QJsonDocument(context).toJson());
    if(copy.isValid())copy.setAutoRemove(false);
    cleanup.dismiss();
    return dest+"project.ini";
}
}
