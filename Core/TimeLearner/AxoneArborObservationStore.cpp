#include "AxoneArborObservationStore.h"
#include "NativeRecognitionObservationValidation.h"
#include "StrictNativeJson.h"
#include "ModelIdentity.h"
#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
QString Text(const std::string& value){return QString::fromStdString(value);}
QString Hash(const QByteArray& raw){return QString::fromLatin1(QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex());}
bool Digest(const QString& value){return value.size()==64 && std::all_of(value.begin(),value.end(),[](QChar c){
    return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
void Limits(const AxoneArborObservationStoreLimits& l){
    Need(l.maximumJsonBytes>0 && l.maximumJsonBytes<=256ull*1024*1024 &&
        l.maximumWindowBytes>=l.maximumJsonBytes && l.maximumWindowBytes<=2ull*1024*1024*1024 &&
        l.maximumStoreBytes>=l.maximumWindowBytes && l.maximumStoreBytes<=128ull*1024*1024*1024 &&
        l.maximumWindows>0 && l.maximumWindows<=100000 && l.maximumFiles>0 && l.maximumFiles<=100000,
        "arbor_store_invalid_limits");
}
std::uint64_t Integer(const QJsonValue& value,std::uint64_t maximum){
    const double n=value.toDouble(-1.);Need(value.isDouble()&&std::isfinite(n)&&n>=0.&&
        std::floor(n)==n&&n<=double(maximum),"arbor_store_invalid_integer");return std::uint64_t(n);
}
QByteArray Json(const QJsonObject& value){return QJsonDocument(value).toJson(QJsonDocument::Compact)+'\n';}
QByteArray Read(const QString& path,std::uint64_t maximum){
    const QFileInfo info(path);Need(info.isFile()&&!info.isSymLink()&&info.size()>0&&
        std::uint64_t(info.size())<=maximum,"arbor_store_file_bound_or_missing");
    QFile file(path);Need(file.open(QIODevice::ReadOnly),"arbor_store_read_open");
    const auto raw=file.readAll();Need(raw.size()==info.size()&&file.error()==QFileDevice::NoError,"arbor_store_read_incomplete");return raw;
}
QJsonObject Record(const QString& name,const QByteArray& raw){
    return {{"file",name},{"bytes",double(raw.size())},{"sha256",Hash(raw)}};
}
void Check(const QJsonObject& record,const QByteArray& raw,std::uint64_t maximum){
    Need(Integer(record["bytes"],maximum)==std::uint64_t(raw.size())&&record["sha256"].isString()&&
        Digest(record["sha256"].toString())&&record["sha256"].toString()==Hash(raw),"arbor_store_file_hash");
}
bool Member(const QString& name){
    return !name.isEmpty()&&name!="."&&name!=".."&&!name.contains('/')&&!name.contains('\\')&&
        !name.contains(':')&&!name.contains(QChar(0));
}
QJsonObject Request(const NativeRecognitionTrialRequest& request){
    NativeRecognitionTrialExecutor validator;validator.Queue(request);
    Need(request.recordThresholdPotential&&request.somaLayout==RecognitionSomaLayout::FullPhysicalReceiver&&
        request.resetPolicy==RecognitionResetPolicy::PerTrial,"arbor_store_full_physical_request_required");
    QJsonArray pattern;for(int i=0;i<request.pattern.GetRows();++i)pattern.append(request.pattern(i,0));
    return {{"run_id",Text(request.runId)},{"trial_id",Text(request.trialId)},{"sample_id",Text(request.sampleId)},
        {"label",Text(request.label)},{"pattern_hash",Text(request.patternHash)},{"pattern_isi",pattern},
        {"duration_s",request.duration},{"maximum_samples",double(request.maximumSamples)},
        {"reset_policy","reset_per_trial"},{"record_threshold_potential",true},{"soma_layout","full_physical_receiver"}};
}
QJsonArray Events(const std::vector<AxonePulseEvent>& events){
    QJsonArray out;for(const auto& e:events)out.append(QJsonObject{{"onset_tick",double(e.onsetTick)},
        {"end_tick",double(e.endTick)},{"peak",e.peak},{"right_censored",e.rightCensored}});return out;
}
QJsonObject Physical(const AxoneArborReceiverReadout& r){
    QJsonArray terminals;for(const auto& path:r.terminalEvents)terminals.append(Events(path));
    return {{"id",Text(r.id)},{"model_before",r.modelBefore},{"model_after",r.modelAfter},
        {"terminal_events",terminals},{"neuron_events",Events(r.neuronEvents)}};
}
QString Root(const QString& root){
    Need(QDir::isAbsolutePath(root)&&QFileInfo(root).isDir()&&!QFileInfo(root).isSymLink(),"arbor_store_root");
    return QFileInfo(root).canonicalFilePath();
}
struct Window {QString root,directory;QJsonObject manifest,declaration;};
Window Open(const QString& root,const std::string& reference,const AxoneArborObservationStoreLimits& limits){
    Limits(limits);Window out;out.root=Root(root);const auto key=Text(reference);Need(Digest(key),"arbor_store_reference");
    out.directory=QDir(out.root).filePath(key);Need(QFileInfo(out.directory).isDir()&&!QFileInfo(out.directory).isSymLink(),"arbor_store_window_directory");
    const auto raw=Read(QDir(out.directory).filePath("manifest.json"),2*1024*1024);
    Need(Hash(raw)==key,"arbor_store_manifest_hash");out.manifest=ParseStrictNativeJsonBytes(raw,2*1024*1024);
    Need(out.manifest["kind"]=="axone_arbor_observation_window"&&out.manifest["schema_version"]==1&&
        out.manifest["compression"]=="qt_qcompress_zlib_v1"&&out.manifest["members"].isArray(),"arbor_store_manifest_schema");
    const auto header=Read(QDir(out.root).filePath("store.json"),1024*1024);
    Check(out.manifest["store_header"].toObject(),header,1024*1024);
    const auto h=ParseStrictNativeJsonBytes(header,1024*1024);
    Need(h["kind"]=="axone_arbor_observation_store"&&h["schema_version"]==1,"arbor_store_header_schema");
    const auto declaration=out.manifest["declaration"].toObject();const auto name=declaration["file"].toString();
    Need(Member(name)&&name.startsWith("declaration-")&&name.endsWith(".json"),"arbor_store_declaration_name");
    const auto bytes=Read(QDir(out.root).filePath(name),1024*1024);Check(declaration,bytes,1024*1024);
    out.declaration=ParseStrictNativeJsonBytes(bytes,1024*1024);
    Need(out.declaration["kind"]=="axone_arbor_expected_window"&&out.declaration["schema_version"]==1&&
        out.declaration["phase"]==out.manifest["phase"]&&out.declaration["ordinal"]==out.manifest["ordinal"]&&
        out.declaration["receivers"].isArray(),"arbor_store_declaration_schema");
    const auto n=out.declaration["receivers"].toArray().size();Need(n>0&&n<=16,"arbor_store_declared_roster");
    const auto members=out.manifest["members"].toArray();Need(!members.isEmpty()&&members.size()<=33,"arbor_store_member_count");
    std::set<QString> names;std::uint64_t total=std::uint64_t(raw.size());
    for(const auto& value:members){Need(value.isObject(),"arbor_store_member_object");const auto member=value.toObject();
        const auto file=member["file"].toString();Need(Member(file)&&file.endsWith(".json.z")&&names.insert(file).second,"arbor_store_member_name");
        total+=Integer(member["bytes"],limits.maximumWindowBytes);Need(total<=limits.maximumWindowBytes,"arbor_store_window_budget");
        Need(Integer(member["json_bytes"],limits.maximumJsonBytes)>0&&Digest(member["sha256"].toString())&&
            Digest(member["json_sha256"].toString()),"arbor_store_member_bounds");}
    return out;
}
QByteArray Unpack(const Window& window,const QJsonObject& member,const AxoneArborObservationStoreLimits& limits){
    const auto raw=Read(QDir(window.directory).filePath(member["file"].toString()),limits.maximumWindowBytes);
    Check(member,raw,limits.maximumWindowBytes);Need(raw.size()>=4,"arbor_store_compression_header");
    std::uint64_t declared=0;for(int i=0;i<4;++i)declared=(declared<<8)|static_cast<unsigned char>(raw[i]);
    Need(declared==Integer(member["json_bytes"],limits.maximumJsonBytes)&&declared>0,"arbor_store_compression_bound");
    const auto json=qUncompress(raw);Need(std::uint64_t(json.size())==declared&&Hash(json)==member["json_sha256"].toString(),"arbor_store_json_hash");return json;
}
}
struct AxoneArborObservationStore::Impl {
    struct Declared {std::vector<AxoneArborRecognitionRecipient> requests;QJsonObject record;bool attempted=false;std::string reference;};
    QString root;AxoneArborObservationStoreLimits limits;QJsonObject header;
    std::map<std::pair<std::string,unsigned>,Declared> declarations;
    std::map<std::string,std::pair<std::string,unsigned>> references;
    std::uint64_t bytes=0;unsigned files=0;bool faulted=false;
    void Write(const QString& directory,const QString& name,const QByteArray& raw){
        Need(Member(name)&&!QFileInfo::exists(QDir(directory).filePath(name)),"arbor_store_would_overwrite");
        Need(!raw.isEmpty()&&std::uint64_t(raw.size())<=limits.maximumStoreBytes-bytes&&files<limits.maximumFiles,"arbor_store_total_budget");
        QSaveFile file(QDir(directory).filePath(name));file.setDirectWriteFallback(false);
        Need(file.open(QIODevice::WriteOnly)&&file.write(raw)==raw.size()&&file.commit(),"arbor_store_atomic_write");
        bytes+=std::uint64_t(raw.size());++files;
    }
};
AxoneArborObservationStore::AxoneArborObservationStore(QString root,AxoneArborObservationStoreLimits limits)
    :implementation(std::make_unique<Impl>()){
    Limits(limits);Need(QDir::isAbsolutePath(root)&&!QFileInfo::exists(root),"arbor_store_fresh_absolute_root_required");
    const QFileInfo info(QDir::cleanPath(root));auto parent=info.dir();Need(parent.exists()&&parent.mkdir(info.fileName()),"arbor_store_create_root");
    auto& s=*implementation;s.root=Root(root);s.limits=limits;
    const auto raw=Json({{"kind","axone_arbor_observation_store"},{"schema_version",1},{"compression","qt_qcompress_zlib_v1"},
        {"potential_units","arbitrary_model_units"},{"maximum_json_bytes",double(limits.maximumJsonBytes)},
        {"maximum_window_bytes",double(limits.maximumWindowBytes)},{"maximum_store_bytes",double(limits.maximumStoreBytes)},
        {"maximum_windows",int(limits.maximumWindows)},{"maximum_files",int(limits.maximumFiles)}});
    s.Write(s.root,"store.json",raw);s.header=Record("store.json",raw);
}
AxoneArborObservationStore::~AxoneArborObservationStore()=default;
void AxoneArborObservationStore::DeclareWindow(const std::string& phase,unsigned ordinal,
    const std::vector<AxoneArborRecognitionRecipient>& expected){
    auto& s=*implementation;Need(!s.faulted&&!phase.empty()&&!expected.empty()&&expected.size()<=16&&
        s.declarations.size()<s.limits.maximumWindows&&!s.declarations.count({phase,ordinal}),"arbor_store_duplicate_or_invalid_declaration");
    QJsonArray roster;std::set<std::string> ids;const auto first=Request(expected.front().trial);
    for(const auto& recipient:expected){Need(!recipient.receiverId.empty()&&ids.insert(recipient.receiverId).second,"arbor_store_duplicate_receiver");
        const auto request=Request(recipient.trial);
        for(const auto* key:{"trial_id","sample_id","pattern_hash","pattern_isi","duration_s","maximum_samples"})
            Need(request[key]==first[key],"arbor_store_not_one_common_packet");
        roster.append(QJsonObject{{"receiver_id",Text(recipient.receiverId)},{"request",request}});}
    const auto raw=Json({{"kind","axone_arbor_expected_window"},{"schema_version",1},{"phase",Text(phase)},
        {"ordinal",double(ordinal)},{"receivers",roster}});
    Need(raw.size()<=1024*1024,"arbor_store_declaration_size");const auto name="declaration-"+Hash(raw)+".json";
    try{s.Write(s.root,name,raw);s.declarations.emplace(std::make_pair(phase,ordinal),Impl::Declared{expected,Record(name,raw),false,{}});}
    catch(...){s.faulted=true;throw;}
}
std::string AxoneArborObservationStore::StoreWindow(const std::string& phase,unsigned ordinal,const AxoneArborRecognitionResult& result){
    auto& s=*implementation;const auto found=s.declarations.find({phase,ordinal});
    Need(!s.faulted&&found!=s.declarations.end()&&!found->second.attempted,"arbor_store_window_not_declared_or_already_attempted");
    auto& declared=found->second;declared.attempted=true;
    try{
        Need(result.observations.size()<=32&&result.physical.receivers.size()<=32,"arbor_store_diagnostic_roster_bound");
        const auto pending="pending-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        Need(QDir(s.root).mkdir(pending),"arbor_store_private_staging");const auto directory=QDir(s.root).filePath(pending);
        QJsonArray members;std::uint64_t windowBytes=0;
        auto write=[&](const QString& name,const QString& role,const QString& receiver,const QJsonObject& value){
            const auto json=Json(value);Need(std::uint64_t(json.size())<=s.limits.maximumJsonBytes,"arbor_store_json_budget");
            const auto raw=qCompress(json,6);Need(!raw.isEmpty()&&std::uint64_t(raw.size())<=s.limits.maximumWindowBytes-windowBytes,"arbor_store_window_budget");
            s.Write(directory,name,raw);windowBytes+=std::uint64_t(raw.size());auto record=Record(name,raw);
            record["role"]=role;record["receiver_id"]=receiver;record["json_bytes"]=double(json.size());record["json_sha256"]=Hash(json);members.append(record);
        };
        QJsonArray reasons;for(const auto& reason:result.physical.reasons)reasons.append(Text(reason));
        write("joint.json.z","joint","",{{"kind","axone_arbor_joint_physical_observation"},{"schema_version",1},
            {"capture_complete",result.captureComplete},{"physical_capture_complete",result.physical.captureComplete},
            {"samples",double(result.physical.samples)},{"bindings",result.physical.bindings},{"stimulus",result.physical.stimulus},
            {"tree_before",result.physical.treeBefore},{"tree_after",result.physical.treeAfter},
            {"source_events",Events(result.physical.sourceEvents)},{"reasons",reasons},
            {"native_scalars",double(result.nativeScalars)},{"native_events",double(result.nativeEvents)}});
        bool loadable=result.captureComplete&&result.physical.captureComplete&&
            result.observations.size()==declared.requests.size()&&result.physical.receivers.size()==declared.requests.size();
        const auto count=std::max(result.observations.size(),result.physical.receivers.size());
        for(unsigned i=0;i<count;++i){const auto id=i<declared.requests.size()?Text(declared.requests[i].receiverId):QString();
            const auto actual=i<result.physical.receivers.size()?Text(result.physical.receivers[i].id):QString();
            write(QString::number(i)+".receiver.json.z","receiver",id,{{"kind","axone_arbor_receiver_observation"},{"schema_version",1},
                {"receiver_id",actual},{"declared_receiver_id",id},
                {"physical",i<result.physical.receivers.size()?QJsonValue(Physical(result.physical.receivers[i])):QJsonValue(QJsonValue::Null)},
                {"native",i<result.observations.size()?QJsonValue(NativeRecognitionTrialJson(result.observations[i])):QJsonValue(QJsonValue::Null)}});
            loadable=loadable&&i<declared.requests.size()&&i<result.physical.receivers.size()&&
                actual==Text(declared.requests[i].receiverId)&&i<result.observations.size()&&
                result.observations[i].complete&&result.observations[i].valid;}
        QString validationError;
        if(loadable){try{for(unsigned i=0;i<declared.requests.size();++i){
                Need(result.observations[i].request.somaLayout==declared.requests[i].trial.somaLayout,
                    "arbor_store_observed_soma_layout_changed");
                ValidateNativeRecognitionObservation(declared.requests[i].trial,result.observations[i]);}}
            catch(const std::exception& error){loadable=false;validationError=QString::fromUtf8(error.what());}}
        const auto raw=Json({{"kind","axone_arbor_observation_window"},{"schema_version",1},{"phase",Text(phase)},
            {"ordinal",double(ordinal)},{"compression","qt_qcompress_zlib_v1"},{"store_header",s.header},
            {"declaration",declared.record},{"calibration_loadable",loadable},{"validation_error",validationError},{"members",members}});
        Need(raw.size()<=2*1024*1024&&std::uint64_t(raw.size())<=s.limits.maximumWindowBytes-windowBytes,"arbor_store_manifest_budget");
        s.Write(directory,"manifest.json",raw);const auto reference=Hash(raw);
        Need(!QFileInfo::exists(QDir(s.root).filePath(reference))&&QDir(s.root).rename(pending,reference),"arbor_store_publish_window");
        declared.reference=reference.toStdString();s.references.emplace(declared.reference,std::make_pair(phase,ordinal));return declared.reference;
    }catch(...){s.faulted=true;throw;}
}
NativeRecognitionTrialObservation AxoneArborObservationStore::ReadObservation(const QString& root,const std::string& reference,
    const std::string& receiver,const NativeRecognitionTrialRequest& expected,AxoneArborObservationStoreLimits limits){
    const auto window=Open(root,reference,limits);const auto signature=Request(expected);unsigned declarations=0;
    for(const auto& value:window.declaration["receivers"].toArray()){const auto row=value.toObject();if(row["receiver_id"]!=Text(receiver))continue;
        Need(row["request"].isObject()&&row["request"].toObject()==signature,"arbor_store_independent_request_mismatch");++declarations;}
    Need(declarations==1&&window.manifest["calibration_loadable"].isBool()&&window.manifest["calibration_loadable"].toBool(),"arbor_store_not_a_complete_calibration_observation");
    QJsonObject selected;unsigned matches=0;
    for(const auto& value:window.manifest["members"].toArray()){const auto row=value.toObject();
        if(row["role"]=="receiver"&&row["receiver_id"]==Text(receiver)){selected=row;++matches;}}
    Need(matches==1,"arbor_store_receiver_missing_or_duplicate");const auto raw=Unpack(window,selected,limits);
    const auto envelope=ParseStrictNativeJsonBytes(raw,std::size_t(limits.maximumJsonBytes));
    Need(envelope["kind"]=="axone_arbor_receiver_observation"&&envelope["schema_version"]==1&&
        envelope["receiver_id"]==Text(receiver)&&envelope["declared_receiver_id"]==Text(receiver)&&
        envelope["physical"].isObject()&&envelope["native"].isObject(),"arbor_store_receiver_envelope");
    return DecodeNativeRecognitionObservation(envelope["native"].toObject(),expected);
}
NativeRecognitionTrialObservation AxoneArborObservationStore::LoadObservation(const std::string& reference,const std::string& receiver)const{
    const auto& s=*implementation;const auto ref=s.references.find(reference);Need(ref!=s.references.end(),"arbor_store_unknown_reference");
    const auto& declared=s.declarations.at(ref->second);const auto found=std::find_if(declared.requests.begin(),declared.requests.end(),
        [&](const auto& item){return item.receiverId==receiver;});Need(found!=declared.requests.end(),"arbor_store_unknown_receiver");
    return ReadObservation(s.root,reference,receiver,found->trial,s.limits);
}
QJsonObject AxoneArborObservationStore::AuditWindow(const QString& root,const std::string& reference,AxoneArborObservationStoreLimits limits){
    const auto window=Open(root,reference,limits);std::set<QString> expected{"manifest.json"};std::uint64_t bytes=0;
    for(const auto& value:window.manifest["members"].toArray()){const auto record=value.toObject();
        const auto raw=Unpack(window,record,limits);ParseStrictNativeJsonBytes(raw,std::size_t(limits.maximumJsonBytes));
        expected.insert(record["file"].toString());bytes+=Integer(record["bytes"],limits.maximumWindowBytes);}
    std::set<QString> actual;for(const auto& name:QDir(window.directory).entryList(QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot))actual.insert(name);
    Need(actual==expected,"arbor_store_window_namespace_changed");
    return {{"kind","axone_arbor_observation_window_file_audit"},{"complete",true},{"reference",Text(reference)},
        {"files",int(expected.size())},{"compressed_member_bytes",double(bytes)},{"calibration_loadable",window.manifest["calibration_loadable"]},
        {"classification_evaluated",false},{"full_P8_accepted",false}};
}
QJsonObject AxoneArborObservationStore::Report()const{
    const auto& s=*implementation;QJsonArray windows;for(const auto& entry:s.declarations)windows.append(QJsonObject{
        {"phase",Text(entry.first.first)},{"ordinal",double(entry.first.second)},{"declaration",entry.second.record},
        {"store_attempted",entry.second.attempted},{"window_reference",Text(entry.second.reference)}});
    return {{"kind","axone_arbor_observation_store"},{"schema_version",1},{"root",s.root},{"faulted",s.faulted},
        {"stored_windows",int(s.references.size())},{"written_files",int(s.files)},{"written_bytes",double(s.bytes)},
        {"declarations",windows},{"compression","qt_qcompress_zlib_v1"},{"in_memory_observation_history_retained",false},
        {"full_window_members_audited_on_each_primary_load",false},{"classification_evaluated",false},{"full_P8_accepted",false}};
}
}
