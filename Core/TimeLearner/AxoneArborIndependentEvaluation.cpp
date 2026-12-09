#include "AxoneArborIndependentEvaluation.h"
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
bool Sha(const std::string& v){return v.size()==64 && std::all_of(v.begin(),v.end(),
    [](char c){return (c>='0' && c<='9') || (c>='a' && c<='f');});}
std::string Pattern(const AxoneArborEvaluationTrial& t){QJsonArray a;for(double v:t.isi)a.append(v);
    return NmsdkTools::CanonicalModelDataSha256(a).toStdString();}
bool Same(const AxoneArborEvaluationTrial& a,const AxoneArborEvaluationTrial& b){
    return a.sampleId==b.sampleId && a.isi==b.isi && a.sourceTicks==b.sourceTicks && a.endTick==b.endTick;
}
void Packet(const AxoneArborEvaluationTrial& t){
    Need(!t.sampleId.empty() && !t.isi.empty() && t.isi.size()<=4096 && t.isi.size()==t.sourceTicks.size() &&
        t.endTick>0 && t.endTick<=1000000,"arbor_eval_whole_packet");
    unsigned previous=0;
    for(unsigned i=0;i<t.isi.size();++i){Need(std::isfinite(t.isi[i]) && t.isi[i]>0. &&
        t.sourceTicks[i]>previous && t.sourceTicks[i]<t.endTick,"arbor_eval_packet_times");previous=t.sourceTicks[i];}
}
QJsonObject SourceModel(RDK::UEPtr<NPulseGeneratorTransit> source){
    const auto identity=NmsdkTools::IdentifyModel(source.Get());Need(identity["valid"].toBool(),"arbor_eval_source_identity");
    auto model=identity["model"].toObject();auto nodes=model["nodes"].toArray();Need(nodes.size()==1,"arbor_eval_source_children");
    auto n=nodes[0].toObject();auto p=n["parameters"].toObject();p.remove("Frequency");p.remove("Delay");
    n["parameters"]=p;nodes[0]=n;model["nodes"]=nodes;return model;
}
}
std::string AxoneArborEvaluationPhaseName(AxoneArborEvaluationPhase phase){
    switch(phase){case AxoneArborEvaluationPhase::IndependentTest:return "IndependentTest";
    case AxoneArborEvaluationPhase::HistoricalReadout:return "HistoricalReadout";
    case AxoneArborEvaluationPhase::ColdTargetReplay:return "ColdTargetReplay";}
    throw std::invalid_argument("arbor_eval_unknown_phase");
}
std::vector<std::vector<unsigned>> ProjectAxoneArborEvaluation(const AxoneArborEvaluationConfig& c){
    AxoneArborEvaluationPhaseName(c.phase);
    Need(!c.runId.empty() && Sha(c.exportManifestSha256) && Sha(c.calibrationReportSha256) && Sha(c.expectedTreeSha256) &&
        Sha(c.expectedSourceModelSha256) && Sha(c.expectedBindingsSha256) && c.frequency>0 && 1000000u%c.frequency==0 &&
        c.firstOrdinal<1000000 && !c.targets.empty() && c.targets.size()<=16 && !c.trials.empty() && c.trials.size()<=280 &&
        c.firstOrdinal+c.trials.size()<=1000000 && !c.calibrationFoils.empty() && c.calibrationFoils.size()<=63 &&
        !c.recipients.empty() && c.recipients.size()<=16 && c.maximumWindowScalars>0 && c.maximumWindowScalars<=16000000 &&
        c.maximumWindowEvents>0 && c.maximumWindowEvents<=1000000 && c.onSample && c.declareWindow && c.storeWindow,
        "arbor_eval_invalid_declaration");
    std::map<std::string,AxoneArborEvaluationTrial> targets;
    std::set<std::string> forbiddenHashes,calIds;std::set<std::vector<unsigned>> forbiddenTicks;
    for(const auto& row:c.calibrationFoils){Packet(row);Need(calIds.insert(row.sampleId).second &&
        forbiddenHashes.insert(Pattern(row)).second && forbiddenTicks.insert(row.sourceTicks).second,"arbor_eval_duplicate_Cal_foil");}
    auto independent=[&](const AxoneArborEvaluationTrial& row){Packet(row);
        Need(!calIds.count(row.sampleId) && !forbiddenHashes.count(Pattern(row)) && !forbiddenTicks.count(row.sourceTicks),
            "arbor_eval_Cal_foil_leaked_into_evaluation");};
    std::set<std::string> targetHashes;std::set<std::vector<unsigned>> targetTicks;
    for(const auto& row:c.targets){independent(row);Need(targets.emplace(row.sampleId,row).second &&
        targetHashes.insert(Pattern(row)).second && targetTicks.insert(row.sourceTicks).second,"arbor_eval_duplicate_target");}
    std::map<std::string,unsigned> indices;std::set<std::string> hashes;std::set<std::vector<unsigned>> ticks;
    for(unsigned i=0;i<c.trials.size();++i){const auto& row=c.trials[i];independent(row);
        Need(indices.emplace(row.sampleId,i).second && hashes.insert(Pattern(row)).second && ticks.insert(row.sourceTicks).second,
            "arbor_eval_duplicate_global_input");
        if(targets.count(row.sampleId))Need(Same(row,targets.at(row.sampleId)),"arbor_eval_changed_assigned_target");}
    std::set<std::string> receivers,usedTargets;
    const std::set<std::string> terminalCal{"Confirmed","NoMeasuredGap","CandidateRejected","ConfirmationFailed","BudgetExhausted","InvalidObservation"};
    for(const auto& r:c.recipients){Need(!r.receiverId.empty() && receivers.insert(r.receiverId).second &&
        targets.count(r.targetSampleId) && Sha(r.expectedModelSha256) && std::isfinite(r.expectedThreshold) &&
        r.expectedThreshold>0. && terminalCal.count(r.calibrationState),"arbor_eval_recipient_or_terminal_Cal");usedTargets.insert(r.targetSampleId);}
    Need(usedTargets.size()==targets.size(),"arbor_eval_unused_assigned_target");
    std::vector<std::vector<unsigned>> out(c.recipients.size());
    if(c.phase==AxoneArborEvaluationPhase::IndependentTest){
        Need(!c.testFoilSampleIds.empty() && c.testFoilSampleIds.size()<=256 &&
            c.trials.size()==targets.size()+c.testFoilSampleIds.size(),"arbor_eval_complete_Test_roster");
        std::set<std::string> foils;
        for(const auto& id:c.testFoilSampleIds)Need(indices.count(id) && !targets.count(id) && foils.insert(id).second,"arbor_eval_Test_foil_roster");
        for(unsigned i=0;i<c.trials.size();++i)Need(i<targets.size()?Same(c.trials[i],c.targets.at(i)):
            c.trials[i].sampleId==c.testFoilSampleIds.at(i-targets.size()),"arbor_eval_global_Test_order");
        for(unsigned i=0;i<c.recipients.size();++i){out[i].push_back(indices.at(c.recipients[i].targetSampleId));
            for(const auto& id:c.testFoilSampleIds)out[i].push_back(indices.at(id));}
    }else if(c.phase==AxoneArborEvaluationPhase::HistoricalReadout){
        Need(c.testFoilSampleIds.empty(),"arbor_eval_historical_is_not_primary_Test");
        for(const auto& target:c.targets)Need(indices.count(target.sampleId),"arbor_eval_historical_target_missing");
        for(auto& projection:out)for(unsigned i=0;i<c.trials.size();++i)projection.push_back(i);
    }else{
        Need(c.testFoilSampleIds.empty() && c.trials.size()==1 && targets.count(c.trials[0].sampleId),
            "arbor_eval_one_fresh_import_per_cold_target");
        for(unsigned i=0;i<c.recipients.size();++i)if(c.recipients[i].targetSampleId==c.trials[0].sampleId)out[i].push_back(0);
    }
    return out;
}
std::vector<AxoneArborRecognitionRecipient> DeclareAxoneArborEvaluationRequests(
    const AxoneArborEvaluationConfig& c,const AxoneArborEvaluationPresentation& p){
    ProjectAxoneArborEvaluation(c);
    Need(p.phase==c.phase && p.ordinal>=c.firstOrdinal && p.ordinal-c.firstOrdinal<c.trials.size() &&
        Same(p.trial,c.trials.at(p.ordinal-c.firstOrdinal)),"arbor_eval_request_not_from_design");
    std::vector<AxoneArborRecognitionRecipient> out;
    for(const auto& r:c.recipients){NativeRecognitionTrialRequest t;
        t.runId=c.runId+"/"+AxoneArborEvaluationPhaseName(c.phase)+"/"+r.receiverId;t.trialId="window"+std::to_string(p.ordinal);
        t.sampleId=p.trial.sampleId;t.label=t.sampleId==r.targetSampleId?"target":"foil";t.patternHash=Pattern(p.trial);
        t.pattern.Assign(int(p.trial.isi.size()),1,0.);for(unsigned j=0;j<p.trial.isi.size();++j)t.pattern(int(j),0)=p.trial.isi[j];
        t.duration=double(p.trial.endTick)/c.frequency;t.maximumSamples=std::size_t(p.trial.endTick)+1;
        t.recordThresholdPotential=true;t.somaLayout=RecognitionSomaLayout::FullPhysicalReceiver;out.push_back({r.receiverId,std::move(t)});}
    return out;
}
struct AxoneArborIndependentEvaluation::Impl {
    AxoneArborBindings b;AxoneArborEvaluationConfig c;
    RDK::UEPtr<NPulseGeneratorTransit> source;
    std::vector<RDK::UEPtr<NPulseLTZoneCommon>> zones;
    std::vector<RDK::UModuleIdentityObservation> identities;
    std::vector<NmsdkTools::ModelBoundarySources> ports;
    std::vector<std::vector<unsigned>> primary;
    std::optional<AxoneArborEvaluationPresentation> pending;
    std::optional<double> previousEnd;
    AxoneArborRecognitionRequest queued;
    AxoneArborRecognitionCapture capture;
    QJsonArray journal;
    std::set<std::string> references;
    unsigned index=0,requested=0,completed=0,actual=0;
    bool terminal=false,sourceSeen=false;
    std::string state="Ready",reason;
    void Check()const{
        for(const auto& identity:identities)Need(identity.IsCurrent(),"arbor_eval_physical_object_replaced");
        Need(b.network->GetEnvironment() && b.network->GetEnvironment()->GetModel()==b.network &&
            !b.network->GetEnvironment()->GetUseIndTimeStepFlag() && b.network->GetTimeStep()==c.frequency &&
            b.network->GetNumComponents()==int(b.receivers.size()+2) && b.network->GetComponentByIndex(0)==b.dataset &&
            b.network->GetComponentByIndex(1)==b.tree && b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true)==source &&
            NmsdkTools::CanonicalModelDataSha256(SourceModel(source)).toStdString()==c.expectedSourceModelSha256,
            "arbor_eval_frozen_source_or_scheduler_changed");
        const auto tree=NmsdkTools::IdentifyModel(b.tree.Get(),{{&source->Output,"source"}});
        Need(tree["valid"].toBool() && tree["sha256"].toString().toStdString()==c.expectedTreeSha256,"arbor_eval_frozen_tree_changed");
        for(unsigned i=0;i<b.receivers.size();++i){const auto& r=c.recipients[i];
            Need(b.network->GetComponentByIndex(i+2)==b.receivers[i].receiver && b.receivers[i].id==r.receiverId &&
                b.receivers[i].receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true)==zones[i] &&
                zones[i]->Threshold.GetData()==r.expectedThreshold,"arbor_eval_frozen_threshold_or_roster_changed");
            const auto model=NmsdkTools::IdentifyModel(b.receivers[i].receiver.Get(),ports[i]);
            Need(model["valid"].toBool() && model["sha256"].toString().toStdString()==r.expectedModelSha256,"arbor_eval_frozen_receiver_changed");}
    }
    void End(const std::string& why){terminal=true;state="InvalidObservation";reason=why;pending.reset();}
};
AxoneArborIndependentEvaluation::AxoneArborIndependentEvaluation(const AxoneArborBindings& b,AxoneArborEvaluationConfig c):
    implementation(std::make_unique<Impl>()){
    auto& s=*implementation;s.c=std::move(c);s.primary=ProjectAxoneArborEvaluation(s.c);s.b=b;
    Need(b.network && b.dataset && b.tree && b.receivers.size()==s.c.recipients.size(),"arbor_eval_complete_physical_roster");
    const auto description=NmsdkTools::InspectAxoneArborBindings(b);
    Need(NmsdkTools::CanonicalModelDataSha256(description).toStdString()==s.c.expectedBindingsSha256,"arbor_eval_frozen_bindings_mismatch");
    s.source=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(s.source),"arbor_eval_ordinary_source");
    s.identities={b.network->ObserveIdentity(),b.dataset->ObserveIdentity(),b.tree->ObserveIdentity(),s.source->ObserveIdentity()};
    const auto receivers=description["receivers"].toArray();
    for(unsigned i=0;i<b.receivers.size();++i){s.identities.push_back(b.receivers[i].receiver->ObserveIdentity());NmsdkTools::ModelBoundarySources ports;
        const auto paths=receivers[int(i)].toObject()["paths"].toArray();
        for(unsigned j=0;j<b.receivers[i].paths.size();++j){const auto& p=b.receivers[i].paths[j];
            const UIProperty* property=paths[int(j)].toObject()["source_endpoint"]==QJsonValue("tree_output")?
                static_cast<const UIProperty*>(&b.tree->Output):static_cast<const UIProperty*>(&b.tree->GetPortComponent(p.port)->Output);
            ports[property]=Text(p.id);}
        s.ports.push_back(std::move(ports));auto zone=b.receivers[i].receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
        Need(bool(zone),"arbor_eval_native_threshold_zone");RequireNativeScalarSpikeThreshold(*zone);
        s.identities.push_back(zone->ObserveIdentity());s.zones.push_back(zone);}
    s.Check();
}
AxoneArborIndependentEvaluation::~AxoneArborIndependentEvaluation()=default;
std::optional<AxoneArborEvaluationPresentation> AxoneArborIndependentEvaluation::Next(){
    auto& s=*implementation;Need(!s.capture.Queued() && !s.capture.Running(),"arbor_eval_close_current_window_first");if(s.terminal)return {};
    if(s.pending)return s.pending;
    try{s.Check();s.pending=AxoneArborEvaluationPresentation{s.c.phase,s.c.firstOrdinal+s.index,s.c.trials.at(s.index)};++s.requested;return s.pending;}
    catch(const std::exception& e){s.End(e.what());throw;}
}
void AxoneArborIndependentEvaluation::Queue(){
    auto& s=*implementation;Need(s.pending && !s.terminal && !s.capture.Queued() && !s.capture.Running(),"arbor_eval_pending_window_required");
    try{s.Check();const auto& p=*s.pending;AxoneArborRecognitionRequest request;auto& q=request.physical;
        q.runId=s.c.runId+"/"+AxoneArborEvaluationPhaseName(s.c.phase);q.trialId="window"+std::to_string(p.ordinal);
        q.sourceIsi=p.trial.isi;q.expectedSourceTicks=p.trial.sourceTicks;q.endTick=p.trial.endTick;q.maximumSamples=q.endTick+1;
        q.maximumScalarSamples=s.c.maximumWindowScalars;q.maximumRecordedEvents=s.c.maximumWindowEvents;q.expectedTreeSha256=s.c.expectedTreeSha256;
        request.maximumNativeScalars=s.c.maximumWindowScalars;request.maximumNativeEvents=s.c.maximumWindowEvents;
        request.recipients=DeclareAxoneArborEvaluationRequests(s.c,p);
        for(const auto& r:s.c.recipients)q.expectedReceiverSha256.push_back(r.expectedModelSha256);
        s.c.declareWindow(AxoneArborEvaluationPhaseName(s.c.phase),p.ordinal,request.recipients);s.Check();
        s.queued=request;s.sourceSeen=false;s.capture.Queue(s.b,std::move(request),[&s](const AxoneArborSample& sample,const std::vector<NativeRecognitionTrialSample>& frames){
            if(sample.source>.5 && !s.sourceSeen){s.sourceSeen=true;++s.actual;}s.c.onSample(sample,frames);});s.state="Queued";
    }catch(const std::exception& e){s.End(e.what());throw;}
}
void AxoneArborIndependentEvaluation::Begin(){
    auto& s=*implementation;
    try{s.Check();const auto now=s.b.network->GetEnvironment()->GetTime().GetDoubleTime();
        Need(!s.previousEnd || now>*s.previousEnd,"arbor_eval_absolute_clock_must_advance");s.capture.Begin();s.state="Capturing";}
    catch(const std::exception& e){s.End(e.what());throw;}
}
bool AxoneArborIndependentEvaluation::Observe(){return implementation->capture.Observe();}
AxoneArborRecognitionResult AxoneArborIndependentEvaluation::Finish(){
    auto& s=*implementation;Need(s.pending && s.capture.Running(),"arbor_eval_running_window_required");auto result=s.capture.Finish();
    try{const auto reference=s.c.storeWindow(AxoneArborEvaluationPhaseName(s.c.phase),s.pending->ordinal,result);
        Need(!reference.empty() && s.references.insert(reference).second,"arbor_eval_unique_durable_reference");QJsonArray hashes;
        for(const auto& o:result.observations)hashes.append(NmsdkTools::CanonicalModelDataSha256(NativeRecognitionTrialJson(o)));
        s.journal.append(QJsonObject{{"purpose",Text(AxoneArborEvaluationPhaseName(s.c.phase))},{"ordinal",int(s.pending->ordinal)},
            {"sample_id",Text(s.pending->trial.sampleId)},{"window_reference",Text(reference)},{"capture_complete",result.captureComplete},{"observation_sha256",hashes}});
        s.Check();Need(result.captureComplete && result.observations.size()==s.c.recipients.size(),"arbor_eval_incomplete_joint_observation");
        for(unsigned i=0;i<result.observations.size();++i)ValidateNativeRecognitionObservation(s.queued.recipients[i].trial,result.observations[i]);
        s.previousEnd=result.observations.front().end;++s.completed;++s.index;s.pending.reset();
        s.terminal=s.index==s.c.trials.size();s.state=s.terminal?"Finished":"Ready";
    }catch(const std::exception& e){s.End(e.what());throw;}
    return result;
}
bool AxoneArborIndependentEvaluation::Done()const{return implementation->terminal;}
bool AxoneArborIndependentEvaluation::Complete()const{
    const auto& s=*implementation;if(!s.terminal || s.state!="Finished")return false;
    try{s.Check();return true;}catch(const std::exception&){return false;}
}
QJsonObject AxoneArborIndependentEvaluation::Report()const{
    const auto& s=*implementation;QJsonArray recipients;
    for(unsigned i=0;i<s.c.recipients.size();++i){const auto& r=s.c.recipients[i];QJsonArray projection;
        for(unsigned j:s.primary[i])projection.append(Text(s.c.trials[j].sampleId));
        recipients.append(QJsonObject{{"receiver_id",Text(r.receiverId)},{"target_sample_id",Text(r.targetSampleId)},
            {"expected_model_sha256",Text(r.expectedModelSha256)},{"threshold",r.expectedThreshold},
            {"declared_calibration_state",Text(r.calibrationState)},{"primary_samples",projection}});}
    return {{"kind","axone_arbor_independent_evaluation"},{"schema_version",1},{"run_id",Text(s.c.runId)},
        {"purpose",Text(AxoneArborEvaluationPhaseName(s.c.phase))},{"state",Text(s.state)},{"reason",Text(s.reason)},
        {"frequency_hz",int(s.c.frequency)},{"first_ordinal",int(s.c.firstOrdinal)},
        {"finished",s.terminal},{"complete",Complete()},{"declared_global_presentations",int(s.c.trials.size())},
        {"requested_global_presentations",int(s.requested)},{"actual_global_presentations",int(s.actual)},
        {"completed_global_observations",int(s.completed)},{"journal",s.journal},{"recipients",recipients},
        {"export_manifest_sha256",Text(s.c.exportManifestSha256)},{"calibration_report_sha256",Text(s.c.calibrationReportSha256)},
        {"expected_tree_sha256",Text(s.c.expectedTreeSha256)},{"expected_bindings_sha256",Text(s.c.expectedBindingsSha256)},
        {"expected_source_model_sha256",Text(s.c.expectedSourceModelSha256)},
        {"external_export_and_Cal_archive_verified_by_this_component",false},{"training_attested",false},{"classification_attested",false},
        {"potentials_in_arbitrary_model_units",true},{"dense_trace_persistence_attested_by_this_component",false},{"full_P8_accepted",false}};
}
}
