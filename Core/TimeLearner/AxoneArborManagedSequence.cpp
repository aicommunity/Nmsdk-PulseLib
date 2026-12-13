#include "AxoneArborManagedSequence.h"
#include "ModelIdentity.h"
#include <QJsonArray>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
QString Text(const std::string& value){return QString::fromStdString(value);}
}
struct AxoneArborManagedSequence::Impl {
    std::string runId,phase="BetweenReceivers",reason,stopReason;
    AxoneArborBindings bindings;std::vector<AxoneArborManagedSequenceItem> items;
    std::size_t ordinal=0;bool recovery=false;
    AxoneArborTrainingControllerResult active;
    std::optional<AxoneManagedPresentation> pending;
    QJsonArray rows,windows;
    QJsonObject interrupted;
    RDK::UModuleIdentityObservation ownerIdentity,treeIdentity,controllerIdentity;
    std::vector<std::pair<RDK::UEPtr<NPulseNeuron>,QJsonObject>> unselected;
    std::vector<RDK::UModuleIdentityObservation> unselectedIdentities;
    void CheckOwner()const{
        Need(ownerIdentity.IsCurrent(),"arbor_sequence_owner_destroyed_or_replaced");
        Need(treeIdentity.IsCurrent(),"arbor_sequence_tree_destroyed_or_replaced");
    }
    QJsonObject RetainedReceiverIdentity(NPulseNeuron* receiver)const{
        CheckOwner();NmsdkTools::ModelBoundarySources ports;bool found=false;
        for(const auto& item:bindings.receivers)if(item.receiver.Get()==receiver){
            found=true;
            Need(receiver->GetOwner().Get()==bindings.network.Get() &&
                bindings.network->GetComponentL<NPulseNeuron>(receiver->GetName(),true).Get()==receiver,
                "arbor_sequence_unselected_receiver_no_longer_owned");
            for(const auto& path:item.paths){
                const auto terminal=bindings.tree->GetPortComponent(path.port);
                Need(terminal && ports.emplace(&terminal->Output,Text(path.id)).second,
                    "arbor_sequence_unselected_receiver_boundary_changed");
            }
        }
        Need(found,"arbor_sequence_unselected_receiver_not_declared");
        const auto identity=NmsdkTools::IdentifyModel(receiver,ports);
        Need(identity["valid"].toBool(),"arbor_sequence_invalid_unselected_receiver_identity");
        return identity;
    }
    void CheckController()const{
        CheckOwner();Need(active.controller && controllerIdentity.IsCurrent(),"arbor_sequence_controller_destroyed_or_replaced");
        Need(active.controller->GetOwner().Get()==bindings.network.Get() &&
            bindings.network->GetComponentL<NNeuronAxoneTimeLearner>(active.controller->GetName(),true).Get()==active.controller.Get(),
            "arbor_sequence_controller_no_longer_owned");
    }
    void CheckOtherReceivers()const{
        CheckOwner();
        for(std::size_t i=0;i<unselected.size();++i){const auto& saved=unselected[i];
            Need(unselectedIdentities[i].IsCurrent(),"arbor_sequence_unselected_receiver_destroyed_or_replaced");
            Need(RetainedReceiverIdentity(saved.first.Get())==saved.second,"arbor_sequence_unselected_receiver_changed");
        }
    }
    void CheckTerminalRevision(const QJsonObject& report)const{
        const auto revision=NmsdkTools::CanonicalModelDataSha256(InspectAxoneNativeModel(active.probeBindings));
        Need(report["current_model_revision"].toString()==revision,"arbor_sequence_terminal_model_changed");
    }
};
AxoneArborManagedSequence::AxoneArborManagedSequence(std::string runId,const AxoneArborBindings& bindings,
    std::vector<AxoneArborManagedSequenceItem> items):implementation(std::make_unique<Impl>()){
    auto& s=*implementation;Need(!runId.empty() && runId.size()<=120 && !items.empty() && items.size()<=16,
        "arbor_sequence_invalid_run_or_count");
    NmsdkTools::InspectAxoneArborBindings(bindings);s.bindings=bindings;s.runId=std::move(runId);s.items=std::move(items);
    s.ownerIdentity=bindings.network->ObserveIdentity();
    s.treeIdentity=bindings.tree->ObserveIdentity();
    std::set<std::string> selected;
    for(const auto& item:s.items){
        const auto& spec=item.controller;const AxoneArborReceiverBinding* receiver=nullptr;
        for(const auto& candidate:bindings.receivers)if(candidate.id==spec.receiverId)receiver=&candidate;
        Need(receiver && selected.insert(spec.receiverId).second && spec.controllerVersion==2,
            "arbor_sequence_unknown_duplicate_or_nonmanaged_receiver");
        const auto frequency=bindings.network->GetTimeStep();
        const double delayTicks=std::floor(spec.maximumInternodeDelay*frequency);
        Need(item.training.sourceIsi.size()==receiver->paths.size() &&
            item.training.maximumPresentations==spec.maximumPresentations &&
            std::isfinite(spec.maximumInternodeDelay) && spec.maximumInternodeDelay>0. &&
            std::isfinite(delayTicks) && delayTicks>=1. && delayTicks<=1000000. &&
            item.training.maximumDelayTicks==unsigned(delayTicks),
            "arbor_sequence_configuration_disagrees");
    }
}
AxoneArborManagedSequence::~AxoneArborManagedSequence(){
    try{if(implementation && implementation->active.controller)Stop("sequence_destroyed");}catch(...){}
}
void AxoneArborManagedSequence::StartNextReceiver(){
    auto& s=*implementation;Need(s.phase=="BetweenReceivers" && s.ordinal<s.items.size() && !s.active.controller,
        "arbor_sequence_receiver_boundary_required");
    try{
        s.CheckOwner();NmsdkTools::InspectAxoneArborBindings(s.bindings);s.unselected.clear();s.unselectedIdentities.clear();
        const auto& item=s.items[s.ordinal];
        for(const auto& receiver:s.bindings.receivers)if(receiver.id!=item.controller.receiverId){
            s.unselected.emplace_back(RDK::UEPtr<NPulseNeuron>(receiver.receiver.Get()),s.RetainedReceiverIdentity(receiver.receiver.Get()));
            s.unselectedIdentities.push_back(receiver.receiver->ObserveIdentity());
        }
        auto attached=AttachAxoneArborTrainingController(s.bindings,item.controller);
        s.active=attached;Need(attached.attached && !attached.recoveryRequired,"arbor_sequence_controller_attachment_failed");
        s.controllerIdentity=s.active.controller->ObserveIdentity();
        s.windows=QJsonArray{};s.active.controller->BeginManagedTraining(s.runId+"_"+item.controller.receiverId,item.training);
        s.phase="Ready";
    }catch(const std::exception& error){s.reason=error.what();s.recovery=s.recovery || s.active.recoveryRequired;s.phase="Failed";throw;}
}
std::optional<AxoneArborManagedSequencePresentation> AxoneArborManagedSequence::Next(){
    auto& s=*implementation;Need(s.phase=="Ready" || s.phase=="Armed","arbor_sequence_next_closed_boundary_required");
    try{
        s.CheckController();s.CheckOtherReceivers();s.pending=s.active.controller->NextManagedPresentation();
        if(!s.pending){s.phase="ReceiverComplete";return {};}
        s.phase="Armed";return AxoneArborManagedSequencePresentation{s.items[s.ordinal].controller.receiverId,s.ordinal,*s.pending};
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
void AxoneArborManagedSequence::Begin(){
    auto& s=*implementation;Need(s.phase=="Armed" && bool(s.pending),"arbor_sequence_pending_presentation_required");
    try{s.CheckController();s.CheckOtherReceivers();s.active.controller->BeginManagedPresentation();s.phase="Observing";}
    catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
AxoneNativeProbeResult AxoneArborManagedSequence::Finish(){
    auto& s=*implementation;Need(s.phase=="Observing" && bool(s.pending),"arbor_sequence_open_presentation_required");
    try{
        s.CheckController();auto result=s.active.controller->FinishManagedPresentation();s.CheckOtherReceivers();
        s.windows.append(QJsonObject{{"trial_id",Text(s.pending->request.trialId)},{"purpose",Text(s.pending->purpose)},
            {"capture_complete",result.captureComplete},{"packet_preserved",result.packetPreserved},
            {"observation_valid",result.evidence.observation.valid}});
        s.pending.reset();s.phase="Ready";return result;
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
void AxoneArborManagedSequence::CompleteReceiver(){
    auto& s=*implementation;Need(s.phase=="ReceiverComplete" && s.active.controller && !s.active.controller->IsPresentationOpen(),
        "arbor_sequence_terminal_receiver_required");
    try{
        s.CheckController();s.CheckOtherReceivers();const auto training=s.active.controller->ManagedTrainingReport();s.CheckTerminalRevision(training);
        const auto detachment=DetachAxoneArborTrainingController(s.bindings,*s.active.controller);
        s.recovery=s.recovery || detachment.recoveryRequired;
        s.rows.append(QJsonObject{{"receiver_id",Text(s.items[s.ordinal].controller.receiverId)},
            {"training_at_closed_session",training},{"presentations",s.windows},{"detachment",detachment.report},
            {"fresh_joint_evaluation_required",true},{"classifier_accepted",false}});
        if(detachment.detached)s.active.controller=0;
        Need(detachment.detached && detachment.retainedPhysicsVerified && !detachment.recoveryRequired,
            "arbor_sequence_controller_detachment_failed");
        s.CheckOtherReceivers();++s.ordinal;
        s.phase=s.ordinal==s.items.size()?"Complete":"BetweenReceivers";
    }catch(const std::exception& error){s.reason=error.what();s.recovery=true;s.phase="Failed";throw;}
}
void AxoneArborManagedSequence::Stop(const std::string& reason){
    auto& s=*implementation;Need(!reason.empty(),"arbor_sequence_missing_stop_reason");
    if(s.reason.empty())s.reason=reason;s.stopReason=reason;
    if(s.active.controller){
        try{s.CheckController();}catch(...){s.recovery=true;s.phase="Failed";throw;}
        s.interrupted["presentation_open"]=s.active.controller->IsPresentationOpen();
        try{s.interrupted["training_before_stop"]=s.active.controller->ManagedTrainingReport();}
        catch(const std::exception& error){s.interrupted["report_unavailable_reason"]=error.what();}
        s.active.controller->CancelSession(reason);
        const auto detachment=DetachAxoneArborTrainingController(s.bindings,*s.active.controller);
        s.recovery=s.recovery || detachment.recoveryRequired || !detachment.detached || !detachment.retainedPhysicsVerified;
        if(detachment.detached)s.active.controller=0;
    }
    s.pending.reset();s.phase="Stopped";
}
bool AxoneArborManagedSequence::Complete()const{return implementation->phase=="Complete";}
bool AxoneArborManagedSequence::RecoveryRequired()const{return implementation->recovery;}
QJsonObject AxoneArborManagedSequence::Report()const{
    const auto& s=*implementation;QJsonObject result{{"kind","axone_arbor_managed_sequential_training"},{"schema_version",1},
        {"run_id",Text(s.runId)},{"phase",Text(s.phase)},{"reason",Text(s.reason)},{"stop_reason",Text(s.stopReason)},{"sessions_complete",Complete()},
        {"recovery_required",s.recovery},{"receiver_count",int(s.items.size())},{"completed_receivers",int(s.ordinal)},
        {"receivers",s.rows},{"interleaved",false},{"shared_plasticity",false},{"physical_steps_performed_by_coordinator",0},
        {"old_certificates_transferred",false},{"classification_evaluated",false},{"fresh_joint_evaluation_required",true}};
    if(!s.active.report.isEmpty())result["latest_attachment"]=s.active.report;
    if(!s.interrupted.isEmpty())result["interrupted_session"]=s.interrupted;
    if(s.active.controller){
        try{s.CheckController();result["active_training"]=s.active.controller->ManagedTrainingReport();}
        catch(const std::exception& error){result["active_report_unavailable_reason"]=error.what();}
    }
    return result;
}
}
