// ===========================================================
// Version:        3.0.2
// ===========================================================
/* ***********************************************************
@Copyright Alexander V. Bakhshiev, 2002.
E-mail:		alexab@ailab.ru
url:            http://ailab.ru

This file - part of the project: Neuro Modeler Software Developer Kit (NMSDK)

File License:        BSD License
Project License:     BSD License
See file license.txt for more information
*********************************************************** */

#ifndef NNEURONTIMELEARNERBRANCH_H
#define NNEURONTIMELEARNERBRANCH_H

#include "NDatasetMatrix.h"
#include "NPulseGenerator.h"
#include "NPulseNeuron.h"
#include "NNeuronPostTrainTune.h"
#include "NNeuronTimeLearnerStructuralAmp.h"
#include "TimeLearner/NativeProbe.h"
#include "TimeLearner/NativeRecognitionTrial.h"
#include "TimeLearner/NativeModelEditor.h"
#include "TimeLearner/NativeCapacitanceEdit.h"
#include "TimeLearner/TrainingCapacitance.h"
#include "TimeLearner/NativeTrainingService.h"
#include "TimeLearner/NativeTrainingIntent.h"
#include "TimeLearner/NativeModelBuilder.h"
#include "TimeLearner/ConfiguredNativeTraining.h"
#include "TimeLearner/NativeLearnedStateSink.h"
#include "../../../Rdk/Deploy/Include/rdk.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <cstring>

#include "TimeLearner/AutonomousShortPacket.h"
#include "TimeLearner/PacketController.h"

namespace NMSDK {
namespace TimeLearner { class NativeRecognitionProofResolver; }
namespace TimeLearner { class NativeMeasuredTrainingBoundary; }
namespace TimeLearner { struct NativeTrainingExport; class NativeCompositeTrainingAttempt; struct NativeLearnerLifecycle; struct NativeRecognitionControl; class NativePostTuneOwnerBoundary; class NativeFinalizationBoundary; struct NativeRecognitionHold; class NativeOwnedPostTunePhase; struct NativePostTuneTransactionSpec; class NativeLiveFinalization; struct NativeLiveFinalizationSpec; }

using namespace RDK;

/// Single-dendrite temporal-pattern learner: N pulses attach at different distances
/// on one cable. DendriteLength[k] is pulse-k attach segment on Dendrite1 (>=1;
/// soma has no excitatory inputs). Reverse sequential sync + joint amp normalize.
class RDK_LIB_TYPE NNeuronTimeLearnerBranch: public UNet
{
 friend class TimeLearner::NativeCompositeTrainingAttempt;
 friend class TimeLearner::NativePostTuneOwnerBoundary;
 friend class TimeLearner::NativeMeasuredTrainingBoundary;
 friend struct TimeLearner::NativeLearnerLifecycle;
 friend struct TimeLearner::NativeRecognitionControl;
public:
    // Explicit 20 kHz profile. Existing controllers keep their original defaults.
    TimeLearner::PacketProperties<NNeuronTimeLearnerBranch> packet{this};
    static TimeLearner::ShortPacket::Branch TrainShortPacket(TimeLearner::ShortPacket::Packet target,
            std::vector<TimeLearner::ShortPacket::Projection>* history=nullptr,bool recover=false) {
        return TimeLearner::ShortPacket::trainBranch(target,history,recover);
    }

 /// Missing property in existing configs means legacy version 1.
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> ControllerVersion;
 UProperty<std::string, NNeuronTimeLearnerBranch, ptPubParameter> ControllerConfiguration;
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter | ptPubState> ConfiguredModelInitialized;
 /// 0 - do not rebuild; 1 - BuildStructure in ABuild
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> StructureBuildMode;
 
 /// Class name for DatasetMatrix child generators
 UProperty<std::string, NNeuronTimeLearnerBranch, ptPubParameter> PulseGeneratorClassName;
 
 /// Neuron class name
 UProperty<std::string, NNeuronTimeLearnerBranch, ptPubParameter> NeuronClassName;
 
 /// Synapse class name (reserved)
 UProperty<std::string, NNeuronTimeLearnerBranch, ptPubParameter> SynapseClassName;
 
 /// 0 - auto clear IsNeedToTrain after learning; 1 - external control
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> CalculateMode;
 
 /// Training in progress
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> IsNeedToTrain;
 
 /// Forwarded to DatasetMatrix.Delay (pause between bursts, sec)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> Delay;
 
 /// Kept for compatibility; not used as iteration length
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SpikesFrequency;
 
 /// Number of pulses in the pattern (legacy name; not the neuron dendrite count)
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> NumInputDendrite;
 
 /// Max dendrite segments
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> MaxDendriteLength;
 
 /// ISI sequence for DatasetMatrix.MatrixData (N x 1), also stored as TrainingPattern
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptPubParameter> InputPattern;
 
 /// Reserved (experiments)
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptPubParameter> AdditionalInputPattern;
 
 /// Previous InputPattern snapshot
 MDMatrix<double> PrevInputPattern;
 
 /// Dendrite amplitudes: [0]=sum, [i]=Dendrite i_1
 UProperty<MDMatrix<double>,NNeuronTimeLearnerBranch,ptOutput | ptPubState> DendriteNeuronAmplitude;
 
 /// Soma amplitudes: [0]=sum, [i]=Soma i
 UProperty<MDMatrix<double>,NNeuronTimeLearnerBranch,ptOutput | ptPubState> SomaNeuronAmplitude;
 
 /// Current LTZone threshold
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> LTZThreshold;
 
 /// Threshold after training
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> FixedLTZThreshold;
 
 /// Threshold while training (raised)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> TrainingLTZThreshold;
 
 /// Force FixedLTZThreshold
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> UseFixedLTZThreshold;
 
 /// Legacy: set FixedLTZ from last muted sync LTZ min/max (Branch prefers parallel peak)
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> AutoCalibrateFixedLTZThreshold;
 
 /// 0 = gap_fraction (min + f*(max-min)); 1 = peak_fraction (max*f). Branch Done uses peak_fraction.
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> CalibrateLTZThresholdMode;
 
 /// Fraction for gap_fraction or peak_fraction calibration (Branch default 0.99 of parallel peak)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> CalibrateLTZThresholdFraction;
 
 /// Lower clamp for calibrated threshold
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> CalibrateLTZThresholdMin;
 
 /// Upper clamp for calibrated threshold (Branch default 1.0 — peak can exceed 0.05)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> CalibrateLTZThresholdMax;
 
 /// Result of last FixedLTZ calibration (0 if not calibrated)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubState> CalibratedFixedLTZThreshold;
 
 /// Neuron output copy
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> Output;
 
 /// Trace: amp error / dt diagnostic (1×N), for StatisticDoubleMatrix
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> AmpDtTrace;
 
 /// Trace: tip synapse resistance per dendrite
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> TipSynapseResistanceTrace;
 
 /// Trace: ResistanceStatus per dendrite
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> ResistanceStatusTrace;
 
 /// Trace: NoImproveResistanceCount per dendrite
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> NoImproveResistanceTrace;
 
 /// Trace: EffectiveResistanceGain per dendrite
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> EffectiveGainTrace;
 
 /// Trace: DendriteLength per dendrite
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> DendriteLengthTrace;
 
 /// Trace: |dt| from last sync decision per dendrite
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> LastAbsDtTrace;
 
 /// Trace: stimulus / iteration counter (1×1 or 1×N)
 UProperty<MDMatrix<double>, NNeuronTimeLearnerBranch, ptOutput | ptPubState> StimulusIterTrace;
 
 /// Resistance for extra synapses (k>=2)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SynapseResistanceStep;
 
 /// 0 = structural (grow NumSynapse); 1 = parametric (NumSynapse=1, tune tip Resistance)
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> NormalizationMode;

 /// Mode 0 only: accept a stable lower integer synapse count when adjacent
 /// counts repeatedly straddle the requested amplitude.
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> AcceptQuantizedAmpUnderTarget;

 /// F3/A5: Neuron->Reset() at the start of every training burst (deterministic IC).
 /// Default false preserves historical behaviour (Reset only after structure/Rs change).
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> ResetNeuronBeforeTrainBurst;

 /// F5/A7: TipR-corrected attenuation gamma estimate (see Classic). Default off.
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> CorrectAttenuationGammaForTipR;
 
 /// Reference tip synapse resistance at L==1 (typically 8.6e7)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SynapseResistanceBase;
 
 /// Common-interval summary: greatest per-input minimum Rs; the optimizer clamps each tip independently.
 UProperty<double, NNeuronTimeLearnerBranch, ptPubState> ResistanceMin;

 /// Most restrictive per-input minimum Rs/Rm ratio.
 UProperty<double, NNeuronTimeLearnerBranch, ptPubState> ResistanceMinRatio;

 /// Effective lower Rs bound for each input, relative to that input's own membrane.
 UProperty<std::vector<double>, NNeuronTimeLearnerBranch, ptPubState> ResistanceMinByInput;

 /// Effective upper Rs bound for each input, relative to that input's own membrane.
 UProperty<std::vector<double>, NNeuronTimeLearnerBranch, ptPubState> ResistanceMaxByInput;

 /// Effective minimum Rs/Rm ratio for each input.
 UProperty<std::vector<double>, NNeuronTimeLearnerBranch, ptPubState> ResistanceMinRatioByInput;
 
 /// Common-interval summary: smallest per-input maximum Rs; may be below ResistanceMin when local intervals do not overlap.
 UProperty<double, NNeuronTimeLearnerBranch, ptPubState> ResistanceMax;

 /// Enable W3: use dendrite length as an amplitude escape at the Rmax ceiling
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> EnableRmaxLengthEscape;

 /// Per-input upper Rs/Rm ratio; its reciprocal sets the configured lower ratio before the stability floor.
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> MaxSynapseToMembraneResistanceRatio;

 
 /// Cable attenuation gamma for feedforward R*=exp(-gamma*deltaL); <=0 = auto-estimate
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> AttenuationGamma;

 /// Re-estimate AttenuationGamma from measured amplitude while training
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> AutoEstimateAttenuationGamma;

/// Diagnostic option: keep the automatic attenuation estimate per input instead of sharing one scalar
UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> UsePerInputAttenuationGamma;

/// Runtime attenuation estimate associated with each input dendrite
UProperty<std::vector<double>, NNeuronTimeLearnerBranch, ptPubState> AttenuationGammaByInput;
 
 /// P-regulator gain for parametric R step (0..1], default 0.4
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> ResistanceAdjustGain;
 
 /// Current tip ExcSynapse1 resistance per dendrite (parametric mode)
 UProperty<std::vector<double>, NNeuronTimeLearnerBranch, ptPubParameter | ptPubState> TipSynapseResistance;
 
 /// Pulse attach segments on Dendrite1: [k]>=1 (soma has no excitatory inputs)
 UProperty<std::vector<int>, NNeuronTimeLearnerBranch, ptPubParameter> DendriteLength;
 
 /// Dendrite lengths before the last structural change (for pruning old tip synapses)
 std::vector<int> OldDendriteLength;
 
 /// Reference soma amplitude at length 1
 UProperty<std::vector<double>, NNeuronTimeLearnerBranch, ptPubParameter> InitialSomaPotential;
 
 /// Excitatory synapse counts on distal segments
 UProperty<std::vector<int>, NNeuronTimeLearnerBranch, ptPubParameter> NumSynapse;
 
 /// Min time after first impulse of previous iteration before next may start (sec) — parameter t
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> IterationGap;

 /// When true, EffectiveIterationGap/Delay ignore XML floor and use span+settle+slack
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> AutoScaleIterationGap;
 
 /// |dt| below this => dendrite considered synchronized (sec)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SyncTolerance;
 
 /// Half-width of soma peak search window around Expected[i]+cable delay (sec)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> PeakMeasureMargin;
 
 /// Floor for DelayUseOf agree_margin: max(SyncTolerance, DelayAgreeMarginMin) (sec)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> DelayAgreeMarginMin;
 
 /// 0 - joint train (length+synapses); 1 - legacy unused; 2 - Done
 UProperty<int, NNeuronTimeLearnerBranch, ptPubState> TrainingPhase;

 /// 0 = no failure; 1 = unresolved amplitude error at ResistanceMax;
 /// 2 = required segment order cannot be restored at MaxDendriteLength;
 /// 3 = repeated invalid peak with no permitted recovery step;
 /// 4 = no stable fixed step for any Rs; 5 = no monotone Rs floor;
 /// 6 = invalid channel integration parameters
 UProperty<int, NNeuronTimeLearnerBranch, ptPubState> TrainingFailureReason;
 
 /// One-shot reset to initial untrained structure/state
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubState> ResetToUntrainedState;

 /// When true, an explicit loaded per-input TipSynapseResistance vector takes
 /// precedence over the scalar base and saved snapshot during a cold reset.
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> UseLoadedTipResistanceOnUntrainedReset;
 
 /// Experiment id when ExperimentMode is on (1=PatternRecognition, 2=LearningSecondPattern)
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> ExperimentNum;
 
 /// When true, ACalculate runs Experiment() instead of Training()
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> ExperimentMode;
 
 /// Enable detailed DEBUG logging of sync/norm steps
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> EnableDebug;
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> EnableTrainingAudit;

 /// Per-experiment overrides of neuron class element defaults applied after the
 /// Neuron is recreated from NeuronClassName (BuildStructure / PostTune rebuild).
 /// Value <= 0 keeps the class value.
 /// Initial EstDelayPerSeg (sec/segment) at reset; <=0 keeps kDelayPerSegDefault (0.005).
 /// Needed when the class tau is overridden (tau 0.75 ms -> 0.25 ms/seg): a 20x wrong
 /// initial estimate mis-places the peak window and the d2 peak is never seen.
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> InitEstDelayPerSeg;
 /// TipR@Rmin no-improve guard (default 0 = old behaviour: every length apply at
 /// Rmin counts toward kNoImproveLimit even when |dt| shrinks). When > 0, a length
 /// apply at Rmin whose |dt| shrank (same sign) by at least
 /// RminNoImproveMinProgress * EstDelayPerSeg * |applied_delta| clears the streak,
 /// so a monotonically converging dendrite is not marked best-effort at short L.
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> RminNoImproveMinProgress;
 /// Re-measure sync after a normalization edit (TipR / NumSynapse).
 /// 0 = old behaviour; 1 = reopen the edited pulse (and earlier targets) after a
 /// TipR edit, as for structural edits; 2 = full reopen of all pulses after any
 /// normalization edit.
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> ResyncAfterNormalization;
 /// Diagnostic state: number of resync-after-normalization events
 UProperty<int, NNeuronTimeLearnerBranch, ptPubState> ResyncAfterNormalizationCount;

 /// SyncCapacitanceTrim (default 0 = old). 1 = when pulse k is about to be
 /// promoted to synced, trim the capacitance C_k of its own branch interval
 /// (segments L_{k+1}+1..L_k, which only delay pulses <=k) to remove the
 /// residual arrival error, and re-measure before promotion.
 /// Limits: |C_k/C0-1|<=SyncCapTrimMaxRel, R*C_k>=max(SyncCapTrimMinTau, dt).
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> SyncCapacitanceTrim;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SyncCapTrimTolerance;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SyncCapTrimMaxRel;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SyncCapTrimMinTau;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SyncCapTrimGain;
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> SyncCapTrimMaxSteps;
 /// Per-pulse interval capacitance C_k (F); empty / <=0 = class capacitance.
 UProperty<std::vector<double>, NNeuronTimeLearnerBranch, ptPubParameter | ptPubState> DendriteCapacitance;
 UProperty<int, NNeuronTimeLearnerBranch, ptPubState> SyncCapTrimCount;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> OverrideMembraneCapacity;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> OverrideExcMembraneResistance;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> OverrideInhMembraneResistance;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> OverrideExcSynapseResistance;
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> OverrideInhSynapseResistance;

 /// TimeLearnerTrainingDynamics.log thinning: first DynamicsLogHead records are
 /// written in full; afterwards every DynamicsLogEvery-th record, component_state
 /// only if DynamicsLogComponentState. DynamicsLogHead < 0 keeps legacy behaviour.
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> DynamicsLogHead;
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> DynamicsLogEvery;
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> DynamicsLogComponentState;
 long long DynamicsLogCounter = 0;

 /// When true, after sync+amp Done run PostTune (tip-resistance + silent mid)
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> EnablePostTrainTuning;

 /// 0=Off 1=CanonRmin 2=FlatLastR 3=KeepDone 4=SearchSynthetic
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> PostTrainTipResistanceMode;

 /// Silent-mid FixedLTZ after tip tune
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> EnablePostTrainMidThreshold;

 /// 0=Auto(soma) 1=Ltz 2=Soma
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> PostTrainMidMetric;

 /// Floor / first tips for CanonRmin (default 2e7)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> TipResistanceCanonFloor;

 /// Last tip for CanonRmin / FlatLastR (default 8.6e7)
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> TipResistanceCanonLast;

 /// LTZ threshold during PostTune probes
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> PostTrainSilentThreshold;

 /// Test inference: apply probe candidate_mid when NonSeparable/silent (default off)
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> UseCandidateMidOnNonSeparableTest;

 /// Max synthetic foils
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> PostTrainSyntheticFoilCount;

 /// SearchSynthetic iteration budget
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> PostTrainTipSearchIters;

 /// True after PostTune finished (pub state)
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubState> PostTrainTuneComplete;

 /// PostTrainTune result code (PostTrainTune::kResult*); Complete ≠ PASS
 UProperty<int, NNeuronTimeLearnerBranch, ptPubState> PostTuneResult;

 /// When true: each tip Exc@L[k] also drives InhSynapse1 on segment L[k]+1
 /// (same Generator). Cable grows to max(L)+1. Mute links Exc+Inh; Done → 2N.
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> EnableNextSegmentInhibition;

 /// Segmental Exc+Inh: Exc@PulseAttachPos, Inh@(attach+d); d=SegExcInhDelta (default 8).
 UProperty<bool, NNeuronTimeLearnerBranch, ptPubParameter> EnableSegExcInh;

 /// Distal offset for SegEI (default 8). If ==1 with NextSeg, NextSeg link is skipped.
 UProperty<int, NNeuronTimeLearnerBranch, ptPubParameter> SegExcInhDelta;

 /// SegEI α: InhResistance = ExcTipR / max(α,eps).
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> SegExcInhAlpha;

 /// NextSeg Inh resistance override; <=0 keeps SynapseResistanceBase (legacy).
 UProperty<double, NNeuronTimeLearnerBranch, ptPubParameter> NextSegInhResistance;

protected:
 /// Previous NumInputDendrite (resize / rebuild)
 int OldNumInputDendrite;
 
 /// Shared NDatasetMatrix burst source (fans out to tip synapses)
 UEPtr<NDatasetMatrix> Dataset;
 
 /// Trainable NPulseNeuron child
 UEPtr<NPulseNeuron> Neuron;
 
 /// Wall time when the current training iteration started (sec)
 double StartIterTime;
 
 /// Time of first pulse in the current burst (sec)
 double FirstImpulseTime;
 
 /// FirstImpulseTime of the previous burst
 double PrevFirstImpulseTime;
 
 /// True after at least one training iteration completed
 bool HasPrevIteration;
 
 /// Index of the latest pulse within the current burst
 int PulseIndexInIter;
 
 /// Soma channel currently used for peak measurement
 int ActiveMeasureSoma;
 
 /// Previous Dataset pulse counter (edge detect)
 int PrevPulseCounter;
 
 /// Previous generator output sample
 double PrevGenOutput;
 
 /// True while a burst/iteration is in progress
 bool IterationActive;
 
 /// Waiting for soma peak after the last pulse of the burst
 bool WaitingPeakAfterLastPulse;
 
 /// Time of the most recent pulse in the burst (sec)
 double LastPulseTime;
 
 /// Cumulative expected pulse times relative to burst start (sec)
 std::vector<double> ExpectedPulseRelTimes;
 
 /// First local max after pulse i is locked (descending flank seen)
 std::vector<bool> PeakLocked;
 
 /// Peak candidate observed for pulse i (before lock)
 std::vector<bool> PeakSeen;
 
 /// Optional input file stream (file experiments)
 ifstream Fin;
 
 /// Optional output file stream (file experiments)
 ofstream Fout;
 
 /// Buffered input matrix for file recognition
 MDMatrix<double> Inputs;
 
 /// Buffered recognition outputs
 std::vector<int> Outputs;
 
 /// File output header already written
 bool IsWritten;
 
 /// First step of file recognition pass
 bool IsFirstFileStep;
 
 /// Training iteration counter
 int CountIteration;
 
 /// Untrained structure snapshot captured
 bool HasUntrainedSnapshot;
 
 /// First tick of the current iteration
 bool IsFirstBeat;
 
 /// Nominal iteration length (sec)
 double IterLength;
 
 /// Max soma amplitude per channel this iteration
 std::vector<double> MaxIterSomaAmp;
 
 /// Time of MaxIterSomaAmp per channel
 std::vector<double> TimeOfMaxIterSomaAmp;

 /// Read-only snapshot of model / dataset state when a training burst starts.
 std::vector<double> AuditBurstStartDendritePotential;
 double AuditBurstStartSomaPotential;
 double AuditBurstStartEstDelayPerSeg;
 int AuditBurstStartDatasetSample;
 int AuditBurstStartDatasetIteration;
 double AuditBurstStartDatasetSampleTime;
 std::vector<int> AuditBurstStartDatasetNextSpikeIndex;
 std::vector<int> AuditBurstStartGeneratorPulseCounter;
 std::vector<double> AuditPeakWindowLoRel;
 std::vector<double> AuditPeakWindowHiRel;
 std::string AuditBurstStartComponentState;
 
 /// Per-dendrite sync error metric this iteration
 std::vector<double> Dissynchronization;
 
 /// Snapshot of Dissynchronization at the start of FinishTrainingIteration
 std::vector<double> PrevDissynchronization;
 
 /// Amp vs InitialSomaPotential difference per dendrite
 std::vector<double> AmpDifference;
 StructuralAmpQuantizationTracker StructuralAmpTracker;
 
 /// True if MaxIterSomaAmp[i] exceeded kMinMeasurableSomaAmp this iteration
 std::vector<bool> SomaPeakValid;
 
 /// TimeOfMax[i] - FirstImpulseTime (current burst)
 std::vector<double> PeakRel;
 
 /// TimeOfMax[i] - (FirstImpulseTime + ExpectedPulseRelTimes[i])
 std::vector<double> DelayFromPulse;
 
 /// Previous-burst PeakRel / Delay / validity (Sync reference snapshot)
 std::vector<double> PrevPeakRel;
 
 /// Previous-burst DelayFromPulse snapshot
 std::vector<double> PrevDelayFromPulse;
 
 /// Previous-burst SomaPeakValid snapshot
 std::vector<bool> PrevPeakValid;
 
 /// PrevPeak* snapshot is valid
 bool HasPrevPeakSnapshot;
 
 /// Index 0..N-2 trained this burst (round-robin in TimeLearner; reverse sequential here)
 int ActiveDendrite;
 
 /// First unsynced pulse from the end (N-1 .. 0)
 int ActivePulseIndex;
 
 /// Locked PeakRel after pulse k finished length+amp (or anchor bootstrap)
 std::vector<double> StoredPeakRel;
 
 /// Per-pulse sync done flags (Branch)
 std::vector<bool> PulseSynced;
 
 /// |dt| from last decision per dendrite (AllDendritesSynced / no-improve)
 std::vector<double> DendLastAbsDt;
 
 /// Consecutive no-improve length decisions per dendrite
 std::vector<int> NoImproveCount;
 
 /// Accepted without |dt|≤tol (amp-collapse / no-improve stop)
 std::vector<bool> DendBestEffortSynced;

 /// Consecutive parametric-mode bursts with no valid peak and no legal recovery step
 std::vector<int> InvalidPeakNoActionCount;
 
 /// Estimated cable delay per segment (sec); refined from observed |Δdt|/ΔL
 double EstDelayPerSeg;
 
 /// Last length delta applied for EstDelayPerSeg update
 int LastLengthDelta;
 
 int LastLengthDeltaDendrite;
 
 /// Snapshot of DendriteLength for ResetToUntrained
 std::vector<int> UntrainedDendriteLength;
 
 /// Snapshot of NumSynapse for ResetToUntrained
 std::vector<int> UntrainedNumSynapse;
 
 /// Snapshot of InitialSomaPotential for ResetToUntrained
 std::vector<double> UntrainedInitialSomaPotential;
 
 /// Snapshot of TipSynapseResistance for ResetToUntrained
 std::vector<double> UntrainedTipSynapseResistance;
 
 /// Last values passed to setters during XML load (hash order may precede NumInputDendrite).
 std::vector<double> LoadedInitialSomaPotential;
 
 /// TipSynapseResistance captured/reloaded from XML parameters
 std::vector<double> LoadedTipSynapseResistance;
 
 /// LoadedInitialSomaPotential is available
 bool HasLoadedInitialSomaPotential;
 
 /// LoadedTipSynapseResistance is available
 bool HasLoadedTipSynapseResistance;
 
 /// 0 optimal; 1 grow; -1 shrink
 std::vector<int> DendStatus;
 
 /// 0 optimal; 1 add synapses; -1 remove
 std::vector<int> SynapseStatus;
 
 /// Parametric: 0 ok; nonzero = apply pending R change
 std::vector<int> ResistanceStatus;
 
 /// Pending resistance delta per dendrite
 std::vector<double> ResistanceDifference;
 
 /// Previous amp error (parametric regulator)
 std::vector<double> PrevAmpError;
 
 /// Previous R ratio (parametric regulator)
 std::vector<double> PrevResistanceRatio;
 
 /// Consecutive no-improve resistance steps
 std::vector<int> NoImproveResistanceCount;

 /// Consecutive pathological amp-error samples skipped by the TipR controller
 std::vector<int> AmpDtSkipCount;
 
 /// Consecutive hits with TipR at ResistanceMax (W3 dwell escape)
 std::vector<int> RmaxDwellCount;

 /// Armed: next length +ΔL is forced from Rmax overshoot (skip TipR feedforward)
 std::vector<bool> RmaxOvershootLengthGrow;

 /// Hold-entries at Rmax+dt<0 since last forced length grow (W3c cooldown)
 std::vector<int> RmaxOvershootLengthCooldown;
 
 /// Effective gain used in last R update
 std::vector<double> EffectiveResistanceGain;
 
 static constexpr int kNormStructural = 0;
 
 static constexpr int kNormParametric = 1;
 
 static constexpr double kSynapseResistanceBioDefault = 8.6e7;
 
 static constexpr double kAttenuationGammaAuto = -1.0;
 
 static constexpr double kAttenuationGammaFallback = 0.05;
 
 static constexpr double kMinMeasurableSomaAmp = 1e-6;
 
 static constexpr double kMinSettle = 0.20;
 
 static constexpr double kDelayPerSegDefault = 0.005;
 
 static constexpr double kGapSlack = 0.05;
 
 static constexpr int kNoImproveLimit = 2;
 
 static constexpr double kResistanceAdjustGainDefault = 0.4;
 
 static constexpr double kResistanceSettleRatio = 1e-3;
 
 /// Absolute |Initial-amp| tolerance for parametric amp Done (was 5e-6; cold runs
 /// often stall ~6e-6 on one dendrite and never clear IsNeedToTrain).
 static constexpr double kAmpNormEps = 1e-5;
 
 static constexpr double kAmpOscillationBand = 0.005;
 
 /// Allow LastAbsDt up to this × SyncTolerance when TipR already @Rmin (AmpNorm b).
 static constexpr double kRminLengthTolFactor = 4.0;
 
 static constexpr double kGainOvershootFactor = 0.5;
 
 static constexpr double kGainUndershootFactor = 1.5;
 
 static constexpr double kUndershootBoostRatio = 2.0;
 
 static constexpr int kNoImproveResistanceLimit = 3;

 /// Repeated no-action invalid-peak bursts before reporting an explicit trainer refusal
 static constexpr int kInvalidPeakNoActionRefusalLimit = 3;

 /// Amp hold-entries at Rmax overshoot between forced +1 length steps (W3c).
 static constexpr int kRmaxOvershootLengthCooldown = kNoImproveResistanceLimit;

 /// W3e pre-ready TipR@Rmax undershoot: min L vs MaxL (twin of base; keep guard).
 static constexpr int kRmaxUndershootMinLengthFactorNum = 1;
 static constexpr int kRmaxUndershootMinLengthFactorDen = 2;
 
 static constexpr double kPathologicalAmpDt = 5.0;
 
 static constexpr double kMidbandRminStep = 0.15;
 
 static constexpr double kAmpCollapseRatio = 0.35;
 
 static constexpr int kMaxLengthStep = 8;
 
 static constexpr int kMaxSynapsesPerDend = 128; // experimental headroom (was 16)

 /// Mode=0: accept amp-collapse best-effort once N reaches this floor instead of
 /// waiting for kMaxSynapsesPerDend (W04 N0 spent hours climbing 8→128 at amp≈0).
 static constexpr int kEarlyAmpCollapseSynapseFloor = 8;
 
 /// Current experiment epoch counter
 int EpochCur;
 
 /// Gate for applying length changes this iteration
 bool CanChangeDendLength;
 
 /// Sum of max soma amps this iteration
 double SumMaxIterSomaAmp;
 
 /// Sum of max soma amps previous iteration
 double PrevSumMaxIterSomaAmp;
 
 /// LTZ Potential min/max during current training iteration
 double IterMinLTZPotential;
 
 /// Max LTZ potential observed this training iteration
 double IterMaxLTZPotential;
 
 /// LTZ min/max tracking enabled for this iteration
 bool IterLTZTrackingActive;
 
 /// Continuous max soma SumPotential during current iteration (parallel LTZ calibrate)
 double IterMaxSomaPotential;
 
 /// Snapshot from last iteration where AllDendritesSynced()
 double LastSyncedMinLTZ;
 
 /// LTZ max from last fully synced iteration
 double LastSyncedMaxLTZ;
 
 /// True after TipSynapseResistance was scaled by N for parallel recognition
 bool ParallelResistanceScaled;

 /// PostTune: probe patterns (target first; recognition / pack-A style)
 std::vector<std::vector<double> > PostTunePatterns;

 /// PostTune: probe metrics aligned with PostTunePatterns
 std::vector<double> PostTuneMetrics;

 /// Stage0 Train sep_* snapshot from FinalizePostTuneMid (emit-only).
 bool Stage0SepHave;
 double Stage0SepTgt;
 double Stage0SepMaxFoil;
 double Stage0SepGap;
 double Stage0SepMargin;

 /// Per-sample observed/finished/finite for free-run (R03)
 std::vector<PostTrainTune::SampleMetricState> PostTuneSampleState;

 /// Free-run invalidated by NaN/Inf or incomplete samples
 bool PostTuneRunInvalid;

 /// Terminal reason before Finalize (Timeout/SetupFailure); None if clean end
 int PostTuneRunTerminal;

 /// Training ISI saved at EnterPostTune; restored after probes
 std::vector<double> PostTuneTargetIsi;

 /// TipR snapshot at end of Normalize (KeepDone / Search fallback)
 std::vector<double> PostTuneTipSnapshot;

 /// Current synthetic pattern index
 int PostTunePatternIndex;

 /// SearchSynthetic pass counter
 int PostTuneSearchPass;

 /// SearchSynthetic current tip index
 int PostTuneSearchTip;

 /// SearchSynthetic multiplier index (0=0.5, 1=1.0, 2=2.0)
 int PostTuneSearchMult;

 /// Best gap seen during SearchSynthetic
 double PostTuneBestGap;

 /// SearchSynthetic ended with BestGap<=0 → TipR restored from snapshot
 bool PostTuneSearchReverted;

 /// TipR for best gap
 std::vector<double> PostTuneBestTips;

 /// TipR under evaluation during SearchSynthetic
 std::vector<double> PostTuneTrialTips;

 /// PostTune mid: free-run Dataset samples (Test-parity) instead of Training FSM
 bool PostTuneFreeRunActive;

 /// Inference-time mid (Need=0 / Test): pending free-run after TipR-only Train
 bool PostTuneInferenceMidPending;

 /// Inference mid already applied this session
 bool PostTuneInferenceMidDone;

 /// Live soma peak for the current free-run sample
 double PostTuneLiveSomaMax;

 /// Dataset.Iteration last seen during free-run mid probes
 int PostTuneLastDatasetIter;

 /// Sim-time when free-run mid probes started (failsafe budget)
 double PostTuneFreeRunStartTime;

 /// Dataset Matrix snapshot for inference mid restore
 MDMatrix<double> PostTuneSavedMatrix;
 MDMatrix<int> PostTuneSavedClasses;
 bool PostTuneHaveSavedMatrix;
 
 static constexpr int kCalibrateGapFraction = 0;
 
 static constexpr int kCalibratePeakFraction = 1;

public: // Methods
 // --------------------------
 // Constructors and destructors
 // --------------------------
 
 NNeuronTimeLearnerBranch(void);
 
 virtual ~NNeuronTimeLearnerBranch(void);
 virtual bool Build(void) override;
 virtual void Init(void) override;
 virtual void UnInit(void) override;

 /// Explicit native probe ownership; released by native learner Reset/Default.
 /// Completion is an observation status, never proof that training converged.
 void QueueNativeProbe(TimeLearner::NativeProbeRequest request) {
  if(NativeRecognition)throw std::logic_error("recognition_requires_frozen_evaluation_runner");
  if(NativeTrainingOwned && (NativeTrainingControl.State()==TimeLearner::NativeTrainingState::CapturingReferences ||
      NativeTrainingControl.State()==TimeLearner::NativeTrainingState::Searching))
   throw std::logic_error("native_training_owns_probe_runner");
  if(!IsReady() || !IsInit())throw std::logic_error("native_probe_requires_initialized_ready_learner");
  if(!NativeEditFailure.empty())throw std::logic_error("native_model_requires_repair_after_failed_edit");
  NativeProbeControl.Queue(std::move(request));
 }
 // Cancel a probe without resetting the learner, its references or its target.
 // The executor restores transient routing/presentation at its native boundary.
 void CancelNativeProbe(const std::string& reason) {
  if(reason.empty())throw std::invalid_argument("missing_native_probe_cancellation_reason");
  if(NativeRecognition)throw std::logic_error("recognition_requires_frozen_evaluation_runner");
  if(NativeTrainingOwned && (NativeTrainingControl.State()==TimeLearner::NativeTrainingState::CapturingReferences ||
      NativeTrainingControl.State()==TimeLearner::NativeTrainingState::Searching))
   throw std::logic_error("native_training_owns_probe_runner");
  NativeProbeControl.Cancel(reason);
 }
 bool NativeProbeOwnsControl() const { return NativeProbeControl.OwnsControl(); }
 bool IsNativeProbeAtEditBoundary() const {
  return NativeProbeControl.Status()==TimeLearner::NativeProbeStatus::Idle || NativeProbeControl.AtEditBoundary();
 }
 TimeLearner::NativeProbeStatus NativeProbeState() const { return NativeProbeControl.Status(); }
 std::optional<TimeLearner::NativeProbeResult> TakeNativeProbeResult() {
  if(NativeTrainingOwned && (NativeTrainingControl.State()==TimeLearner::NativeTrainingState::CapturingReferences ||
      NativeTrainingControl.State()==TimeLearner::NativeTrainingState::Searching))
   throw std::logic_error("native_training_owns_probe_result");
  return NativeProbeControl.TakeResult();
 }
 std::vector<TimeLearner::InputParameters> ReadNativeParameters();
 // Complete native C0/scales bridge; no implicit baseline capture or C search.
 std::optional<TimeLearner::TrainingCapacitance> ReadNativeTrainingCapacitance();
 std::optional<TimeLearner::TrainingCapacitanceWitness> ReadNativeTrainingCapacitanceWitness();
 QJsonObject BindNativeTrainingCapacitance(double maximumRelativeChange);
 TimeLearner::NativeEditResult ApplyNativeTrainingParameters(
     const std::vector<TimeLearner::InputParameters>& requested,
     const std::optional<TimeLearner::TrainingCapacitance>& capacitance);

 TimeLearner::ResistanceDomainAssessment AssessNativeTrainingResistanceDomain(
     const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex,
     const std::optional<TimeLearner::TrainingCapacitance>& capacitance);

 TimeLearner::NativeEditResult ApplyNativeParameters(const std::vector<TimeLearner::InputParameters>& requested);
 TimeLearner::NativeEditResult ApplyNativeParameters(const std::vector<TimeLearner::InputParameters>& requested,
     const TimeLearner::NativeCapacitanceCorrection& capacitance);
 TimeLearner::ResistanceDomainAssessment AssessNativeResistanceDomain(
     const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex,
     const TimeLearner::NativeCapacitanceCorrection& capacitance);
 QJsonObject CaptureNativeCapacitanceBaseline();
 QJsonObject CaptureBoundNativeCapacitanceBaseline();
 void ValidateAppliedNativeCapacitanceState(const QJsonObject& state);
 TimeLearner::NativeCapacitanceEditResult ApplyNativeCapacitanceScale(const QJsonObject& baseline,
     const std::map<std::string,double>& membraneScales,double maximumRelativeChange);
 TimeLearner::ResistanceDomainAssessment AssessNativeResistanceDomain(const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex);
 const std::string& NativeModelEditFailure() const { return NativeEditFailure; }
 void BeginNativeTraining(TimeLearner::NativeTrainingPlan plan,bool recaptureReferences=false);
 const TimeLearner::NativeTrainingService& NativeTrainingController() const { return NativeTrainingControl; }
 /// Immutable declaration of this live attempt; absent after import/reset/retarget.
 QJsonObject NativeTrainingRequest() const {return NativeTrainingRequestIntent.Read();}
 // Explicit cold construction may replace factory-owned children after preview;
 // adoption is read-only and never infers whether a supplied graph was trained.
 TimeLearner::NativeModelBuildResult ConstructNativeModel(TimeLearner::NativeModelSpec specification);
 TimeLearner::NativeModelBuildResult AdoptNativeModel(TimeLearner::NativeModelSpec specification);
 // Fresh owner only. Complete prepared children; no controller history,
 // certificate or transparent dynamic checkpoint is imported.
 TimeLearner::NativeModelBuildResult InstallNativePreparedModel(TimeLearner::NativeModelSpec specification,
     RDK::UEPtr<NPulseNeuron> neuron,RDK::UEPtr<NDatasetMatrix> dataset,
     const std::vector<TimeLearner::InputParameters>& parameters);
 QJsonObject ExportNativeLearnedState(const std::string& implementationId);
 TimeLearner::NativeTrainingExport ExportNativeLearnedBoundary(const std::string& implementationId);
 TimeLearner::NativeTrainingExport ExportNativeLearnedBoundary(const std::string& implementationId,const TimeLearner::NativeCapacitanceCorrection& capacitance);
 TimeLearner::NativeTrainingExport ExportNativeLearnedBoundary(const std::string& implementationId,const TimeLearner::NativeLearnedStateSink& onStateReady);
 TimeLearner::NativeTrainingExport ExportNativeLearnedBoundary(const std::string& implementationId,const TimeLearner::NativeCapacitanceCorrection& capacitance,const TimeLearner::NativeLearnedStateSink& onStateReady);
 QJsonObject ExportNativeLearnedState(const std::string& implementationId,const TimeLearner::NativeCapacitanceCorrection& capacitance);
 QJsonObject OwnedNativeCapacitanceState() const {return NativeLearnedCapacitanceState;}
 // Compatibility alias: ownership now also starts at a successful bound edit.
 QJsonObject ImportedNativeCapacitanceState() const {return OwnedNativeCapacitanceState();}
 TimeLearner::NativeModelBuildResult ImportNativeLearnedState(const QJsonObject& package,const std::string& implementationId);
 // Frozen recognition has no installed training certificate; import is explicit.
 bool HasNativeRecognitionState() const {return bool(NativeRecognition);}
 bool IsNativeRecognitionTrialIdle() const;
 std::weak_ptr<const void> ObserveNativeRecognitionContext() const;
 bool HasNativeRecognitionTrialIdentity(const std::string& runId,const std::string& trialId) const;
 void QueueNativeRecognitionTrial(TimeLearner::NativeRecognitionTrialRequest request);
 std::optional<TimeLearner::NativeRecognitionTrialObservation> TakeNativeRecognitionTrialResult();
 void CancelNativeRecognitionTrial(const std::string& reason);
 QJsonObject ExportNativeRecognitionState(const std::string& implementationId);
 TimeLearner::NativeModelBuildResult ImportNativeRecognitionState(const QJsonObject& package,const std::string& implementationId,TimeLearner::NativeRecognitionProofResolver* resolver=nullptr);
 TimeLearner::NativeModelBuildResult ImportNativeDiagnosticRecognitionState(const QJsonObject& package,const std::string& implementationId);
 // Complete physical recognition DATA, frozen without restoring training/calibration proof.
 TimeLearner::NativeModelBuildResult ImportNativePhysicalModelData(const QJsonObject& package,const std::string& implementationId);
 QJsonObject ExportNativePhysicalModelData(const std::string& implementationId);
 bool HasNativePhysicalModelData() const;
 // Explicit active-request import; ordinary frozen import keeps its old policy.
 TimeLearner::NativeModelBuildResult ImportNativeFinalizationState(const QJsonObject& package,const std::string& implementationId,
     const TimeLearner::NativeFinalizationBoundary& boundary,TimeLearner::NativeRecognitionProofResolver* resolver=nullptr);
 TimeLearner::NativeModelBuildResult ReplaceNativeRecognitionState(const QJsonObject& package,const std::string& implementationId,TimeLearner::NativeRecognitionProofResolver* resolver=nullptr);
 QJsonObject NativeFinalizationIntent() const;
 void BeginNativePostTunePhase(const TimeLearner::NativePostTuneTransactionSpec& specification,const std::string& implementationId);
 bool NativePostTunePhaseDone() const;
 QJsonObject NativePostTunePhaseReport() const;
 QJsonObject NativePostTunePhaseExecution() const;
 void CancelNativePostTunePhase(const std::string& reason);
 // Explicit live Train declaration; compatibility configs without it retain their old guards.
 void ConfigureNativeFinalization(const TimeLearner::NativeLiveFinalizationSpec& specification);
 bool HasNativeFinalizationPlan() const;
 void ValidateNativeFinalizationPlan() const;
 bool NativeLiveFinalizationDone() const;
 void CancelNativeLiveFinalization(const std::string& reason);
 QJsonObject NativeLiveFinalizationReport() const;
 QJsonObject NativeLiveTrainingSummary() const;

 
 // --------------------------
 // Parameter setters
 // --------------------------
 
 /// Set StructureBuildMode (0=no rebuild, 1=BuildStructure in ABuild)
 bool SetControllerVersion(const int &value);
 bool SetControllerConfiguration(const std::string &value);
 void SetConfiguredNativeEvidenceSinks(TimeLearner::ConfiguredNativeEvidenceSinks sinks);
 bool SetStructureBuildMode(const int &value);
 
 /// Set DatasetMatrix / generator class name
 bool SetPulseGeneratorClassName(const std::string &value);
 
 /// Set neuron class name
 bool SetNeuronClassName(const std::string &value);
 
 /// Set synapse class name (reserved)
 bool SetSynapseClassName(const std::string &value);
 
 /// Set calculate mode: 0=auto clear IsNeedToTrain after learning; 1=external control
 bool SetCalculateMode(const int &value);
 
 /// Raise/clear training flag; applies Training/Fixed LTZ threshold
 bool SetIsNeedToTrain(const bool &value);
 
 /// Set DatasetMatrix.Delay (pause between bursts, sec)
 bool SetDelay(const double &value);
 
 /// Compatibility setter (not used as iteration length)
 bool SetSpikesFrequency(const double &value);
 
 /// Set dendrite/pulse count and resize dependent vectors
 bool SetNumInputDendrite(const int &value);
 
 /// Set max cable length (segments)
 bool SetMaxDendriteLength(const int &value);
 
 /// Set ISI / training pattern and sync DatasetMatrix.MatrixData
 bool SetInputPattern(const MDMatrix<double> &value);
 
 /// Set reserved additional pattern for experiments
 bool SetAdditionalInputPattern(const MDMatrix<double> &value);
 
 /// Set previous InputPattern snapshot
 bool SetPrevInputPattern(const MDMatrix<double> &value);
 
 /// Set active LTZone threshold on the neuron
 bool SetLTZThreshold(const double &value);
 
 /// Set LTZ threshold used while training
 bool SetTrainingLTZThreshold(const double &value);
 
 /// Set post-training / fixed LTZ threshold
 bool SetFixedLTZThreshold(const double &value);
 
 /// Prefer FixedLTZThreshold over TrainingLTZThreshold
 bool SetUseFixedLTZThreshold(const bool &value);
 
 /// Auto-calibrate FixedLTZ after EndOfLearning
 bool SetAutoCalibrateFixedLTZThreshold(const bool &value);
 
 /// Calibration mode: 0=gap_fraction, 1=peak_fraction
 bool SetCalibrateLTZThresholdMode(const int &value);
 
 /// Fraction for LTZ calibration
 bool SetCalibrateLTZThresholdFraction(const double &value);
 
 /// Lower clamp for calibrated FixedLTZ
 bool SetCalibrateLTZThresholdMin(const double &value);
 
 /// Upper clamp for calibrated FixedLTZ
 bool SetCalibrateLTZThresholdMax(const double &value);
 
 /// Resistance for extra excitatory synapses (structural mode, k>=2)
 bool SetSynapseResistanceStep(const double &value);
 
 /// 0=structural (grow NumSynapse); 1=parametric (tune tip R)
 bool SetNormalizationMode(const int &value);
 
 /// Reference tip resistance at L==1
 bool SetSynapseResistanceBase(const double &value);
 
 /// Lower bound for tip Resistance (parametric)
 /// Ratio Rs/Rm used to derive the observable ResistanceMax state
 bool SetMaxSynapseToMembraneResistanceRatio(const double &value);

 
  /// Cable attenuation gamma; <=0 = auto-estimate
 bool SetAttenuationGamma(const double &value);
 
 /// P-regulator gain for parametric R step
 bool SetResistanceAdjustGain(const double &value);
 
 /// Set tip ExcSynapse1 resistance vector (parametric)
 bool SetTipSynapseResistance(const std::vector<double> &value);
 
 /// Enable/disable experiment path in ACalculate
 bool SetExperimentMode(const bool &value);
 
 /// Branch: also drive InhSynapse1 on segment L[k]+1
 bool SetEnableNextSegmentInhibition(const bool &value);
 
 /// Set dendrite lengths / pulse attach segments; may rebuild cable
 bool SetDendriteLength(const std::vector<int> &value);
 
 /// Set reference soma amplitude at L==1 per channel
 bool SetInitialSomaPotential(const std::vector<double> &value);
 
 /// Set excitatory synapse counts on distal segments
 bool SetNumSynapse(const std::vector<int> &value);
 
 /// Min gap after previous first impulse before next burst (sec)
 bool SetIterationGap(const double &value);
 
 /// |dt| below this => dendrite synchronized (sec)
 bool SetSyncTolerance(const double &value);
 
 /// Half-width of soma peak search window (sec)
 bool SetPeakMeasureMargin(const double &value);
 
 /// Floor for DelayUseOf agree margin (sec)
 bool SetDelayAgreeMarginMin(const double &value);

 /// Finite seed; nonpositive values retain the default-delay fallback.
 bool SetInitEstDelayPerSeg(const double &value);
 
 /// One-shot request to reset to untrained structure/state
 bool SetResetToUntrainedState(const bool &value);
 
 /// Set experiment number (1=PatternRecognition, 2=LearningSecondPattern)
 bool SetExperimentNum(const int &value);
 
 /// Enable DEBUG logging; value stored in property
 bool SetEnableDebug(const bool &value);
 
 // --------------------------
 // System methods
 // --------------------------
 
 /// Allocate a clean copy of this class
 virtual NNeuronTimeLearnerBranch* New(void);
 
 /// Factory for UComponent registration
 static UComponent* NewStatic(void);

protected:
 TimeLearner::NativeModelBuildResult ImportNativeRecognitionStateWithBoundary(const QJsonObject& package,const std::string& implementationId,
     const QJsonObject& boundary,bool diagnostic=false,bool physicalData=false,TimeLearner::NativeRecognitionProofResolver* resolver=nullptr);
 TimeLearner::NativeEditResult ApplyNativeParametersWithCapacitance(
     const std::vector<TimeLearner::InputParameters>& requested,const TimeLearner::NativeCapacitanceCorrection* capacitance);
 TimeLearner::ResistanceDomainAssessment AssessNativeResistanceDomainWithCapacitance(
     const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex,
     const TimeLearner::NativeCapacitanceCorrection* capacitance,bool recordTrainingCapacitance=false);
 TimeLearner::NativeProbeExecutor NativeProbeControl;
 TimeLearner::NativeTrainingService NativeTrainingControl;
 TimeLearner::NativeTrainingIntent NativeTrainingRequestIntent;
 std::optional<TimeLearner::NativeModelSpec> NativeModelDeclaration;
 QJsonObject NativeLearnedCapacitanceState;
 QJsonObject ExportNativeLearnedStateWithCapacitance(const std::string& implementationId,
     const TimeLearner::NativeCapacitanceCorrection* capacitance,QJsonObject* trainingSummary=nullptr,const TimeLearner::NativeLearnedStateSink& onStateReady={});
 std::optional<TimeLearner::ConfiguredNativeTraining> NativeConfiguredPlan;
 TimeLearner::ConfiguredNativeEvidenceSinks NativeConfiguredSinks;
 std::string NativeConfiguredText;
 void ValidateNativeModelDeclaration();
 bool NativeTrainingOwned=false;
 std::unique_ptr<TimeLearner::NativeRecognitionHold> NativeRecognition;
 std::shared_ptr<TimeLearner::NativeOwnedPostTunePhase> NativePostTunePhase;
 unsigned NativePostTunePhaseDepth=0;
 std::shared_ptr<TimeLearner::NativeLiveFinalization> NativeLiveFinalization;
 unsigned NativeLiveFinalizationDepth=0;
 void InterruptNativePostTunePhase(const std::string& reason);
 void FinishNativePostTunePhase();

 unsigned NativeTrainingEditDepth=0;
 std::string NativeEditFailure;
 unsigned NativeLifecycleDepth=0;
 TimeLearner::NativeProbeBindings NativeProbeModelBindings();
 virtual bool ABeforeDefault(void) override;
 virtual bool ABeforeReset(void) override;
 virtual bool AAfterReset(void) override;
 // --------------------------
 // Component management
 // --------------------------
 
 /// Post-actions when a child component was added
 virtual bool AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer = 0);
 
 /// Pre-actions when a child component is removed
 virtual bool ADelComponent(UEPtr<UContainer> comp);
 
 // --------------------------
 // Calculation / training
 // --------------------------
 
  /// Build Dataset + Neuron topology and tip links
  bool BuildStructure();

  /// Parametric-only Rm-derived resistance bounds helper
  bool UpdateResistanceBoundsFromMembranes(void);
  double GetTargetMembraneResistance(int pulse_index0) const;
  bool CheckResistanceLimitFailure(void);
 
 /// Resolve actual named legacy graph roles after Load/Copy.
 void BindLegacyGraphRoles();

 /// Hook before Build
 virtual bool ABeforeBuild(void);
 
 /// Restore defaults and clear training state
 virtual bool ADefault(void);
 
 /// Build after parameters; may call BuildStructure
 virtual bool ABuild(void);

 /// Block child neuron/dataset calculation when integration preflight rejects the model.
 virtual bool ABeforeCalculate(void);
 
 /// Sources (generators) before Neuron — Dataset calc contract
 void UpdateComputationOrder(void) override;
 
 /// Reset runtime counters / iteration state
 virtual bool AReset(void);
 
 /// Compare two patterns within tolerance e
 bool CompareInputPatterns(MDMatrix<double> prev_input_pattern, MDMatrix<double> input_pattern, double e);
 
 /// Clear learned pattern / length / synapse info
 bool ZeroingTrainingPattern(void);
 
 /// Restore Untrained* snapshots onto live structure
 bool ResetToUntrained(void);
 
 /// Apply DendStatus length change for dendrite/pulse num
 bool ChangeDendriteLength(int num);
 
 /// Grow/shrink pending length (typically one active); synapses applied separately in Finish
 bool ApplyPendingDendriteLengthChanges(void);
 
 /// Apply SynapseStatus count change for dendrite/pulse num
 bool ChangeSynapseNumber(int num);
 
 /// Sample soma max amp/time for the current tick
 bool MeasureMaxPotentialAndTime(void);
 
 /// Decide grow/shrink for dendrite/pulse num
 bool ChangeDendriteStatus(int num);
 
 /// Decide add/remove synapses for dendrite/pulse num
 bool ChangeSynapseStatus(int num);
 
 /// True when NormalizationMode == parametric
 bool IsParametricNormalization(void) const;
 
 /// Clamp R into the input-specific resistance interval.
 double ClampResistance(int pulse_index0, double r) const;

 /// Per-input bounds; scalar properties below are summary diagnostics only.
 double GetResistanceMinForInput(int pulse_index0) const;
 double GetResistanceMaxForInput(int pulse_index0) const;

 /// Clamp R into the common interval summary (legacy callers only).
 double ClampResistance(double r) const;
 
 /// Tip ExcSynapse1 for dendrite/pulse index (0-based)
 NPulseSynapseCommon* GetTipSynapse(int dendrite_index0) const;
 
 /// Branch: attach segment index for pulse k on Dendrite1
 int PulseAttachPos(int pulse_k) const;
 
 /// Branch: ExcSynapse index on the attach membrane
 int SynapseIndexOnMembrane(int pulse_k) const;
 /// Number of physical ExcSynapses required at an attach segment.
 int ExcSynapseCountAtSegment(int segment_index1) const;
 
 /// Branch: max cable length from DendriteLength
 int ChainLengthMax(void) const;
 
 /// Branch: membrane at pulse-k attach position
 NPulseMembrane* GetInputMembraneForPulse(int pulse_k) const;
 
 /// Branch: mute generator links for sequential sync
 void ApplyPulseGeneratorMute(void);
 
 /// Remove Generator1.Output links to every branch excitatory synapse (keeps StimulusInputs tap).
 void DisconnectGeneratorFromBranchExcSynapses(void);
 
 /// Branch: detach ExcSynapse at segment
 void DetachBranchExcSynapseAtSegment(int segment_index1);
 
 /// Branch: detach InhSynapse at segment
 void DetachBranchInhSynapseAtSegment(int segment_index1);
 
 /// Branch: InhSynapse on L[k]+1 for pulse k
 NPulseSynapseCommon* GetNextSegInhSynapse(int dendrite_index0) const;
 
 /// Branch: ensure InhSynapse exists on segment
 bool EnsureNextSegInhSynapseOnSegment(int segment_index1);
 
 /// Branch: link next-seg Inh to Dataset
 bool RelinkNextSegInhToDataset(int dendrite_index0, bool wire_now);

 /// SegEI: Inh @ PulseAttachPos+d linked to Dataset.
 bool EnsureSegExcInhOnPulse(int dendrite_index0, bool wire_now);

 /// Wire SegEI then NextSeg (skip NextSeg if SegEI && d==1).
 void WireAllInhForPulse(int dendrite_index0, bool wire_now);
 
 /// Branch: ensure next-seg Inh for all tips
 void EnsureNextSegInhSynapsesForAllTips(void);
 
 /// Branch: rebuild generator→synapse mute/live links
 void RebuildGeneratorSynapseLinks(bool all_on, int active_pulse);
 
 /// Branch: count Generator→ExcSynapse links
 int CountGeneratorToBranchExcSynapseLinks(void) const;
 
 /// Branch: count Generator→InhSynapse links
 int CountGeneratorToBranchInhSynapseLinks(void) const;
 
 /// Branch: count generator tip links
 int CountGeneratorTipLinks(void) const;
 
 /// Branch: keep attach segments monotonic after change
 void EnforceSegmentMonotonicity(int changed_pulse);
 
 /// Branch: mean StoredPeakRel after given pulse
 double MeanStoredPeakRel(int after_pulse_exclusive) const;
 
 /// Branch: pulse finished length+amp training
 bool PulseLengthAndAmpDone(int pulse_k) const;
 
 /// Write tip Resistance onto the membrane component
 bool SetTipSynapseResistanceOnComponent(int dendrite_index0, double r);
 
 /// Decide pending parametric R change
 bool ChangeSynapseResistanceStatus(int num);
 
 /// Apply pending ResistanceStatus change
 bool ApplySynapseResistanceChange(int num);
 
 /// Model tip R from cable length / attenuation
 double ComputeModelTipResistance(int dendrite_index0) const;
 
 /// Damped P-step tip R from amp error
 double ComputeDampedTipResistance(int dendrite_index0, double r_old,
  double amp, double initial, double amplitude_error, double &effective_gain_out) const;
  
 /// Commit computed tip R and update gain traces
 void ApplyComputedResistance(int num, double r_old, double r_new, double effective_gain);
 
 /// Scale tip R on length grow by exp(-gamma*deltaL)
 void FeedforwardResistanceOnLengthGrow(int dendrite_index0, int deltaL);
 double EffectiveAttenuationGamma(int dendrite_index0) const;
 
 /// Force NumSynapse=1 in parametric mode
 void EnforceParametricSynapseCount(void);
 
 /// Reload InitialSomaPotential / TipR from XML when degenerate
 void ApplyLoadedAnchorProperties(void);
 
 /// True when every dendrite length is <= 1 (cold / untrained topology).
 bool StructureLooksUntrained(const std::vector<int> &lengths) const;
 
 /// Push TrainingLTZ or FixedLTZ onto LTZThreshold + neuron LTZone.
 void ApplyActiveLtzThreshold(void);
 
 /// Read current LTZone membrane potential
 double ReadLTZonePotential(void) const;
 
 /// Track IterMin/Max LTZ for this iteration
 void UpdateIterLTZPotential(void);
 
 /// Track IterMaxSomaPotential (Branch parallel calibrate)
 void UpdateIterSomaPeak(void);
 
 /// Set FixedLTZ from last synced LTZ min/max
 void CalibrateFixedLTZThresholdFromTraining(void);
 
 /// Mute-trained tip R assumes one active synapse; recognition fires all N on one
 /// cable → R *= N*(Initial/I_ref) for amp-eq (esp. untuned proximal tip).
 void ScaleTipResistancesForParallelActivation(void);
 
 /// After parallel R scale + all tips live: measure unconstrained peak and set FixedLTZ.
 void CalibrateFixedLTZThresholdFromParallelPeak(void);
 
 /// Branch: finish after parallel LTZ calibrate
 void FinalizeAfterParallelCalibration(void);
 
 /// Branch: true during parallel recognition calibrate
 bool IsParallelCalibrationPhase(void) const;

 /// Enter PostTune after EndOfLearning gates (Need stays true)
 void EnterPostTunePhase(void);

 /// Rebuild single-cable neuron (SB=2) so mid probes match Test gate landscape
 bool RebuildCableForPostTuneProbes(void);

 /// Apply TipR mode + Exc sync; snapshot for KeepDone
 void ApplyPostTrainTipMode(bool use_snapshot_only);

 /// Stack PostTunePatterns into Dataset and measure like Test silent mid
 bool SetupPostTuneFreeRunProbes(void);

 /// Per-tick free-run peak tracker; finalizes when Dataset playback ends
 void UpdatePostTuneFreeRunPeak(void);

 /// Push PostTunePatterns[index] into InputPattern + Dataset
 bool PushPostTunePattern(int index);

 /// Handle FinishTrainingIteration while TrainingPhase==PostTune
 void HandlePostTuneFinishIteration(void);

 /// Write FixedLTZ from probe metrics and clear Need → Done
 void FinalizePostTuneMid(void);

 /// Need=0 / Test: if FixedLTZ still silent and TipR posttuned, run free-run mid
 bool MaybeStartInferenceMidProbes(void);

 /// Probe metric for mid: LTZ peak or soma peak
 double ReadPostTuneProbeMetric(void) const;
 double ReadPostTuneLiveMetric(void) const;
 
 /// Publish AmpDt / TipR / length traces for watchers
 void UpdateNormTraces(void);

 /// Append a compact read-only per-burst diagnostic record when either
 /// EnableDebug or EnableTrainingAudit is set.
 void AppendTrainingIterationAudit(const std::vector<int> &lengths_before,
                                   const char *kind = "iteration");

 /// Stage0 rollup scalars for matrix / summarize_run (also on kind=done).
 void AppendStage0ScalarFields(std::ostringstream &record) const;

 /// Terminal audit after Need=0 (iteration rows may predate EOL gates).
 void AppendTrainingDoneAudit(void);
 void AppendTrainingDynamicsSample(double now, int new_pulses);
 std::string BuildAuditComponentStateSnapshot(void) const;
 
 /// Recognition pass over patterns from input file
 bool PatternRecognition(void);
 
 /// Experiment: learn additional pattern
 bool LearningAdditionalPattern_1_4(MDMatrix<double> second_pattern);
 
 /// Experiment: incremental learning path
 bool IncrementalLearning(MDMatrix<double> InitialPattern, MDMatrix<double> second_pattern);
 
 /// Dispatch experiment by ExperimentNum
 bool Experiment(void);
 
 /// Finalize training (clear flag, calibrate LTZ)
 bool EndOfLearning(void);
 
 /// One training step: detect pulses, measure, sync/norm
 bool Training(void);
 
 /// Main calculate tick for the learner
 virtual bool ACalculate(void);
 
 /// Path to dataset generator feature_index (0-based) under this net
 static std::string DatasetGeneratorPath(int feature_index = 0);
 
 /// Resolve DatasetMatrix child generator
 NPulseGeneratorTransit* GetDatasetGenerator(void);
 
 /// Link one tip synapse Input to Dataset generator Output
 bool LinkSynapseToDataset(NPulseSynapseCommon *synapse);
 
 /// Relink all tip synapses on dendrite/pulse to Dataset
 bool RelinkDendriteSynapsesToDataset(int dendrite_index0);
 
 /// Align Dataset MaxSpikes / dims with NumInputDendrite
 void SyncDatasetDimsFromDendrites(void);
 
 /// Push InputPattern (or override) into DatasetMatrix
 bool SyncInputPatternToDataset(const MDMatrix<double> *pattern_override = 0);
 
 /// Edge-detect a new Dataset pulse
 bool DetectNewImpulse(void);
 
 /// How many new pulses since last check
 int DetectNewImpulseCount(void);
 
 /// Start a training burst/iteration at time now
 void BeginTrainingIteration(double now);
 
 /// Close iteration: decide length/synapse/R updates
 void FinishTrainingIteration(void);
 
 /// True when every dendrite/pulse meets sync criteria
 bool AllDendritesSynced(void) const;
 
 /// True when amp normalization finished for all tips
 bool AllSynapsesNormalized(void) const;
 
 /// Duration of the ISI pattern (sec)
 double PatternSpanSec() const;
 
 /// Extra settle time after last pulse (sec)
 double SettleMarginSec() const;
 
 /// Effective IterationGap including slack (sec)
 double EffectiveIterationGapSec() const;
 
 /// Effective Dataset delay used between bursts (sec)
 double EffectiveDatasetDelaySec() const;
 // Rdk calls SetDelay before it stores the candidate in the property.
 double EffectiveDatasetDelaySec(double requestedDelay) const;
 
 /// Resize PeakRel / Delay / status vectors to n
 void ResizeSyncVectors(int n);
 
 /// Compute PeakRel and DelayFromPulse from measurements
 void ComputePeakRelAndDelay(void);
 
 /// Choose ActiveDendrite / ActivePulseIndex for this burst
 int SelectActiveDendrite() const;
 /// Structural edits change the shared soma response. When edited_pulse is the
 /// active non-anchor pulse, reopen sync only for indices <= edited_pulse so the
 /// reverse-train cursor stays on that pulse; pass -1 for a full reopen including
 /// the reference anchor (tests / unknown edit).
 void InvalidatePulseSyncAfterStructuralChange(int edited_pulse = -1);
 
 /// Save current PeakRel/Delay as Prev* snapshot
 void CommitPrevPeakSnapshot(void);
 
 /// Refresh DendLastAbsDt from prev-burst anchor
 void RefreshDendLastAbsDtFromPrevAnchor(void);
 /// SyncCapacitanceTrim helpers
 bool ApplyDendriteCapacitances(void);
 double ClassCapacitance(void) const;
 bool TrimSyncCapacitanceForPulse(int k, const std::vector<int> &lengths_before, bool norm_changed);
 std::string DendriteCapacitanceAuditString(void) const;
 std::vector<int> CapTrimSteps;
 std::vector<double> CapTrimDelayShift;
 bool CapApplyPending;
 
 /// Cable-model delay for dendrite/pulse num (sec)
 double DelayLenOf(int num) const;
 
 /// Prefer DelayFromPulse when it agrees with cable model; else delay_len.
 double DelayUseOf(int num, double expected_k, double delay_meas) const;
};

}

#endif // NNEURONTIMELEARNERBRANCH_H
