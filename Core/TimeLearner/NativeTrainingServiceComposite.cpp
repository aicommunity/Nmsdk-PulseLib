#include "NativeTrainingService.h"
#include "CandidateWindowTrainingDeclarations.h"
#include "ConfiguredNativeTraining.h"
#include "ProbeEvidenceJson.h"
#include "CompositePrimaryBudget.h"
#include "CandidateWindowCoreValidation.h"
#include "NativeCompositeTrainingEvidence.h"
#include "NativeMeasuredTrainingBoundary.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <type_traits>

namespace NMSDK::TimeLearner {
namespace {
void Require(bool v,const char* reason){if(!v)throw std::invalid_argument(reason);}
bool ActiveComposite(NativeTrainingState s){return s==NativeTrainingState::CapturingReferences || s==NativeTrainingState::Searching;}
struct CompositeBudget : std::runtime_error {using std::runtime_error::runtime_error;};
struct Dispatch {std::size_t& depth;Dispatch(std::size_t& d):depth(d){++depth;}~Dispatch(){--depth;}};
CompositeAttemptLimits Limits(const NativeTrainingPlan& p){const auto& c=*p.composite;
    return {c.maximumGroups,c.maximumNativeProbes,c.maximumTotalSamples,p.maximumModelSeconds,p.maximumWallSeconds};}
void Validate(const NativeTrainingPlan& p) {
    ValidateVerificationProtocol(p.protocol);Require(p.protocol.schemaVersion==4 && p.composite,"native_composite_plan_required");
    const auto& c=*p.composite;const auto& method=*p.protocol.compositeMeasurement;const auto n=p.protocol.inputs.size();
    Require(c.schemaVersion==1 && c.methodId==method.methodId && c.contextPolicy==method.contextPolicy &&
        c.geometryPolicy==method.geometryPolicy && p.inputWindows.size()==n && p.maximumReferenceProbes>=n &&
        p.probe.specification.schemaVersion==3 && !p.probe.specification.recordSpikes &&
        p.probe.specification.begin==0. && p.probe.specification.maximumSamples<=c.contextPolicy.maximumSamples &&
        p.probe.specification.patternHash==p.protocol.patternHash && p.probe.specification.sampleId==p.protocol.sampleId &&
        p.probe.specification.stimulusProfile==p.protocol.stimulusProfile &&
        p.probe.specification.expectedStimulusIds==p.protocol.stimulusIds && p.probe.routing==p.protocol.routing &&
        p.probe.protocolRevision==p.protocol.revision,"native_composite_plan_protocol_mismatch");
    for(auto v:{c.maximumGroups,c.maximumNativeProbes,c.maximumTotalSamples,c.maximumTotalPrimaryBytes})
        Require(v>0 && v<=9007199254740991ULL,"invalid_native_composite_attempt_limit");
    Require(c.maximumNativeProbes>=n+2 && c.maximumTotalSamples>=c.contextPolicy.maximumTotalSamples &&
        std::isfinite(p.maximumModelSeconds) && p.maximumModelSeconds>0. && std::isfinite(p.maximumWallSeconds) && p.maximumWallSeconds>0. &&
        std::isfinite(c.maximumGroupModelSeconds) && c.maximumGroupModelSeconds>0. && c.maximumGroupModelSeconds<=p.maximumModelSeconds &&
        std::isfinite(c.maximumGroupWallSeconds) && c.maximumGroupWallSeconds>0. && c.maximumGroupWallSeconds<=p.maximumWallSeconds,
        "invalid_native_composite_time_or_probe_limits");
    for(std::size_t i=0;i<n;++i) {
        const auto& w=p.inputWindows[i];const auto& m=method.inputWindows[i];
        Require(w.inputId==p.protocol.inputs[i].id && w.stimulusId==p.protocol.inputs[i].stimulusId &&
            w.channel==(p.protocol.routing==ProbeRouting::ClassicBurst?i:0u) && w.begin==m.beginOffset && w.end==m.endOffset &&
            w.end<=p.probe.specification.end,"native_composite_window_mapping_mismatch");
    }
}
void ValidateCandidateWindowPlan(const NativeTrainingPlan& p) {
    ValidateVerificationProtocol(p.protocol);ValidateCandidateWindowMeasurementContract(p.protocol);
    Require(p.composite && p.composite->schemaVersion==2,"native_candidate_window_policy2_required");
    const auto& c=*p.composite;const auto& method=*p.protocol.candidateWindowMeasurement;const auto n=p.protocol.inputs.size();
    Require(c.methodId==method.methodId && c.contextPolicy==method.contextPolicy && c.geometryPolicy==method.geometryPolicy &&
        p.inputWindows.size()==n && p.maximumReferenceProbes>=n && p.probe.specification.schemaVersion==3 &&
        !p.probe.specification.recordSpikes && p.probe.specification.begin==0. &&
        p.probe.specification.maximumSamples<=c.contextPolicy.maximumSamples &&
        p.probe.specification.patternHash==p.protocol.patternHash && p.probe.specification.sampleId==p.protocol.sampleId &&
        p.probe.specification.stimulusProfile==p.protocol.stimulusProfile && p.probe.specification.expectedStimulusIds==p.protocol.stimulusIds &&
        p.probe.routing==p.protocol.routing && p.probe.protocolRevision==p.protocol.revision &&
        p.probe.specification.minimumAmplitude==p.protocol.minimumAmplitude &&
        p.probe.specification.waveAssignment==p.protocol.waveAssignment && p.probe.specification.peakSelection==p.protocol.peakSelection,
        "native_candidate_window_plan_protocol_mismatch");
    for(auto v:{c.maximumGroups,c.maximumNativeProbes,c.maximumTotalSamples,c.maximumTotalPrimaryBytes})
        Require(v>0 && v<=9007199254740991ULL,"invalid_native_composite_attempt_limit");
    Require(c.maximumNativeProbes>=n+2 && c.maximumTotalSamples>=c.contextPolicy.maximumTotalSamples &&
        std::isfinite(p.maximumModelSeconds) && p.maximumModelSeconds>0. && std::isfinite(p.maximumWallSeconds) && p.maximumWallSeconds>0. &&
        std::isfinite(c.maximumGroupModelSeconds) && c.maximumGroupModelSeconds>0. && c.maximumGroupModelSeconds<=p.maximumModelSeconds &&
        std::isfinite(c.maximumGroupWallSeconds) && c.maximumGroupWallSeconds>0. && c.maximumGroupWallSeconds<=p.maximumWallSeconds,
        "invalid_native_composite_time_or_probe_limits");
    for(std::size_t i=0;i<n;++i) {const auto& w=p.inputWindows[i];const auto& r=method.referenceInputWindows[i];
        Require(w.inputId==p.protocol.inputs[i].id && w.stimulusId==p.protocol.inputs[i].stimulusId &&
            w.channel==(p.protocol.routing==ProbeRouting::ClassicBurst?i:0u) && w.begin==r.beginOffset && w.end==r.endOffset &&
            w.end<=p.probe.specification.end,"native_candidate_window_reference_mapping_mismatch");}
}
std::size_t PrimaryReservation(const NativeTrainingPlan& p) {
    const auto n=p.protocol.inputs.size(),channels=p.protocol.routing==ProbeRouting::ClassicBurst?n:1;
    // Classic-locale binary64 with precision17 fits in 32 bytes per number.
    // Reserve the declared upper bound BEFORE executing a group. Partial and
    // failed groups therefore cannot evade the retained-primary byte budget.
    return CompositePrimaryByteReservation(n,channels,p.composite->contextPolicy.maximumTotalSamples);
}
}

void NativeTrainingService::CompositeRefreshCapacitance(const NativeTrainingAdapter& a,
    const std::optional<TrainingCapacitance>& requested,bool match) {
    const auto witness=a.readCapacitanceWitness?a.readCapacitanceWitness():std::optional<TrainingCapacitanceWitness>{};
    const auto actual=witness?std::optional<TrainingCapacitance>(witness->parameters):std::nullopt;
    ValidateTrainingCapacitance(actual);
    Require(!match || TrainingCapacitanceReadbackMatches(requested,actual),"native_composite_capacitance_readback_mismatch");
    if(witness)Require(witness->modelRevision==a.readModelRevision(),"native_composite_capacitance_revision_mismatch");
    std::unique_ptr<std::optional<TrainingCapacitance>> prepared;
    if(actual)prepared=std::make_unique<std::optional<TrainingCapacitance>>(actual);
    compositeCapacitance.swap(prepared);
}
void NativeTrainingService::StartComposite(NativeTrainingPlan value,const NativeTrainingAdapter& a,double m,double w) {
    Require(state==NativeTrainingState::Idle,"native_training_requires_reset_before_restart");Validate(value);
    Require(a.createComposite && a.readParameters && a.readModelRevision && a.apply && a.cancel && a.trainingRequested,
        "incomplete_native_composite_owner_adapter");
    Require(a.trainingRequested(),"native_composite_training_request_not_active");
    Require(std::isfinite(m) && std::isfinite(w),"invalid_native_training_plan");if(a.validateExecution)a.validateExecution();
    const auto revision=a.readModelRevision();Require(!revision.empty(),"missing_native_training_model_revision");
    if(references)Require(references->Protocol()==value.protocol && revision==referenceBinding,"native_training_reference_binding_changed");
    if(incompleteCaptureConstraint)Require(revision==incompleteCaptureConstraint->first && retainedEpoch==incompleteCaptureConstraint->second,
        "incomplete_reference_capture_requires_original_model_or_explicit_cold_restart");
    value.search.initialModelRevision=revision;if(references || incompleteCaptureConstraint)value.search.initialModelEpoch=retainedEpoch;
    ValidateBoundedTrainingInputs(value.protocol,value.search,a.readParameters());
    CompositeRefreshCapacitance(a,{},false);ValidateBoundedTrainingCapacitance(value.search,CompositeCapacitance());
    Require(!value.recordCapacitanceHistory || CompositeCapacitance(),"native_composite_capacitance_history_requires_owned_C0");
    Require(!CompositeCapacitance() || (a.readCapacitanceWitness && a.applyWithCapacitance && a.assessResistanceDomainWithCapacitance),
        "native_composite_owned_capacitance_requires_boundary_adapter");
    Require(value.search.normalization!=Normalization::TipResistance || a.assessResistanceDomain,"native_n1_requires_effective_domain_provider");
    // Validate retained data before changing a live generation or history.
    // A rejected warm declaration is not a partially committed new attempt.
    auto retainedRecords=compositeRecords;
    const std::set<std::string> retained(compositeReferenceGroups.begin(),compositeReferenceGroups.end());
    // A terminal journal is persistent evidence, not a controller checkpoint.
    // Its measured candidate/anchor groups must survive a warm attempt along
    // with the captured references. Keeping only references makes the next
    // export contain dangling selection trial IDs after a valid DATA import.
    std::set<std::string> journalTrials;
    for(const auto& event:terminalJournal) {
        const auto selected=event.value("selected").toObject();
        for(const auto* key:{"trial_id","anchor_trial_id"}) {
            const auto trial=selected.value(key);
            Require(trial.isString() && !trial.toString().isEmpty(),"native_composite_terminal_journal_trial_missing");
            journalTrials.insert(trial.toString().toStdString());
        }
    }
    std::set<std::string> foundJournalTrials;
    std::erase_if(retainedRecords,[&](const auto& r){
        if(journalTrials.count(r.logical.trialId)){foundJournalTrials.insert(r.logical.trialId);return false;}
        return !references || !retained.count(r.groupId);
    });
    Require(foundJournalTrials==journalTrials,"native_composite_terminal_journal_primary_missing");
    std::size_t retainedBytes=0;for(const auto& r:retainedRecords) {
        const auto bytes=CompositeRecordPrimaryBytes(r);
        Require(bytes<=value.composite->maximumTotalPrimaryBytes && retainedBytes<=value.composite->maximumTotalPrimaryBytes-bytes,
            "native_composite_retained_reference_byte_budget");retainedBytes+=bytes;
    }
    if(!compositeSourceBinding.isEmpty())Require(compositeSourceBinding["model_spec"].toObject()["normalization"]==
        QJsonValue(value.search.normalization==Normalization::SynapseCount?"N0":"N1"),"composite_normalization_requires_new_model_family");
    // Construction happens while the actual owner's service is still Idle.
    // Warm restart keeps the original source family; it never recaptures it.
    if(composite)composite->RestartOwned(Limits(value),m,w,revision);
    else if(compositeImportedProof) {
        Require(bool(a.createImportedComposite),"native_composite_imported_owner_adapter_missing");
        composite=a.createImportedComposite(*compositeImportedProof,Limits(value),m,w);
        Require(bool(composite) && composite->SourceBinding()==compositeSourceBinding &&
            composite->OwnerFamilyBinding()==compositeOwnerFamily,"native_composite_imported_source_family_changed");
    } else {
        Require(!references,"native_composite_imported_family_requires_owned_adoption");
        composite=a.createComposite(value.protocol,Limits(value),m,w);Require(bool(composite),"missing_native_composite_authority");
        compositeSourceBinding=composite->SourceBinding();compositeOwnerFamily=composite->OwnerFamilyBinding();
        Require(compositeSourceBinding["model_spec"].toObject()["normalization"]==
            QJsonValue(value.search.normalization==Normalization::SynapseCount?"N0":"N1"),"composite_normalization_requires_new_model_family");
        compositeInitialConfiguration=EncodeConfiguredNativeTraining(CaptureCompositeInitialConfiguration(
            DecodeNativeModelSpec(compositeSourceBinding["model_spec"].toObject()),value,a.readParameters(),
            CompositeCapacitance()?CompositeCapacitance()->maximumRelativeChange:0.));
    }
    compositeRecords=std::move(retainedRecords);compositePrimaryBytes=retainedBytes;
    if(!references){compositeReferenceGroups.clear();compositeReferenceMeasurements.clear();}
    terminalCapacitanceBoundary.reset();
    plan=std::move(value);startModel=lastModel=m;startWall=lastWall=w;
    terminalSelectionArchiveRequired=terminalSelectionArchiveRequired || bool(plan.terminalSelection);
    retainedEpoch=plan.search.initialModelEpoch;referenceProbes=invalidReferences=0;
    observedPackets.clear();finalPackets.clear();compositeFinalGroups.clear();compositeFinalRun.clear();compositeRequest.reset();
    compositeRawNotifications.clear();compositeRawTrialIds.clear();
    compositeCancellationDiagnostics.clear();
    if(!references){referencePackets.clear();referenceEvidence.clear();}
    certificate.reset();search.reset();measuredBoundary.reset();ClearTerminalSelection();activeAction.reset();waiting=false;compositeHarvested=true;reason.clear();outcome=TrainingStatus::Searching;
    InvalidateOwnerControlLifetime();
    ++attempt;++compositeGeneration;plan.search.runId+="/session/"+std::to_string(attempt);
    state=NativeTrainingState::CapturingReferences;incompleteCaptureConstraint.reset();
    if(references)CompositeBeginSearch(a);
}
void NativeTrainingService::StartCandidateWindowComposite(NativeTrainingPlan value,const NativeTrainingAdapter& a,double m,double w) {
    Require(state==NativeTrainingState::Idle,"native_training_requires_reset_before_restart");ValidateCandidateWindowPlan(value);
    Require(a.createCandidateWindowComposite && a.readParameters && a.readModelRevision && a.apply && a.cancel && a.trainingRequested,
        "incomplete_native_candidate_window_owner_adapter");
    Require(a.trainingRequested(),"native_composite_training_request_not_active");
    Require(std::isfinite(m) && std::isfinite(w),"invalid_native_training_plan");if(a.validateExecution)a.validateExecution();
    const auto revision=a.readModelRevision();const auto parameters=a.readParameters();Require(!revision.empty(),"missing_native_training_model_revision");
    if(!compositeSourceBinding.isEmpty())Require(plan.protocol==value.protocol && revision==referenceBinding &&
        compositeSourceBinding["model_spec"].toObject()["normalization"]==QJsonValue(value.search.normalization==Normalization::SynapseCount?"N0":"N1"),
        "native_candidate_window_retained_family_changed");
    if(incompleteCaptureConstraint)Require(revision==incompleteCaptureConstraint->first && retainedEpoch==incompleteCaptureConstraint->second,
        "incomplete_reference_capture_requires_original_model_or_explicit_cold_restart");
    value.search.initialModelRevision=revision;if(references || incompleteCaptureConstraint)value.search.initialModelEpoch=retainedEpoch;
    ValidateCandidateWindowTrainingConfiguration(value.protocol,value.search,parameters);
    const auto witness=a.readCapacitanceWitness?a.readCapacitanceWitness():std::optional<TrainingCapacitanceWitness>{};
    auto capacitance=witness?std::optional<TrainingCapacitance>(witness->parameters):std::nullopt;
    ValidateBoundedTrainingCapacitance(value.search,capacitance);
    Require(!witness || witness->modelRevision==revision,"native_composite_capacitance_revision_mismatch");
    Require(!value.recordCapacitanceHistory || capacitance,"native_composite_capacitance_history_requires_owned_C0");
    Require(!capacitance || (a.readCapacitanceWitness && a.applyWithCapacitance && a.assessResistanceDomainWithCapacitance),
        "native_composite_owned_capacitance_requires_boundary_adapter");
    Require(value.search.normalization!=Normalization::TipResistance || a.assessResistanceDomain,"native_n1_requires_effective_domain_provider");
    Require(attempt<9007199254740991ULL && compositeGeneration<std::numeric_limits<std::size_t>::max(),"native_candidate_window_session_overflow");
    const auto nextAttempt=attempt+1;auto runtime=value;runtime.search.runId+="/session/"+std::to_string(nextAttempt);
    NativeCandidateWindowAttemptDeclaration declaration{runtime.search.runId,value.composite->maximumTotalPrimaryBytes};
    auto records=compositeRecords;std::size_t bytes=0;for(const auto& r:records) {
        const auto size=CompositeRecordPrimaryBytes(r);Require(size<=declaration.maximumTotalPrimaryBytes && bytes<=declaration.maximumTotalPrimaryBytes-size,
            "native_composite_retained_reference_byte_budget");bytes+=size;
    }
    std::shared_ptr<NativeCompositeTrainingAttempt> actor;auto source=compositeSourceBinding;auto initial=compositeInitialConfiguration;
    auto family=compositeOwnerFamily;
    if(!source.isEmpty()) {
        Require(bool(a.createImportedCandidateWindowComposite),"native_candidate_window_imported_owner_adapter_missing");
        const auto archive=DecodeNativeCompositeTrainingArchive(EncodeNativeCandidateWindowServiceArchive(*this).document);
        actor=a.createImportedCandidateWindowComposite(archive,Limits(value),declaration,m,w);
        Require(actor && actor->SourceBinding()==source && actor->OwnerFamilyBinding()==family,"native_candidate_window_imported_family_changed");
    } else {
        Require(!references && records.empty() && !compositeCandidateReferences,"native_candidate_window_cold_requires_empty_family");
        actor=a.createCandidateWindowComposite(value.protocol,Limits(value),declaration,m,w);Require(bool(actor),"missing_native_composite_authority");
        source=actor->SourceBinding();family=actor->OwnerFamilyBinding();
        initial=EncodeConfiguredNativeTraining(CaptureCandidateWindowInitialConfiguration(DecodeNativeModelSpec(source["model_spec"].toObject()),
            value,parameters,capacitance?capacitance->maximumRelativeChange:0.));
    }
    auto closed=actor->windowReferences;std::shared_ptr<BoundedTrainingSession> preparedSearch;
    if(references) {
        Require(bool(closed),"native_candidate_window_retained_complete_reference_set_missing");
        CandidateWindowCoreDetail::RequireCapturedReferences(*references,*closed);
        preparedSearch=std::make_shared<BoundedTrainingSession>(*references,*closed,runtime.search,parameters,
            runtime.search.normalization==Normalization::TipResistance,capacitance);
    } else Require(!closed,"native_candidate_window_unexpected_complete_reference_set");
    QJsonObject recoveryRuntime;
    if(runtime.search.invalidMeasurementRecovery==InvalidMeasurementRecovery::AdvanceRejectedCandidateWindow) {
        recoveryRuntime=EncodeCandidateWindowRuntimePlan(runtime);
        actor->EnableRejectedSearchAdmission();
    }
    // All allocations/cold7/archive replay precede this fresh actual guard and
    // publication. A rejected restart leaves the previous family/ledger intact.
    std::unique_ptr<std::optional<TrainingCapacitance>> preparedCapacitance;
    if(capacitance)preparedCapacitance=std::make_unique<std::optional<TrainingCapacitance>>(std::move(capacitance));
    auto binding=revision;actor->CheckBoundary();actor->CheckClock(m,NativeTrainingWallTime());
    static_assert(std::is_nothrow_move_assignable_v<NativeTrainingPlan>);
    static_assert(std::is_nothrow_swappable_v<decltype(compositeCapacitance)>);
    InvalidateOwnerControlLifetime();
    terminalCapacitanceBoundary.reset();
    plan=std::move(runtime);composite.swap(actor);compositeSourceBinding.swap(source);compositeInitialConfiguration.swap(initial);
    terminalSelectionArchiveRequired=terminalSelectionArchiveRequired || bool(plan.terminalSelection);
    compositeOwnerFamily.swap(family);compositeRecords.swap(records);compositePrimaryBytes=bytes;compositeCapacitance.swap(preparedCapacitance);
    compositeCandidateReferences.swap(closed);search.swap(preparedSearch);attempt=nextAttempt;++compositeGeneration;
    compositeRecoveryRuntime.swap(recoveryRuntime);
    startModel=lastModel=m;startWall=lastWall=w;retainedEpoch=plan.search.initialModelEpoch;
    compositeNativeProbes=compositeGroups=compositeSampledFrames=0;referenceProbes=invalidReferences=0;
    compositeReferenceMeasurements.clear();observedPackets.clear();finalPackets.clear();compositeFinalGroups.clear();compositeFinalRun.clear();
    compositeRequest.reset();compositeRawNotifications.clear();compositeRawTrialIds.clear();compositeCancellationDiagnostics.clear();
    if(!references){referencePackets.clear();referenceEvidence.clear();compositeReferenceGroups.clear();}
    certificate.reset();measuredBoundary.reset();ClearTerminalSelection();activeAction.reset();waiting=false;compositeHarvested=true;reason.clear();outcome=TrainingStatus::Searching;
    incompleteCaptureConstraint.reset();state=references?NativeTrainingState::Searching:NativeTrainingState::CapturingReferences;
    referenceBinding.swap(binding);
}
void NativeTrainingService::CompositeBeginSearch(const NativeTrainingAdapter& a) {
    Require(references && a.readModelRevision()==referenceBinding,"reference_capture_model_changed");
    plan.search.initialModelRevision=referenceBinding;
    if(plan.protocol.schemaVersion==5) {
        Require(bool(compositeCandidateReferences),"native_candidate_window_complete_reference_set_missing");
        search=std::make_shared<BoundedTrainingSession>(*references,*compositeCandidateReferences,plan.search,a.readParameters(),
            plan.search.normalization==Normalization::TipResistance,CompositeCapacitance());
    } else search=std::make_shared<BoundedTrainingSession>(*references,plan.search,a.readParameters(),
        plan.search.normalization==Normalization::TipResistance,CompositeCapacitance());
    state=NativeTrainingState::Searching;SyncOutcome();
}
void NativeTrainingService::StageCandidateWindowReference(const std::shared_ptr<NativeCompositeTrainingAttempt>& actor,
    const ValidatedCompositeMeasurement& measured) {
    Require(plan.protocol.schemaVersion==5 && actor==composite && state==NativeTrainingState::CapturingReferences && !references,
        "native_candidate_window_reference_staging_state");
    auto staged=compositeReferenceMeasurements;staged.push_back(measured);auto packets=referencePackets;
    const auto& native=actor->Group()->packets;packets.insert(packets.end(),native.begin(),native.end());
    if(staged.size()<plan.protocol.inputs.size()) {
        // A measured prefix is diagnostic/staged, never a selected RefSet.
        compositeReferenceMeasurements.swap(staged);referencePackets.swap(packets);return;
    }
    std::optional<CapturedReferences> captured(CapturedReferences::CaptureComposite(plan.protocol,staged));
    std::vector<std::string> groups;groups.reserve(captured->Inputs().size());
    for(const auto& input:captured->Inputs())groups.push_back(input.measurementGroupId);
    auto closed=actor->PrepareCandidateWindowReferences(*captured);
    // The allN replay/allocation work is still part of the closing group's
    // admission. An attempt-wide clock alone must not waive its shorter cap.
    if(actor->lastModel-actor->groupStartModel>=actor->groupModelLimit ||
        NativeTrainingWallTime()-actor->groupStartWall>=actor->groupWallLimit)
        throw CompositeTrainingBudgetExhausted("native_candidate_window_reference_release_group_budget_exhausted");
    static_assert(std::is_nothrow_swappable_v<std::optional<CapturedReferences>>);
    // No allocation, callback, getter or model change between the final fresh
    // Prepare and publication of BOTH complete sets and all selected flags.
    actor->CommitCandidateWindowReferences(closed);
    references.swap(captured);compositeCandidateReferences.swap(closed);compositeReferenceGroups.swap(groups);
    compositeReferenceMeasurements.swap(staged);referencePackets.swap(packets);
    for(auto& record:compositeRecords)if(record.purpose==CompositeMeasurementPurpose::Reference &&
        std::find(compositeReferenceGroups.begin(),compositeReferenceGroups.end(),record.groupId)!=compositeReferenceGroups.end()) {
        record.consumed=true;record.trainingRequestedAtConsume=true;
    }
}
void NativeTrainingService::QueueComposite(const NativeTrainingAdapter& a,const VerificationRequest& request,
    CompositeMeasurementPurpose purpose,double m,double w) {
    const auto& p=*plan.composite;const auto n=plan.protocol.inputs.size();
    // Reserve the entire declared group before issuing a probe. Legacy runs
    // intentionally clip the last group to the remaining per-attempt limit.
    if(plan.protocol.revision.starts_with("reserve-group-v1/") &&
       (plan.maximumModelSeconds-(m-startModel)<p.maximumGroupModelSeconds ||
        plan.maximumWallSeconds-(w-startWall)<p.maximumGroupWallSeconds))
        throw CompositeBudget("native_composite_insufficient_group_reserve");
    if(purpose==CompositeMeasurementPurpose::Final && compositeFinalRun!=request.runId) {
        // A new sweep is fresh even when no physical edit was necessary.
        compositeFinalRun=request.runId;compositeFinalGroups.clear();finalPackets.clear();
    }
    if(composite->IssuedGroups()>=p.maximumGroups || composite->IssuedNativeProbes()>p.maximumNativeProbes ||
        n+2>p.maximumNativeProbes-composite->IssuedNativeProbes() || composite->RetainedSamples()>p.maximumTotalSamples ||
        p.contextPolicy.maximumTotalSamples>p.maximumTotalSamples-composite->RetainedSamples())throw CompositeBudget("native_composite_attempt_budget_exhausted");
    if(compositePrimaryBytes>p.maximumTotalPrimaryBytes || PrimaryReservation(plan)>p.maximumTotalPrimaryBytes-compositePrimaryBytes)
        throw CompositeBudget("native_composite_primary_byte_budget_exhausted");
    CompositeRefreshCapacitance(a,search?search->Capacitance():CompositeCapacitance(),true);
    compositeRequest=request;compositeHarvested=false;compositeGroupWitnesses.clear();compositeGroupTrialWitnessIds.clear();
    const auto generation=compositeGeneration;auto prototype=plan.probe;
    const auto serial=activeAction?activeAction->serial:0;
    auto prepared=[this,generation,serial](const PreparedCompositeMeasurement& p){
        if(generation!=compositeGeneration || !ActiveComposite(state))throw CompositeTrainingStopped();
        if(search) {
            if(plan.protocol.schemaVersion==5)search->ArmCandidateWindow(serial,p);
            else search->ArmComposite(serial,p);
        }
    };
    auto before=[this,a,generation](const NativeProbeRequest& raw){
        Require(generation==compositeGeneration && ActiveComposite(state),"native_composite_attempt_replaced");
        CompositeRefreshCapacitance(a,search?search->Capacitance():CompositeCapacitance(),true);
        if(!CompositeCapacitance())return;const auto witness=a.readCapacitanceWitness();
        Require(witness && witness->modelRevision==raw.baseModelRevision,"native_composite_raw_C0_context_mismatch");
        const auto id=NativeTrainingCapacitanceWitnessId(*witness);compositeGroupWitnesses.emplace(id,*witness);
        Require(compositeGroupTrialWitnessIds.emplace(raw.specification.trialId,id).second,"native_composite_raw_C0_trial_replayed");
    };
    auto result=[this,a,generation](const NativeProbeResult& raw){
        if(generation==compositeGeneration)RawCompositeResult(a,raw);
    };
    waiting=true;
    composite->StartMeasurement(request,purpose,std::move(prototype),
        std::min(p.maximumGroupModelSeconds,plan.maximumModelSeconds-(m-startModel)),
        std::min(p.maximumGroupWallSeconds,plan.maximumWallSeconds-(w-startWall)),m,w,prepared,before,result);
}
void NativeTrainingService::RawCompositeResult(const NativeTrainingAdapter& a,const NativeProbeResult& packet,bool diagnosticCancellation) {
    // Retain before the user sink; policy changes/failures cannot erase it.
    Require(packet.requestedSpecification && composite,"native_composite_raw_identity_missing");
    const auto& spec=*packet.requestedSpecification;
    if(!compositeRawTrialIds.emplace(spec.runId,spec.trialId).second)return;
    observedPackets.push_back(packet);
    compositeRawNotifications.push_back({packet,plan.observationSink,composite,attempt,plan.search.runId});
    const auto generation=compositeGeneration;const auto actor=composite;
    try {if(CompositeCapacitance() && packet.requestedSpecification) {
        const auto found=compositeGroupTrialWitnessIds.find(packet.requestedSpecification->trialId);
        Require(found!=compositeGroupTrialWitnessIds.end(),"native_composite_unwitnessed_raw_trial");
        const auto expected=found->second;
        if(diagnosticCancellation && !composite->ownerLife.IsCurrent()) {
            compositeCancellationDiagnostics+=";native_composite_cancel_C0_readback_unavailable_after_lifecycle";return;
        }
        const auto next=a.readCapacitanceWitness();Require(next && NativeTrainingCapacitanceWitnessId(*next)==expected,
            "native_composite_C0_changed_during_raw_trial");
    }}
    catch(const std::exception& e){if(!diagnosticCancellation)throw;
        if(generation==compositeGeneration && actor==composite)
            compositeCancellationDiagnostics+=";native_composite_cancel_C0_unverified:"+std::string(e.what());}
    catch(...){if(!diagnosticCancellation)throw;
        if(generation==compositeGeneration && actor==composite)compositeCancellationDiagnostics+=";native_composite_cancel_C0_unverified";}
}
void NativeTrainingService::CollectCompositeRaw(const NativeTrainingAdapter& a,
    const std::shared_ptr<NativeCompositeTrainingAttempt>& actor,bool diagnosticCancellation) {
    if(actor!=composite)return;
    for(const auto& packet:actor->TakeRetainedRawPackets())RawCompositeResult(a,packet,diagnosticCancellation);
}
void NativeTrainingService::DeliverCompositeRaw(const NativeTrainingAdapter& a,
    const std::shared_ptr<NativeCompositeTrainingAttempt>& actor,std::optional<RDK::UModuleLifecycleObservation> lifecycleDelivery) {
    const auto deliveryLife=lifecycleDelivery?*lifecycleDelivery:actor->ownerLife;
    if(compositeDispatchDepth || actor!=composite || !deliveryLife.IsCurrent())return;
    const auto generation=compositeGeneration,session=attempt;const auto run=plan.search.runId;
    // Remove before callback: reentrant interrupts cannot replay this packet.
    auto notifications=std::move(compositeRawNotifications);compositeRawNotifications.clear();
    for(auto& notification:notifications) {
        if(composite!=actor || compositeGeneration!=generation || attempt!=session || plan.search.runId!=run ||
            !deliveryLife.IsCurrent())return;
        if(notification.actor!=actor || notification.attempt!=session || notification.runId!=run)continue;
        if(!notification.sink)continue;
        std::string failure;
        try {notification.sink(notification.packet);}
        catch(const std::exception& e){failure="native_composite_raw_sink_failed:"+std::string(e.what());}
        catch(...){failure="native_composite_raw_sink_failed";}
        if(composite!=actor || compositeGeneration!=generation || attempt!=session || plan.search.runId!=run ||
            !deliveryLife.IsCurrent())return;
        try {
            // Preserve mutable-by-value observer state while retaining a local
            // callable across invocation. Never copy it into a replacement plan.
            plan.observationSink=notification.sink;
            const auto update=[&](auto& queued){for(auto& next:queued)
                if(&next!=&notification && next.actor==actor && next.attempt==session && next.runId==run)
                    next.sink=notification.sink;};
            update(notifications);update(compositeRawNotifications);
        }
        catch(const std::exception& e){failure+=";native_composite_raw_sink_state_copy_failed:"+std::string(e.what());}
        catch(...){failure+=";native_composite_raw_sink_state_copy_failed";}
        if(composite!=actor || compositeGeneration!=generation || attempt!=session || plan.search.runId!=run ||
            !deliveryLife.IsCurrent())return;
        if(!failure.empty()) {
            if(ActiveComposite(state) && !lifecycleDelivery)StopComposite(a,TrainingStatus::InvalidObservation,failure);
            else reason+=";"+failure;
            return;
        }
        // Callbacks can consume real wall time without advancing model ticks.
        if(ActiveComposite(state) && !lifecycleDelivery) {
            CheckBudget(a,lastModel,NativeTrainingWallTime());
            if(ActiveComposite(state))CheckCompositeGroupBudget(a,actor);
        }
        if(compositeGeneration!=generation || !ActiveComposite(state))return;
    }
}
bool NativeTrainingService::CheckCompositeGroupBudget(const NativeTrainingAdapter& a,
    const std::shared_ptr<NativeCompositeTrainingAttempt>& actor) {
    if(!ActiveComposite(state) || actor!=composite)return false;
    if(actor->Group() && (lastModel-actor->groupStartModel>=actor->groupModelLimit ||
        NativeTrainingWallTime()-actor->groupStartWall>=actor->groupWallLimit)) {
        StopComposite(a,TrainingStatus::BudgetExhausted,"native_composite_group_time_budget_exhausted");return false;
    }
    return true;
}
void NativeTrainingService::ArchiveComposite(const std::shared_ptr<NativeCompositeTrainingAttempt>& actor) {
    if(!actor || !actor->Group() || actor->SourceBinding()!=compositeSourceBinding)return;
    auto record=actor->Record();
    if(plan.protocol.schemaVersion==5) {
        const auto& policy=*plan.composite;
        Require(record.attemptId==plan.search.runId && record.policy.schemaVersion==2 &&
            record.policy.methodId==policy.methodId && record.policy.contextPolicy==policy.contextPolicy && record.policy.geometryPolicy==policy.geometryPolicy &&
            record.policy.maximumTotalPrimaryBytes==policy.maximumTotalPrimaryBytes &&
            record.attemptLimits.maximumGroups==policy.maximumGroups && record.attemptLimits.maximumNativeProbes==policy.maximumNativeProbes &&
            record.attemptLimits.maximumTotalSamples==policy.maximumTotalSamples && record.attemptLimits.maximumModelSeconds==plan.maximumModelSeconds &&
            record.attemptLimits.maximumWallSeconds==plan.maximumWallSeconds && record.policy.maximumGroupModelSeconds==record.maximumGroupModelSeconds &&
            record.policy.maximumGroupWallSeconds==record.maximumGroupWallSeconds && record.maximumGroupModelSeconds<=policy.maximumGroupModelSeconds &&
            record.maximumGroupWallSeconds<=policy.maximumGroupWallSeconds,"native_candidate_window_record_declaration_changed");
    } else {record.attemptId=plan.search.runId;record.policy=*plan.composite;}
    record.capacitanceWitnesses=compositeGroupWitnesses;
    if(!compositeCancellationDiagnostics.empty())record.reason+=compositeCancellationDiagnostics;
    for(std::size_t i=0;i<record.issuedNativeProbes;++i) {
        const auto id=record.groupId+"/native/"+std::to_string(i);const auto found=compositeGroupTrialWitnessIds.find(id);
        if(found!=compositeGroupTrialWitnessIds.end())record.nativeTrialWitnessIds.emplace(*found);
    }
    std::set<std::string> required;for(const auto& [trial,id]:record.nativeTrialWitnessIds)required.insert(id);
    std::erase_if(record.capacitanceWitnesses,[&](const auto& entry){return !required.count(entry.first);});
    auto found=std::find_if(compositeRecords.begin(),compositeRecords.end(),[&](const auto& r){return r.groupId==record.groupId;});
    const auto previousBytes=found==compositeRecords.end()?0:CompositeRecordPrimaryBytes(*found);
    const auto nextBytes=CompositeRecordPrimaryBytes(record);
    Require(previousBytes<=compositePrimaryBytes,"native_composite_primary_accounting_changed");
    const auto retainedBytes=compositePrimaryBytes-previousBytes;
    Require(nextBytes<=std::numeric_limits<std::size_t>::max()-retainedBytes,"native_composite_primary_accounting_overflow");
    if(found==compositeRecords.end())compositeRecords.push_back(std::move(record));
    else {record.consumed=found->consumed;record.trainingRequestedAtConsume=found->trainingRequestedAtConsume;*found=std::move(record);}
    // Earlier raw records are immutable; only consumption flags can change.
    // Re-encoding every preceding CSV here makes a long run quadratic.
    compositePrimaryBytes=retainedBytes+nextBytes;
    compositeNativeProbes=actor->IssuedNativeProbes();compositeGroups=actor->IssuedGroups();compositeSampledFrames=actor->RetainedSamples();
    compositeHarvested=true;
}
void NativeTrainingService::ClosedComposite(const NativeTrainingAdapter& a,const std::shared_ptr<NativeCompositeTrainingAttempt>& actor) {
    if(!waiting || actor->Running())return;ArchiveComposite(actor);waiting=false;
    Require(bool(compositeRequest),"missing_native_composite_logical_request");
    auto& record=compositeRecords.back();const auto generation=compositeGeneration,session=attempt;
    const auto beforeConsume=plan.beforeCompositeConsume;
    if(beforeConsume) {
        const auto snapshot=record;std::string failure;
        try{beforeConsume(snapshot);}
        catch(const std::exception& e){failure="native_composite_before_consume_sink_failed:"+std::string(e.what());}
        catch(...){failure="native_composite_before_consume_sink_failed";}
        if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
        try{plan.beforeCompositeConsume=beforeConsume;}
        catch(const std::exception& e){failure+=";native_composite_before_consume_state_copy_failed:"+std::string(e.what());}
        catch(...){failure+=";native_composite_before_consume_state_copy_failed";}
        if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
        if(!failure.empty()){StopComposite(a,TrainingStatus::InvalidObservation,failure);return;}
    }
    if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor)return;
    CheckBudget(a,lastModel,NativeTrainingWallTime());
    if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor)return;
    if(!CheckCompositeGroupBudget(a,actor))return;
    const bool requested=a.trainingRequested();
    if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
    if(plan.protocol.schemaVersion!=5 || record.purpose!=CompositeMeasurementPurpose::Reference)record.trainingRequestedAtConsume=requested;
    if(!requested){StopComposite(a,TrainingStatus::ExternalStop,"external_stop");return;}
    if(actor->Group()->maximumModelSeconds>0. && (record.endModel-record.startModel>=actor->Group()->maximumModelSeconds ||
        NativeTrainingWallTime()-record.startWall>=actor->Group()->maximumWallSeconds)) {
        StopComposite(a,TrainingStatus::BudgetExhausted,"native_composite_group_time_budget_exhausted");return;
    }
    bool syncAfterDelivery=false;
    const auto consumingSearch=search;
    if(!actor->Measurement()) {
        if(actor->TimeBudgetExhausted() || record.groupState==NativeMatchedOmissionState::BudgetExhausted){StopComposite(a,TrainingStatus::BudgetExhausted,actor->RejectionReason());return;}
        if(state==NativeTrainingState::CapturingReferences) {
            if(++invalidReferences>plan.maximumInvalidReferenceProbes)Finish(TrainingStatus::InvalidObservation,actor->RejectionReason());
        }
        else {
            const auto rejection=actor->RejectionReason().empty()?"native_composite_measurement_rejected":actor->RejectionReason();
            if(plan.protocol.schemaVersion==5 && record.purpose==CompositeMeasurementPurpose::Search &&
                plan.search.invalidMeasurementRecovery==InvalidMeasurementRecovery::AdvanceRejectedCandidateWindow && actor->RejectedMeasurement()) {
                const auto failed=*actor->RejectedMeasurement();
                const auto revision=a.readModelRevision();
                if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
                Require(consumingSearch && search==consumingSearch,"candidate_window_recovery_search_changed");
                const auto before=consumingSearch->CandidateWindowRecoveries().size();
                try {
                    consumingSearch->RejectCandidateWindow(failed,revision);
                    if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || search!=consumingSearch || !actor->ownerLife.IsCurrent())return;
                    const auto& events=consumingSearch->CandidateWindowRecoveries();
                    Require(events.size()==before || events.size()==before+1,"candidate_window_recovery_delivery_count");
                    if(events.size()>before) {
                        Require(!compositeRecoveryRuntime.isEmpty(),"candidate_window_recovery_runtime_missing");
                        compositeRecoveryDeliveries.push_back({events.back(),compositeRecoveryRuntime});
                    }
                } catch(...) {
                    if(generation!=compositeGeneration || composite!=actor || attempt!=session || search!=consumingSearch)return;
                    // A partially recorded transition cannot later masquerade
                    // as a complete portable ledger, including after Reset.
                    compositeRecoveryDeliveryLogIntact=false;throw;
                }
            } else if(plan.protocol.schemaVersion==5)search->RejectCandidateWindow(rejection);
            else search->RejectComposite(rejection);
            syncAfterDelivery=true;
        }
    }
    else if(state==NativeTrainingState::CapturingReferences) {
        const auto measured=*actor->Measurement();const auto logical=*compositeRequest;
        measured.prepared.Require(plan.protocol,logical.runId,logical.trialId,logical.inputIndex,
            logical.baseModelRevision,logical.epoch,CompositeMeasurementPurpose::Reference,
            measured.prepared.identity->ownerScope,actor->SourceOrigin(),true);
        measured.RequirePrepared(measured.prepared);
        if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
        if(plan.protocol.schemaVersion==5)StageCandidateWindowReference(actor,measured);
        else {
            compositeReferenceMeasurements.push_back(measured);compositeReferenceGroups.push_back(record.groupId);
            try {
                if(compositeReferenceMeasurements.size()==plan.protocol.inputs.size())
                    references=CapturedReferences::CaptureComposite(plan.protocol,compositeReferenceMeasurements);
            }
            catch(...) {compositeReferenceMeasurements.pop_back();compositeReferenceGroups.pop_back();throw;}
            record.consumed=true;
            const auto& packets=record.group.packets;referencePackets.insert(referencePackets.end(),packets.begin(),packets.end());
        }
        if(references){referenceBinding=plan.search.initialModelRevision;CompositeBeginSearch(a);}
    }
    else {
        Require(bool(consumingSearch),"native_composite_search_missing");
        const auto measured=*actor->Measurement();
        const auto wasAccepted=consumingSearch->AcceptedCompositeObservations();const bool final=activeAction && activeAction->finalVerification;
        const auto revision=a.readModelRevision();
        if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
        try {
            if(plan.protocol.schemaVersion==5)consumingSearch->ConsumeCandidateWindow(measured,revision);
            else consumingSearch->ConsumeComposite(measured,revision);
        } catch(...) {
            if(generation!=compositeGeneration || composite!=actor || attempt!=session || search!=consumingSearch)return;
            throw;
        }
        if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || search!=consumingSearch || !actor->ownerLife.IsCurrent())return;
        // Consumption is already a production-kernel fact. Preserve it even
        // if retaining the physical checkpoint subsequently exhausts storage.
        record.consumed=consumingSearch->AcceptedCompositeObservations()>wasAccepted;
        RetainSelectedBoundary(a);
        if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor || attempt!=session || search!=consumingSearch || !actor->ownerLife.IsCurrent())return;
        if(final && record.consumed) {
            if(compositeFinalGroups.empty())compositeFinalGroups.resize(plan.protocol.inputs.size());
            compositeFinalGroups.at(compositeRequest->inputIndex)=record.groupId;
            finalPackets.insert(finalPackets.end(),record.group.packets.begin(),record.group.packets.end());
        }
        activeAction.reset();syncAfterDelivery=true;
    }
    compositeRequest.reset();const auto completedSink=plan.compositeSink;
    if(completedSink) {
        const auto snapshot=record;std::string failure;
        try{completedSink(snapshot);}
        catch(const std::exception& e){failure="native_composite_record_sink_failed:"+std::string(e.what());}
        catch(...){failure="native_composite_record_sink_failed";}
        if(generation!=compositeGeneration || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
        try{plan.compositeSink=completedSink;}
        catch(const std::exception& e){failure+=";native_composite_record_sink_state_copy_failed:"+std::string(e.what());}
        catch(...){failure+=";native_composite_record_sink_state_copy_failed";}
        if(generation!=compositeGeneration || composite!=actor || attempt!=session || !actor->ownerLife.IsCurrent())return;
        if(!failure.empty()) {
            if(ActiveComposite(state))StopComposite(a,TrainingStatus::InvalidObservation,failure);
            else {certificate.reset();outcome=TrainingStatus::InvalidObservation;reason=failure;}
            return;
        }
    }
    if(generation!=compositeGeneration || composite!=actor || attempt!=session || !ActiveComposite(state))return;
    CheckBudget(a,lastModel,NativeTrainingWallTime());
    if(!ActiveComposite(state) || !CheckCompositeGroupBudget(a,actor))return;
    if(syncAfterDelivery)SyncOutcome();
}
void NativeTrainingService::BeforeComposite(const NativeTrainingAdapter& a,double m,double w) {
    if(!ActiveComposite(state))return;
    const auto enteredGeneration=compositeGeneration;
    try {
        if(!a.trainingRequested()){StopComposite(a,TrainingStatus::ExternalStop,"external_stop");return;}
        CheckBudget(a,m,w);if(!ActiveComposite(state))return;if(a.validateExecution)a.validateExecution();
        if(waiting) {
            const auto actor=composite;const auto generation=compositeGeneration;{Dispatch scope(compositeDispatchDepth);actor->BeforeTick(m,w);}
            if(actor!=composite || !actor->ownerLife.IsCurrent() || state==NativeTrainingState::Idle)return;
            CollectCompositeRaw(a,actor,actor->cancelled);
            if(generation!=compositeGeneration || !ActiveComposite(state)){
                if(actor->Running())actor->SuspendOwned("native_composite_control_replaced");
                CollectCompositeRaw(a,actor,true);ArchiveComposite(actor);DeliverCompositeRaw(a,actor);return;
            }
            DeliverCompositeRaw(a,actor);
            if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor)return;
            CheckBudget(a,m,NativeTrainingWallTime());if(!ActiveComposite(state))return;
            ClosedComposite(a,actor);return;
        }
        if(state==NativeTrainingState::CapturingReferences) {
            if(referenceProbes>=plan.maximumReferenceProbes){StopComposite(a,TrainingStatus::BudgetExhausted,"reference_probe_budget_exhausted");return;}
            const auto input=compositeReferenceMeasurements.size();++referenceProbes;const auto run=plan.search.runId+"/capture/"+std::to_string(attempt);
            VerificationRequest request{run,run+"/"+std::to_string(referenceProbes),plan.protocol.inputs[input].id,
                plan.protocol.sampleId,plan.protocol.patternHash,plan.protocol.revision,plan.search.initialModelRevision,
                plan.protocol.routing,plan.search.initialModelEpoch,input};
            QueueComposite(a,request,CompositeMeasurementPurpose::Reference,m,w);return;
        }
        activeAction=search->NextAction();SyncOutcome();if(!activeAction || !ActiveComposite(state))return;
        const auto action=*activeAction;Require(a.readModelRevision()==action.baseModelRevision,"native_training_model_changed_before_action");
        if(action.kind==TrainingActionKind::ResistanceDomain) {
            CompositeRefreshCapacitance(a,search->Capacitance(),true);
            const auto domain=CompositeCapacitance()?a.assessResistanceDomainWithCapacitance(action.parameters,action.inputIndex,action.capacitance):
                a.assessResistanceDomain(action.parameters,action.inputIndex);
            CompositeRefreshCapacitance(a,search->Capacitance(),true);search->AssessedDomain(action.serial,domain,a.readModelRevision());
            activeAction.reset();SyncOutcome();return;
        }
        if(action.kind==TrainingActionKind::Edit) {
            CompositeRefreshCapacitance(a,search->Capacitance(),true);
            const auto changed=CompositeCapacitance()?a.applyWithCapacitance(action.parameters,action.capacitance):a.apply(action.parameters);
            if(changed.status==NativeEditStatus::Applied) {
                CompositeRefreshCapacitance(a,action.capacitance,true);finalPackets.clear();compositeFinalGroups.clear();compositeFinalRun.clear();
                const auto actual=a.readModelRevision();composite->RefreshOwnedAfterEdit(actual);
                search->Applied(action.serial,changed.effective,actual,CompositeCapacitance());
                if(search->Status()!=TrainingStatus::InvalidModel)referenceBinding=actual;
            }
            else if(changed.status==NativeEditStatus::Rejected && !changed.modelMayHaveChanged)
                search->DeclineEdit(action.serial,changed.reason,a.readModelRevision());
            else {StopComposite(a,TrainingStatus::InvalidModel,"native_training_live_edit_failed:"+changed.reason);return;}
            activeAction.reset();SyncOutcome();return;
        }
        VerificationRequest request{action.runId,action.trialId,plan.protocol.inputs[action.inputIndex].id,plan.protocol.sampleId,
            plan.protocol.patternHash,plan.protocol.revision,action.baseModelRevision,plan.protocol.routing,action.modelEpoch,action.inputIndex};
        QueueComposite(a,request,action.finalVerification?CompositeMeasurementPurpose::Final:CompositeMeasurementPurpose::Search,m,w);
    }
    catch(const NativeBoundaryRetentionBudgetExhausted& e){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::BudgetExhausted,e.what());}
    catch(const CompositeTrainingBudgetExhausted& e){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::BudgetExhausted,e.what());}
    catch(const CompositeBudget& e){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::BudgetExhausted,e.what());}
    catch(const CompositeTrainingStopped&){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::ExternalStop,"external_stop");}
    catch(const std::exception& e){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::InvalidModel,e.what());}
}
void NativeTrainingService::AfterComposite(const NativeTrainingAdapter& a,double m,double w) {
    if(!ActiveComposite(state) || !waiting)return;
    const auto enteredGeneration=compositeGeneration;
    try {
        if(!a.trainingRequested()){StopComposite(a,TrainingStatus::ExternalStop,"external_stop");return;}
        CheckBudget(a,m,w);if(!ActiveComposite(state))return;
        const auto actor=composite;const auto generation=compositeGeneration;{Dispatch scope(compositeDispatchDepth);actor->AfterTick(m,w);}
        if(actor!=composite || !actor->ownerLife.IsCurrent() || state==NativeTrainingState::Idle)return;
        CollectCompositeRaw(a,actor,actor->cancelled);
        if(generation!=compositeGeneration || !ActiveComposite(state)){
            if(actor->Running())actor->SuspendOwned("native_composite_control_replaced");
            CollectCompositeRaw(a,actor,true);ArchiveComposite(actor);DeliverCompositeRaw(a,actor);return;
        }
        DeliverCompositeRaw(a,actor);
        if(generation!=compositeGeneration || !ActiveComposite(state) || composite!=actor)return;
        CheckBudget(a,m,NativeTrainingWallTime());if(!ActiveComposite(state))return;ClosedComposite(a,actor);
    }
    catch(const NativeBoundaryRetentionBudgetExhausted& e){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::BudgetExhausted,e.what());}
    catch(const CompositeTrainingBudgetExhausted& e){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::BudgetExhausted,e.what());}
    catch(const CompositeTrainingStopped&){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::ExternalStop,"external_stop");}
    catch(const std::exception& e){if(enteredGeneration==compositeGeneration)StopComposite(a,TrainingStatus::InvalidObservation,e.what());}
}
void NativeTrainingService::StopComposite(const NativeTrainingAdapter& a,TrainingStatus terminal,const std::string& diagnostic) {
    if(!ActiveComposite(state))return;
    const auto actor=composite;const auto generation=compositeGeneration,session=attempt;
    CaptureCompositeInterrupt(a,diagnostic);
    if(composite!=actor || attempt!=session || compositeGeneration!=generation+1)return;
    if(search){if(terminal==TrainingStatus::BudgetExhausted)search->ExhaustBudget();else search->ExternalStop();}
    Finish(terminal,diagnostic+compositeCancellationDiagnostics);
    DeliverCompositeRaw(a,actor);
}
void NativeTrainingService::CaptureCompositeInterrupt(const NativeTrainingAdapter& a,const std::string& diagnostic) {
    InvalidateOwnerControlLifetime();
    if(!composite)return;const auto actor=composite;
    ++compositeGeneration;
    actor->InterruptOwnedRaw(diagnostic,true);
    if(compositeDispatchDepth)return;
    actor->SuspendOwned(diagnostic);CollectCompositeRaw(a,actor,true);ArchiveComposite(actor);
    waiting=false;compositeRequest.reset();
}
void NativeTrainingService::InterruptComposite(const NativeTrainingAdapter& a,const std::string& diagnostic) {
    InvalidateOwnerControlLifetime();
    if(!composite)return;const auto actor=composite;
    // Fresh authority for this actual owner hook, not a refreshed training
    // lease. It expires if a callback starts another Reset/Default operation.
    const auto deliveryLife=actor->ownerLife.IsAlive()?actor->observeOwner():RDK::UModuleLifecycleObservation{};
    CaptureCompositeInterrupt(a,diagnostic);
    // Lifecycle hooks intentionally finish their own Reset/Default afterward.
    // Delivery is the final service operation; callbacks cannot be followed by
    // stale control/archive writes in this interruption frame.
    DeliverCompositeRaw(a,actor,deliveryLife);
}
}
