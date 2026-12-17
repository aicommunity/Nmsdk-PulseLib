#include "NNeuronAxoneTimeLearner.h"
#include "NAxoneTreeChain.h"
#include "NAxoneDelay.h"
#include "NPulseGenerator.h"
#include "NPulseNeuron.h"
#include "NPulseMembrane.h"
#include "NPulseSynapseCommon.h"
#include "NPulseLTZoneCommon.h"
#include "TimeLearner/AxoneConductionObservation.h"
#include "TimeLearner/AxoneDelayAuthority.h"
#include "TimeLearner/ModelIdentity.h"
#include "TimeLearner/StrictNativeJson.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace NMSDK {
using namespace RDK;
using namespace TimeLearner;
namespace TimeLearner {
AxonePrivateMutationReceipt::AxonePrivateMutationReceipt(Kind kind,const NNeuronAxoneTimeLearner* producer,const UNet* network,
    UModuleIdentityObservation producerIdentity,UModuleIdentityObservation networkIdentity,
    std::uint64_t session,std::uint64_t ordinal,std::uint64_t clock,unsigned frequency,int version,
    std::string runId,std::string beforeTree,std::string beforeReceiver):kind_(kind),producer_(producer),network_(network),
    producerIdentity_(std::move(producerIdentity)),networkIdentity_(std::move(networkIdentity)),session_(session),ordinal_(ordinal),clock_(clock),
    frequency_(frequency),controllerVersion_(version),runId_(std::move(runId)),beforeTree_(std::move(beforeTree)),beforeReceiver_(std::move(beforeReceiver)){}
QJsonObject AxonePrivateMutationReceipt::Report()const{
    return {{"kind","axone_committed_private_mutation_receipt"},{"schema_version",1},
        {"transaction",kind_==Kind::TerminalDelays?"terminal_delays":"receiving_banks"},{"committed",committed_},
        {"run_id",QString::fromStdString(runId_)},{"session_serial",QString::number(qulonglong(session_))},
        {"sequence",QString::number(qulonglong(ordinal_))},{"physical_clock",QString::number(qulonglong(clock_))},
        {"frequency",int(frequency_)},{"controller_version",controllerVersion_},
        {"before_tree",QString::fromStdString(beforeTree_)},{"after_tree",QString::fromStdString(afterTree_)},
        {"before_receiver",QString::fromStdString(beforeReceiver_)},{"after_receiver",QString::fromStdString(afterReceiver_)},
        {"physical_parameters_changed",beforeTree_!=afterTree_||beforeReceiver_!=afterReceiver_},
        {"peer_adoption_authorized",false},{"native_execution_attested",false}};
}
}
namespace {
using namespace RDK;
using namespace TimeLearner;
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(std::string("NNeuronAxoneTimeLearner: ")+reason);}
double Scalar(const MDMatrix<double>& value){
    Need(value.GetSize()==1 && std::isfinite(value(0,0)),"nonfinite_or_nonscalar_signal");return value(0,0);
}
bool Inside(const UContainer* node,const UContainer* root){
    for(auto current=node;current;current=current->GetOwner().Get())if(current==root)return true;return false;
}
void Collect(UContainer* node,std::vector<UEPtr<UContainer>>& nodes){
    nodes.emplace_back(node);for(int i=0;i<node->GetNumComponents();++i)Collect(node->GetComponentByIndex(i).Get(),nodes);
}
void Rates(UEPtr<UContainer> node,unsigned frequency){
    Need(node && node->IsInit() && node->IsReady() && node->GetTimeStep()==frequency,"invalid_physical_lifecycle_or_clock");
    for(int i=0;i<node->GetNumComponents();++i)Rates(node->GetComponentByIndex(i),frequency);
}
void Keys(const QJsonObject& object,const std::set<QString>& allowed){
    for(auto it=object.begin();it!=object.end();++it)Need(allowed.count(it.key())!=0,"unknown_binding_field");
}
QJsonArray Events(const std::vector<AxonePulseEvent>& events){
    QJsonArray result;for(const auto& event:events)result.append(QJsonObject{{"onset_tick",int(event.onsetTick)},
        {"end_tick",int(event.endTick)},{"peak",event.peak},{"right_censored",event.rightCensored}});return result;
}
QJsonObject DelayInvariant(const QJsonObject& identity,const std::set<QString>& editable){
    Need(identity["valid"].toBool(),"invalid_delay_edit_identity");auto model=identity["model"].toObject();
    QJsonArray nodes;std::set<QString> seen;
    for(const auto& entry:model["nodes"].toArray()){
        auto node=entry.toObject();const auto path=node["path"].toString();
        if(editable.count(path)){auto parameters=node["parameters"].toObject();
            Need(parameters.contains("DelayTime"),"missing_delay_parameter_in_identity");parameters.remove("DelayTime");
            node["parameters"]=parameters;seen.insert(path);}
        nodes.append(node);
    }
    Need(seen==editable,"missing_owned_delay_identity_node");model["nodes"]=nodes;return model;
}
}

struct NNeuronAxoneTimeLearner::Impl {
    struct Path{
        std::string port,section,membrane;
        UEPtr<NAxoneChainAndDelay> chain;
        UEPtr<NAxoneDelay> delay;
        UEPtr<NPulseMembrane> soma;
        std::vector<UEPtr<NPulseSynapseCommon>> synapses;
    };
    NNeuronAxoneTimeLearner* owner;
    UEPtr<UNet> network;
    UEPtr<NPulseGenerator> source;
    UEPtr<UContainer> sourceDriver;
    UEPtr<NAxoneTreeChain> tree;
    UEPtr<NPulseNeuron> receiver;
    UEPtr<NPulseLTZoneCommon> zone;
    std::vector<Path> paths;
    AxoneDelayAuthority delayAuthority;
    NmsdkTools::ModelBoundarySources treePorts,receiverPorts;
    NmsdkTools::ModelRevisionObserver treeObserver,receiverObserver;
    UModuleLifecycleObservation sourceLife,sourceDriverLife,treeLife,receiverLife;
    UModuleIdentityObservation ownerIdentity,networkIdentity,receiverIdentity;
    std::vector<UModuleIdentityObservation> physicalIdentities,receiverIdentities;
    bool receiverEditInProgress=false;
    std::vector<NameT> order;
    std::string phase="Idle",reason,runId,expectedTree,expectedReceiver;
    QJsonObject configuration,last,sourceProfile;
    unsigned frequency=0,endTick=0,requested=0,actual=0,completed=0;
    double startTime=0.;
    bool active=false,sourceSeen=false,verify=false,awaitingVerification=false,verified=false;
    std::vector<unsigned> expectedSource,verificationSource;
    std::vector<double> input;
    std::vector<std::vector<double>> outputs;
    std::vector<unsigned> proposedTicks;
    std::function<void(const AxoneLearnerSample&)> sink;
    std::unique_ptr<AxoneManagedTraining> managed;
    std::unique_ptr<AxoneLocalTraining> local;
    std::uint64_t privateMutationSession=0;
    std::vector<std::shared_ptr<const AxonePrivateMutationReceipt>> privateMutations;
    bool privateMutationRecoveryRequired=false,privateMutationInProgress=false;

    explicit Impl(NNeuronAxoneTimeLearner* value):owner(value),delayAuthority(value){}
    ~Impl(){Release();}
    void Release(){
        delayAuthority.Release();
    }
    void Acquire(){
        std::vector<UEPtr<NAxoneDelay>> delays;for(const auto& path:paths)delays.push_back(path.delay);
        Need(delayAuthority.TryAcquire(delays),"another_controller_owns_terminal_delay");
    }
    static void ObserveIdentities(UContainer* root,std::vector<UModuleIdentityObservation>& result){
        result.push_back(root->ObserveIdentity());
        for(int i=0;i<root->GetNumComponents();++i)ObserveIdentities(root->GetComponentByIndex(i).Get(),result);
    }
    void CheckIdentities(bool ownReceiverEdit=false)const{
        Need(ownerIdentity.IsCurrent() && networkIdentity.IsCurrent() && receiverIdentity.IsCurrent(),"controller_or_network_binding_identity_changed");
        for(const auto& identity:physicalIdentities)Need(identity.IsCurrent(),"physical_binding_identity_changed");
        if(!(ownReceiverEdit && receiverEditInProgress))
            for(const auto& identity:receiverIdentities)Need(identity.IsCurrent(),"receiving_binding_identity_changed");
    }
    void RefreshReceiverIdentities(){receiverIdentities.clear();ObserveIdentities(receiver.Get(),receiverIdentities);}
    QJsonObject Configuration()const{
        return {{"version",owner->ControllerVersion.GetData()},{"source",QString::fromStdString(owner->SourcePath.GetData())},
            {"tree",QString::fromStdString(owner->TreePath.GetData())},{"receiver",QString::fromStdString(owner->ReceiverPath.GetData())},
            {"bindings",QString::fromStdString(owner->PathBindings.GetData())},{"maximum_presentations",owner->MaximumPresentations.GetData()},
            {"maximum_internode_delay_s",owner->MaximumInternodeDelay.GetData()},{"alignment_tolerance_s",owner->AlignmentTolerance.GetData()}};
    }
    QJsonObject SourceProfile()const{
        QJsonObject result{{"amplitude",source->Amplitude.GetData()},{"pulse_length_s",source->PulseLength.GetData()},
            {"frequency_deviation",source->FrequencyDeviation.GetData()}};
        if(auto transit=dynamic_pointer_cast<NPulseGeneratorTransit>(source)){
            result.insert("use_transit_signal",transit->UseTransitSignal.GetData());
            result.insert("use_pattern_output",transit->UsePatternOutput.GetData());
        }
        return result;
    }
    void CheckOrder()const{
        std::vector<NameT> current;network->GetComponentsList(current);Need(current==order,"network_membership_or_order_changed");
        const auto position=[&](UContainer* node){
            while(node && node->GetOwner()!=network)node=node->GetOwner().Get();
            Need(bool(node),"binding_outside_controller_network");
            const auto at=std::find(current.begin(),current.end(),node->GetName());Need(at!=current.end(),"missing_scheduler_member");
            return at-current.begin();
        };
        Need(position(source)<position(tree) && position(tree)<position(receiver) && position(receiver)<position(owner),
             "source_tree_receiver_controller_order_required");
    }
    // Check both native reverse caches and inspectable property connections.
    // An unexpected listener on any owned terminal section rejects the edit;
    // neither the shared stem nor the generator is an editable participant.
    void CheckExposure()const{
        std::map<const UIProperty*,const UIProperty*> permitted;
        std::set<const UContainer*> permittedConsumers;
        for(const auto& path:paths)for(const auto& synapse:path.synapses){
            const auto sources=synapse->Input.GetDataSources();
            Need(sources.size()==1 && sources.front()==&path.chain->Output && !synapse->Input.UsesExternalDataSource(),
                 "receiver_bank_does_not_use_declared_terminal");
            permitted[&synapse->Input]=&path.chain->Output;permittedConsumers.insert(synapse.Get());
        }
        std::vector<UEPtr<UContainer>> members,all;std::set<const UContainer*> owned;
        for(const auto& path:paths)Collect(path.chain.Get(),members);
        for(const auto& node:members)owned.insert(node.Get());
        std::set<const UIProperty*> affectedOutputs;
        const auto checkOutput=[&](UContainer* node,const NameT& name,UIPropertyOutput* output){
                affectedOutputs.insert(output);
                for(std::size_t i=0;i<output->GetNumConnectors();++i){
                    const auto input=output->GetConnectorProperty(int(i));if(!input)continue;
                    auto consumer=dynamic_cast<UContainer*>(input->GetOwner());
                    Need(owned.count(consumer) || (permitted.count(input) && permitted.at(input)==output),"terminal_has_foreign_property_listener");
                }
                if(auto item=dynamic_cast<UItem*>(node))for(int i=0;i<item->GetNumAConnectors(name);++i){
                    const auto consumer=item->GetAConnectorByIndex(name,i);
                    Need(!consumer || owned.count(consumer.Get()) || permittedConsumers.count(consumer.Get()),"terminal_has_foreign_native_listener");
                }
        };
        for(const auto& node:members)for(const auto& [name,entry]:node->GetPropertiesList())
            if(auto output=dynamic_cast<UIPropertyOutput*>(entry.Property.Get()))checkOutput(node.Get(),name,output);
        // The primary tree Output is copied from output_port in ACalculate;
        // it has a semantic dependency even without a property connection.
        const auto topology=NAxoneTreeChain::ParseTopology(tree->Topology.GetData());
        if(owned.count(tree->GetPortComponent(topology.outputPort).Get()))checkOutput(tree.Get(),"Output",&tree->Output);
        Collect(network.Get(),all);
        for(const auto& node:all)if(!owned.count(node.Get()))for(const auto& [name,entry]:node->GetPropertiesList())
            if(auto input=dynamic_cast<UIPropertyInput*>(entry.Property.Get())){
                // A public tree port aliases a property of an owned section;
                // visiting that alias is not an additional physical consumer.
                if(owned.count(dynamic_cast<UContainer*>(input->GetOwner())))continue;
                if(!input->IsConnected() && !input->UsesExternalDataSource())continue;
                Need(input->CanInspectDataSources(),"uninspectable_external_terminal_scope");
                for(auto sourceProperty:input->GetDataSources())if(affectedOutputs.count(sourceProperty))
                    Need(permitted.count(input) && permitted.at(input)==sourceProperty,"terminal_scope_has_undeclared_consumer");
            }
    }
    void Bind(){
        Need(owner->ControllerVersion.GetData()>=1 && owner->ControllerVersion.GetData()<=3,"unsupported_controller_version");
        Need(owner->MaximumPresentations.GetData()>0 && owner->MaximumPresentations.GetData()<=2048,"invalid_presentation_limit");
        Need(std::isfinite(owner->MaximumInternodeDelay.GetData()) && owner->MaximumInternodeDelay.GetData()>0. &&
             std::isfinite(owner->AlignmentTolerance.GetData()) && owner->AlignmentTolerance.GetData()>=0.,"invalid_delay_limits");
        network=dynamic_pointer_cast<UNet>(owner->GetOwner());
        Need(network && owner->GetEnvironment() && owner->GetEnvironment()->GetModel()==network,"top_level_network_owner_required");
        frequency=owner->GetTimeStep();Need(frequency>0 && 1000000u%frequency==0,"unsupported_global_clock_grid");
        Need(owner->MaximumInternodeDelay.GetData()*frequency<=std::numeric_limits<int>::max(),"delay_buffer_limit");
        Need(std::floor(owner->MaximumInternodeDelay.GetData()*frequency)>=1,"delay_limit_below_one_tick");
        source=network->GetComponentL<NPulseGenerator>(owner->SourcePath.GetData(),true);
        tree=network->GetComponentL<NAxoneTreeChain>(owner->TreePath.GetData(),true);
        receiver=network->GetComponentL<NPulseNeuron>(owner->ReceiverPath.GetData(),true);
        Need(source && tree && receiver && !Inside(source.Get(),tree.Get()) && !Inside(receiver.Get(),tree.Get()),"missing_or_aliased_network_binding");
        sourceDriver=source.Get();
        while(sourceDriver && sourceDriver->GetOwner()!=network)sourceDriver=sourceDriver->GetOwner();
        Need(bool(sourceDriver),"missing_source_scheduler_root");
        Rates(sourceDriver,frequency);Rates(tree,frequency);Rates(receiver,frequency);
        const auto incoming=tree->Input.GetDataSources();
        Need(incoming.size()==1 && incoming.front()==&source->Output && !tree->Input.UsesExternalDataSource(),"ordinary_generator_must_feed_tree_directly");
        const auto document=ParseStrictNativeJsonObject(owner->PathBindings.GetData(),16384);
        Keys(document,{"schema_version","paths"});
        Need(document["schema_version"]==QJsonValue(1) && document["paths"].isArray(),"invalid_path_binding_schema");
        const auto declarations=document["paths"].toArray();Need(declarations.size()>=2 && declarations.size()<=16,"path_count_outside_2_16");
        const auto topology=NAxoneTreeChain::ParseTopology(tree->Topology.GetData());
        paths.clear();receiverPorts.clear();std::set<std::string> sections,banks;
        for(int i=0;i<declarations.size();++i){
            Need(declarations[i].isObject(),"path_binding_must_be_object");const auto row=declarations[i].toObject();
            Keys(row,{"port","membrane","internode"});
            Need(row["port"].isString() && row["membrane"].isString() && row["internode"].isDouble(),"invalid_path_binding_types");
            Path path;path.port=row["port"].toString().toStdString();path.membrane=row["membrane"].toString().toStdString();
            const auto port=topology.ports.find(path.port);Need(port!=topology.ports.end(),"unknown_terminal_port");path.section=port->second;
            Need(sections.insert(path.section).second && banks.insert(path.membrane).second,"duplicate_terminal_or_receiver_bank");
            for(const auto& section:topology.sections)Need(section.parent!=path.section,"editable_section_must_be_private_leaf");
            path.chain=dynamic_pointer_cast<NAxoneChainAndDelay>(tree->GetPortComponent(path.port));
            Need(bool(path.chain),"version1_diagnostic_requires_terminal_chain_and_delay");
            const double internode=row["internode"].toDouble();
            Need(std::isfinite(internode) && internode>=1 && internode==std::floor(internode) && internode<path.chain->NumNodes.GetData(),"invalid_internode_index");
            path.delay=path.chain->GetComponentL<NAxoneDelay>("Delay"+std::to_string(int(internode)),true);
            auto membrane=receiver->GetComponentL<NPulseMembrane>(path.membrane,true);
            path.soma=receiver->GetComponentL<NPulseMembrane>("Soma"+std::to_string(i+1),true);
            Need(path.delay && membrane && path.soma && Inside(membrane.Get(),receiver.Get()),"missing_terminal_delay_or_receiving_membrane");
            const int count=membrane->NumExcitatorySynapses.GetData();Need(count>0 && count<=4096,"invalid_receiving_bank_size");
            for(int k=1;k<=count;++k){auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
                Need(bool(synapse),"missing_receiving_synapse");path.synapses.push_back(synapse);}
            const double delay=path.delay->DelayTime.GetData();
            Need(std::isfinite(delay) && std::floor(delay*frequency)>=1 &&
                 std::floor(delay*frequency)<=std::floor(owner->MaximumInternodeDelay.GetData()*frequency),"initial_delay_outside_declared_range");
            receiverPorts[&path.chain->Output]=QString::fromStdString("axon_"+path.port);paths.push_back(std::move(path));
        }
        Need(receiver->NumSomaMembraneParts.GetData()==int(paths.size()),"version1_requires_one_soma_channel_per_path");
        zone=receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);Need(bool(zone),"missing_receiver_ltzone");
        treePorts={{&source->Output,"source"}};network->GetComponentsList(order);CheckOrder();CheckExposure();
        treeObserver.Clear();receiverObserver.Clear();
        expectedTree=treeObserver.Read(tree,treePorts,true).toStdString();
        expectedReceiver=receiverObserver.Read(receiver,receiverPorts,true).toStdString();
        sourceLife=source->ObserveLifecycle();sourceDriverLife=sourceDriver->ObserveLifecycle();
        treeLife=tree->ObserveLifecycle();receiverLife=receiver->ObserveLifecycle();
        ownerIdentity=owner->ObserveIdentity();networkIdentity=network->ObserveIdentity();receiverIdentity=receiver->ObserveIdentity();
        physicalIdentities.clear();ObserveIdentities(sourceDriver.Get(),physicalIdentities);ObserveIdentities(tree.Get(),physicalIdentities);
        RefreshReceiverIdentities();
        configuration=Configuration();sourceProfile=SourceProfile();
    }
    void RefreshSynapses(){
        for(auto& path:paths){
            auto membrane=receiver->GetComponentL<NPulseMembrane>(path.membrane,true);Need(bool(membrane),"managed_bank_replaced");
            path.synapses.clear();const int count=membrane->NumExcitatorySynapses.GetData();
            Need(count>=1 && count<=128,"managed_bank_count_outside_scope");
            for(int k=1;k<=count;++k){auto synapse=membrane->GetComponentL<NPulseSynapseCommon>("ExcSynapse"+std::to_string(k),true);
                Need(bool(synapse),"managed_synapse_missing");path.synapses.push_back(synapse);}
        }
    }
    void Revision(bool full=false,bool ownReceiverEdit=false){
        Need(!privateMutationRecoveryRequired,"private_mutation_receipt_recovery_required");
        // Check non-owning tokens before dereferencing cached physical pointers.
        CheckIdentities(ownReceiverEdit);
        Need(Configuration()==configuration,"controller_configuration_changed");CheckOrder();
        Need(sourceLife.IsAlive() && sourceDriverLife.IsAlive() && treeLife.IsAlive() && receiverLife.IsAlive(),"released_physical_binding");
        Need(sourceDriver->GetOwner()==network && Inside(source.Get(),sourceDriver.Get()),"source_driver_binding_changed");
        Need(SourceProfile()==sourceProfile,"source_profile_changed");
        Need(network->GetComponentL(owner->SourcePath.GetData(),true)==source &&
             network->GetComponentL(owner->TreePath.GetData(),true)==tree &&
             network->GetComponentL(owner->ReceiverPath.GetData(),true)==receiver,"physical_binding_replaced");
        Need(treeObserver.Read(tree,treePorts,full).toStdString()==expectedTree &&
             (ownReceiverEdit || receiverObserver.Read(receiver,receiverPorts,full).toStdString()==expectedReceiver),"physical_model_changed");
    }
    void Invalid(const std::string& why){
        reason=why;phase="InvalidObservation";active=false;verified=false;awaitingVerification=false;Release();
        last={{"kind","axone_terminal_diagnostic_observation"},{"schema_version",1},{"run_id",QString::fromStdString(runId)},
            {"complete",false},{"reason",QString::fromStdString(reason)},{"observed_samples",int(input.size())},
            {"training_complete",false},{"terminal_alignment_verified",false}};
    }
};

NNeuronAxoneTimeLearner::NNeuronAxoneTimeLearner():
 ControllerVersion("ControllerVersion",this),SourcePath("SourcePath",this),TreePath("TreePath",this),
 ReceiverPath("ReceiverPath",this),PathBindings("PathBindings",this),MaximumPresentations("MaximumPresentations",this),
 MaximumInternodeDelay("MaximumInternodeDelay",this),AlignmentTolerance("AlignmentTolerance",this),
 State("State",this),FailureReason("FailureReason",this),RequestedPresentations("RequestedPresentations",this),
 ActualPresentations("ActualPresentations",this),CompletedObservations("CompletedObservations",this),
 TerminalAlignmentVerified("TerminalAlignmentVerified",this),implementation(std::make_unique<Impl>(this)){}
NNeuronAxoneTimeLearner::~NNeuronAxoneTimeLearner()=default;
NNeuronAxoneTimeLearner* NNeuronAxoneTimeLearner::New(void){return new NNeuronAxoneTimeLearner;}
bool NNeuronAxoneTimeLearner::CheckComponentType(RDK::UEPtr<RDK::UContainer>)const{return false;}
void NNeuronAxoneTimeLearner::PublishState(){
    if(implementation->local){
        State=implementation->local->State();FailureReason=implementation->local->Reason();
        RequestedPresentations=int(implementation->local->Requested());ActualPresentations=int(implementation->local->Actual());
        CompletedObservations=int(implementation->local->Completed());TerminalAlignmentVerified=false;return;
    }
    if(implementation->managed){
        State=implementation->managed->State();FailureReason=implementation->managed->Reason();
        RequestedPresentations=int(implementation->managed->Requested());ActualPresentations=int(implementation->managed->Actual());
        CompletedObservations=int(implementation->managed->Completed());TerminalAlignmentVerified=false;return;
    }
    State=implementation->phase;FailureReason=implementation->reason;
    RequestedPresentations=int(implementation->requested);ActualPresentations=int(implementation->actual);
    CompletedObservations=int(implementation->completed);TerminalAlignmentVerified=implementation->verified;
}
void NNeuronAxoneTimeLearner::Free(void){
    packet.reset();
    Need(!implementation->privateMutationInProgress,"cannot_free_open_private_mutation");
    AdvanceIdentityObservation();
    // A storage-pooled controller must not retain a client's callback,
    // verification flag, observations or references into its former network.
    // Impl destruction releases only the parameter leases, never the physics.
    implementation=std::make_unique<Impl>(this);PublishState();UNet::Free();
}
bool NNeuronAxoneTimeLearner::ADefault(void){
 packet.defaults();IsNeedToTrain=false;
    Need(!implementation->privateMutationInProgress,"cannot_default_open_private_mutation");
    implementation=std::make_unique<Impl>(this);
    ControllerVersion=1;SourcePath="DatasetMatrix.Generator1";TreePath="Axon";ReceiverPath="Neuron";
    PathBindings=R"({"schema_version":1,"paths":[]})";MaximumPresentations=2048;MaximumInternodeDelay=.6;AlignmentTolerance=0.;
    PublishState();return true;
}
bool NNeuronAxoneTimeLearner::ABuild(void){return true;}
bool NNeuronAxoneTimeLearner::AReset(void){
 packet.reset();
 if(packet.enabled.GetData()){Output.Assign(1,1,0.);return true;}
    if(!GetEnvironment()){
        implementation->Release();implementation->active=false;implementation->verified=false;
        implementation->awaitingVerification=false;implementation->network=0;implementation->phase="Idle";
    }else if(implementation->local && implementation->local->Running()){
        implementation->local->Stop("unexpected_reset_during_presentation");implementation->active=false;implementation->Release();
    }else if(implementation->phase=="Observing")implementation->Invalid("unexpected_reset_during_presentation");
    else if(implementation->managed && implementation->managed->Running()){
        implementation->managed->Stop("unexpected_reset_during_presentation");implementation->active=false;implementation->Release();
    }
    PublishState();return true;
}
void NNeuronAxoneTimeLearner::BeginSession(const std::string& runId){
    Need(!runId.empty() && implementation->phase!="Observing" &&
        (!implementation->managed || !implementation->managed->Running()) &&
        (!implementation->local || !implementation->local->Running()),"invalid_session_boundary_or_run_id");
    Need(!implementation->privateMutationRecoveryRequired&&!implementation->privateMutationInProgress,"private_mutation_receipt_recovery_required");
    Need(privateMutationSessionSerial<std::numeric_limits<std::uint64_t>::max(),"private_mutation_session_serial_exhausted");
    auto sink=implementation->sink;implementation=std::make_unique<Impl>(this);implementation->sink=std::move(sink);implementation->runId=runId;
    try{implementation->Bind();implementation->privateMutations.reserve(2*unsigned(MaximumPresentations.GetData())+1);
        implementation->privateMutationSession=++privateMutationSessionSerial;
        implementation->Acquire();implementation->active=true;implementation->phase="ReadyForPresentation";}
    catch(const std::exception& error){implementation->reason=error.what();implementation->phase="InvalidBinding";PublishState();throw;}
    PublishState();
}
std::shared_ptr<AxonePrivateMutationReceipt> NNeuronAxoneTimeLearner::BeginPrivateMutation(bool receivingBanks){
    auto& s=*implementation;
    Need(s.active&&!s.privateMutationRecoveryRequired&&!s.privateMutationInProgress&&!IsPresentationOpen(),"private_mutation_closed_boundary_required");
    Need(s.privateMutationSession>0&&s.privateMutations.size()<s.privateMutations.capacity(),"private_mutation_journal_capacity");
    Need(s.ownerIdentity.IsCurrent()&&s.networkIdentity.IsCurrent()&&s.network&&s.network->GetEnvironment()&&
        s.network->GetTimeStep()==s.frequency,"private_mutation_owner_changed");
    // Allocate before the first physical write. Publication later only moves
    // prepared digests and copies a shared_ptr into this reserved journal.
    auto result=std::shared_ptr<AxonePrivateMutationReceipt>(new AxonePrivateMutationReceipt(
        receivingBanks?AxonePrivateMutationReceipt::Kind::ReceivingBanks:AxonePrivateMutationReceipt::Kind::TerminalDelays,
        this,s.network.Get(),s.ownerIdentity,s.networkIdentity,s.privateMutationSession,s.privateMutations.size()+1,
        s.network->GetEnvironment()->GetTime().GetTime(),s.frequency,ControllerVersion.GetData(),s.runId,s.expectedTree,s.expectedReceiver));
    s.privateMutationInProgress=true;return result;
}
void NNeuronAxoneTimeLearner::PublishPrivateMutation(const std::shared_ptr<AxonePrivateMutationReceipt>& value,
    std::string afterTree,std::string afterReceiver){
    auto& s=*implementation;
    Need(value&&s.privateMutationInProgress&&!value->committed_&&value->producer_==this&&value->network_==s.network.Get()&&
        value->session_==s.privateMutationSession&&value->ordinal_==s.privateMutations.size()+1&&
        value->producerIdentity_.IsCurrent()&&value->networkIdentity_.IsCurrent(),"private_mutation_receipt_owner_or_sequence_changed");
    Need(s.network->GetEnvironment()->GetTime().GetTime()==value->clock_&&s.network->GetTimeStep()==value->frequency_,"private_mutation_advanced_clock");
    Need(afterTree==s.expectedTree&&afterReceiver==s.expectedReceiver&&afterTree.size()==64&&afterReceiver.size()==64,"private_mutation_receipt_revision_mismatch");
    Need(value->kind_==AxonePrivateMutationReceipt::Kind::TerminalDelays?value->beforeReceiver_==afterReceiver:value->beforeTree_==afterTree,
        "private_mutation_changed_other_physical_domain");
    value->afterTree_=std::move(afterTree);value->afterReceiver_=std::move(afterReceiver);value->committed_=true;
    s.privateMutations.push_back(value);s.privateMutationInProgress=false;
}
std::vector<std::shared_ptr<const AxonePrivateMutationReceipt>> NNeuronAxoneTimeLearner::PrivateMutationReceipts()const{
    return implementation->privateMutations;
}
bool NNeuronAxoneTimeLearner::IsPrivateMutationOpen()const{return implementation->privateMutationInProgress;}
bool NNeuronAxoneTimeLearner::PrivateMutationRecoveryRequired()const{return implementation->privateMutationRecoveryRequired;}
AxoneTrainingPeerState NNeuronAxoneTimeLearner::PeerState(bool checkCurrent)const{
    auto& s=*implementation;
    Need((bool(s.managed)!=bool(s.local))&&s.privateMutationSession>0&&!s.privateMutationInProgress&&!s.privateMutationRecoveryRequired,
        "peer_training_session_required");
    if(checkCurrent){s.Revision(true);s.CheckExposure();}
    auto result=s.managed?s.managed->PeerState():s.local->PeerState();result.session=s.privateMutationSession;
    result.treeRevision=s.expectedTree;result.receiverRevision=s.expectedReceiver;return result;
}
void NNeuronAxoneTimeLearner::AdoptPrivatePeer(const AxonePrivatePeerWitness& witness){
    auto& s=*implementation;const auto& update=witness.CheckPeer(this,PeerState(false));
    Need(update.treeRevision==s.treeObserver.Read(s.tree,s.treePorts,true).toStdString()&&
        update.receiverRevision==s.expectedReceiver&&update.receiverRevision==s.receiverObserver.Read(s.receiver,s.receiverPorts,true).toStdString(),
        "peer_transition_changed_selected_receiver_or_tree_proof");
    try{
        s.expectedTree=update.treeRevision;
        if(s.managed)s.managed->ApplyPeerRevision(update.revision);else s.local->ApplyPeerRevision(update.revision,update.changedReceiver);
        s.Revision(true);s.CheckExposure();PublishState();witness.ConsumePeer(this);
    }catch(...){s.privateMutationRecoveryRequired=true;s.active=false;s.Release();throw;}
}
void NNeuronAxoneTimeLearner::BeginPresentation(const std::vector<unsigned>& expectedSourceTicks,unsigned endTick,bool jointVerification){
    auto& state=*implementation;
    Need(!state.managed && ControllerVersion.GetData()==1,"terminal_diagnostic_requires_controller_version_1");
    Need(state.active && state.phase=="ReadyForPresentation","presentation_boundary_required");
    if(state.requested>=unsigned(MaximumPresentations.GetData())){state.phase="BudgetExhausted";state.active=false;state.Release();PublishState();return;}
    Need(expectedSourceTicks.size()==state.paths.size() && endTick>0 && endTick<=200000 &&
         expectedSourceTicks.front()>0 && expectedSourceTicks.back()<endTick &&
         std::is_sorted(expectedSourceTicks.begin(),expectedSourceTicks.end()) &&
         std::adjacent_find(expectedSourceTicks.begin(),expectedSourceTicks.end())==expectedSourceTicks.end(),"invalid_source_schedule_or_window");
    Need(state.sourceLife.IsAlive() && state.sourceDriverLife.IsAlive() && state.treeLife.IsAlive() && state.receiverLife.IsAlive() &&
         !state.sourceDriverLife.IsCurrent() && !state.treeLife.IsCurrent() && !state.receiverLife.IsCurrent(),"coordinator_must_reset_physical_nodes_before_presentation");
    Need(!jointVerification || (state.awaitingVerification && expectedSourceTicks==state.verificationSource),"fresh_verification_not_prepared");
    state.Revision(true);state.CheckExposure();
    state.sourceLife=state.source->ObserveLifecycle();state.sourceDriverLife=state.sourceDriver->ObserveLifecycle();
    state.treeLife=state.tree->ObserveLifecycle();state.receiverLife=state.receiver->ObserveLifecycle();
    state.input.clear();state.outputs.assign(state.paths.size(),{});state.expectedSource=expectedSourceTicks;
    state.endTick=endTick;state.startTime=GetEnvironment()->GetTime().GetDoubleTime();state.verify=jointVerification;
    state.sourceSeen=false;state.verified=false;state.proposedTicks.clear();++state.requested;state.phase="Observing";PublishState();
}
bool NNeuronAxoneTimeLearner::ACalculate(void){
 if(packet.enabled.GetData()){
     packet.calculate(*this,true);
     State=packet.phase.GetData();FailureReason=packet.error.GetData();
     return true;
 }
    auto& state=*implementation;
    if(state.local){
        if(state.local->Running()){const bool valid=state.local->Observe();PublishState();return valid;}
        PublishState();return true;
    }
    if(state.managed){
        if(state.managed->Running()){
            const bool valid=state.managed->Observe();PublishState();return valid;
        }
        PublishState();return true;
    }
    if(state.phase=="TerminalVerified"){
        try{state.Revision();state.CheckExposure();}
        catch(const std::exception& error){state.Invalid(error.what());}
        PublishState();return true;
    }
    if(state.phase!="Observing"){PublishState();return true;}
    try{
        state.Revision();
        // NDatasetBase arms its ordinary generator with Reset for every
        // one-shot. Observe the driver's presentation lifecycle instead of
        // treating those native emissions as a reset of the whole experiment.
        Need(state.sourceDriverLife.IsCurrent() && state.treeLife.IsCurrent() && state.receiverLife.IsCurrent(),"physical_reset_during_presentation");
        const unsigned tick=unsigned(state.input.size());Need(tick<=state.endTick,"presentation_window_exceeded");
        const double time=GetEnvironment()->GetTime().GetDoubleTime();
        Need(std::abs((time-state.startTime)-double(tick)/state.frequency)<=1e-12,"missing_duplicate_or_nonuniform_model_tick");
        AxoneLearnerSample sample;sample.tick=tick;sample.time=time;sample.source=Scalar(state.source->Output.GetData());
        sample.receiverDecisionPotential=state.zone->GetNeuralPotential();Need(std::isfinite(sample.receiverDecisionPotential),"nonfinite_receiver_decision_potential");
        for(const auto& path:state.paths){sample.terminalOutputs.push_back(Scalar(path.chain->Output.GetData()));
            sample.somaPotentials.push_back(Scalar(path.soma->SumPotential.GetData()));}
        if(sample.source>.5 && !state.sourceSeen){state.sourceSeen=true;++state.actual;}
        state.input.push_back(sample.source);for(std::size_t i=0;i<state.paths.size();++i)state.outputs[i].push_back(sample.terminalOutputs[i]);
        if(state.sink)state.sink(sample);
    }catch(const std::exception& error){state.Invalid(error.what());PublishState();return false;}
    PublishState();return true;
}
QJsonObject NNeuronAxoneTimeLearner::FinishPresentation(){
    auto& state=*implementation;
    Need(state.phase=="Observing" && state.input.size()==std::size_t(state.endTick)+1,"complete_presentation_window_required");
    try{
        state.Revision(true);const auto source=ExtractAxonePulseEvents(state.input,.5);
        Need(source.size()==state.expectedSource.size(),"source_event_count_mismatch");
        for(std::size_t i=0;i<source.size();++i)Need(source[i].onsetTick==state.expectedSource[i] && !source[i].rightCensored,"source_event_schedule_or_coverage_mismatch");
        for(const auto& event:source)Need(std::abs(double(event.endTick-event.onsetTick)/state.frequency-state.source->PulseLength.GetData())<=2./state.frequency,
                                        "actual_source_width_mismatch");
        QJsonArray observations;std::vector<unsigned> arrivals,current;state.proposedTicks.clear();
        for(std::size_t i=0;i<state.paths.size();++i){
            const auto events=ExtractAxonePulseEvents(state.outputs[i],.5);
            const auto match=AssignAxoneConductionEvents(source,events,0,state.endTick);
            Need(match.completeOneToOne && std::none_of(events.begin(),events.end(),[](const auto& event){return event.rightCensored;}),"terminal_packet_loss_extra_or_ambiguous_events");
            const auto pair=std::find_if(match.certainPairs.begin(),match.certainPairs.end(),[&](const auto& value){return value.input==i;});
            Need(pair!=match.certainPairs.end(),"selected_terminal_event_not_identified");
            arrivals.push_back(unsigned(events[pair->output].onsetTick));current.push_back(unsigned(std::floor(state.paths[i].delay->DelayTime.GetData()*state.frequency)));
            observations.append(QJsonObject{{"port",QString::fromStdString(state.paths[i].port)},{"events",Events(events)},
                {"selected_source_ordinal",int(i)},{"selected_output_ordinal",int(pair->output)},
                {"arrival_tick",int(arrivals.back())},{"current_delay_ticks",int(current.back())}});
        }
        const auto target=arrivals.back();const double tolerance=AlignmentTolerance.GetData()>0.?AlignmentTolerance.GetData():2./state.frequency;
        const unsigned maximum=unsigned(std::floor(MaximumInternodeDelay.GetData()*state.frequency));
        bool aligned=true;QJsonArray proposals;
        for(std::size_t i=0;i<state.paths.size();++i){
            const long long error=static_cast<long long>(target)-arrivals[i];
            aligned=aligned && std::abs(double(error)/state.frequency)<=tolerance;
            const long long raw=static_cast<long long>(current[i])+error;
            const unsigned projected=i+1==state.paths.size()?current[i]:unsigned(std::clamp(raw,1ll,static_cast<long long>(maximum)));
            state.proposedTicks.push_back(projected);
            proposals.append(QJsonObject{{"port",QString::fromStdString(state.paths[i].port)},{"raw_delay_ticks",double(raw)},
                {"proposed_delay_ticks",int(projected)},{"projection_residual_ticks",double(raw)-projected},
                {"arrival_error_ticks",double(error)}});
        }
        ++state.completed;
        state.last={{"kind","axone_terminal_diagnostic_observation"},{"schema_version",1},{"run_id",QString::fromStdString(state.runId)},
            {"objective","terminal_onset_diagnostic"},{"complete",true},{"joint_verification",state.verify},
            {"source_events",Events(source)},{"paths",observations},{"proposals",proposals},{"target_tick",int(target)},
            {"alignment_tolerance_s",tolerance},{"terminal_alignment_within_tolerance",aligned},
            {"tree_revision",QString::fromStdString(state.expectedTree)},{"receiver_revision",QString::fromStdString(state.expectedReceiver)},
            {"requested_presentations",int(state.requested)},{"actual_presentations",int(state.actual)},
            {"completed_observations",int(state.completed)},
            {"source_profile",state.sourceProfile},
            {"source_driver_component",QString::fromStdString(state.sourceDriver->GetName())},
            {"training_complete",false},{"amplitude_normalization_performed",false}};
        if(aligned && state.verify){state.verified=true;state.active=false;state.phase="TerminalVerified";state.Release();}
        else if(aligned){state.awaitingVerification=true;state.verificationSource=state.expectedSource;state.phase="ReadyForPresentation";}
        else{state.awaitingVerification=false;state.phase="ReadyForEdit";}
        PublishState();return state.last;
    }catch(const std::exception& error){state.Invalid(error.what());PublishState();throw;}
}
bool NNeuronAxoneTimeLearner::CommitProposedDelays(){
    auto& state=*implementation;Need(state.active && state.phase=="ReadyForEdit" && state.proposedTicks.size()==state.paths.size(),"closed_edit_boundary_required");
    try{state.Revision(true);state.CheckExposure();}
    catch(const std::exception& error){state.Invalid(error.what());PublishState();throw;}
    std::vector<double> old,proposed;bool changed=false;std::set<QString> editable;
    for(std::size_t i=0;i<state.paths.size();++i){const double current=state.paths[i].delay->DelayTime.GetData();old.push_back(current);
        const auto tick=state.proposedTicks[i];Need(tick>=1 && tick<=std::floor(MaximumInternodeDelay.GetData()*state.frequency),"proposed_delay_outside_scope");
        double next=current;if(std::floor(current*state.frequency)!=tick)next=std::nextafter(double(tick)/state.frequency,std::numeric_limits<double>::infinity());
        Need(std::isfinite(next) && std::floor(next*state.frequency)==tick,"unrepresentable_delay_proposal");proposed.push_back(next);changed=changed || next!=current;
        if(next!=current)editable.insert(QString::fromStdString("$."+state.paths[i].section+"."+state.paths[i].delay->GetName()));}
    const auto before=NmsdkTools::IdentifyModel(state.tree.Get(),state.treePorts);
    const auto invariant=DelayInvariant(before,editable);
    const auto oldExpectedTree=state.expectedTree;
    auto receipt=BeginPrivateMutation(false);
    try{
        for(std::size_t i=0;i<state.paths.size();++i){state.paths[i].delay->DelayTime=proposed[i];state.paths[i].delay->Build();
            Need(state.paths[i].delay->IsReady() && state.paths[i].delay->DelayTime.GetData()==proposed[i],"delay_edit_readback_failed");}
        state.CheckExposure();Need(state.receiverObserver.Read(state.receiver,state.receiverPorts,true).toStdString()==state.expectedReceiver,"edit_changed_receiver");
        Need(DelayInvariant(NmsdkTools::IdentifyModel(state.tree.Get(),state.treePorts),editable)==invariant,"delay_edit_changed_unowned_physics_or_graph");
        state.expectedTree=state.treeObserver.Read(state.tree,state.treePorts,true).toStdString();
        state.last.insert("committed_tree_revision",QString::fromStdString(state.expectedTree));
        state.last.insert("delay_edit_committed",true);state.last.insert("physical_parameters_changed",changed);
        state.phase="ReadyForPresentation";state.awaitingVerification=false;state.verified=false;PublishState();
        PublishPrivateMutation(receipt,state.expectedTree,state.expectedReceiver);return changed;
    }catch(const std::exception& error){
        state.reason=error.what();bool restored=true;
        try{for(std::size_t i=0;i<state.paths.size();++i){state.paths[i].delay->DelayTime=old[i];state.paths[i].delay->Build();
                Need(state.paths[i].delay->IsReady() && state.paths[i].delay->DelayTime.GetData()==old[i],"rollback_parameter_readback_failed");}
            Need(state.treeObserver.Read(state.tree,state.treePorts,true).toStdString()==oldExpectedTree&&
                state.receiverObserver.Read(state.receiver,state.receiverPorts,true).toStdString()==state.expectedReceiver&&
                state.network->GetEnvironment()->GetTime().GetTime()==receipt->clock_,"rollback_model_identity_failed");
            state.expectedTree=oldExpectedTree;state.CheckExposure();}
        catch(...){restored=false;}
        state.privateMutationInProgress=false;state.privateMutationRecoveryRequired=!restored;
        state.last.insert("delay_edit_committed",false);
        state.phase=restored?"EditRejected":"RollbackFailed";state.active=false;state.verified=false;state.Release();PublishState();throw;
    }
}
void NNeuronAxoneTimeLearner::CancelSession(const std::string& reason){
    Need(!implementation->privateMutationInProgress,"cannot_cancel_open_private_mutation");
    Need(!reason.empty(),"missing_cancellation_reason");implementation->reason=reason;implementation->phase="ExternalStop";
    if(implementation->managed)implementation->managed->Stop(reason);
    if(implementation->local)implementation->local->Stop(reason);
    implementation->active=false;implementation->verified=false;implementation->Release();PublishState();
}
void NNeuronAxoneTimeLearner::SetSampleSink(std::function<void(const AxoneLearnerSample&)> sink){
    Need(implementation->phase!="Observing","cannot_replace_sample_sink_during_presentation");implementation->sink=std::move(sink);
}
QJsonObject NNeuronAxoneTimeLearner::LastPresentation()const{return implementation->last;}
bool NNeuronAxoneTimeLearner::HasVerifiedTerminalAlignment()const{
    if(!implementation->verified)return false;
    try{implementation->Revision(true);implementation->CheckExposure();return true;}
    catch(const std::exception&){return false;}
}
void NNeuronAxoneTimeLearner::BeginManagedTraining(const std::string& runId,AxoneManagedTrainingConfig configuration){
    Need(ControllerVersion.GetData()==2,"managed_training_requires_controller_version_2");
    BeginSession(runId);auto& s=*implementation;
    try{
        Need(configuration.maximumPresentations==unsigned(MaximumPresentations.GetData()) &&
            configuration.maximumDelayTicks==unsigned(std::floor(MaximumInternodeDelay.GetData()*s.frequency)),
            "managed_limits_must_match_component_configuration");
        auto dataset=dynamic_pointer_cast<NDatasetMatrix>(s.sourceDriver);
        Need(dataset && dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true).Get()==s.source.Get(),
            "managed_training_requires_declared_dataset_generator");
        AxoneNativeProbeBindings physical;physical.network=s.network;physical.dataset=dataset;physical.tree=s.tree;physical.receiver=s.receiver;
        std::vector<UEPtr<NAxoneDelay>> delays;
        for(std::size_t i=0;i<s.paths.size();++i){const auto& path=s.paths[i];
            physical.paths.push_back({"axon_"+path.port,path.port,path.membrane,"Soma"+std::to_string(i+1)});delays.push_back(path.delay);}
        AxoneReceiverEditContext context;context.network=s.network;context.receiver=s.receiver;
        context.normalization=configuration.normalization;context.maximumSynapses=configuration.maximumSynapses;
        context.minimumResistance=configuration.minimumResistance;context.maximumResistance=configuration.maximumResistance;
        for(const auto& p:physical.paths)context.banks.push_back({p.membranePath,p.id,&s.tree->GetPortComponent(p.port)->Output});
        context.checkLease=[&s]{
            s.Revision(true,true);s.RefreshSynapses();s.CheckExposure();
            Need(s.delayAuthority.IsCurrent(),"managed_terminal_lease_lost");
        };
        AxoneManagedAuthority authority;
        authority.checkCurrent=[&s]{s.Revision(true);s.CheckExposure();};
        authority.editDelay=[this,&s](std::size_t index,unsigned ticks){
            Need(index+1<s.paths.size(),"managed_fixed_reference_delay_edit");
            s.proposedTicks.clear();for(const auto& p:s.paths)s.proposedTicks.push_back(unsigned(std::floor(p.delay->DelayTime.GetData()*s.frequency)));
            s.proposedTicks[index]=ticks;s.phase="ReadyForEdit";CommitProposedDelays();s.phase="ManagedBoundary";
        };
        authority.editBanks=[this,&s,context](const std::vector<AxoneBankParameters>& candidate){
            s.Revision(true);s.CheckExposure();
            auto receipt=BeginPrivateMutation(true);
            try{
            struct EditScope{bool& flag;explicit EditScope(bool& value):flag(value){flag=true;}~EditScope(){flag=false;}} edit(s.receiverEditInProgress);
            auto result=ApplyAxoneReceivingBanks(context,candidate,s.expectedReceiver);
            if(result.status==AxoneReceiverEditStatus::Applied){s.RefreshSynapses();s.RefreshReceiverIdentities();s.CheckExposure();
                Need(s.treeObserver.Read(s.tree,s.treePorts,true).toStdString()==s.expectedTree,"bank_edit_changed_axonal_tree");
                s.expectedReceiver=s.receiverObserver.Read(s.receiver,s.receiverPorts,true).toStdString();
                PublishPrivateMutation(receipt,s.expectedTree,s.expectedReceiver);}
            else if(result.rollbackVerified){s.RefreshSynapses();s.RefreshReceiverIdentities();s.Revision(true);s.CheckExposure();}
            if(result.status!=AxoneReceiverEditStatus::Applied){s.privateMutationInProgress=false;
                s.privateMutationRecoveryRequired=result.modelMayHaveChanged&&!result.rollbackVerified;}
            return result;
            }catch(...){
                // A failed receipt cannot authorize a peer refresh. Preserve
                // the actual physical state and stop this controller until
                // explicit recovery; never restart its algorithm silently.
                s.privateMutationInProgress=false;s.privateMutationRecoveryRequired=true;s.active=false;s.Release();throw;
            }
        };
        s.managed=std::make_unique<AxoneManagedTraining>(runId,std::move(physical),std::move(delays),std::move(configuration),std::move(authority));
        s.phase="ManagedBoundary";PublishState();
    }catch(const std::exception& error){s.reason=error.what();s.phase="InvalidBinding";s.active=false;s.Release();PublishState();throw;}
}
std::optional<AxoneManagedPresentation> NNeuronAxoneTimeLearner::NextManagedPresentation(){
    auto& s=*implementation;Need(bool(s.managed),"managed_training_not_started");
    try{auto result=s.managed->Next();if(s.managed->Terminal()){s.active=false;s.Release();}PublishState();return result;}
    catch(...){if(s.managed->Terminal()){s.active=false;s.Release();}PublishState();throw;}
}
void NNeuronAxoneTimeLearner::BeginManagedPresentation(){
    auto& s=*implementation;Need(s.managed && s.active,"managed_training_not_active");
    Need(s.sourceDriverLife.IsAlive() && s.treeLife.IsAlive() && s.receiverLife.IsAlive() &&
        !s.sourceDriverLife.IsCurrent() && !s.treeLife.IsCurrent() && !s.receiverLife.IsCurrent(),
        "coordinator_must_reset_physical_nodes_before_presentation");
    try{s.managed->Begin();}
    catch(...){if(s.managed->Terminal()){s.active=false;s.Release();}PublishState();throw;}
    s.sourceDriverLife=s.sourceDriver->ObserveLifecycle();s.treeLife=s.tree->ObserveLifecycle();s.receiverLife=s.receiver->ObserveLifecycle();
    PublishState();
}
AxoneNativeProbeResult NNeuronAxoneTimeLearner::FinishManagedPresentation(){
    auto& s=*implementation;Need(bool(s.managed),"managed_training_not_started");
    auto result=s.managed->Finish();if(s.managed->Terminal()){s.active=false;s.Release();}PublishState();return result;
}
QJsonObject NNeuronAxoneTimeLearner::ManagedTrainingReport()const{
    Need(bool(implementation->managed),"managed_training_not_started");return implementation->managed->Report();
}
void NNeuronAxoneTimeLearner::BeginLocalTraining(const std::string& runId,const AxoneLocalFeedbackBindings& feedback,AxoneLocalTrainingConfig configuration){
    Need(ControllerVersion.GetData()==3,"local_training_requires_controller_version_3");BeginSession(runId);auto& s=*implementation;
    try{
        Need(configuration.maximumPresentations==unsigned(MaximumPresentations.GetData()) &&
            configuration.maximumDelayTicks==unsigned(std::floor(MaximumInternodeDelay.GetData()*s.frequency)),"local_limits_must_match_component_configuration");
        if(feedback.cohort)feedback.cohort->CheckController(this);
        else Need(s.network->GetNumComponents()>0 && s.network->GetComponentByIndex(s.network->GetNumComponents()-1).Get()==this,
            "local_controller_must_observe_after_all_feedback_routes");
        auto dataset=dynamic_pointer_cast<NDatasetMatrix>(s.sourceDriver);
        Need(dataset && dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true).Get()==s.source.Get(),"local_training_requires_declared_dataset_generator");
        AxoneNativeProbeBindings physical;physical.network=s.network;physical.dataset=dataset;physical.tree=s.tree;physical.receiver=s.receiver;
        std::vector<UEPtr<NAxoneDelay>> delays;
        for(std::size_t i=0;i<s.paths.size();++i){const auto& path=s.paths[i];
            physical.paths.push_back({"axon_"+path.port,path.port,path.membrane,"Soma"+std::to_string(i+1)});delays.push_back(path.delay);}
        AxoneLocalAuthority authority;
        authority.checkCurrent=[&s]{
            s.Revision(true);s.CheckExposure();if(!s.active)return;
            Need(s.delayAuthority.IsCurrent(),"local_terminal_lease_lost");
        };
        authority.editDelays=[this,&s](const std::vector<unsigned>& candidate){
            Need(candidate.size()==s.paths.size() && candidate.back()==unsigned(std::floor(s.paths.back().delay->DelayTime.GetData()*s.frequency)),
                "local_batch_cannot_edit_fixed_reference");
            s.proposedTicks=candidate;s.phase="ReadyForEdit";const bool changed=CommitProposedDelays();s.phase="LocalBoundary";return changed;
        };
        s.local=std::make_unique<AxoneLocalTraining>(runId,physical,std::move(delays),feedback,std::move(configuration),std::move(authority));
        s.phase="LocalBoundary";PublishState();
    }catch(const std::exception& error){s.reason=error.what();s.phase="InvalidBinding";s.active=false;s.Release();PublishState();throw;}
}
std::optional<AxoneLocalPresentation> NNeuronAxoneTimeLearner::NextLocalPresentation(){
    auto& s=*implementation;Need(bool(s.local),"local_training_not_started");
    try{auto result=s.local->Next();if(s.local->Terminal()){s.active=false;s.Release();}PublishState();return result;}
    catch(...){if(s.local->Terminal()){s.active=false;s.Release();}PublishState();throw;}
}
void NNeuronAxoneTimeLearner::BeginLocalPresentation(){
    auto& s=*implementation;Need(s.local && s.active,"local_training_not_active");
    Need(s.sourceDriverLife.IsAlive() && s.treeLife.IsAlive() && s.receiverLife.IsAlive() &&
        !s.sourceDriverLife.IsCurrent() && !s.treeLife.IsCurrent() && !s.receiverLife.IsCurrent(),"coordinator_must_reset_physical_nodes_before_presentation");
    try{s.local->Begin();}catch(...){if(s.local->Terminal()){s.active=false;s.Release();}PublishState();throw;}
    s.sourceDriverLife=s.sourceDriver->ObserveLifecycle();s.treeLife=s.tree->ObserveLifecycle();s.receiverLife=s.receiver->ObserveLifecycle();PublishState();
}
AxoneNativeProbeResult NNeuronAxoneTimeLearner::FinishLocalPresentation(){
    auto& s=*implementation;Need(bool(s.local),"local_training_not_started");const auto result=s.local->Finish();
    if(s.local->Terminal()){s.active=false;s.Release();}PublishState();return result;
}
QJsonObject NNeuronAxoneTimeLearner::LocalTrainingReport()const{Need(bool(implementation->local),"local_training_not_started");return implementation->local->Report();}
bool NNeuronAxoneTimeLearner::IsTrained()const{
    if(packet.enabled.GetData())return packet.control.result.calibrated;
    if(implementation->local)return implementation->local->IsTrained();return implementation->managed && implementation->managed->IsTrained();
}
bool NNeuronAxoneTimeLearner::IsPresentationOpen()const{
    const auto& s=*implementation;
    return s.phase=="Observing" || (s.managed && s.managed->Running()) || (s.local && s.local->Running());
}
}
