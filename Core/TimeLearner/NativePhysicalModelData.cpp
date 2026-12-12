#include "NativePhysicalModelData.h"
#include "NativeRecognitionState.h"
#include "NativeThresholdCandidate.h"
#include "../NPulseLTZoneCommon.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Require(bool value,const char* reason)
{if(!value)throw std::invalid_argument(reason);}
QJsonObject Object(const QJsonValue& value)
{Require(value.isObject(),"physical_model_object_required");return value.toObject();}
void Keys(const QJsonObject& object,std::initializer_list<const char*> fields)
{
    Require(object.size()==int(fields.size()),"physical_model_field_set");
    for(const auto name:fields)Require(object.contains(name),"physical_model_field_set");
}
std::string Text(const QJsonValue& value)
{
    Require(value.isString() && !value.toString().trimmed().isEmpty(),"physical_model_text_required");
    return value.toString().toStdString();
}
bool Sha(const QJsonValue& value)
{
    if(!value.isString() || value.toString().size()!=64)return false;
    const auto text=value.toString();return std::all_of(text.begin(),text.end(),[](QChar c) {
        return (c>='0' && c<='9') || (c>='a' && c<='f');
    });
}
int Integer(const QJsonValue& value,int low,int high)
{
    Require(value.isDouble(),"physical_model_integer_required");const auto number=value.toDouble();
    Require(std::isfinite(number) && number>=low && number<=high && std::floor(number)==number,
        "physical_model_integer_required");return int(number);
}
QJsonObject Signed(QJsonObject document)
{
    document.remove("sha256");document["sha256"]=NmsdkTools::CanonicalModelDataSha256(document);return document;
}
bool SameNativeTransition(QJsonObject actual,QJsonObject expected)
{
    if(!actual["neuron"].isObject() || !expected["neuron"].isObject() ||
       !NmsdkTools::SamePortableModelArchive(actual["neuron"].toObject(),expected["neuron"].toObject()))return false;
    // The input digest was verified before replaying the native transition.
    // Only the independently checked archive representation may differ. Source
    // DATA, conversion/threshold records, parameters and every other field stay
    // exact, so this neither repeats a conversion nor grants proof authority.
    actual["neuron"]=expected["neuron"];actual.remove("sha256");expected.remove("sha256");
    return actual==expected;
}
bool SoloKind(const QString& kind)
{return kind=="timelearner_completed_state" || kind=="timelearner_stopped_state";}
constexpr const char* SnapshotKind="timelearner_closed_physical_snapshot";
bool PhysicalSoloKind(const QString& kind)
{return SoloKind(kind) || kind==QLatin1String(SnapshotKind);}
void ValidateSnapshot(const QJsonObject& document)
{
    const auto record=Object(document["capture_record"]),boundary=Object(document["source_boundary"]);
    Keys(record,{"kind","schema_version","state_kind","dynamic_checkpoint","certificate","implementation_id",
        "model_revision","model_epoch","session_attempt","training_outcome","training_reason","run_id","session_run_id","observed_probes",
        "configuration_sha256","protocol_sha256","parameters_sha256","controls_sha256","neuron_sha256","dataset_sha256",
        "capacitance_state_sha256","reference_complete","capture_revision","capture_epoch","references","sha256"});
    Require(record["kind"]==QJsonValue(SnapshotKind) && record["schema_version"]==QJsonValue(1) &&
        record["state_kind"]==QJsonValue("diagnostic") && record["dynamic_checkpoint"]==QJsonValue(false) &&
        record["certificate"].isNull() && Signed(record)==record && boundary["sha256"]==record["sha256"] &&
        record["model_revision"]==document["model_revision"] && record["implementation_id"]==document["implementation_id"],
        "physical_snapshot_capture_record_scope");
    for(const auto name:{"model_epoch","observed_probes","capture_epoch"})Integer(record[name],0,std::numeric_limits<int>::max());
    Integer(record["session_attempt"],1,std::numeric_limits<int>::max());Text(record["training_outcome"]);Text(record["run_id"]);Text(record["session_run_id"]);
    Require(record["training_reason"].isString() && record["capture_revision"].isString() && record["reference_complete"].isBool(),
        "physical_snapshot_capture_record_types");
    for(const auto name:{"configuration","protocol","parameters","controls","dataset"})
        if(record[QString::fromLatin1(name)+"_sha256"]!=QJsonValue(NmsdkTools::CanonicalModelDataSha256(document[name])))
            throw std::invalid_argument(std::string("physical_snapshot_capture_record_binding:")+name);
    Require(record["neuron_sha256"]==Object(document["neuron"])["sha256"],"physical_snapshot_capture_record_binding:neuron");
    Require(record["run_id"]==Object(document["configuration"])["run_id"],"physical_snapshot_capture_record_binding:run_id");
    const auto state=document["capacitance_state"];
    Require(state.isNull() || state.isObject(),"physical_snapshot_capacitance_type");
    Require(record["capacitance_state_sha256"]==(state.isNull()?QJsonValue(QJsonValue::Null):Object(state)["sha256"]),
        "physical_snapshot_capacitance_binding");
    const QJsonValue references=record.value("references"),inputs=Object(document["protocol"]).value("inputs");
    Require(references.isArray() && inputs.isArray() && references.toArray().size()==
        (record["reference_complete"].toBool()?inputs.toArray().size():0),"physical_snapshot_reference_dimension");
    QJsonArray amplitudes;int index=0;
    for(const auto& item:references.toArray()) {
        const auto r=Object(item);Keys(r,{"id","run_id","trial_id","effective_model_revision","raw_potential","measurement_group_id","semantic_proof_id"});
        Require(r["id"]==Object(inputs.toArray().at(index++))["id"] && Sha(r["effective_model_revision"]) &&
            r["raw_potential"].isDouble() && std::isfinite(r["raw_potential"].toDouble()) && r["raw_potential"].toDouble()>0. &&
            r["measurement_group_id"].isString() && r["semantic_proof_id"].isString(),"physical_snapshot_reference_fields");
        Text(r["run_id"]);Text(r["trial_id"]);amplitudes.append(r["raw_potential"]);
    }
    const auto metadata=Object(Object(document["neuron"])["metadata"]),training=Object(metadata["training"]);
    Require(metadata["physical_snapshot_schema_version"]==QJsonValue(1) &&
        training["status"]==QJsonValue("physical_snapshot_unverified") && training["certificate"].isNull() &&
        training["reason"]==QJsonValue("physical_snapshot_not_training_proof") &&
        training["capture_revision"]==record["capture_revision"] && training["capture_epoch"]==record["capture_epoch"] &&
        training["reference_complete"]==record["reference_complete"] && training["captured_per_input"]==QJsonValue(amplitudes),
        "physical_snapshot_metadata_authority");
}
bool DiagnosticKind(const QString& kind)
{return kind=="timelearner_diagnostic_recognition_state" || kind=="timelearner_diagnostic_threshold_candidate";}
QJsonObject SourceSolo(const QJsonObject& source,unsigned depth=0)
{
    Require(depth<=3,"physical_model_source_nesting");const auto kind=source["kind"].toString();
    if(SoloKind(kind))return source;
    if(kind=="timelearner_recognition_state" || kind=="timelearner_diagnostic_recognition_state")
        return SourceSolo(Object(source["source_solo"]),depth+1);
    if(kind=="timelearner_recognition_threshold_candidate" || kind=="timelearner_diagnostic_threshold_candidate")
        return SourceSolo(Object(source["source_recognition"]),depth+1);
    if(kind=="timelearner_calibrated_recognition_state")
        return SourceSolo(Object(source["source_candidate"]),depth+1);
    throw std::invalid_argument("physical_model_source_kind");
}
QJsonArray Parameters(const std::vector<InputParameters>& parameters)
{
    QJsonArray result;for(const auto& p:parameters)
        result.append(QJsonObject{{"length",p.length},{"synapses",p.synapses},{"resistance",p.resistance}});
    return result;
}
std::vector<InputParameters> Parameters(const QJsonValue& value,const NativeModelSpec& model)
{
    Require(value.isArray() && value.toArray().size()==int(model.inputs.size()),"physical_model_input_dimension");
    std::vector<InputParameters> result;
    for(const auto& item:value.toArray())
    {
        const auto object=Object(item);Keys(object,{"length","synapses","resistance"});
        const auto resistance=object["resistance"];
        Require(resistance.isDouble() && std::isfinite(resistance.toDouble()) && resistance.toDouble()>0.,
            "physical_model_input_resistance");
        const int length=Integer(object["length"],1,model.editPolicy.maximumCableLength);
        Require(!model.branch || result.empty() || result.back().length>=length,"physical_model_attachment_order");
        result.push_back({length,Integer(object["synapses"],1,128),resistance.toDouble()});
    }
    return result;
}
void Frequency(UEPtr<UContainer> node,unsigned expected)
{
    Require(node && node->IsReady() && node->IsInit() && node->GetTimeStep()==expected,
        "physical_model_frequency_or_lifecycle");
    std::vector<NameT> names;node->GetComponentsList(names);
    for(const auto& name:names)Frequency(node->GetComponent(name,true),expected);
}
void CheckPhysical(PreparedNativePhysicalModelData& result)
{
    const auto& configuration=result.configuration;const auto& model=configuration.model;
    Frequency(result.neuron,model.frequencyHz);Frequency(result.dataset,model.frequencyHz);
    auto generator=result.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Require(bool(generator),"physical_model_generator_missing");
    const StimulusProfile actual{generator->GetCompClassName(),generator->Amplitude.GetData(),generator->PulseLength.GetData(),
        double(generator->GetTimeStep()),generator->FrequencyDeviation.GetData(),
        generator->UseTransitSignal.GetData(),generator->UsePatternOutput.GetData()};
    Require(actual==configuration.stimulusProfile,"physical_model_stimulus_mismatch");
    Require(ValidNativeTarget(result.dataset->MatrixData.GetData(),model.inputs.size()),"physical_model_target_dimension");
    for(std::size_t i=0;i<model.inputs.size();++i)
        Require(result.dataset->MatrixData(int(i),0)==model.initialIsi.at(i),"physical_model_target_mismatch");
    std::vector<int> attachments;for(const auto& input:result.parameters)attachments.push_back(input.length);
    const auto inspected=InspectNativePreparedChildren(model,result.neuron,result.dataset,attachments);
    Require(inspected.status==NativeModelBuildStatus::Adopted && inspected.effective==result.parameters,
        "physical_model_effective_inputs_mismatch");
    Require(inspected.modelRevision==result.modelRevision,
        "physical_model_effective_graph_mismatch");
}
struct PhysicalConversion {
    QJsonObject document;
    std::unique_ptr<PreparedNativePhysicalModelData> prepared;
};
PhysicalConversion ConvertPhysicalData(const QJsonObject&,const NativeRecognitionSpec&,const std::vector<double>&,
    UEPtr<UStorage>,UEPtr<UEnvironment>,const std::string&);
PhysicalConversion ThresholdPhysicalData(const QJsonObject&,double,
    UEPtr<UStorage>,UEPtr<UEnvironment>,const std::string&);
std::vector<double> Amplitudes(const QJsonValue& value)
{
    Require(value.isArray(),"physical_conversion_reference_array");std::vector<double> result;
    for(const auto& item:value.toArray())
    {
        Require(item.isDouble() && std::isfinite(item.toDouble()) && item.toDouble()>0.,
            "physical_conversion_reference_amplitude");result.push_back(item.toDouble());
    }
    return result;
}
template<class Prepared> QJsonObject Capture(const QJsonObject& source,const QJsonObject& solo,
    const Prepared& prepared,const std::string& soloRevision,const QJsonValue& conversion)
{
    Require(Sha(source["sha256"]) && source["dynamic_checkpoint"]==QJsonValue(false),"physical_model_source_boundary");
    const QJsonObject boundary{{"kind",source["kind"]},{"schema_version",source["schema_version"]},
        {"state_kind",source["state_kind"]},{"sha256",source["sha256"]},{"model_revision",source["model_revision"]}};
    return Signed({{"kind","timelearner_physical_model_data"},{"schema_version",1},{"data_only",true},
        {"dynamic_checkpoint",false},{"certificate",QJsonValue(QJsonValue::Null)},
        {"implementation_id",source["implementation_id"]},{"source_boundary",boundary},
        {"configuration",EncodeConfiguredNativeTraining(prepared.configuration)},
        {"configuration_text",QString::fromStdString(prepared.configurationText)},
        {"protocol",solo["protocol"]},{"controls",QJsonObject{{"controller_version",prepared.controllerVersion},
            {"calculate_mode",prepared.calculateMode},{"structure_build_mode",prepared.structureBuildMode}}},
        {"parameters",Parameters(prepared.parameters)},{"model_revision",QString::fromStdString(prepared.modelRevision)},
        {"source_solo_revision",QString::fromStdString(soloRevision)},{"conversion_record",conversion},
        {"dataset",source["dataset"]},{"neuron",source["neuron"]}});
}
}

PreparedNativePhysicalModelData::~PreparedNativePhysicalModelData()
{
    if(neuron && !neuron->GetOwner()){neuron->BreakLinks();storage->ReturnObject(neuron);}
    if(dataset && !dataset->GetOwner()){dataset->BreakLinks();storage->ReturnObject(dataset);}
}
unsigned NativePhysicalModelSourceFrequency(const QJsonObject& source)
{return DecodeConfiguredNativeTraining(Object(SourceSolo(source)["configuration"])).model.frequencyHz;}
QJsonObject ExportNativePhysicalModelData(const QJsonObject& source,UEPtr<UStorage> storage,
    UEPtr<UEnvironment> environment,const std::string& implementation,NativeRecognitionProofResolver* resolver)
{
    Require(storage && environment && !implementation.empty(),"physical_model_import_context");
    const auto solo=SourceSolo(source);const auto kind=source["kind"].toString();
    if(SoloKind(kind))
    {
        const auto prepared=PrepareNativeLearnedState(source,storage,environment,implementation);
        return Capture(source,solo,*prepared,prepared->modelRevision,QJsonValue(QJsonValue::Null));
    }
    const auto prepared=DiagnosticKind(kind)?PrepareNativeDiagnosticRecognitionState(source,storage,environment,implementation):
        PrepareNativeRecognitionState(source,storage,environment,implementation,resolver);
    return Capture(source,solo,*prepared,prepared->sourceSoloRevision,prepared->conversionRecord);
}

QJsonObject CaptureNativePhysicalModelDataAtBoundary(UNet& owner,const ConfiguredNativeTraining& configuration,
    const NativeTrainingService& service,const std::vector<InputParameters>& parameters,
    int version,int calculateMode,int structureMode,const std::string& implementation,
    const NativeCapacitanceCorrection* capacitance)
{
    Require(service.State()==NativeTrainingState::Finished && service.SessionAttempt()>0,
        "physical_snapshot_requires_closed_training_boundary");
    Require(!implementation.empty() && (version==1 || version==2) && (calculateMode==0 || calculateMode==1) &&
        (structureMode==0 || structureMode==1),"physical_snapshot_component_options");
    const auto encodedConfiguration=EncodeConfiguredNativeTraining(configuration);
    // Validate the declaration independently of history and preserve every
    // cold configuration envelope, including composite/terminal policies.
    DecodeConfiguredNativeTraining(encodedConfiguration);
    const auto& declaration=configuration.model;
    auto neuron=owner.GetComponentL<NPulseNeuron>("Neuron",true);
    auto dataset=owner.GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    Require(neuron && dataset,"physical_snapshot_missing_graph");
    auto generator=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Require(bool(generator),"physical_snapshot_missing_generator");
    const NmsdkTools::ModelBoundarySources ports{{&generator->Output,"burst"}};
    const auto identity=NmsdkTools::IdentifyModel(neuron,ports);
    Require(identity["valid"]==QJsonValue(true),"physical_snapshot_invalid_graph");
    const auto revision=Text(identity["sha256"]);
    PreparedNativePhysicalModelData actual;actual.storage=owner.GetStorage();
    actual.neuron=neuron;actual.dataset=dataset;actual.configuration=configuration;
    actual.parameters=parameters;actual.modelRevision=revision;CheckPhysical(actual);
    const auto& protocol=service.References()?service.References()->Protocol():service.Plan().protocol;
    const auto encodedProtocol=EncodeVerificationProtocol(protocol);
    QJsonArray target;for(double isi:declaration.initialIsi)target.append(isi);
    Require(protocol.inputs.size()==parameters.size() && protocol.patternHash==
        NmsdkTools::CanonicalModelDataSha256(target).toStdString() &&
        protocol.routing==(declaration.branch?ProbeRouting::BranchSoloBurst:ProbeRouting::ClassicBurst) &&
        protocol.revision==configuration.protocolRevision && protocol.sampleId==configuration.sampleId &&
        protocol.stimulusProfile==std::optional<StimulusProfile>(configuration.stimulusProfile) &&
        protocol.minimumAmplitude==configuration.minimumAmplitude && protocol.maximumSampleGap==configuration.maximumSampleGap,
        "physical_snapshot_protocol_scope");
    const auto datasetSnapshot=NmsdkTools::ExportDatasetSnapshot(dataset);
    std::vector<std::string> additional;
    for(const auto& cls:datasetSnapshot["required_class_names"].toArray())additional.push_back(Text(cls));
    QJsonValue capacitanceState(QJsonValue::Null);
    if(capacitance) {
        const auto state=EncodeNativeCapacitanceState(*capacitance,revision);
        NativeProbeBindings bindings;bindings.neuron=neuron;bindings.dataset=dataset;
        ValidateAppliedNativeCapacitanceState(bindings,declaration,state);capacitanceState=state;
        for(const auto& definition:capacitance->baseline["storage_images"].toArray())
            additional.push_back(Text(definition.toObject()["name"]));
    }
    auto zone=neuron->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
    Require(zone && std::isfinite(zone->Threshold.GetData()),"physical_snapshot_invalid_threshold");
    QString ltPath;
    for(const auto& cache:identity["model"].toObject()["caches"].toArray())
        if(!cache.toObject()["cached_ltzone"].toString().isEmpty())
        {ltPath=cache.toObject()["cached_ltzone"].toString();break;}
    Require(!ltPath.isEmpty(),"physical_snapshot_missing_threshold_path");
    QJsonArray references,amplitudes;
    if(service.References())for(const auto& r:service.References()->Inputs()) {
        Require(std::isfinite(r.rawPotential) && r.rawPotential>0.,"physical_snapshot_invalid_reference");
        references.append(QJsonObject{{"id",QString::fromStdString(r.id)},{"run_id",QString::fromStdString(r.runId)},
            {"trial_id",QString::fromStdString(r.trialId)},{"effective_model_revision",QString::fromStdString(r.effectiveModelRevision)},
            {"raw_potential",r.rawPotential},{"measurement_group_id",QString::fromStdString(r.measurementGroupId)},
            {"semantic_proof_id",QString::fromStdString(r.semanticProofId)}});
        amplitudes.append(r.rawPotential);
    }
    Require(!service.References() || references.size()==int(parameters.size()),"physical_snapshot_reference_dimension");
    const QJsonObject metadata{{"implementation_id",QString::fromStdString(implementation)},{"state_kind","diagnostic"},
        {"physical_snapshot_schema_version",1},
        {"training",QJsonObject{{"status","physical_snapshot_unverified"},{"certificate",QJsonValue(QJsonValue::Null)},
            {"target_id",QString::fromStdString(protocol.sampleId)},{"trainer",declaration.branch?"Branch":"Classic"},
            {"normalization",declaration.normalization==Normalization::SynapseCount?"N0":"N1"},
            {"target_pattern",target},{"captured_per_input",amplitudes},{"reference_complete",bool(service.References())},
            {"reason","physical_snapshot_not_training_proof"},{"capture_revision",QString::fromStdString(service.CaptureRevision())},
            {"capture_epoch",double(service.CaptureEpoch())}}},
        {"calibration",QJsonObject{{"status","fixed"},{"protocol","fixed-closed-physical-snapshot"},
            {"ltzone_path",ltPath},{"threshold",zone->Threshold.GetData()}}},
        {"conversion",QJsonObject{{"mode","none"}}}};
    const auto archive=NmsdkTools::ExportModelArchive(neuron,metadata,ports,additional);
    const auto controls=QJsonObject{{"controller_version",version},{"calculate_mode",calculateMode},{"structure_build_mode",structureMode}};
    const auto encodedParameters=Parameters(parameters);
    const auto capture=Signed({{"kind",SnapshotKind},{"schema_version",1},{"state_kind","diagnostic"},
        {"dynamic_checkpoint",false},{"certificate",QJsonValue(QJsonValue::Null)},
        {"implementation_id",QString::fromStdString(implementation)},{"model_revision",QString::fromStdString(revision)},
        {"model_epoch",double(service.ModelEpoch())},{"session_attempt",double(service.SessionAttempt())},
        {"training_outcome",TrainingStatusName(service.Outcome())},{"training_reason",QString::fromStdString(service.Reason())},
        {"run_id",QString::fromStdString(configuration.runId)},
        {"session_run_id",QString::fromStdString(service.Plan().search.runId)},{"observed_probes",double(service.ObservedPackets().size())},
        {"configuration_sha256",NmsdkTools::CanonicalModelDataSha256(encodedConfiguration)},
        {"protocol_sha256",NmsdkTools::CanonicalModelDataSha256(encodedProtocol)},
        {"parameters_sha256",NmsdkTools::CanonicalModelDataSha256(encodedParameters)},
        {"controls_sha256",NmsdkTools::CanonicalModelDataSha256(controls)},
        {"neuron_sha256",archive["sha256"]},{"dataset_sha256",NmsdkTools::CanonicalModelDataSha256(datasetSnapshot)},
        {"capacitance_state_sha256",capacitanceState.isNull()?QJsonValue(QJsonValue::Null):capacitanceState.toObject()["sha256"]},
        {"reference_complete",bool(service.References())},{"capture_revision",QString::fromStdString(service.CaptureRevision())},
        {"capture_epoch",double(service.CaptureEpoch())},{"references",references}});
    const QJsonObject boundary{{"kind",SnapshotKind},{"schema_version",1},{"state_kind","diagnostic"},
        {"sha256",capture["sha256"]},{"model_revision",QString::fromStdString(revision)}};
    Require(NmsdkTools::IdentifyModel(neuron,ports)==identity && NmsdkTools::ExportDatasetSnapshot(dataset)==datasetSnapshot,
        "physical_snapshot_live_graph_changed");
    const auto document=Signed({{"kind","timelearner_physical_model_data"},{"schema_version",4},{"data_only",true},
        {"dynamic_checkpoint",false},{"certificate",QJsonValue(QJsonValue::Null)},
        {"implementation_id",QString::fromStdString(implementation)},{"source_boundary",boundary},
        {"configuration",encodedConfiguration},{"configuration_text",QString::fromUtf8(QJsonDocument(encodedConfiguration).toJson(QJsonDocument::Compact))},
        {"protocol",encodedProtocol},{"controls",controls},{"parameters",encodedParameters},
        {"model_revision",QString::fromStdString(revision)},{"source_solo_revision",QString::fromStdString(revision)},
        {"conversion_record",QJsonValue(QJsonValue::Null)},{"dataset",datasetSnapshot},{"neuron",archive},
        {"capture_record",capture},{"capacitance_state",capacitanceState}});
    ValidateSnapshot(document);return document;
}

std::unique_ptr<PreparedNativePhysicalModelData> PrepareNativePhysicalModelData(const QJsonObject& document,
    UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,const std::string& implementation)
{
    Require(storage && environment && !implementation.empty(),"physical_model_import_context");
    if(document["schema_version"]==QJsonValue(3))
    {
        Keys(document,{"kind","schema_version","data_only","dynamic_checkpoint","certificate","implementation_id",
            "source_boundary","configuration","configuration_text","protocol","controls","parameters","model_revision",
            "source_solo_revision","conversion_record","dataset","neuron","sha256",
            "source_recognition_data","threshold","candidate_record"});
        Require(Sha(document["sha256"]) && Signed(document)==document,"physical_model_document_digest");
        Require(document["threshold"].isDouble(),"invalid_threshold_candidate_value");
        auto candidate=ThresholdPhysicalData(Object(document["source_recognition_data"]),document["threshold"].toDouble(),
            storage,environment,implementation);
        Require(SameNativeTransition(candidate.document,document),"physical_model_native_threshold_candidate_mismatch");
        return std::move(candidate.prepared);
    }
    if(document["schema_version"]==QJsonValue(2))
    {
        Keys(document,{"kind","schema_version","data_only","dynamic_checkpoint","certificate","implementation_id",
            "source_boundary","configuration","configuration_text","protocol","controls","parameters","model_revision",
            "source_solo_revision","conversion_record","dataset","neuron","sha256",
            "source_model_data","conversion_spec","reference_amplitudes"});
        Require(Sha(document["sha256"]) && Signed(document)==document,"physical_model_document_digest");
        auto converted=ConvertPhysicalData(Object(document["source_model_data"]),
            DecodeNativeRecognitionSpec(Object(document["conversion_spec"])),Amplitudes(document["reference_amplitudes"]),
            storage,environment,implementation);
        Require(SameNativeTransition(converted.document,document),"physical_model_native_conversion_mismatch");
        return std::move(converted.prepared);
    }
    const bool snapshot=document["schema_version"]==QJsonValue(4);
    if(snapshot)Keys(document,{"kind","schema_version","data_only","dynamic_checkpoint","certificate","implementation_id",
        "source_boundary","configuration","configuration_text","protocol","controls","parameters","model_revision",
        "source_solo_revision","conversion_record","dataset","neuron","sha256","capture_record","capacitance_state"});
    else Keys(document,{"kind","schema_version","data_only","dynamic_checkpoint","certificate","implementation_id",
        "source_boundary","configuration","configuration_text","protocol","controls","parameters","model_revision",
        "source_solo_revision","conversion_record","dataset","neuron","sha256"});
    Require(document["kind"]==QJsonValue("timelearner_physical_model_data") && (snapshot || document["schema_version"]==QJsonValue(1)) &&
        document["data_only"]==QJsonValue(true) && document["dynamic_checkpoint"]==QJsonValue(false) && document["certificate"].isNull(),
        "physical_model_data_not_a_certificate_or_checkpoint");
    Require(Sha(document["sha256"]) && Signed(document)==document,"physical_model_document_digest");
    Require(document["implementation_id"]==QJsonValue(QString::fromStdString(implementation)),"physical_model_implementation");
    const auto boundary=Object(document["source_boundary"]);
    Keys(boundary,{"kind","schema_version","state_kind","sha256","model_revision"});
    Require(Sha(boundary["sha256"]) && Sha(boundary["model_revision"]) && boundary["model_revision"]==document["model_revision"] &&
        Sha(document["source_solo_revision"]),"physical_model_source_identity");
    const auto sourceKind=QString::fromStdString(Text(boundary["kind"]));
    const bool solo=PhysicalSoloKind(sourceKind);
    Require(snapshot?sourceKind==QLatin1String(SnapshotKind):(SoloKind(sourceKind) || sourceKind=="timelearner_recognition_state" || DiagnosticKind(sourceKind) ||
        sourceKind=="timelearner_recognition_threshold_candidate" || sourceKind=="timelearner_calibrated_recognition_state"),
        "physical_model_source_kind");
    const char* expectedState=sourceKind=="timelearner_completed_state"?"learned_solo":
        (sourceKind=="timelearner_stopped_state" || snapshot)?"diagnostic":DiagnosticKind(sourceKind)?"diagnostic_recognition":"recognition";
    Require(boundary["state_kind"]==QJsonValue(expectedState),"physical_model_source_state");
    // Terminal schema8 is a supported solo boundary. Its reference carries no
    // proof/checkpoint authority into DATA; recognition source schemas retain
    // their existing bound instead of admitting an unknown recognition8.
    Require(Integer(boundary["schema_version"],1,snapshot?1:solo?8:7)>=1,"physical_model_source_schema");
    if(snapshot)ValidateSnapshot(document);
    auto result=std::make_unique<PreparedNativePhysicalModelData>();result->storage=storage;
    result->sourceBoundary=boundary;result->configuration=DecodeConfiguredNativeTraining(Object(document["configuration"]));
    result->configurationText=Text(document["configuration_text"]);result->protocol=Object(document["protocol"]);
    const auto protocol=DecodeVerificationProtocol(result->protocol);
    QJsonArray target;for(double value:result->configuration.model.initialIsi)target.append(value);
    Require(protocol.inputs.size()==result->configuration.model.inputs.size() &&
        protocol.routing==(result->configuration.model.branch?ProbeRouting::BranchSoloBurst:ProbeRouting::ClassicBurst) &&
        protocol.stimulusProfile==std::optional<StimulusProfile>(result->configuration.stimulusProfile) &&
        protocol.patternHash==NmsdkTools::CanonicalModelDataSha256(target).toStdString() &&
        protocol.sampleId==result->configuration.sampleId && protocol.revision==result->configuration.protocolRevision &&
        protocol.minimumAmplitude==result->configuration.minimumAmplitude &&
        protocol.maximumSampleGap==result->configuration.maximumSampleGap,"physical_model_protocol_scope");
    const auto controls=Object(document["controls"]);Keys(controls,{"controller_version","calculate_mode","structure_build_mode"});
    result->controllerVersion=Integer(controls["controller_version"],1,2);
    result->calculateMode=Integer(controls["calculate_mode"],0,1);result->structureBuildMode=Integer(controls["structure_build_mode"],0,1);
    result->parameters=Parameters(document["parameters"],result->configuration.model);
    result->modelRevision=Text(document["model_revision"]);result->sourceSoloRevision=Text(document["source_solo_revision"]);
    Require(solo?document["conversion_record"].isNull():document["conversion_record"].isObject(),"physical_model_conversion_scope");
    if(solo)Require(result->sourceSoloRevision==result->modelRevision,"physical_model_solo_revision");
    const auto archive=Object(document["neuron"]),dataset=Object(document["dataset"]);
    const auto metadata=Object(archive["metadata"]);
    Require(metadata["state_kind"]==boundary["state_kind"],"physical_model_state_scope");
    const auto training=Object(metadata["training"]);
    Require(training["trainer"]==QJsonValue(result->configuration.model.branch?"Branch":"Classic") &&
        training["normalization"]==QJsonValue(result->configuration.model.normalization==Normalization::SynapseCount?"N0":"N1") &&
        training["target_pattern"]==QJsonValue(target) && training["target_id"]==QJsonValue(QString::fromStdString(protocol.sampleId)),
        "physical_model_metadata_scope");
    Require(Object(archive["graph"])["identity"].toObject()["sha256"]==document["model_revision"],"physical_model_archive_identity");
    NmsdkTools::PrepareModelArchive(archive,storage,environment,QString::fromStdString(implementation));
    result->dataset=dynamic_pointer_cast<NDatasetMatrix>(NmsdkTools::ImportDatasetSnapshot(dataset,storage,environment));
    Require(bool(result->dataset),"physical_model_dataset_class");
    auto generator=result->dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Require(bool(generator),"physical_model_generator_missing");
    result->neuron=dynamic_pointer_cast<NPulseNeuron>(NmsdkTools::ImportModelArchive(archive,storage,environment,
        QString::fromStdString(implementation),{{&generator->Output,"burst"}}));
    Require(bool(result->neuron),"physical_model_neuron_class");
    CheckPhysical(*result);
    if(snapshot && !document["capacitance_state"].isNull()) {
        result->capacitanceState=Object(document["capacitance_state"]);
        NativeProbeBindings bindings;bindings.neuron=result->neuron;bindings.dataset=result->dataset;
        ValidateAppliedNativeCapacitanceState(bindings,result->configuration.model,result->capacitanceState);
    }
    return result;
}
namespace {
PhysicalConversion ThresholdPhysicalData(const QJsonObject& source,double threshold,
    UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,const std::string& implementation)
{
    Require(std::isfinite(threshold),"invalid_threshold_candidate_value");
    const auto boundary=Object(source["source_boundary"]);
    const bool baseRecognition=boundary["kind"]==QJsonValue("timelearner_recognition_state") ||
        boundary["kind"]==QJsonValue("timelearner_diagnostic_recognition_state");
    Require((source["schema_version"]==QJsonValue(2) ||
        (source["schema_version"]==QJsonValue(1) && baseRecognition)) &&
        source["kind"]==QJsonValue("timelearner_physical_model_data"),"physical_threshold_requires_base_recognition_data");
    PhysicalConversion result;
    result.prepared=PrepareNativeFrozenPhysicalModelData(source,storage,environment,implementation);
    auto& model=*result.prepared;
    const auto edit=detail::ApplyNativePhysicalThresholdCandidate(source,Object(Object(source["neuron"])["metadata"]),
        model.neuron,model.dataset,threshold);
    auto generator=model.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    std::vector<std::string> roots;
    const auto dataset=Object(source["dataset"]);
    Require(dataset["required_class_names"].isArray(),"physical_threshold_required_classes");
    for(const auto& name:dataset["required_class_names"].toArray())roots.push_back(Text(name));
    const auto archive=NmsdkTools::ExportModelArchive(model.neuron,edit.metadata,{{&generator->Output,"burst"}},roots);
    model.modelRevision=Text(edit.identity["sha256"]);CheckPhysical(model);
    auto document=source;
    // A separate bounded transition, rather than relabelling the original
    // boundary or extending the solo conversion record with a fictitious proof.
    document.remove("source_model_data");document.remove("conversion_spec");document.remove("reference_amplitudes");
    document["schema_version"]=3;document["source_recognition_data"]=source;
    document["threshold"]=threshold;document["candidate_record"]=edit.record;
    document["model_revision"]=QString::fromStdString(model.modelRevision);document["neuron"]=archive;
    result.document=Signed(document);return result;
}
PhysicalConversion ConvertPhysicalData(const QJsonObject& source,const NativeRecognitionSpec& specification,
    const std::vector<double>& referenceAmplitudes,UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,
    const std::string& implementation)
{
    // A single solo DATA source is mandatory: neither already converted DATA
    // nor full history packages are silently reduced or scaled a second time.
    Require((source["schema_version"]==QJsonValue(1) || source["schema_version"]==QJsonValue(4)) &&
        PhysicalSoloKind(Object(source["source_boundary"])["kind"].toString()),"physical_conversion_requires_solo_data1_or4");
    Require(specification.mode!=RecognitionConversionMode::Identity || referenceAmplitudes.empty(),
        "physical_identity_has_unused_references");
    QJsonArray amplitudes;
    for(double amplitude:referenceAmplitudes)
    {
        Require(std::isfinite(amplitude) && amplitude>0.,"physical_conversion_reference_amplitude");
        amplitudes.append(amplitude);
    }
    PhysicalConversion result;result.prepared=PrepareNativePhysicalModelData(source,storage,environment,implementation);
    auto& model=*result.prepared;
    const auto converted=detail::ApplyNativeRecognitionConversion(model.sourceBoundary,specification,model.configuration,
        model.neuron,model.dataset,model.parameters,referenceAmplitudes);
    auto generator=model.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    const auto originalArchive=Object(source["neuron"]);
    const auto metadata=detail::NativeRecognitionMetadata(Object(originalArchive["metadata"]),model.sourceBoundary,converted);
    std::vector<std::string> roots;
    const auto dataset=Object(source["dataset"]);
    Require(dataset["required_class_names"].isArray(),"physical_conversion_required_classes");
    for(const auto& name:dataset["required_class_names"].toArray())roots.push_back(Text(name));
    const auto archive=NmsdkTools::ExportModelArchive(model.neuron,metadata,{{&generator->Output,"burst"}},roots);
    model.configuration.model.allowMutedInputBaseline=false;
    model.modelRevision=Text(converted.identity["sha256"]);
    CheckPhysical(model);
    auto document=source;document.remove("capture_record");document.remove("capacitance_state");document["schema_version"]=2;
    document["source_model_data"]=source;document["conversion_spec"]=EncodeNativeRecognitionSpec(specification);
    document["reference_amplitudes"]=amplitudes;document["conversion_record"]=converted.record;
    document["configuration"]=EncodeConfiguredNativeTraining(model.configuration);
    document["parameters"]=Parameters(model.parameters);document["model_revision"]=QString::fromStdString(model.modelRevision);
    document["neuron"]=archive;
    // source_boundary still names the actual separately retained solo source;
    // the changed result is justified by this explicit reproducible transition.
    // No synthetic recognition source boundary or new proof authority is added.
    result.document=Signed(document);return result;
}
}
QJsonObject ConvertNativeSoloPhysicalModelDataToRecognition(const QJsonObject& source,const NativeRecognitionSpec& specification,
    const std::vector<double>& amplitudes,UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,
    const std::string& implementation)
{return ConvertPhysicalData(source,specification,amplitudes,storage,environment,implementation).document;}
QJsonObject CreateNativePhysicalThresholdCandidate(const QJsonObject& source,double threshold,
    UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,const std::string& implementation)
{return ThresholdPhysicalData(source,threshold,storage,environment,implementation).document;}
std::unique_ptr<PreparedNativePhysicalModelData> PrepareNativeFrozenPhysicalModelData(const QJsonObject& document,
    UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,const std::string& implementation)
{
    const auto boundary=Object(document["source_boundary"]);
    Require(document["schema_version"]==QJsonValue(2) || document["schema_version"]==QJsonValue(3) ||
        !PhysicalSoloKind(boundary["kind"].toString()),
        "physical_model_frozen_requires_explicit_recognition_conversion");
    auto prepared=PrepareNativePhysicalModelData(document,storage,environment,implementation);
    Require(!prepared->configuration.model.allowMutedInputBaseline,
        "physical_model_frozen_requires_all_input_banks");
    // Metadata is not authority, but it must agree with the actual frozen
    // decision element. Do not apply a parent threshold overlay to repair it.
    const QJsonValue threshold=Object(Object(document["neuron"])["metadata"])["calibration"].toObject()["threshold"];
    auto zone=prepared->neuron->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
    Require(zone && threshold.isDouble() && std::isfinite(threshold.toDouble()) &&
        zone->Threshold.GetData()==threshold.toDouble(),"physical_model_frozen_threshold_metadata_mismatch");
    return prepared;
}
}
