#include "AxoneManagedTraining.h"
#include "MeasuredSynapseCountSearch.h"
#include "MeasuredResistanceSearch.h"
#include "ModelIdentity.h"
#include "ProbeEvidenceJson.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace NMSDK::TimeLearner {
namespace {
void Need(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
QString Text(const std::string& s){return QString::fromStdString(s);}
}
struct AxoneManagedTraining::Impl {
    std::string runId,state="CapturingReferences",reason,revision;
    AxoneNativeProbeBindings physical;
    std::vector<RDK::UEPtr<NAxoneDelay>> delays;
    AxoneManagedTrainingConfig config;
    AxoneManagedAuthority authority;
    AxoneReceiverEditContext bankContext;
    AxoneNativeProbe probe;
    std::optional<AxoneManagedPresentation> pending;
    std::vector<ReferenceEvidence> referenceEvidence;
    std::optional<CapturedReferences> references;
    std::unique_ptr<FinalVerificationSession> final;
    std::optional<TrainingCertificate> certificate;
    std::optional<ValidatedProbeMeasurement> anchor;
    std::vector<AxoneBankParameters> banks;
    unsigned requested=0,actual=0,completed=0,epoch=0,round=0;
    std::size_t input=0;
    bool terminal=false,sourceSeen=false,roundHasProposal=false,finalBudgetLimited=false;
    QJsonArray journal,peerTransitions;
    struct Family {
        std::set<unsigned> issuedDelays;
        std::vector<MeasuredSynapseCountPoint> counts;
        std::vector<MeasuredResistancePoint> resistances;
        std::set<int> issuedCounts;
        std::set<double> issuedResistances;
    };
    std::map<std::string,Family> families;

    unsigned Frequency()const{return physical.network->GetTimeStep();}
    std::string CurrentRevision()const{
        return NmsdkTools::CanonicalModelDataSha256(InspectAxoneNativeModel(physical)).toStdString();
    }
    void Check()const{
        authority.checkCurrent();Need(CurrentRevision()==revision,"axone_training_model_changed_outside_transaction");
        const auto& dataset=physical.dataset;
        Need(dataset->MatrixData.GetRows()==int(config.sourceIsi.size()) && dataset->MatrixData.GetCols()==1 &&
            dataset->NumFeatures.GetData()==1 && dataset->NumSamples.GetData()==1 &&
            dataset->Iteration.GetData()==0 &&
            dataset->MaxSpikesPerFeature.GetData()==int(config.sourceIsi.size()),"axone_training_dataset_shape_changed");
        for(std::size_t i=0;i<config.sourceIsi.size();++i)
            Need(dataset->MatrixData(int(i),0)==config.sourceIsi[i],"axone_training_pattern_changed");
        auto source=dataset->GetComponentL<NPulseGeneratorTransit>("Generator1",true);
        Need(source && dataset->StateGeneration.GetData()==2 && !dataset->LoopSamples.GetData() &&
            !dataset->AdvanceSampleAfterBurst.GetData() && dataset->Delay.GetData()>double(config.endTick+2)/Frequency() &&
            source->Delay.GetData()==0.,"axone_training_source_controls_changed");
        const double expected=!dataset->ResetDelay.GetData() && dataset->GetOneShotEndTime(0)>0.?1./source->PulseLength.GetData():0.;
        Need(source->Frequency.GetData()==expected,"axone_training_one_shot_controls_changed");
    }
    void End(const std::string& next,const std::string& why){
        state=next;reason=why;terminal=true;pending.reset();anchor.reset();
    }
    void StartFinal(bool budgetLimited=false){
        Need(bool(references),"axone_training_missing_references");
        const unsigned needed=unsigned(physical.paths.size());
        if(requested+needed>config.maximumPresentations){End("BudgetExhausted","fresh_all_input_pass_does_not_fit");return;}
        VerificationConfig v;v.runId=runId+"/final/"+std::to_string(round++);v.currentModelRevision=revision;
        v.maximumProbes=needed;v.modelEpoch=epoch;v.tolerances=config.tolerances;
        final=std::make_unique<FinalVerificationSession>(*references,v);state="FinalVerification";finalBudgetLimited=budgetLimited;
    }
    std::string FamilyKey(bool amplitude)const{
        QJsonArray values;
        for(std::size_t i=0;i<banks.size();++i){
            QJsonObject row{{"path",int(i)},{"delay_ticks",double(std::floor(delays[i]->DelayTime.GetData()*Frequency()))},
                {"synapses",banks[i].synapses},{"resistance",banks[i].resistance}};
            if(i==input){if(amplitude)row.remove(config.normalization==Normalization::SynapseCount?"synapses":"resistance");
                else row.remove("delay_ticks");}
            values.append(row);
        }
        return std::string(amplitude?"amplitude/":"delay/")+std::to_string(input)+"/"+
            NmsdkTools::CanonicalModelDataSha256(values).toStdString();
    }
    std::optional<unsigned> DelayProposal(double error){
        auto& family=families[FamilyKey(false)];
        const unsigned current=unsigned(std::floor(delays[input]->DelayTime.GetData()*Frequency()));
        family.issuedDelays.insert(current);
        const double desired=double(current)-error*Frequency();
        Need(std::isfinite(desired),"axone_training_nonfinite_delay_prediction");
        const unsigned center=unsigned(std::round(std::clamp(desired,1.,double(config.maximumDelayTicks))));
        // The physical prediction proposes a tick only. Revisits and clipping
        // use a finite nearest-unvisited mesh; every proposal needs a new trial.
        if(!family.issuedDelays.count(center))return center;
        for(unsigned step=1;step<=config.maximumDelayTicks;++step){
            if(center>=step+1 && !family.issuedDelays.count(center-step))return center-step;
            if(step<=config.maximumDelayTicks-center && !family.issuedDelays.count(center+step))return center+step;
        }
        return {};
    }
    std::optional<AxoneBankParameters> AmplitudeProposal(double residual,double tolerance){
        auto& family=families[FamilyKey(true)];auto value=banks[input];
        if(config.normalization==Normalization::SynapseCount){
            family.counts.push_back({value.synapses,residual,true});family.issuedCounts.insert(value.synapses);
            auto next=ProposeMeasuredSynapseCount(family.counts,1,config.maximumSynapses,tolerance);
            if(next && family.issuedCounts.count(*next))next.reset();
            if(!next){
                // Direction is a search ordering, not assumed monotonicity.
                const int direction=residual<0.?1:-1;
                for(int distance=1;distance<=config.maximumSynapses && !next;++distance)
                    for(int sign:{direction,-direction}){
                        const int n=value.synapses+sign*distance;
                        if(n>=1 && n<=config.maximumSynapses && !family.issuedCounts.count(n)){next=n;break;}}
            }
            if(!next)return {};value.synapses=*next;family.issuedCounts.insert(*next);
        }else{
            family.resistances.push_back({value.resistance,residual,true});family.issuedResistances.insert(value.resistance);
            auto next=ProposeMeasuredResistanceRefinement(family.resistances,config.minimumResistance,config.maximumResistance,tolerance);
            if(next && family.issuedResistances.count(*next))next.reset();
            if(!next){
                // Declared 17-point logarithmic mesh, ordered toward the side
                // suggested by the current error. No interpolated acceptance.
                std::vector<double> mesh;
                for(unsigned k=0;k<=16;++k)mesh.push_back(k==0?config.minimumResistance:k==16?config.maximumResistance:
                    std::exp(std::log(config.minimumResistance)+(std::log(config.maximumResistance)-std::log(config.minimumResistance))*k/16.));
                std::sort(mesh.begin(),mesh.end(),[&](double a,double b){
                    const bool sideA=residual>0.?a>value.resistance:a<value.resistance;
                    const bool sideB=residual>0.?b>value.resistance:b<value.resistance;
                    if(sideA!=sideB)return sideA>sideB;
                    return std::abs(std::log(a/value.resistance))<std::abs(std::log(b/value.resistance));});
                for(double r:mesh)if(!family.issuedResistances.count(r)){next=r;break;}
            }
            if(!next)return {};value.resistance=*next;family.issuedResistances.insert(*next);
        }
        return value;
    }
    void Search(const ValidatedProbeMeasurement& measured){
        Need(anchor.has_value(),"axone_training_missing_fresh_anchor");
        const auto comparison=CompareTiming(TimingRuleFor(config.protocol),config.tolerances.sync,
            measured.arrival,measured.plateauEnd,measured.grid,anchor->arrival,anchor->plateauEnd,anchor->grid);
        const double low=comparison.low,high=comparison.high;
        const double target=references->Inputs().at(input).rawPotential;
        const double residual=measured.rawPotential-target;
        const double tolerance=config.tolerances.amplitudeAbsolute+config.tolerances.amplitudeRelative*std::abs(target);
        const bool timing=comparison.within;
        const bool amplitude=std::abs(residual)<=tolerance;
        QJsonObject event{{"kind","candidate_measurement"},{"input_index",int(input)},{"epoch",int(epoch)},
            {"model_revision",Text(revision)},{"raw_potential",measured.rawPotential},{"target_raw_potential",target},
            {"amplitude_residual",residual},{"timing_residual_low",low},{"timing_residual_high",high},
            {"within_timing",timing},{"within_amplitude",amplitude},{"parameter_changed",false}};
        if(!timing){
            if(const auto next=DelayProposal((low+high)*.5)){
                authority.editDelay(input,*next);++epoch;revision=CurrentRevision();roundHasProposal=true;
                event["parameter_changed"]=true;event["delay_ticks"]=int(*next);
            }else event["proposal_status"]="delay_mesh_exhausted";
        }else if(!amplitude){
            if(const auto next=AmplitudeProposal(residual,tolerance)){
                auto candidate=banks;candidate[input]=*next;roundHasProposal=true;
                const auto edited=authority.editBanks(candidate);
                event["edit_reason"]=Text(edited.reason);event["edit_rollback_verified"]=edited.rollbackVerified;
                Need(!edited.modelMayHaveChanged || edited.status==AxoneReceiverEditStatus::Applied || edited.rollbackVerified,
                    "axone_training_receiver_rollback_failed");
                if(edited.status==AxoneReceiverEditStatus::Applied){
                    banks=ReadAxoneReceivingBanks(bankContext);Need(banks==candidate,"axone_training_bank_readback_failed");
                    ++epoch;revision=CurrentRevision();roundHasProposal=true;
                    event["parameter_changed"]=true;event["synapses"]=next->synapses;event["resistance"]=next->resistance;
                }
                // Rejected private candidates remain recorded, never executed.
            }else event["proposal_status"]="normalization_mesh_exhausted";
        }
        event["resulting_revision"]=Text(revision);journal.append(event);anchor.reset();
        if(++input+1==physical.paths.size()){input=0;StartFinal();}
        else state="MeasuringAnchor";
    }
};
AxoneManagedTraining::AxoneManagedTraining(std::string runId,AxoneNativeProbeBindings physical,
    std::vector<RDK::UEPtr<NAxoneDelay>> delays,AxoneManagedTrainingConfig config,AxoneManagedAuthority authority):
    implementation(std::make_unique<Impl>()){
    auto& s=*implementation;s.runId=std::move(runId);s.physical=physical;s.delays=std::move(delays);
    s.config=std::move(config);s.authority=std::move(authority);const auto& c=s.config;
    ValidateVerificationProtocol(c.protocol);
    if(auto rule=TimingRuleFor(c.protocol))rule->CheckTolerance(c.tolerances.sync);
    Need(!s.runId.empty() && s.physical.network && s.physical.dataset && s.physical.tree && s.physical.receiver &&
        s.physical.paths.size()>=2 && s.delays.size()==s.physical.paths.size() && c.sourceIsi.size()==s.physical.paths.size() &&
        c.protocol.inputs.size()==s.physical.paths.size() && c.protocol.routing==ProbeRouting::AxoneFullBurst && c.protocol.schemaVersion==3,
        "axone_training_invalid_full_packet_configuration");
    Need(c.maximumPresentations>=2*s.physical.paths.size() && c.maximumPresentations<=2048 && c.maximumDelayTicks>=1 &&
        c.maximumDelayTicks<=200000 && c.endTick>0 && c.endTick<=200000,"axone_training_invalid_budget_or_window");
    Need(c.normalization==Normalization::SynapseCount || c.normalization==Normalization::TipResistance,
        "axone_training_invalid_normalization");
    Need(c.maximumSynapses>=1 && c.maximumSynapses<=128 && std::isfinite(c.minimumResistance) && c.minimumResistance>0. &&
        std::isfinite(c.maximumResistance) && c.maximumResistance>=c.minimumResistance,"axone_training_invalid_bank_limits");
    Need(std::isfinite(c.tolerances.sync) && c.tolerances.sync>=0. && std::isfinite(c.tolerances.amplitudeAbsolute) &&
        c.tolerances.amplitudeAbsolute>=0. && std::isfinite(c.tolerances.amplitudeRelative) && c.tolerances.amplitudeRelative>=0.,
        "axone_training_invalid_tolerances");
    Need(bool(s.authority.checkCurrent) && bool(s.authority.editDelay) && bool(s.authority.editBanks),"axone_training_requires_controller_authority");
    s.bankContext.network=s.physical.network;s.bankContext.receiver=s.physical.receiver;s.bankContext.normalization=c.normalization;
    s.bankContext.maximumSynapses=c.maximumSynapses;s.bankContext.minimumResistance=c.minimumResistance;s.bankContext.maximumResistance=c.maximumResistance;
    std::set<const NAxoneDelay*> unique;
    for(std::size_t i=0;i<s.physical.paths.size();++i){const auto& p=s.physical.paths[i];
        Need(p.id==c.protocol.inputs[i].id && s.delays[i] && unique.insert(s.delays[i].Get()).second,"axone_training_path_or_delay_mismatch");
        const double ticks=std::floor(s.delays[i]->DelayTime.GetData()*s.Frequency());
        Need(ticks>=1 && ticks<=c.maximumDelayTicks,"axone_training_initial_delay_outside_domain");
        s.bankContext.banks.push_back({p.membranePath,p.id,&s.physical.tree->GetPortComponent(p.port)->Output});
    }
    s.authority.checkCurrent();s.banks=ReadAxoneReceivingBanks(s.bankContext);
    for(const auto& bank:s.banks)Need(bank.resistance>=c.minimumResistance && bank.resistance<=c.maximumResistance &&
        (c.normalization!=Normalization::TipResistance || bank.synapses==1),"axone_training_initial_normalizer_outside_domain");
    s.revision=s.CurrentRevision();s.Check();
}
AxoneManagedTraining::~AxoneManagedTraining()=default;
std::optional<AxoneManagedPresentation> AxoneManagedTraining::Next(){
    auto& s=*implementation;Need(!s.probe.Running(),"axone_training_close_current_presentation_first");
    const auto publicRequest=[](const AxoneManagedPresentation& request){
        auto copy=request;copy.request.onSample={};return copy;
    };
    if(s.terminal)return {};if(s.pending)return publicRequest(*s.pending);
    try{
        s.Check();const unsigned paths=unsigned(s.physical.paths.size());
        const unsigned searchNeeded=s.state=="MeasuringAnchor"?2u:1u;
        if((s.state=="MeasuringAnchor" || s.state=="MeasuringInput") && s.requested+searchNeeded+paths>s.config.maximumPresentations)
            s.StartFinal(true);
        if(s.terminal)return {};
        AxoneManagedPresentation p;p.purpose=s.state;p.inputIndex=s.input;
        if(s.state=="CapturingReferences")p.inputIndex=s.referenceEvidence.size();
        else if(s.state=="MeasuringAnchor")p.inputIndex=paths-1;
        if(s.state=="FinalVerification"){
            const auto request=s.final->NextRequest();Need(request.has_value(),"axone_training_missing_final_request");
            p.inputIndex=request->inputIndex;p.request.runId=request->runId;p.request.trialId=request->trialId;
        }else{p.request.runId=s.runId;p.request.trialId="presentation"+std::to_string(s.requested);}
        p.request.protocol=s.config.protocol;p.request.inputId=s.physical.paths.at(p.inputIndex).id;p.request.modelEpoch=s.epoch;
        p.request.sourceIsi=s.config.sourceIsi;p.request.endTick=s.config.endTick;
        p.request.onSample=[&s](const AxoneNativeSample& sample){
            if(sample.source>.5 && !s.sourceSeen){s.sourceSeen=true;++s.actual;}
            if(s.config.onSample)s.config.onSample(sample);
        };
        Need(s.requested<s.config.maximumPresentations,"axone_training_presentation_budget_overrun");
        ++s.requested;s.sourceSeen=false;s.pending=p;return publicRequest(p);
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());throw;}
}
void AxoneManagedTraining::Begin(){
    auto& s=*implementation;Need(s.pending && !s.terminal && !s.probe.Running(),"axone_training_pending_request_required");
    try{s.Check();const auto prepared=s.probe.Begin(s.physical,s.pending->request);
        Need(prepared.baseModelRevision==s.revision,"axone_training_native_identity_disagrees");
        if(s.state=="FinalVerification")s.final->Arm(prepared);
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());throw;}
}
bool AxoneManagedTraining::Observe(){return implementation->probe.Observe();}
AxoneNativeProbeResult AxoneManagedTraining::Finish(){
    auto& s=*implementation;Need(s.pending && s.probe.Running(),"axone_training_running_presentation_required");
    auto result=s.probe.Finish();const auto p=*s.pending;s.pending.reset();
    try{
        s.Check();Need(result.captureComplete && result.packetPreserved && result.evidence.observation.valid,
            "axone_training_complete_assigned_full_packet_required");
        const auto measured=ValidateProbeMeasurement(s.config.protocol,p.inputIndex,result.evidence.prepared,result.evidence.observation);
        ++s.completed;s.journal.append(QJsonObject{{"kind","presentation"},{"purpose",Text(p.purpose)},
            {"run_id",Text(p.request.runId)},{"trial_id",Text(p.request.trialId)},{"input_index",int(p.inputIndex)},
            {"epoch",int(s.epoch)},{"model_revision",Text(s.revision)},{"raw_potential",measured.rawPotential},
            {"arrival",measured.arrival},{"plateau_end",measured.plateauEnd}});
        if(s.state=="CapturingReferences"){
            s.referenceEvidence.push_back(result.evidence);
            if(s.referenceEvidence.size()==s.physical.paths.size()){
                s.references=CapturedReferences::Capture(s.config.protocol,s.referenceEvidence);s.input=0;s.state="MeasuringAnchor";}
        }else if(s.state=="MeasuringAnchor"){s.anchor=measured;s.state="MeasuringInput";}
        else if(s.state=="MeasuringInput")s.Search(measured);
        else if(s.state=="FinalVerification"){
            s.final->Consume(result.evidence.observation,s.revision);
            if(s.final->Status()!=VerificationStatus::Collecting){
                s.certificate=s.final->Certificate();
                if(s.final->Status()==VerificationStatus::Exact && s.certificate && s.certificate->Exact())s.End("Exact","");
                else if(s.final->Status()!=VerificationStatus::OutsideTolerance)s.End("InvalidObservation","fresh_verification_rejected");
                else if(s.finalBudgetLimited)s.End("BudgetExhausted","fresh_verification_outside_tolerance");
                else if(!s.roundHasProposal)s.End("OutsideTolerance","declared_candidate_round_has_no_admissible_unvisited_proposal");
                else if(s.requested+2+s.physical.paths.size()>s.config.maximumPresentations)s.End("BudgetExhausted","fresh_verification_outside_tolerance");
                else{s.input=0;s.roundHasProposal=false;s.state="MeasuringAnchor";}
            }
        }else throw std::invalid_argument("axone_training_unexpected_phase");
    }catch(const std::exception& error){s.End("InvalidObservation",error.what());}
    return result;
}
void AxoneManagedTraining::Stop(const std::string& reason){
    auto& s=*implementation;Need(!reason.empty(),"axone_training_missing_stop_reason");
    if(s.probe.Running())s.probe.Finish("external_stop");s.End("ExternalStop",reason);
}
bool AxoneManagedTraining::Running()const{return implementation->probe.Running();}
bool AxoneManagedTraining::Terminal()const{return implementation->terminal;}
bool AxoneManagedTraining::IsTrained()const{
    const auto& s=*implementation;if(!s.terminal || s.state!="Exact" || !s.certificate || !s.references)return false;
    try{s.Check();return s.certificate->Exact() && s.certificate->Matches(s.revision,*s.references,s.config.tolerances,ModelStateKind::LearnedSolo,s.epoch);}
    catch(const std::exception&){return false;}
}
unsigned AxoneManagedTraining::Requested()const{return implementation->requested;}
unsigned AxoneManagedTraining::Actual()const{return implementation->actual;}
unsigned AxoneManagedTraining::Completed()const{return implementation->completed;}
std::string AxoneManagedTraining::State()const{return implementation->state;}
std::string AxoneManagedTraining::Reason()const{return implementation->reason;}
AxoneTrainingPeerState AxoneManagedTraining::PeerState()const{
    const auto& s=*implementation;AxoneTrainingPeerState value;
    value.runId=s.runId;value.phase=s.state;value.revision=s.revision;value.requested=s.requested;value.actual=s.actual;
    value.completed=s.completed;value.epoch=s.epoch;value.terminal=s.terminal;
    value.presentationPrepared=bool(s.pending);value.presentationOpen=s.probe.Running();
    value.referenceCaptureFinished=s.referenceEvidence.size()==s.physical.paths.size()||s.terminal;
    // Keep an anchor/input pair and an entire final-verification pass intact.
    value.safe=!s.probe.Running()&&!s.pending&&!s.anchor&&(s.terminal||s.state=="MeasuringAnchor");
    value.referencesIdentity=s.references?&*s.references:nullptr;value.finalIdentity=s.final.get();
    value.certificateIdentity=s.certificate?&*s.certificate:nullptr;
    if(s.references){value.referenceRevision=s.references->InitialModelRevision();value.referenceInputs=s.references->Inputs();}
    return value;
}
void AxoneManagedTraining::ApplyPeerRevision(std::string revision){
    auto& s=*implementation;const auto before=PeerState();
    Need(before.safe&&revision==s.CurrentRevision(),"managed_peer_requires_safe_verified_boundary");
    QJsonObject record{{"before_revision",Text(s.revision)},{"after_revision",Text(revision)},
        {"own_epoch",int(s.epoch)},{"requested",int(s.requested)},{"actual",int(s.actual)},{"completed",int(s.completed)},
        {"references_recaptured",false},{"search_restarted",false},{"certificate_rewritten",false}};
    s.revision.swap(revision);auto after=PeerState();after.revision=before.revision;
    Need(after==before,"managed_peer_transition_changed_algorithm_history");s.peerTransitions.append(record);
}
QJsonObject AxoneManagedTraining::Report()const{
    const auto& s=*implementation;QJsonObject result{{"kind","axone_managed_training_attempt"},{"schema_version",1},
        {"run_id",Text(s.runId)},{"state",Text(s.state)},{"reason",Text(s.reason)},{"training_complete",IsTrained()},
        {"requested_presentations",int(s.requested)},{"actual_presentations",int(s.actual)},
        {"completed_observations",int(s.completed)},{"maximum_presentations",int(s.config.maximumPresentations)},
        {"normalization",s.config.normalization==Normalization::SynapseCount?"synapse_count":"tip_resistance"},
        {"maximum_delay_ticks",int(s.config.maximumDelayTicks)},{"maximum_synapses",s.config.maximumSynapses},
        {"minimum_resistance",s.config.minimumResistance},{"maximum_resistance",s.config.maximumResistance},
        {"source_isi_s",[&]{QJsonArray isi;for(double value:s.config.sourceIsi)isi.append(value);return isi;}()},
        {"window_end_tick",int(s.config.endTick)},
        {"model_epoch",int(s.epoch)},{"current_model_revision",Text(s.revision)},{"journal",s.journal},{"peer_transitions",s.peerTransitions},
        {"verification_protocol",EncodeVerificationProtocol(s.config.protocol)},
        {"classification_evaluated",false},{"portable_training_proof",false}};
    if(s.certificate)result["final_certificate"]=EncodeTrainingCertificate(*s.certificate);
    return result;
}
}
