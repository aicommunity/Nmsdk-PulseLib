#include "ModelArchive.h"
#include "AxoneNetworkArchive.h"
#include "AxoneArborArchive.h"
#include "NativeCalculationPolicy.h"
#include "NativeOperationChecks.h"
#include "../../../../Rdk/Core/Engine/UClassImageRegistry.h"
#include "../../../../Rdk/Core/Engine/UComponentFactory.h"
#include "../NPulseNeuron.h"
#include "../NPulseMembrane.h"
#include "../NDatasetMatrix.h"
#include "../NAxoneTreeChain.h"
#include "../NPulseSynapseCommon.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <typeinfo>

namespace NmsdkTools {
namespace {
using namespace RDK;
const char* GraphRoot = "TimeLearnerNativeGraph";

[[noreturn]] void Fail(const char* code, const QString& detail)
{ throw ModelArchiveError(code, detail.toStdString()); }

QString RequiredString(const QJsonObject& object, const char* key)
{
    if(!object[key].isString() || object[key].toString().trimmed().isEmpty()) Fail("invalid_archive_field", key);
    return object[key].toString();
}

struct Lease
{
    UEPtr<UStorage> storage;
    UEPtr<UContainer> object;
    bool hasBoundary = false;
    ~Lease()
    {
        if(object)
        {
            // Rehearsal/failing-import instances must not remain listeners of
            // a caller-owned stimulus after being returned to the pool.
            if(hasBoundary)
                if(auto net = dynamic_pointer_cast<UNet>(object)) net->BreakLinks();
            storage->ReturnObject(object);
        }
    }
    UEPtr<UContainer> Release() { auto result = object; object = 0; return result; }
};

UEPtr<UNet> Take(UEPtr<UStorage> storage, UEPtr<UEnvironment> environment, const QString& name)
{
    if(!storage->CheckClass(name.toStdString())) Fail("missing_archive_class", name);
    auto object = dynamic_pointer_cast<UNet>(storage->TakeObject(name.toStdString()));
    if(!object) Fail("unsupported_archive_class", name);
    object->SetEnvironment(environment);
    return object;
}

QJsonObject Identity(UEPtr<UContainer> model, const ModelBoundarySources& boundarySources = {})
{
    auto identity = IdentifyModel(model, boundarySources);
    if(!identity["valid"].toBool()) Fail("invalid_model_identity", QString::fromStdString(model->GetName()) + ": " +
        QString::fromUtf8(QJsonDocument(identity["diagnostics"].toArray()).toJson(QJsonDocument::Compact)));
    return identity;
}

void RequireMatch(const QJsonObject& identity, UEPtr<UContainer> model,
                  const ModelBoundarySources& boundarySources = {})
{
    auto check = VerifyModelIdentity(identity, model, boundarySources);
    if(!check["valid"].toBool() || !check["match"].toBool())
    {
        QString detail=check["reason"].toString()+": "+check["first_difference"].toString();
        if(check["valid"].toBool() && check["first_difference"]==QJsonValue("model.bindings.size"))
        {
            // Keep identity strict. A bounded endpoint delta distinguishes a
            // missing native connection from a duplicate link after rebuild.
            const auto actual=IdentifyModel(model,boundarySources);
            if(actual["valid"].toBool())
            {
                const auto expectedBindings=identity["model"].toObject()["bindings"].toArray();
                const auto actualBindings=actual["model"].toObject()["bindings"].toArray();
                const auto counts=[](const QJsonArray& bindings) {
                    std::map<QByteArray,int> result;
                    for(const auto& binding:bindings)++result[QJsonDocument(binding.toObject()).toJson(QJsonDocument::Compact)];
                    return result;
                };
                const auto expected=counts(expectedBindings),observed=counts(actualBindings);
                const auto delta=[](const auto& first,const auto& second) {
                    QJsonArray entries;int total=0;
                    for(const auto& [binding,count]:first)
                    {
                        const auto other=second.find(binding);
                        const int missing=count-(other==second.end()?0:other->second);
                        if(missing<=0)continue;
                        total+=missing;
                        if(entries.size()<8)entries.append(QJsonObject{{"count",missing},
                            {"binding",QJsonDocument::fromJson(binding).object()}});
                    }
                    return QJsonObject{{"total",total},{"first_eight",entries}};
                };
                const QJsonObject diagnostic{{"expected_count",int(expectedBindings.size())},
                    {"actual_count",int(actualBindings.size())},{"missing",delta(expected,observed)},
                    {"unexpected",delta(observed,expected)}};
                detail+="; binding_delta="+QString::fromUtf8(QJsonDocument(diagnostic).toJson(QJsonDocument::Compact));
            }
        }
        Fail("archive_model_mismatch",detail);
    }
}

QString XmlDigest(const QString& xml)
{ return QString::fromLatin1(QCryptographicHash::hash(xml.toUtf8(), QCryptographicHash::Sha256).toHex()); }

// Cursor is the component node in a private serialization tree. StepDuration
// is measured wall-time telemetry, not physics or a continuation checkpoint.
// Keep scheduler limits, connection state and every other field intact. Never
// write the live model or traverse arbitrary nodes just because of their name.
void NormalizeSnapshotTelemetry(USerStorageXML& xml, UEPtr<UContainer> model)
{
    const auto fail = [&] { Fail("archive_serialization_failed", "native StepDuration/component layout"); };
    if(xml.GetNumNodes("State") != 1 || !xml.SelectNode("State")) fail();
    if(xml.GetNumNodes("StepDuration") != 1 || !xml.SelectNode("StepDuration")) fail();
    if(xml.GetNumNodes() != 0 || xml.GetNodeAttribute("PType") != std::to_string(ptPubSysState) ||
       !xml.SetNodeText("0")) fail();
    xml.SelectUp(); xml.SelectUp();
    if(xml.GetNumNodes("Components") != 1 || !xml.SelectNode("Components") ||
       xml.GetNumNodes() != model->GetNumComponents()) fail();
    for(int index = 0; index < model->GetNumComponents(); ++index)
    {
        const auto child = model->GetComponentByIndex(index);
        if(!child || xml.GetNumNodes(child->GetName()) != 1 || !xml.SelectNode(child->GetName())) fail();
        NormalizeSnapshotTelemetry(xml, child);
        xml.SelectUp();
    }
    xml.SelectUp();
}

QJsonObject Snapshot(UEPtr<UContainer> model, const ModelBoundarySources& boundarySources = {})
{
    auto net = dynamic_pointer_cast<UNet>(model);
    if(!net) Fail("unsupported_archive_graph", "UNet required");
    auto identity = Identity(model, boundarySources);
    USerStorageXML xml;
    if(!xml.Create(GraphRoot) || !net->SaveComponent(&xml, true, ptPubParameter | ptPubState | pgSystem))
        Fail("archive_serialization_failed", model->GetName().c_str());
    xml.SelectRoot();
    if(xml.GetNumNodes(model->GetName()) != 1 || !xml.SelectNode(model->GetName()))
        Fail("archive_serialization_failed", "native component root");
    NormalizeSnapshotTelemetry(xml, model);
    xml.SelectRoot();
    std::string bytes;
    if(!xml.Save(bytes)) Fail("archive_serialization_failed", "native XML Save");
    const auto text = QString::fromStdString(bytes);
    if(text.toUtf8().toStdString() != bytes) Fail("invalid_xml_encoding", "UTF8 required");
    QJsonObject snapshot;
    snapshot["component_name"] = QString::fromStdString(model->GetName());
    snapshot["component_class"] = QString::fromStdString(model->GetCompClassName());
    snapshot["native_xml"] = text; snapshot["native_xml_sha256"] = XmlDigest(text);
    snapshot["identity"] = identity;
    return snapshot;
}

std::set<QString> Classes(const QJsonObject& identity)
{
    std::set<QString> result;
    for(const auto& entry : identity["model"].toObject()["nodes"].toArray())
    {
        auto node = entry.toObject(); result.insert(RequiredString(node, "class"));
        auto parameters = node["parameters"].toObject();
        for(auto i = parameters.begin(); i != parameters.end(); ++i)
        {
            // Structural class selectors also govern future growth and need
            // definitions even when no instance of that class currently exists.
            if(!i.key().endsWith("ClassName")) continue;
            const auto data = i.value().toObject()["data"].toObject();
            if(data["type"].toString() == "utf8" && !data["value"].toString().isEmpty())
                result.insert(data["value"].toString());
        }
    }
    return result;
}

void ValidateMetadata(const QJsonObject& metadata, const QJsonObject& identity)
{
    QString rate;
    for(const auto& entry : identity["model"].toObject()["nodes"].toArray())
    {
        const auto node = entry.toObject(); const auto frequency = RequiredString(node,"frequency_hz");
        bool ok = false;
        if(frequency.toUInt(&ok) == 0 || !ok || (!rate.isEmpty() && rate != frequency))
            Fail("unsupported_multirate_archive", node["path"].toString());
        rate = frequency;
    }
    RequiredString(metadata, "implementation_id");
    const auto state = RequiredString(metadata, "state_kind");
    if(state != "model_spec" && state != "learned_solo" && state != "recognition" && state != "diagnostic" && state != "diagnostic_recognition") Fail("invalid_state_kind", state);
    const bool diagnostic=state=="diagnostic" || state=="diagnostic_recognition";
    const bool recognition=(state=="recognition" || state=="diagnostic_recognition") && metadata.contains("recognition_schema_version");
    if(state=="diagnostic_recognition" && !recognition)Fail("invalid_recognition_verification", "diagnostic conversion requires explicit recognition metadata");
    if(!metadata["training"].isObject() || !metadata["calibration"].isObject() || !metadata["conversion"].isObject())
        Fail("incomplete_model_metadata", "training/calibration/conversion required");
    const auto training = metadata["training"].toObject();
    const auto status = RequiredString(training, "status");
    if(state == "model_spec")
    {
        if(status != "not_trained") Fail("invalid_training_metadata", "model_spec must not claim training");
    }
    else
    {
        const std::set<QString> statuses=diagnostic?
            std::set<QString>{"search_unresolved","budget_exhausted","external_stop","invalid_model","invalid_observation"}:
            std::set<QString>{"exact","quantized","best_effort","search_unresolved","budget_exhausted","external_stop"};
        if(!statuses.count(status)) Fail("invalid_training_metadata", status);
        RequiredString(training, "target_id");
        const auto trainer = RequiredString(training, "trainer"), normalization = RequiredString(training, "normalization");
        if((trainer != "Classic" && trainer != "Branch") || (normalization != "N0" && normalization != "N1"))
            Fail("invalid_training_metadata", "trainer/normalization");
        const auto target = training["target_pattern"].toArray(), references = training["captured_per_input"].toArray();
        if(target.isEmpty() || (diagnostic?references.size()>target.size():target.size()!=references.size()))
            Fail("invalid_training_metadata", "target/reference dimension");
        for(const auto& value : target)
            if(!value.isDouble() || !std::isfinite(value.toDouble()) || value.toDouble() < 0.) Fail("invalid_training_metadata", "target value");
        for(const auto& value : references)
            if(!value.isDouble() || !std::isfinite(value.toDouble())) Fail("invalid_training_metadata", "reference value");
        if(diagnostic)
        {
            if(!training["certificate"].isNull() || !training["reference_complete"].isBool() ||
                training["reference_complete"].toBool()!=(target.size()==references.size()))
                Fail("invalid_training_metadata", "diagnostic reference/certificate claim");
            RequiredString(training,"reason");RequiredString(training,"capture_revision");
            const auto epoch=training["capture_epoch"];
            if(!epoch.isDouble() || !std::isfinite(epoch.toDouble()) || epoch.toDouble()<0. ||
                epoch.toDouble()>9007199254740991. || std::floor(epoch.toDouble())!=epoch.toDouble())
                Fail("invalid_training_metadata", "diagnostic capture epoch");
        }
        else
        {
            const auto certificate = training["certificate"].toObject();
            // Versioned recognition metadata retains the original solo proof;
            // it must not relabel that proof as verification of a scaled graph.
            const auto expectedIdentity=recognition?metadata["conversion"].toObject()["source_solo_identity"]:identity["sha256"];
            if(certificate["state_identity"] != expectedIdentity || certificate["status"] != training["status"])
                Fail("certificate_model_mismatch", "certificate does not identify the exported state");
        }
        if(recognition)
        {
            const auto verification=metadata["recognition_verification"].toObject();
            if(metadata["recognition_schema_version"]!=QJsonValue(1) || training["scope"]!=QJsonValue("source_solo") ||
               verification["status"]!=QJsonValue("unverified") || verification["model_identity"]!=identity["sha256"] ||
               !verification.contains("certificate") || !verification["certificate"].isNull() ||
               metadata["conversion"].toObject()["mode"]!=QJsonValue("parallel"))
                Fail("invalid_recognition_verification", "converted state requires separate verification");
        }
    }
    const auto calibration = metadata["calibration"].toObject();
    const auto calibrationStatus = RequiredString(calibration, "status");
    const std::set<QString> calibrationStatuses{"fixed","calibrated","nonseparable","invalid"};
    if(!calibrationStatuses.count(calibrationStatus)) Fail("invalid_calibration_metadata", calibrationStatus);
    RequiredString(calibration, "protocol");
    if(!calibration["threshold"].isDouble() || !std::isfinite(calibration["threshold"].toDouble()))
        Fail("invalid_calibration_metadata", "threshold");
    const auto ltPath = RequiredString(calibration, "ltzone_path");
    bool actualLtZone = false, matchedThreshold = false;
    for(const auto& entry : identity["model"].toObject()["caches"].toArray())
        actualLtZone = actualLtZone || entry.toObject()["cached_ltzone"].toString() == ltPath;
    for(const auto& entry : identity["model"].toObject()["nodes"].toArray())
    {
        const auto node = entry.toObject();
        if(node["path"].toString() != ltPath) continue;
        const auto data = node["parameters"].toObject()["Threshold"].toObject()["data"].toObject();
        const auto text = data["value"].toString(); bool ok = false;
        const std::uint64_t bits = text.toULongLong(&ok,16); double threshold;
        std::memcpy(&threshold,&bits,sizeof(threshold));
        matchedThreshold = ok && text.size() == 16 && data["type"].toString() == "binary64" &&
            threshold == calibration["threshold"].toDouble();
    }
    if(!actualLtZone || !matchedThreshold) Fail("calibration_model_mismatch", ltPath);
    const auto conversion = metadata["conversion"].toObject();
    const auto mode = RequiredString(conversion, "mode");
    if(mode != "none" && mode != "parallel") Fail("invalid_conversion_metadata", mode);
    if(state != "recognition" && state != "diagnostic_recognition" && mode != "none") Fail("invalid_conversion_metadata", "solo/spec cannot be converted");
    if(mode == "parallel")
    {
        if(RequiredString(conversion, "source_solo_identity").size() != 64 || conversion["factors"].toArray().isEmpty())
            Fail("invalid_conversion_metadata", "origin and factors required");
        for(const auto& value : conversion["factors"].toArray())
            if(!value.isDouble() || !std::isfinite(value.toDouble()) || value.toDouble() <= 0.) Fail("invalid_conversion_metadata", "factor");
    }
}

void CheckXmlNode(USerStorageXML& xml, const QString& path, const std::map<QString,QJsonObject>& nodes,
                  const std::set<QString>& inheritedFeedback = {})
{
    const auto found = nodes.find(path);
    if(found == nodes.end()) Fail("unexpected_archive_node", path);
    const auto expected = found->second;
    if(QString::fromStdString(xml.GetNodeAttribute("Class")) != expected["class"].toString())
        Fail("archive_node_class_mismatch", path);
    const auto parameters = expected["parameters"].toObject();
    for(auto i = parameters.begin(); i != parameters.end(); ++i)
    {
        bool present = false;
        for(const auto* section : {"Parameters", "State"})
        {
            if(xml.GetNumNodes(section) > 1) Fail("duplicate_archive_section", path);
            if(!xml.SelectNode(section)) continue;
            const auto count = xml.GetNumNodes(i.key().toStdString());
            if(count > 1) Fail("duplicate_archive_parameter", path + ":" + i.key());
            if(count==1)
            {
                const auto parameter=i.value().toObject();
                const auto data=parameter["data"].toObject();
                // Native readers select the actual property's C++ type and
                // may ignore a contradictory XML Type tag. Validate scalar
                // declarations before loading even a resigned DATA1 archive.
                if(!parameter["binding"].toBool() && xml.SelectNode(i.key().toStdString()))
                {
                    const auto type=xml.GetNodeAttribute("Type");
                    const auto kind=data["type"].toString();
                    auto domain=UXmlIntegralDomain::Nominal;
                    if(kind=="signed_integer")domain=UXmlIntegralDomain::SignedValue;
                    if(kind=="unsigned_integer")domain=UXmlIntegralDomain::UnsignedValue;
                    if(domain!=UXmlIntegralDomain::Nominal &&
                       (!SamePortableXmlType(type,type,domain,xml.GetNodeText()) ||
                        QString::fromStdString(xml.GetNodeText())!=data["value"].toString()))
                        Fail("archive_parameter_type_or_value_mismatch",path+":"+i.key());
                    const char* scalar=kind=="binary64"?"double":kind=="boolean"?"bool":kind=="utf8"?"std::string":nullptr;
                    if(scalar && !SamePortableXmlType(type,scalar))
                        Fail("archive_parameter_type_or_value_mismatch",path+":"+i.key());
                    xml.SelectUp();
                }
            }
            present = present || count == 1; xml.SelectUp();
        }
        if(!present && !(i.key()=="FeedbackGain" && inheritedFeedback.count(path)))
            Fail("missing_archive_parameter", path + ":" + i.key());
    }
    if(xml.GetNumNodes("Components") != 1 || !xml.SelectNode("Components")) Fail("missing_archive_components", path);
    const auto children = expected["child_order"].toArray();
    if(xml.GetNumNodes() != children.size()) Fail("archive_child_count_mismatch", path);
    for(int i = 0; i < children.size(); ++i)
    {
        if(!xml.SelectNode(i)) Fail("missing_archive_child", path);
        const auto name = QString::fromStdString(xml.GetNodeName());
        if(name != children[i].toString()) Fail("archive_child_order_mismatch", path);
        CheckXmlNode(xml, path + "." + name, nodes,inheritedFeedback); xml.SelectUp();
    }
    xml.SelectUp();
}

void CheckSnapshot(const QJsonObject& snapshot,const std::set<QString>& inheritedFeedback = {})
{
    const auto text = RequiredString(snapshot, "native_xml");
    if(snapshot["native_xml_sha256"].toString() != XmlDigest(text)) Fail("native_xml_digest_mismatch", "graph");
    const auto identity = snapshot["identity"].toObject();
    if(!identity["valid"].toBool() || (identity["schema_version"] != QJsonValue(1) && identity["schema_version"] != QJsonValue(2)) ||
       identity["model"].toObject()["schema_version"] != identity["schema_version"] ||
       identity["kind"].toString() != "semantic_model_identity" ||
       identity["canonical_encoding"].toString() != "length-framed-utf8-binary64-v1" ||
       !identity["diagnostics"].isArray() || !identity["diagnostics"].toArray().isEmpty() ||
       identity["sha256"].toString() != CanonicalModelDataSha256(identity["model"]))
        Fail("invalid_archive_identity", "graph");
    std::map<QString,QJsonObject> nodes;
    for(const auto& entry : identity["model"].toObject()["nodes"].toArray())
    {
        auto node = entry.toObject(); auto path = RequiredString(node, "path");
        if(!nodes.emplace(path,node).second) Fail("duplicate_archive_node", path);
    }
    if(!nodes.count("$") || nodes.at("$")["class"] != snapshot["component_class"])
        Fail("invalid_archive_root", "class");
    for(const auto& path:inheritedFeedback)
        if(!nodes.count(path) || !nodes.at(path)["parameters"].toObject().contains("FeedbackGain"))
            Fail("invalid_inherited_feedback_parameter",path);
    USerStorageXML xml;
    if(!xml.Load(text.toStdString(), GraphRoot) || xml.GetNumNodes() != 1 ||
       !xml.SelectNode(RequiredString(snapshot,"component_name").toStdString()))
        Fail("invalid_native_xml", "root");
    CheckXmlNode(xml, "$", nodes,inheritedFeedback);
}

bool SamePortableSnapshot(QJsonObject first,QJsonObject second)
{
    CheckSnapshot(first);CheckSnapshot(second);
    if(first["identity"]!=second["identity"] || first["component_name"]!=second["component_name"])return false;
    // ModelIdentity already describes integer properties as exact signed or
    // unsigned values, not C++ ABI layouts. Apply that owner contract only to
    // those verified scalar fields. Dynamic state and unknown nodes remain
    // nominal; no property-name whitelist or global long/u64 alias is used.
    USerStorageXML::PortableIntegralFields fields;
    std::map<QString,QJsonObject> nodes;
    for(const auto& entry:first["identity"].toObject()["model"].toObject()["nodes"].toArray())
    {const auto node=entry.toObject();nodes.emplace(node["path"].toString(),node);}
    std::function<void(const QString&,std::vector<std::string>)> collect;
    collect=[&](const QString& path,std::vector<std::string> xmlPath) {
        const auto found=nodes.find(path);if(found==nodes.end())Fail("unexpected_archive_node",path);
        const auto parameters=found->second["parameters"].toObject();
        for(auto i=parameters.begin();i!=parameters.end();++i)
        {
            const auto parameter=i.value().toObject();if(parameter["binding"].toBool())continue;
            const auto kind=parameter["data"].toObject()["type"].toString();
            if(kind!="signed_integer" && kind!="unsigned_integer")continue;
            for(const auto* section:{"Parameters","State"})
            {
                auto field=xmlPath;field.push_back(section);field.push_back(i.key().toStdString());
                fields.emplace(std::move(field),kind=="signed_integer"?UXmlIntegralDomain::SignedValue:UXmlIntegralDomain::UnsignedValue);
            }
        }
        for(const auto& child:found->second["child_order"].toArray())
        {
            auto next=xmlPath;next.push_back("Components");next.push_back(child.toString().toStdString());
            collect(path+"."+child.toString(),std::move(next));
        }
    };
    collect("$",{GraphRoot,first["component_name"].toString().toStdString()});
    USerStorageXML left,right;
    if(!left.Load(first["native_xml"].toString().toStdString(),GraphRoot) ||
       !right.Load(second["native_xml"].toString().toStdString(),GraphRoot) ||
       !left.SamePortableSerialization(right,fields))return false;
    // Original XML bytes and their digests have already been checked. The
    // complete token comparison above is mandatory before comparing the rest.
    for(auto* snapshot:{&first,&second})
    {snapshot->remove("native_xml");snapshot->remove("native_xml_sha256");}
    return first==second;
}

// A class image is a definition, not an input-buffer checkpoint. The native
// NPMembraneBio feedback consumer sums this disconnected matrix, so its empty
// buffer and one exact zero are the same neutral input. Copy/Take/Load can
// produce either extent. Canonicalize only this private XML copy; never change
// the live graph, shared prototype, connected input or other native classes.
QJsonObject CanonicalPrivateMembraneImage(QJsonObject snapshot,const QString& nativeClass)
{
    CheckSnapshot(snapshot);
    if(nativeClass!="NPMembraneBio" || snapshot["component_class"]!=QJsonValue(nativeClass))return snapshot;
    const auto model=snapshot["identity"].toObject()["model"].toObject();
    const QJsonValue endpoint("$:InputFeedbackSignal");
    for(const auto& entry:model["bindings"].toArray())
    {
        const auto binding=entry.toObject();
        if(binding["target"]==endpoint || binding["source"]==endpoint)return snapshot;
    }
    USerStorageXML xml;
    if(!xml.Load(snapshot["native_xml"].toString().toStdString(),GraphRoot) ||
       !xml.SelectNode(snapshot["component_name"].toString().toStdString()) ||
       xml.GetNumNodes("State")!=1 || !xml.SelectNode("State") ||
       xml.GetNumNodes("InputFeedbackSignal")!=1 || !xml.SelectNode("InputFeedbackSignal"))return snapshot;
    const auto type=xml.GetNodeAttribute("Type");
    const auto rows=xml.GetNodeAttribute("Rows"),cols=xml.GetNodeAttribute("Cols");
    const auto text=xml.GetNodeText();
    bool valid=false;
    const double value=QString::fromStdString(text).toDouble(&valid);
    const bool empty=rows=="0" && cols=="0" && text.empty();
    const bool neutralScalar=rows=="1" && cols=="1" && valid && std::isfinite(value) && value==0.;
    if((type!="MDMatrix<d>" && type!="MDMatrix<double>") || xml.GetNumNodes()!=0 ||
       xml.GetNodeAttribute("PType")!=std::to_string(ptInput|ptPubState) ||
       xml.GetNodeAttribute("IoType")!="17" || (!empty && !neutralScalar))return snapshot;
    // Serialize both neutral representations through the same XML path. The
    // native parser expands empty string nodes on Load; doing this only for
    // the scalar cache makes unrelated empty tags differ on the next export.
    if(!xml.SetNodeAttribute("Rows","0") || !xml.SetNodeAttribute("Cols","0") || !xml.SetNodeText(""))
        Fail("archive_serialization_failed","private membrane neutral feedback");
    xml.SelectRoot();std::string bytes;
    if(!xml.Save(bytes))Fail("archive_serialization_failed","private membrane native XML Save");
    snapshot["native_xml"]=QString::fromStdString(bytes);
    snapshot["native_xml_sha256"]=XmlDigest(snapshot["native_xml"].toString());
    CheckSnapshot(snapshot);
    return snapshot;
}

std::map<QString, UIPropertyOutput*> BoundaryOutputs(const QJsonObject& identity,
                                                    const ModelBoundarySources& sources)
{
    std::map<QString, UIPropertyOutput*> outputs;
    for(const auto& source : sources)
    {
        auto output = dynamic_cast<const UIPropertyOutput*>(source.first);
        if(!output || !(source.first->GetType() & ptOutput) ||
           !dynamic_cast<const UVBaseDataProperty<MDMatrix<double>>*>(source.first) ||
           source.second.trimmed().isEmpty() || !outputs.emplace(source.second,const_cast<UIPropertyOutput*>(output)).second)
            Fail("invalid_boundary_sources", "distinct matrix-double outputs required");
    }
    QJsonArray expected;
    for(const auto& output : outputs) expected.append(QJsonObject{{"id",output.first},{"type","matrix_binary64"}});
    const auto semantic = identity["model"].toObject();
    if((outputs.empty() && identity["schema_version"] != QJsonValue(1)) ||
       (!outputs.empty() && (identity["schema_version"] != QJsonValue(2) || semantic["stimulus_ports"] != QJsonValue(expected))))
        Fail("boundary_sources_mismatch", "archive ports must match supplied outputs exactly");
    return outputs;
}

UEPtr<UContainer> LoadSnapshot(const QJsonObject& snapshot, UEPtr<UStorage> storage, UEPtr<UEnvironment> environment,
                              const ModelBoundarySources& boundarySources = {},const std::set<QString>& inheritedFeedback = {})
{
    CheckSnapshot(snapshot,inheritedFeedback);
    const auto outputs = BoundaryOutputs(snapshot["identity"].toObject(),boundarySources);
    auto object = Take(storage, environment, snapshot["component_class"].toString());
    Lease lease{storage, object,!boundarySources.empty()};
    object->UnInit();
    USerStorageXML xml;
    if(!xml.Load(snapshot["native_xml"].toString().toStdString(), GraphRoot) ||
       !xml.SelectNode(snapshot["component_name"].toString().toStdString())) Fail("invalid_native_xml", "load root");
    TProjectLoadDiagnostics diagnostics;
    if(!object->LoadComponent(&xml, true, &diagnostics) || !diagnostics.errors.empty() || !diagnostics.warnings.empty())
        Fail("native_model_load_failed", object->GetName().c_str());
    InitializeNative(object);
    const auto bindings = snapshot["identity"].toObject()["model"].toObject()["bindings"].toArray();
    std::set<QString> portTargets;
    for(const auto& entry : bindings)
        if(entry.toObject()["kind"].toString() == "stimulus_port") portTargets.insert(entry.toObject()["target"].toString());
    auto endpoint = [&](const QString& path) -> std::pair<UEPtr<UContainer>,std::string> {
        const auto separator = path.lastIndexOf(':'); const auto component = path.left(separator);
        if(separator < 1 || (component != "$" && !component.startsWith("$."))) Fail("invalid_boundary_binding",path);
        auto owner = component == "$" ? static_pointer_cast<UContainer>(object) : object->GetComponentL(component.mid(2).toStdString(),true);
        return {owner,path.mid(separator+1).toStdString()};
    };
    for(const auto& target : portTargets)
    {
        auto destination = endpoint(target); auto owner = destination.first; const auto& name = destination.second;
        auto property = owner ? owner->FindProperty(name) : UEPtr<UIProperty>();
        auto input = property ? dynamic_cast<UIPropertyInput*>(property.Get()) : nullptr;
        auto connector = dynamic_pointer_cast<UConnector>(owner);
        if(!input || !(property->GetType() & ptInput) || !connector || input->UsesExternalDataSource())
            Fail("boundary_binding_failed", target + ": invalid native endpoint");
        // Build may supply the profile's default source. This explicitly
        // declared input owns its complete archived slot list, including any
        // internal sources mixed with ports. Other inputs are left to native
        // Load/Build and the final complete graph comparison.
        std::vector<UCItem> previous; connector->GetCItem(name,previous);
        for(int i=int(previous.size())-1;i>=0;--i)
            previous[i].Item->Disconnect(connector,previous[i].Name,name,i);
        const auto direct = input->GetDataSources();
        for(int i=int(direct.size())-1;i>=0;--i)
            if(!input->ResetPointer(i,const_cast<UIPropertyOutput*>(dynamic_cast<const UIPropertyOutput*>(direct[i]))))
                Fail("boundary_binding_failed",target + ": cannot detach previous direct source");
        std::map<int,QJsonObject> expected;
        for(const auto& entry : bindings)
        {
            const auto binding = entry.toObject();
            if(binding["target"].toString() != target) continue;
            bool ok=false; const int slot=binding["slot"].toString().toInt(&ok);
            if(!ok || slot < 0 || slot >= bindings.size() || !expected.emplace(slot,binding).second)
                Fail("invalid_boundary_binding",target);
        }
        int next=0;
        for(const auto& entry : expected)
        {
            if(entry.first != next++) Fail("invalid_boundary_binding",target + ": noncontiguous slots");
            const auto binding=entry.second; UIPropertyOutput* output=nullptr;
            if(binding["kind"].toString() == "stimulus_port")
            {
                auto source=outputs.find(binding["source"].toString());
                if(source != outputs.end()) output=source->second;
            }
            else if(binding["kind"].toString() == "property_pointer")
            {
                auto source=endpoint(binding["source"].toString());
                if(source.first) output=dynamic_cast<UIPropertyOutput*>(source.first->FindProperty(source.second).Get());
            }
            auto sourceItem=output ? dynamic_cast<UItem*>(output->GetOwner()) : nullptr;
            if(!sourceItem || !sourceItem->IsReady() || !sourceItem->IsInit())
                Fail("boundary_binding_failed",target + ": missing/unready source");
            int actualSlot=entry.first;
            if(!sourceItem->Connect(connector,output->GetName(),name,actualSlot,true) || actualSlot != entry.first)
                Fail("boundary_binding_failed",target + ": native Connect slot mismatch");
        }
    }
    RequireMatch(snapshot["identity"].toObject(), object,boundarySources);
    return lease.Release();
}

// Model archives are explicitly NOT dynamic checkpoints. Serialize the native
// reset state on a private import, never by resetting the caller's live graph
// or assigning zero to a list of guessed state properties. Reset may establish
// nonzero resting outputs. Every physical parameter and connection must remain
// identical, including individual learned values and heterogeneous children.
QJsonObject RestSnapshot(UEPtr<UContainer> model,const ModelBoundarySources& boundarySources = {})
{
    if(!model || !model->GetStorage() || !model->GetEnvironment())
        Fail("invalid_archive_context", "model/storage/environment");
    auto graph=Snapshot(model,boundarySources);CheckSnapshot(graph);
    Lease rest{model->GetStorage(),LoadSnapshot(graph,model->GetStorage(),model->GetEnvironment(),boundarySources),
        !boundarySources.empty()};
    InitializeAndResetNative(rest.object);
    RequireMatch(graph["identity"].toObject(),rest.object,boundarySources);
    auto result=Snapshot(rest.object,boundarySources);CheckSnapshot(result);
    return result;
}

struct ImageSource { QString kind, base; UEPtr<UContainer> prototype; };
ImageSource Source(UEPtr<UStorage> storage, const QString& name)
{
    if(!storage->CheckClass(name.toStdString())) Fail("missing_archive_class", name);
    auto factory = storage->GetComponentFactory(name.toStdString());
    auto image = dynamic_pointer_cast<UVirtualMethodFactory>(factory);
    if(!image) return {"native_required", {}, {}};
    auto prototype = image->GetComponent();
    if(!prototype) Fail("invalid_image_factory", name);
    if(prototype->GetClass() == ForbiddenId || prototype->GetClass() == factory->GetClassId())
        return {"native_required", {}, {}};
    return {"derived_image", QString::fromStdString(storage->FindClassName(prototype->GetClass())), prototype};
}

QJsonObject ImageSnapshot(UEPtr<UStorage> storage, UEPtr<UEnvironment> environment,
                         const QString& name, const ImageSource& source)
{
    UEPtr<UContainer> object;
    if(source.kind == "native_required") object = Take(storage, environment, name);
    else object = source.prototype->Alloc(storage, false);
    Lease lease{storage, object};
    if(!object) Fail("image_copy_failed", name);
    // A pooled native-required instance can already be initialized. Init alone
    // does not guarantee a fresh reset state for this private image snapshot.
    object->SetEnvironment(environment); InitializeAndResetNative(object);
    auto snapshot=RestSnapshot(object);
    return CanonicalPrivateMembraneImage(snapshot,source.kind=="derived_image"?source.base:name);
}
QJsonArray ImageDefinitions(UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,
    const QJsonObject& identity,const std::vector<std::string>& additionalImageRoots)
{
    QJsonArray definitions; std::set<QString> done, visiting;
    std::function<void(const QString&)> capture = [&](const QString& name) {
        if(done.count(name)) return;
        if(!visiting.insert(name).second) Fail("image_dependency_cycle", name);
        auto source = Source(storage, name);
        auto snapshot = ImageSnapshot(storage, environment, name, source); CheckSnapshot(snapshot);
        auto dependencies = Classes(snapshot["identity"].toObject());
        dependencies.erase(name);
        if(!source.base.isEmpty()) dependencies.insert(source.base);
        for(const auto& dependency : dependencies) capture(dependency);
        QJsonObject definition;
        definition["name"] = name; definition["kind"] = source.kind; definition["base_class"] = source.base;
        definition["snapshot"] = snapshot;
        QJsonArray dependenciesJson; for(const auto& dependency : dependencies) dependenciesJson.append(dependency);
        definition["dependencies"] = dependenciesJson;
        definitions.append(definition); visiting.erase(name); done.insert(name);
    };
    for(const auto& name : Classes(identity)) capture(name);
    for(const auto& name:additionalImageRoots)capture(QString::fromStdString(name));
    return definitions;
}
}

QJsonArray CaptureModelImageDefinitions(UEPtr<UContainer> model,const ModelBoundarySources& boundarySources,
    const std::vector<std::string>& additionalImageRoots)
{
    if(!model || !model->GetStorage() || !model->GetEnvironment())Fail("invalid_archive_context","model/storage/environment");
    return ImageDefinitions(model->GetStorage(),model->GetEnvironment(),Identity(model,boundarySources),additionalImageRoots);
}
QString ModelImageDefinitionsFingerprint(const QJsonArray& definitions)
{
    if(definitions.isEmpty() || definitions.size()>4096)Fail("invalid_image_definition_count","1..4096 required");
    QJsonObject semantic;std::set<QString> names;std::map<QString,std::set<QString>> edges;
    for(const auto& value:definitions)
    {
        if(!value.isObject())Fail("invalid_image_definition","object required");
        const auto definition=value.toObject();const auto name=RequiredString(definition,"name");
        const auto kind=RequiredString(definition,"kind");
        if(definition.size()!=5 || !names.insert(name).second || !definition["base_class"].isString() ||
            !definition["snapshot"].isObject() || !definition["dependencies"].isArray() ||
            (kind!="native_required" && kind!="derived_image"))Fail("invalid_image_definition",name);
        const auto snapshot=definition["snapshot"].toObject();CheckSnapshot(snapshot);
        auto expected=Classes(snapshot["identity"].toObject());expected.erase(name);
        const auto base=definition["base_class"].toString();if(!base.isEmpty())expected.insert(base);
        std::set<QString> actual;
        for(const auto& dependency:definition["dependencies"].toArray())
            if(!dependency.isString() || !actual.insert(dependency.toString()).second)Fail("invalid_image_dependencies",name);
        if(expected!=actual || (kind=="derived_image" && base.isEmpty()) ||
            (kind=="native_required" && !base.isEmpty()))Fail("invalid_image_dependencies",name);
        edges.emplace(name,std::move(actual));
        semantic[name]=QJsonObject{{"kind",kind},{"base_class",base},
            {"model",snapshot["identity"].toObject()["model"]}};
    }
    for(const auto& value:definitions)for(const auto& dependency:value.toObject()["dependencies"].toArray())
        if(!names.count(dependency.toString()))Fail("missing_image_dependency",dependency.toString());
    std::set<QString> done,visiting;
    std::function<void(const QString&,unsigned)> visit=[&](const QString& name,unsigned depth) {
        if(done.count(name))return;
        if(depth>128 || !visiting.insert(name).second)Fail("image_dependency_cycle_or_depth",name);
        for(const auto& next:edges.at(name))visit(next,depth+1);
        visiting.erase(name);done.insert(name);
    };
    for(const auto& name:names)visit(name,0);
    return CanonicalModelDataSha256(semantic);
}

QJsonObject ExportModelArchive(UEPtr<UContainer> model, const QJsonObject& metadata,
                               const ModelBoundarySources& boundarySources,const std::vector<std::string>& additionalImageRoots)
try
{
    if(!model || !model->GetStorage() || !model->GetEnvironment()) Fail("invalid_archive_context", "model/storage/environment");
    if(!dynamic_pointer_cast<NMSDK::NPulseNeuron>(model)) Fail("unsupported_archive_model", "NPulseNeuron graph required");
    auto storage = model->GetStorage(); auto environment = model->GetEnvironment();
    auto graph = RestSnapshot(model,boundarySources); CheckSnapshot(graph);
    ValidateMetadata(metadata, graph["identity"].toObject());
    // Prove the native serializer represents this graph, including direct links
    // regenerated by native Build, before emitting an apparently usable archive.
    Lease rehearsal{storage, LoadSnapshot(graph, storage, environment,boundarySources),!boundarySources.empty()};
    const auto definitions=ImageDefinitions(storage,environment,graph["identity"].toObject(),additionalImageRoots);
    QJsonObject archive;
    archive["schema_version"] = boundarySources.empty() ? 1 : 2; archive["kind"] = "timelearner_model_archive";
    archive["encoding"] = boundarySources.empty() ? "native-xml-and-model-identity-v1" : "native-xml-and-model-identity-v2";
    archive["dynamic_checkpoint"] = false;
    archive["metadata"] = metadata; archive["graph"] = graph; archive["class_definitions"] = definitions;
    archive["sha256"] = CanonicalModelDataSha256(archive);
    return archive;
}
catch(const UException& error) { Fail("native_archive_export_failed",QString::fromStdString(std::string(typeid(error).name())+": "+error.what())); }

UEPtr<UContainer> ClonePhysicalGraphForEdit(UEPtr<UContainer> model,const ModelBoundarySources& sources)
try
{
    if(!model || !model->GetStorage() || !model->GetEnvironment() || !dynamic_pointer_cast<NMSDK::NPulseNeuron>(model))
        Fail("invalid_edit_clone_context","native neuron/storage/environment required");
    auto snapshot=Snapshot(model,sources);CheckSnapshot(snapshot);
    return LoadSnapshot(snapshot,model->GetStorage(),model->GetEnvironment(),sources);
}
catch(const UException& error) { Fail("native_edit_clone_failed",QString::fromStdString(error.what())); }

QJsonObject ExportPhysicalGraphForEdit(UEPtr<UContainer> model,const ModelBoundarySources& sources)
{
    if(!model || !dynamic_pointer_cast<NMSDK::NPulseNeuron>(model))
        Fail("invalid_edit_snapshot_context","native neuron required");
    auto snapshot=Snapshot(model,sources);CheckSnapshot(snapshot);return snapshot;
}
UEPtr<UContainer> ImportPhysicalGraphForEdit(const QJsonObject& snapshot,UEPtr<UStorage> storage,
    UEPtr<UEnvironment> environment,const ModelBoundarySources& sources)
{
    if(!storage || !environment)Fail("invalid_edit_snapshot_context","storage/environment required");
    Lease candidate{storage,LoadSnapshot(snapshot,storage,environment,sources),!sources.empty()};
    if(!dynamic_pointer_cast<NMSDK::NPulseNeuron>(candidate.object))
        Fail("invalid_edit_snapshot_context","native neuron required");
    return candidate.Release();
}

namespace {
ModelBoundarySources SectionInputSources(UEPtr<UContainer> section){
    if(!section || (!dynamic_pointer_cast<NMSDK::NAxoneChain>(section) && !dynamic_pointer_cast<NMSDK::NAxoneChainAndDelay>(section)))
        Fail("unsupported_attachment_section","native axon carrier required");
    auto property=section->FindProperty("Input");auto input=property?dynamic_cast<UIPropertyInput*>(property.Get()):nullptr;
    if(!input || input->UsesExternalDataSource() || !input->CanInspectDataSources())Fail("invalid_attachment_section_input","inspectable root Input required");
    const auto sources=input->GetDataSources();if(sources.size()>1 || (input->IsConnected() && sources.empty()))
        Fail("invalid_attachment_section_input","at most one ordinary property source");
    ModelBoundarySources ports;if(!sources.empty())ports[sources.front()]="attachment_input";return ports;
}
}
QJsonObject AxoneSectionAttachmentProfile(UEPtr<UContainer> section){
    const auto identity=IdentifyModel(section,SectionInputSources(section));
    if(!identity["valid"].toBool())Fail("invalid_attachment_section_identity","complete native physical carrier required");
    auto model=identity["model"].toObject();QJsonArray bindings;
    for(const auto& entry:model["bindings"].toArray()){
        const auto binding=entry.toObject();
        if(binding["kind"]==QJsonValue("stimulus_port") && binding["target"]!=QJsonValue("$:Input"))
            Fail("attachment_section_has_other_external_input",binding["target"].toString());
        if(binding["target"]!=QJsonValue("$:Input"))bindings.append(binding);
    }
    model["bindings"]=bindings;model.remove("stimulus_ports");model["schema_version"]=1;return model;
}
UEPtr<UContainer> CloneDetachedAxoneSection(UEPtr<UContainer> section){
    const auto ports=SectionInputSources(section);const auto expected=AxoneSectionAttachmentProfile(section);
    if(!section->GetStorage() || !section->GetEnvironment())Fail("invalid_attachment_section_context","storage/environment required");
    const auto snapshot=RestSnapshot(section,ports);CheckSnapshot(snapshot);
    Lease clone{section->GetStorage(),LoadSnapshot(snapshot,section->GetStorage(),section->GetEnvironment(),ports),true};
    auto connector=dynamic_pointer_cast<UConnector>(clone.object);auto property=clone.object->FindProperty("Input");
    auto input=property?dynamic_cast<UIPropertyInput*>(property.Get()):nullptr;
    if(!connector || !input)Fail("invalid_attachment_section_input","native connector missing");
    std::vector<UCItem> previous;connector->GetCItem("Input",previous);
    for(int i=int(previous.size())-1;i>=0;--i)previous[i].Item->Disconnect(connector,previous[i].Name,"Input",i);
    const auto direct=input->GetDataSources();for(int i=int(direct.size())-1;i>=0;--i)
        if(!input->ResetPointer(i,const_cast<UIPropertyOutput*>(dynamic_cast<const UIPropertyOutput*>(direct[i]))))
            Fail("attachment_input_detach_failed","direct binding");
    InitializeNative(clone.object);
    if(input->IsConnected() || input->UsesExternalDataSource() || !input->GetDataSources().empty() || AxoneSectionAttachmentProfile(clone.object)!=expected)
        Fail("attachment_clone_profile_changed","only root Input may differ");
    return clone.Release();
}

QJsonObject ExportAxoneTreeSnapshot(UEPtr<UContainer> tree,const ModelBoundarySources& sources)
try
{
    if(!tree || !tree->GetStorage() || !tree->GetEnvironment() ||
       !dynamic_pointer_cast<NMSDK::NAxoneTreeChain>(tree))
        Fail("invalid_axone_snapshot_context","NAxoneTreeChain/storage/environment required");
    const auto graph=RestSnapshot(tree,sources);CheckSnapshot(graph);
    QJsonObject result{{"kind","axone_tree_edit_snapshot"},{"schema_version",1},
        {"dynamic_checkpoint",false},{"graph",graph}};
    result["sha256"]=CanonicalModelDataSha256(result);
    return result;
}
catch(const UException& error){Fail("native_axone_snapshot_export_failed",QString::fromStdString(error.what()));}

UEPtr<UContainer> ImportAxoneTreeSnapshot(const QJsonObject& snapshot,UEPtr<UStorage> storage,
    UEPtr<UEnvironment> environment,const ModelBoundarySources& sources)
try
{
    const std::set<QString> keys{"kind","schema_version","dynamic_checkpoint","graph","sha256"};
    for(auto it=snapshot.begin();it!=snapshot.end();++it)
        if(!keys.count(it.key()))Fail("unknown_axone_snapshot_field",it.key());
    if(snapshot.size()!=int(keys.size()) || snapshot["kind"]!=QJsonValue("axone_tree_edit_snapshot") ||
       snapshot["schema_version"]!=QJsonValue(1) || snapshot["dynamic_checkpoint"]!=QJsonValue(false) ||
       !snapshot["graph"].isObject() || !storage || !environment)
        Fail("invalid_axone_snapshot_context","closed schema/storage/environment required");
    auto unsignedSnapshot=snapshot;unsignedSnapshot.remove("sha256");
    if(snapshot["sha256"]!=QJsonValue(CanonicalModelDataSha256(unsignedSnapshot)))
        Fail("axone_snapshot_digest_mismatch","snapshot");
    const auto graph=snapshot["graph"].toObject();CheckSnapshot(graph);
    Lease candidate{storage,LoadSnapshot(graph,storage,environment,sources),!sources.empty()};
    if(!dynamic_pointer_cast<NMSDK::NAxoneTreeChain>(candidate.object))
        Fail("invalid_axone_snapshot_context","NAxoneTreeChain required");
    return candidate.Release();
}
catch(const UException& error){Fail("native_axone_snapshot_import_failed",QString::fromStdString(error.what()));}

UEPtr<UContainer> ImportFeedbackProfileGraphForEdit(const QJsonObject& snapshot,UEPtr<UStorage> storage,
    UEPtr<UEnvironment> environment,const std::map<std::string,std::string>& classRenames,
    std::optional<double> feedbackGain,const ModelBoundarySources& boundarySources)
{
    CheckSnapshot(snapshot);
    if(!storage || !environment || (feedbackGain && (!std::isfinite(*feedbackGain) || *feedbackGain<0.)))
        Fail("invalid_feedback_import_context","storage/environment/finite nonnegative gain required");
    // Validate the original XML against its own complete identity before
    // removing any serialized gain. A derived image must not hide a corrupt
    // or contradictory source snapshot.
    Lease rehearsal{storage,LoadSnapshot(snapshot,storage,environment,boundarySources),!boundarySources.empty()};
    std::set<std::string> destinations,used;
    for(const auto& [oldName,newName]:classRenames)
    {
        if(oldName.empty() || newName.empty() || oldName==newName || classRenames.count(newName) ||
           !destinations.insert(newName).second)
            Fail("invalid_feedback_class_substitution",QString::fromStdString(oldName));
        auto oldObject=Take(storage,environment,QString::fromStdString(oldName));
        Lease oldImage{storage,oldObject};
        auto newObject=Take(storage,environment,QString::fromStdString(newName));
        Lease newImage{storage,newObject};
        if(typeid(*oldImage.object)!=typeid(*newImage.object))
            Fail("feedback_image_native_type_mismatch",QString::fromStdString(newName));
    }
    const auto rename=[&](const QString& name) {
        const auto found=classRenames.find(name.toStdString());
        if(found==classRenames.end())return name;
        used.insert(found->first);return QString::fromStdString(found->second);
    };
    const std::set<QString> classParameters{"MembraneClassName","LTMembraneClassName","LTZoneClassName",
        "ExcGeneratorClassName","InhGeneratorClassName","ExcChannelClassName","InhChannelClassName",
        "SynapseClassName","ExcSynapseClassName","InhSynapseClassName"};
    auto identity=snapshot["identity"].toObject();auto model=identity["model"].toObject();
    auto nodes=model["nodes"].toArray();std::map<QString,QJsonObject> originals;
    std::set<QString> inheritedGains;
    for(int i=0;i<nodes.size();++i)
    {
        auto node=nodes[i].toObject();const auto path=RequiredString(node,"path");
        if(!originals.emplace(path,node).second)Fail("invalid_feedback_source_graph",path);
        const auto originalClass=RequiredString(node,"class");node["class"]=rename(originalClass);
        auto parameters=node["parameters"].toObject();
        for(auto prop=parameters.begin();prop!=parameters.end();++prop)
        {
            if(!classParameters.count(prop.key()))continue;
            auto property=prop.value().toObject();auto data=property["data"].toObject();
            if(property["binding"]!=QJsonValue(false) || data["type"]!=QJsonValue("utf8"))
                Fail("unsupported_feedback_class_binding",path+":"+prop.key());
            data["value"]=rename(data["value"].toString());property["data"]=data;prop.value()=property;
        }
        if(parameters.contains("FeedbackGain"))
        {
            auto property=parameters["FeedbackGain"].toObject();auto data=property["data"].toObject();
            bool ok=false;const auto text=data["value"].toString();
            const std::uint64_t bits=text.toULongLong(&ok,16);double previous;std::memcpy(&previous,&bits,sizeof(previous));
            if(property["binding"]!=QJsonValue(false) || data["type"]!=QJsonValue("binary64") ||
               !ok || text.size()!=16 || !std::isfinite(previous) || previous<0.)
                Fail("unsupported_feedback_gain",path);
            const bool replaced=classRenames.count(originalClass.toStdString());
            if(feedbackGain && !replaced)Fail("feedback_gain_requires_derived_image",path);
            if(replaced)
            {
                auto prototype=Take(storage,environment,node["class"].toString());
                Lease image{storage,prototype};
                auto membrane=dynamic_pointer_cast<NMSDK::NPulseMembrane>(image.object);
                double expected=feedbackGain.value_or(previous);
                if(expected==0.)expected=0.; // ModelIdentity canonical binary64 zero.
                const auto binding=membrane?dynamic_cast<const UIPropertyInput*>(&membrane->FeedbackGain):nullptr;
                if(!membrane || (binding && (binding->IsConnected() || binding->UsesExternalDataSource())) ||
                   membrane->FeedbackGain.GetData()!=expected)
                    Fail("feedback_image_gain_mismatch",path);
                // No per-instance uniform repair: omit the old serialized
                // value, so native TakeObject/Load inherits the derived image.
                inheritedGains.insert(path);
                std::uint64_t newBits;std::memcpy(&newBits,&expected,sizeof(newBits));
                data["value"]=QString::number(qulonglong(newBits),16).rightJustified(16,'0');
                property["data"]=data;parameters["FeedbackGain"]=property;
            }
        }
        node["parameters"]=parameters;nodes[i]=node;
    }
    if(feedbackGain && inheritedGains.empty())Fail("feedback_no_membranes","source graph");
    model["nodes"]=nodes;identity["model"]=model;identity["sha256"]=CanonicalModelDataSha256(model);
    USerStorageXML xml;
    if(!xml.Load(snapshot["native_xml"].toString().toStdString(),GraphRoot) ||
       xml.GetNumNodes(snapshot["component_name"].toString().toStdString())!=1 ||
       !xml.SelectNode(snapshot["component_name"].toString().toStdString()))
        Fail("invalid_feedback_native_xml","source root");
    std::function<void(const QString&)> rewrite=[&](const QString& path) {
        const auto found=originals.find(path);
        if(found==originals.end())Fail("invalid_feedback_native_xml",path);
        const auto& original=found->second;
        const auto oldClass=RequiredString(original,"class");
        if(xml.GetNodeAttribute("Class")!=oldClass.toStdString() ||
           !xml.SetNodeAttribute("Class",rename(oldClass).toStdString()) ||
           xml.GetNumNodes("Parameters")!=1 || !xml.SelectNode("Parameters"))
            Fail("invalid_feedback_native_xml",path);
        const auto parameters=original["parameters"].toObject();
        for(auto prop=parameters.begin();prop!=parameters.end();++prop)
        {
            if(!classParameters.count(prop.key()))continue;
            const auto name=prop.key().toStdString();
            const auto previous=prop.value().toObject()["data"].toObject()["value"].toString();
            if(xml.GetNumNodes(name)!=1 || !xml.SelectNode(name) || xml.GetNodeText()!=previous.toStdString() ||
               !xml.SetNodeText(rename(previous).toStdString()))Fail("invalid_feedback_native_xml",path+":"+prop.key());
            xml.SelectUp();
        }
        if(inheritedGains.count(path))
        {
            if(xml.GetNumNodes("FeedbackGain")!=1 || !xml.SelectNode("FeedbackGain"))
                Fail("invalid_feedback_native_xml",path+":FeedbackGain");
            xml.DelNode(); // native cursor returns to Parameters.
        }
        xml.SelectUp();
        if(xml.GetNumNodes("Components")!=1 || !xml.SelectNode("Components"))
            Fail("invalid_feedback_native_xml",path+":Components");
        if(xml.GetNumNodes()!=original["child_order"].toArray().size())
            Fail("invalid_feedback_native_xml",path+":child count");
        for(int index=0;index<xml.GetNumNodes();++index)
        {
            if(!xml.SelectNode(index))Fail("invalid_feedback_native_xml",path);
            const auto child=QString::fromStdString(xml.GetNodeName());rewrite(path+"."+child);xml.SelectUp();
        }
        xml.SelectUp();
    };
    rewrite("$");
    if(used.size()!=classRenames.size())Fail("unused_feedback_class_substitution","declared classes must occur");
    xml.SelectRoot();std::string bytes;
    if(!xml.Save(bytes))Fail("feedback_native_serialization_failed","native Save");
    auto derived=snapshot;const auto text=QString::fromStdString(bytes);
    derived["component_class"]=rename(snapshot["component_class"].toString());
    derived["native_xml"]=text;derived["native_xml_sha256"]=XmlDigest(text);derived["identity"]=identity;
    // LoadSnapshot initializes/reset native dynamics and independently compares
    // the entire effective graph, including every saved individual parameter.
    // Only this private, already image-validated derivation may omit these
    // exact gain fields. All public source/archive loads retain strict XML
    // completeness, and the resulting object's full identity is still checked.
    Lease candidate{storage,LoadSnapshot(derived,storage,environment,boundarySources,inheritedGains),!boundarySources.empty()};
    if(!dynamic_pointer_cast<NMSDK::NPulseNeuron>(candidate.object))Fail("unsupported_edit_graph","NPulseNeuron required");
    return candidate.Release();
}

QJsonObject ExportDatasetSnapshot(UEPtr<UContainer> dataset)
{
    if(!dataset || !dynamic_pointer_cast<NMSDK::NDatasetMatrix>(dataset))Fail("unsupported_auxiliary_graph","NDatasetMatrix required");
    auto snapshot=RestSnapshot(dataset);CheckSnapshot(snapshot);QJsonArray required;
    for(const auto& name:Classes(snapshot["identity"].toObject()))required.append(name);
    snapshot["required_class_names"]=required;return snapshot;
}
UEPtr<UContainer> ImportDatasetSnapshot(const QJsonObject& snapshot,UEPtr<UStorage> storage,UEPtr<UEnvironment> environment)
{
    CheckSnapshot(snapshot);QJsonArray required;
    for(const auto& name:Classes(snapshot["identity"].toObject()))required.append(name);
    if(snapshot["required_class_names"]!=QJsonValue(required))Fail("auxiliary_dependencies_mismatch","classes");
    Lease candidate{storage,LoadSnapshot(snapshot,storage,environment)};
    if(!dynamic_pointer_cast<NMSDK::NDatasetMatrix>(candidate.object))Fail("unsupported_auxiliary_graph","NDatasetMatrix required");
    return candidate.Release();
}

bool SamePortableModelArchive(const QJsonObject& first,const QJsonObject& second)
{
    const auto validHeader=[](QJsonObject archive) {
        // Qt 5.15.2 take() extracts before detaching shared storage, changing
        // the caller's digest to null even though this object is a copy.
        const auto digest=archive.value("sha256");archive.remove("sha256");
        const int version=archive["schema_version"].toInt();
        return digest.isString() && digest.toString()==CanonicalModelDataSha256(archive) &&
            (version==1 || version==2) && archive["schema_version"]==QJsonValue(version) &&
            archive["kind"]==QJsonValue("timelearner_model_archive") &&
            archive["encoding"]==QJsonValue(QString("native-xml-and-model-identity-v%1").arg(version)) &&
            archive["dynamic_checkpoint"]==QJsonValue(false) && archive["graph"].isObject() &&
            archive["class_definitions"].isArray();
    };
    if(!validHeader(first) || !validHeader(second))return false;
    try
    {
        if(!SamePortableSnapshot(first["graph"].toObject(),second["graph"].toObject()))return false;
        const auto left=first["class_definitions"].toArray(),right=second["class_definitions"].toArray();
        if(left.size()!=right.size())return false;
        for(int index=0;index<left.size();++index)
        {
            if(!left[index].isObject() || !right[index].isObject())return false;
            auto a=left[index].toObject(),b=right[index].toObject();
            if(!a["snapshot"].isObject() || !b["snapshot"].isObject())return false;
            const auto imageClass=[](const QJsonObject& definition) {
                return definition["kind"]==QJsonValue("derived_image")?
                    definition["base_class"].toString():definition["name"].toString();
            };
            if(!SamePortableSnapshot(CanonicalPrivateMembraneImage(a["snapshot"].toObject(),imageClass(a)),
                                     CanonicalPrivateMembraneImage(b["snapshot"].toObject(),imageClass(b))))return false;
            a.remove("snapshot");b.remove("snapshot");if(a!=b)return false;
        }
        auto a=first,b=second;
        // Replace only the representations whose complete comparison passed.
        // Metadata, definitions' order/dependencies and unknown fields remain
        // exact; neither a comparison view nor a new digest is persisted.
        a["graph"]=b["graph"];a["class_definitions"]=b["class_definitions"];
        a.remove("sha256");b.remove("sha256");return a==b;
    }
    catch(const ModelArchiveError&){return false;}
}

namespace {
void PrepareDefinitions(const QJsonArray& definitions,UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,
                        const std::set<QString>& requiredClasses)
{
    if(!storage || !environment)Fail("invalid_archive_context", "storage/environment");
    std::set<QString> declared;
    // Validate every document and the complete ordered dependency closure before
    // registering the first image or constructing the imported learned model.
    for(const auto& entry : definitions)
    {
        const auto definition = entry.toObject(); const auto name = RequiredString(definition,"name");
        if(declared.count(name)) Fail("duplicate_class_definition", name);
        auto snapshot = definition["snapshot"].toObject(); CheckSnapshot(snapshot);
        if(snapshot["identity"].toObject()["schema_version"] != QJsonValue(1))
            Fail("image_has_boundary_ports", name);
        const auto kind = RequiredString(definition,"kind");
        auto dependencies = Classes(snapshot["identity"].toObject()); dependencies.erase(name);
        if(kind == "derived_image")
        {
            const auto base = RequiredString(definition,"base_class");
            if(base == name || snapshot["component_class"].toString() != base) Fail("invalid_image_base", name);
            dependencies.insert(base);
        }
        else if(kind != "native_required" || !definition["base_class"].toString().isEmpty() || snapshot["component_class"].toString() != name)
            Fail("invalid_image_definition", name);
        QJsonArray expected; for(const auto& dependency : dependencies) expected.append(dependency);
        if(definition["dependencies"] != QJsonValue(expected)) Fail("invalid_class_dependencies", name);
        for(const auto& dependency : dependencies)
            if(!declared.count(dependency)) Fail("missing_or_unordered_class_dependency", dependency);
        declared.insert(name);
    }
    for(const auto& name : requiredClasses)
        if(!declared.count(name)) Fail("missing_class_definition", name);
    for(const auto& entry : definitions)
    {
        const auto definition = entry.toObject(); const auto name = definition["name"].toString();
        const auto snapshot = definition["snapshot"].toObject();
        const bool existing = definition["kind"].toString() == "native_required" || storage->CheckClass(name.toStdString());
        if(existing)
        {
            auto source = Source(storage, name);
            if(source.kind != definition["kind"].toString() || source.base != definition["base_class"].toString())
                Fail("image_factory_mismatch", name);
            auto actual = ImageSnapshot(storage, environment, name, source);
            if(actual["identity"] != snapshot["identity"]) Fail("image_definition_collision", name);
        }
        // A matching registered image does not validate the supplied XML.
        // Reconstruct every definition through the native loader and compare
        // its effective model with the declared identity before accepting it.
        // Otherwise identical archives have different validity depending on
        // which images happened to be registered before import.
        Lease candidate{storage, LoadSnapshot(snapshot, storage, environment)};
        if(!existing)
        {
            RegisterClassImage(storage, name.toStdString(), candidate.object);
        }
    }
}
}

void PrepareModelArchive(const QJsonObject& archive,UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,const QString& implementationId)
try
{
    if(!storage || !environment) Fail("invalid_archive_context", "storage/environment");
    const int version = archive["schema_version"].toInt();
    if(version!=1 && version!=2)Fail("unsupported_archive_schema","version");
    if(archive["schema_version"] != QJsonValue(version) || archive["kind"].toString() != "timelearner_model_archive" ||
       archive["encoding"].toString() != QString("native-xml-and-model-identity-v%1").arg(version) || archive["dynamic_checkpoint"] != QJsonValue(false))
        Fail("unsupported_archive_schema", "header");
    auto payload = archive; payload.remove("sha256");
    if(archive["sha256"].toString() != CanonicalModelDataSha256(payload)) Fail("archive_digest_mismatch", "payload");
    const auto metadata = archive["metadata"].toObject();
    if(implementationId.isEmpty() || metadata["implementation_id"].toString() != implementationId)
        Fail("implementation_identity_mismatch", "runtime");
    const auto graph = archive["graph"].toObject(); CheckSnapshot(graph);
    ValidateMetadata(metadata, graph["identity"].toObject());
    if(!archive["class_definitions"].isArray()) Fail("missing_class_definitions", "array required");
    PrepareDefinitions(archive["class_definitions"].toArray(),storage,environment,Classes(graph["identity"].toObject()));
}
catch(const UException& error){Fail("native_archive_prepare_failed",QString::fromStdString(error.what()));}

UEPtr<UContainer> ImportModelArchive(const QJsonObject& archive, UEPtr<UStorage> storage,
    UEPtr<UEnvironment> environment, const QString& implementationId, const ModelBoundarySources& boundarySources)
try
{
    PrepareModelArchive(archive,storage,environment,implementationId);
    if(archive["schema_version"]!=QJsonValue(boundarySources.empty()?1:2))Fail("unsupported_archive_schema","boundary ports");
    const auto graph=archive["graph"].toObject();BoundaryOutputs(graph["identity"].toObject(),boundarySources);
    Lease imported{storage,LoadSnapshot(graph, storage, environment,boundarySources),!boundarySources.empty()};
    if(!dynamic_pointer_cast<NMSDK::NPulseNeuron>(imported.object)) Fail("unsupported_archive_model", "NPulseNeuron graph required");
    return imported.Release();
}
catch(const UException& error) { Fail("native_archive_import_failed",QString::fromStdString(std::string(typeid(error).name())+": "+error.what())); }

namespace {
using AxoneBindings=NMSDK::TimeLearner::AxoneNativeProbeBindings;
bool Hex(const QString& text,int length){
    if(text.size()!=length)return false;
    for(const auto ch:text)if(!((ch>='0' && ch<='9') || (ch>='a' && ch<='f')))return false;
    return true;
}
void CheckAxoneLineage(const QJsonObject& lineage){
    const std::set<QString> allowed{"run_id","source_commit","training_report_sha256","source_archive_manifest_sha256"};
    for(auto it=lineage.begin();it!=lineage.end();++it){
        if(!allowed.count(it.key()) || !it.value().isString())Fail("invalid_axone_lineage",it.key());
        const auto text=it.value().toString();
        if(it.key()=="run_id"){
            if(text.isEmpty() || text.size()>256)Fail("invalid_axone_lineage",it.key());
        }else if(!Hex(text,it.key()=="source_commit"?40:64))Fail("invalid_axone_lineage",it.key());
    }
}
void AxoneRate(UEPtr<UContainer> node,unsigned frequency){
    if(!node || !node->IsInit() || !node->IsReady() || node->GetTimeStep()!=frequency)
        Fail("invalid_axone_network_lifecycle","uniform initialized graph required");
    NMSDK::TimeLearner::RequireNativeCalculationScheduleNode(*node);
    for(int i=0;i<node->GetNumComponents();++i)AxoneRate(node->GetComponentByIndex(i),frequency);
}
QJsonObject AxoneBindingsDescription(const AxoneBindings& b){
    if(!b.network || !b.dataset || !b.tree || !b.receiver || b.paths.size()<2 || b.paths.size()>16)
        Fail("invalid_axone_network_bindings","missing participants");
    const auto network=b.network;const auto environment=network->GetEnvironment();
    if(!environment || environment->GetModel()!=network || environment->GetUseIndTimeStepFlag() ||
       network->GetNumComponents()!=3 || b.dataset->GetOwner()!=network || b.tree->GetOwner()!=network || b.receiver->GetOwner()!=network)
        Fail("invalid_axone_network_bindings","three passive top-level participants required");
    if(network->GetTimeStep()==0 || 1000000u%network->GetTimeStep()!=0)Fail("invalid_axone_archive_clock","native microsecond grid required");
    AxoneRate(UEPtr<UContainer>(network.Get()),network->GetTimeStep());NMSDK::TimeLearner::RequireNativeCalculationScheduleAncestors(*network);
    const auto dataset=b.dataset;auto source=dataset->GetComponentL<NMSDK::NPulseGeneratorTransit>("Generator1",true);
    if(!source || dataset->NumFeatures.GetData()!=1 || dataset->NumSamples.GetData()!=1 || dataset->Iteration.GetData()!=0 ||
       dataset->Generators.size()!=1 || dataset->Generators[0]!=source.Get() || dataset->MatrixData.GetCols()!=1 ||
       dataset->MaxSpikesPerFeature.GetData()<1 || dataset->MaxSpikesPerFeature.GetData()>4096 ||
       dataset->MatrixData.GetRows()!=dataset->MaxSpikesPerFeature.GetData() || dataset->StateGeneration.GetData()!=2 ||
       dataset->LoopSamples.GetData() || dataset->AdvanceSampleAfterBurst.GetData())
        Fail("invalid_axone_archive_source","ordinary single-feature matrix source required");
    double duration=0.;
    for(int i=0;i<dataset->MatrixData.GetRows();++i){const double gap=dataset->MatrixData(i,0);duration+=gap;
        if(!std::isfinite(gap) || gap<0. || !std::isfinite(duration))Fail("invalid_axone_archive_source","invalid ISI");}
    if(source->Amplitude.GetData()!=1. || !std::isfinite(source->PulseLength.GetData()) || source->PulseLength.GetData()<1./network->GetTimeStep() ||
       source->FrequencyDeviation.GetData()!=0. || source->UseTransitSignal.GetData() || source->UsePatternOutput.GetData() ||
       !std::isfinite(dataset->Delay.GetData()) || dataset->Delay.GetData()<=duration+source->PulseLength.GetData() ||
       !dataset->ResetDelay.GetData() || source->Frequency.GetData()!=0. || source->Delay.GetData()!=0.)
        Fail("invalid_axone_archive_source","explicit quiescent Reset required");
    const auto links=b.tree->Input.GetDataSources();
    if(links.size()!=1 || links[0]!=&source->Output || b.tree->Input.UsesExternalDataSource())
        Fail("invalid_axone_network_bindings","generator must directly feed the tree");
    std::set<std::string> ids,ports,banks,somas;QJsonArray paths;
    for(const auto& path:b.paths){
        if(path.id.empty() || !ids.insert(path.id).second || !ports.insert(path.port).second ||
           !banks.insert(path.membranePath).second || !somas.insert(path.somaPath).second)
            Fail("invalid_axone_network_bindings","duplicate path");
        auto terminal=b.tree->GetPortComponent(path.port);auto bank=b.receiver->GetComponentL<NMSDK::NPulseMembrane>(path.membranePath,true);
        auto soma=b.receiver->GetComponentL<NMSDK::NPulseMembrane>(path.somaPath,true);
        if(!terminal || !bank || !soma || bank->NumExcitatorySynapses.GetData()<1 || bank->NumExcitatorySynapses.GetData()>4096)
            Fail("invalid_axone_network_bindings","missing terminal or receiving bank");
        for(int i=1;i<=bank->NumExcitatorySynapses.GetData();++i){
            auto synapse=bank->GetComponentL<NMSDK::NPulseSynapseCommon>("ExcSynapse"+std::to_string(i),true);
            if(!synapse)Fail("invalid_axone_network_bindings","missing receiving synapse");
            const auto sources=synapse->Input.GetDataSources();
            if(sources.size()!=1 || sources[0]!=&terminal->Output || synapse->Input.UsesExternalDataSource())
                Fail("invalid_axone_network_bindings","whole bank must use its declared terminal");
        }
        paths.append(QJsonObject{{"id",QString::fromStdString(path.id)},{"port",QString::fromStdString(path.port)},
            {"membrane",QString::fromStdString(path.membranePath)},{"soma",QString::fromStdString(path.somaPath)}});
    }
    if(b.receiver->NumSomaMembraneParts.GetData()!=int(b.paths.size()))Fail("invalid_axone_network_bindings","soma/path count");
    const auto identity=NMSDK::TimeLearner::InspectAxoneNativeModel(b);const auto order=identity["root_order"].toArray();
    QJsonArray expected{QString::fromStdString(dataset->GetName()),QString::fromStdString(b.tree->GetName()),QString::fromStdString(b.receiver->GetName())};
    if(order!=expected)Fail("invalid_axone_network_bindings","source/tree/receiver scheduler order required");
    return {{"dataset",expected[0]},{"tree",expected[1]},{"receiver",expected[2]},{"paths",paths}};
}
void CheckAxoneNetworkArchive(const QJsonObject& archive){
    const std::set<QString> keys{"kind","schema_version","dynamic_checkpoint","training_attested","lineage_role","lineage", "graph",
        "class_definitions","image_definitions_sha256","bindings","physical_identity","sha256"};
    for(auto it=archive.begin();it!=archive.end();++it)if(!keys.count(it.key()))Fail("unknown_axone_network_archive_field",it.key());
    if(archive.size()!=int(keys.size()) || archive["kind"]!=QJsonValue("axone_network_archive") || archive["schema_version"]!=QJsonValue(1) ||
       archive["dynamic_checkpoint"]!=QJsonValue(false) || archive["training_attested"]!=QJsonValue(false) ||
       archive["lineage_role"]!=QJsonValue("external_reference_only") || !archive["lineage"].isObject() ||
       !archive["graph"].isObject() || !archive["class_definitions"].isArray() || !archive["bindings"].isObject() || !archive["physical_identity"].isObject())
        Fail("invalid_axone_network_archive","closed physical-only schema required");
    auto unsignedArchive=archive;unsignedArchive.remove("sha256");
    if(archive["sha256"]!=QJsonValue(CanonicalModelDataSha256(unsignedArchive)))Fail("axone_network_archive_digest_mismatch","payload");
    CheckAxoneLineage(archive["lineage"].toObject());const auto graph=archive["graph"].toObject();CheckSnapshot(graph);
    if(graph["identity"].toObject()["schema_version"]!=QJsonValue(1))Fail("invalid_axone_network_archive","closed graph required");
    if(archive["image_definitions_sha256"]!=QJsonValue(ModelImageDefinitionsFingerprint(archive["class_definitions"].toArray())))
        Fail("axone_network_image_fingerprint_mismatch","definitions");
    const auto bindings=archive["bindings"].toObject();const std::set<QString> bindingKeys{"dataset","tree","receiver","paths"};
    if(bindings.size()!=4 || !bindings["paths"].isArray())Fail("invalid_axone_network_bindings","closed description required");
    std::set<QString> rootNames;
    for(auto it=bindings.begin();it!=bindings.end();++it)if(!bindingKeys.count(it.key()))Fail("invalid_axone_network_bindings",it.key());
    for(const auto* key:{"dataset","tree","receiver"}){
        const auto name=RequiredString(bindings,key);
        if(name.contains('.') || name.contains(':') || !rootNames.insert(name).second)Fail("invalid_axone_network_bindings","root names");
    }
    const auto paths=bindings["paths"].toArray();if(paths.size()<2 || paths.size()>16)Fail("invalid_axone_network_bindings","path count");
    const std::set<QString> pathKeys{"id","port","membrane","soma"};
    for(const auto& entry:paths){
        if(!entry.isObject() || entry.toObject().size()!=4)Fail("invalid_axone_network_bindings","path description");
        const auto path=entry.toObject();for(auto it=path.begin();it!=path.end();++it)
            if(!pathKeys.count(it.key()) || !it.value().isString() || it.value().toString().isEmpty())Fail("invalid_axone_network_bindings",it.key());
    }
}
}

QJsonObject ExportAxoneNetworkArchive(const NMSDK::TimeLearner::AxoneNativeProbeBindings& b,const QJsonObject& lineage)
try
{
    CheckAxoneLineage(lineage);const auto bindings=AxoneBindingsDescription(b);
    UEPtr<UContainer> root=b.network.Get();const auto before=Identity(root);const auto clock=b.network->GetEnvironment()->GetTime().GetTime();
    const auto physical=NMSDK::TimeLearner::InspectAxoneNativeModel(b);const auto graph=RestSnapshot(root);
    const auto definitions=ImageDefinitions(b.network->GetStorage(),b.network->GetEnvironment(),graph["identity"].toObject(),{});
    QJsonObject archive{{"kind","axone_network_archive"},{"schema_version",1},{"dynamic_checkpoint",false},{"training_attested",false},
        {"lineage_role","external_reference_only"},{"lineage",lineage},{"graph",graph},{"class_definitions",definitions},
        {"image_definitions_sha256",ModelImageDefinitionsFingerprint(definitions)},{"bindings",bindings},{"physical_identity",physical}};
    archive["sha256"]=CanonicalModelDataSha256(archive);CheckAxoneNetworkArchive(archive);
    if(Identity(root)!=before || NMSDK::TimeLearner::InspectAxoneNativeModel(b)!=physical ||
       b.network->GetEnvironment()->GetTime().GetTime()!=clock)Fail("axone_network_export_changed_source","live graph or clock");
    return archive;
}
catch(const UException& error){Fail("native_axone_network_export_failed",QString::fromStdString(error.what()));}

NMSDK::TimeLearner::AxoneNativeProbeBindings ImportAxoneNetworkArchive(const QJsonObject& archive,RDK::UNet& owner)
try
{
    CheckAxoneNetworkArchive(archive);const auto environment=owner.GetEnvironment();const auto storage=owner.GetStorage();
    const auto graph=archive["graph"].toObject();const auto identity=graph["identity"].toObject();
    const auto nodes=identity["model"].toObject()["nodes"].toArray();
    if(!storage || !environment || environment->GetModel()!=UEPtr<UNet>(&owner) || environment->GetUseIndTimeStepFlag() ||
       owner.GetNumComponents()!=0 || owner.IsInit() || owner.GetCompClassName()!=graph["component_class"].toString().toStdString() ||
       nodes.isEmpty() || nodes[0].toObject()["frequency_hz"]!=QJsonValue(QString::number(owner.GetTimeStep())))
        Fail("invalid_axone_network_import_owner","empty cold root at archived frequency required");
    PrepareDefinitions(archive["class_definitions"].toArray(),storage,environment,Classes(identity));
    USerStorageXML xml;
    if(!xml.Load(graph["native_xml"].toString().toStdString(),GraphRoot) ||
       !xml.SelectNode(graph["component_name"].toString().toStdString()))Fail("invalid_native_xml","axone network root");
    TProjectLoadDiagnostics diagnostics;const auto marker=owner.OperationFailureSequence();
    if(!owner.LoadComponent(&xml,true,&diagnostics) || !diagnostics.errors.empty() || !diagnostics.warnings.empty())
        Fail("native_axone_network_load_failed","discard new owner");
    RequireNativeOperationsUnchanged(owner,marker);InitializeAndResetNative(UEPtr<UContainer>(&owner));RequireMatch(identity,UEPtr<UContainer>(&owner));
    const auto description=archive["bindings"].toObject();AxoneBindings b;b.network=UEPtr<UNet>(&owner);
    b.dataset=owner.GetComponentL<NMSDK::NDatasetMatrix>(description["dataset"].toString().toStdString(),true);
    b.tree=owner.GetComponentL<NMSDK::NAxoneTreeChain>(description["tree"].toString().toStdString(),true);
    b.receiver=owner.GetComponentL<NMSDK::NPulseNeuron>(description["receiver"].toString().toStdString(),true);
    for(const auto& entry:description["paths"].toArray()){
        const auto path=entry.toObject();b.paths.push_back({path["id"].toString().toStdString(),path["port"].toString().toStdString(),
            path["membrane"].toString().toStdString(),path["soma"].toString().toStdString()});
    }
    if(AxoneBindingsDescription(b)!=description || NMSDK::TimeLearner::InspectAxoneNativeModel(b)!=archive["physical_identity"].toObject())
        Fail("axone_network_import_binding_mismatch","discard new owner");
    return b;
}
catch(const UException& error){Fail("native_axone_network_import_failed",QString::fromStdString(error.what()));}

namespace {
using ArborBindings=NMSDK::TimeLearner::AxoneArborBindings;
QJsonObject ArborBindingsDescription(const ArborBindings& b){
    if(!b.network || !b.dataset || !b.tree || b.receivers.empty() || b.receivers.size()>16)
        Fail("invalid_axone_arbor_bindings","source, tree and 1..16 receivers required");
    const auto owner=b.network;const auto environment=owner->GetEnvironment();
    if(!environment || environment->GetModel()!=owner || environment->GetUseIndTimeStepFlag() ||
        owner->GetNumComponents()!=int(b.receivers.size()+2) || b.dataset->GetOwner()!=owner || b.tree->GetOwner()!=owner ||
        owner->GetTimeStep()==0 || 1000000u%owner->GetTimeStep()!=0)
        Fail("invalid_axone_arbor_context","closed passive top-level network at the native clock required");
    AxoneRate(UEPtr<UContainer>(owner.Get()),owner->GetTimeStep());
    NMSDK::TimeLearner::RequireNativeCalculationScheduleAncestors(*owner);
    const auto dataset=b.dataset;auto source=dataset->GetComponentL<NMSDK::NPulseGeneratorTransit>("Generator1",true);
    if(!source || dataset->NumFeatures.GetData()!=1 || dataset->NumSamples.GetData()!=1 || dataset->Iteration.GetData()!=0 ||
        dataset->Generators.size()!=1 || dataset->Generators[0]!=source.Get() || dataset->MatrixData.GetCols()!=1 ||
        dataset->MaxSpikesPerFeature.GetData()<1 || dataset->MaxSpikesPerFeature.GetData()>4096 ||
        dataset->MatrixData.GetRows()!=dataset->MaxSpikesPerFeature.GetData() || dataset->StateGeneration.GetData()!=2 ||
        dataset->LoopSamples.GetData() || dataset->AdvanceSampleAfterBurst.GetData())
        Fail("invalid_axone_arbor_source","ordinary single-feature matrix source required");
    double duration=0.;for(int i=0;i<dataset->MatrixData.GetRows();++i){
        const auto gap=dataset->MatrixData(i,0);duration+=gap;
        if(!std::isfinite(gap) || gap<0. || !std::isfinite(duration))Fail("invalid_axone_arbor_source","invalid ISI");
    }
    if(source->Amplitude.GetData()!=1. || !std::isfinite(source->PulseLength.GetData()) || source->PulseLength.GetData()<1./owner->GetTimeStep() ||
        source->FrequencyDeviation.GetData()!=0. || source->UseTransitSignal.GetData() || source->UsePatternOutput.GetData() ||
        !std::isfinite(dataset->Delay.GetData()) || dataset->Delay.GetData()<=duration+source->PulseLength.GetData() ||
        !dataset->ResetDelay.GetData() || source->Frequency.GetData()!=0. || source->Delay.GetData()!=0.)
        Fail("invalid_axone_arbor_source","explicit quiescent Reset required");
    const auto links=b.tree->Input.GetDataSources();
    if(links.size()!=1 || links.front()!=&source->Output || b.tree->Input.UsesExternalDataSource())
        Fail("invalid_axone_arbor_bindings","ordinary generator must directly feed the shared tree");
    std::vector<NameT> actual;owner->GetComponentsList(actual);
    std::vector<NameT> expected{dataset->GetName(),b.tree->GetName()};
    std::set<const UContainer*> participants{dataset.Get(),b.tree.Get()};std::set<std::string> receiverIds;
    QJsonArray receivers;
    const auto topology=NMSDK::NAxoneTreeChain::ParseTopology(b.tree->Topology.GetData());
    for(const auto& item:b.receivers){
        if(item.id.empty() || !receiverIds.insert(item.id).second || !item.receiver || item.receiver->GetOwner()!=owner ||
            !participants.insert(item.receiver.Get()).second || item.paths.size()<2 || item.paths.size()>16 ||
            item.receiver->NumSomaMembraneParts.GetData()!=int(item.paths.size()))
            Fail("invalid_axone_arbor_receiver","unique actual receivers and full 2..16-path banks required");
        expected.push_back(item.receiver->GetName());
        std::set<std::string> ids,ports,banks,somas;QJsonArray paths;
        for(const auto& path:item.paths){
            if(path.id.empty() || !ids.insert(path.id).second || !ports.insert(path.port).second ||
                !banks.insert(path.membranePath).second || !somas.insert(path.somaPath).second)
                Fail("invalid_axone_arbor_path","duplicate receiving path");
            auto terminal=b.tree->GetPortComponent(path.port);
            auto bank=item.receiver->GetComponentL<NMSDK::NPulseMembrane>(path.membranePath,true);
            auto soma=item.receiver->GetComponentL<NMSDK::NPulseMembrane>(path.somaPath,true);
            if(!terminal || !bank || !soma || bank->NumExcitatorySynapses.GetData()<1 || bank->NumExcitatorySynapses.GetData()>4096)
                Fail("invalid_axone_arbor_path","missing terminal, bank or soma");
            QString endpoint;
            for(int i=1;i<=bank->NumExcitatorySynapses.GetData();++i){
                auto synapse=bank->GetComponentL<NMSDK::NPulseSynapseCommon>("ExcSynapse"+std::to_string(i),true);
                if(!synapse)Fail("invalid_axone_arbor_path","missing receiving synapse");
                const auto sources=synapse->Input.GetDataSources();
                if(sources.size()!=1 || !synapse->Input.CanInspectDataSources() || synapse->Input.UsesExternalDataSource())
                    Fail("invalid_axone_arbor_path","uninspectable or ambiguous receiving source");
                QString current;
                if(sources[0]==&terminal->Output)current="section_output";
                else if(sources[0]==&b.tree->Output && terminal==b.tree->GetPortComponent(topology.outputPort))current="tree_output";
                else Fail("invalid_axone_arbor_path","bank does not use its declared terminal");
                if(!endpoint.isEmpty() && endpoint!=current)Fail("invalid_axone_arbor_path","mixed source endpoints inside a bank");
                endpoint=current;
            }
            paths.append(QJsonObject{{"id",QString::fromStdString(path.id)},{"port",QString::fromStdString(path.port)},
                {"membrane",QString::fromStdString(path.membranePath)},{"soma",QString::fromStdString(path.somaPath)},{"source_endpoint",endpoint}});
        }
        receivers.append(QJsonObject{{"id",QString::fromStdString(item.id)},{"receiver",QString::fromStdString(item.receiver->GetName())},{"paths",paths}});
    }
    if(actual!=expected)Fail("invalid_axone_arbor_order","source/tree/all receivers in declared native order required");
    for(int i=0;i<owner->GetNumComponents();++i)if(!participants.count(owner->GetComponentByIndex(i).Get()))
        Fail("invalid_axone_arbor_bindings","omitted physical root or controller");
    return {{"dataset",QString::fromStdString(dataset->GetName())},{"tree",QString::fromStdString(b.tree->GetName())},{"receivers",receivers}};
}
void CheckAxoneArborArchive(const QJsonObject& archive){
    const std::set<QString> keys{"kind","schema_version","dynamic_checkpoint","training_attested","classifier_attested", "lineage_role","lineage",
        "graph","class_definitions","image_definitions_sha256","bindings","sha256"};
    for(auto at=archive.begin();at!=archive.end();++at)if(!keys.count(at.key()))Fail("unknown_axone_arbor_field",at.key());
    if(archive.size()!=int(keys.size()) || archive["kind"]!=QJsonValue("axone_arbor_network_archive") || archive["schema_version"]!=QJsonValue(1) ||
        archive["dynamic_checkpoint"]!=QJsonValue(false) || archive["training_attested"]!=QJsonValue(false) || archive["classifier_attested"]!=QJsonValue(false) ||
        archive["lineage_role"]!=QJsonValue("external_reference_only") || !archive["lineage"].isObject() || !archive["graph"].isObject() ||
        !archive["class_definitions"].isArray() || !archive["bindings"].isObject())
        Fail("invalid_axone_arbor_archive","closed physical-only schema required");
    auto unsignedArchive=archive;unsignedArchive.remove("sha256");
    if(archive["sha256"]!=QJsonValue(CanonicalModelDataSha256(unsignedArchive)))Fail("axone_arbor_digest_mismatch","payload");
    CheckAxoneLineage(archive["lineage"].toObject());CheckSnapshot(archive["graph"].toObject());
    if(archive["image_definitions_sha256"]!=QJsonValue(ModelImageDefinitionsFingerprint(archive["class_definitions"].toArray())))
        Fail("axone_arbor_image_fingerprint_mismatch","definitions");
    const auto bindings=archive["bindings"].toObject();
    if(bindings.size()!=3 || !bindings.contains("dataset") || !bindings.contains("tree") || !bindings["receivers"].isArray())
        Fail("invalid_axone_arbor_bindings","closed source/tree/receivers description required");
    std::set<QString> names,receiverIds;
    for(const auto* key:{"dataset","tree"}){const auto name=RequiredString(bindings,key);
        if(name.contains('.') || name.contains(':') || !names.insert(name).second)Fail("invalid_axone_arbor_bindings","root names");}
    const auto receivers=bindings["receivers"].toArray();
    if(receivers.isEmpty() || receivers.size()>16)Fail("invalid_axone_arbor_bindings","receiver count");
    const std::set<QString> pathKeys{"id","port","membrane","soma","source_endpoint"};
    for(const auto& value:receivers){
        if(!value.isObject())Fail("invalid_axone_arbor_receiver","object required");const auto item=value.toObject();
        if(item.size()!=3 || !item.contains("id") || !item.contains("receiver") || !item["paths"].isArray() ||
            !receiverIds.insert(RequiredString(item,"id")).second)Fail("invalid_axone_arbor_receiver","closed unique description required");
        const auto name=RequiredString(item,"receiver");
        if(name.contains('.') || name.contains(':') || !names.insert(name).second)Fail("invalid_axone_arbor_receiver","root names");
        const auto paths=item["paths"].toArray();if(paths.size()<2 || paths.size()>16)Fail("invalid_axone_arbor_path","path count");
        std::set<QString> ids,ports,banks,somas;
        for(const auto& entry:paths){
            if(!entry.isObject() || entry.toObject().size()!=5)Fail("invalid_axone_arbor_path","closed path required");
            const auto path=entry.toObject();for(auto at=path.begin();at!=path.end();++at)
                if(!pathKeys.count(at.key()) || !at.value().isString() || at.value().toString().isEmpty())Fail("invalid_axone_arbor_path",at.key());
            if(path["source_endpoint"]!=QJsonValue("section_output") && path["source_endpoint"]!=QJsonValue("tree_output"))
                Fail("invalid_axone_arbor_path","unknown source endpoint");
            if(!ids.insert(path["id"].toString()).second || !ports.insert(path["port"].toString()).second ||
                !banks.insert(path["membrane"].toString()).second || !somas.insert(path["soma"].toString()).second)
                Fail("invalid_axone_arbor_path","duplicate receiving path");
        }
    }
}
}

QJsonObject InspectAxoneArborBindings(const NMSDK::TimeLearner::AxoneArborBindings& b){return ArborBindingsDescription(b);}

NMSDK::TimeLearner::AxoneArborBindings BindSingleReceiverAxoneArbor(
    const NMSDK::TimeLearner::AxoneNativeProbeBindings& single,const std::string& receiverId)
{
    // Validate the complete root with the joint contract. Unlike the legacy
    // single-archive checker it also preserves an explicit primary tree Output
    // boundary; it must never repair that connection into a section alias.
    ArborBindings result;result.network=single.network.Get();result.dataset=single.dataset.Get();result.tree=single.tree.Get();
    result.receivers.push_back({receiverId,single.receiver,single.paths});
    ArborBindingsDescription(result);return result;
}

QJsonObject ExportAxoneArborArchive(const NMSDK::TimeLearner::AxoneArborBindings& b,const QJsonObject& lineage)
try{
    CheckAxoneLineage(lineage);const auto bindings=ArborBindingsDescription(b);UEPtr<UContainer> root=b.network.Get();
    const auto before=Identity(root);const auto life=root->ObserveLifecycle();const auto time=b.network->GetEnvironment()->GetTime().GetTime();
    const auto graph=RestSnapshot(root);const auto definitions=ImageDefinitions(root->GetStorage(),root->GetEnvironment(),graph["identity"].toObject(),{});
    QJsonObject archive{{"kind","axone_arbor_network_archive"},{"schema_version",1},{"dynamic_checkpoint",false},
        {"training_attested",false},{"classifier_attested",false},{"lineage_role","external_reference_only"},{"lineage",lineage},
        {"graph",graph},{"class_definitions",definitions},{"image_definitions_sha256",ModelImageDefinitionsFingerprint(definitions)},{"bindings",bindings}};
    archive["sha256"]=CanonicalModelDataSha256(archive);CheckAxoneArborArchive(archive);
    if(Identity(root)!=before || ArborBindingsDescription(b)!=bindings || !life.IsCurrent() ||
        time!=b.network->GetEnvironment()->GetTime().GetTime())Fail("axone_arbor_export_changed_source","live model, bindings or clock");
    return archive;
}catch(const UException& error){Fail("native_axone_arbor_export_failed",QString::fromStdString(error.what()));}

NMSDK::TimeLearner::AxoneArborBindings ImportAxoneArborArchive(const QJsonObject& archive,RDK::UNet& owner)
try{
    CheckAxoneArborArchive(archive);const auto environment=owner.GetEnvironment();const auto storage=owner.GetStorage();
    const auto graph=archive["graph"].toObject(),identity=graph["identity"].toObject();const auto nodes=identity["model"].toObject()["nodes"].toArray();
    if(!storage || !environment || environment->GetModel()!=UEPtr<UNet>(&owner) || environment->GetUseIndTimeStepFlag() ||
        owner.GetNumComponents()!=0 || owner.IsInit() || owner.GetCompClassName()!=graph["component_class"].toString().toStdString() ||
        nodes.isEmpty() || nodes[0].toObject()["frequency_hz"]!=QJsonValue(QString::number(owner.GetTimeStep())))
        Fail("invalid_axone_arbor_import_owner","fresh empty root at the archived clock required");
    PrepareDefinitions(archive["class_definitions"].toArray(),storage,environment,Classes(identity));
    USerStorageXML xml;
    if(!xml.Load(graph["native_xml"].toString().toStdString(),GraphRoot) || !xml.SelectNode(graph["component_name"].toString().toStdString()))
        Fail("invalid_native_xml","arbor root");
    TProjectLoadDiagnostics diagnostics;const auto marker=owner.OperationFailureSequence();
    if(!owner.LoadComponent(&xml,true,&diagnostics) || !diagnostics.errors.empty() || !diagnostics.warnings.empty())
        Fail("native_axone_arbor_load_failed","discard the new owner");
    RequireNativeOperationsUnchanged(owner,marker);InitializeAndResetNative(UEPtr<UContainer>(&owner));RequireMatch(identity,UEPtr<UContainer>(&owner));
    const auto description=archive["bindings"].toObject();ArborBindings b;b.network=UEPtr<UNet>(&owner);
    b.dataset=owner.GetComponentL<NMSDK::NDatasetMatrix>(description["dataset"].toString().toStdString(),true);
    b.tree=owner.GetComponentL<NMSDK::NAxoneTreeChain>(description["tree"].toString().toStdString(),true);
    for(const auto& entry:description["receivers"].toArray()){
        const auto item=entry.toObject();NMSDK::TimeLearner::AxoneArborReceiverBinding receiver;
        receiver.id=item["id"].toString().toStdString();receiver.receiver=owner.GetComponentL<NMSDK::NPulseNeuron>(item["receiver"].toString().toStdString(),true);
        for(const auto& value:item["paths"].toArray()){const auto path=value.toObject();receiver.paths.push_back({path["id"].toString().toStdString(),
            path["port"].toString().toStdString(),path["membrane"].toString().toStdString(),path["soma"].toString().toStdString()});}
        b.receivers.push_back(std::move(receiver));
    }
    if(ArborBindingsDescription(b)!=description)Fail("axone_arbor_import_binding_mismatch","discard the new owner");
    return b;
}catch(const UException& error){Fail("native_axone_arbor_import_failed",QString::fromStdString(error.what()));}
}
