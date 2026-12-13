#include "AxoneArborInterleavedTraining.h"
#include "ModelIdentity.h"
#include "NativeOperationChecks.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
QString Text(const std::string& value){return QString::fromStdString(value);}
QJsonArray Numbers(const std::vector<double>& values){QJsonArray out;for(double v:values)out.append(v);return out;}
}
struct AxoneArborInterleavedTraining::Impl {
    std::string runId,phase="Idle",stage="OriginalReferences",reason;
    AxoneArborBindings bindings;std::vector<AxoneArborInterleavedItem> items;
    const UEnvironment* environment=nullptr;unsigned frequency=0;
    std::unique_ptr<AxoneArborTrainingCohort> cohort;
    std::vector<UEPtr<NNeuronAxoneTimeLearner>> nodes;
    std::vector<UEPtr<NDatasetMatrix>> sourcePrograms;
    struct Watched {UEPtr<UContainer> node;UModuleIdentityObservation identity;UContainer* receivingRoot=nullptr;};
    std::vector<Watched> watched;
    QJsonObject expected,closedTraining;
    QJsonArray passiveReceiverPaths;
    QJsonArray packets,windows,steps,jointWindows;
    mutable QJsonArray invalidWholeDiagnostics;
    std::function<void(const AxoneArborSample&)> jointSink;
    std::optional<AxoneArborInterleavedPresentation> pending;
    std::optional<AxoneArborReadoutRequest> jointPending;
    AxoneArborReadout joint;
    std::size_t cursor=0,actor=0,jointOrdinal=0,initializedSessions=0;
    bool referenceBarrier=false,privateStep=false,detached=false,recovery=false;
    bool Managed(std::size_t i)const{return std::holds_alternative<AxoneManagedTrainingConfig>(items[i].training);}
    const std::vector<double>& Isi(std::size_t i)const{
        return std::visit([](const auto& c)->const std::vector<double>&{return c.sourceIsi;},items[i].training);
    }
    unsigned End(std::size_t i)const{return std::visit([](const auto& c){return c.endTick;},items[i].training);}
    void Watch(UContainer* node,UContainer* receiver=nullptr){
        watched.push_back({UEPtr<UContainer>(node),node->ObserveIdentity(),receiver});
        for(int i=0;i<node->GetNumComponents();++i)Watch(node->GetComponentByIndex(i).Get(),receiver);
    }
    void CaptureLives(){
        watched.clear();watched.push_back({UEPtr<UContainer>(bindings.network.Get()),bindings.network->ObserveIdentity(),nullptr});
        Watch(bindings.dataset.Get());Watch(bindings.tree.Get());
        for(const auto& receiver:bindings.receivers)Watch(receiver.receiver.Get(),receiver.receiver.Get());
    }
    void CheckLives(UContainer* replacedBank=nullptr)const{
        for(const auto& row:watched)if(!replacedBank||row.receivingRoot!=replacedBank||row.node.Get()==replacedBank)
            Need(row.identity.IsCurrent(),"arbor_interleaved_physical_object_replaced");
        Need(bindings.network->GetEnvironment().Get()==environment&&bindings.network->GetEnvironment()->GetModel()==bindings.network&&
            bindings.network->GetTimeStep()==frequency,"arbor_interleaved_environment_or_root_clock_changed");
        for(const auto& row:watched)if(!replacedBank||row.receivingRoot!=replacedBank||row.node.Get()==replacedBank)
            Need(row.node->GetTimeStep()==frequency,"arbor_interleaved_physical_clock_changed");
    }
    QJsonObject Whole()const{
        CheckLives();const auto identified=NmsdkTools::IdentifyModel(bindings.network.Get());
        if(!identified["valid"].toBool()){
            invalidWholeDiagnostics=identified["diagnostics"].toArray();
            auto detail=QJsonDocument(invalidWholeDiagnostics).toJson(QJsonDocument::Compact);
            if(detail.size()>8192)detail=detail.left(8192)+" [truncated]";
            throw std::invalid_argument("arbor_interleaved_invalid_whole_model:"+detail.toStdString());
        }
        auto model=identified["model"].toObject();auto records=model["nodes"].toArray();
        for(const auto& data:sourcePrograms){
            const auto generator=data->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
            Need(generator&&generator->Delay.GetData()==0.&&generator->PulseLength.GetData()>0.,"arbor_interleaved_source_driver_changed");
            const double frequency=!data->ResetDelay.GetData()&&data->GetOneShotEndTime(0)>0.?1./generator->PulseLength.GetData():0.;
            Need(generator->Frequency.GetData()==frequency,"arbor_interleaved_one_shot_control_changed");
            const auto path=Text("$."+data->GetName()+".Generator1");unsigned found=0;
            for(int i=0;i<records.size();++i){auto row=records[i].toObject();if(row["path"]!=QJsonValue(path))continue;
                auto parameters=row["parameters"].toObject();parameters.remove("Frequency");parameters.remove("Delay");
                row["parameters"]=parameters;records[i]=row;++found;}
            Need(found==1,"arbor_interleaved_source_identity_missing");
        }
        model["nodes"]=records;return model;
    }
    void Check()const{Need(Whole()==expected,"arbor_interleaved_unowned_between_step_change");}
    QJsonObject WithoutPacket(QJsonObject model)const{
        auto records=model["nodes"].toArray();unsigned found=0;const auto path=Text("$."+bindings.dataset->GetName());
        for(int i=0;i<records.size();++i){auto row=records[i].toObject();if(row["path"]!=QJsonValue(path))continue;
            auto parameters=row["parameters"].toObject();Need(parameters.contains("MatrixData"),"arbor_interleaved_matrix_parameter_missing");
            parameters.remove("MatrixData");row["parameters"]=parameters;records[i]=row;++found;}
        Need(found==1,"arbor_interleaved_dataset_identity_missing");model["nodes"]=records;return model;
    }
    void SelectPacket(std::size_t index,bool initializing=false){
        Need(!privateStep&&!pending&&!joint.Running(),"arbor_interleaved_packet_requires_closed_step");Check();
        if(initializing){
            // Progress requires a session on EVERY controller. During Start
            // the remaining controllers have none yet; no request has been
            // issued and the coordinator cannot have advanced the model.
            Need(phase=="Starting"&&cohort&&cohort->Attached()&&index==initializedSessions&&index<nodes.size(),
                "arbor_interleaved_packet_requires_ordered_session_initialization");
            for(const auto& node:nodes)Need(!node->IsPresentationOpen()&&!node->IsPrivateMutationOpen(),
                "arbor_interleaved_initialization_has_open_presentation_or_edit");
        }else if(cohort&&cohort->Attached())for(const auto& progress:cohort->Progress())
            Need(!progress.presentationPrepared&&!progress.presentationOpen,"arbor_interleaved_packet_has_pending_presentation");
        const auto before=expected;const auto time=bindings.network->GetEnvironment()->GetTime().GetTime();
        const auto& isi=Isi(index);auto data=bindings.dataset;
        Need(data->NumFeatures.GetData()==1&&data->NumSamples.GetData()==1&&data->Iteration.GetData()==0&&
            data->MaxSpikesPerFeature.GetData()==int(isi.size())&&data->MatrixData.GetRows()==int(isi.size())&&data->MatrixData.GetCols()==1,
            "arbor_interleaved_packet_shape_changed");
        bool changed=false;for(std::size_t i=0;i<isi.size();++i)changed|=data->MatrixData(int(i),0)!=isi[i];
        if(changed){MDMatrix<double> packet;packet.Assign(int(isi.size()),1,0.);
            for(std::size_t i=0;i<isi.size();++i)packet(int(i),0)=isi[i];
            const auto operationMarker=bindings.network->OperationFailureSequence();
            data->MatrixData=packet;
            // The public NDatasetMatrix setter invalidates Ready. Its native
            // Build validates dimensions, refreshes the playback cache and
            // resets ONLY this source subtree; the root clock and all peers
            // stay untouched. Do not repair readiness in Whole(): a foreign
            // write must still be rejected before this owned transaction.
            data->Build();
            Need(data->IsReady()&&data->IsInit(),"arbor_interleaved_owned_packet_source_not_ready");
            NmsdkTools::RequireNativeOperationsUnchanged(*bindings.network,operationMarker);
        }
        for(std::size_t i=0;i<isi.size();++i)Need(data->MatrixData(int(i),0)==isi[i],"arbor_interleaved_packet_readback_failed");
        const auto after=Whole();Need(WithoutPacket(before)==WithoutPacket(after)&&
            bindings.network->GetEnvironment()->GetTime().GetTime()==time,"arbor_interleaved_packet_changed_other_physics_or_clock");
        packets.append(QJsonObject{{"receiver_id",Text(items[index].controller.receiverId)},{"source_isi_s",Numbers(isi)},
            {"selection_boundary",initializing?"SessionInitialization":"ClosedPresentation"},
            {"matrix_changed",changed},{"source_rebuilt",changed},{"source_ready",data->IsReady()},
            {"before_model_sha256",NmsdkTools::CanonicalModelDataSha256(before)},
            {"after_model_sha256",NmsdkTools::CanonicalModelDataSha256(after)},
            {"only_declared_matrix_data_changed",true},{"physical_steps",0}});expected=after;
    }
    std::optional<AxoneArborInterleavedPresentation> Prepare(std::size_t index){
        if(Managed(index)){const auto p=nodes[index]->NextManagedPresentation();if(!p)return {};
            return AxoneArborInterleavedPresentation{items[index].controller.receiverId,p->purpose,index,p->inputIndex,p->request};}
        const auto p=nodes[index]->NextLocalPresentation();if(!p)return {};
        return AxoneArborInterleavedPresentation{items[index].controller.receiverId,p->purpose,index,p->inputIndex,p->request};
    }
    AxoneArborReadoutRequest JointRequest(std::size_t index){
        AxoneArborReadoutRequest q;q.runId=runId+"_joint";q.trialId="packet_"+std::to_string(index);
        q.sourceIsi=Isi(index);q.expectedSourceTicks=items[index].expectedSourceTicks;q.endTick=End(index);q.onSample=jointSink;
        const auto source=bindings.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        const auto tree=NmsdkTools::IdentifyModel(bindings.tree.Get(),{{&source->Output,"source"}});Need(tree["valid"].toBool(),"arbor_interleaved_joint_tree_invalid");
        q.expectedTreeSha256=tree["sha256"].toString().toStdString();
        // InspectAxoneArborBindings requires the caller's fresh Reset. Capture
        // its endpoint map at helper removal; NextJoint prepares a request
        // BEFORE the next caller Reset. Whole() guards every retained binding
        // and parameter between packets. BeginJoint still uses the real
        // passive readout's fresh-Reset and within-window checks.
        const auto& description=passiveReceiverPaths;
        Need(description.size()==int(bindings.receivers.size()),"arbor_interleaved_passive_endpoint_map_missing");
        for(std::size_t i=0;i<bindings.receivers.size();++i){const auto& receiver=bindings.receivers[i];NmsdkTools::ModelBoundarySources ports;
            const auto paths=description[int(i)].toObject()["paths"].toArray();
            for(std::size_t j=0;j<receiver.paths.size();++j){const auto& path=receiver.paths[j];const auto terminal=bindings.tree->GetPortComponent(path.port);
                const UIProperty* property=paths[int(j)].toObject()["source_endpoint"]==QJsonValue("tree_output")?
                    static_cast<const UIProperty*>(&bindings.tree->Output):static_cast<const UIProperty*>(&terminal->Output);
                Need(ports.emplace(property,Text(path.id)).second,"arbor_interleaved_joint_duplicate_endpoint");}
            const auto identity=NmsdkTools::IdentifyModel(receiver.receiver.Get(),ports);Need(identity["valid"].toBool(),"arbor_interleaved_joint_receiver_invalid");
            q.expectedReceiverSha256.push_back(identity["sha256"].toString().toStdString());}
        return q;
    }
    void Failed(const std::exception& error){reason=error.what();recovery=true;phase="Failed";}
};
AxoneArborInterleavedTraining::AxoneArborInterleavedTraining(std::string runId,const AxoneArborBindings& bindings,
    std::vector<AxoneArborInterleavedItem> items,std::function<void(const AxoneArborSample&)> sink):implementation(std::make_unique<Impl>()){
    auto& s=*implementation;Need(!runId.empty()&&runId.size()<=80&&!items.empty()&&items.size()<=16,"arbor_interleaved_invalid_run_or_count");
    NmsdkTools::InspectAxoneArborBindings(bindings);s.bindings=bindings;s.runId=std::move(runId);s.items=std::move(items);s.jointSink=std::move(sink);
    s.environment=bindings.network->GetEnvironment().Get();s.frequency=bindings.network->GetTimeStep();
    std::set<std::string> ids,names;const auto frequency=bindings.network->GetTimeStep();std::size_t pulses=0;
    for(std::size_t i=0;i<s.items.size();++i){auto& item=s.items[i];auto& spec=item.controller;const AxoneArborReceiverBinding* receiver=nullptr;
        for(const auto& candidate:bindings.receivers)if(candidate.id==spec.receiverId)receiver=&candidate;
        if(spec.controllerName=="ArborTrainer")spec.controllerName="ArborInterleaved_"+spec.receiverId;
        Need(receiver&&ids.insert(spec.receiverId).second&&names.insert(spec.controllerName).second&&
            spec.controllerVersion==(s.Managed(i)?2:3),"arbor_interleaved_unknown_duplicate_or_wrong_controller");
        const auto& isi=s.Isi(i);if(!pulses)pulses=isi.size();
        Need(isi.size()==pulses&&isi.size()==receiver->paths.size()&&isi.size()>=2&&isi.size()<=16&&
            item.expectedSourceTicks.size()==isi.size(),"arbor_interleaved_packet_dimensions");
        unsigned previous=0;double sum=0.;for(std::size_t j=0;j<isi.size();++j){sum+=isi[j];
            Need(std::isfinite(isi[j])&&isi[j]>=0.&&std::isfinite(sum)&&item.expectedSourceTicks[j]>previous&&
                item.expectedSourceTicks[j]<s.End(i),"arbor_interleaved_invalid_packet_or_source_tick");previous=item.expectedSourceTicks[j];}
        const double ticks=std::floor(spec.maximumInternodeDelay*frequency);
        Need(std::isfinite(spec.maximumInternodeDelay)&&spec.maximumInternodeDelay>0.&&std::isfinite(ticks)&&ticks>=1.&&ticks<=200000.,
            "arbor_interleaved_invalid_delay_range");
        std::visit([&](const auto& c){Need(c.maximumPresentations==spec.maximumPresentations&&c.maximumDelayTicks==unsigned(ticks),
            "arbor_interleaved_budget_or_delay_disagrees");},item.training);
        if(!s.Managed(i))Need(item.feedbackDelaySeconds.size()==isi.size(),"arbor_interleaved_feedback_dimensions");
    }
    s.CaptureLives();s.sourcePrograms.push_back(bindings.dataset);s.expected=s.Whole();
}
AxoneArborInterleavedTraining::~AxoneArborInterleavedTraining(){try{if(implementation&&implementation->cohort&&!implementation->detached)Stop("interleaved_owner_destroyed");}catch(...){} }
void AxoneArborInterleavedTraining::Start(){
    auto& s=*implementation;Need(s.phase=="Idle","arbor_interleaved_start_once_required");
    try{
        s.Check();std::vector<AxoneArborTrainingControllerSpec> specs;std::vector<AxoneArborTrainingFeedbackSpec> feedback;
        for(std::size_t i=0;i<s.items.size();++i){const auto& item=s.items[i];specs.push_back(item.controller);
            if(!s.Managed(i)){const auto& c=std::get<AxoneLocalTrainingConfig>(item.training);
                feedback.push_back({item.controller.receiverId,item.auxiliaryPrefix,c.feedbackMode,c.endTick,c.teacherFirstIsi,item.feedbackDelaySeconds});}}
        s.cohort=std::make_unique<AxoneArborTrainingCohort>(s.runId,s.bindings,std::move(specs),std::move(feedback));
        Need(s.cohort->Attach(),"arbor_interleaved_attachment_failed");
        for(const auto& row:s.cohort->Controllers())s.nodes.push_back(row.controller);
        // Watch all teacher programs before selecting the first packet. Each
        // Begin*Training validates its own full packet immediately, including
        // before any reference presentation; starting every session on the
        // original dataset cannot support different receiver targets.
        for(std::size_t i=0;i<s.items.size();++i)if(!s.Managed(i)){
            const auto feedback=s.cohort->Feedback(s.items[i].controller.receiverId);
            if(feedback.teacherDataset)s.sourcePrograms.push_back(feedback.teacherDataset);}
        s.expected=s.Whole();s.phase="Starting";
        for(std::size_t i=0;i<s.items.size();++i){const auto run=s.runId+"_"+s.items[i].controller.receiverId;
            s.SelectPacket(i,true);
            if(s.Managed(i))s.nodes[i]->BeginManagedTraining(run,std::get<AxoneManagedTrainingConfig>(s.items[i].training));
            else{const auto feedback=s.cohort->Feedback(s.items[i].controller.receiverId);
                s.nodes[i]->BeginLocalTraining(run,feedback,std::get<AxoneLocalTrainingConfig>(s.items[i].training));}
            ++s.initializedSessions;}
        s.expected=s.Whole();s.phase="Ready";
    }catch(const std::exception& error){s.Failed(error);throw;}
}
std::optional<AxoneArborInterleavedPresentation> AxoneArborInterleavedTraining::Next(){
    auto& s=*implementation;if(s.phase=="AwaitingFinalBarrier")return {};
    Need(s.phase=="Ready"||s.phase=="Armed","arbor_interleaved_next_requires_closed_window");if(s.pending)return s.pending;
    try{
        auto progress=s.cohort->Progress();for(const auto& row:progress)Need(row.phase!="InvalidObservation"&&row.phase!="ExternalStop","arbor_interleaved_failed_participant");
        if(!s.referenceBarrier){
            s.Check();s.referenceBarrier=std::all_of(progress.begin(),progress.end(),[](const auto& row){return row.originalReferencesComplete;});
            if(!s.referenceBarrier){for(std::size_t n=0;n<s.items.size();++n){const auto index=(s.cursor+n)%s.items.size();if(progress[index].originalReferencesComplete)continue;
                s.actor=index;s.SelectPacket(index);s.pending=s.Prepare(index);Need(bool(s.pending)&&s.pending->purpose=="CapturingReferences","arbor_interleaved_original_reference_required");
                s.phase="Armed";return s.pending;}}
            s.stage="PrivateTraining";
        }
        if(!s.privateStep){
            s.Check();bool found=false;for(std::size_t n=0;n<s.items.size();++n){const auto index=(s.cursor+n)%s.items.size();if(progress[index].terminal)continue;s.actor=index;found=true;break;}
            if(!found){s.phase="AwaitingFinalBarrier";return {};}
            s.SelectPacket(s.actor);s.cohort->BeginPrivateStep(s.items[s.actor].controller.receiverId);s.privateStep=true;
        }
        s.pending=s.Prepare(s.actor);Need(bool(s.pending),"arbor_interleaved_nonterminal_step_without_request");s.phase="Armed";return s.pending;
    }catch(const std::exception& error){s.Failed(error);throw;}
}
void AxoneArborInterleavedTraining::Begin(){
    auto& s=*implementation;Need(s.phase=="Armed"&&bool(s.pending),"arbor_interleaved_pending_window_required");
    try{if(!s.privateStep)s.Check();if(s.Managed(s.actor))s.nodes[s.actor]->BeginManagedPresentation();else s.nodes[s.actor]->BeginLocalPresentation();s.phase="Observing";}
    catch(const std::exception& error){s.Failed(error);throw;}
}
AxoneNativeProbeResult AxoneArborInterleavedTraining::Finish(){
    auto& s=*implementation;Need(s.phase=="Observing"&&bool(s.pending),"arbor_interleaved_open_window_required");
    try{
        auto result=s.Managed(s.actor)?s.nodes[s.actor]->FinishManagedPresentation():s.nodes[s.actor]->FinishLocalPresentation();
        s.windows.append(QJsonObject{{"receiver_id",Text(s.pending->receiverId)},{"purpose",Text(s.pending->purpose)},
            {"run_id",Text(s.pending->request.runId)},{"trial_id",Text(s.pending->request.trialId)},
            {"capture_complete",result.captureComplete},{"packet_preserved",result.packetPreserved},
            {"observation_valid",result.evidence.observation.valid},{"before_reference_barrier",!s.referenceBarrier}});
        s.pending.reset();
        if(!s.privateStep){s.Check();s.cursor=(s.actor+1)%s.items.size();}
        else if(s.cohort->PrivateStepReady(s.items[s.actor].controller.receiverId)){
            const auto proof=s.cohort->FinishPrivateStep();Need(bool(proof),"arbor_interleaved_private_witness_missing");
            const auto report=proof->Report();
            s.CheckLives(report["receiving_bank_changed"].toBool()?s.cohort->Controllers()[s.actor].probeBindings.receiver.Get():nullptr);
            s.CaptureLives();s.expected=s.Whole();s.steps.append(report);s.privateStep=false;s.cursor=(s.actor+1)%s.items.size();
        }
        s.phase="Ready";return result;
    }catch(const std::exception& error){s.Failed(error);throw;}
}
void AxoneArborInterleavedTraining::CompleteTraining(){
    auto& s=*implementation;Need(s.phase=="AwaitingFinalBarrier"&&!s.pending&&!s.privateStep,"arbor_interleaved_all_training_must_close_first");
    try{
        s.Check();for(const auto& row:s.cohort->Progress())Need(row.terminal&&!row.presentationOpen&&!row.presentationPrepared,"arbor_interleaved_terminal_barrier_required");
        s.closedTraining=s.cohort->Report();Need(s.cohort->Detach(),"arbor_interleaved_helper_detachment_failed");s.detached=true;s.nodes.clear();
        s.sourcePrograms.clear();s.sourcePrograms.push_back(s.bindings.dataset);s.CheckLives();s.CaptureLives();
        s.passiveReceiverPaths=NmsdkTools::InspectAxoneArborBindings(s.bindings)["receivers"].toArray();
        s.expected=s.Whole();s.stage="FreshJointReadout";s.phase="JointReady";
    }catch(const std::exception& error){s.Failed(error);throw;}
}
std::optional<AxoneArborReadoutRequest> AxoneArborInterleavedTraining::NextJoint(){
    auto& s=*implementation;if(s.phase=="Complete")return {};
    Need(s.phase=="JointReady"||s.phase=="JointArmed","arbor_interleaved_joint_barrier_not_ready");
    try{if(!s.jointPending){s.SelectPacket(s.jointOrdinal);s.jointPending=s.JointRequest(s.jointOrdinal);s.phase="JointArmed";}
        auto copy=*s.jointPending;copy.onSample={};return copy;
    }catch(const std::exception& error){s.Failed(error);throw;}
}
void AxoneArborInterleavedTraining::BeginJoint(){
    auto& s=*implementation;Need(s.phase=="JointArmed"&&bool(s.jointPending),"arbor_interleaved_joint_request_required");
    try{s.Check();s.joint.Begin(s.bindings,*s.jointPending);s.phase="JointObserving";}catch(const std::exception& error){s.Failed(error);throw;}
}
bool AxoneArborInterleavedTraining::ObserveJoint(){
    auto& s=*implementation;Need(s.phase=="JointObserving","arbor_interleaved_joint_window_not_open");
    try{return s.joint.Observe();}catch(const std::exception& error){s.Failed(error);throw;}
}
AxoneArborReadoutResult AxoneArborInterleavedTraining::FinishJoint(){
    auto& s=*implementation;Need(s.phase=="JointObserving"&&bool(s.jointPending),"arbor_interleaved_joint_window_not_open");
    try{auto result=s.joint.Finish();Need(result.captureComplete,"arbor_interleaved_incomplete_joint_window");s.Check();
        s.jointWindows.append(QJsonObject{{"packet_receiver_id",Text(s.items[s.jointOrdinal].controller.receiverId)},
            {"run_id",Text(s.jointPending->runId)},{"trial_id",Text(s.jointPending->trialId)},{"samples",int(result.samples)},
            {"observed_receivers",int(result.receivers.size())},{"capture_complete",true},{"classifier_accepted",false}});
        s.jointPending.reset();++s.jointOrdinal;s.phase=s.jointOrdinal==s.items.size()?"Complete":"JointReady";return result;
    }catch(const std::exception& error){s.Failed(error);throw;}
}
void AxoneArborInterleavedTraining::Stop(const std::string& reason){
    auto& s=*implementation;Need(!reason.empty(),"arbor_interleaved_stop_reason_required");if(s.reason.empty())s.reason=reason;
    if(s.joint.Running()){const auto partial=s.joint.Finish(reason);s.jointWindows.append(QJsonObject{{"interrupted",true},{"samples",int(partial.samples)},{"capture_complete",partial.captureComplete}});}
    if(s.cohort&&!s.detached){const bool closed=s.cohort->Cancel(reason);s.recovery|=!closed||s.cohort->RecoveryRequired();if(closed)s.detached=true;}
    s.pending.reset();s.jointPending.reset();s.phase="Stopped";
}
bool AxoneArborInterleavedTraining::TrainingComplete()const{return implementation->detached&&implementation->stage=="FreshJointReadout";}
bool AxoneArborInterleavedTraining::Complete()const{return implementation->phase=="Complete";}
bool AxoneArborInterleavedTraining::RecoveryRequired()const{return implementation->recovery||(implementation->cohort&&implementation->cohort->RecoveryRequired());}
QJsonObject AxoneArborInterleavedTraining::Report()const{
    const auto& s=*implementation;QJsonObject report{{"kind","axone_arbor_interleaved_training"},{"schema_version",1},{"run_id",Text(s.runId)},
        {"phase",Text(s.phase)},{"stage",Text(s.stage)},{"reason",Text(s.reason)},{"recovery_required",RecoveryRequired()},
        {"original_reference_barrier_complete",s.referenceBarrier},{"training_helpers_removed",s.detached},
        {"training_complete",TrainingComplete()},{"fresh_joint_pattern_readouts_complete",Complete()},
        {"receiver_training_count",int(s.items.size())},{"all_physical_receivers",int(s.bindings.receivers.size())},
        {"initialized_sessions",int(s.initializedSessions)},
        {"invalid_whole_model_diagnostics",s.invalidWholeDiagnostics},
        {"source_packet_selections",s.packets},{"presentations",s.windows},{"private_steps",s.steps},{"joint_readouts",s.jointWindows},
        {"closed_training_cohort",s.closedTraining},{"physical_steps_performed_by_coordinator",0},
        {"sessions_restarted",false},{"references_recaptured",false},{"source_packet_split",false},{"shared_plasticity",false},
        {"classifier_accepted",false},{"independent_Cal_Test_required",true},{"full_P8_accepted",false}};
    if(s.cohort)report["cohort"]=s.cohort->Report();return report;
}
}
