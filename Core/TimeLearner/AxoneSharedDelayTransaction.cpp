#include "AxoneSharedDelayTransaction.h"
#include "AxoneArborSandbox.h"
#include "AxoneDelayAuthority.h"
#include "AxoneTreeDependencies.h"
#include "NativeOperationChecks.h"
#include "NativeRecognitionObservationValidation.h"
#include "NativeThresholdSupport.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
using namespace RDK;
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
QJsonArray Numbers(const std::vector<double>& values){QJsonArray out;for(double value:values)out.append(value);return out;}
std::string PatternHash(const std::vector<double>& isi){return NmsdkTools::CanonicalModelDataSha256(Numbers(isi)).toStdString();}
void Collect(UEPtr<UContainer> node,std::vector<UEPtr<UContainer>>& nodes){
    nodes.push_back(node);for(int i=0;i<node->GetNumComponents();++i)Collect(node->GetComponentByIndex(i),nodes);
}
QJsonObject Invariant(const QJsonObject& identity,const std::set<QString>& edited){
    Need(identity["valid"].toBool(),"shared_delay_invalid_model_identity");auto model=identity["model"].toObject();QJsonArray nodes;std::set<QString> seen;
    for(const auto& entry:model["nodes"].toArray()){auto node=entry.toObject();const auto path=node["path"].toString();
        if(edited.count(path)){auto parameters=node["parameters"].toObject();Need(parameters.contains("DelayTime"),"shared_delay_missing_parameter");
            parameters.remove("DelayTime");node["parameters"]=parameters;seen.insert(path);}nodes.append(node);}
    Need(seen==edited,"shared_delay_missing_edit_scope");model["nodes"]=nodes;return model;
}
void SetPattern(const AxoneArborBindings& b,const std::vector<double>& isi){
    MDMatrix<double> matrix;matrix.Assign(int(isi.size()),1,0.);for(std::size_t i=0;i<isi.size();++i)matrix(int(i),0)=isi[i];
    const auto marker=b.network->OperationFailureSequence();b.dataset->MaxSpikesPerFeature=int(isi.size());b.dataset->MatrixData=matrix;
    Need(b.dataset->Build(),"shared_delay_private_source_build_failed");NmsdkTools::RequireNativeOperationsUnchanged(*b.network,marker);
    NmsdkTools::InitializeNative(b.network.Get());
}
void Rest(const AxoneArborBindings& b){
    const auto marker=b.network->OperationFailureSequence();b.network->GetEnvironment()->GetTime().SetTime(0);b.network->Reset();
    NmsdkTools::RequireNativeOperationsUnchanged(*b.network,marker);
}
double Scalar(const MDMatrix<double>& data){Need(data.GetSize()==1 && std::isfinite(data(0,0)),"shared_delay_invalid_scalar");return data(0,0);}
void History(const MDMatrix<double>& raw,double time,std::optional<double>& watermark,std::vector<double>& frame,
        std::vector<double>& accumulated,std::uint64_t& scalars,std::uint64_t maximum){
    Need(raw.GetRows()==1 && raw.GetCols()>=0 && std::uint64_t(raw.GetCols())<=maximum-scalars,"shared_delay_history_budget_or_shape");
    scalars+=std::uint64_t(raw.GetCols());std::optional<double> previous;
    for(int i=0;i<raw.GetCols();++i){const double value=raw(0,i);
        Need(std::isfinite(value) && value>=0. && value<=time && (!previous || value>*previous),"shared_delay_invalid_native_history");
        previous=value;frame.push_back(value);if(!watermark || value>*watermark)accumulated.push_back(value);}
    if(previous && (!watermark || *previous>*watermark))watermark=previous;
}
QJsonObject Classify(const NativeRecognitionTrialObservation& o,const AxoneSharedDelayCriterion& criterion){
    ValidateNativeRecognitionObservation(o.request,o);
    const auto bounds=CalibrationResponseBounds(criterion.response,o.begin,o.end,o.stimulusTimes.front(),o.stimulusTimes.back());
    unsigned early=0,inside=0,late=0;for(double spike:o.spikeTimes){
        if(Detail::After(bounds.first,spike))++early;else if(Detail::After(spike,bounds.second))++late;else ++inside;}
    const bool target=o.request.label=="target",hit=target?inside>0:!o.spikeTimes.empty();
    const bool correct=target?(hit && (!criterion.response.rejectTargetOutsideWindow || (early==0 && late==0))):!hit;
    return {{"receiver",QString::fromStdString(criterion.receiverId)},{"trial",QString::fromStdString(o.request.sampleId)},
        {"label",QString::fromStdString(o.request.label)},{"pattern_sha256",QString::fromStdString(o.request.patternHash)},
        {"complete",true},{"correct",correct},{"hit",hit},{"early",int(early)},{"inside",int(inside)},{"late",int(late)},
        {"response_begin_s",bounds.first},{"response_end_s",bounds.second},{"samples",int(o.samples.size())},
        {"model_sha256",QString::fromStdString(o.modelBefore)},{"stimulus_times_s",Numbers(o.stimulusTimes)},{"spike_times_s",Numbers(o.spikeTimes)}};
}
}

struct AxoneSharedDelayTransaction::Impl {
    struct Edit {UEPtr<NAxoneDelay> live;UModuleIdentityObservation identity;double oldValue=0.;QString path;};
    UEPtr<UContainer> permissionOwner;
    UModuleIdentityObservation permissionOwnerIdentity;
    AxoneDelayAuthority authority;
    AxoneArborSandbox sandbox;
    AxoneArborBindings working;
    AxoneSharedDelayConfig config;
    std::vector<Edit> edits;
    std::vector<UModuleIdentityObservation> identities;
    std::vector<double> originalIsi;
    AxoneTreeDependencyResult dependencies;
    QJsonObject before,proposed,report;
    QString imagesFingerprint;
    QJsonArray baseline,candidate;
    std::set<QString> editable;
    std::string phase="Idle";
    ULongTime workingTime=0;
    unsigned frequency=0;
    explicit Impl(UContainer* owner):permissionOwner(owner),authority(owner){
        Need(owner!=nullptr,"shared_delay_missing_permission_owner");permissionOwnerIdentity=owner->ObserveIdentity();
    }
    void State(const std::string& next){phase=next;report["state"]=QString::fromStdString(next);}
    bool CurrentIdentities() const{
        if(!permissionOwnerIdentity.IsCurrent())return false;
        for(const auto& identity:identities)if(!identity.IsCurrent())return false;
        return true;
    }
    bool Release(){authority.Release();const bool cleared=sandbox.Clear();if(!cleared)State("RecoveryRequired");return cleared;}
    void Validate(){
        Need(permissionOwnerIdentity.IsCurrent() && working.network && working.tree && working.dataset,"shared_delay_invalid_owner_or_binding");
        Need(!config.runId.empty() && config.edits.size()>0 && config.edits.size()<=4096 && config.trials.size()>=2 && config.trials.size()<=1024,
            "shared_delay_invalid_design_size");
        Need(config.criteria.size()==working.receivers.size() && bool(config.onSample),"shared_delay_complete_criteria_and_raw_sink_required");
        Need(config.maximumSamples>1 && config.maximumSamples<=1000001 && config.maximumRecordedEvents>0 && config.maximumRecordedEvents<=1000000 &&
            config.maximumWindowScalars>0 && config.maximumWindowScalars<=16000000 && config.maximumTotalSamples>0 && config.maximumTotalSamples<=100000000,
            "shared_delay_invalid_budgets");
        const auto description=NmsdkTools::InspectAxoneArborBindings(working);report["bindings"]=description;
        QJsonArray declaredTrials,declaredCriteria,declaredEdits;
        for(const auto& trial:config.trials){QJsonArray ticks;for(unsigned tick:trial.sourceTicks)ticks.append(int(tick));
            declaredTrials.append(QJsonObject{{"id",QString::fromStdString(trial.id)},{"split",QString::fromStdString(trial.split)},
                {"isi_s",Numbers(trial.isi)},{"source_ticks",ticks},{"end_tick",int(trial.endTick)}});}
        for(const auto& criterion:config.criteria)declaredCriteria.append(QJsonObject{{"receiver_id",QString::fromStdString(criterion.receiverId)},
            {"target_pattern_sha256",QString::fromStdString(criterion.targetPatternHash)},
            {"anchor",criterion.response.anchor==CalibrationAnchor::Onset?"onset":"last_stimulus"},{"begin_offset_s",criterion.response.beginOffset},
            {"end_offset_s",criterion.response.endOffset?QJsonValue(*criterion.response.endOffset):QJsonValue(QJsonValue::Null)},
            {"reject_target_outside_window",criterion.response.rejectTargetOutsideWindow}});
        for(const auto& edit:config.edits)declaredEdits.append(QJsonObject{{"tree_relative_path",QString::fromStdString(edit.treeRelativePath)},{"delay_s",edit.delaySeconds}});
        const QJsonObject design{{"trials",declaredTrials},{"criteria",declaredCriteria},{"edits",declaredEdits},
            {"require_correct_baseline",config.requireCorrectBaseline},{"require_any_improvement",config.requireAnyImprovement},
            {"maximum_samples",int(config.maximumSamples)},{"maximum_recorded_events",int(config.maximumRecordedEvents)},
            {"maximum_window_scalars",double(config.maximumWindowScalars)},{"maximum_total_samples",double(config.maximumTotalSamples)}};
        report["design"]=design;report["design_sha256"]=NmsdkTools::CanonicalModelDataSha256(design);
        auto owner=permissionOwner;while(owner && owner!=working.network)owner=owner->GetOwner();
        Need(owner==working.network,"shared_delay_permission_owner_outside_root");
        frequency=working.network->GetTimeStep();std::set<std::string> trialIds,hashes;std::uint64_t samples=0;
        for(const auto& trial:config.trials){
            Need(!trial.id.empty() && trialIds.insert(trial.id).second && trial.split=="calibration" && !trial.isi.empty() && trial.isi.size()<=4096 &&
                trial.sourceTicks.size()==trial.isi.size() && trial.endTick>0 && trial.endTick<config.maximumSamples,"shared_delay_invalid_or_test_trial");
            unsigned previous=0;double duration=0.;for(std::size_t i=0;i<trial.isi.size();++i){duration+=trial.isi[i];
                Need(std::isfinite(trial.isi[i]) && trial.isi[i]>=0. && std::isfinite(duration) && trial.sourceTicks[i]>previous &&
                    trial.sourceTicks[i]<trial.endTick,"shared_delay_invalid_source_design");previous=trial.sourceTicks[i];}
            Need(working.dataset->Delay.GetData()>double(trial.endTick+2)/frequency,"shared_delay_repeat_inside_trial");
            samples+=2*std::uint64_t(trial.endTick+1);hashes.insert(PatternHash(trial.isi));
        }
        Need(samples<=config.maximumTotalSamples,"shared_delay_total_sample_budget");
        for(std::size_t i=0;i<config.criteria.size();++i){const auto& criterion=config.criteria[i];
            Need(criterion.receiverId==working.receivers[i].id && hashes.count(criterion.targetPatternHash) && hashes.size()>1,"shared_delay_missing_target_foil_or_receiver");
            ValidateCalibrationResponseWindow(criterion.response);
        }
        std::set<NAxoneDelay*> unique;std::vector<UEPtr<NAxoneDelay>> delays;std::vector<UEPtr<UContainer>> changed;bool different=false;
        for(const auto& edit:config.edits){
            Need(!edit.treeRelativePath.empty() && edit.treeRelativePath.size()<=512 && edit.treeRelativePath.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.")==std::string::npos &&
                std::isfinite(edit.delaySeconds) && edit.delaySeconds>=0. && edit.delaySeconds*frequency<=1000000.,"shared_delay_invalid_proposed_delay");
            auto delay=working.tree->GetComponentL<NAxoneDelay>(edit.treeRelativePath,true);
            Need(delay && unique.insert(delay.Get()).second,"shared_delay_missing_or_aliased_edit");
            auto ancestor=UEPtr<UContainer>(delay.Get());while(ancestor && ancestor!=working.tree)ancestor=ancestor->GetOwner();
            Need(ancestor==working.tree && delay->IsInit() && delay->IsReady(),"shared_delay_edit_outside_tree");
            const auto path=QString::fromStdString("$."+delay->GetLongName(working.network.Get()));
            const double old=delay->DelayTime.GetData();Need(std::isfinite(old) && old>=0.,"shared_delay_invalid_original_delay");
            edits.push_back({delay,delay->ObserveIdentity(),old,path});editable.insert(path);delays.push_back(delay);changed.push_back(delay.Get());
            different=different || old!=edit.delaySeconds;
        }
        Need(different,"shared_delay_empty_physical_change");
        dependencies=DiscoverAxoneTreeDependencies(*working.network,*working.tree,changed);
        Need(dependencies.complete && dependencies.feedForwardSafe && !dependencies.affectedReceivers.empty(),"shared_delay_incomplete_or_feedback_dependencies");
        std::set<NPulseNeuron*> roster;for(const auto& receiver:working.receivers)roster.insert(receiver.receiver.Get());
        for(const auto& receiver:dependencies.affectedReceivers)Need(roster.count(receiver.Get()),"shared_delay_unlisted_actual_recipient");
        report["dependencies"]=dependencies.evidence;Need(authority.TryAcquire(delays),"shared_delay_permission_conflict");
        before=NmsdkTools::IdentifyModel(working.network);Need(before["valid"].toBool(),"shared_delay_invalid_working_model");
        imagesFingerprint=NmsdkTools::ModelImageDefinitionsFingerprint(NmsdkTools::CaptureModelImageDefinitions(working.network.Get()));
        Invariant(before,editable);workingTime=working.network->GetEnvironment()->GetTime().GetTime();
        std::vector<UEPtr<UContainer>> nodes;Collect(working.network.Get(),nodes);for(const auto& node:nodes)identities.push_back(node->ObserveIdentity());
        for(int i=0;i<working.dataset->MatrixData.GetRows();++i)originalIsi.push_back(working.dataset->MatrixData(i,0));
    }
    AxoneArborReadoutRequest Frozen(const AxoneArborBindings& b){
        AxoneArborReadoutRequest q;auto source=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);Need(bool(source),"shared_delay_private_source_missing");
        q.expectedTreeSha256=NmsdkTools::IdentifyModel(b.tree.Get(),{{&source->Output,"source"}})["sha256"].toString().toStdString();
        const auto descriptions=NmsdkTools::InspectAxoneArborBindings(b)["receivers"].toArray();
        for(std::size_t i=0;i<b.receivers.size();++i){const auto& receiver=b.receivers[i];NmsdkTools::ModelBoundarySources ports;
            const auto paths=descriptions[int(i)].toObject()["paths"].toArray();for(std::size_t p=0;p<receiver.paths.size();++p){
                const auto& path=receiver.paths[p];const UIProperty* property=paths[int(p)].toObject()["source_endpoint"].toString()=="tree_output"?
                    static_cast<const UIProperty*>(&b.tree->Output):static_cast<const UIProperty*>(&b.tree->GetPortComponent(path.port)->Output);
                ports[property]=QString::fromStdString(path.id);}
            q.expectedReceiverSha256.push_back(NmsdkTools::IdentifyModel(receiver.receiver.Get(),ports)["sha256"].toString().toStdString());}
        return q;
    }
    QJsonArray Capture(const std::string& purpose){
        const auto& b=sandbox.Bindings();Rest(b);const auto frozen=Frozen(b);QJsonArray rows;
        for(const auto& trial:config.trials){
            Need(CurrentIdentities() && authority.IsCurrent() && sandbox.WorkingUnchanged(),"shared_delay_working_context_changed");
            SetPattern(b,trial.isi);sandbox.BeginWindow(trial.endTick+1);
            auto q=frozen;q.runId=config.runId;q.trialId=purpose+"_"+trial.id;q.sourceIsi=trial.isi;q.expectedSourceTicks=trial.sourceTicks;q.endTick=trial.endTick;
            q.maximumSamples=config.maximumSamples;q.maximumRecordedEvents=config.maximumRecordedEvents;q.maximumScalarSamples=config.maximumWindowScalars;
            const auto source=b.dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);std::vector<UEPtr<NPulseLTZoneCommon>> zones;
            std::vector<NativeRecognitionTrialObservation> observations(b.receivers.size());std::vector<std::optional<double>> spikeWatermarks(b.receivers.size()),sourceWatermarks(b.receivers.size());
            for(std::size_t i=0;i<b.receivers.size();++i){auto zone=b.receivers[i].receiver->GetComponentL<NPulseLTZoneCommon>("LTZone",true);
                Need(bool(zone),"shared_delay_missing_decision_zone");RequireNativeScalarSpikeThreshold(*zone);zones.push_back(zone);
                auto& o=observations[i];auto& r=o.request;r.runId=config.runId;r.trialId=q.trialId+"_"+b.receivers[i].id;r.sampleId=trial.id;
                r.patternHash=PatternHash(trial.isi);r.label=r.patternHash==config.criteria[i].targetPatternHash?"target":"foil";
                r.pattern.Assign(int(trial.isi.size()),1,0.);for(std::size_t p=0;p<trial.isi.size();++p)r.pattern(int(p),0)=trial.isi[p];
                r.duration=double(trial.endTick)/frequency;r.maximumSamples=config.maximumSamples;r.recordThresholdPotential=true;r.somaLayout=RecognitionSomaLayout::FullPhysicalReceiver;
                o.begin=0.;o.end=r.duration;o.frequencyHz=frequency;o.armed=true;o.thresholdPotentialPath="$."+zone->GetLongName(b.receivers[i].receiver.Get())+".Potential";
                o.thresholdPotentialClass=zone->GetCompClassName();o.modelBefore=NmsdkTools::CanonicalModelDataSha256(QJsonObject{
                    {"tree",QString::fromStdString(q.expectedTreeSha256)},{"receiver",QString::fromStdString(q.expectedReceiverSha256[i])},{"frequency_hz",int(frequency)}}).toStdString();
            }
            std::uint64_t scalars=0;
            q.onSample=[&](const AxoneArborSample& sample){
                std::vector<NativeRecognitionTrialSample> frames;frames.reserve(zones.size());
                for(std::size_t i=0;i<zones.size();++i){auto& o=observations[i];const auto& zone=zones[i];
                    Need(!zone->Potential.IsConnected() && !zone->Potential.UsesExternalDataSource(),"shared_delay_external_decision_potential");
                    NativeRecognitionTrialSample frame;frame.time=sample.time;frame.stimulus=sample.source;frame.somaPotentials=sample.receivers[i].somas;
                    frame.ltOutput=Scalar(zone->Output.GetData());frame.thresholdPotential=zone->Potential.GetData();Need(std::isfinite(frame.thresholdPotential),"shared_delay_nonfinite_decision_potential");
                    const auto cost=std::uint64_t(6+frame.somaPotentials.size()+sample.receivers[i].terminals.size());
                    Need(cost<=config.maximumWindowScalars-scalars,"shared_delay_scalar_budget_exceeded");scalars+=cost;
                    History(source->OutputPulseTimes.GetData(),frame.time,sourceWatermarks[i],frame.stimulusHistory,o.stimulusTimes,scalars,config.maximumWindowScalars);
                    History(zone->OutputPulseTimes.GetData(),frame.time,spikeWatermarks[i],frame.spikeHistory,o.spikeTimes,scalars,config.maximumWindowScalars);
                    o.samples.push_back(frame);o.closedAt=frame.time;frames.push_back(std::move(frame));
                }
                config.onSample(purpose,trial.id,sample,frames);
            };
            AxoneArborReadout readout;readout.Begin(b,std::move(q));
            for(unsigned tick=0;tick<=trial.endTick;++tick){sandbox.Calculate();const bool observed=readout.Observe();sandbox.AdvanceTime();if(!observed)break;}
            const auto physical=readout.Finish();const auto window=sandbox.FinishWindow();
            for(std::size_t i=0;i<observations.size();++i){auto& o=observations[i];o.complete=physical.captureComplete && window["complete"].toBool();o.valid=o.complete;
                o.reason=o.complete?"window_closed":"shared_delay_incomplete_window";
                o.modelAfter=NmsdkTools::CanonicalModelDataSha256(QJsonObject{{"tree",physical.treeAfter["sha256"]},
                    {"receiver",physical.receivers[i].modelAfter["sha256"]},{"frequency_hz",int(frequency)}}).toStdString();}
            QJsonArray reasons;for(const auto& reason:physical.reasons)reasons.append(QString::fromStdString(reason));
            auto windows=report["windows"].toArray();windows.append(QJsonObject{{"phase",QString::fromStdString(purpose)},
                {"trial",QString::fromStdString(trial.id)},{"samples",int(physical.samples)},{"capture_complete",physical.captureComplete},
                {"reasons",reasons},{"private_window",window}});report["windows"]=windows;
            if(config.onWindow)config.onWindow(purpose,trial.id,physical,observations);
            Need(physical.captureComplete && window["complete"].toBool(),"shared_delay_incomplete_native_window");
            for(std::size_t i=0;i<observations.size();++i)rows.append(Classify(observations[i],config.criteria[i]));
        }
        SetPattern(b,originalIsi);Rest(b);Need(sandbox.WorkingUnchanged(),"shared_delay_working_changed_after_matrix");return rows;
    }
};

AxoneSharedDelayTransaction::AxoneSharedDelayTransaction(UContainer* owner):implementation(std::make_unique<Impl>(owner)){}
AxoneSharedDelayTransaction::~AxoneSharedDelayTransaction()=default;
bool AxoneSharedDelayTransaction::ReadyToCommit()const{return implementation->phase=="ReadyToCommit";}
QJsonObject AxoneSharedDelayTransaction::Report()const{return implementation->report;}
bool AxoneSharedDelayTransaction::Evaluate(const AxoneArborBindings& bindings,AxoneSharedDelayConfig config){
    auto& s=*implementation;Need(s.phase=="Idle","shared_delay_transaction_is_single_use");s.working=bindings;s.config=std::move(config);
    s.report={{"kind","axone_shared_delay_transaction"},{"schema_version",1},{"run_id",QString::fromStdString(s.config.runId)},
        {"physical_commit_performed",false},{"candidate_quality_evaluated",false},{"live_replay_verified",false},{"training_attested",false},
        {"independent_test_evaluated",false},{"dynamic_checkpoint_restored",false},{"structural_edit_performed",false},{"rollback_attempted",false},
        {"live_write_attempted",false},{"decision_basis","native_spike_histories"}};
    s.State("Preparing");
    try{
        s.Validate();s.sandbox.Load(NmsdkTools::ExportAxoneArborArchive(bindings),bindings);s.State("Baseline");s.baseline=s.Capture("baseline");
        s.report["baseline"]=s.baseline;s.State("Candidate");const auto& candidate=s.sandbox.Bindings();
        for(std::size_t i=0;i<s.config.edits.size();++i){auto delay=candidate.tree->GetComponentL<NAxoneDelay>(s.config.edits[i].treeRelativePath,true);
            Need(bool(delay),"shared_delay_private_edit_missing");const auto marker=delay->OperationFailureSequence();delay->DelayTime=s.config.edits[i].delaySeconds;
            Need(delay->Build() && delay->IsReady() && delay->DelayTime.GetData()==s.config.edits[i].delaySeconds,"shared_delay_private_edit_failed");
            NmsdkTools::RequireNativeOperationsUnchanged(*delay,marker);}
        NmsdkTools::InitializeNative(candidate.network.Get());s.candidate=s.Capture("candidate");s.report["candidate"]=s.candidate;
        s.proposed=NmsdkTools::IdentifyModel(candidate.network.Get());Need(Invariant(s.proposed,s.editable)==Invariant(s.before,s.editable),"shared_delay_candidate_changed_other_physics");
        Need(s.baseline.size()==s.candidate.size() && s.baseline.size()==int(s.config.trials.size()*s.working.receivers.size()),"shared_delay_incomplete_quality_matrix");
        bool baselineCorrect=true,nonregression=true,improved=false;
        for(int i=0;i<s.baseline.size();++i){const auto a=s.baseline[i].toObject(),b=s.candidate[i].toObject();
            Need(a["receiver"]==b["receiver"] && a["trial"]==b["trial"] && a["label"]==b["label"] && a["pattern_sha256"]==b["pattern_sha256"],"shared_delay_quality_pair_mismatch");
            const bool before=a["correct"].toBool(),after=b["correct"].toBool();baselineCorrect=baselineCorrect && before;
            nonregression=nonregression && (!before || after);improved=improved || (!before && after);}
        s.report["candidate_quality_evaluated"]=true;s.report["baseline_all_correct"]=baselineCorrect;s.report["no_previously_correct_trial_lost"]=nonregression;
        s.report["any_trial_improved"]=improved;s.report["working_before"]=s.before;s.report["candidate_at_rest"]=s.proposed;
        Need(nonregression && (!s.config.requireCorrectBaseline || baselineCorrect) && (!s.config.requireAnyImprovement || improved),"shared_delay_quality_criterion_rejected");
        Need(s.CurrentIdentities() && s.authority.IsCurrent() && s.sandbox.WorkingUnchanged(),"shared_delay_stale_candidate");s.State("ReadyToCommit");return true;
    }catch(const std::exception& error){s.report["reason"]=error.what();s.State("Rejected");s.Release();return false;}
}
bool AxoneSharedDelayTransaction::Commit(){
    auto& s=*implementation;Need(ReadyToCommit(),"shared_delay_no_accepted_candidate");
    try{
        Need(s.CurrentIdentities() && s.authority.IsCurrent() && s.sandbox.WorkingUnchanged(),"shared_delay_working_changed_before_commit");
        std::vector<UEPtr<UContainer>> changed;for(const auto& edit:s.edits)changed.push_back(edit.live.Get());
        const auto current=DiscoverAxoneTreeDependencies(*s.working.network,*s.working.tree,changed);
        Need(current.complete && current.feedForwardSafe && current.affectedSections==s.dependencies.affectedSections &&
            current.affectedReceivers==s.dependencies.affectedReceivers,"shared_delay_dependencies_changed_before_commit");
    }catch(const std::exception& error){s.report["reason"]=error.what();s.State("Rejected");s.Release();return false;}
    s.State("Committing");QJsonArray applied;
    try{
        for(std::size_t i=0;i<s.edits.size();++i){auto& edit=s.edits[i];Need(edit.identity.IsCurrent() && s.authority.Owns(edit.live.Get()),"shared_delay_write_permission_revoked");
            s.report["live_write_attempted"]=true;
            const auto marker=edit.live->OperationFailureSequence();edit.live->DelayTime=s.config.edits[i].delaySeconds;
            Need(edit.live->Build() && edit.live->IsReady() && edit.live->DelayTime.GetData()==s.config.edits[i].delaySeconds,"shared_delay_live_write_readback_failed");
            NmsdkTools::RequireNativeOperationsUnchanged(*edit.live,marker);applied.append(QJsonObject{{"path",edit.path},{"old_s",edit.oldValue},{"new_s",s.config.edits[i].delaySeconds}});
            if(s.config.onCommitEdit)s.config.onCommitEdit(i,s.config.edits[i]);}
        Need(s.CurrentIdentities() && s.authority.IsCurrent() && s.working.network->GetEnvironment()->GetModel()==s.working.network &&
            s.working.network->GetEnvironment()->GetTime().GetTime()==s.workingTime,"shared_delay_commit_changed_identity_or_clock");
        Need(NmsdkTools::IdentifyModel(s.working.network)==s.proposed,"shared_delay_live_model_does_not_match_measured_candidate");
        Need(NmsdkTools::ModelImageDefinitionsFingerprint(NmsdkTools::CaptureModelImageDefinitions(s.working.network.Get()))==s.imagesFingerprint,
            "shared_delay_live_image_definitions_changed");
        s.report["applied_edits"]=applied;s.report["physical_commit_performed"]=true;s.State("Committed");return s.Release();
    }catch(const std::exception& error){
        s.report["reason"]=error.what();s.report["applied_edits"]=applied;s.report["rollback_attempted"]=true;bool restored=true;
        for(auto& edit:s.edits){
            if(!edit.identity.IsCurrent() || !s.authority.Owns(edit.live.Get())){restored=false;continue;}
            try{const auto marker=edit.live->OperationFailureSequence();edit.live->DelayTime=edit.oldValue;
                Need(edit.live->Build() && edit.live->IsReady() && edit.live->DelayTime.GetData()==edit.oldValue,"shared_delay_rollback_readback_failed");
                NmsdkTools::RequireNativeOperationsUnchanged(*edit.live,marker);}catch(...){restored=false;}}
        try{restored=restored && s.CurrentIdentities() && s.working.network->GetEnvironment()->GetModel()==s.working.network &&
            s.working.network->GetEnvironment()->GetTime().GetTime()==s.workingTime && NmsdkTools::IdentifyModel(s.working.network)==s.before;}catch(...){restored=false;}
        try{restored=restored && NmsdkTools::ModelImageDefinitionsFingerprint(NmsdkTools::CaptureModelImageDefinitions(s.working.network.Get()))==s.imagesFingerprint;}catch(...){restored=false;}
        s.report["physical_rollback_verified"]=restored;s.State(restored?"RolledBack":"RecoveryRequired");s.Release();return false;
    }
}
bool AxoneSharedDelayTransaction::Cancel(const std::string& reason){
    auto& s=*implementation;Need(!reason.empty() && s.phase!="Committing","shared_delay_invalid_cancellation_boundary");
    if(s.phase=="Committed" || s.phase=="RolledBack" || s.phase=="RecoveryRequired")return false;
    s.report["reason"]=QString::fromStdString(reason);s.State("Cancelled");return s.Release();
}
}
