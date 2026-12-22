#pragma once
#include "FinalVerification.h"
#include "TrainingParameters.h"
#include "ResistanceDomain.h"
#include "TrainingCapacitance.h"
#include <cmath>
#include <memory>
#include <map>
#include <stdexcept>

namespace NMSDK::TimeLearner {
// A labelled pass measures the complete input panel. It cannot be reduced to
// the single-synapse observations used by BoundedTrainingSession below.
// The caller owns the physical probes. There is no access to calibration or
// control examples here, and retaining a proposal is not final verification.
template<class State, class Measurement>
class BoundedPanelTraining {
    State retained;
    Measurement best;
    int capacity, used=1, accepted=0, selected=0;
public:
    BoundedPanelTraining(const State& initial,const Measurement& first,int maximumPasses)
        : retained(initial),best(first),capacity(maximumPasses) {
        if(capacity<1 || !std::isfinite(best.margin()))
            throw std::invalid_argument("invalid_initial_panel");
    }
    const State& state() const { return retained; }
    const Measurement& measurement() const { return best; }
    int passes() const { return used; }
    int edits() const { return accepted; }
    int selectedPass() const { return selected; }

    template<class Probe>
    bool propose(const State& candidate,Probe&& probe) {
        if(used>=capacity)throw std::invalid_argument("panel_budget_exhausted");
        const int index=used++;
        const auto result=probe(candidate);
        const auto score=result.margin();
        if(!std::isfinite(score))throw std::invalid_argument("invalid_panel_score");
        if(score<=best.margin())return false;
        retained=candidate;
        best=result;
        selected=index;
        ++accepted;
        return true;
    }
};

enum class TrainingStatus { Searching, Verifying, Exact, SearchUnresolved, BudgetExhausted,
    InvalidModel, InvalidObservation, ExternalStop };
enum class InvalidMeasurementRecovery { RetrySameCandidate, AdvanceUnassignedBurst, AdvanceRejectedCandidateWindow };
// Sequential preserves historical bounded-controller declarations. The opt-in
// Classic mode yields only at a completed candidate (including all repeats),
// never between an anchor and its input or in the middle of a native burst.
enum class InputTraversalPolicy { Sequential, ClassicCandidateRoundRobin };
inline constexpr std::size_t DefaultTraversalSeedElements=131072;
inline constexpr std::size_t DefaultCandidatesPerInputVisit=1;
struct InputSearchBounds {
    int minimumLength=1,maximumLength=1,minimumSynapses=1,maximumSynapses=128;
    double minimumResistance=0.,maximumResistance=0.;
};
struct CapacitanceSearchPolicy {
    // Finite absolute C/C0 mesh. It includes the unchanged full state and
    // independent per-scale normalizer/length cursors; no trend is assumed.
    double minimumScale=0.8,maximumScale=1.2;
    unsigned subdivisionDepth=2;
    std::size_t maximumContexts=5,maximumMembranes=1024;
    // Total retained L/Ns/Rs seed entries, reserved equally among C contexts.
    std::size_t maximumCursorElements=131072;
    bool operator==(const CapacitanceSearchPolicy&) const=default;
};
struct BoundedTrainingConfig {
    std::string runId,initialModelRevision;
    std::size_t initialModelEpoch=0,maximumProbes=0,maximumEdits=0;
    std::size_t maximumCandidatesPerInput=0,maximumSweeps=1,maximumInvalidObservations=0;
    // maximumInvalidObservations is a recoverable-invalid budget for the
    // entire attempt, shared by search and every final verification sweep.
    // Finite declared seed mesh. Native N1 with nonzero depth may prioritize
    // measured-bracket refinements within the same overall candidate budget.
    // Exhaustion never proves infeasibility or global monotonicity.
    unsigned resistanceSubdivisionDepth=4;
    // Native N1 visits legal geometries in passes, one unissued Rs per
    // geometry, plus a bounded local normalization turn after a measured
    // timing-ready amplitude miss. Its allowance is at most12 and a quarter
    // of remaining candidate/probe-pair/edit budgets; it is never replenished
    // by an improving scalar. Scheduling is independent of invalidMeasurementRecovery;
    // all finite probe/candidate budgets and domain reassessments still apply.
    // One preserves historical protocol. New N0 protocols may explicitly
    // require repeated native anchor/input pairs for every measured candidate.
    std::size_t n0CandidateRepeats=1;
    Normalization normalization=Normalization::SynapseCount;
    VerificationTolerances tolerances;
    std::vector<InputSearchBounds> bounds;
    std::optional<CapacitanceSearchPolicy> capacitanceSearch={};
    // Default preserves compatibility. Scalar AdvanceUnassignedBurst and the
    // sealed protocol5 AdvanceRejectedCandidateWindow are distinct policies.
    // Neither can skip reference capture or a final-verification input.
    InvalidMeasurementRecovery invalidMeasurementRecovery=InvalidMeasurementRecovery::RetrySameCandidate;
    // Opt-in N0 coupled search. Zero preserves the historical proposal order.
    // One input shares this finite allowance across all C contexts and sweeps;
    // improvements, revisits and invalid observations never replenish it.
    std::size_t maximumN0LengthProposals=0;
    InputTraversalPolicy inputTraversal=InputTraversalPolicy::Sequential;
    // Explicit scheduling quantum, in COMPLETE measured candidates. Three
    // allows a fresh length trend before another input changes the background;
    // one retains the first standalone candidate. This is not a tolerance.
    std::size_t candidatesPerInputVisit=DefaultCandidatesPerInputVisit;
    // Aggregate initial L/Ns/Rs seed storage across retained input/C cursors.
    // Measurement history remains bounded separately by the global budgets.
    std::size_t maximumTraversalSeedElements=DefaultTraversalSeedElements;
};
void ValidateN0LengthProposalBudget(const BoundedTrainingConfig& configuration);
void ValidateInvalidMeasurementRecovery(InvalidMeasurementRecovery policy,std::size_t invalidAllowance);
// Shared native declaration validation, before admission or serialization.
// Branch keeps its own reverse traversal and rejects a Classic-only choice.
void ValidateNativeInputTraversalConfiguration(const BoundedTrainingConfig& configuration);
void ValidateNativeInputTraversalConfiguration(const BoundedTrainingConfig& configuration,ProbeRouting routing);
// Numeric/routing preflight only; grants no reference/measurement authority.
void ValidateInputTraversalConfiguration(const VerificationProtocol& protocol,const BoundedTrainingConfig& configuration);
enum class TrainingActionKind { Edit, Probe, ResistanceDomain };
enum class TrainingMeasurementPurpose { Exploration, ProposalRecheck, SelectedStateRestore, FinalVerification };
const char* TrainingMeasurementPurposeName(TrainingMeasurementPurpose purpose);
struct TrainingAction {
    TrainingActionKind kind=TrainingActionKind::Probe;
    std::size_t serial=0,inputIndex=0,modelEpoch=0;
    std::string runId,trialId,baseModelRevision;
    std::vector<InputParameters> parameters;
    bool finalVerification=false;
    std::optional<TrainingCapacitance> capacitance={};
    TrainingMeasurementPurpose purpose=TrainingMeasurementPurpose::Exploration;
};
struct CandidateEvidence {
    std::size_t inputIndex=0,modelEpoch=0;
    InputParameters parameters;
    std::string modelRevision,trialId,anchorTrialId;
    double timingResidualLow=0.,timingResidualHigh=0.,amplitudeResidual=0.;
    double measuredRawPotential=0.;
    double parameterChangeCost=0.;
    bool withinTiming=false,withinAmplitude=false;
    std::vector<InputParameters> fullParameters;
    std::optional<TrainingCapacitance> capacitance={};
    TrainingMeasurementPurpose purpose=TrainingMeasurementPurpose::Exploration;
};
// The controller's completed local ranking decision, retained after moving to
// the next input. This is evidence for a future native graph checkpoint, not a
// physical snapshot, restoration capability or all-input certificate.
struct MeasuredCandidateSelection {
    std::size_t serial=0,sweep=0,inputPosition=0;
    CandidateEvidence candidate;
};
struct TrainingRejection { std::string trialId,reason; };
enum class CandidateRecoveryDisposition { CursorAdvanced, InvalidBudgetStop, RestoredBestStop };
struct CandidateRecoveryEvidence {
    std::size_t actionSerial=0,inputIndex=0,candidateInputIndex=0,sweep=0,modelEpoch=0,invalidBefore=0,invalidAfter=0;
    std::string runId,trialId,baseModelRevision,effectiveModelRevision;
    bool anchor=false;
    PeakValidity validity=PeakValidity::Missing;
    std::vector<InputParameters> fullParameters;
    std::optional<TrainingCapacitance> capacitance={};
    CandidateRecoveryDisposition disposition=CandidateRecoveryDisposition::InvalidBudgetStop;
    TrainingStatus statusAfter=TrainingStatus::InvalidObservation;
    std::string reasonAfter;
};
// Search control evidence only: a rejected group contributes no scalar residual.
// This is DATA, not a constructor for RejectedCompositeMeasurement authority.
struct CandidateWindowRecoveryEvidence {
    CandidateRecoveryEvidence transition;
    std::string groupId,rejectedContentId,sourceOrigin,ownerScope,candidateWitnessId;
    std::size_t issuedProbes=0,appliedEdits=0,acceptedCompositeObservations=0;
};
struct CandidateRepeatEvidence {
    std::size_t inputIndex=0,modelEpoch=0;
    std::string modelRevision;
    std::vector<InputParameters> fullParameters;
    std::vector<std::string> trialIds,anchorTrialIds;
    std::vector<double> rawPotentials;
    double minimumRawPotential=0.,maximumRawPotential=0.;
    bool withinTiming=false,withinAmplitude=false;
    bool complete=true;
    std::string reason="required_measurements_collected";
    std::optional<TrainingCapacitance> capacitance={};
};
// Shared preflight before paying for reference measurements. Uses the same
// bounds/physical-bank legality and tolerances as the actual decision session.
void ValidateBoundedTrainingInputs(const VerificationProtocol& protocol,const BoundedTrainingConfig& configuration,
                                   const std::vector<InputParameters>& initial);
// Explicit protocol5 numeric preflight only, before reference capture. Success
// grants no reference/measurement authority; the typed constructor requires it.
void ValidateCandidateWindowTrainingConfiguration(const VerificationProtocol&,const BoundedTrainingConfig&,
    const std::vector<InputParameters>& initial);

void ValidateCapacitanceSearchPolicy(const CapacitanceSearchPolicy& policy);
void ValidateCapacitanceSearchPolicy(const BoundedTrainingConfig& configuration,ProbeRouting routing);

// Native preflight calls this before reference probes; the standalone decision
// session uses the same owner/policy contract.
void ValidateBoundedTrainingCapacitance(const BoundedTrainingConfig& configuration,
    const std::optional<TrainingCapacitance>& owned);

// Common decision controller. Adapters alone apply edits/read back the graph,
// prepare native probes and schedule children. No Rdk calls or physical reset
// live here. A local candidate is never an Exact result: the unchanged final
// graph must pass the independent all-input FinalVerificationSession.
class BoundedTrainingSession {
public:
    // Standalone callers may declare their own physical-domain responsibility.
    // Native N1 service always requests the explicit derived-domain actions.
    BoundedTrainingSession(CapturedReferences references,BoundedTrainingConfig config,
                           std::vector<InputParameters> initial,bool requireResistanceDomains=false,
                           std::optional<TrainingCapacitance> initialCapacitance={});
    BoundedTrainingSession(CapturedReferences,CandidateWindowReferenceSet,BoundedTrainingConfig,
        std::vector<InputParameters> initial,bool requireResistanceDomains=false,
        std::optional<TrainingCapacitance> initialCapacitance={});
    std::optional<TrainingAction> NextAction();
    void Applied(std::size_t actionSerial,const std::vector<InputParameters>& effective,
                 const std::string& actualModelRevision,std::optional<TrainingCapacitance> effectiveCapacitance={});
    void DeclineEdit(std::size_t actionSerial,const std::string& reason,const std::string& unchangedModelRevision);
    void AssessedDomain(std::size_t actionSerial,const ResistanceDomainAssessment& assessment,
                        const std::string& unchangedModelRevision);
    void Arm(std::size_t actionSerial,const PreparedVerificationProbe& prepared);
    void Consume(const ProbeObservation& observation,const std::string& actualModelRevision);
    void ArmComposite(std::size_t actionSerial,const PreparedCompositeMeasurement& prepared);
    void ConsumeComposite(const ValidatedCompositeMeasurement& measurement,const std::string& actualModelRevision);
    void RejectComposite(const std::string& reason);
    void ArmCandidateWindow(std::size_t actionSerial,const PreparedCompositeMeasurement&);
    void ConsumeCandidateWindow(const ValidatedCompositeMeasurement&,const std::string& actualModelRevision);
    void RejectCandidateWindow(const std::string& reason);
    void RejectCandidateWindow(const RejectedCompositeMeasurement&,const std::string& actualModelRevision);
    void ExternalStop();
    // Adapter-owned wall/model-time deadline; cannot manufacture convergence.
    void ExhaustBudget();
    TrainingStatus Status() const { return status; }
    const std::string& Reason() const { return stopReason; }
    const std::optional<TrainingCertificate>& Certificate() const;
    const std::vector<CandidateEvidence>& Evidence() const { return evidence; }
    const std::optional<MeasuredCandidateSelection>& SelectedMeasuredBoundary() const {return selectedMeasuredBoundary;}
    const std::vector<TrainingRejection>& Rejected() const { return rejected; }
    const std::vector<CandidateRecoveryEvidence>& Recoveries() const { return recoveries; }
    const std::vector<CandidateWindowRecoveryEvidence>& CandidateWindowRecoveries() const {return candidateWindowRecoveries;}
    const std::vector<CandidateRepeatEvidence>& CandidateRepeats() const { return candidateRepeats; }
    const std::vector<ResistanceDomainAssessment>& Domains() const { return domains; }
    const std::vector<InputParameters>& Parameters() const { return current; }
    const std::optional<TrainingCapacitance>& Capacitance() const { return currentCapacitance; }
    const std::string& ModelRevision() const { return revision; }
    std::size_t ModelEpoch() const { return epoch; }
    std::size_t IssuedProbes() const { return probes; }
    std::size_t AppliedEdits() const { return edits; }
    // Attempt-wide charge, including every final verification sweep. This is
    // not Rejected().size(): that array also contains non-observation failures.
    std::size_t InvalidObservations() const { return invalid; }
    std::size_t AcceptedCompositeObservations() const {return acceptedComposite;}
private:
    enum class Phase { Candidate, Anchor, Input, Verify };
    CapturedReferences references;
    std::optional<CandidateWindowReferenceSet> candidateWindowReferences;
    BoundedTrainingConfig config;
    TrainingStatus status=TrainingStatus::Searching;
    std::string stopReason;
    Phase phase=Phase::Candidate;
    std::vector<InputParameters> current;
    std::optional<TrainingCapacitance> currentCapacitance;
    std::vector<std::size_t> order;
    std::size_t position=0,sweep=0;
    std::size_t serial=0,epoch=0,probes=0,edits=0,invalid=0,acceptedComposite=0;
    std::string revision,anchorTrial;
    std::string compositeAnchorWitness;
    std::optional<ValidatedProbeMeasurement> anchor;
    std::optional<TrainingAction> pending;
    std::optional<PreparedVerificationProbe> armed;
    std::optional<PreparedCompositeMeasurement> compositeArmed;
    // Do not clear with the local cursor: an adapter must still observe a
    // selection made immediately before AdvanceInput or terminal Stop.
    std::optional<MeasuredCandidateSelection> selectedMeasuredBoundary;
    std::map<std::size_t,std::size_t> n0LengthProposalsIssued;
    // Enumeration state belongs to a single physical search context. Keeping
    // it separate from measurements/references enables fair bounded traversal
    // of joint physical candidates without resetting the training session.
    struct CandidateCursor {
        struct N0GeometryTurn {
            CandidateEvidence best;
            std::size_t proposalsRemaining=0;
        };
        std::vector<int> lengths,counts;
        std::vector<double> resistances;
        std::vector<std::vector<InputParameters>> n0Priority,issuedN0Candidates;
        std::vector<N0GeometryTurn> n0GeometryTurns;
        std::size_t lengthIndex=0,normalizerIndex=0;
        bool initialCandidatePending=false,domainReady=false;
        // N1 yields after one domain candidate per geometry turn, independent
        // of the policy used to recover an invalid measurement.
        // These belong to each suspended C context, not the whole session.
        bool domainYieldPending=false,domainPassIssuedCandidate=false;
        // One finite local turn per geometry visit, within all global budgets.
        bool domainLocalTurnUsed=false;
        std::size_t domainLocalTurnsRemaining=0;
        std::size_t domainLength=0,domainNormalizer=0,domainVariant=0;
        std::vector<InputParameters> domainGeometry;
        std::string domainScope,candidateResistanceScope;
        std::vector<std::pair<std::string,CandidateEvidence>> resistanceMeasurements;
        std::vector<std::pair<std::string,std::vector<InputParameters>>> visitedDomainCandidates;
        std::vector<CandidateEvidence> lengthMeasurements;
        // Opt-in sealed rejection recovery only. Each C context owns its
        // own rejected points and finite domain-only fallback. Geometry is
        // proposed here; its Rs interval must still come from a fresh adapter.
        std::optional<std::vector<InputParameters>> n1RecoveryGeometry;
        std::vector<std::vector<InputParameters>> n1RejectedCandidates;
        std::vector<int> n1RecoveryLengths;
        std::size_t n1RecoveryCount=0;
        bool n1RecoveryPreferMinimum=false,n1RecoveryFallbackAllowed=false;
    };
    struct CapacitanceContext {
        CandidateCursor suspended;
        std::optional<double> absoluteScale={};
        bool exhausted=false;
    };
    struct JointCandidate {
        std::vector<InputParameters> parameters;
        std::optional<TrainingCapacitance> capacitance;
        // Native N1 preview identity: equal scalar parameters/C are not proof
        // of equal physical bindings, allocated graph or effective children.
        // Empty only for the standalone/no-domain and N0 paths.
        std::string modelScope;
    };
    // Workspace of the current input search, deliberately separate from the
    // attempt-wide budgets, replay guards, pending/armed measurements and the
    // independent final-verification owner. This is NOT a model checkpoint.
    // Historical fullParameters/C maps and residuals cannot be reapplied to a
    // changed background as though they were fresh evidence for that graph.
    struct InputSearchState {
        std::vector<InputParameters> background;
        std::optional<TrainingCapacitance> backgroundCapacitance;
        std::size_t candidates=0;
        std::size_t candidatesInVisit=0;
        std::optional<CandidateEvidence> best;
        // Indices into immutable attempt evidence, not graph checkpoints.
        // Keep the best coordinates from EACH completed visit. Historical
        // residuals never enter ranking after another input changes the graph.
        std::optional<std::size_t> visitBestEvidence;
        std::vector<std::size_t> retainedVisitProposals;
        bool selectingProposals=false,selectionDomainReady=false;
        std::size_t selectionCursor=0;
        std::string selectionDomainScope;
        std::size_t suspendedAtEpoch=0;
        bool restoringBest=false;
        CandidateCursor cursor;
        // Only inactive C cursors are suspended; the active one is cursor.
        std::vector<CapacitanceContext> capacitanceContexts;
        std::size_t activeCapacitanceContext=0,nextCapacitanceContext=0;
        std::vector<JointCandidate> issuedJointCandidates;
        std::vector<CandidateEvidence> candidateMeasurements;
    };
    InputSearchState inputSearch;
    std::vector<std::optional<InputSearchState>> suspendedInputs;
    std::vector<bool> completedInputs;
    // Once the remaining budget is reserved for selection, no input may
    // spend it on new exploration. It is never replenished at a revisit.
    bool classicSelectionOnly=false;
    void SelectCapacitanceContext(std::size_t index);
    void AdvanceCapacitanceContext();
    std::optional<TrainingCapacitance> CandidateCapacitance(const std::vector<InputParameters>& parameters) const;
    bool requireResistanceDomains=false;
    std::vector<ResistanceDomainAssessment> domains;
    std::vector<CandidateEvidence> evidence;
    std::vector<CandidateRepeatEvidence> candidateRepeats;
    std::vector<TrainingRejection> rejected;
    std::vector<CandidateRecoveryEvidence> recoveries;
    std::vector<CandidateWindowRecoveryEvidence> candidateWindowRecoveries;
    std::set<std::string> seenTrials;
    std::set<std::string> seenCompositeGroups,seenCompositeProofs;
    std::set<std::string> seenRejectedCompositeProofs;
    std::unique_ptr<FinalVerificationSession> verification;
    std::size_t verificationInvalidAccounted=0;
    void BeginInput();
    void BeginInputSweep();
    void SelectRoundRobinInput();
    void RebaseClassicInputSearch();
    bool SameClassicProposal(std::size_t a,std::size_t b,std::size_t input) const;
    void RetainClassicVisitProposal();
    bool CanAffordClassicExploration() const;
    void BeginClassicProposalSelection();
    bool RoundRobinInputs() const;
    void InitializeDecisionState();
    void ArmTyped(std::size_t,const PreparedCompositeMeasurement&,const CandidateWindowReferenceSet*);
    void ConsumeTyped(const ValidatedCompositeMeasurement&,const std::string&,const CandidateWindowReferenceSet*);
    void RejectTyped(const std::string&,const CandidateWindowReferenceSet*);
    void AdvanceInput();
    void BeginVerification();
    void FinishVerification();
    bool Legal(const std::vector<InputParameters>& parameters) const;
    bool PrepareCandidate(std::vector<InputParameters>& parameters) const;
    bool NextCandidate(std::vector<InputParameters>& parameters);
    enum class DynamicCandidate { Candidate, NeedDomain, Exhausted };
    DynamicCandidate NextClassicSelectionCandidate(std::vector<InputParameters>&,
        std::optional<TrainingCapacitance>&);
    void RejectClassicSelectionProposal(const std::string& reason);
    DynamicCandidate NextDomainCandidate(std::vector<InputParameters>& parameters);
    void AdvanceDomainGeometry();
    void PrioritizeMeasuredLength(const CandidateEvidence& measurement);
    void PrioritizeN0Neighbors(const CandidateEvidence& measurement);
    bool PrioritizeN0LengthNeighborhood();
    void PrioritizeRejectedN0BranchLength();
    void PrioritizeRejectedN1();
    bool QueueRejectedN1Geometry(bool allowSameLength);
    bool FallbackRejectedN1Geometry();
    // Shared private acceptance path after legacy or typed admission.
    void AcceptValidatedScalar(const ValidatedProbeMeasurement& measurement);
    void Reject(const std::string& reason);
    void RecordIncompleteCandidateRepeats(const std::string& reason);
    void Stop(TrainingStatus terminal,const std::string& reason={});
};
const char* TrainingStatusName(TrainingStatus status);
}
