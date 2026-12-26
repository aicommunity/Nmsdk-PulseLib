#include "PacketController.h"
#include "PacketGraphs.h"
#include "PacketElectrical.h"
#include "PacketHistory.h"
#include "TimeLearner/PacketLimits.h"
#include "TimeLearner/PacketPresentation.h"
#include "TimeLearner/PacketRefined.h"
#include "TimeLearner/BoundedTraining.h"
#include <QFile>
#include <QDataStream>
#include <QDir>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QCryptographicHash>
#include "TimeLearner/AxoneNativeModelBuilder.h"
#include "TimeLearner/AxoneArborArchive.h"
#include "TimeLearner/AxoneNodeStorageProfile.h"
#include "TimeLearner/NativeOperationChecks.h"
#include "TimeLearner/NativeModelBuilder.h"
#include "TimeLearner/StorageProfiles.h"
#include "TimeLearner/StrictNativeJson.h"
#include "TimeLearner/ModelIdentity.h"
#include "NPulseChannel.h"
#include "NPulseSynapseCommon.h"
#include "NPulseLTZone.h"
#include <QJsonArray>
#include "TimeLearner/NativePhysicalModelData.h"
#include "TimeLearner/NativeThresholdCandidate.h"
#include <limits>
#include "TimeLearner/NativeRecognitionState.h"
#include "TimeLearner/NativeRecognitionTrial.h"
#include "TimeLearner/NativeRecognitionObservationValidation.h"
#include "TimeLearner/CapacitanceRegion.h"
#include <iomanip>
#include <map>
#include <set>

static void LoadPacketResources() {
    Q_INIT_RESOURCE(ShortPacketProfiles);
}

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
inline void Require(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
inline QJsonObject Object(const QJsonValue& value)
{Require(value.isObject(),"job_object_required");return value.toObject();}
inline QJsonArray Array(const QJsonValue& value)
{Require(value.isArray(),"job_array_required");return value.toArray();}
inline double Number(const QJsonValue& value)
{Require(value.isDouble() && std::isfinite(value.toDouble()),"job_finite_number_required");return value.toDouble();}
inline std::size_t Count(const QJsonValue& value,std::size_t minimum,std::size_t maximum)
{
    const double n=Number(value);
    Require(n>=double(minimum) && n<=double(maximum) && std::floor(n)==n,"job_count_out_of_range");return std::size_t(n);
}
inline QJsonObject Signed(QJsonObject value)
{value.remove("sha256");value["sha256"]=NmsdkTools::CanonicalModelDataSha256(value);return value;}
inline double Scalar(const MDMatrix<double>& value){Require(value.GetSize()==1&&std::isfinite(value(0,0)),"packet_scalar");return value(0,0);}
ShortPacket::Packet ReadTicks(const QJsonArray& values) {
    Require(values.size()==4,"packet_size");
    ShortPacket::Packet t;
    for(int i=0;i<4;++i)t[i]=int(Count(values[i],20,520));
    Require(ShortPacket::valid(t),"packet_grid");
    return t;
}
using Ticks=ShortPacket::Packet;
namespace L=ShortPacket::Limits;
QJsonArray PacketNumbers(const Ticks& t) {
    return {t[0],t[1],t[2],t[3]};
}
QString ClassName(L::Label expected) {
    Require(expected!=L::Label::Unscored,"packet_ungraded_fit");
    return expected==L::Label::Positive ? "accept" : "reject";
}
// Diagnostics only, on a fitted dendritic model. The learning and
// calibration grids and ordinary four-number rows remain strict.
Ticks BranchProbe(const QJsonObject& row,const Ticks& target) {
    Require(row.size()==1 && row.contains("branch_probe"),"packet_probe_key");
    const auto values=Array(row["branch_probe"]);
    Require(values.size()==3 || values.size()==4,"packet_probe_size");
    Ticks t{};
    const int shift=int(Count(values[0],19,21))-target[0];
    for(int i=0;i<3;++i) {
        t[i]=int(Count(values[i],19,481));
        Require(t[i]==target[i]+shift,"packet_probe_prefix");
    }
    // NDatasetBase skips a negative entry in the matrix of intervals.
    t[3]=values.size()==3 ? -1 : int(Count(values[3],519,541));
    Require(t[3]==-1 || t[3]==target[3]+shift || t[3]==target[3]+shift+20,
            "packet_probe_end");
    return t;
}
std::vector<Ticks> PanelRows(const std::string& data,const Ticks* probeTarget=nullptr) {
    auto json=QJsonDocument::fromJson(QByteArray::fromStdString(data));
    Require(json.isArray() && json.array().size()<=1024,"packet_panel");
    std::vector<Ticks> rows;
    for(const auto& row:json.array()) {
        if(probeTarget && row.isObject())rows.push_back(BranchProbe(row.toObject(),*probeTarget));
        else rows.push_back(ReadTicks(Array(row)));
    }
    return rows;
}
}

namespace PacketGraphs {
QByteArray Profile(const QString& name) {
    static const bool resources=(LoadPacketResources(),true);
    (void)resources;
    QFile f(":/short-packet/"+name+"-25pf.qz");
    Require(f.open(QIODevice::ReadOnly),"packet_profile_open");
    auto data=qUncompress(f.readAll());
    Require(!data.isEmpty(),"packet_profile_invalid");
    return data;
}

QJsonObject InitialBranch(const QJsonArray& numbers) {
    auto recipe=ParseStrictNativeJsonBytes(Profile("branch"),1024*1024);
    auto cfg=Object(recipe["configuration"]);
    auto model=Object(cfg["model"]);
    QJsonArray isi,windows;
    int previous=0;
    for(int tick:ReadTicks(numbers)) {
        isi.append((tick-previous)/20000.);
        windows.append(QJsonObject{{"begin",tick/20000.-.001},{"end",tick/20000.+.06}});
        previous=tick;
    }
    model["initial_isi"]=isi;
    cfg["model"]=model;
    cfg["windows"]=windows;
    cfg["run_id"]="short-packet/branch";
    recipe["configuration"]=cfg;
    return Signed(recipe);
}
static void ConfigureStem(UEPtr<UNet> model,const QByteArray& raw,const QJsonObject& request,
              double threshold,const Visitor& visit,bool adjustStem,double leastGain=1.6) {
    // Refined modes only: the branches can start from the input itself, and
    // the synapses can be moved along the dendrites.
    const bool direct=request.contains("common_segment");
    const int section=request.contains("section") ? int(Count(request["section"],2,ShortPacket::Refined::LastCounted)) : 1;
    const int synapses=ShortPacket::Refined::normalizedCount(section);
    Require(!direct || request["common_segment"]==QJsonValue(false),"packet_common_segment");
    const bool structural=request.contains("unit_links");
    const auto delays=Array(request[structural?"unit_links":"delays"]);
    const auto resistances=structural?Array(request["synapse_ohms"]):QJsonArray{};
    if(structural) Require(resistances.size()==4 && !request.contains("delays") &&
        (adjustStem || (Number(request["gain"])==ShortPacket::Axon{}.gain &&
        Number(request["turn_on"])==ShortPacket::Axon{}.turnOn)),"packet_fixed_stem");
    const double gain=Number(request["gain"]),turnOn=Number(request["turn_on"]);
    Require(delays.size()==4 && delays[3].toInt()==40 && gain>=leastGain && gain<=2.4 &&
            turnOn>=.016 && turnOn<=.024,"packet_settings");
    for(int i=0;i<3;++i)Require(int(Count(delays[i],41,12000))>delays[i+1].toInt(),"packet_order");
    AxoneArborBindings arbor;
    Require(QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex()==
        "7f130453f402fe782ab06ab3a32e45366ec3dbcf92faf3911ef8e555355fb161","initial_arbor");
    const auto archive=ParseStrictNativeJsonBytes(raw,32*1024*1024);
    const auto marker=model->OperationFailureSequence();
    arbor=NmsdkTools::ImportAxoneArborArchive(archive,*model);
    NmsdkTools::VerifyModelIdentity(archive["graph"].toObject()["identity"].toObject(),model.Get());
    Require(arbor.receivers.size()==1 && arbor.receivers.front().paths.size()==4,
            "short_development_receiver");
    auto& receiver=arbor.receivers.front();
    auto zone=receiver.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
    auto stem=arbor.tree->GetComponentL<NAxoneSegment>("Stem.Segment1",true);
    auto source=arbor.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Require(bool(zone) && bool(source) && bool(stem) && bool(stem->LTZone) && bool(stem->Soma) &&
            zone->Threshold.GetData()==1. && stem->Soma->FeedbackGain.GetData()==2. &&
            stem->LTZone->Threshold.GetData()==.02,"short_development_rest");
    stem->Soma->FeedbackGain=gain;
    stem->LTZone->Threshold=turnOn;
    zone->Threshold=threshold;
    UEPtr<UContainer> feed=stem;
    if(direct)feed=source;
    std::vector<Line> lines;
    auto requireInput=[](auto target,auto sender){
        std::vector<UCItem> registered;
        target->GetCItem("Input",registered);
        Require(registered.size()==1 && registered.front().Item==sender.Get() &&
                registered.front().Name=="Output" && target->GetNumActiveInputs("Input")==1 &&
                target->Input.GetDataSources().size()==1,"short_development_single_source");
    };
    auto connect=[&](auto target,auto old,auto sender){
        requireInput(target,old);
        const auto dest=target->GetLongName(model.Get());
        Require(model->BreakLink(old->GetLongName(model.Get()),"Output",dest,"Input") &&
                !target->Input.IsConnected() && target->Input.GetDataSources().empty(),
                "short_development_disconnect");
        Require(model->CreateLink(sender->GetLongName(model.Get()),"Output",dest,"Input"),
                "short_development_connect");
        requireInput(target,sender);
    };
    if(section>1) {
        // The branches leave the first sections before the dendrites grow.
        Require(structural && receiver.receiver->StructureBuildMode.GetData()==2 &&
                receiver.receiver->NumDendriteMembranePartsVec.GetData()==std::vector<int>(4,1),"packet_section_receiver");
        for(const auto& path:receiver.paths) {
            auto old=receiver.receiver->GetComponentL<NPulseSynapseCommon>(path.membranePath+".ExcSynapse1",true);
            auto leaf=arbor.tree->GetPortComponent(path.port);
            Require(old && leaf,"short_development_components");
            requireInput(old,leaf);
            Require(model->BreakLink(leaf->GetLongName(model.Get()),"Output",old->GetLongName(model.Get()),"Input") &&
                    old->Input.GetDataSources().empty(),"short_development_disconnect");
        }
        receiver.receiver->NumDendriteMembranePartsVec=std::vector<int>(4,section);
        Require(receiver.receiver->Build(),"packet_section_build");
    }
    for(const auto& path:receiver.paths){
        auto leaf=dynamic_pointer_cast<NAxoneChainAndDelay>(arbor.tree->GetPortComponent(path.port));
        Require(bool(leaf) && leaf->NumNodes.GetData()==3,"short_development_leaf");
        Line line{leaf->GetComponentL<NAxoneSegment>("Segment1",true),
                  leaf->GetComponentL<NAxoneDelay>("Delay1",true),
                  leaf->GetComponentL<NAxoneDelay>("Delay2",true),
                  {},{},receiver.receiver->GetComponentL<NPulseMembrane>(path.somaPath,true)};
        const auto place=path.membranePath.substr(0,path.membranePath.rfind('_')+1)+std::to_string(section);
        if(synapses>1) {
            auto membrane=receiver.receiver->GetComponentL<NPulseMembrane>(place,true);
            Require(bool(membrane),"packet_section_membrane");
            membrane->NumExcitatorySynapses=synapses;
            Require(membrane->Build(),"packet_section_build");
        }
        for(int j=1;j<=synapses;++j) {
            auto contact=receiver.receiver->GetComponentL<NPulseSynapseCommon>(place+".ExcSynapse"+std::to_string(j),true);
            Require(bool(contact),"short_development_components");
            line.contacts.push_back(contact);
        }
        line.contact=line.contacts.front();
        auto second=leaf->GetComponentL<NAxoneSegment>("Segment2",true);
        Require(line.first && second && line.delay1 && line.delay2 && line.contact && line.soma,
                "short_development_components");
        const auto count=delays[int(lines.size())].toInt();
        if(structural) {
            line.delay1->BuildUnitChain(count);
            line.delay2->BuildUnitChain(40);
            const double resistance=Number(resistances[int(lines.size())]);
            Require(resistance>0 && resistance<=86e6,"packet_synapse_bounds");
            for(const auto& contact:line.contacts)contact->Resistance=resistance;
        } else {
            line.delay1->DelayTime=std::nextafter(count/20000.,std::numeric_limits<double>::infinity());
            Require(line.delay1->Build(),"short_development_delay_build");
        }
        connect(line.delay1,line.first,feed);
        connect(line.delay2,second,line.delay1);
        if(section==1)connect(line.contact,leaf,line.delay2);
        else for(const auto& contact:line.contacts) {
            Require(contact->Input.GetDataSources().empty() &&
                    model->CreateLink(line.delay2->GetLongName(model.Get()),"Output",contact->GetLongName(model.Get()),"Input"),
                    "short_development_connect");
            requireInput(contact,line.delay2);
        }
        lines.push_back(line);
    }
    if(section>1) {
        receiver.receiver->Init();
        // Passive sections keep an idle synapse. Only the last ones are driven.
        for(const auto& path:receiver.paths)for(int j=1;j<=section;++j) {
            const auto name=path.membranePath.substr(0,path.membranePath.rfind('_')+1)+std::to_string(j);
            auto part=receiver.receiver->GetComponentL<NPulseMembrane>(name,true);
            auto channel=receiver.receiver->GetComponentL<NPulseChannel>(name+".ExcChannel",true);
            Require(part && channel && channel->Capacity.GetData()==25e-12 && channel->GetTimeStep()==20000 &&
                    part->NumExcitatorySynapses.GetData()==(j==section ? synapses : 1),"packet_section_membrane");
            for(int k=1;k<=part->NumExcitatorySynapses.GetData();++k) {
                auto synapse=receiver.receiver->GetComponentL<NPulseSynapseCommon>(name+".ExcSynapse"+std::to_string(k),true);
                Require(synapse && synapse->GetTimeStep()==20000 &&
                        int(synapse->Input.GetDataSources().size())==int(j==section),"packet_section_drive");
            }
        }
        const auto assessment=AssessNativeIntegration(receiver.receiver,source->Amplitude.GetData());
        Require(assessment.valid,assessment.reason.c_str());
    }

    model->GetEnvironment()->GetTime().SetTime(0);
    model->Reset();
    auto check=[&](){
        Require(zone->Threshold.GetData()==threshold && stem->Soma->FeedbackGain.GetData()==gain &&
                stem->LTZone->Threshold.GetData()==turnOn,"short_development_settings");
        int index=0;
        for(const auto& line:lines){
            requireInput(line.delay1,feed);
            requireInput(line.delay2,line.delay1);
            for(const auto& contact:line.contacts)requireInput(contact,line.delay2);
            Require(line.delay1->GetTimeStep()==20000 && line.delay2->GetTimeStep()==20000,
                    "short_development_clock");
            if(structural)Require(line.delay1->UnitLinkCount()==delays[index].toInt() &&
                    line.delay2->UnitLinkCount()==40 &&
                    std::all_of(line.contacts.begin(),line.contacts.end(),[&](const auto& contact){
                        return contact->Resistance.GetData()==resistances[index].toDouble();}),"packet_link_graph");
            else Require(std::floor(line.delay1->DelayTime.GetData()*20000.)==delays[index].toInt() &&
                    std::floor(line.delay2->DelayTime.GetData()*20000.)==40.,"short_development_delays");
            ++index;
        }
        NmsdkTools::RequireNativeOperationsUnchanged(*model,marker);
    };
    check();
    visit(arbor,stem,lines,check);
}

void WithStem(UEPtr<UNet> model,const QByteArray& raw,const QJsonObject& request,
              double threshold,const Visitor& visit) {
    ConfigureStem(model,raw,request,threshold,visit,false);
}
QJsonObject BuildBranch(const QJsonObject& document,ConfiguredNativeTraining config,
    const QJsonObject& proposal,UEPtr<UStorage> storage,UEPtr<UEnvironment> environment,
    UEPtr<UNet> model,const Recorder& record) {
    auto save=[&](const QString& name,const QJsonObject& value){
        if(record)record(name,value);
        return value;
    };
    const auto implementation=document["implementation_id"].toString().toStdString();
    config.runId="development/branch-region";
    const bool shared=proposal.contains("shared_resistance"),single=proposal.contains("middle_contacts");
    const int distal=proposal["length"].toInt(),middleSite=proposal["site"].toInt();
    const int firstSite=shared?distal:proposal["tip"].toInt();
    const double tipResistance=shared?proposal["shared_resistance"].toDouble():86e6;
    const double resistance=proposal["resistance"].toDouble(),middle=proposal["middle_scale"].toDouble();
    const double threshold=proposal["threshold"].toDouble(),scale=proposal["distal_scale"].toDouble(),limit=.04;
    Require(middleSite>1 && middleSite<distal && distal<=firstSite && firstSite<=512 &&
            resistance>0 && tipResistance>0 && std::abs(middle-1)<=limit &&
            std::abs(scale-1)<=limit+1e-9,"packet_branch_parameters");
    config.model.inputs[2].attachment=middleSite;
    if(shared) {
        for(int i=0;i<2;++i) {
            auto& bounds=config.search.bounds.at(i);
            config.model.inputs.at(i).resistance=tipResistance;
            bounds.minimumResistance=bounds.maximumResistance=tipResistance;
        }
    }
    config.model.inputs[0].attachment=firstSite;
    config.model.inputs[1].attachment=distal;
    config.model.allocatedCableLengths={firstSite};
    auto& bounds=config.search.bounds.at(2);
    if(!single)config.model.inputs[2].synapses=2;
    config.model.inputs[2].resistance=resistance;
    bounds.minimumResistance=bounds.maximumResistance=resistance;
    std::vector<InputParameters> expected={{firstSite,1,tipResistance},{distal,1,shared ? tipResistance : 86e6},{middleSite,single ? 1 : 2,resistance},{1,1,86e6}};
    if(proposal.contains("branch_counts")) {
        const auto counts=Array(proposal["branch_counts"]);
        constexpr double nominal=ShortPacket::Selective::UnitResistance;
        Require(!shared && !single && counts.size()==4 && firstSite>distal &&
                middle==1. && scale==1. && resistance==nominal,"packet_structural_groups");
        ShortPacket::Selective::Banks sizes{};
        for(int i=0;i<4;++i) {
            const int size=int(Count(counts[i],1,4));
            sizes[i]=size;
            auto& in=config.model.inputs.at(i);
            in.synapses=size;
            in.resistance=nominal;
            auto& range=config.search.bounds.at(i);
            range.minimumResistance=range.maximumResistance=nominal;
            range.minimumSynapses=range.maximumSynapses=size;
            expected[i].synapses=size;
            expected[i].resistance=nominal;
        }
        const bool tip=firstSite==distal+1 && sizes[2]==4 &&
            ((sizes[0]==1 && sizes[1]==3) || (sizes[0]==3 && sizes[1]==1));
        const bool mid=distal==middleSite+1 && sizes[0]==4 &&
            ((sizes[1]==1 && sizes[2]==3) || (sizes[1]==3 && sizes[2]==1));
        Require(sizes[3]==4 && (tip || mid),"packet_structural_geometry");
    }
    const auto region=SelectCapacitanceRegion(ProbeRouting::BranchSoloBurst,expected,1);
    Require(region.first==middleSite+1 && region.last==distal,"branch_region");
    std::map<std::string,double> scales;
    for(int k=2;k<=distal;++k)scales.emplace("Dendrite1_"+std::to_string(k),k<region.first?middle:scale);
    struct Graph {
        UEPtr<UStorage> storage;
        UEPtr<UEnvironment> environment;
        UEPtr<NPulseNeuron> sourceNeuron;
        UEPtr<NDatasetMatrix> sourceDataset;
        QJsonObject CurrentIdentity() const
        {
            auto generator=sourceDataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
            return NmsdkTools::IdentifyModel(UEPtr<UContainer>(sourceNeuron.Get()),{{&generator->Output,"burst"}});
        }
    };
    Graph f{storage,environment};
    for(const auto& item:document["profile_archives"].toArray()) {
        auto profile=item.toObject();
        NmsdkTools::PrepareModelArchive(profile,f.storage,f.environment,
            profile["metadata"].toObject()["implementation_id"].toString());
    }
    auto owner=dynamic_pointer_cast<NNeuronTimeLearnerBranch>(f.storage->TakeObject("NNeuronTimeLearnerBranch"));
    Require(bool(owner),"branch_owner");owner->Name="TrainingOwner";
    UEPtr<UContainer> part=owner;
    Require(model->AddComponent(part)!=ForbiddenId,"branch_model");owner->SetGlobalTimeStep(20000);
    owner->ControllerVersion=2;owner->CalculateMode=0;owner->StructureBuildMode=1;
    owner->SyncCapacitanceTrim=0;owner->EnablePostTrainTuning=false;owner->AutoCalibrateFixedLTZThreshold=false;
    owner->ControllerConfiguration=QJsonDocument(EncodeConfiguredNativeTraining(config)).toJson(QJsonDocument::Compact).toStdString();
    owner->IsNeedToTrain=false;owner->Build();owner->Init();model->Init();model->Reset();
    Require(bool(owner->ConfiguredModelInitialized.GetData()),"branch_owner");
    f.sourceNeuron=owner->GetComponentL<NPulseNeuron>("Neuron",true);
    f.sourceDataset=owner->GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
    Require(bool(f.sourceNeuron),"branch_f");Require(bool(f.sourceDataset),"branch_f");
    const auto before=save("initial.json",f.CurrentIdentity());
    Require(bool(before["valid"].toBool()),"branch_before");
    Require(owner->ReadNativeParameters()==expected,"branch_owner");
    owner->BeginNativeTraining(MakeConfiguredNativeTrainingPlan(config));owner->IsNeedToTrain=false;
    const auto& controller=owner->NativeTrainingController();
    Require(controller.State()==NativeTrainingState::Finished,"branch_controller");
    Require(bool(controller.ObservedPackets().empty()),"branch_controller");
    if(middle==1. && scale==1. && !record) {
        // A nominal structure has no capacitance edit or correction certificate.
        const auto solo=CaptureNativePhysicalModelDataAtBoundary(*owner,config,controller,
            expected,2,0,1,implementation);
        return ConvertNativeSoloPhysicalModelDataToRecognition(solo,{}, {},storage,environment,implementation);
    }
    const auto baseline=owner->CaptureBoundNativeCapacitanceBaseline();
    Require(baseline["schema_version"]==QJsonValue(2),"branch_baseline");
    Require(f.CurrentIdentity()==before,"branch_f");
    save("ready.json",{{"revision",before["sha256"]},{"scale",scale},{"threshold",threshold},{"middle",middle},{"limit",limit},
                       {"controller_observations",0},{"baseline",baseline["sha256"]}});
    auto probe=[&](const QJsonObject& identity,bool middlePath,QJsonArray& samples) {
        const int active=middlePath ? 2 : 0;
        NativeProbeRequest req;
        req.routing=ProbeRouting::BranchSoloBurst;req.activeInput=active;req.inputId=middlePath ? "input2" : "input0";
        req.protocolRevision=middlePath ? "branch-middle-correction-v1" : "branch-distal-capacitance-boundary-v1";
        req.baseModelRevision=identity["sha256"].toString().toStdString();
        req.expectedInputIsi=config.model.initialIsi;
        auto generator=f.sourceDataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Require(bool(generator),"branch_generator");
        NmsdkTools::ModelRevisionObserver observer;
        auto revision=[&](bool full) {
            return observer.Read(f.sourceNeuron,{{&generator->Output,"burst"}},full).toStdString();
        };
        req.readModelRevision=[&]{return revision(false);};
        req.readFullModelRevision=[&]{return revision(true);};
        QJsonArray isi;
        for(double interval:req.expectedInputIsi)isi.append(interval);
        auto& spec=req.specification;
        spec.runId=middlePath ? "middle-correction" : "distal-region-boundary";spec.trialId=spec.runId+"/first";spec.sampleId=config.sampleId;
        spec.patternHash=NmsdkTools::CanonicalModelDataSha256(isi).toStdString();
        spec.end=.1;spec.maximumSampleGap=.00005;spec.maximumSamples=2001;
        spec.stimulusProfile=config.stimulusProfile;
        spec.expectedStimulusIds={"pulse0","pulse1","pulse2","pulse3"};
        if(middlePath)spec.windows={{"input2",0,0.,.061,"pulse2"}};
        else spec.windows={{"input0",0,0.,.061,"pulse0"}};
        req.onSample=[&](const NativeProbeSample& x) {
            if(x.potentials.size()!=1)throw std::runtime_error("region_unexpected_soma_count");
            samples.append(QJsonArray{x.time,x.stimulus,x.potentials.front()});
        };
        save(middlePath ? "middle-issued.json" : "issued.json",{{"base",identity["sha256"]},{"active_input",active},{"max_samples",2001}});
        owner->QueueNativeProbe(std::move(req));
        std::optional<NativeProbeResult> consumed;
        for(int tick=0;tick<2001 && !consumed;++tick) {
            model->Calculate();f.environment->IncreaseModelTimeByStep();
            consumed=owner->TakeNativeProbeResult();
        }
        QJsonArray reasons;
        if(consumed)for(const auto& reason:consumed->reasons)reasons.append(QString::fromStdString(reason));
        save(middlePath ? "middle.json" : "boundary.json",{{"samples",samples},{"reasons",reasons},{"consumed",bool(consumed)}});
        Require(bool(consumed),"branch_consumed");
        Require(consumed->status==NativeProbeStatus::Completed,"branch_consumed");
        Require(bool(consumed->observation && consumed->observation->complete),"branch_consumed");
        Require(samples.size()==2001,"branch_samples");
        Require(f.CurrentIdentity()==identity,"branch_f");
    };
    QJsonArray samples;
    probe(before,false,samples);
    const auto edit=owner->ApplyNativeCapacitanceScale(baseline,scales,limit);
    Require(edit.status==NativeEditStatus::Applied,edit.reason.c_str());
    const auto after=save("changed.json",f.CurrentIdentity());
    Require(after["sha256"]!=before["sha256"],"branch_after");
    std::string id;
    const auto correction=ParseNativeCapacitanceState(
        QJsonDocument(owner->OwnedNativeCapacitanceState()).toJson(QJsonDocument::Compact).toStdString(),id);
    Require(id==after["sha256"].toString().toStdString(),"branch_id");
    Require(owner->ReadNativeParameters()==expected,"branch_owner");
    const auto solo=save("solo.json",CaptureNativePhysicalModelDataAtBoundary(*owner,
        config,controller,expected,2,0,1,implementation,&correction));
    Require(bool(solo["data_only"].toBool() && solo["certificate"].isNull()),"branch_solo");
    if(!record)return ConvertNativeSoloPhysicalModelDataToRecognition(solo,{}, {},storage,environment,implementation);
    const auto restored=PrepareNativePhysicalModelData(solo,f.storage,f.environment,implementation);
    Require(restored->capacitanceState==owner->OwnedNativeCapacitanceState(),"branch_restored");
    Require(restored->modelRevision==id,"branch_restored");Require(restored->parameters==expected,"branch_restored");
    const auto recognition=save("recognition.json",ConvertNativeSoloPhysicalModelDataToRecognition(
        solo,{}, {},f.storage,f.environment,implementation));
    {
        // The proposed development threshold must never enter calibration DATA.
        const auto frozen=PrepareNativeFrozenPhysicalModelData(recognition,f.storage,f.environment,implementation);
        Require(frozen->parameters==expected,"branch_frozen");
        Require(frozen->modelRevision==recognition["model_revision"].toString().toStdString(),"branch_frozen");
        Require(!(recognition.contains("threshold")),"branch_recognition");
        const auto metadata=recognition["neuron"].toObject()["metadata"].toObject();
        Require(metadata["calibration"].toObject()["threshold"]==QJsonValue(1.),"branch_metadata");
        Require(!(frozen->calibrationConfirmed),"branch_frozen");
        Require(f.CurrentIdentity()==after,"branch_f");
        {
            Require(samples.size()==2001,"branch_samples");
            Require(bool(controller.ObservedPackets().empty()),"branch_controller");
            const auto candidate=save("candidate.json",CreateNativePhysicalThresholdCandidate(
                recognition,threshold,f.storage,f.environment,implementation));
            const auto checked=PrepareNativeFrozenPhysicalModelData(candidate,f.storage,f.environment,implementation);
            Require(checked->parameters==expected,"branch_checked");
            Require(checked->modelRevision==candidate["model_revision"].toString().toStdString(),"branch_checked");
            Require(candidate["threshold"].toDouble()==threshold,"branch_candidate");
            Require(!(checked->calibrationConfirmed),"branch_checked");
            Require(f.CurrentIdentity()==after,"branch_f");
        }
        save("complete.json",{{"samples",samples.size()},{"presentations_before_edit",1},
            {"presentations_after_edit",0},{"threshold",1.},{"certificate",false},
            {"calibration_confirmed",false},{"solo_revision",solo["model_revision"]},
            {"recognition_revision",recognition["model_revision"]}});
    }
    return recognition;
}
} // namespace PacketGraphs

struct PacketController::Session {
    UEPtr<UStorage> storage;
    UEPtr<UEnvironment> environment;
    UEPtr<UNet> model;
    UEPtr<NPulseNeuron> neuron;
    UEPtr<NDatasetMatrix> dataset;
    UEPtr<NPulseGeneratorTransit> source;
    UEPtr<NPulseLTZoneCommon> zone;
    std::unique_ptr<PreparedNativePhysicalModelData> branch;
    std::string target,calibration,inputs;
    QJsonObject fitted;
    int baseline=0;
    bool rejectPair=false;
    // The trigger zone can have a different falling edge from the emitted
    // pulse. Instrument the actual common output over the entire input.
    QJsonArray stemTrains,transitions;
    double previousLevel=0;
    // Watch the existing active segment in parallel. Its output does not
    // enter the relay chain or the learned decision.
    UEPtr<NAxoneSegment> stem,active;
    std::vector<PacketGraphs::Line> paths;
    std::array<QJsonArray,7> edges;
    std::array<bool,7> last{};
    void recordEdges() {
        auto observe=[&](int i,double value) {
            if(value>0 && !last[i])edges[i].append(tick);
            last[i]=value>0;
        };
        observe(0,Scalar(stem->Output.GetData()));
        observe(1,Scalar(active->Input.GetData()));
        observe(2,Scalar(active->Output.GetData()));
        for(int i=0;i<4;i++)observe(i+3,Scalar(paths.at(i).delay2->Output.GetData()));
    }
    QJsonArray responses,events,prefixTicks;
    ShortPacket::PrefixFit cue;
    int origin=-1,matchTick=-1;
    // D320. Compare only simultaneous offsets. Never feed this diagnostic to the neuron.
    bool prefixWindow=false,matched=false;
    std::array<double,3> firstPotentials{};
    std::vector<Ticks> panel;
    bool labelled=false;
    L::Options options;
    L::Rule rule=L::Rule::Exact;
    bool groupedThreshold=false;
    bool contactSearch=false;
    ShortPacket::Refined::Settings refined;
    QString pathSearch;
    int shapeLevel=0;
    std::vector<Ticks> queryPool;
    int queryLimit=0;
    L::Priority priority=L::Priority::None;
    QJsonArray measuredPeaks;
    bool approximate() const { return priority!=L::Priority::None; }
    int trainingCount=0;
    std::vector<L::Label> labels;
    L::Calibration bounds;
    QJsonArray examples,skipped,confirmedEvents;
    double before=0,after=0;

    bool fromExamples=false;
    bool plastic=false;
    bool continuing=false;
    bool study=false;
    std::vector<PacketHistory::Fragment> fragments;
    int penalty=1;
    void readFragments(const QJsonObject& extra) {
        penalty=int(Count(extra["penalty"],1,8));
        const auto array=Array(extra["fragments"]);
        Require(array.size()>=4 && array.size()<=16 &&
                (adjust=="threshold" || adjust=="history" || adjust=="historyRC"),
                "packet_history_design");
        int flags=0;
        std::set<L::Events> seen;
        for(const auto item:array) {
            const auto o=Object(item);
            PacketHistory::Fragment f;
            Require(o.size()==3 && (o["label"]=="accept" || o["label"]=="reject") &&
                    (o["role"]=="train" || o["role"]=="calibration"),"packet_history_schema");
            f.positive=o["label"]=="accept";
            f.calibration=o["role"]=="calibration";
            flags|=1<<(int(f.positive)+2*int(f.calibration));
            const auto train=Array(o["ticks"]);
            Require(train.size()>=1 && train.size()<=16,"packet_history_length");
            for(auto t:train) {
                const int time=int(Count(t,20,PacketHistory::Boundary));
                Require(f.expected.empty() || time-f.expected.back()>=L::MinInterval,"packet_history_order");
                f.expected.push_back(time);
            }
            Require(seen.insert(f.expected).second,"packet_history_repeat");
            fragments.push_back(f);
        }
        Require(flags==15,"packet_history_labels");
    }
    L::BoundShift groupCorrection(const QJsonObject& fit) const {
        const auto epochs=Array(fit["passes"]);
        const int chosen=int(Count(fit["selected"],0,shapeLevel?14:(contactSearch?8:7)));
        Require(chosen<epochs.size(),"packet_shift_selection");
        const auto epoch=Object(epochs[chosen]);
        const auto rows=Array(epoch["observations"]);
        Require(rows.size()==trainingCount && epoch["request"]==fit["request"],
                "packet_shift_training");
        std::vector<L::TrainingPeak> peaks;
        for(int j=0;j<trainingCount;++j) {
            const auto row=Object(rows[j]);
            Require(ReadTicks(Array(row["source"]))==panel.at(j) &&
                    row["label"]==ClassName(labels.at(j)),"packet_shift_input");
            double after=Number(row["late"]);
            if(labels.at(j)==L::Label::Negative)after=std::max(after,Number(row["tail"]));
            peaks.push_back({panel.at(j),labels.at(j),Number(row["early"]),after});
        }
        return L::estimateShift(peaks);
    }

    L::OperatingPoint approximation(const QJsonArray& peaks) const {
        Require(peaks.size()==int(labels.size()),"packet_approximate_panel");
        std::vector<L::TrainingPeak> rows;
        L::Calibration measured;
        for(int i=0;i<peaks.size();++i) {
            const auto peak=Array(peaks.at(i));
            Require(peak.size()==2,"packet_approximate_peaks");
            const double early=Number(peak[0]),late=Number(peak[1]);
            measured.observe(i,labels.at(i),early,late);
            rows.push_back({panel.at(i),labels.at(i),early,late});
        }
        const auto limits=Object(fitted["bounds"]);
        Require(measured.low==Number(limits["low"]) && measured.high==Number(limits["high"]),
                "packet_approximate_limits");
        return L::operatingPoint(rows,priority);
    }

    double thresholdFor(double lo,double hi) const {
        if(approximate()) {
            const auto point=approximation(Array(fitted["approximate_peaks"]));
            Require(fitted["positive_errors"]==QJsonValue(point.positives) &&
                    fitted["negative_errors"]==QJsonValue(point.negatives),"packet_approximate_errors");
            return point.theta;
        }
        if(groupedThreshold)return groupCorrection(fitted).choose(lo,hi);
        if(fragments.empty())return (lo+hi)*.5;
        const auto epochs=Array(fitted["passes"]);
        const int chosen=int(Count(fitted["selected"],0,5));
        Require(chosen<epochs.size(),"packet_history_selection");
        const auto observations=Array(epochs[chosen].toObject()["fragments"]);
        Require(int(observations.size())==int(fragments.size()),"packet_history_fragments");
        const auto p=PacketHistory::choose(lo,hi,observations,penalty,true);
        Require(p.theta>lo && p.theta<=hi,"packet_history_empty");
        return p.theta;
    }
    int scope=4,rank=0;
    QJsonObject parentModel;
    QString adjust;
    // Parent calibration is bound byte for byte. Its parsed content must
    // also equal this worker's complete panel, including all roles.
    void importParent(const QJsonObject& input,const QJsonObject& binding,
                      const Ticks& anchor,bool axon) {
        const auto extra=Object(input["continuation"]);
        const auto parent=Object(extra["model"]);
        const auto calibration=extra["source"].toString();
        auto previous=binding;
        previous["baseline"]=1;
        previous["calibration"]=calibration;
        auto spec=input;
        spec.remove("continuation");
        const auto bounds=Object(parent["bounds"]);
        const double lo=Number(bounds["low"]),hi=Number(bounds["high"]);
        adjust=extra["mode"].toString();
        study=extra["version"]==QJsonValue(2);
        if(extra["version"]==QJsonValue(3))readFragments(extra);
        if(study) {
            scope=int(Count(extra["scope"],1,4));
            rank=int(Count(extra["rank"],0,3));
            Require((scope==1 || scope==2 || scope==4) && rank%scope==0 && rank+scope<=4 &&
                    (adjust=="fixed" || adjust=="joint" ||
                     ((adjust=="structure" || adjust=="single") && scope==4)) &&
                    !options.fixedGeometry,"packet_experiment_mode");
        }
        Require(baseline==2 && extra.size()==(study || !fragments.empty()?6:4) && (study || !fragments.empty() ||
                (extra["version"]==QJsonValue(1) &&
                (adjust=="zero" || adjust=="R" || adjust=="C" || adjust=="RC"))) &&
                !options.customStem && QJsonDocument::fromJson(calibration.toUtf8())==QJsonDocument(spec) &&
                Signed(parent)==parent && parent["binding"]==NmsdkTools::CanonicalModelDataSha256(previous) &&
                parent["baseline"]==QJsonValue(1) && parent["label_version"]==spec["version"] &&
                parent["separated"]==QJsonValue(true) && lo<hi && lo>0 && hi<1 &&
                Number(parent["threshold"])==(groupedThreshold ?
                    groupCorrection(parent).choose(lo,hi) : (lo+hi)*.5) &&
                Array(parent["confirmed_events"]).size()==int(labels.size()),"packet_parent_binding");
        const auto stats=Object(parent["stability"]);
        Require(stats["first_contact"].toBool()==options.firstContact &&
                stats["fixed_geometry"].toBool()==options.fixedGeometry,"packet_origin_options");
        parentModel=parent;
        PacketElectrical::checkParent(Object(parent["request"]),axon,anchor,topology);
        if(study && !axon)Require(Object(parent["request"]).contains("tip") &&
            Object(parent["request"])["middle_contacts"]==QJsonValue(1),"packet_scope_requires_four");
    }
    void verifyContinuation(const QJsonObject& proposal,bool axon) const {
        if(parentModel.isEmpty()) {
            Require(!proposal.contains("receiver_scales") && !proposal.contains("contact_ohms") &&
                    !fitted.contains("origin"),"packet_unbound_electrical");
            return;
        }
        Require(fitted["origin"]==parentModel["sha256"] && fitted["adjust"]==adjust &&
                fitted["baseline"]==QJsonValue(2),"packet_continuation_binding");
        const auto start=Object(parentModel["request"]);
        if(!fragments.empty()) {
            const auto passes=Array(fitted["passes"]);
            const int chosen=int(Count(fitted["selected"],0,5));
            Require(passes.size()<=6 && chosen<passes.size() &&
                    Object(passes[chosen].toObject()["request"])==proposal &&
                    Object(passes[0].toObject()["request"])==start,"packet_history_origin");
            bool valid=false;
            for(int step:{0,-1,1}) {
                if(step && adjust=="threshold")continue;
                const auto base=step?PacketHistory::move(start,axon,step):start;
                if(base.isEmpty())continue;
                if(proposal==base)valid=true;
                if(adjust=="historyRC")for(int dc:{-1,1})for(int dr:{0,-1})
                    if(proposal==PacketElectrical::change(base,axon,dr,dc))valid=true;
            }
            Require(valid,"packet_history_geometry");
            PacketElectrical::validate(proposal,axon);
            return;
        }
        if(study) {
            const auto passes=Array(fitted["passes"]);
            const int chosen=int(Count(fitted["selected"],0,4));
            Require(passes.size()>=1 && passes.size()<=5 && chosen<passes.size() &&
                    Object(passes[chosen].toObject()["request"])==proposal &&
                    Object(passes[0].toObject()["request"])==start &&
                    PacketElectrical::validStep(start,proposal,axon,adjust,scope,rank),
                    "packet_experiment_shape");
            PacketElectrical::validate(proposal,axon);
            return;
        }
        const int dr=adjust.contains('R')?-1:0;
        const int dc=adjust.contains('C')?1:0;
        Require(proposal==start || proposal==PacketElectrical::change(start,axon,dr,-dc) ||
                proposal==PacketElectrical::change(start,axon,dr,dc),"packet_continuation_shape");
        PacketElectrical::validate(proposal,axon);
    }
    // Apply electrical changes to receptor membranes only. Relay links, the
    // active stem, the soma and cable lengths remain untouched.
    void applyReceiver(const QJsonObject& req,bool axon) {
        if(!req.contains("receiver_scales") && !req.contains("contact_ohms"))return;
        PacketElectrical::validate(req,axon);
        const auto ohms=req["contact_ohms"].toArray(),scales=req["receiver_scales"].toArray();
        const int n=PacketElectrical::locations(req,axon);
        auto apply=[&](bool write) {
            for(int i=0;i<n;++i) {
                const int depth=axon?1:PacketElectrical::depth(req,i);
                const std::string path="Dendrite"+std::to_string(axon?i+1:1)+"_"+std::to_string(depth);
                auto c=neuron->GetComponentL<NPulseChannel>(path+".ExcChannel",true);
                Require(bool(c),"packet_receiver_address");
                const double capacity=25e-12*(scales.isEmpty()?1.:Number(scales[i]));
                if(write) {
                    Require(c->Capacity.GetData()==25e-12,"packet_receiver_initial");
                    if(!scales.isEmpty())c->Capacity=capacity;
                }
                Require(c->Capacity.GetData()==capacity,"packet_receiver_readback");
                const int contacts=!axon && i==1 && !req.contains("middle_contacts")?2:1;
                for(int j=1;j<=contacts;++j) {
                    auto syn=neuron->GetComponentL<NPulseSynapseCommon>(path+".ExcSynapse"+std::to_string(j),true);
                    Require(syn && syn->Input.GetDataSources().size()==1,"packet_receiver_drive");
                    const double r=axon ? Number(Array(req["synapse_ohms"])[i]) :
                        (ohms.isEmpty()?86e6:Number(ohms[i]));
                    if(write && !axon) {
                        Require(syn->Resistance.GetData()==86e6,"packet_contact_initial");
                        if(!ohms.isEmpty())syn->Resistance=r;
                    }
                    Require(syn->Resistance.GetData()==r,"packet_contact_readback");
                }
            }
        };
        apply(true);
        neuron->Init();
        neuron->Reset();
        apply(false);
        if(!axon) {
            const auto id=NmsdkTools::IdentifyModel(neuron,{{&source->Output,"burst"}});
            Require(id["valid"].toBool() && id["sha256"].toString().size()==64,"packet_receiver_identity");
            branch->modelRevision=id["sha256"].toString().toStdString();
        }
    }
    QString topology;
    QJsonObject presentationRequest(const ShortPacket::Presentation::State& plan,
                                    const Ticks& anchor,bool axon) const {
        auto request=PacketFit::baselineRequest(plan,anchor,axon,.99);
        if(!topology.isEmpty())request["topology"]=topology;
        return request;
    }
    // The source owns the input schedule. A packet target is not accepted.
    void presentations(const QJsonObject& spec,bool axon) {
        if(spec.contains("topology")) {
            topology=spec["topology"].toString();
            Require(!axon && (baseline==1 || continuing) && (topology=="soma" || topology=="fork"),
                    "presentation_topology");
        }
        groupedThreshold=spec.contains("threshold_rule");
        Require(!groupedThreshold || (spec["threshold_rule"]=="groups" && spec["rule"]=="tolerant"),
                "presentation_threshold_rule");
        if(spec.contains("approximation")) {
            const auto p=spec["approximation"].toString();
            if(p=="few_false")priority=L::Priority::FewFalse;
            if(p=="few_missed")priority=L::Priority::FewMissed;
            if(p=="balanced")priority=L::Priority::Balanced;
            Require(approximate() && !continuing && !groupedThreshold && baseline==1,
                    "presentation_approximation");
        }
        contactSearch=spec.contains("contact_search");
        Require(!contactSearch || (!axon && (baseline==1 || continuing) && spec["plastic"]==QJsonValue(true) &&
                spec["contact_search"]=="paired"),"presentation_contact_search");
        if(spec.contains("path_search")) {
            pathSearch=spec["path_search"].toString();
            Require(axon && baseline==1 && !continuing && spec["plastic"]==QJsonValue(true) &&
                    (pathSearch=="lengths" || pathSearch=="stem"),"presentation_path_search");
        }
        if(spec.contains("shape_level")) {
            shapeLevel=int(Count(spec["shape_level"],2,5));
            Require(!axon && baseline==1 && !continuing && topology.isEmpty() &&
                    spec["plastic"]==QJsonValue(true),"presentation_shape_level");
        }
        if(spec.contains("queries")) {
            const auto q=Object(spec["queries"]);
            const auto candidates=Array(q["pool"]);
            Require(baseline==1 && !continuing && q.size()==2 && !approximate() &&
                    !candidates.isEmpty() && candidates.size()<=12,"presentation_query_options");
            queryLimit=int(Count(q["limit"],1,2));
            Require(queryLimit<=candidates.size(),"presentation_query_limit");
            for(const auto item:candidates) {
                const auto x=ReadTicks(Array(item));
                Require(std::find(queryPool.begin(),queryPool.end(),x)==queryPool.end(),"presentation_query_repeat");
                queryPool.push_back(x);
            }
        }
        Require(spec.size()==4+int(queryLimit>0)+int(shapeLevel>0)+int(spec.contains("topology"))+int(groupedThreshold)+int(approximate())+
                int(contactSearch)+int(!pathSearch.isEmpty()) &&
                spec["version"]==QJsonValue(3) && spec["plastic"].isBool() &&
                (spec["rule"]=="exact" || spec["rule"]=="tolerant"),"presentation_schema");
        rule=spec["rule"]=="exact" ? L::Rule::Exact : L::Rule::Tolerant;
        fromExamples=labelled=true;
        plastic=spec["plastic"].toBool();
        options.firstContact=!axon;
        options.fixedGeometry=!plastic;
        const auto rows=Array(spec["rows"]);
        Require(rows.size()>=3 && rows.size()<=32,"presentation_count");
        bool calibrationStarted=false,yes=false,no=false;
        for(const auto& item:rows) {
            const auto row=Object(item);
            const auto x=ReadTicks(Array(row["ticks"]));
            Require(row.size()==3 && (row["label"]=="accept" || row["label"]=="reject") &&
                    (row["role"]=="train" || row["role"]=="calibration"),"presentation_record");
            Require(std::find(panel.begin(),panel.end(),x)==panel.end(),"packet_duplicate");
            if(row["role"]=="train") {
                Require(!calibrationStarted && trainingCount<24,"presentation_order");
                ++trainingCount;
                if(row["label"]=="accept")yes=true;else no=true;
            } else calibrationStarted=true;
            panel.push_back(x);
            labels.push_back(row["label"]=="accept"?L::Label::Positive:L::Label::Negative);
            examples.append(row);
        }
        Require(yes && no && (queryLimit ? !calibrationStarted : calibrationStarted),"presentation_classes");
        for(const auto& x:queryPool)
            Require(std::find(panel.begin(),panel.end(),x)==panel.end(),"presentation_query_seen");
    }

    // Measure a complete physical presentation. A label, if available, is
    // consumed by the caller only after the last sample.
    ShortPacket::Presentation::Observation present(const Ticks& input,bool axon) {
        begin(input,.99);
        const auto mark=model->OperationFailureSequence();
        ShortPacket::Presentation::Observation observation;
        for(int k=0;k<ShortPacket::DevelopmentSamples;k++) {
            if(axon)model->Calculate();
            else {dataset->Calculate();neuron->Calculate();}
            NmsdkTools::RequireNativeOperationsUnchanged(*model,mark);
            std::array<bool,4> levels{};
            if(axon)for(int path=0;path<4;path++)
                levels[path]=Scalar(paths.at(path).delay2->Output.GetData())>0;
            observation.sample(Scalar(source->Output.GetData())>0,Scalar(neuron->Output.GetData())>0,
                               levels,zone->Potential.GetData());
            environment->IncreaseModelTimeByStep();
        }
        return observation;
    }

    // Query-only project. It receives neither calibration rows nor candidate
    // labels. A separate teacher opens only the requested labels afterwards.
    QJsonObject askTeacher(UNet& owner,bool axon) const {
        const auto passes=Array(fitted["passes"]);
        const int chosen=int(Count(fitted["selected"],0,passes.size()-1));
        int other=-1;
        for(int k=0;k<passes.size();++k) {
            const auto p=Object(passes[k]);
            if(p["request"]==fitted["request"])continue;
            if(other<0 || Number(p["score"])>Number(Object(passes[other])["score"]))other=k;
        }
        QJsonArray trials;
        std::vector<L::QueryVote> votes(queryPool.size());
        for(int at:{chosen,other}) {
            if(at<0)continue;
            const auto epoch=Object(passes[at]),q=Object(epoch["request"]);
            L::Calibration limits;
            int row=0;
            for(const auto item:Array(epoch["observations"])) {
                const auto o=Object(item);
                const auto c=labels.at(row);
                const double late=Number(o["late"]);
                limits.observe(row,c,Number(o["early"]),c==L::Label::Positive ?
                               late:std::max(late,Number(o["tail"])));
                ++row;
            }
            const double mid=.5*(limits.low+limits.high);
            Require(row==trainingCount && mid>0. && mid<1.,"packet_query_scale");
            Session probe;
            probe.prepare(owner);
            probe.baseline=baseline;probe.shapeLevel=shapeLevel;
            probe.options.customStem=pathSearch=="stem";
            if(axon)probe.stemGraph(q);else probe.branchGraph(q);
            QJsonArray measurements;
            for(size_t i=0;i<queryPool.size();++i) {
                const auto o=probe.present(queryPool[i],axon);
                o.validate(axon);
                Require(std::equal(o.input.begin(),o.input.end(),queryPool[i].begin()),"packet_query_input");
                votes[i].observe(o.early,o.late,o.tail,mid);
                measurements.append(QJsonArray{o.early,o.late,o.tail});
            }
            trials.append(QJsonObject{{"pass",at},{"theta",mid},{"peaks",measurements}});
        }
        QJsonArray requests;
        for(int i:L::selectQueries(votes,queryLimit))requests.append(i);
        return {{"trials",trials},{"requests",requests},{"presentations",int(queryPool.size())*trials.size()}};
    }

    QJsonObject fitPresentations(UNet& owner,bool axon,const Ticks& anchor) {
        // Only this driver knows the order of the episodes. The learning
        // rule gets a measured trace and a label after each complete trial.
        namespace P=ShortPacket::Presentation;
        const auto seed=P::initial(axon);
        QJsonArray history;
        std::vector<PacketHistory::Point> points;
        auto measureRequest=[&](const QJsonObject& request,const char* purpose) {
            Session probe;
            probe.prepare(owner);
            probe.baseline=baseline;
            probe.shapeLevel=shapeLevel;
            probe.options.customStem=pathSearch=="stem";
            if(axon)probe.stemGraph(request);else probe.branchGraph(request);
            const auto mark=probe.model->OperationFailureSequence();
            P::Epoch epoch;
            QJsonArray traces;
            for(int j=0;j<trainingCount;j++) {
                const auto observation=probe.present(panel.at(j),axon);
                NmsdkTools::RequireNativeOperationsUnchanged(*probe.model,mark);
                epoch.add(observation,labels.at(j),axon);
                auto list=[](const auto& items) {
                    QJsonArray a;for(auto item:items)a.append(item);return a;
                };
                QJsonArray terminals;
                if(axon)for(const auto& a:observation.arrivals)terminals.append(list(a));
                traces.append(QJsonObject{{"source",list(observation.input)},{"arrivals",terminals},
                    {"label",ClassName(labels.at(j))},{"early",observation.early},
                    {"late",observation.late},{"tail",observation.tail}});
            }
            QJsonArray error,local,updates;
            for(int i=0;i<3;i++) {
                error.append(epoch.residual[i]/epoch.bounds.positives);
                local.append(epoch.local[i]/epoch.bounds.positives);
                updates.append(epoch.localEvents[i]);
            }
            QJsonObject passData{{"purpose",QLatin1String(purpose)},{"request",request},
                            {"observations",traces},{"score",epoch.margin()},
                            {"mean_error",error},{"local_increment",local},{"local_events",updates}};
            if(!fragments.empty()) {
                QJsonArray observed;
                probe.physicalFormat=true;
                for(const auto& task:fragments) {
                    probe.physicalInputs={task.expected};
                    probe.begin(anchor,.99);
                    PacketHistory::Recording recording;
                    for(int k=0;k<ShortPacket::DevelopmentSamples;++k) {
                        if(axon)probe.model->Calculate();
                        else {probe.dataset->Calculate();probe.neuron->Calculate();}
                        NmsdkTools::RequireNativeOperationsUnchanged(*probe.model,mark);
                        recording.sample(Scalar(probe.source->Output.GetData())>0,
                                         Scalar(probe.neuron->Output.GetData())>0,
                                         probe.zone->Potential.GetData());
                        probe.environment->IncreaseModelTimeByStep();
                    }
                    observed.append(recording.finish(task));
                }
                passData["fragments"]=observed;
                points.push_back(PacketHistory::choose(epoch.bounds.low,epoch.bounds.high,
                                                       observed,penalty,false));
            }
            history.append(passData);
            return epoch;
        };
        if(!parentModel.isEmpty()) {
            const auto start=Object(parentModel["request"]);
            auto selected=start;
            auto best=measureRequest(start,"restored");
            const auto initial=Object(parentModel["stability"]);
            Require(std::abs(best.bounds.low-Number(initial["low"]))<1.e-10 &&
                    std::abs(best.bounds.high-Number(initial["high"]))<1.e-10,
                    "packet_origin_response");
            int choice=0;
            auto compare=[&](const QJsonObject& trial,const char* purpose) {
                if(trial.isEmpty())return;
                const auto epoch=measureRequest(trial,purpose);
                if(fragments.empty()?epoch.margin()>best.margin():points.back().better(points.at(choice))) {
                    selected=trial;best=epoch;choice=history.size()-1;
                }
            };
            if(!fragments.empty()) {
                if(adjust!="threshold") {
                    compare(PacketHistory::move(start,axon,-1),"shorter");
                    compare(PacketHistory::move(start,axon,1),"longer");
                }
                if(adjust=="historyRC") {
                    const auto base=selected;
                    compare(PacketElectrical::change(base,axon,0,-1),"capacity-minus");
                    compare(PacketElectrical::change(base,axon,0,1),"capacity-plus");
                    const int end=int(points.size())-1;
                    const int dc=points.at(end).better(points.at(end-1))?1:-1;
                    compare(PacketElectrical::change(base,axon,-1,dc),"coupled");
                }
            } else if(study) {
                // Pick the interior path with the largest lag contrast
                // between the measured limiting inputs. No evaluation panel.
                auto direction=[&]() {
                    const auto observations=Array(history[choice].toObject()["observations"]);
                    const auto a=Array(observations[best.bounds.upperRow].toObject()["source"]);
                    const auto b=Array(observations[best.bounds.lowerRow].toObject()["source"]);
                    const int one=b[1].toInt()-a[1].toInt(),two=b[2].toInt()-a[2].toInt();
                    const int path=std::abs(one)>std::abs(two)?1:2;
                    return std::make_pair(path,(path==1?one:two)>0?1:-1);
                };
                if(adjust=="single") {
                    const auto dir=direction();
                    auto q=PacketElectrical::move(start,axon,dir.first,dir.second);
                    if(q.isEmpty())q=PacketElectrical::move(start,axon,dir.first,-dir.second);
                    compare(q,"relocate");
                } else if(adjust=="structure") {
                    const int priority=direction().first;
                    for(int i:{priority,3-priority}) {
                        const auto base=selected;
                        compare(PacketElectrical::move(base,axon,i,-1),"shorter");
                        compare(PacketElectrical::move(base,axon,i,1),"longer");
                    }
                } else {
                    auto trial=[&](int dr,int dc) {
                        return PacketElectrical::scoped(start,axon,dr,dc,scope,rank);
                    };
                    compare(trial(0,-1),"capacity-minus");
                    compare(trial(0,1),"capacity-plus");
                    const int sign=history[1].toObject()["score"].toDouble()>=
                                   history[2].toObject()["score"].toDouble()?-1:1;
                    compare(trial(-1,sign),"coupled");
                    if(adjust=="joint") {
                        const auto dir=direction();
                        const auto base=selected;
                        auto q=PacketElectrical::move(base,axon,dir.first,dir.second);
                        if(q.isEmpty())q=PacketElectrical::move(base,axon,dir.first,-dir.second);
                        compare(q,"relocate");
                    } else compare(trial(-1,0),"resistance");
                }
            } else {
                // 86 MOhm is already the upper bound.
                const int dr=adjust.contains('R')?-1:0;
                if(adjust=="R")compare(PacketElectrical::change(start,axon,dr,0),"resistance");
                if(adjust.contains('C')) {
                    compare(PacketElectrical::change(start,axon,dr,-1),"capacity-minus");
                    compare(PacketElectrical::change(start,axon,dr,1),"capacity-plus");
                }
            }
            QJsonObject score=initial;
            score["initial_low"]=initial["low"];score["initial_high"]=initial["high"];
            score["low"]=best.bounds.low;score["high"]=best.bounds.high;
            score["limiter"]=best.bounds.lowerRow;score["weakest"]=best.bounds.upperRow;
            score["proposals"]=history.size()-1;
            return {{"baseline",2},{"label_version",fromExamples?3:2},{"stability",score},
                    {"origin",parentModel["sha256"]},{"adjust",adjust},{"edits",choice?1:0},
                    {"request",selected},{"passes",history},{"selected",choice},
                    {"presentations",history.size()*trainingCount}};
        }
        auto measure=[&](const P::State& plan,const char* purpose) {
            return measureRequest(presentationRequest(plan,anchor,axon),purpose);
        };
        const auto initial=measure(seed,"initial");
        // Initial, alignment, two adjacent probes, up to two directed
        // dendritic probes and (in family 2 only) two electrical probes.
        BoundedPanelTraining<P::State,P::Epoch> search(seed,initial,
            plastic ? (axon?4:6)+(baseline==2?2:0)+(contactSearch?3:0)+(pathSearch=="stem"?2:0) : 1);
        const auto& state=search.state();
        const auto& best=search.measurement();
        auto test=[&](const P::State& trial,const char* purpose) {
            return search.propose(trial,[&](const P::State& candidate){
                return measure(candidate,purpose);
            });
        };
        if(plastic) {
            const auto aligned=P::align(state,initial);
            if(P::layout(aligned)!=P::layout(state))test(aligned,"arrival");
            // Probe one neighbouring site only when the two classes overlap.
            // Both signs are referred to the same parent and same input order.
            if(best.margin()<=0.) {
                const auto parent=state;
                const int path=axon?1:2;
                if(!pathSearch.isEmpty()) {
                    for(const auto& candidate:P::arrivalProbes(parent,best)) {
                        test(candidate,"terminal-contrast");
                        if(best.margin()>0.)break;
                    }
                    if(best.margin()<=0. && pathSearch=="stem") {
                        // One change per probe at the same retained lengths.
                        const auto base=state;
                        auto candidate=base;
                        candidate.a.turnOn=.02;
                        test(candidate,"stem-threshold");
                        if(best.margin()<=0.) {
                            candidate=base;
                            candidate.a.gain=2.;
                            test(candidate,"stem-gain");
                        }
                    }
                } else if(axon) {
                    if(!test(P::adjacent(parent,path,-1),"previous") && best.margin()<=0.)
                        test(P::adjacent(parent,path,1),"next");
                } else {
                    if(P::canMove(parent,path,-1))test(P::moveContact(parent,path,-1),"previous");
                    if(best.margin()<=0. && P::canMove(parent,path,1))
                        test(P::moveContact(parent,path,1),"next");
                }
            }
            if(!axon && best.margin()<=0.) {
                const auto move=P::separatingMove(best);
                const auto origin=state;
                const int sign=move.step>0?1:-1;
                if(P::canMove(origin,move.path,sign) &&
                   test(P::moveContact(origin,move.path,sign),"contrast") &&
                   best.margin()<=0. && std::abs(move.step)>1 &&
                   P::canMove(origin,move.path,move.step))
                    test(P::moveContact(origin,move.path,move.step),"contrast-extension");
            }
            if(contactSearch) {
                const auto origin=state;
                const auto plan=P::directions(best);
                auto tried=[&](const P::State& trial) {
                    const auto request=presentationRequest(trial,anchor,false);
                    for(const auto& pass:history)
                        if(pass.toObject()["request"]==request)return true;
                    return false;
                };
                const bool first=P::canMove(origin,1,plan.sign[0]);
                const bool second=P::canMove(origin,2,plan.sign[1]);
                bool improved=false;
                auto probe=[&](const P::State& trial,const char* purpose) {
                    if(!tried(trial) && test(trial,purpose))improved=true;
                };
                // Singles and their joint move always have the same parent.
                if(first)probe(P::moveContact(origin,1,plan.sign[0]),"contact-length");
                if(second)probe(P::moveContact(origin,2,plan.sign[1]),"contact-site");
                if(first && second && (improved || plan.conflict)) {
                    const auto a=P::moveContact(origin,1,plan.sign[0]);
                    if(P::canMove(a,2,plan.sign[1]))
                        probe(P::moveContact(a,2,plan.sign[1]),
                              plan.conflict?"contact-conflict":"contact-pair");
                }
            }
            if(baseline==2) {
                const auto parent=state;
                if(!test(P::electrical(parent,-1),"decrease") && !axon)
                    test(P::electrical(parent,1),"increase");
            }
        }
        Require(history.size()==search.passes(),"packet_panel_history");
        QJsonObject score{{"initial_low",initial.bounds.low},{"initial_high",initial.bounds.high},
            {"low",best.bounds.low},{"high",best.bounds.high},{"limiter",best.bounds.lowerRow},
            {"weakest",best.bounds.upperRow},{"proposals",history.size()-1},
            {"first_contact",!axon},{"fixed_geometry",!plastic}};
        if(!pathSearch.isEmpty())score["path_search"]=pathSearch;
        if(shapeLevel) {
            // Separate the contribution of every change relative to the same
            // parent, including both ways of adding one physical contact.
            const auto base=presentationRequest(state,anchor,false);
            auto chosen=base;
            auto retained=best;
            int index=search.selectedPass();
            auto compare=[&](QJsonObject proposal,const char* purpose) {
                const auto trial=measureRequest(proposal,purpose);
                if(trial.margin()>retained.margin()) {
                    retained=trial;chosen=proposal;index=history.size()-1;
                }
            };
            const int tip=base["tip"].toInt(),site=base["site"].toInt(),length=base["length"].toInt();
            for(int step:{-1,1}) {
                if(tip+step<=length || tip+step>512)continue;
                auto q=base;q["tip"]=tip+step;
                compare(q,step<0?"shape-shorten":"shape-extend");
            }
            if(shapeLevel>=3) {
                auto q=base;q["topology"]="fork";compare(q,"shape-fork");
            }
            if(shapeLevel>=4) {
                auto q=base;q["topology"]="soma";compare(q,"shape-soma");
            }
            if(shapeLevel>=5) {
                auto q=base;q["extra_contact"]=site;compare(q,"shape-same");
                const int next=site+1<length ? site+1 : site-1;
                if(next>1 && next<length) {
                    q["extra_contact"]=next;compare(q,"shape-apart");
                }
            }
            score["shape_level"]=shapeLevel;score["parent"]=search.selectedPass();
            score["low"]=retained.bounds.low;score["high"]=retained.bounds.high;
            score["limiter"]=retained.bounds.lowerRow;score["weakest"]=retained.bounds.upperRow;
            score["proposals"]=history.size()-1;
            return {{"baseline",baseline},{"label_version",3},{"stability",score},
                {"edits",search.edits()+int(chosen!=base)},{"request",chosen},
                {"passes",history},{"selected",index},{"presentations",history.size()*trainingCount}};
        }
        return {{"baseline",baseline},{"label_version",3},{"stability",score},{"edits",search.edits()},
                {"request",presentationRequest(state,anchor,axon)},
                {"passes",history},{"selected",search.selectedPass()},{"presentations",history.size()*trainingCount}};
    }

    ShortPacket::Refined::Range range() const { return {refined.accept(),refined.reject()}; }
    L::Label classify(const Ticks& goal,const Ticks& row) const {
        return refined.active() ? ShortPacket::Refined::label(goal,row,range()) : L::label(goal,row,rule);
    }

    void readCalibration(const Ticks& goal,const QJsonObject& spec,bool axon) {
        Require(spec.size()==3+int(spec.contains("training"))+int(spec.contains("stem"))+
                             int(spec.contains("first_contact"))+int(spec.contains("fixed_geometry")) &&
                spec["version"]==QJsonValue(2) &&
                (spec["rule"]=="exact" || spec["rule"]=="tolerant"),"packet_calibration_schema");
        labelled=true;
        rule=spec["rule"]=="exact" ? L::Rule::Exact : L::Rule::Tolerant;
        if(spec.contains("training")) {
            const auto extra=Array(spec["training"]);
            Require(!extra.isEmpty() && extra.size()<=32,"packet_training_count");
            for(const auto& value:extra)options.additional.push_back(ReadTicks(Array(value)));
        }
        if(spec.contains("stem")) {
            const auto common=Object(spec["stem"]);
            Require(axon && common.size()==2,"packet_stem_override");
            options.customStem=true;
            options.stemSettings.gain=Number(common["gain"]);
            options.stemSettings.turnOn=Number(common["turn_on"]);
        }
        if(spec.contains("first_contact")) {
            Require(!axon && spec["first_contact"]==QJsonValue(true),"packet_first_contact");
            options.firstContact=true;
        }
        // The panel, the search and the graph of the refined modes are not
        // compatible with the additional options of the previous ones.
        Require(!refined.active() || (spec.size()==3 && rule==L::Rule::Tolerant),"packet_refined_calibration");
        const auto generated=refined.hardPanel ? ShortPacket::Refined::hardPanel(goal,range()) :
                                                 L::trainingPanel(goal,rule,options);
        if(spec.contains("fixed_geometry")) {
            Require(spec["fixed_geometry"]==QJsonValue(true) && !options.customStem && !options.firstContact,
                    "packet_fixed_control");
            options.fixedGeometry=true;
        }
        auto add=[&](Ticks row,L::Label expected,const char* role) {
            Require(std::find(panel.begin(),panel.end(),row)==panel.end(),"packet_duplicate");
            panel.push_back(row);
            labels.push_back(expected);
            examples.append(QJsonObject{{"ticks",PacketNumbers(row)},{"label",ClassName(expected)},{"role",role}});
        };
        for(const auto& item:generated.rows)add(item.ticks,item.expected,"train");
        trainingCount=int(panel.size());
        for(const auto& item:generated.skipped)
            skipped.append(QJsonObject{{"ticks",PacketNumbers(item.ticks)},{"reason",item.reason}});
        const auto rows=Array(spec["rows"]);
        Require(!rows.isEmpty() && rows.size()<=64,"packet_calibration_count");
        for(const auto& value:rows) {
            const auto entry=Object(value);
            auto row=ReadTicks(Array(entry["ticks"]));
            const auto expected=classify(goal,row);
            Require(entry.size()==2 && entry["label"]==ClassName(expected),"packet_calibration_class");
            if(refined.active() && std::find(panel.begin(),panel.end(),row)!=panel.end()) {
                skipped.append(QJsonObject{{"ticks",PacketNumbers(row)},{"reason","training"}});
                continue;
            }
            add(row,expected,"calibration");
        }
    }

    // A close pair joins the training part. The same input is not measured
    // twice: a waiting calibration row gives way to it.
    void extendTraining(const Ticks& goal,const Ticks& row) {
        Require(classify(goal,row)==L::Label::Negative,"packet_refined_pair");
        const auto last=panel.begin()+trainingCount;
        Require(std::find(panel.begin(),last,row)==last,"packet_duplicate");
        const auto same=std::find(last,panel.end(),row);
        if(same!=panel.end()) {
            const int at=int(same-panel.begin());
            skipped.append(QJsonObject{{"ticks",PacketNumbers(row)},{"reason","training"}});
            panel.erase(same);
            labels.erase(labels.begin()+at);
            examples.removeAt(at);
        }
        panel.insert(panel.begin()+trainingCount,row);
        labels.insert(labels.begin()+trainingCount,L::Label::Negative);
        examples.insert(trainingCount,QJsonObject{{"ticks",PacketNumbers(row)},
            {"label",ClassName(L::Label::Negative)},{"role","train"}});
        ++trainingCount;
    }

    QJsonObject refinedRequest(const ShortPacket::Refined::Structure& s,const Ticks& goal,bool axon) const {
        if(axon) {
            auto state=ShortPacket::Presentation::initial(true);
            state.a.gain=options.stemSettings.gain;
            for(int i=0;i<4;++i)state.a.delays[i]=s.place[i];
            auto request=PacketFit::baselineRequest(state,goal,true,.99);
            if(refined.direct)request["common_segment"]=false;
            if(s.section>1)request["section"]=s.section;
            return request;
        }
        QJsonArray sections,synapses;
        for(int i=0;i<4;++i) {
            sections.append(s.place[i]);
            synapses.append(s.synapses[i]);
        }
        return {{"ticks",PacketNumbers(goal)},{"sections",sections},{"synapses",synapses},
                {"dendrites",refined.scheme==ShortPacket::Refined::Independent ? 4 : 1},{"threshold",.99}};
    }

    // Every decision follows a presentation of the panel to the network.
    // Nothing is computed from the equations of the receiver.
    QJsonObject fitRefined(UNet& owner,bool axon,const Ticks& goal) {
        namespace P=ShortPacket::Presentation;
        namespace N=ShortPacket::Refined;
        QJsonArray history,added;
        int shown=0,edits=0;
        // Rebuilt for every structure, kept for a repeated measurement of it.
        std::unique_ptr<Session> probe;
        QJsonObject wired;
        auto show=[&](const QJsonObject& request,const Ticks& row) {
            if(!probe || wired!=request) {
                probe=std::make_unique<Session>();
                probe->prepare(owner);
                probe->baseline=baseline;
                probe->options=options;
                probe->refined=refined;
                if(axon)probe->stemGraph(request);else probe->dendriteGraph(request);
                wired=request;
            }
            const auto observation=probe->present(row,axon);
            observation.validate(axon);
            Require(std::equal(row.begin(),row.end(),observation.input.begin()),"packet_refined_input");
            ++shown;
            return observation;
        };
        P::Epoch arrivals;
        auto measure=[&](const N::Structure& s,const char* purpose) {
            const auto request=refinedRequest(s,goal,axon);
            N::Pass pass;
            pass.structure=s;
            pass.index=history.size();
            arrivals=P::Epoch{};
            for(int j=0;j<trainingCount;++j) {
                const auto x=show(request,panel.at(j));
                const auto expected=labels.at(j);
                std::array<int,3> lag{};
                for(int i=0;i<3;++i)lag[i]=x.input.back()-x.input[i];
                pass.add(j,lag,expected,x.early,expected==L::Label::Negative ? std::max(x.late,x.tail) : x.late);
                if(axon)arrivals.add(x,expected,true);
            }
            QJsonArray place,synapses;
            for(int i=0;i<4;++i){place.append(s.place[i]);synapses.append(s.synapses[i]);}
            QJsonObject record{{"purpose",QLatin1String(purpose)},{"place",place},{"synapses",synapses},
                {"low",pass.bounds.low},{"high",pass.bounds.high},{"score",pass.margin()},
                {"lower_row",pass.bounds.lowerRow},{"upper_row",pass.bounds.upperRow},{"rows",trainingCount}};
            if(refined.section)record["section"]=s.section;
            history.append(record);
            return pass;
        };
        N::Trainer trainer;
        trainer.kind=axon ? N::Kind::Axon : refined.scheme==N::Independent ? N::Kind::Independent : N::Kind::Common;
        trainer.settings=refined;
        trainer.measure=measure;
        trainer.scan=[&](const N::Pass& pass) {
            const auto request=refinedRequest(pass.structure,goal,axon);
            const std::vector<Ticks> training(panel.begin(),panel.begin()+trainingCount);
            const Ticks* strongest=nullptr;
            double peak=pass.bounds.low;
            const auto pairs=N::closePairs(goal,training,range());
            for(const auto& row:pairs) {
                const auto x=show(request,row);
                const double value=std::max({x.early,x.late,x.tail});
                if(value>peak){peak=value;strongest=&row;}
            }
            if(!strongest)return false;
            extendTraining(goal,*strongest);
            added.append(PacketNumbers(*strongest));
            return true;
        };
        N::Trainer::Result result;
        if(axon) {
            // Arrival alignment and one adjacent length, as in the previous search.
            auto state=P::initial(true);
            auto structure=[](const P::State& s) {
                N::Structure r;
                for(int i=0;i<4;++i)r.place[i]=s.a.delays[i];
                return r;
            };
            auto best=measure(structure(state),"initial");
            auto test=[&](const P::State& trial,const char* purpose) {
                const auto pass=measure(structure(trial),purpose);
                if(pass.margin()<=best.margin())return false;
                best=pass;state=trial;
                return true;
            };
            const auto aligned=P::align(state,arrivals);
            if(refined.aligned()) {
                const auto lengths=structure(aligned).place;
                if(!refined.section)result=trainer.axon(lengths);
                else {
                    // Every section starts from the same panel and keeps its own pairs.
                    struct Trial {
                        N::Trainer::Result result;
                        std::vector<Ticks> panel;
                        std::vector<L::Label> labels;
                        QJsonArray examples,skipped,added;
                        int count=0;
                    };
                    const Trial origin{{},panel,labels,examples,skipped,added,trainingCount};
                    const auto restore=[&](const Trial& t) {
                        panel=t.panel;labels=t.labels;examples=t.examples;
                        skipped=t.skipped;added=t.added;trainingCount=t.count;
                    };
                    std::map<int,Trial> trials;
                    const int chosen=N::chooseWidth(refined.accept(),[&](int i) {
                        restore(origin);
                        const auto found=trainer.axon(lengths,N::Widths[i].section);
                        trials[i]={found,panel,labels,examples,skipped,added,trainingCount};
                        return found.best.margin();
                    });
                    restore(trials.at(chosen));
                    result=trials.at(chosen).result;
                    result.variants=int(trials.size());
                }
            } else {
            if(P::layout(aligned)!=P::layout(state))test(aligned,"arrival");
            if(best.margin()<=0.) {
                const auto parent=state;
                if(!test(P::adjacent(parent,1,-1),"previous") && best.margin()<=0.)
                    test(P::adjacent(parent,1,1),"next");
            }
            result=trainer.axon(best.structure.place);
            }
        } else {
            std::vector<L::Example> training;
            for(int j=0;j<trainingCount;++j)training.push_back({panel[j],labels[j]});
            result=trainer.dendrites(N::sections(training));
        }
        const auto& best=result.best;
        const auto first=Object(history[0]);
        for(int i=0;i<4;++i)edits+=int(Array(first["place"])[i].toInt()!=best.structure.place[i]);
        QJsonObject score{{"initial_low",first["low"]},{"initial_high",first["high"]},
            {"low",best.bounds.low},{"high",best.bounds.high},{"limiter",best.bounds.lowerRow},
            {"weakest",best.bounds.upperRow},{"proposals",history.size()-1}};
        if(options.customStem)score["custom_stem"]=true;
        return {{"baseline",baseline},{"label_version",2},{"stability",score},{"edits",edits},
                {"request",refinedRequest(best.structure,goal,axon)},{"added",added},
                {"variants",result.variants},{"passes",history},{"selected",best.index},{"presentations",shown}};
    }
    // The saved classifier carries the pairs found during its training.
    void restoreRefined(const Ticks& goal,bool axon) {
        const auto added=Array(fitted["added"]);
        Require(added.size()<=ShortPacket::Refined::Rounds*5 && (refined.hardPanel || added.isEmpty()),
                "packet_refined_added");
        for(const auto& row:added)extendTraining(goal,ReadTicks(Array(row)));
        const auto passes=Array(fitted["passes"]);
        const int chosen=int(Count(fitted["selected"],0,refined.section ? 8191 : 1023));
        Require(chosen<passes.size(),"packet_refined_selection");
        const auto pass=Object(passes[chosen]);
        ShortPacket::Refined::Structure s;
        const auto place=Array(pass["place"]),synapses=Array(pass["synapses"]);
        Require(place.size()==4 && synapses.size()==4,"packet_refined_selection");
        for(int i=0;i<4;++i) {
            s.place[i]=int(Count(place[i],1,ShortPacket::Refined::MaximumLinks));
            s.synapses[i]=int(Count(synapses[i],1,4));
        }
        if(refined.section)s.section=int(Count(pass["section"],1,ShortPacket::Refined::LastCounted));
        Require(refinedRequest(s,goal,axon)==Object(fitted["request"]),"packet_refined_selection");
    }

    int samplesPerWindow() const {
        return labelled && pass!=3 ? ShortPacket::DevelopmentSamples : ShortPacket::Samples;
    }
    // Frozen inference only. Labels, target roles and matching rules stay on
    // the reader node. One row is one continuous run without interior resets.
    std::vector<ShortPacket::Limits::Events> physicalInputs;
    bool physicalFormat=false;
    bool formatLocked=false;

    // Export an isolated reconstruction after confirmation. The working
    // model must survive downstream serialization and I/O failures.
    void exportGraph(const std::string& directory,double threshold) {
        // Historical grouped receivers can be checked in a plain project too.
        // The fit has already validated each bank and the number of driven synapses.
        const bool groups=!transferRevision.isEmpty() ||
            (branch && baseline==9 && fitted["request"].toObject().contains("branch_counts"));
        Require((labelled && (baseline==1 || baseline==2)) || groups,"packet_export_family");
        const QDir folder(QString::fromStdString(directory));
        Require(folder.exists() && !folder.exists("network"),"packet_export_directory");
        QTemporaryDir stage(folder.filePath(".packet-XXXXXX"));
        Require(stage.isValid(),"packet_export_stage");
        if(branch) {
            Require(!neuron->GetOwner() && !dataset->GetOwner(),"packet_export_branch_owner");
            model->DelComponent("TrainingOwner");
            Require(model->GetNumComponents()==0,"packet_export_learner");
            UEPtr<UContainer> input=dataset,receiver=neuron;
            Require(model->AddComponent(input)!=ForbiddenId &&
                    model->AddComponent(receiver)!=ForbiddenId,"packet_export_attach");
        }
        zone->Threshold=threshold;
        dataset->MaxSpikesPerFeature=1;
        dataset->MatrixData=MDMatrix<double>(1,1,-1.);
        Require(dataset->Build() && zone->Threshold.GetData()==threshold,"packet_export_settings");
        source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Require(bool(source),"packet_export_source");
        QJsonObject manifest{{"frequency",20000},{"threshold",threshold},
            {"dataset",QString::fromStdString(dataset->GetLongName(model.Get()))},
            {"source",QString::fromStdString(source->GetLongName(model.Get()))},
            {"receiver",QString::fromStdString(neuron->GetLongName(model.Get()))}};
        if(!paths.empty()) {
            // Without the common segment the branches start from the source. The
            // segment stays in the graph but drives nothing.
            if(!refined.direct)manifest["stem"]=QString::fromStdString(stem->GetLongName(model.Get()));
            QJsonArray wiring;
            for(const auto& path:paths) {
                QJsonArray nodes;
                for(const auto& delay:{path.delay1,path.delay2})
                    nodes.append(QJsonObject{{"path",QString::fromStdString(delay->GetLongName(model.Get()))},
                                              {"links",delay->UnitLinkCount()}});
                QJsonObject record{{"delays",nodes},
                     {"contact",QString::fromStdString(path.contact->GetLongName(model.Get()))}};
                if(path.contacts.size()>1) {
                    QJsonArray contacts;
                    for(const auto& contact:path.contacts)
                        contacts.append(QString::fromStdString(contact->GetLongName(model.Get())));
                    record["contacts"]=contacts;
                }
                wiring.append(record);
            }
            manifest["paths"]=wiring;
        }
        auto write=[&](const QString& name,const QByteArray& data) {
            QFile out(stage.filePath(name));
            Require(out.open(QIODevice::WriteOnly|QIODevice::NewOnly) &&
                    out.write(data)==data.size() && out.flush(),"packet_export_write");
        };
        for(bool parameters:{false,true}) {
            USerStorageXML xml;
            std::string bytes;
            Require(xml.Create(parameters?"SaveProperties":"Save") &&
                    xml.SetNodeAttribute("ModelName",model->GetName()) &&
                    (parameters?model->SaveComponentProperties(&xml,ptPubParameter):
                                model->SaveComponent(&xml,true,ptPubParameter)) &&
                    xml.Save(bytes) && !bytes.empty(),"packet_export_xml");
            write(parameters?"Parameters_00.xml":"Model_00.xml",QByteArray::fromStdString(bytes));
        }
        write("connections.json",QJsonDocument(manifest).toJson());
        Require(QDir().rename(stage.path(),folder.filePath("network")),"packet_export_commit");
        stage.setAutoRemove(false);
    }

    void readInputs(const Ticks* diagnostic) {
        const auto doc=QJsonDocument::fromJson(QByteArray::fromStdString(inputs));
        const bool requested=doc.isObject();
        Require(!formatLocked || physicalFormat==requested,"packet_trace_format_changed");
        physicalFormat=requested;
        physicalInputs.clear();
        if(!requested){
            panel=inputs.empty()?std::vector<Ticks>{}:PanelRows(inputs,diagnostic);
            return;
        }
        const auto object=doc.object();
        Require(object.size()==2 && object["version"]==QJsonValue(2),"packet_input_version");
        const auto rows=Array(object["windows"]);
        Require(!rows.empty() && rows.size()<=1024,"packet_panel");
        for(const auto& row:rows) {
            const auto values=Array(row);
            Require(!values.empty() && values.size()<=ShortPacket::Limits::MaxEvents,"packet_input_size");
            ShortPacket::Limits::Events events;
            for(const auto& value:values)
                events.push_back(int(Count(value,1,ShortPacket::Samples-ShortPacket::Limits::Width-1)));
            Require(ShortPacket::Limits::physical(events),"packet_input_edges");
            physicalInputs.push_back(std::move(events));
        }
        panel.clear();
    }

    int windowCount() const {
        return int(physicalFormat ? physicalInputs.size() : panel.size());
    }
    std::array<double,16> foils{};
    double early=0,late=0,maximum=0;
    int tick=0,index=0,pass=0,onsets=0,confirmed=-1;
    bool high=false,pulse=false;
    std::uint64_t marker=0;

    // Optional raw observation. One exclusive file per session, including
    // incomplete runs. Only a flushed, full window may be used for scoring.
    std::unique_ptr<QTemporaryFile> trace;
    std::unique_ptr<QDataStream> samples;
    void startTrace(const std::string& directory,const QJsonObject& request){
        formatLocked=true;
        if(directory.empty())return;
        const QDir folder(QString::fromStdString(directory));
        Require(folder.exists(),"packet_trace_directory");
        trace=std::make_unique<QTemporaryFile>(folder.filePath("packet-XXXXXX.raw"));
        Require(trace->open(),"packet_trace_open");
        // Qt can keep a Linux temporary file anonymous until its name is requested.
        Require(!trace->fileName().isEmpty(),"packet_trace_name");
        trace->setAutoRemove(false);
        const auto revision=!transferRevision.isEmpty() ? transferRevision : branch ? QString::fromStdString(branch->modelRevision) :
            NmsdkTools::IdentifyModel(model.Get())["sha256"].toString();
        Require(revision.size()==64,"packet_trace_identity");
        QJsonObject header{{"version",1},{"request",request},{"revision",revision},
                                 {"frequency",20000},{"samples",ShortPacket::Samples}};
        // v2 belongs to the historical C17R instrument. v3 records every
        // interval preceded by its count (qint32), including insertions.
        if(physicalFormat)header["version"]=3;
        if(labelled && pass!=3) {
            header["version"]=4;
            header["samples"]=samplesPerWindow();
            header["examples"]=examples;
            header["skipped"]=skipped;
        }
        const auto bytes=QJsonDocument(header).toJson(QJsonDocument::Compact)+'\n';
        Require(trace->write(bytes)==bytes.size() && trace->flush(),"packet_trace_header");
        samples=std::make_unique<QDataStream>(trace.get());
        samples->setByteOrder(QDataStream::BigEndian);
        samples->setFloatingPointPrecision(QDataStream::DoublePrecision);
    }

    ~Session(){
        paths.clear();stem=0;active=0;
        source=0;zone=0;dataset=0;neuron=0;
        branch.reset();
        if(environment && environment->GetModel()){
            if(model)model->BreakLinks();
            environment->DestroyModel();
        }
    }
    void prepare(UNet& outer) {
        storage=outer.GetStorage();
        environment=new UEnvironment;
        Require(storage && environment->SetLogger(outer.GetEnvironment()->GetLogger()) &&
                environment->SetStorage(storage.Get()),"packet_storage");
        environment->SetUseIndTimeStepFlag(false);
        environment->Init();
        Require(environment->CreateModel("NModel"),"packet_network");
        model=dynamic_pointer_cast<UNet>(environment->GetModel());
        Require(bool(model),"packet_net");
        model->SetGlobalTimeStep(20000);
        environment->GetTime().SetTime(0);
    }
    void stemGraph(const QJsonObject& request) {
        PacketGraphs::ConfigureStem(model,PacketGraphs::Profile("stem"),request,.99,
            [&](AxoneArborBindings& arbor,auto common,const auto& lines,const auto&){
                if(baseline) {
                    stem=common;paths=lines;active=paths.at(0).first;
                }
                dataset=arbor.dataset;
                neuron=arbor.receivers.front().receiver;
                zone=neuron->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
            },options.customStem || pathSearch=="stem" ||
              ((baseline==3 || baseline==6 || baseline==7 || baseline==19) && fitted["collision"].toInt()>0),
              refined.gain!=0 ? 1.4 : 1.6);
        applyReceiver(request,true);
    }
    // Build the physical contacts before the first window. Five possible
    // locations share the same generator, which always emits four pulses.
    QString transferRevision;
    void transferGraph(const QJsonObject& proposal,int selected) {
        using namespace ShortPacket;
        Transfer::Layout b{int(Count(proposal["site"],3,512)),
                           int(Count(proposal["length"],6,512)),0,
                           int(Count(proposal["moved"],1,8)),selected==15?8:4};
        const double direction=Number(proposal["direction"]);
        Require(std::abs(direction)==1 && Number(proposal["resistance"])==b.nominal(),
                "packet_transfer_parameters");
        b.direction=int(direction);
        if(selected==16)b.middleMoved=int(Count(proposal["middle_moved"],1,3));
        b.validate();
        buildGroups(proposal,b,b.moved==b.units ? 0 : b.site+b.direction);
    }
    NativeModelSpec receiverSpec(const QJsonArray& numbers) {
        const auto doc=PacketGraphs::InitialBranch(numbers);
        for(const auto& item:doc["profile_archives"].toArray()) {
            auto profile=item.toObject();
            NmsdkTools::PrepareModelArchive(profile,storage,environment,
                profile["metadata"].toObject()["implementation_id"].toString());
        }
        const auto config=DecodeConfiguredNativeTraining(Object(doc["configuration"]));
        Require(config.model.branch && config.model.inputs.size()==4 && config.model.initialIsi.size()==4,
                "packet_transfer_spec");
        return config.model;
    }
    void adoptReceiver() {
        neuron=model->GetComponentL<NPulseNeuron>("Neuron",true);
        dataset=model->GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
        Require(neuron && dataset,"packet_transfer_children");
        zone=neuron->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
        source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Require(zone && source,"packet_transfer_source");
    }
    void identifyReceiver() {
        const auto assessment=AssessNativeIntegration(neuron,source->Amplitude.GetData());
        Require(assessment.valid,assessment.reason.c_str());
        auto id=NmsdkTools::IdentifyModel(neuron,{{&source->Output,"burst"}});
        transferRevision=id["sha256"].toString();
        Require(id["valid"].toBool() && transferRevision.size()==64,"packet_transfer_identity");
    }
    // One synapse bank per pulse. Either all of them share one dendrite, or
    // each has its own dendrite, ending at the bank, and its own soma section.
    void dendriteGraph(const QJsonObject& proposal) {
        namespace N=ShortPacket::Refined;
        const auto sections=Array(proposal["sections"]),synapses=Array(proposal["synapses"]);
        const int dendrites=int(Count(proposal["dendrites"],1,4));
        const bool independent=refined.scheme==N::Independent;
        Require(proposal.size()==5 && sections.size()==4 && synapses.size()==4 &&
                dendrites==(independent ? 4 : 1),"packet_refined_request");
        N::Structure s;
        for(int i=0;i<4;++i) {
            s.place[i]=int(Count(sections[i],1,N::MaximumSection));
            s.synapses[i]=int(Count(synapses[i],1,4));
        }
        Require(N::valid(s,independent ? N::Kind::Independent : N::Kind::Common),"packet_refined_request");
        auto spec=receiverSpec(Array(proposal["ticks"]));
        const double nominal=86e6;
        spec.branch=!independent;
        spec.inputs.clear();
        spec.allocatedCableLengths.clear();
        for(int i=0;i<4;++i) {
            spec.inputs.push_back({s.place[i],s.synapses[i],nominal});
            if(independent || !i)spec.allocatedCableLengths.push_back(s.place[i]);
        }
        const auto built=ConstructNativeLearnerModel(*model,spec);
        Require(built.status==NativeModelBuildStatus::Constructed,built.reason.c_str());
        adoptReceiver();
        Require(neuron->NumSomaMembraneParts.GetData()==dendrites &&
                neuron->UseAverageDendritesPotential.GetData(),"packet_refined_soma");
        // Passive sections keep an idle synapse. Only driven ones are counted.
        for(int d=0;d<dendrites;++d)for(int j=1;j<=s.place[d];++j) {
            auto section=neuron->GetComponentL<NPulseMembrane>(
                "Dendrite"+std::to_string(d+1)+"_"+std::to_string(j),true);
            Require(bool(section),"packet_refined_section");
            int driven=0,expected=0;
            for(int k=1;k<=section->NumExcitatorySynapses.GetData();++k) {
                auto syn=section->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
                Require(bool(syn),"packet_refined_synapse");
                const auto drivers=syn->Input.GetDataSources();
                if(drivers.empty())continue;
                Require(drivers.size()==1 && drivers.front()==&source->Output &&
                        syn->Resistance.GetData()==nominal && syn->GetTimeStep()==20000,"packet_refined_synapse");
                ++driven;
            }
            for(int i=0;i<4;++i)if((independent ? i==d : true) && s.place[i]==j)expected+=s.synapses[i];
            Require(driven==expected,"packet_refined_count");
        }
        identifyReceiver();
    }
    template<class Geometry>
    void buildGroups(const QJsonObject& proposal,const Geometry& b,int extra) {
        const auto ticks=ReadTicks(Array(proposal["ticks"]));
        auto spec=receiverSpec(PacketNumbers(ticks));
        spec.inputs.clear();
        spec.allocatedCableLengths={b.end()};
        const double nominal=b.nominal();
        for(int j=b.end();j>=1;--j)if(b.count(j) && j!=extra)
            spec.inputs.push_back({j,b.count(j),nominal});
        // The builder uses one slot per stimulus. Two identical slots
        // on a shared attachment refer to a single physical bank.
        if((baseline==17 || baseline==18 || baseline==19 || baseline==21) && spec.inputs.size()==3 && !extra)
            spec.inputs.push_back(spec.inputs.back());
        Require(spec.inputs.size()==4,"packet_transfer_slots");
        const auto built=ConstructNativeLearnerModel(*model,spec);
        Require(built.status==NativeModelBuildStatus::Constructed,built.reason.c_str());
        adoptReceiver();
        auto membrane=[&](int j) {
            auto m=neuron->GetComponentL<NPulseMembrane>("Dendrite1_"+std::to_string(j),true);
            Require(bool(m),"packet_transfer_section");
            return m;
        };
        if(extra) {
            auto m=membrane(extra);
            m->NumExcitatorySynapses=b.count(extra);
            m->Build();
            for(int i=1;i<=b.count(extra);++i) {
                auto syn=m->template GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(i),true);
                Require(syn && syn->Input.GetDataSources().empty(),"packet_transfer_not_free");
                syn->Resistance=nominal;
                int slot=0;
                source->Connect(syn.Get(),"Output","Input",slot,true);
            }
        }
        neuron->Init();
        int count=0;
        for(int j=1;j<=b.end();++j) {
            auto m=membrane(j);
            const int n=m->NumExcitatorySynapses.GetData();
            int driven=0;
            for(int i=1;i<=n;++i) {
                auto syn=m->template GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(i),true);
                Require(bool(syn),"packet_transfer_contact");
                const auto drivers=syn->Input.GetDataSources();
                if(drivers.empty())continue;
                Require(drivers.size()==1 && drivers.front()==&source->Output &&
                        syn->Resistance.GetData()==nominal && syn->GetTimeStep()==20000,
                        "packet_transfer_contact_profile");
                ++driven;
            }
            Require(driven==b.count(j),"packet_transfer_count");
            count+=driven;
        }
        Require(count==3*b.units,"packet_transfer_total");
        identifyReceiver();
    }
    // Separate the two distal contacts from the driven intermediate section.
    // The added cable is passive. The number and depth of contacts, source,
    // common soma, output zone and integration step remain unchanged.
    void separatePaths(const QJsonObject& proposal) {
        const int tip=int(Count(proposal["tip"],4,512));
        const int split=int(Count(proposal["site"],2,tip-2));
        Count(proposal["length"],split+1,tip-1);
        const int join=proposal["topology"]=="soma"?0:1;
        Require((!join || proposal["topology"]=="fork") &&
                proposal["middle_contacts"]==QJsonValue(1) &&
                Number(proposal["middle_scale"])==1 && Number(proposal["distal_scale"])==1 &&
                Number(proposal["resistance"])==86e6 &&
                neuron->NumSomaMembraneParts.GetData()==1 && neuron->UseAverageDendritesPotential.GetData(),
                "packet_fork_settings");
        auto name=[](int depth,bool side=false)->std::string {
            return depth ? std::string(side?"Dendrite2_":"Dendrite1_")+std::to_string(depth) : "Soma1";
        };
        auto channel=[&](const std::string& n) {
            auto c=neuron->GetComponentL<NPulseChannel>(n,true);
            Require(bool(c),"packet_fork_channel");
            return c;
        };
        neuron->StructureBuildMode=0;
        Require(neuron->StructureBuildMode.GetData()==0,"packet_fork_mode");
        for(int i=split;i>join;--i) {
            auto existing=neuron->GetComponentL<NPulseMembrane>(name(i),true);
            Require(existing && !neuron->GetComponent(name(i,true),true),"packet_fork_collision");
            auto side=neuron->AddMissingComponent<NPulseMembrane>(name(i,true),
                                        storage->FindClassName(existing->GetClass()));
            Require(side && side->BuildForWiring(),"packet_fork_section");
            side->SetActivity(true);
            if(!side->IsInit())side->Init();
            for(const std::string suffix:{".ExcChannel",".InhChannel"}) {
                auto src=channel(name(i)+suffix),dst=channel(name(i,true)+suffix);
                dst->Capacity=src->Capacity.GetData();
                dst->Resistance=src->Resistance.GetData();
                dst->UseAveragePotential=src->UseAveragePotential.GetData();
                Require(dst->Capacity.GetData()==src->Capacity.GetData() &&
                        dst->Resistance.GetData()==src->Resistance.GetData(),"packet_fork_passive");
            }
        }
        auto senders=[&](const std::string& target) {
            auto c=channel(target);
            std::vector<UCItem> all;
            c->GetCItem("ChannelInputs",all);
            std::set<std::string> result;
            for(const auto& item:all) {
                Require(item.Item && item.Name=="Output","packet_fork_sender");
                result.insert(item.Item->GetLongName(neuron.Get()));
            }
            Require(result.size()==all.size() && all.size()==c->ChannelInputs.GetDataSources().size(),
                    "packet_fork_duplicate");
            return result;
        };
        for(const std::string suffix:{".ExcChannel",".InhChannel"}) {
            auto path=[&](int depth,bool side=false){return name(depth,side)+suffix;};
            const std::string generator=suffix==".ExcChannel"?"NegGenerator":"PosGenerator";
            const auto upper=path(split+1),lower=path(split);
            Require(senders(lower)==std::set<std::string>{upper} &&
                    neuron->BreakLink(upper,"Output",lower,"ChannelInputs") && senders(lower).empty(),
                    "packet_fork_detach");
            Require(neuron->CreateLink(generator,"Output",lower,"ChannelInputs") &&
                    senders(lower)==std::set<std::string>{generator},"packet_fork_rest");
            for(int i=split;i>=join;--i) {
                const auto from=i==split ? upper : path(i+1,true);
                const auto to=path(i,i!=join);
                std::set<std::string> expected;
                if(i==join)expected.insert(path(i+1));
                Require(senders(to)==expected && neuron->CreateLink(from,"Output",to,"ChannelInputs"),
                        "packet_fork_connect");
                expected.insert(from);
                Require(senders(to)==expected,"packet_fork_connectivity");
            }
        }
        int index=0;
        auto place=[&](const std::string& label) {
            neuron->SetComponentPosition(label,index);
            auto component=neuron->GetComponentByIndex(index++);
            Require(component && component->GetName()==label,"packet_fork_order");
        };
        for(int i=tip;i>split;--i)place(name(i));
        for(int i=split;i>join;--i)place(name(i,true));
        for(int i=split;i>=0;--i)place(name(i));
        place("LTZone");
        Require(neuron->Build(),"packet_fork_build");
        neuron->Init();
        Require(!neuron->UseElementDefaults.GetData() && !neuron->StructureBuildMode.GetData() &&
                neuron->UseAverageDendritesPotential.GetData(),"packet_fork_defaults");
        for(int i=split;i>join;--i) {
            for(const std::string suffix:{".ExcChannel",".InhChannel"}) {
                auto src=channel(name(i)+suffix),dst=channel(name(i,true)+suffix);
                Require(dst->Capacity.GetData()==src->Capacity.GetData() &&
                        dst->Resistance.GetData()==src->Resistance.GetData() &&
                        dst->FBResistance.GetData()==src->FBResistance.GetData() &&
                        dst->RestingResistance.GetData()==src->RestingResistance.GetData() &&
                        dst->UseAveragePotential.GetData()==src->UseAveragePotential.GetData() &&
                        dst->UseAverageSynapsis.GetData()==src->UseAverageSynapsis.GetData() &&
                        dst->Type.GetData()==src->Type.GetData(),"packet_fork_readback");
            }
        }
        const auto id=NmsdkTools::IdentifyModel(neuron,{{&source->Output,"burst"}});
        if(!id["valid"].toBool()) {
            const auto issues=QJsonDocument(id["diagnostics"].toArray()).toJson(QJsonDocument::Compact);
            throw std::invalid_argument("packet_fork_identity "+issues.left(384).toStdString());
        }
        Require(id["sha256"].toString().size()==64,"packet_fork_revision");
        branch->modelRevision=id["sha256"].toString().toStdString();
    }
    void branchGraph(const QJsonObject& proposal) {
        const auto document=PacketGraphs::InitialBranch(Array(proposal["ticks"]));
        auto configuration=Object(document["configuration"]);
        // End the controller before its first search group, as for a cold snapshot.
        auto measurement=configuration["composite_measurement"].toObject();
        measurement["maximum_total_primary_bytes"]=1;
        configuration["composite_measurement"]=measurement;
        const auto implementation=document["implementation_id"].toString().toStdString();
        const auto recognition=PacketGraphs::BuildBranch(document,DecodeConfiguredNativeTraining(configuration),
                                                         proposal,storage,environment,model);
        branch=PrepareNativeFrozenPhysicalModelData(recognition,storage,environment,implementation);
        neuron=branch->neuron;
        dataset=branch->dataset;
        zone=neuron->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
        source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Require(zone && source,"packet_branch_graph");
        if(proposal.contains("extra_contact")) {
            const int site=proposal["site"].toInt(),length=proposal["length"].toInt();
            const int extra=int(Count(proposal["extra_contact"],2,length-1));
            Require(shapeLevel==5 && std::abs(site-extra)<=1 && !proposal.contains("topology") &&
                    proposal["middle_contacts"]==QJsonValue(1) && Number(proposal["resistance"])==86e6,
                    "packet_extra_site");
            AddNativeBranchContact(*neuron,*dataset,extra,int(extra==site),86e6);
            const auto integration=AssessNativeIntegration(neuron,source->Amplitude.GetData());
            Require(integration.valid,integration.reason.c_str());
            const auto id=NmsdkTools::IdentifyModel(neuron,{{&source->Output,"burst"}});
            Require(id["valid"].toBool() && id["sha256"].toString().size()==64,"packet_extra_identity");
            branch->modelRevision=id["sha256"].toString().toStdString();
        }
        if(proposal.contains("topology"))separatePaths(proposal);
        applyReceiver(proposal,false);
    }
    void begin(const Ticks& ticks,double threshold){
        MDMatrix<double> matrix;
        if(physicalFormat) {
            const auto& row=physicalInputs.at(index);
            const int count=int(row.size());
            // MatrixData has exactly NumSamples * MaxSpikesPerFeature rows.
            if(int(dataset->MaxSpikesPerFeature)!=count)dataset->MaxSpikesPerFeature=count;
            matrix.Assign(count,1,0.);
            for(int i=0;i<count;++i)
                matrix(i,0)=double(row[i]-(i?row[i-1]:0))/ShortPacket::Limits::Frequency;
        }else{
            matrix.Assign(4,1,0.);
            for(int i=0;i<4;++i)
                matrix(i,0)=ticks[i]<0 ? -1. : (ticks[i]-(i?ticks[i-1]:0))/20000.;
        }
        environment->GetTime().SetTime(0);
        zone->Threshold=threshold;
        dataset->MatrixData=matrix;
        Require(dataset->Build(),"packet_dataset_build");
        if(branch || !transferRevision.isEmpty()){
            dataset->Init();neuron->Init();dataset->Reset();neuron->Reset();
            dataset->Delay=1.5001;dataset->AdvanceSampleAfterBurst=false;dataset->StateGeneration=2;
        }else{
            model->Init();model->Reset();
        }
        source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Require(source && zone->Threshold.GetData()==threshold && zone->GetTimeStep()==20000,
                "packet_physics");
        if(samples){
            *samples << qint32(pass) << qint32(index) << zone->Threshold.GetData();
            const auto& data=dataset->MatrixData.GetData();
            if(physicalFormat) {
                const int count=int(physicalInputs.at(index).size());
                Require(data.GetRows()==count && data.GetCols()==1,"packet_trace_shape");
                *samples << qint32(count);
                for(int i=0;i<count;++i)*samples << data(i,0);
            }else{
                Require(data.GetRows()==4 && data.GetCols()==1,"packet_trace_shape");
                for(int i=0;i<4;++i)*samples << data(i,0);
            }
        }
        before=after=-std::numeric_limits<double>::infinity();
        maximum=0;high=pulse=false;onsets=0;events=QJsonArray{};
        origin=matchTick=-1;firstPotentials={};matched=false;
    }

    void evaluate(Result& r){
        const Ticks pattern=physicalFormat ? Ticks{} : panel.at(index);
        if(!tick)begin(pattern,pass?r.threshold:.99);
        if(branch || !transferRevision.isEmpty()){dataset->Calculate();neuron->Calculate();}
        else model->Calculate();
        NmsdkTools::RequireNativeOperationsUnchanged(*model,marker);
        r.stimulus=Scalar(source->Output.GetData());
        if(r.stimulus>0 && !pulse){
            if(physicalFormat) {
                const auto& row=physicalInputs.at(index);
                Require(onsets<int(row.size()) && row[onsets]==tick,"packet_stimulus_tick");
            }else{
                Require(onsets<4 && pattern[onsets]==tick,"packet_stimulus_tick");
            }
            if(!onsets)origin=tick;
            ++onsets;
        }
        pulse=r.stimulus>0;
        if(physicalFormat || labelled){
            const bool expected=onsets && tick<(physicalFormat ? physicalInputs.at(index)[onsets-1]
                                                               : pattern[onsets-1])+L::Width;
            Require(r.stimulus==double(expected),"packet_stimulus_width");
        }
        r.potential=zone->Potential.GetData();
        Require(std::isfinite(r.potential),"packet_voltage");
        // Tap the observed source, never the scheduled time or the future
        // fourth input. This one-tick flag does not drive the receiver.
        if(pass==3 && cue.radius>0 && origin>=0) {
            const int relative=tick-origin;
            const int width=prefixWindow?1:0;
            const int first=relative-(ShortPacket::PrefixFit::first-20);
            const int second=relative-(ShortPacket::PrefixFit::second-20);
            if(std::abs(first)<=width)firstPotentials[1+first]=r.potential;
            if(std::abs(second)<=width && cue.matches(firstPotentials[1+second],r.potential))
                matched=true;
            // Do not signal a hit until the last permitted sample is observed.
            if(second==width && matched) {
                matchTick=tick;
                r.prefixMatch=true;
            }
        }
        const auto out=Scalar(neuron->Output.GetData());
        if(samples){
            *samples << environment->GetTime().GetDoubleTime() << r.stimulus << out
                     << r.potential << zone->Threshold.GetData();
            if(tick+1==samplesPerWindow())
                Require(samples->status()==QDataStream::Ok && trace->flush(),"packet_trace_write");
        }
        if(out>0 && !high)events.append(tick);
        high=out>0;
        r.output=pass==3?out:0.;
        if(!pass && !index && !paths.empty() && tick<1600)recordEdges();
        if(pass==3 && baseline>=3 && !paths.empty()) {
            const double level=Scalar(stem->Output.GetData());
            if(!tick){transitions=QJsonArray{};previousLevel=0;}
            if(previousLevel!=level)transitions.append(QJsonArray{tick,level});
            previousLevel=level;
        }
        if(!pass && labelled) {
            if(tick<520)before=std::max(before,r.potential);
            else if(labels.at(index)==L::Label::Negative || tick<=520+L::ResponseWindow)
                after=std::max(after,r.potential);
        }else if(!pass){
            if(index)maximum=std::max(maximum,r.potential);
            else if(tick<520)early=std::max(early,r.potential);
            else late=std::max(late,r.potential);
        }
        environment->IncreaseModelTimeByStep();
        if(++tick!=samplesPerWindow())return;
        if(physicalFormat)
            Require(onsets==int(physicalInputs.at(index).size()),"packet_stimulus_count");
        else
            Require(onsets==(pattern[3]<0 ? 3 : 4),"packet_stimulus_count");
        tick=0;
        ++r.completed;
        if(pass==3){
            if(cue.radius>0) {
                prefixTicks.append(matchTick);
                r.prefixTicks=QJsonDocument(prefixTicks).toJson(QJsonDocument::Compact).toStdString();
            }
            if(baseline>=3 && !paths.empty()) {
                stemTrains.append(transitions);
                QJsonObject observation{{"stem_trains",stemTrains}};
                r.evidence=QJsonDocument(observation).toJson(QJsonDocument::Compact).toStdString();
            }
            responses.append(events);
            r.spikes+=events.size();
            r.responses=QJsonDocument(responses).toJson(QJsonDocument::Compact).toStdString();
            if(++index==windowCount())r.phase="Done";
            return;
        }
        if(labelled){finishLabelledWindow(r);return;}
        if(!pass || index){
            Require(events.isEmpty(),"packet_unexpected_response");
            if(!pass && index)foils[index-1]=maximum;
        }else{
            Require(events.size()==1 && events[0].toInt()>=520,"packet_target_response");
            if(pass==1)confirmed=events[0].toInt();
            else Require(confirmed==events[0].toInt(),"packet_unstable_response");
        }
        if(!pass && !index && baseline) {
            QJsonObject evidence=fitted;
            if(!paths.empty()) {
                QJsonArray rows;
                for(const auto& row:edges)rows.append(row);
                evidence["first_edges"]=rows;
            }
            evidence["measured_target"]=late;
            r.evidence=QJsonDocument(evidence).toJson(QJsonDocument::Compact).toStdString();
        }
        if(rejectPair && index==1) {
            auto evidence=QJsonDocument::fromJson(QByteArray::fromStdString(r.evidence)).object();
            evidence["measured_limiter"]=maximum;
            r.evidence=QJsonDocument(evidence).toJson(QJsonDocument::Compact).toStdString();
            auto q=Object(fitted["stability"]);
            const double lower=Number(q["limiter"])==0 ? early : maximum;
            Require(std::abs(late-Number(q["high"]))<1e-10 &&
                    std::abs(lower-Number(q["low"]))<1e-10,"packet_pair_prediction");
            throw std::invalid_argument("packet_training_gap");
        }
        if(++index!=17)return;
        index=0;
        if(++pass==1){
            double lower=early;
            if(fitted.contains("stability")) {
                auto quality=Object(fitted["stability"]);
                Require(std::abs(Number(quality["high"])-late)<1.e-10,"packet_target_prediction");
                lower=std::max(lower,Number(quality["low"]));
            }
            r.threshold=ShortPacket::calibratedThreshold(lower,late,foils);
            r.phase="Confirm";
        }else if(pass==2)r.phase="Repeat";
        else{
            fitted["early_max"]=early;
            fitted["late_max"]=late;
            fitted["foil_max"]=*std::max_element(foils.begin(),foils.end());
            fitted["threshold"]=r.threshold;
            fitted["confirmed_tick"]=confirmed;
            r.model=QJsonDocument(Signed(fitted)).toJson(QJsonDocument::Compact).toStdString();
            r.calibrated=true;
            recognize(r);
        }
    }

    void finishLabelledWindow(Result& r) {
        const auto label=labels.at(index);
        if(!pass) {
            Require(events.isEmpty(),"packet_measurement_reset");
            bounds.observe(index,label,before,after);
            if(approximate())measuredPeaks.append(QJsonArray{before,after});
            if(index+1==trainingCount) {
                const auto predicted=Object(fitted["stability"]);
                Require(std::abs(bounds.low-Number(predicted["low"]))<1.e-10 &&
                        std::abs(bounds.high-Number(predicted["high"]))<1.e-10,
                        "packet_labelled_prediction");
            }
        }else{
            const bool positive=label==L::Label::Positive;
            if(!approximate()) {
                Require(positive ? events.size()==1 && events[0].toInt()>=520 &&
                        events[0].toInt()<=520+L::ResponseWindow : events.isEmpty(),
                        "packet_labelled_response");
            }
            if(pass==1)confirmedEvents.append(events);
            else Require(confirmedEvents.at(index)==events,"packet_unstable_response");
        }
        if(++index!=int(labels.size()))return;
        index=0;
        if(++pass==1) {
            fitted["bounds"]=QJsonObject{{"low",bounds.low},{"high",bounds.high},
                {"lower_row",bounds.lowerRow},{"upper_row",bounds.upperRow},
                {"positive",bounds.positives},{"negative",bounds.negatives}};
            fitted["separated"]=bounds.low<bounds.high;
            if(approximate()) {
                const auto point=approximation(measuredPeaks);
                fitted["approximate_peaks"]=measuredPeaks;
                fitted["positive_errors"]=point.positives;
                fitted["negative_errors"]=point.negatives;
                r.threshold=point.theta;
                r.evidence=QJsonDocument(fitted).toJson(QJsonDocument::Compact).toStdString();
                r.phase="Confirm";
                return;
            }
            r.evidence=QJsonDocument(fitted).toJson(QJsonDocument::Compact).toStdString();
            Require(bounds.low<bounds.high,"packet_training_gap");
            r.threshold=fragments.empty() && !groupedThreshold ? bounds.threshold() :
                thresholdFor(bounds.low,bounds.high);
            if(groupedThreshold)Require(bounds.low<r.threshold && r.threshold<bounds.high &&
                                         r.threshold>0 && r.threshold<1,"packet_shift_range");
            r.phase="Confirm";
        }else if(pass==2)r.phase="Repeat";
        else{
            fitted["threshold"]=r.threshold;
            fitted["confirmed_events"]=confirmedEvents;
            r.model=QJsonDocument(Signed(fitted)).toJson(QJsonDocument::Compact).toStdString();
            r.calibrated=true;
            recognize(r);
        }
    }

    void recognize(Result& r){
        pass=3;index=tick=0;
        stemTrains=QJsonArray{};
        const auto request=Object(fitted["request"]);
        Ticks center{};
        const bool diagnostic=request.contains("ticks") && fitted.contains("prefix");
        Require(!prefixWindow || diagnostic,"packet_prefix_window_missing");
        if(diagnostic) {
            center=ReadTicks(Array(request["ticks"]));
            const auto data=Object(fitted["prefix"]);
            Require(Array(data["ticks"])==QJsonArray{ShortPacket::PrefixFit::first,
                                                    ShortPacket::PrefixFit::second},"packet_prefix_ticks");
            cue.v1=Number(data["v1"]);
            cue.v2=Number(data["v2"]);
            cue.radius=Number(data["radius"]);
            Require(cue.radius>=0 && cue.radius<1,"packet_prefix_radius");
        }
        readInputs(diagnostic ? &center : nullptr);
        prefixTicks=QJsonArray{};r.prefixTicks="[]";
        responses=QJsonArray{};r.responses="[]";r.spikes=0;
        r.phase=!windowCount()?"Done":"Recognize";
    }
};

PacketController::PacketController()=default;
PacketController::~PacketController()=default;
void PacketController::reset(){session.reset();result=Result{};latched=false;}

void PacketController::step(UNet& owner,bool axon,bool request,const std::string& target,
                           const std::string& calibration,const std::string& patterns,
                           const std::string& model,const std::string& traceDirectory,bool robust,int baseline,bool prefixWindow,
                           const std::string& exportDirectory,const ShortPacket::Refined::Settings& refined){
    auto& r=result;
    r.output=r.stimulus=r.potential=0.;
    r.prefixMatch=false;
    const bool start=request && !latched;
    latched=request;
    try{
        if(start || (!session && !request && !model.empty() && r.phase=="Idle")){
            session.reset();r=Result{};
            if(!start)r.model=model;
            Require(owner.GetTimeStep()==20000,"packet_requires_20000_Hz");
            session=std::make_unique<Session>();
            auto& s=*session;
            s.target=target;s.calibration=calibration;s.inputs=patterns;
            const auto spec=QJsonDocument::fromJson(QByteArray::fromStdString(calibration));
            const bool presented=spec.isObject() && spec.object()["version"]==QJsonValue(3);
            // A neutral wiring template is required by the graph builder.
            // It is independent of every training and evaluation sequence.
            Require(!presented || target=="[]","presentation_forbids_target");
            const auto ticks=presented ? Ticks{20,187,353,520} :
                ReadTicks(QJsonDocument::fromJson(QByteArray::fromStdString(target)).array());
            const QString method=axon?"stem":"branch";
            QJsonObject binding{{"version",1},{"method",method},{"target",QString::fromStdString(target)},
                {"calibration",QString::fromStdString(calibration)}};
            Require((baseline>=0 && baseline<=(axon ? 8 : 21)) || baseline==19,"packet_baseline");
            s.baseline=baseline;
            refined.validate(axon);
            Require(!refined.active() || (baseline==1 && spec.isObject() && !presented &&
                    !spec.object().contains("continuation")),"packet_refined_mode");
            s.refined=refined;
            if(refined.gain!=0) {
                s.options.customStem=true;
                s.options.stemSettings.gain=refined.gain;
            }
            Require(!prefixWindow || (!axon && baseline==0),"packet_prefix_window_mode");
            s.prefixWindow=prefixWindow;
            robust=robust || baseline!=0;
            if(baseline)binding["baseline"]=baseline;
            if(robust)binding["stability_version"]=1;
            if(refined.active()) {
                QJsonObject options{{"scheme",refined.scheme},
                    {"hard_panel",refined.hardPanel},{"transfers",refined.transfers},
                    {"trim",refined.trim},{"gain",refined.gain}};
                // Absent when off: the models saved before these options stay valid.
                if(refined.direct)options["direct"]=true;
                if(refined.section)options["section"]=true;
                if(refined.tolerance)options["tolerance"]=refined.tolerance;
                binding["refined"]=options;
            }
            if(spec.isObject()) {
                Require(baseline==1 || baseline==2,"packet_labelled_family");
                auto panel=spec.object();
                s.continuing=panel.contains("continuation");
                panel.remove("continuation");
                if(presented)s.presentations(panel,axon);
                else s.readCalibration(ticks,panel,axon);
                Require(!s.queryLimit || (start && model.empty() && exportDirectory.empty()),"packet_query_only");
                binding["version"]=presented?3:2;
                binding["stability_version"]=presented?3:2;
                if(s.continuing)s.importParent(spec.object(),binding,ticks,axon);
                Require(!s.groupedThreshold || s.fragments.empty(),"packet_shift_history");
            }
            auto key=NmsdkTools::CanonicalModelDataSha256(binding);
            if(start && s.labelled) {
                Require(QJsonDocument::fromJson(QByteArray::fromStdString(patterns))==QJsonDocument(QJsonArray{}),
                        "packet_labelled_training_only");
                s.fitted=refined.active() ? s.fitRefined(owner,axon,ticks) :
                    (presented || s.continuing) ? s.fitPresentations(owner,axon,ticks) :
                    PacketFit::trainLabelled(axon,ticks,baseline,s.rule,s.options);
                s.fitted["binding"]=key;
                if(s.queryLimit) {
                    s.fitted["query"]=s.askTeacher(owner,axon);
                    r.evidence=QJsonDocument(Signed(s.fitted)).toJson(QJsonDocument::Compact).toStdString();
                    r.phase="AwaitTeacher";
                    session.reset();
                    return;
                }
                r.phase="Measure";
            }else if(start){
                s.panel={ticks};
                Require(!QJsonDocument::fromJson(QByteArray::fromStdString(patterns)).isObject(),
                        "packet_physical_requires_frozen_model");
                auto rows=PanelRows(calibration);
                Require(rows.size()==16,"packet_requires_16_foils");
                for(const auto& row:rows){
                    Require(std::find(s.panel.begin(),s.panel.end(),row)==s.panel.end(),"packet_duplicate");
                    s.panel.push_back(row);
                }
                s.fitted=baseline ? PacketFit::trainBaseline(axon,ticks,baseline) :
                                    PacketFit::train(method,ticks,nullptr,robust);
                if(baseline && !s.fitted["separated"].toBool()) {
                    s.rejectPair=true;
                    const int j=int(Count(Object(s.fitted["stability"])["limiter"],0,7));
                    s.panel={ticks,ShortPacket::stabilityPanel(ticks)[j]};
                }
                s.fitted["binding"]=key;
                r.phase="Measure";
            }else{
                s.fitted=QJsonDocument::fromJson(QByteArray::fromStdString(model)).object();
                Require(Signed(s.fitted)==s.fitted && s.fitted["binding"]==key,"packet_model_mismatch");
                Require(s.labelled ? s.fitted["label_version"]==QJsonValue(presented?3:2) :
                        !s.fitted.contains("label_version"),"packet_label_version");
                if(refined.active())s.restoreRefined(ticks,axon);
                if(s.labelled) {
                    const auto b=Object(s.fitted["bounds"]);
                    const auto lo=Number(b["low"]),hi=Number(b["high"]);
                    Require(s.approximate()==s.fitted.contains("approximate_peaks") &&
                            s.fitted["separated"]==QJsonValue(lo<hi) && (lo<hi || s.approximate()) &&
                            Number(s.fitted["threshold"])==s.thresholdFor(lo,hi) &&
                            Array(s.fitted["confirmed_events"]).size()==int(s.labels.size()),
                            "packet_labelled_binding");
                }
                Require(s.fitted["baseline"].toInt()==baseline &&
                        (!baseline || s.approximate() || s.fitted["separated"].toBool()),"packet_family_mismatch");
                r.threshold=Number(s.fitted["threshold"]);
                Require(r.threshold>0 && r.threshold<1,"packet_threshold");
                r.calibrated=true;
                s.recognize(r);
            }
            s.prepare(owner);
            auto proposal=Object(s.fitted["request"]);
            s.verifyContinuation(proposal,axon);
            if(s.shapeLevel) {
                const auto passes=Array(s.fitted["passes"]);
                const int index=int(Count(s.fitted["selected"],0,14));
                const auto geometry=proposal.value("topology").toString();
                Require(Object(s.fitted["stability"])["shape_level"]==QJsonValue(s.shapeLevel),
                        "packet_shape_level");
                Require(index<passes.size() && Object(passes[index].toObject()["request"])==proposal,
                        "packet_shape_selection");
                Require(!proposal.contains("topology") || (geometry=="fork" && s.shapeLevel>=3) ||
                        (geometry=="soma" && s.shapeLevel>=4),"packet_shape_topology");
            } else Require(proposal.contains("topology")==!s.topology.isEmpty() &&
                    proposal.value("topology").toString()==s.topology,"packet_topology_binding");
            if(s.labelled)Require(Object(s.fitted["stability"])["fixed_geometry"].toBool()==s.options.fixedGeometry,
                                  "packet_geometry_binding");
            if(s.labelled && !axon) {
                Require(Object(s.fitted["stability"])["first_contact"].toBool()==s.options.firstContact &&
                        (!s.options.firstContact || proposal.contains("tip")),"packet_first_contact_binding");
            }
            if(s.labelled && axon) {
                const auto stats=Object(s.fitted["stability"]);
                Require(stats.value("path_search").toString()==s.pathSearch,"packet_path_binding");
                if(s.pathSearch=="stem") {
                    const auto passes=Array(s.fitted["passes"]);
                    const int chosen=int(Count(s.fitted["selected"],0,5));
                    Require(chosen<passes.size() && passes.size()<=6 &&
                            Object(passes[chosen].toObject()["request"])==proposal,"packet_stem_selection");
                    auto& original=s.options.stemSettings;
                    const double gain=Number(proposal["gain"]),on=Number(proposal["turn_on"]);
                    Require((gain==original.gain && (on==original.turnOn || on==.02)) ||
                            (gain==2. && on==original.turnOn),"packet_stem_candidates");
                    original.gain=gain;original.turnOn=on;
                }
                const auto& settings=s.options.stemSettings;
                Require(Number(proposal["gain"])==settings.gain && Number(proposal["turn_on"])==settings.turnOn &&
                        Object(s.fitted["stability"])["custom_stem"].toBool()==s.options.customStem,
                        "packet_stem_binding");
            }
            Require(ReadTicks(Array(proposal[axon?"center":"ticks"]))==ticks,"packet_target_mismatch");
            int family=baseline;
            if(baseline==19) {
                family=int(Count(s.fitted["policy_source"],7,18));
                if(axon) {
                    Ticks nominal{},other{};
                    const int collision=ShortPacket::Restricted::collision(ticks,nominal,other);
                    Require(family==(collision?7:8) && s.fitted["collision"].toInt()==collision,
                            "packet_policy_collision");
                } else {
                    Require((family==18 || family==13) && s.fitted["separated"]==QJsonValue(true),
                            "packet_policy_branch");
                    if(family==13) {
                        const int failed=int(Count(s.fitted["failed_rule"],9,18));
                        const auto first=Object(s.fitted["first_trial"]);
                        Require((failed==9 || failed==14 || failed==16 || failed==18) &&
                                Number(first["high"])-Number(first["low"])<=2*ShortPacket::Reserve &&
                                (failed!=9 || (first==Object(s.fitted["structural_trial"]) &&
                                 s.fitted["first_edits"]==s.fitted["structural_edits"])),
                                "packet_policy_trial");
                    }
                }
            }
            int selected=family;
            if(family==17 || family==18) {
                selected=int(Count(s.fitted["selected_baseline"],9,18));
                const auto trial=Object(s.fitted["structural_trial"]);
                const bool accepts=Number(trial["high"])-Number(trial["low"])>2*ShortPacket::Reserve;
                Require(!axon && (selected==9 || selected==14 || selected==16 || (family==18 && selected==18)) &&
                        Number(proposal["resistance"])==ShortPacket::Selective::UnitResistance &&
                        (selected==9 ? trial==Object(s.fitted["stability"]) &&
                         s.fitted["edits"]==s.fitted["structural_edits"] && proposal.contains("branch_counts")
                         : !accepts && s.fitted["original_edits"]==s.fitted["structural_edits"]),
                        "packet_fixed_choice");
            }
            if(family==10 || family==13) {
                selected=int(Count(s.fitted["selected_baseline"],0,12));
                if(family==10) {
                    Require(selected==8 || selected==9,"packet_stage_choice");
                } else {
                    const int steps=int(Count(s.fitted["projection_steps"],0,14));
                    Require((selected==9 && steps==0) ||
                            (selected==0 && s.fitted.contains("prefix")) ||
                            (selected==12 && steps==14 && ShortPacket::Selective::hasMiddlePair(ticks)),
                            "packet_projection_choice");
                }
                const auto trial=Object(s.fitted["structural_trial"]);
                const bool accepts=Number(trial["high"])-Number(trial["low"])>2*ShortPacket::Reserve;
                Require(accepts==(selected==9) &&
                        (!accepts || (trial==Object(s.fitted["stability"]) &&
                         s.fitted["edits"]==s.fitted["structural_edits"])),"packet_stage_choice");
            }
            Require(!proposal.contains("branch_counts") || (selected==9 && !axon),
                    "packet_structural_mode");
            ShortPacket::Transfer::Displacement displaced;
            ShortPacket::Transfer::CloseGroups close;
            if(selected==21) {
                Require(!axon && family==21 && ticks[2]-ticks[1]<=60 && proposal.size()==7 &&
                        Number(proposal["resistance"])==close.nominal(),"packet_close_binding");
                const auto steps=[&](const char* estimate,const char* key) {
                    const double x=Number(s.fitted[estimate]);
                    Require(std::abs(x)<8.5 && Number(proposal[key])==std::round(x),
                            "packet_close_steps");
                    return int(std::round(x));
                };
                close={int(Count(proposal["length"],6,511)),int(Count(proposal["site"],3,508)),
                       steps("tip_estimate","tip_eighths"),steps("middle_estimate","middle_eighths")};
                close.validate();
                const auto stability=Object(s.fitted["stability"]);
                const bool initial=Number(stability["initial_high"])-Number(stability["initial_low"])>
                                   2*ShortPacket::Reserve;
                Require(stability["proposals"]==QJsonValue(initial?1:2) &&
                        (!initial || !close.edits()) && s.fitted["edits"]==QJsonValue(close.edits()),
                        "packet_close_edits");
            } else if(selected==18) {
                const auto trial=Object(s.fitted["structural_trial"]);
                Count(trial["limiter"],1,4);
                Require(family==18 && proposal.size()==7 &&
                        trial["proposals"]==QJsonValue(1) &&
                        Object(s.fitted["stability"])["proposals"]==QJsonValue(2),
                        "packet_displacement_binding");
                const auto steps=[&](const char* estimate,const char* quarters) {
                    const double x=Number(s.fitted[estimate]);
                    Require(std::abs(x)<2048 && Number(proposal[quarters])==std::round(x),
                            "packet_displacement_steps");
                    return int(std::round(x));
                };
                displaced.tip={int(Count(proposal["length"],6,511)),steps("tip_estimate","tip_quarters")};
                displaced.mid={int(Count(proposal["site"],3,508)),steps("middle_estimate","middle_quarters")};
                displaced.validate();
                Require(s.fitted["edits"]==QJsonValue(displaced.edits()),"packet_displacement_edits");
            } else if(selected==16) {
                const int mid=int(Count(proposal["middle_moved"],1,3));
                const int tip=int(Count(proposal["moved"],1,4));
                const int origin=int(Count(s.fitted["initial_length"],6,512));
                const int steps=int(Count(s.fitted["tip_steps"],5,2048));
                const double x=Number(s.fitted["tip_estimate"]);
                const double y=Number(s.fitted["middle_estimate"]);
                const int sign=Number(proposal["direction"])==1?1:-1;
                const int start=origin+sign*((steps-1)/4);
                const int len=int(Count(proposal["length"],6,512));
                const int end=4*(len-start)*sign+tip;
                const bool corrected=s.fitted["corrected"].toBool();
                Require(!axon && s.fitted["corrected"].isBool() && std::floor(x+.5)==steps &&
                        std::floor(y+.5)==mid && proposal.size()==8 &&
                        s.fitted["edits"]==QJsonValue(4+mid) &&
                        (!corrected ? end==(steps-1)%4+1 :
                            end>=0 && end<=4 && end!=(steps-1)%4+1 &&
                            Number(s.fitted["transfer_min"])<end && end<Number(s.fitted["transfer_max"])),
                        "packet_translation_binding");
            } else if(selected==14 || selected==15) {
                const int split=selected==15?2:1;
                const int moved=int(Count(proposal["moved"],1,4*split));
                Require(!axon && (split==1 || (moved>=3 && moved%2==1)) &&
                        s.fitted["edits"]==QJsonValue(split+moved) &&
                        !proposal.contains("branch_counts") &&
                        proposal.size()==7,"packet_transfer_binding");
            } else if(selected==12) {
                const double lag=std::abs(Number(s.fitted["isolated_offset_ticks"]));
                Require(!axon && s.fitted["paired_contacts"]==QJsonValue(true) &&
                        Number(s.fitted["fallback_step"])==0 &&
                        s.fitted["isolated_timing_ok"]==QJsonValue(lag<=2) &&
                        !proposal.contains("tip") && Number(proposal["middle_contacts"])==1 &&
                        Number(proposal["site"])<Number(proposal["length"]) &&
                        std::abs(Number(proposal["middle_scale"])-1)<=.020000001 &&
                        std::abs(Number(proposal["distal_scale"])-1)<=.040000001,
                        "packet_direct_branch");
            } else if(selected==20) {
                Require(!axon && ticks[2]-ticks[1]<=60 && proposal.size()==9 &&
                        Number(proposal["middle_contacts"])==1 &&
                        Number(proposal["site"])<Number(proposal["length"]) &&
                        Number(proposal["resistance"])==86e6 &&
                        Number(proposal["shared_resistance"])==86e6 &&
                        std::abs(Number(proposal["middle_scale"])-1)<=.020000001 &&
                        std::abs(Number(proposal["distal_scale"])-1)<=.040000001 &&
                        !proposal.contains("tip") && !proposal.contains("branch_counts"),
                        "packet_close_capacitances");
            } else if(selected==11) {
                Require(Number(proposal["resistance"])==86e6 &&
                        (!proposal.contains("shared_resistance") || Number(proposal["shared_resistance"])==86e6) &&
                        std::abs(Number(proposal["middle_scale"])-1)<=.020000001 &&
                        std::abs(Number(proposal["distal_scale"])-1)<=.040000001,"packet_two_scales");
                Require(proposal.contains("tip")!=proposal.contains("shared_resistance") &&
                        (!proposal.contains("middle_contacts") || Number(proposal["middle_contacts"])==1),
                        "packet_scale_geometry");
            } else if(selected==9) {
                Require(Number(proposal["middle_scale"])==1 && Number(proposal["distal_scale"])==1,
                        "packet_structural_capacity");
                if(!proposal.contains("branch_counts"))
                    Require(Number(proposal["resistance"])==86e6 &&
                            (!proposal.contains("shared_resistance") || Number(proposal["shared_resistance"])==86e6),
                            "packet_structural_nominal");
            } else if((family==4 || family==5 || family==8) && axon) {
                const ShortPacket::Axon fixed;
                const auto rise=ShortPacket::stem(ticks,fixed).rise;
                const auto links=Array(proposal["unit_links"]);
                const auto resistors=Array(proposal["synapse_ohms"]);
                Require(links.size()==4 && resistors.size()==4 &&
                        Number(proposal["gain"])==fixed.gain && Number(proposal["turn_on"])==fixed.turnOn,
                        "packet_sync_stem");
                const int edits=family!=4 ? int(Count(s.fitted["edits"],0,1)) : 0;
                int changed=0,previous=0;
                for(int j=0;j<4;++j) {
                    const int length=int(Count(links[j],1,1023));
                    const int delta=length-(40+rise[3]-rise[j]);
                    Require(Number(resistors[j])==86e6 &&
                            (!delta || (edits && (j==1 || j==2) && std::abs(delta)==1 &&
                                        (!changed || changed==delta))),"packet_sync_path");
                    if(delta)changed=delta;
                    if(family!=4 && j)Require(length<previous,"packet_joint_order");
                    previous=length;
                }
                Require(bool(edits)==bool(changed),"packet_joint_edit");
            } else if(family==4 || family==5) {
                const int step=int(Count(s.fitted["fallback_step"],0,14));
                const double lag=std::abs(Number(s.fitted["isolated_offset_ticks"]));
                Require((!step || lag==3) && s.fitted["isolated_timing_ok"]==QJsonValue(lag<=2),
                        "packet_branch_timing");
            } else if(selected>=6 && !axon) {
                const int step=int(Count(s.fitted["fallback_step"],0,selected==8 ? 14 : 2));
                const double lag=std::abs(Number(s.fitted["isolated_offset_ticks"]));
                const bool paired=s.fitted["paired_contacts"].toBool();
                const bool restored=selected==8 && !paired && step && lag==3 &&
                    std::abs(Number(s.fitted["isolated_amplitude_error"]))<=1.e-5;
                Require((!step || (step==2 && paired) || restored) &&
                        s.fitted["isolated_timing_ok"]==QJsonValue(lag<=2),"packet_coupled_branch");
            } else if((family==3 || family==6 || family==7) && axon) {
                Ticks nominal{},other{};
                const int collision=ShortPacket::Restricted::collision(ticks,nominal,other);
                QJsonArray starts;
                for(int k:nominal)starts.append(k);
                Require(s.fitted["collision"].toInt(-1)==collision &&
                        Array(s.fitted["nominal_starts"])==starts,"packet_collision_mismatch");
                if(collision) Require(ReadTicks(Array(s.fitted["collision_input"]))==other,
                                      "packet_collision_input");
                Require(proposal.contains("unit_links"),"packet_requires_links");
                for(const auto& v:Array(proposal["synapse_ohms"]))
                    Require(Number(v)==86e6,"packet_synapse_nominal");
            } else if(family==3) {
                Require(Number(proposal["middle_scale"])==1 && Number(proposal["distal_scale"])==1 &&
                        !proposal.contains("tip"),"packet_fixed_capacity");
            }
            if(axon)s.stemGraph(proposal);
            else if(selected==14 || selected==15 || selected==16)s.transferGraph(proposal,selected);
            else if(selected==21)s.buildGroups(proposal,close,close.extra());
            else if(selected==18)s.buildGroups(proposal,displaced,displaced.extra());
            else if((family==17 || family==18) && !proposal.contains("tip")) {
                const int site=int(Count(proposal["site"],2,511));
                const int length=int(Count(proposal["length"],site+1,512));
                Require(selected==9 && proposal.size()==8 &&
                        Array(proposal["branch_counts"])==QJsonArray{0,4,4,4},"packet_unchanged_banks");
                s.buildGroups(proposal,ShortPacket::Transfer::Unsplit{site,length},0);
            }
            else if(refined.active())s.dendriteGraph(proposal);
            else s.branchGraph(proposal);
            s.startTrace(traceDirectory,proposal);
            s.marker=s.model->OperationFailureSequence();
        }
        if(!session)return;
        auto& s=*session;
        if(!request && !r.calibrated){reset();return;}
        Require(s.baseline==baseline,"packet_baseline_changed");
        Require(s.prefixWindow==prefixWindow,"packet_prefix_window_changed");
        Require(s.refined==refined,"packet_refined_changed");
        Require(s.fitted.contains("stability")== (robust || baseline!=0),"packet_robustness_changed");
        Require(s.target==target && s.calibration==calibration && owner.GetTimeStep()==20000,
                "packet_settings_changed");
        if(s.inputs!=patterns){
            Require(r.phase=="Done","packet_inputs_changed");
            s.inputs=patterns;s.recognize(r);
        }
        if(r.phase!="Done")s.evaluate(r);
        if(r.phase=="Done" && r.calibrated && !exportDirectory.empty() && !r.exportAttempted) {
            r.exportAttempted=true;
            try {
                PacketController copy;
                copy.step(owner,axon,false,target,calibration,"[]",r.model,"",robust,baseline,false,{},refined);
                Require(copy.session && copy.result.calibrated && copy.result.phase=="Done","packet_export_rebuild");
                copy.session->exportGraph(exportDirectory,r.threshold);
            } catch(const std::exception& e) {
                r.exportError=e.what();
            }
        }
    }catch(const std::exception& e){
        session.reset();r.phase="Failed";r.error=e.what();r.output=0.;r.prefixMatch=false;
        r.calibrated=false;
    }
}
}
