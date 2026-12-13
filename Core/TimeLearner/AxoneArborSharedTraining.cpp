#include "AxoneArborSharedTraining.h"
#include "AxoneTreeDependencies.h"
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
void Collect(UEPtr<UContainer> node,std::vector<UEPtr<UContainer>>& out){
    out.push_back(node);for(int i=0;i<node->GetNumComponents();++i)Collect(node->GetComponentByIndex(i),out);
}
double Seconds(unsigned ticks,unsigned frequency){
    double value=double(ticks)/frequency;
    // NAxoneDelay uses floor(seconds*Hz). Avoid an accidental one-tick loss
    // from floating point division; this is not a sub-tick learning variable.
    for(unsigned i=0;i<4 && std::floor(value*frequency)<ticks;++i)
        value=std::nextafter(value,std::numeric_limits<double>::infinity());
    Need(std::floor(value*frequency)==ticks,"shared_search_unrepresentable_tick");return value;
}
unsigned Correct(const QJsonArray& rows){unsigned count=0;for(const auto& row:rows)count+=row.toObject()["correct"].toBool()?1:0;return count;}
struct StepScope {bool& active;explicit StepScope(bool& value):active(value){active=true;}~StepScope(){active=false;}};
}
struct AxoneArborSharedTraining::Impl {
    struct Node {UEPtr<UContainer> value;UModuleIdentityObservation identity;UModuleLifecycleObservation lifecycle;};
    struct Path {UEPtr<NAxoneDelay> delay;unsigned ticks=0;};
    struct Move {std::size_t first=0,second=0;unsigned step=0;int sign=1;};
    UEPtr<UContainer> owner;
    UModuleIdentityObservation ownerIdentity;
    UEPtr<UEnvironment> environment;
    UEPtr<UStorage> storage;
    AxoneArborBindings bound;
    AxoneArborSharedTrainingConfig config;
    std::vector<Node> nodes;
    std::vector<Path> paths;
    std::vector<Move> moves;
    QJsonObject expected,report;
    QString images;
    std::string phase="Idle";
    std::size_t cursor=0;
    unsigned frequency=0,attempts=0,commits=0,skipped=0;
    std::uint64_t cost=0,reserved=0,observed=0;
    bool failed=false,recovery=false,stepping=false;
    Impl(UContainer* p,const AxoneArborBindings& b,AxoneArborSharedTrainingConfig c):owner(p),bound(b),config(std::move(c)){
        Need(p!=nullptr,"shared_search_missing_owner");ownerIdentity=p->ObserveIdentity();
    }
    void State(const std::string& next,const std::string& reason=""){
        phase=next;report["state"]=QString::fromStdString(next);if(!reason.empty())report["reason"]=QString::fromStdString(reason);
    }
    void Counters(){
        report["attempts"]=int(attempts);report["commits"]=int(commits);report["out_of_bounds_proposals"]=int(skipped);
        report["reserved_samples"]=double(reserved);report["observed_sample_callbacks"]=double(observed);
    }
    void Identities()const{
        Need(ownerIdentity.IsCurrent(),"shared_search_changed_owner");
        for(const auto& node:nodes)Need(node.identity.IsCurrent(),"shared_search_replaced_component");
        Need(environment && storage && bound.network->GetEnvironment()==environment.Get() && bound.network->GetStorage()==storage.Get() &&
            environment->GetModel()==bound.network && environment->GetTime().GetTime()==0,"shared_search_changed_identity_or_clock");
    }
    void Guard()const{
        Identities();for(const auto& node:nodes)Need(node.lifecycle.IsCurrent(),"shared_search_foreign_lifecycle_change");
        Need(NmsdkTools::IdentifyModel(bound.network.Get())==expected &&
            NmsdkTools::ModelImageDefinitionsFingerprint(NmsdkTools::CaptureModelImageDefinitions(bound.network.Get()))==images,
            "shared_search_foreign_model_change");
    }
    void Validate(){
        Need(!config.runId.empty() && config.runId.size()<=256 && bound.network && bound.tree && bound.dataset,"shared_search_invalid_context");
        Need(config.mode==AxoneSharedSearchMode::RelativePairs || config.mode==AxoneSharedSearchMode::UniformShiftControl,"shared_search_invalid_mode");
        Need(config.paths.size()>=2 && config.paths.size()<=64 && !config.stepTicks.empty() && config.stepTicks.size()<=32,
            "shared_search_invalid_path_or_step_count");
        Need(config.maximumCandidates>0 && config.maximumCandidates<=4096 && config.maximumCommits>0 && config.maximumCommits<=4096 &&
            config.maximumTotalSamples>0 && config.maximumTotalSamples<=100000000 && bool(config.onAttempt),"shared_search_invalid_global_budget_or_journal");
        const auto& c=config.calibration;
        Need(c.edits.empty() && c.runId.empty() && !c.requireCorrectBaseline && !c.requireAnyImprovement &&
            c.criteria.size()==bound.receivers.size() && bound.receivers.size()>=2 && bool(c.onSample) && bool(c.onWindow),"shared_search_invalid_calibration_contract");
        Need(c.trials.size()>=2 && c.trials.size()<=1024 && c.maximumSamples>1 && c.maximumSamples<=1000001 &&
            c.maximumRecordedEvents>0 && c.maximumRecordedEvents<=1000000 && c.maximumWindowScalars>0 && c.maximumWindowScalars<=16000000,
            "shared_search_invalid_window_budget");
        NmsdkTools::InspectAxoneArborBindings(bound);frequency=bound.network->GetTimeStep();Need(frequency>0,"shared_search_invalid_frequency");
        environment=bound.network->GetEnvironment();storage=bound.network->GetStorage();
        auto ancestor=owner;while(ancestor && ancestor!=bound.network)ancestor=ancestor->GetOwner();
        Need(ancestor==bound.network && environment && storage && environment->GetModel()==bound.network &&
            environment->GetTime().GetTime()==0,"shared_search_explicit_rest_boundary_required");
        std::set<std::string> ids,hashes;QJsonArray declaredTrials,criteria,declaredPaths,steps;
        for(const auto& t:c.trials){
            Need(!t.id.empty() && ids.insert(t.id).second && t.split=="calibration" && !t.isi.empty() && t.isi.size()<=4096 &&
                t.sourceTicks.size()==t.isi.size() && t.endTick>0 && t.endTick<c.maximumSamples,"shared_search_invalid_or_test_trial");
            QJsonArray isi,ticks;unsigned previous=0;double duration=0.;
            for(std::size_t i=0;i<t.isi.size();++i){duration+=t.isi[i];Need(std::isfinite(t.isi[i]) && t.isi[i]>=0. && std::isfinite(duration) &&
                t.sourceTicks[i]>previous && t.sourceTicks[i]<t.endTick,"shared_search_invalid_source_packet");
                previous=t.sourceTicks[i];isi.append(t.isi[i]);ticks.append(int(t.sourceTicks[i]));}
            Need(bound.dataset->Delay.GetData()>double(t.endTick+2)/frequency,"shared_search_source_repeat_inside_trial");
            hashes.insert(NmsdkTools::CanonicalModelDataSha256(isi).toStdString());cost+=2*std::uint64_t(t.endTick+1);
            declaredTrials.append(QJsonObject{{"id",QString::fromStdString(t.id)},{"split","calibration"},{"isi_s",isi},{"source_ticks",ticks},{"end_tick",int(t.endTick)}});
        }
        Need(cost<=c.maximumTotalSamples && cost<=config.maximumTotalSamples,"shared_search_whole_matrix_exceeds_budget");
        for(std::size_t i=0;i<c.criteria.size();++i){const auto& k=c.criteria[i];
            Need(k.receiverId==bound.receivers[i].id && hashes.size()>1 && hashes.count(k.targetPatternHash),"shared_search_missing_target_foil_or_receiver");
            ValidateCalibrationResponseWindow(k.response);
            criteria.append(QJsonObject{{"receiver_id",QString::fromStdString(k.receiverId)},{"target_pattern_sha256",QString::fromStdString(k.targetPatternHash)},
                {"anchor",k.response.anchor==CalibrationAnchor::Onset?"onset":"last_stimulus"},{"begin_offset_s",k.response.beginOffset},
                {"end_offset_s",k.response.endOffset?QJsonValue(*k.response.endOffset):QJsonValue(QJsonValue::Null)},
                {"reject_target_outside_window",k.response.rejectTargetOutsideWindow}});
        }
        std::set<NAxoneDelay*> unique;std::set<NPulseNeuron*> roster;for(const auto& r:bound.receivers)roster.insert(r.receiver.Get());
        for(const auto& p:config.paths){
            Need(!p.treeRelativePath.empty() && p.treeRelativePath.size()<=512 && p.treeRelativePath.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.")==std::string::npos &&
                p.minimumTicks>=1 && p.maximumTicks>=p.minimumTicks && p.maximumTicks<=1000000,"shared_search_invalid_delay_path_or_bound");
            auto d=bound.tree->GetComponentL<NAxoneDelay>(p.treeRelativePath,true);
            Need(d && unique.insert(d.Get()).second && d->IsReady() && d->IsInit(),"shared_search_missing_or_aliased_delay");
            auto parent=UEPtr<UContainer>(d.Get());while(parent && parent!=bound.tree)parent=parent->GetOwner();Need(parent==bound.tree,"shared_search_delay_outside_tree");
            const double ticks=d->DelayTime.GetData()*frequency,rounded=std::round(ticks);
            Need(std::isfinite(ticks) && std::abs(ticks-rounded)<=1e-8 && std::floor(ticks)==rounded && rounded>=p.minimumTicks && rounded<=p.maximumTicks,
                "shared_search_initial_delay_not_on_declared_grid");
            const auto dependency=DiscoverAxoneTreeDependencies(*bound.network,*bound.tree,{d.Get()});
            Need(dependency.complete && dependency.feedForwardSafe && dependency.affectedReceivers.size()>=2,"shared_search_path_is_not_shared_feedforward");
            for(const auto& r:dependency.affectedReceivers)Need(roster.count(r.Get()),"shared_search_unlisted_actual_recipient");
            paths.push_back({d,unsigned(rounded)});
            declaredPaths.append(QJsonObject{{"tree_relative_path",QString::fromStdString(p.treeRelativePath)},
                {"minimum_ticks",int(p.minimumTicks)},{"maximum_ticks",int(p.maximumTicks)},{"initial_ticks",int(rounded)},
                {"dependencies",dependency.evidence}});
        }
        std::set<unsigned> uniqueSteps;for(unsigned step:config.stepTicks){Need(step>0 && step<=1000000 && uniqueSteps.insert(step).second,"shared_search_invalid_or_duplicate_step");steps.append(int(step));}
        for(std::size_t i=0;i<paths.size();++i){
            if(config.mode==AxoneSharedSearchMode::UniformShiftControl && i>0)break;
            const std::size_t begin=config.mode==AxoneSharedSearchMode::RelativePairs?i+1:0;
            const std::size_t end=config.mode==AxoneSharedSearchMode::RelativePairs?paths.size():1;
            for(std::size_t j=begin;j<end;++j)for(unsigned step:config.stepTicks)for(int sign:{1,-1})moves.push_back({i,j,step,sign});
        }
        Need(!moves.empty() && moves.size()<=4096,"shared_search_cycle_too_large");
        std::vector<UEPtr<UContainer>> collected;Collect(bound.network.Get(),collected);
        for(const auto& node:collected)nodes.push_back({node,node->ObserveIdentity(),node->ObserveLifecycle()});
        expected=NmsdkTools::IdentifyModel(bound.network.Get());Need(expected["valid"].toBool(),"shared_search_invalid_model");
        images=NmsdkTools::ModelImageDefinitionsFingerprint(NmsdkTools::CaptureModelImageDefinitions(bound.network.Get()));
        const QJsonObject design{{"mode",config.mode==AxoneSharedSearchMode::RelativePairs?"relative_pairs":"uniform_shift_control"},
            {"paths",declaredPaths},{"step_ticks",steps},{"trials",declaredTrials},{"criteria",criteria},
            {"maximum_candidates",int(config.maximumCandidates)},{"maximum_commits",int(config.maximumCommits)},
            {"maximum_total_samples",double(config.maximumTotalSamples)},{"samples_reserved_per_attempt",double(cost)},
            {"maximum_samples_per_window",int(c.maximumSamples)},{"maximum_recorded_events",int(c.maximumRecordedEvents)},
            {"maximum_window_scalars",double(c.maximumWindowScalars)}};
        report["design"]=design;report["design_sha256"]=NmsdkTools::CanonicalModelDataSha256(design);
        report["working_before"]=expected;report["proposals_per_cycle"]=int(moves.size());Guard();
    }
    std::vector<AxoneSharedDelayEdit> Propose(const Move& move){
        std::vector<AxoneSharedDelayEdit> edits;
        for(std::size_t i=0;i<paths.size();++i){
            const int direction=config.mode==AxoneSharedSearchMode::UniformShiftControl?move.sign:(i==move.first?move.sign:(i==move.second?-move.sign:0));
            if(!direction)continue;const auto next=std::int64_t(paths[i].ticks)+std::int64_t(direction)*move.step;
            if(next<config.paths[i].minimumTicks || next>config.paths[i].maximumTicks)return {};
            edits.push_back({config.paths[i].treeRelativePath,Seconds(unsigned(next),frequency)});
        }
        return edits;
    }
};
AxoneArborSharedTraining::AxoneArborSharedTraining(UContainer* owner,const AxoneArborBindings& b,AxoneArborSharedTrainingConfig c):
    implementation(std::make_unique<Impl>(owner,b,std::move(c))){}
AxoneArborSharedTraining::~AxoneArborSharedTraining()=default;
bool AxoneArborSharedTraining::Finished()const{return implementation->phase!="Idle" && implementation->phase!="Searching";}
bool AxoneArborSharedTraining::Failed()const{return implementation->failed;}
bool AxoneArborSharedTraining::RecoveryRequired()const{return implementation->recovery;}
QJsonObject AxoneArborSharedTraining::Report()const{return implementation->report;}
void AxoneArborSharedTraining::Start(){
    auto& s=*implementation;Need(s.phase=="Idle","shared_search_is_single_use");
    s.report={{"kind","axone_arbor_shared_training"},{"schema_version",1},{"run_id",QString::fromStdString(s.config.runId)},
        {"algorithm","managed_first_improvement_native_correct_pairs"},{"physics","phenomenological_DelayTime"},
        {"training_attested",false},{"classification_attested",false},{"full_P8_accepted",false},{"independent_test_evaluated",false},
        {"fresh_live_joint_readout_required",true},{"independent_Cal_Test_required",true},{"working_root_calculated",false},
        {"working_root_reset",false},{"local_STDP_attested",false}};
    try{s.Validate();s.State("Searching");s.Counters();}
    catch(const std::exception& e){s.failed=true;s.State("Failed",e.what());throw;}
}
bool AxoneArborSharedTraining::Step(){
    auto& s=*implementation;Need(s.phase!="Idle" && !s.stepping,"shared_search_not_started_or_reentrant_step");if(Finished())return false;
    StepScope step(s.stepping);
    try{
        s.Guard();
        if(s.attempts>=s.config.maximumCandidates){s.State("CandidateBudgetExhausted");return false;}
        if(s.commits>=s.config.maximumCommits){s.State("CommitBudgetExhausted");return false;}
        if(s.cost>s.config.maximumTotalSamples-s.reserved){s.State("SampleBudgetExhausted");return false;}
        std::vector<AxoneSharedDelayEdit> edits;
        while(s.cursor<s.moves.size() && edits.empty()){edits=s.Propose(s.moves[s.cursor++]);if(edits.empty())++s.skipped;}
        if(edits.empty()){s.State("NoImprovingMove");s.Counters();return false;}
        ++s.attempts;s.reserved+=s.cost;s.Counters();
        auto c=s.config.calibration;c.runId=s.config.runId+"_attempt"+std::to_string(s.attempts);c.edits=edits;
        c.requireAnyImprovement=true;c.maximumTotalSamples=s.cost;
        const auto sampleSink=c.onSample;
        c.onSample=[&](const std::string& phase,const std::string& trial,const AxoneArborSample& sample,const std::vector<NativeRecognitionTrialSample>& frames){
            Need(++s.observed<=s.reserved,"shared_search_actual_samples_exceed_reservation");sampleSink(phase,trial,sample,frames);
        };
        const auto editSink=c.onCommitEdit;
        c.onCommitEdit=[&](std::size_t index,const AxoneSharedDelayEdit& edit){
            s.Identities();std::vector<UModuleLifecycleObservation> before;for(const auto& node:s.nodes)before.push_back(node.value->ObserveLifecycle());
            if(editSink)editSink(index,edit);
            s.Identities();for(const auto& life:before)Need(life.IsCurrent(),"shared_search_write_journal_changed_lifecycle");
        };
        AxoneSharedDelayTransaction transaction(s.owner.Get());const bool ready=transaction.Evaluate(s.bound,std::move(c));
        bool journalCalled=false;
        try{
        s.Guard();const bool committed=ready && transaction.Commit();const auto full=transaction.Report();
        if(committed){
            s.Identities();std::set<UContainer*> changed;
            for(const auto& edit:edits)changed.insert(s.bound.tree->GetComponentL<NAxoneDelay>(edit.treeRelativePath,true).Get());
            for(auto& node:s.nodes){if(changed.count(node.value.Get()))node.lifecycle=node.value->ObserveLifecycle();
                else Need(node.lifecycle.IsCurrent(),"shared_search_commit_changed_unleased_lifecycle");}
            s.expected=NmsdkTools::IdentifyModel(s.bound.network.Get());++s.commits;s.cursor=0;
            for(auto& path:s.paths)path.ticks=unsigned(std::floor(path.delay->DelayTime.GetData()*s.frequency));
            s.Guard();
        }else{
            s.Guard();
            if(ready || !full["candidate_quality_evaluated"].toBool() || full["reason"].toString()!="shared_delay_quality_criterion_rejected"){
                s.failed=true;s.recovery=full["state"].toString()=="RecoveryRequired";s.State(s.recovery?"RecoveryRequired":"Failed",full["reason"].toString().toStdString());
            }
        }
        QJsonArray rows=s.report["attempts_summary"].toArray();rows.append(QJsonObject{{"ordinal",int(s.attempts)},{"state",full["state"]},
            {"reason",full["reason"]},{"committed",committed},{"baseline_correct",int(Correct(full["baseline"].toArray()))},
            {"candidate_correct",int(Correct(full["candidate"].toArray()))},{"design_sha256",full["design_sha256"]}});
        s.report["attempts_summary"]=rows;s.Counters();s.report["working_after"]=s.expected;
        journalCalled=true;s.config.onAttempt(s.attempts,full);s.Guard();return true;
        }catch(...){
            // Even a foreign mutation or failed rollback must retain the full
            // transaction. Never retry a journal that already raised.
            s.Counters();if(!journalCalled){journalCalled=true;s.config.onAttempt(s.attempts,transaction.Report());}throw;
        }
    }catch(const std::exception& e){s.failed=true;s.recovery=true;s.State("RecoveryRequired",e.what());s.Counters();throw;}
}
void AxoneArborSharedTraining::Stop(const std::string& reason){
    auto& s=*implementation;Need(!reason.empty() && s.phase!="Idle" && !s.stepping,"shared_search_invalid_or_reentrant_stop");if(Finished())return;
    try{s.Guard();s.State("Stopped",reason);s.Counters();}catch(const std::exception& e){s.failed=true;s.recovery=true;s.State("RecoveryRequired",e.what());throw;}
}
}
