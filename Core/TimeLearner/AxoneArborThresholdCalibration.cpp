#include "AxoneArborThresholdCalibration.h"
#include "ModelIdentity.h"
#include "NativeRecognitionObservationValidation.h"
#include "NativeThresholdSupport.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool v,const char* why){if(!v)throw std::invalid_argument(why);}
QString Text(const std::string& v){return QString::fromStdString(v);}
QJsonArray Numbers(const std::vector<double>& v){QJsonArray a;for(double n:v)a.append(n);return a;}
std::string Pattern(const AxoneArborCalibrationTrial& t){return NmsdkTools::CanonicalModelDataSha256(Numbers(t.isi)).toStdString();}
QJsonObject WithoutThreshold(QJsonObject identity,const QString& path){
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();unsigned found=0;
    for(int i=0;i<nodes.size();++i){auto n=nodes[i].toObject();if(n["path"]!=QJsonValue(path))continue;
        auto p=n["parameters"].toObject();Need(p.contains("Threshold"),"arbor_cal_threshold_parameter");
        p.remove("Threshold");n["parameters"]=p;nodes[i]=n;++found;}
    Need(found==1,"arbor_cal_threshold_node");model["nodes"]=nodes;return model;
}
}
std::vector<std::vector<unsigned>> ProjectAxoneArborCalibration(const AxoneArborThresholdCalibrationConfig& c){
    Need(!c.runId.empty() && !c.recipients.empty() && c.recipients.size()<=16 && !c.foilSampleIds.empty() &&
        c.foilSampleIds.size()<=63 && c.trials.size()<=79 && c.maximumGlobalPresentations>=c.trials.size() &&
        c.maximumGlobalPresentations<=237 && c.maximumWindowScalars>0 && c.maximumWindowScalars<=16000000 &&
        c.maximumWindowEvents>0 && c.maximumWindowEvents<=1000000 && c.storeWindow && c.loadObservation,
        "arbor_cal_invalid_declaration");
    std::map<std::string,unsigned> indices;std::set<std::string> hashes;std::set<std::vector<unsigned>> ticks;
    for(unsigned i=0;i<c.trials.size();++i){const auto& t=c.trials[i];
        Need(!t.sampleId.empty() && indices.emplace(t.sampleId,i).second && !t.isi.empty() && t.isi.size()<=4096 &&
            t.isi.size()==t.sourceTicks.size() && t.endTick>0 && t.endTick<=1000000,"arbor_cal_trial_design");
        unsigned previous=0;
        for(unsigned j=0;j<t.isi.size();++j){Need(std::isfinite(t.isi[j]) && t.isi[j]>0. &&
            t.sourceTicks[j]>previous && t.sourceTicks[j]<=t.endTick,"arbor_cal_whole_packet");previous=t.sourceTicks[j];}
        Need(hashes.insert(Pattern(t)).second && ticks.insert(t.sourceTicks).second,"arbor_cal_duplicate_physical_input");
    }
    std::set<std::string> foils,targets,receivers;
    for(const auto& id:c.foilSampleIds)Need(indices.count(id) && foils.insert(id).second,"arbor_cal_foil_roster");
    std::vector<std::vector<unsigned>> out;
    for(const auto& r:c.recipients){
        Need(!r.receiverId.empty() && receivers.insert(r.receiverId).second && indices.count(r.targetSampleId) &&
            !foils.count(r.targetSampleId) && std::isfinite(r.minimumThreshold) && std::isfinite(r.maximumThreshold) &&
            r.minimumThreshold>0. && r.maximumThreshold>=r.minimumThreshold,"arbor_cal_recipient_design");
        ValidateCalibrationResponseWindow(r.response);targets.insert(r.targetSampleId);
        std::vector<unsigned> primary{indices.at(r.targetSampleId)};
        for(const auto& id:c.foilSampleIds)primary.push_back(indices.at(id));out.push_back(std::move(primary));
    }
    Need(indices.size()==targets.size()+foils.size(),"arbor_cal_undeclared_global_row");
    // One fixed order for every global pass; targets may be shared by recipients.
    for(unsigned i=0;i<c.trials.size();++i)Need(i<targets.size()?targets.count(c.trials[i].sampleId):
        c.trials[i].sampleId==c.foilSampleIds.at(i-targets.size()),"arbor_cal_global_phase_order");
    return out;
}
std::vector<AxoneArborRecognitionRecipient> DeclareAxoneArborCalibrationRequests(
    const AxoneArborThresholdCalibrationConfig& c,const AxoneArborCalibrationPresentation& p,unsigned frequency){
    ProjectAxoneArborCalibration(c);
    Need(frequency>0 && p.ordinal<c.maximumGlobalPresentations && p.thresholds.size()==c.recipients.size(),
        "arbor_cal_request_declaration_budget");
    const unsigned pass=p.ordinal/unsigned(c.trials.size());
    Need(pass<3 && p.purpose==std::vector<std::string>{"Characterization","Candidate","Confirmation"}.at(pass),
        "arbor_cal_request_phase_order");
    const auto& declared=c.trials.at(p.ordinal%c.trials.size());
    Need(p.trial.sampleId==declared.sampleId && p.trial.isi==declared.isi &&
        p.trial.sourceTicks==declared.sourceTicks && p.trial.endTick==declared.endTick,
        "arbor_cal_request_not_from_design");
    std::vector<AxoneArborRecognitionRecipient> out;
    for(unsigned i=0;i<c.recipients.size();++i){const auto& r=c.recipients[i];NativeRecognitionTrialRequest t;
        Need(std::isfinite(p.thresholds[i]) && p.thresholds[i]>0.,"arbor_cal_request_threshold");
        t.runId=c.runId+"/"+p.purpose+"/"+r.receiverId;t.trialId="window"+std::to_string(p.ordinal);
        t.sampleId=declared.sampleId;t.label=t.sampleId==r.targetSampleId?"target":"foil";t.patternHash=Pattern(declared);
        t.pattern.Assign(int(declared.isi.size()),1,0.);
        for(unsigned j=0;j<declared.isi.size();++j)t.pattern(int(j),0)=declared.isi[j];
        t.duration=double(declared.endTick)/frequency;t.maximumSamples=std::size_t(declared.endTick)+1;
        t.recordThresholdPotential=true;t.somaLayout=RecognitionSomaLayout::FullPhysicalReceiver;
        out.push_back({r.receiverId,std::move(t)});
    }
    return out;
}
struct AxoneArborThresholdCalibration::Impl {
    struct Recipient {
        RDK::UEPtr<NPulseLTZoneCommon> zone;
        RDK::UModuleIdentityObservation identity;
        QJsonObject protectedModel,proposal,candidate,confirmation;
        QString thresholdPath;
        double initial=0.,expected=0.;
        std::string state="Characterization",reason;
    };
    struct Stored {
        std::string reference;
        AxoneArborRecognitionRequest request;
        std::vector<QString> hashes;
    };
    AxoneArborBindings b;AxoneArborThresholdCalibrationConfig c;
    std::vector<std::vector<unsigned>> primary;
    std::vector<Recipient> recipients;
    std::vector<Stored> phase;
    QJsonArray bindingsDescription,journal,edits;
    RDK::UEPtr<NPulseGeneratorTransit> source;
    std::vector<RDK::UModuleIdentityObservation> identities;
    QJsonObject sourceModel,treeModel;
    std::vector<NmsdkTools::ModelBoundarySources> ports;
    std::string state="Characterization",reason;
    unsigned index=0,requested=0,completed=0,actual=0,frequency=0;
    bool terminal=false,sourceSeen=false;
    std::optional<double> previousEnd;
    std::optional<AxoneArborCalibrationPresentation> pending;
    AxoneArborRecognitionRequest queued;
    AxoneArborRecognitionCapture capture;
    std::set<std::string> storedReferences;
    QJsonObject Source()const{
        auto model=NmsdkTools::IdentifyModel(source.Get())["model"].toObject();auto nodes=model["nodes"].toArray();
        Need(nodes.size()==1,"arbor_cal_source_children");auto n=nodes[0].toObject();auto p=n["parameters"].toObject();
        p.remove("Frequency");p.remove("Delay");n["parameters"]=p;nodes[0]=n;model["nodes"]=nodes;return model;
    }
    QJsonObject Tree()const{return NmsdkTools::IdentifyModel(b.tree.Get(),{{&source->Output,"source"}});}
    QJsonObject Receiver(unsigned i)const{return NmsdkTools::IdentifyModel(b.receivers.at(i).receiver.Get(),ports.at(i));}
    void Check()const{
        for(const auto& identity:identities)Need(identity.IsCurrent(),"arbor_cal_physical_object_replaced");
        Need(b.network->GetTimeStep()==frequency && b.network->GetEnvironment()->GetModel()==b.network &&
            !b.network->GetEnvironment()->GetUseIndTimeStepFlag() && b.network->GetNumComponents()==int(b.receivers.size()+2) && b.network->GetComponentByIndex(0)==b.dataset &&
            b.network->GetComponentByIndex(1)==b.tree && b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==source &&
            Source()==sourceModel && Tree()==treeModel,"arbor_cal_shared_physics_changed");
        for(unsigned i=0;i<recipients.size();++i){const auto& r=recipients[i];
            Need(b.network->GetComponentByIndex(i+2)==b.receivers[i].receiver && r.identity.IsCurrent() &&
                b.receivers[i].receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true)==r.zone &&
                r.zone->Threshold.GetData()==r.expected && WithoutThreshold(Receiver(i),r.thresholdPath)==r.protectedModel,
                "arbor_cal_unowned_receiver_change");}
    }
    void End(const std::string& why){terminal=true;state="InvalidObservation";reason=why;pending.reset();}
    void ClosePhase(){
        Check();Need(phase.size()==c.trials.size(),"arbor_cal_incomplete_global_pass");bool continuePhase=false;
        for(unsigned i=0;i<recipients.size();++i){auto& r=recipients[i];if(r.state!=state)continue;
            std::vector<NativeRecognitionTrialRequest> requests;std::vector<NativeRecognitionTrialObservation> observations;
            for(unsigned slot:primary[i]){const auto& saved=phase.at(slot);const auto& request=saved.request.recipients.at(i).trial;
                auto o=c.loadObservation(saved.reference,b.receivers[i].id);
                Need(NmsdkTools::CanonicalModelDataSha256(NativeRecognitionTrialJson(o))==saved.hashes.at(i),"arbor_cal_stored_observation_changed");
                ValidateNativeRecognitionObservation(request,o);requests.push_back(request);observations.push_back(std::move(o));}
            const auto target=Pattern(c.trials.at(primary[i][0]));const auto& declared=c.recipients[i];
            if(state=="Characterization"){
                auto result=ProposeNativeThreshold(requests,observations,target,declared.response,declared.minimumThreshold,declared.maximumThreshold);
                r.proposal=result.evidence;
                if(!result.threshold){r.state="NoMeasuredGap";r.reason="shared_nonspiking_proposal_has_no_admissible_threshold";continue;}
                if(requested+2*c.trials.size()>c.maximumGlobalPresentations){r.state="BudgetExhausted";r.reason="complete_candidate_and_confirmation_not_reserved";continue;}
                const auto before=Receiver(i);r.zone->Threshold=*result.threshold;r.expected=*result.threshold;
                Need(r.zone->Threshold.GetData()==r.expected,"arbor_cal_threshold_readback");Check();
                edits.append(QJsonObject{{"receiver_id",Text(b.receivers[i].id)},{"before",before},{"after",Receiver(i)},
                    {"initial_threshold",r.initial},{"proposed_threshold",r.expected},{"only_parameter","LTZone.Threshold"}});
                r.state="Candidate";continuePhase=true;
            }else{
                const auto result=AssessNativeThresholdResponses(requests,observations,target,declared.response);
                if(state=="Candidate"){r.candidate=result.evidence;r.state=result.criterionMet?"Confirmation":"CandidateRejected";
                    if(!result.criterionMet)r.reason="actual_candidate_spikes_did_not_meet_shared_criterion";else continuePhase=true;}
                else{r.confirmation=result.evidence;r.state=result.criterionMet?"Confirmed":"ConfirmationFailed";
                    if(!result.criterionMet)r.reason="fresh_actual_spikes_did_not_confirm";}
            }
        }
        phase.clear();index=0;
        if(!continuePhase){terminal=true;state="Finished";return;}
        state=state=="Characterization"?"Candidate":"Confirmation";
    }
};
AxoneArborThresholdCalibration::AxoneArborThresholdCalibration(const AxoneArborBindings& b,AxoneArborThresholdCalibrationConfig c):
    implementation(std::make_unique<Impl>()){
    auto& s=*implementation;s.c=std::move(c);s.primary=ProjectAxoneArborCalibration(s.c);s.b=b;
    const auto description=NmsdkTools::InspectAxoneArborBindings(b);
    Need(b.receivers.size()==s.c.recipients.size(),"arbor_cal_complete_physical_roster");
    s.frequency=b.network->GetTimeStep();s.bindingsDescription=description["receivers"].toArray();s.source=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
    Need(bool(s.source),"arbor_cal_ordinary_source");s.sourceModel=s.Source();s.treeModel=s.Tree();Need(s.treeModel["valid"].toBool(),"arbor_cal_tree_identity");
    s.identities={b.network->ObserveIdentity(),b.dataset->ObserveIdentity(),b.tree->ObserveIdentity(),s.source->ObserveIdentity()};
    for(unsigned i=0;i<b.receivers.size();++i){Need(b.receivers[i].id==s.c.recipients[i].receiverId,"arbor_cal_receiver_order");
        s.identities.push_back(b.receivers[i].receiver->ObserveIdentity());NmsdkTools::ModelBoundarySources ports;
        const auto paths=s.bindingsDescription[int(i)].toObject()["paths"].toArray();
        for(unsigned j=0;j<b.receivers[i].paths.size();++j){const auto& p=b.receivers[i].paths[j];
            const UIProperty* property=paths[int(j)].toObject()["source_endpoint"]==QJsonValue("tree_output")?
                static_cast<const UIProperty*>(&b.tree->Output):static_cast<const UIProperty*>(&b.tree->GetPortComponent(p.port)->Output);
            ports[property]=Text(p.id);}
        s.ports.push_back(std::move(ports));Impl::Recipient r;r.zone=b.receivers[i].receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
        Need(bool(r.zone),"arbor_cal_native_threshold_zone");RequireNativeScalarSpikeThreshold(*r.zone);r.identity=r.zone->ObserveIdentity();
        r.initial=r.expected=r.zone->Threshold.GetData();Need(std::isfinite(r.initial),"arbor_cal_initial_threshold");
        r.thresholdPath=Text("$."+r.zone->GetLongName(b.receivers[i].receiver.Get()));r.protectedModel=WithoutThreshold(s.Receiver(i),r.thresholdPath);
        s.recipients.push_back(std::move(r));}
    s.Check();
}
AxoneArborThresholdCalibration::~AxoneArborThresholdCalibration()=default;
std::optional<AxoneArborCalibrationPresentation> AxoneArborThresholdCalibration::Next(){
    auto& s=*implementation;Need(!s.capture.Queued() && !s.capture.Running(),"arbor_cal_close_current_window_first");if(s.terminal)return {};
    if(s.pending)return s.pending;
    try{s.Check();Need(s.requested<s.c.maximumGlobalPresentations,"arbor_cal_global_presentation_budget");
        AxoneArborCalibrationPresentation p;p.purpose=s.state;p.ordinal=s.requested++;p.trial=s.c.trials.at(s.index);
        for(const auto& r:s.recipients)p.thresholds.push_back(r.expected);s.pending=std::move(p);return s.pending;
    }catch(const std::exception& e){s.End(e.what());throw;}
}
void AxoneArborThresholdCalibration::Queue(){
    auto& s=*implementation;Need(s.pending && !s.terminal && !s.capture.Queued() && !s.capture.Running(),"arbor_cal_pending_window_required");
    try{s.Check();const auto& p=*s.pending;AxoneArborRecognitionRequest request;auto& q=request.physical;
        q.runId=s.c.runId+"/"+s.state;q.trialId="window"+std::to_string(p.ordinal);q.sourceIsi=p.trial.isi;q.expectedSourceTicks=p.trial.sourceTicks;
        q.endTick=p.trial.endTick;q.maximumSamples=q.endTick+1;q.maximumScalarSamples=s.c.maximumWindowScalars;
        q.expectedTreeSha256=s.treeModel["sha256"].toString().toStdString();request.maximumNativeScalars=s.c.maximumWindowScalars;
        request.maximumNativeEvents=s.c.maximumWindowEvents;
        request.recipients=DeclareAxoneArborCalibrationRequests(s.c,p,s.frequency);
        for(unsigned i=0;i<s.recipients.size();++i)
            q.expectedReceiverSha256.push_back(s.Receiver(i)["sha256"].toString().toStdString());
        s.queued=request;s.sourceSeen=false;s.capture.Queue(s.b,std::move(request),[&s](const AxoneArborSample& sample,const std::vector<NativeRecognitionTrialSample>& frames){
            if(sample.source>.5 && !s.sourceSeen){s.sourceSeen=true;++s.actual;}if(s.c.onSample)s.c.onSample(sample,frames);});
    }catch(const std::exception& e){s.End(e.what());throw;}
}
void AxoneArborThresholdCalibration::Begin(){
    auto& s=*implementation;
    try{s.Check();const auto now=s.b.network->GetEnvironment()->GetTime().GetDoubleTime();
        Need(!s.previousEnd || now>*s.previousEnd,"arbor_cal_absolute_clock_must_advance");s.capture.Begin();
    }catch(const std::exception& e){s.End(e.what());throw;}
}
bool AxoneArborThresholdCalibration::Observe(){return implementation->capture.Observe();}
AxoneArborRecognitionResult AxoneArborThresholdCalibration::Finish(){
    auto& s=*implementation;Need(s.pending && s.capture.Running(),"arbor_cal_running_window_required");auto result=s.capture.Finish();
    try{const auto reference=s.c.storeWindow(s.state,s.pending->ordinal,result);
        Need(!reference.empty() && s.storedReferences.insert(reference).second,"arbor_cal_unique_durable_window_reference");
        s.Check();Need(result.captureComplete && result.observations.size()==s.recipients.size(),"arbor_cal_incomplete_joint_observation");
        Impl::Stored stored;stored.reference=reference;stored.request=s.queued;QJsonArray hashes;
        for(unsigned i=0;i<result.observations.size();++i){const auto& o=result.observations[i];ValidateNativeRecognitionObservation(s.queued.recipients[i].trial,o);
            const auto hash=NmsdkTools::CanonicalModelDataSha256(NativeRecognitionTrialJson(o));stored.hashes.push_back(hash);hashes.append(hash);}
        s.previousEnd=result.observations.front().end;s.phase.push_back(std::move(stored));++s.completed;
        s.journal.append(QJsonObject{{"purpose",Text(s.state)},{"ordinal",int(s.pending->ordinal)},{"sample_id",Text(s.pending->trial.sampleId)},
            {"thresholds",Numbers(s.pending->thresholds)},{"window_reference",Text(reference)},{"observation_sha256",hashes}});
        s.pending.reset();if(++s.index==s.c.trials.size())s.ClosePhase();
    }catch(const std::exception& e){s.End(e.what());throw;}
    return result;
}
bool AxoneArborThresholdCalibration::Done()const{return implementation->terminal;}
std::vector<bool> AxoneArborThresholdCalibration::Confirmed()const{
    const auto& s=*implementation;bool current=true;try{s.Check();}catch(const std::exception&){current=false;}
    std::vector<bool> out;for(const auto& r:s.recipients)out.push_back(current && s.terminal && s.state=="Finished" && r.state=="Confirmed");return out;
}
QJsonObject AxoneArborThresholdCalibration::Report()const{
    const auto& s=*implementation;QJsonArray recipients;const auto confirmed=Confirmed();
    for(unsigned i=0;i<s.recipients.size();++i){const auto& r=s.recipients[i];QJsonArray primary;
        for(unsigned slot:s.primary[i])primary.append(Text(s.c.trials[slot].sampleId));
        recipients.append(QJsonObject{{"receiver_id",Text(s.c.recipients[i].receiverId)},{"target_sample_id",Text(s.c.recipients[i].targetSampleId)},
            {"primary_calibration_samples",primary},{"state",Text(r.state)},{"reason",Text(r.reason)},{"calibration_confirmed",bool(confirmed[i])},
            {"initial_threshold",r.initial},{"current_threshold",r.expected},{"proposal",r.proposal},{"candidate",r.candidate},{"confirmation",r.confirmation}});}
    return {{"kind","axone_arbor_threshold_calibration"},{"schema_version",1},{"run_id",Text(s.c.runId)},{"state",Text(s.state)},{"reason",Text(s.reason)},
        {"finished",s.terminal},{"requested_global_presentations",int(s.requested)},{"actual_global_presentations",int(s.actual)},
        {"completed_global_observations",int(s.completed)},{"maximum_global_presentations",int(s.c.maximumGlobalPresentations)},
        {"recipients",recipients},{"journal",s.journal},{"threshold_edits",s.edits},{"potentials_in_arbitrary_model_units",true},
        {"proposal_algorithm","nonspiking-native-ltz-bracket-v2"},{"response_algorithm","post-anchor-target-whole-window-foil-v1"},
        {"other_receivers_targets_used_for_primary_calibration",false},{"independent_test_performed",false},{"training_attested",false},{"full_P8_accepted",false}};
}
}
