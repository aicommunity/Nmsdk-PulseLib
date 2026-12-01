#include "AxoneThresholdCalibration.h"
#include "ModelIdentity.h"
#include "NativeThresholdSupport.h"
#include "NativeRecognitionObservationValidation.h"
#include "NativeTrainingBindings.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool value,const char* reason){if(!value)throw std::invalid_argument(reason);}
QString Text(const std::string& value){return QString::fromStdString(value);}
QJsonValue Maybe(const std::optional<double>& value){return value?QJsonValue(*value):QJsonValue(QJsonValue::Null);}
QJsonObject Protected(QJsonObject identity,const QString& path){
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();bool found=false;
    for(int i=0;i<nodes.size();++i){auto node=nodes[i].toObject();if(node["path"]!=QJsonValue(path))continue;
        auto parameters=node["parameters"].toObject();Need(parameters.contains("Threshold"),"axone_calibration_threshold_parameter_missing");
        parameters.remove("Threshold");node["parameters"]=parameters;nodes[i]=node;found=true;}
    Need(found,"axone_calibration_threshold_node_missing");model["nodes"]=nodes;return model;
}
}
struct AxoneThresholdCalibration::Impl {
    AxoneNativeProbeBindings physical;AxoneThresholdCalibrationConfig config;
    RDK::UEPtr<NPulseGeneratorTransit> source;RDK::UEPtr<NPulseLTZoneCommon> zone;
    RDK::UModuleLifecycleObservation networkLife,sourceLife,zoneLife,datasetReset,treeReset,receiverReset;
    QJsonObject initial,protectedReceiver,editRecord,proposalRecord,searchAssessment,confirmationAssessment;
    QString zonePath;double originalThreshold=0.,expectedThreshold=0.;std::optional<double> proposal;
    std::string state="Characterization",reason;bool terminal=false,sourceSeen=false;
    unsigned requested=0,actual=0,completed=0,index=0;
    std::optional<double> previousEnd;
    std::optional<AxoneCalibrationPresentation> pending;
    AxoneRecognitionCapture capture;
    std::vector<NativeRecognitionTrialRequest> phaseRequests;
    std::vector<NativeRecognitionTrialObservation> phaseObservations;
    QJsonArray journal;
    explicit Impl(const AxoneNativeProbeBindings& value):physical(value){}
    QJsonObject Receiver()const{
        NmsdkTools::ModelBoundarySources ports;for(const auto& path:physical.paths){auto terminal=physical.tree->GetPortComponent(path.port);
            Need(bool(terminal),"axone_calibration_terminal_missing");ports.emplace(&terminal->Output,Text(path.id));}
        const auto identity=NmsdkTools::IdentifyModel(physical.receiver.Get(),ports);Need(identity["valid"].toBool(),"axone_calibration_receiver_identity_invalid");return identity;
    }
    void Check()const{
        Need(networkLife.IsAlive() && sourceLife.IsAlive() && zoneLife.IsAlive() && datasetReset.IsAlive() && treeReset.IsAlive() && receiverReset.IsAlive(),
            "axone_calibration_released_physical_node");
        Need(physical.network->GetComponentL<NDatasetMatrix>(physical.dataset->GetName(),true)==physical.dataset &&
            physical.network->GetComponentL<NAxoneTreeChain>(physical.tree->GetName(),true)==physical.tree &&
            physical.network->GetComponentL<NPulseNeuron>(physical.receiver->GetName(),true)==physical.receiver &&
            physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==source &&
            physical.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true)==zone,"axone_calibration_physical_node_replaced");
        const auto identity=InspectAxoneNativeModel(physical);
        for(const auto* key:{"tree_sha256","source","frequency_hz","root_order","paths"})Need(identity[key]==initial[key],"axone_calibration_unowned_context_changed");
        Need(Protected(Receiver(),zonePath)==protectedReceiver && zone->Threshold.GetData()==expectedThreshold,
            "axone_calibration_unowned_receiver_or_threshold_changed");
    }
    void End(const std::string& value,const std::string& why){state=value;reason=why;terminal=true;pending.reset();}
    void Apply(double threshold){
        Check();const auto before=Receiver();const auto beforeRevision=InspectAxoneNativeModel(physical);
        zone->Threshold=threshold;Need(zone->Threshold.GetData()==threshold,"axone_calibration_threshold_readback");expectedThreshold=threshold;Check();
        editRecord={{"kind","axone_calibration_threshold_edit"},{"before",before},{"after",Receiver()},
            {"before_physical_identity",beforeRevision},{"after_physical_identity",InspectAxoneNativeModel(physical)},
            {"original_threshold",originalThreshold},{"proposed_threshold",threshold},{"scope","LTZone.Threshold only"}};
    }
    void ClosePhase(){
        if(state=="Characterization"){
            auto measured=ProposeNativeThreshold(phaseRequests,phaseObservations,config.trainingPatternHash,config.window,
                config.minimumThreshold,config.maximumThreshold);proposal=measured.threshold;proposalRecord=measured.evidence;
            if(!proposal){End("NoMeasuredGap","shared_nonspiking_proposal_has_no_admissible_threshold");return;}
            if(requested+2*config.trials.size()>config.maximumPresentations){End("BudgetExhausted","complete_candidate_and_confirmation_not_reserved");return;}
            Apply(*proposal);state="Candidate";
        }else{
            const auto measured=AssessNativeThresholdResponses(phaseRequests,phaseObservations,config.trainingPatternHash,config.window);
            if(state=="Candidate"){searchAssessment=measured.evidence;
                if(!measured.criterionMet){End("CandidateRejected","actual_candidate_spikes_did_not_meet_shared_criterion");return;}state="Confirmation";
            }else{confirmationAssessment=measured.evidence;
                End(measured.criterionMet?"Confirmed":"ConfirmationFailed",measured.criterionMet?"":"fresh_actual_spikes_did_not_confirm");return;}
        }
        index=0;phaseRequests.clear();phaseObservations.clear();
    }
};
AxoneThresholdCalibration::AxoneThresholdCalibration(const AxoneNativeProbeBindings& physical,AxoneThresholdCalibrationConfig config):
    implementation(std::make_unique<Impl>(physical)){
    auto& s=*implementation;s.config=std::move(config);const auto& c=s.config;
    Need(physical.network && physical.dataset && physical.tree && physical.receiver && !c.runId.empty() && !c.trainingPatternHash.empty() &&
        c.trials.size()>=2 && c.trials.size()<=64 && c.maximumPresentations>=c.trials.size() && c.maximumPresentations<=2048 &&
        std::isfinite(c.minimumThreshold) && std::isfinite(c.maximumThreshold) && c.minimumThreshold>0. && c.maximumThreshold>=c.minimumThreshold,
        "axone_calibration_invalid_declaration");ValidateCalibrationResponseWindow(c.window);
    std::set<std::string> ids,labels;
    for(const auto& trial:c.trials){NativeRecognitionTrialExecutor validation;validation.Queue(trial);
        Need(trial.recordThresholdPotential && trial.resetPolicy==RecognitionResetPolicy::PerTrial && ids.insert(trial.trialId).second &&
            ((trial.label=="target")== (trial.patternHash==c.trainingPatternHash)),"axone_calibration_trial_design_changed");labels.insert(trial.label);}
    Need(labels==std::set<std::string>{"target","foil"},"axone_calibration_unbalanced_characterization");
    s.source=physical.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);s.zone=physical.receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
    Need(s.source && s.zone,"axone_calibration_source_or_zone_missing");RequireNativeScalarSpikeThreshold(*s.zone);
    s.originalThreshold=s.expectedThreshold=s.zone->Threshold.GetData();Need(std::isfinite(s.originalThreshold),"axone_calibration_nonfinite_initial_threshold");
    s.zonePath=QString::fromStdString("$."+s.zone->GetLongName(physical.receiver.Get()));s.initial=InspectAxoneNativeModel(physical);
    Need(s.initial["root_order"].toArray()==QJsonArray{QString::fromStdString(physical.dataset->GetName()),QString::fromStdString(physical.tree->GetName()),
        QString::fromStdString(physical.receiver->GetName())},"axone_calibration_requires_passive_three_root_model");
    s.protectedReceiver=Protected(s.Receiver(),s.zonePath);s.networkLife=physical.network->ObserveLifecycle();s.sourceLife=s.source->ObserveLifecycle();
    s.zoneLife=s.zone->ObserveLifecycle();s.datasetReset=physical.dataset->ObserveLifecycle();s.treeReset=physical.tree->ObserveLifecycle();s.receiverReset=physical.receiver->ObserveLifecycle();s.Check();
}
AxoneThresholdCalibration::~AxoneThresholdCalibration()=default;
std::optional<AxoneCalibrationPresentation> AxoneThresholdCalibration::Next(){
    auto& s=*implementation;Need(!s.capture.Running(),"axone_calibration_close_current_window_first");if(s.terminal)return {};if(s.pending)return s.pending;
    try{s.Check();Need(s.requested<s.config.maximumPresentations,"axone_calibration_presentation_budget");
        AxoneCalibrationPresentation p;p.purpose=s.state;p.threshold=s.expectedThreshold;p.request=s.config.trials.at(s.index);
        p.request.runId=s.config.runId+"/"+s.state;++s.requested;s.sourceSeen=false;s.pending=p;return p;
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());throw;}
}
void AxoneThresholdCalibration::Begin(){
    auto& s=*implementation;Need(s.pending && !s.terminal && !s.capture.Running(),"axone_calibration_pending_presentation_required");
    try{s.Check();Need(!s.datasetReset.IsCurrent() && !s.treeReset.IsCurrent() && !s.receiverReset.IsCurrent(),"axone_calibration_coordinator_must_reset_all_physics");
        const auto now=s.physical.network->GetEnvironment()->GetTime().GetDoubleTime();
        Need(!s.previousEnd || now>*s.previousEnd,"axone_calibration_absolute_clock_must_advance_between_windows");
        s.capture.Begin(s.physical,s.pending->request,[&s](const AxoneNativeSample& raw,const NativeRecognitionTrialSample& native){
            if(raw.source>.5 && !s.sourceSeen){s.sourceSeen=true;++s.actual;}if(s.config.onSample)s.config.onSample(raw,native);});
        s.datasetReset=s.physical.dataset->ObserveLifecycle();s.treeReset=s.physical.tree->ObserveLifecycle();s.receiverReset=s.physical.receiver->ObserveLifecycle();
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());throw;}
}
bool AxoneThresholdCalibration::Observe(){return implementation->capture.Observe();}
AxoneRecognitionCaptureResult AxoneThresholdCalibration::Finish(){
    auto& s=*implementation;Need(s.pending && s.capture.Running(),"axone_calibration_running_window_required");auto result=s.capture.Finish();
    try{s.Check();Need(result.observation.complete && result.observation.valid,"axone_calibration_incomplete_native_observation");
        ValidateNativeRecognitionObservation(s.pending->request,result.observation);++s.completed;s.previousEnd=result.observation.end;
        QJsonObject entry{{"purpose",Text(s.state)},{"threshold",s.expectedThreshold},
            {"physical_identity",result.physical.identity},{"tree_model_identity",result.physical.treeModelIdentity},
            {"receiver_model_identity",result.physical.receiverModelIdentity}};
        const auto observation=NativeRecognitionTrialJson(result.observation);
        if(s.config.retainFullJournal)entry["observation"]=observation;
        else entry["observation_sha256"]=NmsdkTools::CanonicalModelDataSha256(observation);
        s.journal.append(entry);
        s.phaseRequests.push_back(s.pending->request);s.phaseObservations.push_back(result.observation);s.pending.reset();
        if(++s.index==s.config.trials.size())s.ClosePhase();
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());}
    return result;
}
bool AxoneThresholdCalibration::Done()const{return implementation->terminal;}
bool AxoneThresholdCalibration::Confirmed()const{const auto& s=*implementation;if(!s.terminal || s.state!="Confirmed")return false;
    try{s.Check();return true;}catch(const std::exception&){return false;}}
bool AxoneThresholdCalibration::ExportReady()const{
    if(!Confirmed())return false;const auto& s=*implementation;
    try{const auto target=std::find_if(s.config.trials.begin(),s.config.trials.end(),[](const auto& t){return t.label=="target";});
        return target!=s.config.trials.end() && s.physical.network->IsReady() && s.physical.network->IsInit() &&
            s.physical.dataset->IsReady() && s.physical.dataset->IsInit() && s.physical.tree->IsReady() && s.physical.tree->IsInit() &&
            s.physical.receiver->IsReady() && s.physical.receiver->IsInit() && !s.datasetReset.IsCurrent() && !s.treeReset.IsCurrent() &&
            !s.receiverReset.IsCurrent() && NativeTrainingPatternEqual(s.physical.dataset->MatrixData.GetData(),target->pattern) &&
            s.physical.dataset->ResetDelay.GetData() && s.source->Frequency.GetData()==0.;}catch(const std::exception&){return false;}
}
QJsonObject AxoneThresholdCalibration::Report()const{
    const auto& s=*implementation;return {{"kind","axone_threshold_calibration_attempt"},{"schema_version",1},{"run_id",Text(s.config.runId)},
        {"state",Text(s.state)},{"reason",Text(s.reason)},{"calibration_complete",Confirmed()},{"export_ready",ExportReady()},
        {"requested_presentations",int(s.requested)},{"actual_presentations",int(s.actual)},{"completed_observations",int(s.completed)},
        {"maximum_presentations",int(s.config.maximumPresentations)},{"training_pattern_hash",Text(s.config.trainingPatternHash)},
        {"minimum_threshold",s.config.minimumThreshold},{"maximum_threshold",s.config.maximumThreshold},
        {"response_anchor",s.config.window.anchor==CalibrationAnchor::LastStimulus?"last_stimulus":"onset"},
        {"response_begin_offset",s.config.window.beginOffset},{"response_end_offset",Maybe(s.config.window.endOffset)},
        {"reject_target_outside_window",s.config.window.rejectTargetOutsideWindow},
        {"initial_threshold",s.originalThreshold},{"expected_current_threshold",s.expectedThreshold},{"proposed_threshold",Maybe(s.proposal)},
        {"proposal",s.proposalRecord},{"threshold_edit",s.editRecord},{"candidate_assessment",s.searchAssessment},
        {"fresh_confirmation_assessment",s.confirmationAssessment},{"journal",s.journal},
        {"proposal_algorithm","nonspiking-native-ltz-bracket-v2"},{"response_algorithm","post-anchor-target-whole-window-foil-v1"},
        {"calibration_input","actual LTZone.Potential and actual generator/LTZone event histories"},
        {"raw_lt_input_is_separate",true},{"independent_test_performed",false},{"training_attested",false},{"training_certificate_transferred",false}};
}
}
