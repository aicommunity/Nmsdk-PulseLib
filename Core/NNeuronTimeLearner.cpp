#include "TimeLearner/NativeLiveFinalization.h"
#include <QJsonDocument>
#include "TimeLearner/LegacyReadout.h"
#include "TimeLearner/NativeLearnedOwner.h"
#include "TimeLearner/NativeRecognitionOwner.h"
#include "TimeLearner/NativeOwnedPostTunePhaseImpl.h"
#include "TimeLearner/ConfiguredNativeOwner.h"
#include "TimeLearner/NativeTrainingCapacitance.h"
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

#ifndef NNEURONTIMELEARNER_CPP
#define NNEURONTIMELEARNER_CPP

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include "NNeuronTimeLearner.h"
#include "TimeLearner/NativeLearnedState.h"
#include "TimeLearner/NativePhysicalModelData.h"
#include "TimeLearner/ConfiguredNativeTraining.h"
#include "NNeuronTimeLearnerAmpReference.h"
#include "NNeuronTimeLearnerScopedDefaults.h"
#include "NNeuronPostTrainTune.h"
#include "NNeuronTimeLearnerResistanceBounds.h"
#include "TimeLearner/LegacyController.h"
#include "TimeLearner/NativeTrainingBindings.h"
#include "TimeLearner/NativeLearnerLifecycle.h"
#include "TimeLearner/NativeRecognitionControl.h"
#include "TimeLearner/NativeModelOwner.h"
#include "TimeLearner/NativeCapacitanceOwner.h"
#include "NPatternResponseAnalyzer.h"
#include "NPulseChannel.h"
#include "../../Nmsdk-PulseLib/Deploy/Include/Lib.h"
#include "../../Nmsdk-PulseLib/Core/NPulseLTZoneCommon.h"
#include "../../Rdk/Deploy/Include/rdk_cpp_init.h"


namespace NMSDK {

namespace {
double ClampNegativeDelayRoundoff(const double delay,
                                  const double peak_time,
                                  const double pulse_time)
{
 if(!std::isfinite(delay) || !std::isfinite(peak_time) || !std::isfinite(pulse_time))
  return delay;

 // Peak and pulse are absolute model times. Subtracting nearly equal values
 // can produce a tiny negative delay when the peak is exactly at the pulse.
 // Bound the correction by a few ULPs at this time scale so real early peaks
 // remain negative and continue through the existing invalid-delay path.
 const double time_scale = std::max(1.0, std::max(fabs(peak_time), fabs(pulse_time)));
 const double roundoff = 4.0 * std::numeric_limits<double>::epsilon() * time_scale;
 return (delay < 0.0 && delay >= -roundoff) ? 0.0 : delay;
}

std::string MakeLearnerSomaName(const int index1)
{
 return std::string("Soma") + sntoa(index1);
}

std::string MakeLearnerDendriteName(const int dendrite_index1, const int segment_index1)
{
 return std::string("Dendrite") + sntoa(dendrite_index1) + std::string("_") + sntoa(segment_index1);
}

std::string MakeLearnerExcSynapsePath(const int dendrite_index1, const int segment_index1, const int synapse_index1)
{
 return MakeLearnerDendriteName(dendrite_index1, segment_index1) + std::string(".ExcSynapse") + sntoa(synapse_index1);
}

std::string MakeLearnerInhSynapsePath(const int dendrite_index1, const int segment_index1, const int synapse_index1)
{
 return MakeLearnerDendriteName(dendrite_index1, segment_index1) + std::string(".InhSynapse") + sntoa(synapse_index1);
}

const int kPhaseSync = 0;
const int kPhaseNormalize = 1;
const int kPhaseDone = 2;
const int kPhasePostTune = 3;
const int kPhaseFailed = 4;
const int kFailureNone = 0;
const int kFailureResistanceMax = 1;
const int kFailureNoLinearStability = 2;
const int kFailureNoMonotoneResistanceFloor = 3;
const int kFailureInvalidIntegrationParameters = 4;

bool IsIntegrationPreflightFailure(const int reason)
{
 return reason == kFailureNoLinearStability
  || reason == kFailureNoMonotoneResistanceFloor
  || reason == kFailureInvalidIntegrationParameters;
}
}

/// Storage path of the DatasetMatrix generator
std::string NNeuronTimeLearner::DatasetGeneratorPath(void)
{
 return std::string("DatasetMatrix.Generator1");
}

/// Duration of the ISI pattern (sec)
double NNeuronTimeLearner::PatternSpanSec() const
{
 if(ExpectedPulseRelTimes.empty())
  return 0.0;
 return ExpectedPulseRelTimes.back();
}

/// Extra settle time after last pulse (sec)
double NNeuronTimeLearner::SettleMarginSec() const
{
 int max_len = 1;
 for(size_t i = 0; i < DendriteLength.size(); ++i)
 {
  if(DendriteLength[i] > max_len)
   max_len = DendriteLength[i];
 }
 const double dps = (EstDelayPerSeg.GetData() > 0.0)
  ? EstDelayPerSeg.GetData() : kDelayPerSegDefault;
 const double from_len = dps * double(max_len);
 return std::max(kMinSettle, from_len);
}

/// Effective IterationGap including slack (sec)
double NNeuronTimeLearner::EffectiveIterationGapSec() const
{
 const double phys = PatternSpanSec() + SettleMarginSec() + kGapSlack;
 if(AutoScaleIterationGap.GetData())
  return phys;
 const double configured = IterationGap.GetData() > 0.0 ? IterationGap.GetData() : 0.5;
 return std::max(configured, phys);
}

/// Effective Dataset delay used between bursts (sec)
double NNeuronTimeLearner::EffectiveDatasetDelaySec() const
{
 return EffectiveDatasetDelaySec(Delay.GetData());
}

double NNeuronTimeLearner::EffectiveDatasetDelaySec(double requestedDelay) const
{
 const double phys = SettleMarginSec() + kGapSlack;
 // R02: ensure inter-sample gap covers analyzer LateResponseWindow (default 1.5s)
 // so foil silence is fully observed unless protocol marks censored.
 const double late_bound = 1.5 + 0.05;
 double base = phys;
 if(!AutoScaleIterationGap.GetData())
 {
  const double configured = requestedDelay > 0.0 ? requestedDelay : 0.5;
  base = std::max(configured, phys);
 }
 return std::max(base, late_bound);
}

/// Resize PeakRel / Delay / status vectors to n
void NNeuronTimeLearner::ResizeSyncVectors(int n)
{
 if(n < 1)
  n = 1;
 const double large_dt = (IterationGap.GetData() > 0.0 ? IterationGap.GetData() : 0.5) + 0.001;
 PeakRel.assign(static_cast<size_t>(n), 0.0);
 DelayFromPulse.assign(static_cast<size_t>(n), 0.0);
 PrevPeakRel.assign(static_cast<size_t>(n), 0.0);
 PrevDelayFromPulse.assign(static_cast<size_t>(n), 0.0);
 PrevPeakValid.assign(static_cast<size_t>(n), false);
 DendLastAbsDt.assign(static_cast<size_t>(n), large_dt);
 NoImproveCount.assign(static_cast<size_t>(n), 0);
 DendBestEffortSynced.assign(static_cast<size_t>(n), false);
 ActiveDendrite = 0;
 HasPrevPeakSnapshot = false;
 // Keep EstDelayPerSeg (XML seed / EMA); do not wipe on resize.
 LastLengthDelta = 0;
 LastLengthDeltaDendrite = -1;
 if(int(ResistanceStatus.size()) != n)
  ResistanceStatus.assign(static_cast<size_t>(n), 0);
 if(int(ResistanceDifference.size()) != n)
  ResistanceDifference.assign(static_cast<size_t>(n), 0.0);
 if(int(PrevAmpError.size()) != n)
  PrevAmpError.assign(static_cast<size_t>(n), 0.0);
 if(int(PrevResistanceRatio.size()) != n)
  PrevResistanceRatio.assign(static_cast<size_t>(n), 1.0);
 if(int(NoImproveResistanceCount.size()) != n)
  NoImproveResistanceCount.assign(static_cast<size_t>(n), 0);
 if(int(AmpDtSkipCount.size()) != n)
  AmpDtSkipCount.assign(static_cast<size_t>(n), 0);
 if(int(RmaxDwellCount.size()) != n)
  RmaxDwellCount.assign(static_cast<size_t>(n), 0);
 if(int(RmaxOvershootLengthGrow.size()) != n)
  RmaxOvershootLengthGrow.assign(static_cast<size_t>(n), false);
 if(int(RmaxOvershootLengthCooldown.size()) != n)
  RmaxOvershootLengthCooldown.assign(static_cast<size_t>(n), 0);
 if(int(EffectiveResistanceGain.size()) != n)
 {
  const double g = (ResistanceAdjustGain.GetData() > 0.0)
   ? ResistanceAdjustGain.GetData() : kResistanceAdjustGainDefault;
  EffectiveResistanceGain.assign(static_cast<size_t>(n), g);
 }
 if(IsParametricNormalization() && int(TipSynapseResistance.size()) != n)
 {
  TipSynapseResistance.resize(static_cast<size_t>(n), SynapseResistanceBase.GetData());
  TipSynapseResistance.SetDataDirect(TipSynapseResistance.GetData());
 }
}

/// True when NormalizationMode == parametric
bool NNeuronTimeLearner::IsParametricNormalization(void) const
{
 return NormalizationMode.GetData() == kNormParametric;
}

/// Clamp R into [ResistanceMin, ResistanceMax]
double NNeuronTimeLearner::ClampResistance(double r) const
{
 const double rmin = ResistanceMin.GetData();
 const double rmax = ResistanceMax.GetData();
 if(rmax > 0.0 && rmax < rmin)
  return r; // no shared interval; indexed tip callers use their local bounds
 if(rmax <= 0.0)
  return std::max(r, rmin); // before topology build, no derived upper bound exists yet
 if(r < rmin)
  return rmin;
 if(r > rmax)
  return rmax;
 return r;
}

double NNeuronTimeLearner::ClampResistance(int dendrite_index0, double r) const
{
 const std::vector<double>& minima = ResistanceMinByInput.GetData();
 const std::vector<double>& maxima = ResistanceMaxByInput.GetData();
 if(dendrite_index0 < 0)
  return ClampResistance(r);
 if(dendrite_index0 >= int(minima.size())
    || dendrite_index0 >= int(maxima.size()))
 {
  // Per-input bounds are derived only after the neuron topology exists. During
  // XML load, ResistanceMin may still contain a stale serialized state value;
  // clamping a configured tip to it here would permanently change the cold
  // start before the derived bounds can replace that value.
  if(!std::isfinite(r) || r <= 0.0)
   r = SynapseResistanceBase.GetData();
  return r;
 }
 const double rmin = minima[static_cast<size_t>(dendrite_index0)];
 const double rmax = maxima[static_cast<size_t>(dendrite_index0)];
 if(!std::isfinite(rmin) || !std::isfinite(rmax) || rmin <= 0.0 || rmax < rmin)
  return r;
 if(!std::isfinite(r) || r <= 0.0)
  r = SynapseResistanceBase.GetData();
 return std::max(rmin, std::min(rmax, r));
}

double NNeuronTimeLearner::GetResistanceMinForInput(int dendrite_index0) const
{
 const std::vector<double>& minima = ResistanceMinByInput.GetData();
 return dendrite_index0 >= 0 && dendrite_index0 < int(minima.size())
  ? minima[static_cast<size_t>(dendrite_index0)] : ResistanceMin.GetData();
}

double NNeuronTimeLearner::GetResistanceMaxForInput(int dendrite_index0) const
{
 const std::vector<double>& maxima = ResistanceMaxByInput.GetData();
 return dendrite_index0 >= 0 && dendrite_index0 < int(maxima.size())
  ? maxima[static_cast<size_t>(dendrite_index0)] : ResistanceMax.GetData();
}

/// Effective membrane resistance used by the excitatory channel at its target.
/// FBResistance is deliberately excluded: it is used during feedback recharge,
/// not as the resting membrane resistance Rm in the synapse/membrane ratio.
double NNeuronTimeLearner::GetTargetMembraneResistance(int dendrite_index0) const
{
 if(!Neuron || dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite.GetData())
  return 0.0;
 const int length = dendrite_index0 < int(DendriteLength.size())
  ? std::max(1, DendriteLength[static_cast<size_t>(dendrite_index0)]) : 1;
 UEPtr<NPulseMembrane> membrane = Neuron->GetComponentL<NPulseMembrane>(
  MakeLearnerDendriteName(dendrite_index0 + 1, length), true);
 if(!membrane || membrane->GetNumPosChannels() == 0)
  return 0.0;
 NPulseChannel *channel = dynamic_cast<NPulseChannel*>(membrane->GetPosChannel(0));
 if(!channel)
  return 0.0;
 const double resting = channel->RestingResistance.GetData();
 if(std::isfinite(resting) && resting > 0.0)
  return resting;
 const double resistance = channel->Resistance.GetData();
 return std::isfinite(resistance) && resistance > 0.0 ? resistance : 0.0;
}

/// Validate fixed-step stability for every instantiated NPulseChannel. In
/// parametric mode also derive independent synaptic R intervals from the
/// no-crossing bound; structural mode only validates and never changes Rs.
bool NNeuronTimeLearner::UpdateResistanceBoundsFromMembranes(void)
{
 if(!Neuron)
  return false;
 const auto clear_integration_failure = [this]()
 {
  if(IsIntegrationPreflightFailure(TrainingFailureReason.GetData()))
  {
   TrainingFailureReason.SetDataDirect(kFailureNone);
   TrainingPhase.SetDataDirect(IsNeedToTrain.GetData() ? kPhaseSync : kPhaseDone);
   CanChangeDendLength = IsNeedToTrain.GetData();
  }
 };

 // Inspect every instantiated neuron membrane (soma, all dendrite segments,
 // and LT membrane) because NPulseChannel advances each state explicitly.
 // Checking only the current tip misses faster proximal or soma channels.
 int checked_channels = 0;
 for(size_t membrane_index = 0; membrane_index < Neuron->GetNumMembranes(); ++membrane_index)
 {
  NPulseMembrane *membrane = Neuron->GetMembrane(membrane_index);
  if(!membrane)
   continue;
  for(size_t channel_index = 0; channel_index < membrane->GetNumChannels(); ++channel_index)
  {
   NPulseChannel *channel = dynamic_cast<NPulseChannel*>(membrane->GetChannel(channel_index));
   if(!channel)
    continue; // Other channel families use a different integration equation.
   ++checked_channels;
   const double capacity = channel->Capacity.GetData();
   const double frequency = channel->TimeStep.GetData();
   const double channel_resistances[] = {
    channel->Resistance.GetData(),
    channel->RestingResistance.GetData(),
    channel->FBResistance.GetData()
   };
   for(size_t mode = 0; mode < sizeof(channel_resistances) / sizeof(channel_resistances[0]); ++mode)
   {
    const double channel_r = channel_resistances[mode];
    const TimeLearnerResistanceBounds::StepStabilityResult stability =
     TimeLearnerResistanceBounds::AssessStepStability(capacity, channel_r, frequency);
    if(stability.status == TimeLearnerResistanceBounds::StepStabilityStatus::InvalidInput)
    {
     TrainingFailureReason.SetDataDirect(kFailureInvalidIntegrationParameters);
     TrainingPhase.SetDataDirect(kPhaseFailed);
     CanChangeDendLength = false;
     if(RDK::GetLogger())
     {
      std::ostringstream oss;
      oss << "Invalid NPulseChannel integration parameters"
          << " membrane=" << membrane->GetName()
          << " channel=" << channel->GetName() << " mode=" << mode
          << " capacity=" << capacity << " channel_R=" << channel_r
          << " frequency=" << frequency;
      RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner", oss.str());
     }
     return false;
    }
    if(stability.status == TimeLearnerResistanceBounds::StepStabilityStatus::NoStrictLinearStabilityForAnyFiniteResistance)
    {
     TrainingFailureReason.SetDataDirect(kFailureNoLinearStability);
     TrainingPhase.SetDataDirect(kPhaseFailed);
     CanChangeDendLength = false;
     if(RDK::GetLogger())
     {
      std::ostringstream oss;
      oss << "Fixed integration step is not strictly linearly stable for any synaptic resistance"
          << " membrane=" << membrane->GetName()
          << " channel=" << channel->GetName() << " mode=" << mode
          << " capacity=" << capacity << " channel_R=" << channel_r
          << " frequency=" << frequency << " Q=" << stability.dimensionlessTimeScale
          << " minimum_step_gain_at_G_zero=" << stability.minimumStepGainAtZeroConductance
          << " requires Q>0.5 for K<2";
      RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner", oss.str());
     }
     return false;
    }
   }
  }
 }
 if(checked_channels == 0)
 {
  TrainingFailureReason.SetDataDirect(kFailureInvalidIntegrationParameters);
  TrainingPhase.SetDataDirect(kPhaseFailed);
  CanChangeDendLength = false;
  return false;
 }

 std::vector<double> membrane_resistances;
 std::vector<double> stability_min_resistances;
 membrane_resistances.reserve(static_cast<size_t>(std::max(0, NumInputDendrite.GetData() - 1)));
 stability_min_resistances.reserve(membrane_resistances.capacity());
 const int target_count = std::max(0, NumInputDendrite.GetData() - 1);
 for(int i = 0; i < target_count; ++i)
 {
  const double candidate = GetTargetMembraneResistance(i);
  if(!std::isfinite(candidate) || candidate <= 0.0)
   return false;

  const int length = i < int(DendriteLength.size())
   ? std::max(1, DendriteLength[static_cast<size_t>(i)]) : 1;
  UEPtr<NPulseMembrane> membrane = Neuron->GetComponentL<NPulseMembrane>(
   MakeLearnerDendriteName(i + 1, length), true);
  if(!membrane || membrane->GetNumPosChannels() == 0)
   return false;
  NPulseChannel *channel = dynamic_cast<NPulseChannel*>(membrane->GetPosChannel(0));
  if(!channel)
   return false;

  const double capacity = channel->Capacity.GetData();
  const double frequency = static_cast<double>(channel->TimeStep.GetData());
  const int connected_synapses = channel->GetNumSynapses();
  const int effective_synapses = IsParametricNormalization() ? 1
   : TimeLearnerResistanceBounds::EffectiveConductanceCount(
      connected_synapses, channel->UseAverageSynapsis.GetData());
  double input_stability_floor = 0.0;
  const double channel_resistances[] = {
   channel->Resistance.GetData(),
   channel->RestingResistance.GetData(),
   channel->FBResistance.GetData()
  };
  for(size_t mode = 0; mode < sizeof(channel_resistances) / sizeof(channel_resistances[0]); ++mode)
  {
   const double channel_r = channel_resistances[mode];
   if(!std::isfinite(channel_r) || channel_r <= 0.0)
    continue;
   if(!IsParametricNormalization() || effective_synapses == 0)
    continue;

   const TimeLearnerResistanceBounds::FloorResult floor =
    TimeLearnerResistanceBounds::ComputeNoCrossingResistanceFloor(
     capacity, channel_r, frequency, effective_synapses);
   if(floor.status != TimeLearnerResistanceBounds::FloorStatus::Ok)
   {
    TrainingFailureReason.SetDataDirect(kFailureNoMonotoneResistanceFloor);
    TrainingPhase.SetDataDirect(kPhaseFailed);
    CanChangeDendLength = false;
    if(RDK::GetLogger())
    {
     std::ostringstream oss;
     oss << "No finite Rs floor can keep the explicit channel step from crossing equilibrium"
         << " dendrite=" << i << " mode=" << mode
         << " capacity=" << capacity << " channel_R=" << channel_r
         << " frequency=" << frequency << " Q=" << floor.dimensionlessTimeScale
         << "; monotone no-crossing requires Q>1"
         << " connected_synapses=" << connected_synapses
         << " effective_synapses=" << effective_synapses;
     RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner", oss.str());
    }
    return false;
   }
   input_stability_floor = std::max(input_stability_floor, floor.minimumResistance);
  }
  if(effective_synapses == 0)
   input_stability_floor = 0.0;
  membrane_resistances.push_back(candidate);
  stability_min_resistances.push_back(input_stability_floor);
 }

 if(!IsParametricNormalization())
 {
  clear_integration_failure();
  return true;
 }

 if(membrane_resistances.empty())
 {
  // PLAN 2026-10-25 F4: ADefault / early BuildStructure can leave
  // NumInputDendrite=1 → target_count=0 (no tip membranes yet). That is not
  // a derivation failure — skip ERROR and succeed without changing bounds.
  if(target_count == 0)
  {
   clear_integration_failure();
   return true;
  }
  if(RDK::GetLogger())
   RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
    "Resistance bounds could not be derived: no positive NPulseChannel membrane resistance was found");
  return false;
 }

 const double max_ratio = MaxSynapseToMembraneResistanceRatio.GetData();
 if(!std::isfinite(max_ratio) || max_ratio < 1.0)
  return false;
 const TimeLearnerResistanceBounds::PerInputBoundsResult bounds =
  TimeLearnerResistanceBounds::ComputePerInputBounds(
   membrane_resistances, stability_min_resistances, max_ratio);
 if(!bounds.valid)
  return false;
 const double configured_min_ratio = 1.0 / max_ratio;
 const double derived_min = bounds.commonMinimumResistance;
 const double derived_max = bounds.commonMaximumResistance;
 const double min_membrane_r = *std::min_element(membrane_resistances.begin(), membrane_resistances.end());
 const double max_membrane_r = *std::max_element(membrane_resistances.begin(), membrane_resistances.end());
 // F6/A8: optionally keep configured XML ResistanceMin above Rm/q collapse.
 {
  double floor_min = derived_min;
  if(PreferConfiguredResistanceMinFloor.GetData())
  {
   const double cfg = ConfiguredResistanceMin.GetData();
   double stab = 0.0;
   for(size_t si = 0; si < stability_min_resistances.size(); ++si)
    stab = std::max(stab, stability_min_resistances[si]);
   if(cfg > 0.0 && std::isfinite(cfg))
    floor_min = std::max(cfg, stab);
   else
    floor_min = std::max(derived_min, stab);
  }
  ResistanceMin.SetDataDirect(floor_min);
 }
 ResistanceMinRatio.SetDataDirect(bounds.maximumMinimumRatio);
 ResistanceMax.SetDataDirect(derived_max);
 if(PreferConfiguredResistanceMinFloor.GetData())
 {
  std::vector<double> mins = bounds.minimumResistance;
  const double cfg = ConfiguredResistanceMin.GetData();
  for(size_t i = 0; i < mins.size(); ++i)
  {
   double stab = (i < stability_min_resistances.size()) ? stability_min_resistances[i] : 0.0;
   double v = mins[i];
   if(cfg > 0.0 && std::isfinite(cfg))
    v = std::max(cfg, stab);
   else
    v = std::max(v, stab);
   mins[i] = v;
  }
  ResistanceMinByInput.SetDataDirect(mins);
 }
 else
  ResistanceMinByInput.SetDataDirect(bounds.minimumResistance);
 ResistanceMaxByInput.SetDataDirect(bounds.maximumResistance);
 ResistanceMinRatioByInput.SetDataDirect(bounds.minimumRatio);

 // Loading a legacy Parameters_00.xml may still provide the former fixed value.
 // Clamp its saved tips only after the live membrane topology supplies the new cap.
 if(IsParametricNormalization())
 {
  std::vector<double> tips = TipSynapseResistance.GetData();
  for(int i = 0; i < target_count && i < int(tips.size()); ++i)
  {
   tips[static_cast<size_t>(i)] = ClampResistance(i, tips[static_cast<size_t>(i)]);
   if(NPulseSynapseCommon *synapse = GetTipSynapse(i))
    synapse->Resistance = tips[static_cast<size_t>(i)];
  }
  TipSynapseResistance.SetDataDirect(tips);
 }

 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "ResistanceBounds derived_min=" << derived_min
      << " derived_max=" << derived_max
      << " minimum_target_membrane_R=" << min_membrane_r
      << " maximum_target_membrane_R=" << max_membrane_r
      << " configured_min_ratio=" << configured_min_ratio
      << " derived_min_ratio=" << bounds.maximumMinimumRatio
      << " stability_min_R_by_input=[";
  for(size_t i = 0; i < stability_min_resistances.size(); ++i)
  {
   if(i) oss << ',';
   oss << stability_min_resistances[i];
  }
  oss << "] common_interval_exists=" << (bounds.commonIntervalExists ? 1 : 0)
      << " max_ratio=" << max_ratio;
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 clear_integration_failure();
 return true;
}

/// Stop this training attempt when unresolved overshoot requires resistance beyond Rmax.
bool NNeuronTimeLearner::CheckResistanceLimitFailure(void)
{
 if(!IsNeedToTrain.GetData() || TrainingPhase.GetData() == kPhaseDone
    || TrainingPhase.GetData() == kPhasePostTune || !IsParametricNormalization())
  return false;
 // A capped amplitude cannot be judged until the independent timing objective
 // has settled. Otherwise the pending length adjustment could still change it.
 if(!AllDendritesSynced())
  return false;

 const int target_count = std::max(0, NumInputDendrite.GetData() - 1);
 for(int i = 0; i < target_count; ++i)
 {
  const double rmax = GetResistanceMaxForInput(i);
  if(rmax <= 0.0)
   continue;
  if(i >= int(SomaPeakValid.size()) || !SomaPeakValid[static_cast<size_t>(i)]
     || i >= int(InitialSomaPotential.size()) || i >= int(MaxIterSomaAmp.size()))
   continue;
  const double dt = InitialSomaPotential[static_cast<size_t>(i)]
   - MaxIterSomaAmp[static_cast<size_t>(i)];
  if(dt >= -kAmpNormEps)
   continue;

  double tip_r = i < int(TipSynapseResistance.size())
   ? TipSynapseResistance[static_cast<size_t>(i)] : 0.0;
  if(NPulseSynapseCommon *synapse = GetTipSynapse(i))
   tip_r = synapse->Resistance.GetData();
  if(tip_r < rmax * (1.0 - 1e-9))
   continue;

  const bool length_escape_exhausted = !EnableRmaxLengthEscape.GetData()
   || (i < int(DendriteLength.size())
       && DendriteLength[static_cast<size_t>(i)] >= MaxDendriteLength.GetData());
  if(!length_escape_exhausted)
   continue;

  TrainingFailureReason.SetDataDirect(kFailureResistanceMax);
  TrainingPhase.SetDataDirect(kPhaseFailed);
  CanChangeDendLength = false;
  if(RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "Training refused: unresolved amplitude overshoot at ResistanceMax"
       << " dendrite=" << i << " tip_R=" << tip_r << " Rmax=" << rmax
       << " amp_dt=" << dt << " length="
       << (i < int(DendriteLength.size()) ? DendriteLength[static_cast<size_t>(i)] : -1)
       << " W3=" << (EnableRmaxLengthEscape.GetData() ? 1 : 0);
   RDK::GetLogger()->LogMessageEx(RDK_EX_WARNING, "NNeuronTimeLearner", oss.str());
  }
  return true;
 }
 return false;
}

/// Tip ExcSynapse1 for dendrite/pulse index (0-based)
NPulseSynapseCommon* NNeuronTimeLearner::GetTipSynapse(int dendrite_index0) const
{
 if(!Neuron || dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite)
  return NULL;
 if(dendrite_index0 >= int(DendriteLength.size()))
  return NULL;
 const int seg = DendriteLength[static_cast<size_t>(dendrite_index0)];
 return Neuron->GetComponentL<NPulseSynapseCommon>(
  MakeLearnerExcSynapsePath(dendrite_index0 + 1, seg, 1), true);
}

/// Write tip Resistance onto the membrane component
bool NNeuronTimeLearner::SetTipSynapseResistanceOnComponent(int dendrite_index0, double r)
{
 if(dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite)
  return true;
 r = ClampResistance(dendrite_index0, r);
 std::vector<double> tips = TipSynapseResistance.GetData();
 if(tips.size() != static_cast<size_t>(NumInputDendrite))
  tips.resize(static_cast<size_t>(NumInputDendrite), SynapseResistanceBase.GetData());
 tips[static_cast<size_t>(dendrite_index0)] = r;
 TipSynapseResistance.SetDataDirect(tips);
 if(NPulseSynapseCommon *synapse = GetTipSynapse(dendrite_index0))
  synapse->Resistance = r;
 return true;
}

/// Force NumSynapse=1 in parametric mode
void NNeuronTimeLearner::EnforceParametricSynapseCount(void)
{
 if(!IsParametricNormalization())
  return;
 std::vector<int> ns = NumSynapse.GetData();
 if(ns.size() != static_cast<size_t>(NumInputDendrite))
  ns.resize(static_cast<size_t>(NumInputDendrite), 1);
 for(int i = 0; i < NumInputDendrite; ++i)
  ns[static_cast<size_t>(i)] = 1;
 NumSynapse.SetDataDirect(ns);
 Ready = false;
}

/// Publish AmpDt / TipR / length traces for watchers
void NNeuronTimeLearner::UpdateNormTraces(void)
{
 const int n = std::max(1, NumInputDendrite.GetData());
 
 MDMatrix<double> amp_dt;
 amp_dt.Assign(1, n, 0.0);
 for(int i = 0; i < n; ++i)
 {
  const double initial = (i < int(InitialSomaPotential.size())) ? InitialSomaPotential[i] : 0.0;
  const double amp = (i < int(MaxIterSomaAmp.size())) ? MaxIterSomaAmp[i] : 0.0;
  amp_dt(0, i) = initial - amp;
  if(EnableDebug.GetData() && RDK::GetLogger() && fabs(amp_dt(0, i)) > 5.0)
  {
   const double tip_r = (i < int(TipSynapseResistance.size())) ? TipSynapseResistance[i] : 0.0;
   const int L = (i < int(DendriteLength.size())) ? DendriteLength[i] : -1;
   const int peak_seen = (i < int(PeakSeen.size()) && PeakSeen[i]) ? 1 : 0;
   const int peak_locked = (i < int(PeakLocked.size()) && PeakLocked[i]) ? 1 : 0;
   std::ostringstream oss;
   oss << "AmpDtAudit UpdateNormTraces: i=" << i
       << " initial=" << initial
       << " amp=" << amp
       << " amp_dt=" << amp_dt(0, i)
       << " TipR=" << tip_r
       << " DendriteLength=" << L
       << " PeakSeen=" << peak_seen
       << " PeakLocked=" << peak_locked
       << " CountIteration=" << CountIteration;
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
 }
 AmpDtTrace = amp_dt;
 
 MDMatrix<double> tips;
 tips.Assign(1, n, 0.0);
 for(int i = 0; i < n; ++i)
  tips(0, i) = (i < int(TipSynapseResistance.size())) ? TipSynapseResistance[i] : 0.0;
 TipSynapseResistanceTrace = tips;
 
 MDMatrix<double> res_st;
 res_st.Assign(1, n, 0.0);
 for(int i = 0; i < n; ++i)
  res_st(0, i) = (i < int(ResistanceStatus.size())) ? double(ResistanceStatus[i]) : 0.0;
 ResistanceStatusTrace = res_st;
 
 MDMatrix<double> no_imp;
 no_imp.Assign(1, n, 0.0);
 for(int i = 0; i < n; ++i)
  no_imp(0, i) = (i < int(NoImproveResistanceCount.size()))
   ? double(NoImproveResistanceCount[i]) : 0.0;
 NoImproveResistanceTrace = no_imp;
 
 MDMatrix<double> gain;
 gain.Assign(1, n, 0.0);
 for(int i = 0; i < n; ++i)
  gain(0, i) = (i < int(EffectiveResistanceGain.size()))
   ? EffectiveResistanceGain[i] : 0.0;
 EffectiveGainTrace = gain;
 
 MDMatrix<double> lens;
 lens.Assign(1, n, 0.0);
 for(int i = 0; i < n; ++i)
  lens(0, i) = (i < int(DendriteLength.size())) ? double(DendriteLength[i]) : 0.0;
 DendriteLengthTrace = lens;
 
 MDMatrix<double> last_dt;
 last_dt.Assign(1, n, 0.0);
 for(int i = 0; i < n; ++i)
  last_dt(0, i) = (i < int(DendLastAbsDt.size())) ? DendLastAbsDt[i] : 0.0;
 LastAbsDtTrace = last_dt;
 
 MDMatrix<double> iter_m;
 iter_m.Assign(1, 1, double(CountIteration));
 StimulusIterTrace = iter_m;
}

/// Persist read-only training evidence beside the active Train project.
void NNeuronTimeLearner::AppendTrainingIterationAudit(const std::vector<int> &lengths_before,
                                                     const char *kind)
{
 if((!EnableDebug.GetData() && !EnableTrainingAudit.GetData()) || !Environment)
  return;

 std::string data_dir = Environment->GetCurrentDataDir();
 if(data_dir.empty())
  return;
 if(data_dir.back() != '/' && data_dir.back() != '\\')
  data_dir.push_back('/');

 std::ostringstream record;
 record.precision(17);
 record << "schema=1;kind=" << (kind ? kind : "iteration")
        << ";trainer=classic;iter=" << CountIteration
        << ";phase=" << TrainingPhase.GetData()
        << ";need=" << (IsNeedToTrain.GetData() ? 1 : 0)
        << ";active_dendrite=" << ActiveDendrite
        << ";pulse_index=" << PulseIndexInIter
        << ";eol_sync=" << (AllDendritesSynced() ? 1 : 0)
        << ";eol_amp=" << (AllSynapsesNormalized() ? 1 : 0)
        << ";sync_tol=" << SyncTolerance.GetData()
        << ";amp_eps=" << kAmpNormEps
        << ";est_delay_per_seg=" << EstDelayPerSeg.GetData()
        << ";iteration_gap=" << IterationGap.GetData()
        << ";effective_iteration_gap=" << EffectiveIterationGapSec()
        << ";max_dendrite_length=" << MaxDendriteLength.GetData()
        << ";normalization_mode=" << NormalizationMode.GetData()
        << ";accept_quantized_amp_under_target=" << (AcceptQuantizedAmpUnderTarget.GetData() ? 1 : 0)
        << ";reset_before_train_burst=" << (ResetNeuronBeforeTrainBurst.GetData() ? 1 : 0)
        << ";rmin_length_tol_factor=" << RminLengthTolFactorValue()
        << ";disable_midband_walk_to_rmin=" << (DisableMidbandWalkToRmin.GetData() ? 1 : 0)
        << ";prefer_configured_rmin_floor=" << (PreferConfiguredResistanceMinFloor.GetData() ? 1 : 0)
        << ";configured_rmin=" << ConfiguredResistanceMin.GetData()
        << ";correct_attenuation_gamma_for_tip_r=" << (CorrectAttenuationGammaForTipR.GetData() ? 1 : 0)
        << ";attenuation_gamma=" << AttenuationGamma.GetData()
        << ";auto_estimate_attenuation_gamma=" << (AutoEstimateAttenuationGamma.GetData() ? 1 : 0)
        << ";freeze_tip_r_after_first_sync=" << (FreezeTipResistanceAfterFirstSync.GetData() ? 1 : 0)
        << ";tip_r_frozen_after_sync=" << (TipResistanceFrozenAfterSync.GetData() ? 1 : 0)
        << ";resync_after_norm=" << ResyncAfterNormalization.GetData()
        << ";resync_count=" << ResyncAfterNormalizationCount.GetData()
        << ";sync_cap_trim=" << SyncCapacitanceTrim.GetData()
        << ";sync_cap_trim_count=" << SyncCapTrimCount.GetData()
        << ";dend_cap=" << DendriteCapacitanceAuditString()
        << ";rmin=" << ResistanceMin.GetData()
        << ";rmax=" << ResistanceMax.GetData()
        << ";rs_rm_min=" << ResistanceMinRatio.GetData()
        << ";rs_rm_limit=" << MaxSynapseToMembraneResistanceRatio.GetData()
        << ";w3_length_escape=" << (EnableRmaxLengthEscape.GetData() ? 1 : 0)
        << ";failure_reason=" << TrainingFailureReason.GetData()
        << ";last_length_delta=" << LastLengthDelta
        << ";last_length_dendrite=" << LastLengthDeltaDendrite;

 const std::vector<double> audit_rmin = ResistanceMinByInput.GetData();
 const std::vector<double> audit_rmax = ResistanceMaxByInput.GetData();
 const std::vector<double> audit_ratio = ResistanceMinRatioByInput.GetData();
 const auto append_bounds = [&record](const char *name, const std::vector<double>& values)
 {
  record << ';' << name << "=[";
  for(size_t i = 0; i < values.size(); ++i)
  {
   if(i) record << ',';
   record << values[i];
  }
  record << ']';
 };
 append_bounds("rmin_by_input", audit_rmin);
 append_bounds("rmax_by_input", audit_rmax);
 append_bounds("rs_rm_min_by_input", audit_ratio);

 std::vector<double> amp_dt;
 const size_t n = std::max(InitialSomaPotential.size(), MaxIterSomaAmp.size());
 amp_dt.reserve(n);
 for(size_t i = 0; i < n; ++i)
 {
  const double initial = i < InitialSomaPotential.size() ? InitialSomaPotential[i] : 0.0;
  const double amp = i < MaxIterSomaAmp.size() ? MaxIterSomaAmp[i] : 0.0;
  amp_dt.push_back(initial - amp);
 }

 const auto append_vector = [&record](const char *name, const auto &values)
 {
  record << ';' << name << "=[";
  for(size_t i = 0; i < values.size(); ++i)
  {
   if(i) record << ',';
   record << values[i];
  }
  record << ']';
 };
 append_vector("peak_amp", MaxIterSomaAmp);
 append_vector("peak_time", TimeOfMaxIterSomaAmp);
 append_vector("peak_seen", PeakSeen);
 append_vector("peak_valid", SomaPeakValid);
 append_vector("peak_locked", PeakLocked);
 append_vector("initial_amp", InitialSomaPotential.GetData());
 append_vector("amp_dt", amp_dt);
 append_vector("tip_r", TipSynapseResistance.GetData());
 append_vector("res_status", ResistanceStatus);
 append_vector("res_no_improve", NoImproveResistanceCount);
 append_vector("effective_gain", EffectiveResistanceGain);
 append_vector("length_before", lengths_before);
 append_vector("length_after", DendriteLength.GetData());
 append_vector("length_status", DendStatus);
 append_vector("synapse_status", SynapseStatus);
 append_vector("num_synapse", NumSynapse.GetData());
 const std::vector<int> audit_num_synapse = NumSynapse.GetData();
 const std::vector<int> audit_lengths = DendriteLength.GetData();
 std::vector<int> quantized_lower_count(audit_num_synapse.size(), -1);
 std::vector<int> quantized_accepted(audit_num_synapse.size(), 0);
 for(size_t i = 0; i < audit_num_synapse.size(); ++i)
 {
  if(i >= audit_lengths.size() || i >= InitialSomaPotential.size())
   continue;
  const int length = audit_lengths[i];
  const double target = InitialSomaPotential[i];
  quantized_lower_count[i] = StructuralAmpTracker.AcceptedCount(i, length, target);
  quantized_accepted[i] = StructuralAmpTracker.IsAccepted(
   i, audit_num_synapse[i], length, target) ? 1 : 0;
 }
 append_vector("amp_quantized_lower_count", quantized_lower_count);
 append_vector("amp_quantized_under_target", quantized_accepted);
 append_vector("last_abs_dt", DendLastAbsDt);
 append_vector("best_effort", DendBestEffortSynced);
 append_vector("peak_rel", PeakRel);
 append_vector("delay_from_pulse", DelayFromPulse);
 append_vector("expected_pulse_rel", ExpectedPulseRelTimes);
 append_vector("prev_peak_valid", PrevPeakValid);
 append_vector("prev_peak_rel", PrevPeakRel);
 append_vector("prev_delay_from_pulse", PrevDelayFromPulse);
 AppendStage0ScalarFields(record);

 std::ofstream audit((data_dir + "TimeLearnerTrainingAudit.log").c_str(), std::ios::out | std::ios::app);
 if(audit)
  audit << record.str() << '\n';
}

void NNeuronTimeLearner::AppendStage0ScalarFields(std::ostringstream &record) const
{
 const int n = std::max(0, NumInputDendrite.GetData() - 1);
 const double tol = SyncTolerance.GetData();
 const double rmin = ResistanceMin.GetData();
 double delay_residue = 0.0;
 double amp_over_target = 0.0;
 int sync_exit = 0;
 int amp_be = 0;
 int done_be = 0;
 for(int i = 0; i < n; ++i)
 {
  if(i < int(DendLastAbsDt.size()))
   delay_residue = std::max(delay_residue, DendLastAbsDt[static_cast<size_t>(i)]);
  if(i < int(InitialSomaPotential.size()) && i < int(MaxIterSomaAmp.size()))
  {
   const double over = InitialSomaPotential[static_cast<size_t>(i)]
    - MaxIterSomaAmp[static_cast<size_t>(i)];
   if(over > amp_over_target)
    amp_over_target = over;
  }
  const bool sync_be = (i < int(DendBestEffortSynced.size())
   && DendBestEffortSynced[static_cast<size_t>(i)]);
  if(sync_be)
   sync_exit = 1;
  const double tip = (i < int(TipSynapseResistance.size()))
   ? TipSynapseResistance[static_cast<size_t>(i)] : 0.0;
  const bool at_r_min = (rmin > 0.0) && (tip <= rmin * (1.0 + 1e-6));
  const double last_dt = (i < int(DendLastAbsDt.size()))
   ? DendLastAbsDt[static_cast<size_t>(i)] : 0.0;
  const bool rmin_be = at_r_min && (last_dt > tol)
   && (last_dt <= tol * RminLengthTolFactorValue());
  // Same predicate as audit vector amp_quantized_under_target / EOL amp-BE.
  const bool dend_amp_be =
   (i < int(NumSynapse.size()))
   && (i < int(DendriteLength.size()))
   && (i < int(InitialSomaPotential.size()))
   && StructuralAmpTracker.IsAccepted(
    static_cast<size_t>(i), NumSynapse[i], DendriteLength[i],
    InitialSomaPotential[i]);
  if(dend_amp_be)
   amp_be = 1;
  if(sync_be || rmin_be || dend_amp_be)
   done_be = 1;
 }
 record << ";delay_residue=" << delay_residue
        << ";amp_over_target=" << amp_over_target
        << ";sync_exit=" << sync_exit
        << ";amp_be=" << amp_be
        << ";done_best_effort=" << done_be
        << ";done_be=" << done_be;
 if(Stage0SepHave)
 {
  record << ";sep_tgt=" << Stage0SepTgt
         << ";sep_max_foil=" << Stage0SepMaxFoil
         << ";sep_gap=" << Stage0SepGap
         << ";sep_margin=" << Stage0SepMargin;
 }
}

void NNeuronTimeLearner::AppendTrainingDoneAudit(void)
{
 if((!EnableDebug.GetData() && !EnableTrainingAudit.GetData()) || !Environment)
  return;
 AppendTrainingIterationAudit(DendriteLength.GetData(), "done");
}

/// True when every dendrite length is <= 1 (cold / untrained topology)
bool NNeuronTimeLearner::StructureLooksUntrained(const std::vector<int> &lengths) const
{
 // Cold / untrained topology: every dendrite length is 1 (empty → treat as cold).
 if(lengths.empty())
  return true;
 for(size_t i = 0; i < lengths.size(); ++i)
 {
  if(lengths[i] > 1)
   return false;
 }
 return true;
}

/// Push Training or Fixed LTZ onto LTZThreshold + LTZone
void NNeuronTimeLearner::ApplyActiveLtzThreshold(void)
{
 // Parameters often ship LTZThreshold=Fixed (recognition) together with
 // IsNeedToTrain=1. During training soma peaks (~0.012–0.03) sit above Fixed
 // (~0.0115) and the neuron spikes continuously unless TrainingLTZ is applied.
 const double thr = IsNeedToTrain.GetData()
  ? TrainingLTZThreshold.GetData()
  : FixedLTZThreshold.GetData();
 LTZThreshold.SetDataDirect(thr);
 SetLTZThreshold(thr);
}

/// Read current LTZone membrane potential
double NNeuronTimeLearner::ReadLTZonePotential(void) const
{
 if(!Neuron)
  return 0.0;
 UEPtr<NLTZone> ltzone = Neuron->GetComponentL<NLTZone>(std::string("LTZone"), true);
 if(!ltzone)
  return 0.0;
 return ltzone->Potential.GetData();
}

/// Track IterMin/Max LTZ for this iteration
void NNeuronTimeLearner::UpdateIterLTZPotential(void)
{
 if(!IsNeedToTrain.GetData() || !IterationActive)
  return;
 
 const double ltz = ReadLTZonePotential();
 if(ltz <= 0.0)
  return;
 
 if(!IterLTZTrackingActive)
 {
  IterMinLTZPotential = ltz;
  IterMaxLTZPotential = ltz;
  IterLTZTrackingActive = true;
 }
 else
 {
  IterMinLTZPotential = std::min(IterMinLTZPotential, ltz);
  IterMaxLTZPotential = std::max(IterMaxLTZPotential, ltz);
 }
}

/// Set FixedLTZ from last synced LTZ min/max
void NNeuronTimeLearner::CalibrateFixedLTZThresholdFromTraining(void)
{
 if(!AutoCalibrateFixedLTZThreshold.GetData())
  return;
 
 const double min_ltz = LastSyncedMinLTZ;
 const double max_ltz = LastSyncedMaxLTZ;
 if(max_ltz <= min_ltz + 1e-9)
 {
  if(EnableDebug.GetData() && RDK::GetLogger())
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner",
    "CalibrateFixedLTZ: skip (no valid min/max LTZ snapshot)");
  return;
 }
 
 double thr;
 if(CalibrateLTZThresholdMode.GetData() == kCalibratePeakFraction)
  thr = max_ltz * CalibrateLTZThresholdFraction.GetData();
 else
  thr = min_ltz + CalibrateLTZThresholdFraction.GetData() * (max_ltz - min_ltz);
 
 const double tmin = CalibrateLTZThresholdMin.GetData();
 const double tmax = CalibrateLTZThresholdMax.GetData();
 thr = std::max(tmin, std::min(tmax, thr));
 
 FixedLTZThreshold.SetDataDirect(thr);
 CalibratedFixedLTZThreshold.SetDataDirect(thr);
 UseFixedLTZThreshold = true;
 SetLTZThreshold(thr);
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "CalibrateFixedLTZ: mode=" << CalibrateLTZThresholdMode.GetData()
      << " min=" << min_ltz << " max=" << max_ltz
      << " fraction=" << CalibrateLTZThresholdFraction.GetData()
      << " thr=" << thr;
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
}

/// Reload InitialSomaPotential / TipR from XML when degenerate
void NNeuronTimeLearner::ApplyLoadedAnchorProperties(void)
{
 // Restore InitialSomaPotential / TipSynapseResistance only when they are empty or
 // degenerate. Do NOT re-apply Loaded* on every call — that undoes ResetToUntrained
 // (cold TipR=base, cleared Initial) and pulls trained tips from Parameters_00.xml.
 const int n = NumInputDendrite.GetData();
 if(n < 1)
  return;
 
 auto vector_all_zero = [](const std::vector<double> &v, int count)
 {
  for(int i = 0; i < count; ++i)
  {
   if(i < int(v.size()) && v[static_cast<size_t>(i)] > 0.0)
    return false;
  }
  return true;
 };
 
 auto parse_simplevector_text = [](const std::string &text, int size_hint)
 {
  std::vector<double> out;
  if(size_hint > 0)
   out.resize(static_cast<size_t>(size_hint), 0.0);
  const char *start = text.c_str();
  const char *end = start + text.size();
  for(int i = 0; i < size_hint && start < end; ++i)
  {
   while(start < end && (*start == ' ' || *start == '\t' || *start == '\n' || *start == '\r'))
    ++start;
   if(start >= end)
    break;
   const char *next = start;
   while(next < end && *next != ' ' && *next != '\t' && *next != '\n' && *next != '\r')
    ++next;
   out[static_cast<size_t>(i)] = RDK::atof(std::string(start, next));
   start = next;
  }
  return out;
 };
 
 auto reload_vector_property = [&](const char *tag, int size_hint, std::vector<double> &dest,
  bool &has_dest)
 {
  std::vector<std::string> paths;
  if(GetEnvironment())
   paths.push_back(GetEnvironment()->GetCurrentDataDir() + "Parameters_00.xml");
  paths.push_back("Bin/Configs/SpikeSamples/StructTrain/TimeNeuronTimeLearner/Parameters_00.xml");
  paths.push_back("Parameters_00.xml");
  if(GetEnvironment())
  {
   paths.push_back(GetEnvironment()->GetCurrentDataDir() + "Model_00.xml");
   paths.push_back(GetEnvironment()->GetCurrentDataDir() + "Parameters.xml");
  }
  for(size_t pi = 0; pi < paths.size(); ++pi)
  {
   std::ifstream f(paths[pi].c_str());
   if(!f)
    continue;
   std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
   const std::string stag(tag);
   const size_t pos = content.find("<" + stag);
   if(pos == std::string::npos)
    continue;
   const size_t gt = content.find('>', pos);
   const size_t lt = content.find('<', gt + 1);
   if(gt == std::string::npos || lt == std::string::npos || lt <= gt)
    continue;
   int hint = size_hint;
   const size_t size_attr = content.find("Size=\"", pos);
   if(size_attr != std::string::npos && size_attr < gt)
    hint = std::max(hint, std::atoi(content.c_str() + size_attr + 6));
   dest = parse_simplevector_text(content.substr(gt + 1, lt - gt - 1), hint);
   has_dest = !dest.empty();
   return has_dest;
  }
  return false;
 };
 
 const std::vector<double> cur_initial = InitialSomaPotential.GetData();
 if(vector_all_zero(cur_initial, n))
 {
  // Reload from Parameters when the in-memory vector is still default zeros
  // (ABuild often runs before InitialSomaPotential XML is applied).
  (void)reload_vector_property("InitialSomaPotential", n, LoadedInitialSomaPotential,
   HasLoadedInitialSomaPotential);
  // Cold ResetToUntrained must keep zeros so L=1 can recapture amp. Trained
  // cables (any L>1) need the file anchors or continue-train never reaches
  // AllSynapsesNormalized (EXP01 GUI continue: initial=[0,0,0,ref]).
  const bool trained_cables = !StructureLooksUntrained(DendriteLength.GetData());
  if(trained_cables && HasLoadedInitialSomaPotential && !LoadedInitialSomaPotential.empty()
     && !ResetToUntrainedState.GetData())
  {
   const int target_n = std::max(n, int(LoadedInitialSomaPotential.size()));
   std::vector<double> normalized(static_cast<size_t>(target_n), 0.0);
   const size_t copyCount = std::min(normalized.size(), LoadedInitialSomaPotential.size());
   for(size_t i = 0; i < copyCount; ++i)
    normalized[i] = LoadedInitialSomaPotential[i];
   InitialSomaPotential.SetDataDirect(normalized);
  }
 }
 
 const std::vector<double> cur_tips = TipSynapseResistance.GetData();
 bool tips_need_reload = false;
 for(int i = 0; i < n; ++i)
 {
  if(i >= int(cur_tips.size()) || cur_tips[static_cast<size_t>(i)] <= 0.0
     || cur_tips[static_cast<size_t>(i)] <= GetResistanceMinForInput(i) * (1.0 + 1e-6))
  {
   tips_need_reload = true;
   break;
  }
 }
 if(tips_need_reload)
 {
  if(reload_vector_property("TipSynapseResistance", n, LoadedTipSynapseResistance,
   HasLoadedTipSynapseResistance)
     && HasLoadedTipSynapseResistance && !LoadedTipSynapseResistance.empty())
  {
   const int target_n = std::max(n, int(LoadedTipSynapseResistance.size()));
   std::vector<double> normalized(static_cast<size_t>(target_n), SynapseResistanceBase.GetData());
   const size_t copyCount = std::min(normalized.size(), LoadedTipSynapseResistance.size());
   for(size_t i = 0; i < copyCount; ++i)
    normalized[i] = ClampResistance(static_cast<int>(i), LoadedTipSynapseResistance[i]);
   TipSynapseResistance.SetDataDirect(normalized);
   if(Neuron && IsParametricNormalization())
   {
    const int apply_n = std::min(n, int(normalized.size()));
    for(int i = 0; i < apply_n; ++i)
     SetTipSynapseResistanceOnComponent(i, normalized[static_cast<size_t>(i)]);
   }
  }
 }
}

/// Model tip R from cable length / attenuation
double NNeuronTimeLearner::ComputeModelTipResistance(int dendrite_index0) const
{
 double r = SynapseResistanceBase.GetData();
 if(r <= 0.0)
  r = kSynapseResistanceBioDefault;
 if(dendrite_index0 >= 0 && dendrite_index0 < int(DendriteLength.size())
    && DendriteLength[static_cast<size_t>(dendrite_index0)] > 1)
 {
  double gamma = AttenuationGamma.GetData();
  if(gamma <= 0.0)
   gamma = kAttenuationGammaFallback;
  r *= std::exp(-gamma * double(DendriteLength[static_cast<size_t>(dendrite_index0)] - 1));
 }
 return ClampResistance(dendrite_index0, r);
}

/// Damped P-step tip R from amp error
double NNeuronTimeLearner::ComputeDampedTipResistance(int dendrite_index0, double r_old,
 double amp, double initial, double amplitude_error, double &effective_gain_out) const
{
 std::optional<double> previous_error;
 if(dendrite_index0 >= 0 && dendrite_index0 < int(PrevAmpError.size()))
  previous_error = PrevAmpError[static_cast<size_t>(dendrite_index0)];
 const TimeLearner::Legacy::ResistancePolicy policy{kResistanceAdjustGainDefault,
  kMinMeasurableSomaAmp, kGainOvershootFactor, kGainUndershootFactor, kUndershootBoostRatio};
 const auto decision = TimeLearner::Legacy::ProposeResistance(r_old, amp, initial, amplitude_error,
  ResistanceAdjustGain.GetData(), previous_error, policy);
 effective_gain_out = decision.effectiveGain;
 if(!decision.adjusted)
  return ClampResistance(dendrite_index0, decision.proposedResistance);
 const double r_new = decision.proposedResistance;
 
 // r_model is a feedforward orientation, not a hard floor for feedback: when amp
 // is still below Initial, allow R below the cable model down to ResistanceMin
 // so long dendrites are not permanently stuck on the model floor.
 if(amp < initial)
 {
  const double r_model = ComputeModelTipResistance(dendrite_index0);
  if(r_new < r_model && EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ResistanceFloor: dend=" << dendrite_index0
       << " r_old=" << r_old << " r_model=" << r_model
       << " r_step=" << r_new << " ampDt=" << (initial - amp)
       << " (allowing below model toward Rmin)";
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
 }
 
 return ClampResistance(dendrite_index0, r_new);
}

/// Commit computed tip R and update gain traces
void NNeuronTimeLearner::ApplyComputedResistance(int num, double r_old, double r_new,
 double effective_gain)
{
 if(num < int(TipSynapseResistance.size()))
 {
  std::vector<double> tips = TipSynapseResistance.GetData();
  tips[static_cast<size_t>(num)] = r_new;
  TipSynapseResistance.SetDataDirect(tips);
 }
 const double rel_change = (r_old > 0.0) ? fabs(r_new - r_old) / r_old : 0.0;
 ResistanceStatus[static_cast<size_t>(num)] =
  (rel_change >= kResistanceSettleRatio) ? 1 : 0;
 if(num < int(EffectiveResistanceGain.size()))
  EffectiveResistanceGain[static_cast<size_t>(num)] = effective_gain;
 if(num < int(PrevResistanceRatio.size()) && r_old > 0.0)
  PrevResistanceRatio[static_cast<size_t>(num)] = r_new / r_old;
 if(EnableDebug.GetData() && RDK::GetLogger() && ResistanceStatus[static_cast<size_t>(num)])
 {
  std::ostringstream oss;
  oss << "DampedResistance: dend=" << num << " gain=" << effective_gain
      << " R " << r_old << " -> " << r_new;
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
}

/// Scale tip R on length grow by exp(-gamma*deltaL)
void NNeuronTimeLearner::FeedforwardResistanceOnLengthGrow(int dendrite_index0, int deltaL)
{
 if(!IsParametricNormalization() || deltaL <= 0)
  return;
 if(dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite)
  return;
 if(ShouldFreezeTipResistanceAfterFirstSync())
  return;
 
 double gamma = AttenuationGamma.GetData();
 if(gamma <= 0.0)
  gamma = kAttenuationGammaFallback;
 
 double r = SynapseResistanceBase.GetData();
 if(dendrite_index0 < int(TipSynapseResistance.size()))
  r = TipSynapseResistance[static_cast<size_t>(dendrite_index0)];
 if(r <= 0.0)
  r = SynapseResistanceBase.GetData();
 
 r *= std::exp(-gamma * double(deltaL));
 SetTipSynapseResistanceOnComponent(dendrite_index0, r);
 if(dendrite_index0 < int(ResistanceStatus.size()))
  ResistanceStatus[static_cast<size_t>(dendrite_index0)] = 0;
 if(dendrite_index0 < int(ResistanceDifference.size())
    && dendrite_index0 < int(InitialSomaPotential.size())
    && dendrite_index0 < int(MaxIterSomaAmp.size()))
 {
  ResistanceDifference[static_cast<size_t>(dendrite_index0)] =
   InitialSomaPotential[static_cast<size_t>(dendrite_index0)]
   - MaxIterSomaAmp[static_cast<size_t>(dendrite_index0)];
 }
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "FeedforwardResistance: dend=" << dendrite_index0
      << " deltaL=" << deltaL << " gamma=" << gamma << " R=" << r;
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
}

/// Decide pending parametric R change
bool NNeuronTimeLearner::ChangeSynapseResistanceStatus(int num)
{
 if(ShouldFreezeTipResistanceAfterFirstSync())
 {
  if(num >= 0 && num < int(ResistanceStatus.size()))
   ResistanceStatus[static_cast<size_t>(num)] = 0;
  return true;
 }

 if((!IsParametricNormalization() || !EnableRmaxLengthEscape.GetData())
    && num < int(RmaxOvershootLengthGrow.size())
    && RmaxOvershootLengthGrow[static_cast<size_t>(num)])
 {
  RmaxOvershootLengthGrow[static_cast<size_t>(num)] = false;
  if(num < int(DendStatus.size()))
   DendStatus[static_cast<size_t>(num)] = 0;
 }
 const int dendstatus = DendStatus[num];
 // W3c: forced Rmax-overshoot grow must survive until ApplyPending — do not
 // restore the pre-call DendStatus (usually 0 after FinishTrainingIteration).
 auto restore_dend_status = [&]() {
  if(IsParametricNormalization() && EnableRmaxLengthEscape.GetData()
     && num < int(RmaxOvershootLengthGrow.size())
     && RmaxOvershootLengthGrow[static_cast<size_t>(num)])
   DendStatus[num] = 1;
  else
   DendStatus[num] = dendstatus;
 };
 
 if(num == NumInputDendrite - 1)
 {
  ResistanceStatus[num] = 0;
  SynapseStatus[num] = 0;
  restore_dend_status();
  return true;
 }
 
 if(num >= int(InitialSomaPotential.size()) || InitialSomaPotential[num] <= 0.0)
 {
  ResistanceStatus[num] = 0;
  ResistanceDifference[num] = 0.0;
  SynapseStatus[num] = 0;
  restore_dend_status();
  return true;
 }
 
 const double tol_len = SyncTolerance.GetData();
 const double rmin_ls = GetResistanceMinForInput(num);
 const double rmax_ls = GetResistanceMaxForInput(num);
 const bool at_r_min_ls = (num < int(TipSynapseResistance.size()))
  && (TipSynapseResistance[static_cast<size_t>(num)] <= rmin_ls * (1.0 + 1e-6));
 const bool at_r_max_ls = IsParametricNormalization() && EnableRmaxLengthEscape.GetData()
  && (rmax_ls > 0.0) && (num < int(TipSynapseResistance.size()))
  && (TipSynapseResistance[static_cast<size_t>(num)] >= rmax_ls * (1.0 - 1e-9));
 // Match AmpNorm length_ok: at TipR@Rmin allow SyncTol×RminLengthTolFactorValue() so
 // overshoot@Rmin can still raise R (fs50 dend2 LastAbsDt~0.004 > tight tol).
 // W3: same slack at TipR@Rmax so Rmax-dwell escape is not blocked by LastAbsDt
 // slightly above SyncTol (phase6_480 ~0.016 with tip at 1e11).
 const bool length_settled = (num < int(DendLastAbsDt.size())
  && DendLastAbsDt[static_cast<size_t>(num)] <= tol_len)
  || ((num < int(DendBestEffortSynced.size()))
      && DendBestEffortSynced[static_cast<size_t>(num)])
  || ((at_r_min_ls || at_r_max_ls) && (num < int(DendLastAbsDt.size()))
      && (DendLastAbsDt[static_cast<size_t>(num)] <= tol_len * RminLengthTolFactorValue()));
 if(!DendStatus[num] && length_settled
    && (num < int(MaxIterSomaAmp.size()))
    && (MaxIterSomaAmp[num] < kMinMeasurableSomaAmp))
 {
  ResistanceStatus[num] = 0;
  SynapseStatus[num] = 0;
  ResistanceDifference[num] = InitialSomaPotential[num] - MaxIterSomaAmp[num];
  restore_dend_status();
  return true;
 }
 
 double dt = InitialSomaPotential[num] - MaxIterSomaAmp[num];
 const double eps = kAmpNormEps;
 
 if(EnableDebug.GetData() && RDK::GetLogger() && fabs(dt) > kPathologicalAmpDt)
 {
  const double amp = (num < int(MaxIterSomaAmp.size())) ? MaxIterSomaAmp[num] : 0.0;
  const double initial = (num < int(InitialSomaPotential.size())) ? InitialSomaPotential[num] : 0.0;
  double r_old_dbg = SynapseResistanceBase.GetData();
  if(num < int(TipSynapseResistance.size()))
   r_old_dbg = TipSynapseResistance[static_cast<size_t>(num)];
  const bool length_settled_dbg = (num < int(DendLastAbsDt.size())
   && DendLastAbsDt[static_cast<size_t>(num)] <= SyncTolerance.GetData())
   || ((num < int(DendBestEffortSynced.size()))
       && DendBestEffortSynced[static_cast<size_t>(num)]);
  const bool ready_for_r_tune_dbg = length_settled_dbg
   && (num < int(DendStatus.size())) && !DendStatus[num];
  const bool same_pattern_dbg =
   (fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001);
  const int L = (num < int(DendriteLength.size())) ? DendriteLength[num] : -1;
  std::ostringstream oss;
  oss << "AmpDtAudit ChangeSynapseResistanceStatus: num=" << num
      << " dt=" << dt
      << " initial=" << initial
      << " amp=" << amp
      << " r_old=" << r_old_dbg
      << " length_settled=" << (length_settled_dbg ? 1 : 0)
      << " ready_for_r_tune=" << (ready_for_r_tune_dbg ? 1 : 0)
      << " same_pattern=" << (same_pattern_dbg ? 1 : 0)
      << " DendriteLength=" << L;
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
}
 
 // Auto-estimate cable attenuation gamma from observed amp/Initial at L>1.
 if(AutoEstimateAttenuationGamma.GetData()
    && MaxIterSomaAmp[num] > kMinMeasurableSomaAmp && InitialSomaPotential[num] > 0.0
    && num < int(DendriteLength.size()) && DendriteLength[num] > 1)
 {
  const double ratio = MaxIterSomaAmp[num] / InitialSomaPotential[num];
  if(ratio > 1e-6 && ratio < 1.0)
  {
   // F5/A7: amp measured at current TipR; scale ratio back to SynapseResistanceBase.
   double ratio_for_gamma = ratio;
   if(CorrectAttenuationGammaForTipR.GetData())
   {
    double tip_r = SynapseResistanceBase.GetData();
    if(num < int(TipSynapseResistance.size()) && TipSynapseResistance[static_cast<size_t>(num)] > 0.0)
     tip_r = TipSynapseResistance[static_cast<size_t>(num)];
    const double r_base = SynapseResistanceBase.GetData();
    if(r_base > 0.0 && tip_r > 0.0 && tip_r < r_base)
    {
     const double scaled = ratio * (r_base / tip_r);
     if(scaled > 1e-6 && scaled < 1.0)
      ratio_for_gamma = scaled;
    }
   }
   const double gamma_obs = -std::log(ratio_for_gamma) / double(DendriteLength[num] - 1);
   if(gamma_obs > 1e-4 && gamma_obs < 1.0)
   {
    const double cur_gamma = AttenuationGamma.GetData();
    if(cur_gamma <= 0.0)
     AttenuationGamma = gamma_obs;
    else
     AttenuationGamma = 0.7 * cur_gamma + 0.3 * gamma_obs;
   }
  }
 }
 
 double r_old = SynapseResistanceBase.GetData();
 if(num < int(TipSynapseResistance.size()))
  r_old = TipSynapseResistance[static_cast<size_t>(num)];
 if(r_old <= 0.0)
  r_old = SynapseResistanceBase.GetData();
 
 const bool same_pattern = (fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001);
 const double amp = MaxIterSomaAmp[num];
 const double initial = InitialSomaPotential[num];
 const bool ready_for_r_tune = length_settled && !DendStatus[num];
 const double rmin_w3 = GetResistanceMinForInput(num);
 const double rmax_w3 = GetResistanceMaxForInput(num);
 const bool w3_enabled = IsParametricNormalization() && EnableRmaxLengthEscape.GetData();
 const bool at_r_max_w3 = w3_enabled
  && (rmax_w3 > 0.0 && r_old >= rmax_w3 * (1.0 - 1e-9));
 if(int(RmaxDwellCount.size()) != NumInputDendrite.GetData())
  RmaxDwellCount.assign(NumInputDendrite.GetData(), 0);
 if(int(RmaxOvershootLengthGrow.size()) != NumInputDendrite.GetData())
  RmaxOvershootLengthGrow.assign(NumInputDendrite.GetData(), false);
 if(int(RmaxOvershootLengthCooldown.size()) != NumInputDendrite.GetData())
  RmaxOvershootLengthCooldown.assign(NumInputDendrite.GetData(), 0);
 if(!w3_enabled)
 {
  if(num < int(RmaxDwellCount.size())) RmaxDwellCount[static_cast<size_t>(num)] = 0;
  if(num < int(RmaxOvershootLengthGrow.size())) RmaxOvershootLengthGrow[static_cast<size_t>(num)] = false;
  if(num < int(RmaxOvershootLengthCooldown.size())) RmaxOvershootLengthCooldown[static_cast<size_t>(num)] = 0;
 }
 // Track Rmax dwell even when !ready_for_r_tune (W3d needs it for escape).
 if(at_r_max_w3)
 {
  if(num < int(RmaxDwellCount.size()))
   RmaxDwellCount[static_cast<size_t>(num)]++;
 }
 else if(num < int(RmaxDwellCount.size()))
  RmaxDwellCount[static_cast<size_t>(num)] = 0;
 const int rmax_dwell_w3 = w3_enabled && (num < int(RmaxDwellCount.size()))
  ? RmaxDwellCount[static_cast<size_t>(num)] : 0;
 // TipR@Rmax ceiling escapes independent of ready_for_r_tune.
 // Invariants: (1) dt<0 && at_r_max → never TipR-down (hold; length only if L<MaxL);
 // (2) L>=MaxL + overshoot → hold TipR (no paced down — sterile 1e11↔0.85 bounce);
 // (3) undershoot TipR-down only when L>=MaxL/2 and never while length grow pending.
 const int L_w3 = (num < int(DendriteLength.size())) ? DendriteLength[num] : 0;
 const int maxL_w3 = MaxDendriteLength.GetData();
 const bool pending_grow_w3 =
  (num < int(RmaxOvershootLengthGrow.size())
   && RmaxOvershootLengthGrow[static_cast<size_t>(num)])
  || (DendStatus[num] == 1);
 const bool at_ceiling_dwell =
  at_r_max_w3 && (r_old > rmin_w3 * (1.0 + 1e-6))
  && (rmax_dwell_w3 >= kNoImproveResistanceLimit);
 bool escaped_rmax_this_call = false;
 const double rmax_escape_step =
  std::max(kMidbandRminStep, kResistanceSettleRatio);

 // W3d: overshoot + room to grow L (UNCHANGED semantics vs W3d commit).
 if(at_ceiling_dwell && (dt < -eps) && (L_w3 < maxL_w3))
 {
  if(num < int(RmaxDwellCount.size()))
   RmaxDwellCount[static_cast<size_t>(num)] = kNoImproveResistanceLimit;
  ResistanceStatus[num] = 1;
  if(DendStatus[num] < 0)
   DendStatus[num] = 0;
  int &cooldown = RmaxOvershootLengthCooldown[static_cast<size_t>(num)];
  cooldown++;
  if(cooldown >= kRmaxOvershootLengthCooldown)
  {
   if(num < int(DendBestEffortSynced.size()))
    DendBestEffortSynced[static_cast<size_t>(num)] = false;
   DendStatus[num] = 1;
   RmaxOvershootLengthGrow[static_cast<size_t>(num)] = true;
   cooldown = 0;
   if(EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "AmpDtAudit RmaxOvershoot→length+ dt<0: num=" << num
        << " dt=" << dt << " L=" << L_w3 << " R=" << r_old
        << " ready=" << (ready_for_r_tune ? 1 : 0)
        << " lastAbsDt="
        << ((num < int(DendLastAbsDt.size()))
            ? DendLastAbsDt[static_cast<size_t>(num)] : -1.0);
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
   }
  }
  else if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "AmpDtAudit RmaxDwell overshoot hold dt<0: num=" << num
       << " dt=" << dt << " R=" << r_old
       << " cooldown=" << cooldown
       << " ready=" << (ready_for_r_tune ? 1 : 0);
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
  escaped_rmax_this_call = true;
 }
 // Overshoot @Rmax with L exhausted: HOLD TipR (anti-bounce; no paced down).
 else if(at_ceiling_dwell && (dt < -eps) && (L_w3 >= maxL_w3))
 {
  if(num < int(RmaxDwellCount.size()))
   RmaxDwellCount[static_cast<size_t>(num)] = kNoImproveResistanceLimit;
  ResistanceStatus[num] = 1;
  escaped_rmax_this_call = true;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "AmpDtAudit RmaxMaxL hold dt<0 (no TipR step): num=" << num
       << " dt=" << dt << " L=" << L_w3 << " R=" << r_old;
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
 }
 // W3e: undershoot @Rmax without ready_for_r_tune (primary D-escape after length).
 // Min-L guard: keep asym50 hit TipR@Rmax at L~49 (fires regression); D stuck L≳80.
 else if(at_ceiling_dwell && (dt >= 0.0) && !pending_grow_w3 && (DendStatus[num] == 0)
         && (L_w3 >= (maxL_w3 * kRmaxUndershootMinLengthFactorNum)
                        / kRmaxUndershootMinLengthFactorDen))
 {
  const double r_new = ClampResistance(num, r_old * (1.0 - rmax_escape_step));
  ApplyComputedResistance(num, r_old, r_new, kResistanceAdjustGainDefault);
  if(num < int(RmaxDwellCount.size()))
   RmaxDwellCount[static_cast<size_t>(num)] = 0;
  if(num < int(NoImproveResistanceCount.size()))
   NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
  ResistanceStatus[num] = 1;
  escaped_rmax_this_call = true;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "AmpDtAudit RmaxUndershoot→down dt>=0 (pre-ready): num=" << num
       << " dt=" << dt << " L=" << L_w3
       << " R " << r_old << " -> " << r_new
       << " ready=" << (ready_for_r_tune ? 1 : 0);
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
 }

 if(!ready_for_r_tune)
 {
  if(!escaped_rmax_this_call)
   ResistanceStatus[num] = (fabs(dt) > eps) ? 1 : 0;
 }
 else if(same_pattern && (fabs(dt) <= eps))
 {
  ResistanceStatus[num] = 0;
 }
 // Pathological peak/amp: |Initial-MaxAmp| huge — TipR damped-P drives R to Rmax.
 // Skip TipR update for a few hits; after kNoImproveResistanceLimit escapes with a
 // clamp-step toward Rmin (dt>0) / away (dt<0) so mid-band cannot stall forever.
 else if(fabs(dt) > kPathologicalAmpDt)
 {
  if(num < int(AmpDtSkipCount.size()))
   AmpDtSkipCount[static_cast<size_t>(num)]++;
  const int skip_n = (num < int(AmpDtSkipCount.size()))
   ? AmpDtSkipCount[static_cast<size_t>(num)] : 0;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "AmpDtAudit skip TipR update: num=" << num
       << " dt=" << dt
       << " initial=" << initial
       << " amp=" << amp
       << " r_old=" << r_old
       << " skip_n=" << skip_n
       << " ResistanceStatus=" << ResistanceStatus[num];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
  if(skip_n >= kNoImproveResistanceLimit)
  {
   const double step = std::max(kMidbandRminStep, kResistanceSettleRatio);
   double r_new = r_old;
   if(dt > 0.0)
    r_new = ClampResistance(num, r_old * (1.0 - step));
   else
    r_new = ClampResistance(num, r_old * (1.0 + step));
   ApplyComputedResistance(num, r_old, r_new, kResistanceAdjustGainDefault);
   if(num < int(AmpDtSkipCount.size()))
    AmpDtSkipCount[static_cast<size_t>(num)] = 0;
   if(num < int(NoImproveResistanceCount.size()))
    NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
   ResistanceStatus[num] = 1;
  }
 }
 // Do not stop on partial ampDt improvement: keep damped-P until |dt|<=eps
 // (or no-improve / Rmin escapes). The old "dt got smaller" settle left dend0
 // stuck with ampDt~1e-3 after a single R step.
 else if(fabs(dt) > eps)
 {
  if(num < int(AmpDtSkipCount.size()))
   AmpDtSkipCount[static_cast<size_t>(num)] = 0;
  double eff_gain = kResistanceAdjustGainDefault;
  double r_new = r_old;
  const double rmin = rmin_w3;
  const bool at_r_min = (r_old <= rmin * (1.0 + 1e-6));
  const int rmax_dwell = rmax_dwell_w3;
  // W1 E: TipR@Rmin with overshoot (dt<0) — must raise R.
  if(at_r_min && dt < -eps)
  {
   const double step = std::max(kMidbandRminStep, kResistanceSettleRatio);
   r_new = ClampResistance(num, r_old * (1.0 + step));
   ApplyComputedResistance(num, r_old, r_new, eff_gain);
   if(num < int(NoImproveResistanceCount.size()))
    NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
   ResistanceStatus[num] = 1;
  }
  // W3: leave prolonged ResistanceMax dwell only on undershoot (dt>=0).
  // Skip if W3e already stepped TipR this Finish (avoid double down-step).
  // Overshoot at Rmax is handled by W3d/W3f above (independent of ready).
  else if(!escaped_rmax_this_call
          && rmax_dwell >= kNoImproveResistanceLimit && r_old > rmin * (1.0 + 1e-6)
          && dt >= 0.0)
  {
   const double step = std::max(kMidbandRminStep, kResistanceSettleRatio);
   r_new = ClampResistance(num, r_old * (1.0 - step));
   ApplyComputedResistance(num, r_old, r_new, eff_gain);
   if(num < int(RmaxDwellCount.size()))
    RmaxDwellCount[static_cast<size_t>(num)] = 0;
   if(num < int(NoImproveResistanceCount.size()))
    NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
   ResistanceStatus[num] = 1;
   if(EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "AmpDtAudit RmaxDwell→down dt>=0: num=" << num
        << " dt=" << dt
        << " R " << r_old << " -> " << r_new;
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
   }
  }
  else if(escaped_rmax_this_call)
  {
   // W3d/W3e/W3f already handled TipR@Rmax this call; skip R steps.
  }
  else
  {
  const bool midband_walk = (!DisableMidbandWalkToRmin.GetData())
   && (r_old > rmin * (1.0 + 1e-6))
   && (fabs(dt) <= kAmpOscillationBand);
  if(midband_walk)
  {
   // Preserve error direction: never force Rmin on overshoot (dt<0).
   // Do NOT reset NoImprove here — fs25 mid-band sign-flip + reset left TipR
   // oscillating ~3e7 forever; accumulate then floor to Rmin when dt>=0.
   if(num < int(NoImproveResistanceCount.size()))
    NoImproveResistanceCount[static_cast<size_t>(num)]++;
   const int mid_n = (num < int(NoImproveResistanceCount.size()))
    ? NoImproveResistanceCount[static_cast<size_t>(num)] : 0;
   const double step = std::max(kMidbandRminStep, kResistanceSettleRatio);
   if(dt >= 0.0 && mid_n >= kNoImproveResistanceLimit)
    r_new = ClampResistance(num, rmin); // CanonRmin floor when amp already near
   else if(dt >= 0.0)
    r_new = ClampResistance(num, r_old * (1.0 - step));
   else
    r_new = ClampResistance(num, r_old * (1.0 + step));
   ApplyComputedResistance(num, r_old, r_new, eff_gain);
   if(dt >= 0.0 && mid_n >= kNoImproveResistanceLimit
      && num < int(NoImproveResistanceCount.size()))
    NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
   ResistanceStatus[num] = 1;
   if(EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "AmpDtAudit midband→step: num=" << num
        << " dt=" << dt
        << " mid_n=" << mid_n
        << " R " << r_old << " -> " << r_new;
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
   }
  }
  else if(amp > kMinMeasurableSomaAmp && initial > 0.0)
   r_new = ComputeDampedTipResistance(num, r_old, amp, initial, dt, eff_gain);
  else
  {
   eff_gain = (ResistanceAdjustGain.GetData() > 0.0)
    ? ResistanceAdjustGain.GetData() : kResistanceAdjustGainDefault;
   if(dt > 0.0)
    r_new = ClampResistance(num, r_old * (1.0 - 0.15 * eff_gain));
   else
    r_new = ClampResistance(num, r_old * (1.0 + 0.15 * eff_gain));
  }
  
  if(!midband_walk)
  {
  // Near the target, damped-P steps shrink below settle ratio and ampDt can
  // freeze just above eps (seen: dend2 stuck at ~6e-6). Force a minimal R step.
  if(r_old > 0.0 && fabs(r_new - r_old) < kResistanceSettleRatio * r_old)
  {
   if(dt > 0.0)
    r_new = ClampResistance(num, r_old * (1.0 - kResistanceSettleRatio));
   else
    r_new = ClampResistance(num, r_old * (1.0 + kResistanceSettleRatio));
  }
  
  const double prev_res_dt = ResistanceDifference[num];
  ApplyComputedResistance(num, r_old, r_new, eff_gain);
  // Tiny ΔR near the target still needs to reach the tip synapse; settle-ratio
  // alone left ResistanceStatus=0 and froze ampDt just above eps.
  if(fabs(dt) > eps)
   ResistanceStatus[num] = 1;
  
  if(num < int(NoImproveResistanceCount.size()))
  {
   // Near eps, |dt| 1.16e-5↔1.30e-5 used to reset the counter every other
   // iter (PSI k=0.5 GUI). Far from target, a slow crawl (0.07→0.065) must
   // NOT freeze R — that blocked k=2 after coincident pulses raised amp.
   const bool reached_eps = (fabs(dt) <= eps);
   const bool near_target = (fabs(dt) <= kAmpOscillationBand)
    || (fabs(prev_res_dt) <= kAmpOscillationBand);
   const bool meaningful_drop = (fabs(prev_res_dt) > eps)
    && (fabs(dt) < 0.5 * fabs(prev_res_dt));
   const bool any_drop = (fabs(dt) < fabs(prev_res_dt));
   if(reached_eps || meaningful_drop || (!near_target && any_drop))
    NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
   else if(ResistanceStatus[num])
    NoImproveResistanceCount[static_cast<size_t>(num)]++;
   // W2 B1: NoImprove>=limit must not freeze Status=0 while R>Rmin.
   // Keep error direction: dt>0 → lower R, dt<0 → raise R.
   if(NoImproveResistanceCount[static_cast<size_t>(num)] >= kNoImproveResistanceLimit)
   {
    if(r_old > rmin * (1.0 + 1e-6))
    {
     const double step = std::max(kMidbandRminStep, kResistanceSettleRatio);
     double r_force = r_old;
     if(dt >= 0.0)
      r_force = ClampResistance(num, r_old * (1.0 - step));
     else
      r_force = ClampResistance(num, r_old * (1.0 + step));
     ApplyComputedResistance(num, r_old, r_force, eff_gain);
     NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
     ResistanceStatus[num] = 1;
     if(EnableDebug.GetData() && RDK::GetLogger())
     {
      std::ostringstream oss;
      oss << "AmpDtAudit NoImprove→step: num=" << num
          << " dt=" << dt
          << " R " << r_old << " -> " << r_force;
      RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
     }
    }
    else
     ResistanceStatus[num] = 0;
   }
  }
  } // !midband_walk
  } // !rmax_dwell recovery
  
  if(num < int(PrevAmpError.size()))
   PrevAmpError[static_cast<size_t>(num)] = dt;
 }
 else
  ResistanceStatus[num] = 0;
 
 ResistanceDifference[num] = dt;
 SynapseStatus[num] = 0;
 restore_dend_status();
 return true;
}

/// Latch the diagnostic resistance freeze after global sync is first observed.
bool NNeuronTimeLearner::ShouldFreezeTipResistanceAfterFirstSync(void)
{
 if(!FreezeTipResistanceAfterFirstSync.GetData())
  return false;
 if(!TipResistanceFrozenAfterSync.GetData() && AllDendritesSynced())
  TipResistanceFrozenAfterSync = true;
 return TipResistanceFrozenAfterSync.GetData();
}

/// Apply pending ResistanceStatus change
bool NNeuronTimeLearner::ApplySynapseResistanceChange(int num)
{
 if(num < 0 || num >= int(ResistanceStatus.size()) || !ResistanceStatus[num])
  return true;
 if(!Neuron)
  return true;
 double r = SynapseResistanceBase.GetData();
 if(num < int(TipSynapseResistance.size()))
  r = TipSynapseResistance[static_cast<size_t>(num)];
 SetTipSynapseResistanceOnComponent(num, r);
 ResistanceStatus[num] = 0;
 Neuron->Reset();
 return true;
}

/// Compute PeakRel and DelayFromPulse from measurements
void NNeuronTimeLearner::ComputePeakRelAndDelay(void)
{
 TimeLearner::Legacy::ComputePeakTimes(NumInputDendrite.GetData(), FirstImpulseTime,
  SomaPeakValid, TimeOfMaxIterSomaAmp, ExpectedPulseRelTimes, PeakRel, DelayFromPulse);
}

/// Choose ActiveDendrite / ActivePulseIndex for this burst
int NNeuronTimeLearner::SelectActiveDendrite() const
{
 const int n = NumInputDendrite.GetData();
 if(n < 2)
  return 0;
 // CountIteration 0 is the bootstrap snapshot pack; training rounds start at 1.
 const int round = (CountIteration > 0) ? (CountIteration - 1) : 0;
 return round % (n - 1);
}

/// Save current PeakRel/Delay as Prev* snapshot
void NNeuronTimeLearner::CommitPrevPeakSnapshot(void)
{
 const int n = NumInputDendrite.GetData();
 if(int(PrevPeakRel.size()) != n)
  PrevPeakRel.assign(static_cast<size_t>(n), 0.0);
 if(int(PrevDelayFromPulse.size()) != n)
  PrevDelayFromPulse.assign(static_cast<size_t>(n), 0.0);
 if(int(PrevPeakValid.size()) != n)
  PrevPeakValid.assign(static_cast<size_t>(n), false);
 
 for(int i = 0; i < n; ++i)
 {
  const bool valid = (i < int(SomaPeakValid.size())) && SomaPeakValid[static_cast<size_t>(i)];
  PrevPeakValid[static_cast<size_t>(i)] = valid;
  PrevPeakRel[static_cast<size_t>(i)] =
   (i < int(PeakRel.size())) ? PeakRel[static_cast<size_t>(i)] : 0.0;
  PrevDelayFromPulse[static_cast<size_t>(i)] =
   (i < int(DelayFromPulse.size())) ? DelayFromPulse[static_cast<size_t>(i)] : 0.0;
 }
 // Empty bursts must not unlock length training (synthetic growth on amp=0).
 const int ref = n - 1;
 HasPrevPeakSnapshot = (ref >= 0)
  && (ref < int(PrevPeakValid.size()))
  && PrevPeakValid[static_cast<size_t>(ref)];
}

/// Refresh DendLastAbsDt from prev-burst anchor
void NNeuronTimeLearner::RefreshDendLastAbsDtFromPrevAnchor(void)
{
 const int n = NumInputDendrite.GetData();
 const int ref = n - 1;
 if(n < 2 || !HasPrevPeakSnapshot)
  return;
 if(ref < 0 || ref >= int(PrevPeakValid.size()) || !PrevPeakValid[static_cast<size_t>(ref)])
  return;
 if(int(DendLastAbsDt.size()) != n)
  DendLastAbsDt.assign(static_cast<size_t>(n), IterationGap.GetData() + 0.001);
 
 const double tol = SyncTolerance.GetData();
 for(int i = 0; i < n - 1; ++i)
 {
  const double expected_k = (i < int(ExpectedPulseRelTimes.size()))
   ? ExpectedPulseRelTimes[static_cast<size_t>(i)] : 0.0;
  const double needed = PrevPeakRel[static_cast<size_t>(ref)] - expected_k;
  const double delay_meas = (i < int(DelayFromPulse.size()))
   ? DelayFromPulse[static_cast<size_t>(i)] : 0.0;
  const bool peak_valid = (i < int(SomaPeakValid.size())) && SomaPeakValid[static_cast<size_t>(i)];
  const double delay_use = peak_valid
   ? DelayUseOf(i, expected_k, delay_meas)
   : DelayLenOf(i);
  const double abs_dt = fabs(needed - delay_use);
  DendLastAbsDt[static_cast<size_t>(i)] = abs_dt;
  // Invalid/dead tip: length judged by cable model — mark best-effort so Done
  // does not wait for ActiveDendrite to rotate onto this dendrite.
  if(!peak_valid && abs_dt <= tol && i < int(DendBestEffortSynced.size()))
   DendBestEffortSynced[static_cast<size_t>(i)] = true;
 }
}


// --------------------------
// SyncCapacitanceTrim
// --------------------------
double NNeuronTimeLearner::ClassCapacitance(void) const
{
 if(Neuron && Neuron->MembraneCapacity.GetData() > 0.0)
  return Neuron->MembraneCapacity.GetData();
 return 0.0;
}

std::string NNeuronTimeLearner::DendriteCapacitanceAuditString(void) const
{
 std::ostringstream oss;
 const std::vector<double> &caps = DendriteCapacitance.GetData();
 for(size_t i = 0; i < caps.size(); ++i)
 {
  if(i) oss << ',';
  oss << caps[i];
 }
 return oss.str();
}

bool NNeuronTimeLearner::ApplyDendriteCapacitances(void)
{
 CapApplyPending = false;
 if(SyncCapacitanceTrim.GetData() <= 0 || !Neuron)
  return false;
 const std::vector<double> &caps = DendriteCapacitance.GetData();
 if(caps.empty())
  return false;
 int applied = 0;
 const size_t nd = std::min(caps.size(), DendriteLength.GetData().size());
 for(size_t i = 0; i < nd; ++i)
 {
  const double ck = caps[i];
  if(ck <= 0.0)
   continue;
  for(int seg = 1; seg <= DendriteLength[i]; ++seg)
  {
   UEPtr<NPulseMembrane> mem = Neuron->GetComponentL<NPulseMembrane>(
    MakeLearnerDendriteName(int(i) + 1, seg), true);
   if(!mem)
    continue;
   const char *names[2] = {"ExcChannel", "InhChannel"};
   for(int k = 0; k < 2; ++k)
   {
    UEPtr<UContainer> cc = mem->GetComponent(names[k], true);
    NPulseChannel *ch = dynamic_cast<NPulseChannel*>((UContainer*)cc);
    if(ch && ch->Capacity.GetData() != ck)
    {
     ch->Capacity = ck;
     ++applied;
    }
   }
  }
 }
 if(applied > 0 && EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "SyncCapacitanceTrim: apply channels=" << applied
      << " caps=[" << DendriteCapacitanceAuditString() << "]";
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 return true;
}

void NNeuronTimeLearner::TrimSyncCapacitances(const std::vector<int> &lengths_before, bool norm_changed)
{
 if(SyncCapacitanceTrim.GetData() <= 0 || !Neuron || !IsNeedToTrain.GetData())
  return;
 if(TrainingPhase.GetData() != kPhaseSync || norm_changed)
  return;
 const int n = NumInputDendrite.GetData();
 const int ref = n - 1;
 if(n < 2 || !HasPrevPeakSnapshot || ref >= int(PrevPeakValid.size())
    || !PrevPeakValid[static_cast<size_t>(ref)] || ref >= int(PrevPeakRel.size()))
  return;
 const double c0 = ClassCapacitance();
 if(c0 <= 0.0)
  return;
 std::vector<double> caps = DendriteCapacitance.GetData();
 if(int(caps.size()) != n)
  caps.resize(static_cast<size_t>(n), c0);
 for(size_t i = 0; i < caps.size(); ++i)
  if(caps[i] <= 0.0)
   caps[i] = c0;
 if(int(CapTrimSteps.size()) != n)
  CapTrimSteps.assign(static_cast<size_t>(n), 0);
 if(int(CapTrimDelayShift.size()) != n)
  CapTrimDelayShift.assign(static_cast<size_t>(n), 0.0);
 const double tol_sync = SyncTolerance.GetData();
 const double trim_tol = SyncCapTrimTolerance.GetData();
 const double max_rel = std::max(0.0, SyncCapTrimMaxRel.GetData());
 const double min_tau = SyncCapTrimMinTau.GetData();
 const double gain = (SyncCapTrimGain.GetData() > 0.0) ? SyncCapTrimGain.GetData() : 1.0;
 const int max_steps = SyncCapTrimMaxSteps.GetData();
 const double sentinel = IterationGap.GetData() + 0.001;
 bool any = false;
 bool caps_changed = (DendriteCapacitance.GetData() != caps);
 for(int i = 0; i < n - 1; ++i)
 {
  if(i >= int(DendriteLength.size()) || DendriteLength[i] <= 1)
   continue;
  const int len = DendriteLength[i];
  if(i < int(lengths_before.size()) && lengths_before[static_cast<size_t>(i)] != len)
   continue;
  if(i >= int(SomaPeakValid.size()) || !SomaPeakValid[static_cast<size_t>(i)])
   continue;
  if(i >= int(DendLastAbsDt.size()) || DendLastAbsDt[static_cast<size_t>(i)] > tol_sync)
   continue;
  if(CapTrimSteps[static_cast<size_t>(i)] >= max_steps)
   continue;
  const double expected_k = (i < int(ExpectedPulseRelTimes.size()))
   ? ExpectedPulseRelTimes[static_cast<size_t>(i)] : 0.0;
  const double needed = PrevPeakRel[static_cast<size_t>(ref)] - expected_k;
  const double delay_meas = (i < int(DelayFromPulse.size()))
   ? DelayFromPulse[static_cast<size_t>(i)] : 0.0;
  const double err = needed - delay_meas; // >0: arrives early, needs more delay
  if(fabs(err) <= trim_tol)
   continue;
  UEPtr<NPulseMembrane> mem = Neuron->GetComponentL<NPulseMembrane>(
   MakeLearnerDendriteName(i + 1, 1), true);
  if(!mem)
   continue;
  UEPtr<UContainer> cc = mem->GetComponent("ExcChannel", true);
  NPulseChannel *ch = dynamic_cast<NPulseChannel*>((UContainer*)cc);
  if(!ch)
   continue;
  double r = ch->Resistance.GetData();
  if(ch->RestingResistance.GetData() > 0.0)
   r = std::min(r, ch->RestingResistance.GetData());
  if(r <= 0.0)
   continue;
  const double step = (ch->TimeStep > 0) ? 1.0 / double(ch->TimeStep) : 0.0;
  const double tau_floor = std::max(min_tau, step * 1.000001);
  const double c_lo = std::max(c0 * (1.0 - max_rel), tau_floor / r);
  const double c_hi = c0 * (1.0 + max_rel);
  CapTrimSteps[static_cast<size_t>(i)]++;
  const double c_old = caps[static_cast<size_t>(i)];
  double c_new = c_old + gain * err / double(len - 1) / r;
  if(c_lo > c_hi)
   c_new = c_old;
  else
   c_new = std::min(c_hi, std::max(c_lo, c_new));
  if(RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "SyncCapacitanceTrim: num=" << i << " iter=" << CountIteration
       << " L=" << len << " err=" << err << " C_old=" << c_old << " C_new=" << c_new
       << " C0=" << c0 << " R=" << r << " tau=" << r * c_new
       << " lo=" << c_lo << " hi=" << c_hi
       << " step=" << CapTrimSteps[static_cast<size_t>(i)];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
  if(fabs(c_new - c_old) <= 1e-6 * c0)
   continue;
  caps[static_cast<size_t>(i)] = c_new;
  CapTrimDelayShift[static_cast<size_t>(i)] = r * (c_new - c0);
  DendLastAbsDt[static_cast<size_t>(i)] = sentinel;
  SyncCapTrimCount = SyncCapTrimCount.GetData() + 1;
  any = true;
 }
 if(any || caps_changed)
 {
  DendriteCapacitance = caps;
  ApplyDendriteCapacitances();
 }
}

/// Cable-model delay for dendrite/pulse num (sec)
double NNeuronTimeLearner::DelayLenOf(int num) const
{
 if(num < 0 || num >= int(DendriteLength.size()) || DendriteLength[num] <= 1)
  return 0.0;
 double est = EstDelayPerSeg.GetData();
 // SyncCapacitanceTrim: keep the cable model consistent with trimmed C_k.
 if(SyncCapacitanceTrim.GetData() > 0 && num < int(CapTrimDelayShift.size()))
  est += CapTrimDelayShift[static_cast<size_t>(num)];
 return (DendriteLength[num] - 1) * est;
}

/// Prefer DelayFromPulse when it agrees with cable model; else delay_len
double NNeuronTimeLearner::DelayUseOf(int num, double expected_k, double delay_meas) const
{
 const bool peak_valid = (num < int(SomaPeakValid.size())) && SomaPeakValid[static_cast<size_t>(num)];
 const double peak_meas = (num < int(PeakRel.size())) ? PeakRel[static_cast<size_t>(num)] : 0.0;
 return TimeLearner::Legacy::ChooseDelay(DelayLenOf(num), delay_meas, peak_valid,
  peak_meas, expected_k, SyncTolerance.GetData(), DelayAgreeMarginMin.GetData());
}

/// Resolve DatasetMatrix child generator
NPulseGeneratorTransit* NNeuronTimeLearner::GetDatasetGenerator(void)
{
 if(!Dataset)
  return 0;
 if(!Dataset->Generators.empty() && Dataset->Generators[0])
  return Dataset->Generators[0];
 return Dataset->GetComponentL<NPulseGeneratorTransit>("Generator1", true).Get();
}

/// Link one tip synapse Input to Dataset generator Output
bool NNeuronTimeLearner::LinkSynapseToDataset(NPulseSynapseCommon *synapse)
{
 if(!synapse)
  return false;
 const std::string gen_path = DatasetGeneratorPath();
 // Clear incoming Input attachment (DisconnectAll("Input") only clears outgoing
 // RelatedConnectors and does not DetachFrom the Input property).
 synapse->Input.DetachFrom();
 synapse->DisconnectAllItems();
 const bool ok = CreateLink(gen_path, "Output", synapse->GetLongName(this), "Input", -1, true);
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "LinkSynapseToDataset: " << gen_path << ".Output -> "
      << synapse->GetLongName(this) << ".Input ok=" << (ok ? 1 : 0)
      << " connected=" << (synapse->Input.IsConnected() ? 1 : 0);
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 return ok;
}

/// Relink all tip synapses on dendrite/pulse to Dataset
bool NNeuronTimeLearner::RelinkDendriteSynapsesToDataset(int dendrite_index0)
{
 if(!Neuron || dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite)
  return true;
 const int tip_seg = DendriteLength[dendrite_index0];
 UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>(
  MakeLearnerDendriteName(dendrite_index0 + 1, tip_seg), true);
 if(!dendrite)
  return false;
 const int nsyn = IsParametricNormalization() ? 1 : NumSynapse[dendrite_index0];
 NPulseGeneratorTransit *generator = GetDatasetGenerator();
 if(!generator)
  return false;
 // Growth retains existing membranes, including every former distal tip.
 // Detaching segment1 alone leaves the later tips (9,17,...) driven as well.
 // Inspect the actual children so loaded/allocated parts cannot retain an
 // obsolete owned stimulus input. Do not disconnect unrelated inputs, the
 // synapse's outputs/internal links or the generator's other listeners.
 std::vector<std::string> target_names;
 for(int k = 1; k <= nsyn; ++k)
  target_names.push_back(std::string("ExcSynapse") + sntoa(k));
 std::vector<NameT> membrane_names;
 Neuron->GetComponentsList(membrane_names);
 const std::string prefix = std::string("Dendrite") + sntoa(dendrite_index0 + 1) + "_";
 for(const auto &name : membrane_names)
 {
  if(name.compare(0, prefix.size(), prefix) != 0)
   continue;
  UEPtr<NPulseMembrane> membrane = Neuron->GetComponentL<NPulseMembrane>(name, true);
  if(!membrane)
   continue;
  std::vector<NameT> synapse_names;
  membrane->GetComponentsList(synapse_names);
  for(const auto &synapse_name : synapse_names)
  {
   if(synapse_name.compare(0, 10, "ExcSynapse") != 0)
    continue;
   const bool target = membrane.Get() == dendrite.Get()
    && std::find(target_names.begin(), target_names.end(), synapse_name) != target_names.end();
   if(target)
    continue;
   UEPtr<NPulseSynapseCommon> old = membrane->GetComponentL<NPulseSynapseCommon>(synapse_name, true);
   if(!old)
    continue;
   const auto sources = old->Input.GetDataSources();
   if(sources.size() != 1 || sources.front() != &generator->Output)
    continue;
   BreakLink(DatasetGeneratorPath(), "Output", old->GetLongName(this), "Input", -1);
   old->Input.DetachFrom();
   // A detached matrix retains its last copied value; it must not become a
   // constant stimulus if the previous attachment was removed while high.
   old->Input.Assign(1, 1, 0.);
  }
 }
 for(int k = 0; k < nsyn; k++)
 {
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
   std::string("ExcSynapse") + sntoa(k + 1), true);
  if(!synapse)
   return false;
  if(k == 0 && IsParametricNormalization())
  {
   double r = SynapseResistanceBase.GetData();
   if(dendrite_index0 < int(TipSynapseResistance.size()))
    r = TipSynapseResistance[static_cast<size_t>(dendrite_index0)];
   if(r <= 0.0)
    r = kSynapseResistanceBioDefault;
   synapse->Resistance = ClampResistance(dendrite_index0, r);
  }
  else if(k != 0)
   synapse->Resistance = SynapseResistanceStep;
  if(!LinkSynapseToDataset(synapse))
   return false;
  if(!synapse->Input.IsConnected())
   return false;
 }
 WireAllInhForDendrite(dendrite_index0, true);
 return true;
}

int NNeuronTimeLearner::InhHeadroomSegments(void) const
{
 int extra = 0;
 if(EnableNextSegmentInhibition.GetData())
  extra = std::max(extra, 1);
 if(EnableSegExcInh.GetData())
 {
  const int d = SegExcInhDelta.GetData();
  if(d > 0)
   extra = std::max(extra, d);
 }
 return extra;
}

std::vector<int> NNeuronTimeLearner::DendritePartsWithInhHeadroom(void) const
{
 std::vector<int> parts;
 parts.reserve(static_cast<size_t>(NumInputDendrite.GetData()));
 const int extra = InhHeadroomSegments();
 for(int i = 0; i < NumInputDendrite.GetData(); ++i)
 {
  int L = (i < int(DendriteLength.size())) ? DendriteLength[static_cast<size_t>(i)] : 1;
  if(L < 1)
   L = 1;
  parts.push_back(L + extra);
 }
 return parts;
}

bool NNeuronTimeLearner::EnsureInhSynapseOnSegment(int dendrite_index1, int segment_index1, double resistance)
{
 if(!Neuron || dendrite_index1 < 1 || segment_index1 < 1)
  return false;
 UEPtr<NPulseMembrane> membr = Neuron->GetComponentL<NPulseMembrane>(
  MakeLearnerDendriteName(dendrite_index1, segment_index1), true);
 if(!membr)
  return false;
 if(int(membr->NumInhibitorySynapses) != 1)
 {
  membr->NumInhibitorySynapses = 1;
  membr->Build();
 }
 if(!membr->GetActivity())
  membr->SetActivity(true);
 if(!membr->IsInit())
  membr->Init();
 NPulseSynapseCommon *inh = membr->GetComponentL<NPulseSynapseCommon>(
  std::string("InhSynapse1"), true);
 if(!inh)
  return false;
 inh->Type = 1.0;
 double r = resistance;
 if(r <= 0.0)
  r = SynapseResistanceBase.GetData();
 if(r <= 0.0)
  r = kSynapseResistanceBioDefault;
 inh->Resistance = ClampResistance(dendrite_index1 - 1, r);
 return true;
}

bool NNeuronTimeLearner::RelinkNextSegInhToDataset(int dendrite_index0, bool wire_now)
{
 if(!EnableNextSegmentInhibition.GetData())
  return true;
 if(!Neuron || dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite)
  return false;
 const int tip = DendriteLength[static_cast<size_t>(dendrite_index0)];
 const int inh_seg = tip + 1;
 double r = SynapseResistanceBase.GetData();
 if(dendrite_index0 < int(TipSynapseResistance.size()) && TipSynapseResistance[static_cast<size_t>(dendrite_index0)] > 0.0)
  r = TipSynapseResistance[static_cast<size_t>(dendrite_index0)];
 if(!EnsureInhSynapseOnSegment(dendrite_index0 + 1, inh_seg, r))
  return false;
 if(!wire_now)
  return true;
 NPulseSynapseCommon *inh = Neuron->GetComponentL<NPulseSynapseCommon>(
  MakeLearnerInhSynapsePath(dendrite_index0 + 1, inh_seg, 1), true);
 if(!inh)
  return false;
 if(!LinkSynapseToDataset(inh))
  return false;
 return inh->Input.IsConnected();
}

bool NNeuronTimeLearner::EnsureSegExcInhOnDendrite(int dendrite_index0, bool wire_now)
{
 if(!EnableSegExcInh.GetData())
  return true;
 if(!Neuron || dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite)
  return false;
 const int tip = DendriteLength[static_cast<size_t>(dendrite_index0)];
 int d = SegExcInhDelta.GetData();
 if(d < 1)
  d = 1;
 const int inh_seg = tip + d;
 double exc_r = SynapseResistanceBase.GetData();
 if(dendrite_index0 < int(TipSynapseResistance.size()) && TipSynapseResistance[static_cast<size_t>(dendrite_index0)] > 0.0)
  exc_r = TipSynapseResistance[static_cast<size_t>(dendrite_index0)];
 double alpha = SegExcInhAlpha.GetData();
 if(alpha < 1.0e-12)
  alpha = 1.0e-12;
 const double inh_r = exc_r / alpha;
 if(!EnsureInhSynapseOnSegment(dendrite_index0 + 1, inh_seg, inh_r))
  return false;
 if(!wire_now)
  return true;
 NPulseSynapseCommon *inh = Neuron->GetComponentL<NPulseSynapseCommon>(
  MakeLearnerInhSynapsePath(dendrite_index0 + 1, inh_seg, 1), true);
 if(!inh)
  return false;
 if(!LinkSynapseToDataset(inh))
  return false;
 return inh->Input.IsConnected();
}

void NNeuronTimeLearner::ClearGeneratorLinksToInhOnDendrite(int dendrite_index0)
{
 if(!Neuron || dendrite_index0 < 0 || dendrite_index0 >= NumInputDendrite)
  return;
 const int tip = (dendrite_index0 < int(DendriteLength.size()))
  ? DendriteLength[static_cast<size_t>(dendrite_index0)] : 1;
 const int scan_max = tip + InhHeadroomSegments() + 2;
 for(int seg = 1; seg <= scan_max; ++seg)
 {
  NPulseSynapseCommon *inh = Neuron->GetComponentL<NPulseSynapseCommon>(
   MakeLearnerInhSynapsePath(dendrite_index0 + 1, seg, 1), true);
  if(!inh)
   continue;
  inh->Input.DetachFrom();
  inh->DisconnectAllItems();
 }
}

void NNeuronTimeLearner::WireAllInhForDendrite(int dendrite_index0, bool wire_now)
{
 if(!EnableNextSegmentInhibition.GetData() && !EnableSegExcInh.GetData())
  return;
 ClearGeneratorLinksToInhOnDendrite(dendrite_index0);
 if(EnableSegExcInh.GetData())
  EnsureSegExcInhOnDendrite(dendrite_index0, wire_now);
 const bool skip_nextseg = EnableSegExcInh.GetData() && (SegExcInhDelta.GetData() == 1);
 if(EnableNextSegmentInhibition.GetData() && !skip_nextseg)
  RelinkNextSegInhToDataset(dendrite_index0, wire_now);
}

void NNeuronTimeLearner::EnsureInhSynapsesForAllTips(void)
{
 if(!Neuron)
  return;
 for(int d = 0; d < NumInputDendrite.GetData(); ++d)
  WireAllInhForDendrite(d, false);
}

/// Align Dataset MaxSpikes / dims with NumInputDendrite
void NNeuronTimeLearner::SyncDatasetDimsFromDendrites(void)
{
 if(!Dataset)
  return;
 if(!IsNeedToTrain.GetData())
  return;
 Dataset->PulseGeneratorClassName = PulseGeneratorClassName;
 if(Dataset->NumFeatures != 1)
  Dataset->SetNumFeatures(1);
 if(Dataset->NumSamples != 1)
  Dataset->SetNumSamples(1);
 if(Dataset->MaxSpikesPerFeature != NumInputDendrite)
  Dataset->SetMaxSpikesPerFeature(NumInputDendrite);
 Dataset->Delay = EffectiveDatasetDelaySec();
 Dataset->AdvanceSampleAfterBurst = false;
 Dataset->StateGeneration = 2;
}

/// Push InputPattern (or override) into DatasetMatrix
bool NNeuronTimeLearner::SyncInputPatternToDataset(const MDMatrix<double> *pattern_override)
{
 if(!Dataset)
  return true;
 const bool post_tune = (TrainingPhase.GetData() == kPhasePostTune)
  && !PostTrainTuneComplete.GetData();
 if(!IsNeedToTrain.GetData() && !post_tune)
  return true;
 
 SyncDatasetDimsFromDendrites();
 
 MDMatrix<double> matrix = pattern_override ? *pattern_override : InputPattern.GetData();
 const int n = NumInputDendrite.GetData();
 if(matrix.GetRows() != n || matrix.GetCols() != 1)
  matrix.Resize(n, 1, 0.0);
 
 // SetMatrixData stores payload and validates dims against MaxSpikesPerFeature.
 if(!Dataset->SetMatrixData(matrix))
  return false;
 
 if(Dataset->MatrixClasses.GetRows() != 1 || Dataset->MatrixClasses.GetCols() != 1)
  Dataset->MatrixClasses.Resize(1, 1, 0);
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "SyncInputPatternToDataset: trainer InputPattern -> DatasetMatrix.MatrixData rows="
      << Dataset->MatrixData.GetRows() << " cols=" << Dataset->MatrixData.GetCols()
      << " values=[";
  for(int i = 0; i < n && i < Dataset->MatrixData.GetRows(); ++i)
  {
   if(i) oss << ',';
   oss << Dataset->MatrixData(i, 0);
  }
  oss << "]";
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 return true;
}


// --------------------------
// Constructors and destructors
// --------------------------

NNeuronTimeLearner::NNeuronTimeLearner(void):
 ControllerVersion("ControllerVersion",this,&NNeuronTimeLearner::SetControllerVersion),
 ControllerConfiguration("ControllerConfiguration",this,&NNeuronTimeLearner::SetControllerConfiguration),
 ConfiguredModelInitialized("ConfiguredModelInitialized",this),
 StructureBuildMode("StructureBuildMode",this,&NNeuronTimeLearner::SetStructureBuildMode),
 PulseGeneratorClassName("PulseGeneratorClassName",this,&NNeuronTimeLearner::SetPulseGeneratorClassName),
 NeuronClassName("NeuronClassName",this,&NNeuronTimeLearner::SetNeuronClassName),
 SynapseClassName("SynapseClassName",this,&NNeuronTimeLearner::SetSynapseClassName),
 CalculateMode("CalculateMode",this, &NNeuronTimeLearner::SetCalculateMode),
 IsNeedToTrain("IsNeedToTrain",this,&NNeuronTimeLearner::SetIsNeedToTrain),
 Delay("Delay",this,&NNeuronTimeLearner::SetDelay),
 SpikesFrequency("SpikesFrequency",this,&NNeuronTimeLearner::SetSpikesFrequency),
 NumInputDendrite("NumInputDendrite",this,&NNeuronTimeLearner::SetNumInputDendrite),
 MaxDendriteLength("MaxDendriteLength",this,&NNeuronTimeLearner::SetMaxDendriteLength),
 InputPattern("InputPattern",this,&NNeuronTimeLearner::SetInputPattern),
 AdditionalInputPattern("AdditionalInputPattern",this,&NNeuronTimeLearner::SetAdditionalInputPattern),
 DendriteNeuronAmplitude("DendriteNeuronAmplitude",this),
 SomaNeuronAmplitude("SomaNeuronAmplitude",this),
 LTZThreshold("LTZThreshold",this,&NNeuronTimeLearner::SetLTZThreshold),
 FixedLTZThreshold("FixedLTZThreshold",this,&NNeuronTimeLearner::SetFixedLTZThreshold),
 TrainingLTZThreshold("TrainingLTZThreshold",this,&NNeuronTimeLearner::SetTrainingLTZThreshold),
 UseFixedLTZThreshold("UseFixedLTZThreshold",this,&NNeuronTimeLearner::SetUseFixedLTZThreshold),
 AutoCalibrateFixedLTZThreshold("AutoCalibrateFixedLTZThreshold",this,&NNeuronTimeLearner::SetAutoCalibrateFixedLTZThreshold),
 CalibrateLTZThresholdMode("CalibrateLTZThresholdMode",this,&NNeuronTimeLearner::SetCalibrateLTZThresholdMode),
 CalibrateLTZThresholdFraction("CalibrateLTZThresholdFraction",this,&NNeuronTimeLearner::SetCalibrateLTZThresholdFraction),
 CalibrateLTZThresholdMin("CalibrateLTZThresholdMin",this,&NNeuronTimeLearner::SetCalibrateLTZThresholdMin),
 CalibrateLTZThresholdMax("CalibrateLTZThresholdMax",this,&NNeuronTimeLearner::SetCalibrateLTZThresholdMax),
 CalibratedFixedLTZThreshold("CalibratedFixedLTZThreshold",this),
 Output("Output",this),
 AmpDtTrace("AmpDtTrace",this),
 TipSynapseResistanceTrace("TipSynapseResistanceTrace",this),
 ResistanceStatusTrace("ResistanceStatusTrace",this),
 NoImproveResistanceTrace("NoImproveResistanceTrace",this),
 EffectiveGainTrace("EffectiveGainTrace",this),
 DendriteLengthTrace("DendriteLengthTrace",this),
 LastAbsDtTrace("LastAbsDtTrace",this),
 StimulusIterTrace("StimulusIterTrace",this),
 SynapseResistanceStep("SynapseResistanceStep", this, &NNeuronTimeLearner::SetSynapseResistanceStep),
 NormalizationMode("NormalizationMode", this, &NNeuronTimeLearner::SetNormalizationMode),
 AcceptQuantizedAmpUnderTarget("AcceptQuantizedAmpUnderTarget", this),
 ResetNeuronBeforeTrainBurst("ResetNeuronBeforeTrainBurst", this),
 RminLengthTolFactor("RminLengthTolFactor", this),
 DisableMidbandWalkToRmin("DisableMidbandWalkToRmin", this),
 PreferConfiguredResistanceMinFloor("PreferConfiguredResistanceMinFloor", this),
 ConfiguredResistanceMin("ConfiguredResistanceMin", this),
 CorrectAttenuationGammaForTipR("CorrectAttenuationGammaForTipR", this),
 SynapseResistanceBase("SynapseResistanceBase", this, &NNeuronTimeLearner::SetSynapseResistanceBase),
 EnableNextSegmentInhibition("EnableNextSegmentInhibition", this),
 EnableSegExcInh("EnableSegExcInh", this),
 SegExcInhDelta("SegExcInhDelta", this),
 SegExcInhAlpha("SegExcInhAlpha", this),
 ResistanceMin("ResistanceMin", this),
 ResistanceMinRatio("ResistanceMinRatio", this),
 ResistanceMinByInput("ResistanceMinByInput", this),
 ResistanceMaxByInput("ResistanceMaxByInput", this),
 ResistanceMinRatioByInput("ResistanceMinRatioByInput", this),
ResistanceMax("ResistanceMax", this),
EnableRmaxLengthEscape("EnableRmaxLengthEscape", this),
 MaxSynapseToMembraneResistanceRatio("MaxSynapseToMembraneResistanceRatio", this,
  &NNeuronTimeLearner::SetMaxSynapseToMembraneResistanceRatio),
 AttenuationGamma("AttenuationGamma", this, &NNeuronTimeLearner::SetAttenuationGamma),
 AutoEstimateAttenuationGamma("AutoEstimateAttenuationGamma", this),
 FreezeTipResistanceAfterFirstSync("FreezeTipResistanceAfterFirstSync", this),
 TipResistanceFrozenAfterSync("TipResistanceFrozenAfterSync", this),
 ResyncAfterNormalization("ResyncAfterNormalization", this),
 ResyncAfterNormalizationCount("ResyncAfterNormalizationCount", this),
 SyncCapacitanceTrim("SyncCapacitanceTrim", this),
 SyncCapTrimTolerance("SyncCapTrimTolerance", this),
 SyncCapTrimMaxRel("SyncCapTrimMaxRel", this),
 SyncCapTrimMinTau("SyncCapTrimMinTau", this),
 SyncCapTrimGain("SyncCapTrimGain", this),
 SyncCapTrimMaxSteps("SyncCapTrimMaxSteps", this),
 DendriteCapacitance("DendriteCapacitance", this),
 SyncCapTrimCount("SyncCapTrimCount", this),
 ResistanceAdjustGain("ResistanceAdjustGain", this, &NNeuronTimeLearner::SetResistanceAdjustGain),
 TipSynapseResistance("TipSynapseResistance", this, &NNeuronTimeLearner::SetTipSynapseResistance),
 DendriteLength("DendriteLength", this, &NNeuronTimeLearner::SetDendriteLength),
 InitialSomaPotential("InitialSomaPotential", this, &NNeuronTimeLearner::SetInitialSomaPotential),
 NumSynapse("NumSynapse", this, &NNeuronTimeLearner::SetNumSynapse),
 IterationGap("IterationGap", this, &NNeuronTimeLearner::SetIterationGap),
 AutoScaleIterationGap("AutoScaleIterationGap", this),
 SyncTolerance("SyncTolerance", this, &NNeuronTimeLearner::SetSyncTolerance),
 PeakMeasureMargin("PeakMeasureMargin", this, &NNeuronTimeLearner::SetPeakMeasureMargin),
 DelayAgreeMarginMin("DelayAgreeMarginMin", this, &NNeuronTimeLearner::SetDelayAgreeMarginMin),
 EstDelayPerSeg("EstDelayPerSeg", this, &NNeuronTimeLearner::SetEstDelayPerSeg),
 TrainingPhase("TrainingPhase", this),
 TrainingFailureReason("TrainingFailureReason", this),
 ResetToUntrainedState("ResetToUntrainedState", this, &NNeuronTimeLearner::SetResetToUntrainedState),
 UseLoadedTipResistanceOnUntrainedReset("UseLoadedTipResistanceOnUntrainedReset", this),
 ExperimentNum("ExperimentNum", this, &NNeuronTimeLearner::SetExperimentNum),
 ExperimentMode("ExperimentMode", this, &NNeuronTimeLearner::SetExperimentMode),
 EnableDebug("EnableDebug", this, &NNeuronTimeLearner::SetEnableDebug),
 EnableTrainingAudit("EnableTrainingAudit", this),
 OverrideMembraneCapacity("OverrideMembraneCapacity", this),
 OverrideExcMembraneResistance("OverrideExcMembraneResistance", this),
 OverrideInhMembraneResistance("OverrideInhMembraneResistance", this),
 OverrideExcSynapseResistance("OverrideExcSynapseResistance", this),
 OverrideInhSynapseResistance("OverrideInhSynapseResistance", this),
 EnablePostTrainTuning("EnablePostTrainTuning", this),
 PostTrainTipResistanceMode("PostTrainTipResistanceMode", this),
 EnablePostTrainMidThreshold("EnablePostTrainMidThreshold", this),
 PostTrainMidMetric("PostTrainMidMetric", this),
 TipResistanceCanonFloor("TipResistanceCanonFloor", this),
 TipResistanceCanonLast("TipResistanceCanonLast", this),
 PostTrainSilentThreshold("PostTrainSilentThreshold", this),
 UseCandidateMidOnNonSeparableTest("UseCandidateMidOnNonSeparableTest", this),
 PostTrainSyntheticFoilCount("PostTrainSyntheticFoilCount", this),
 PostTrainTipSearchIters("PostTrainTipSearchIters", this),
 PostTrainTuneComplete("PostTrainTuneComplete", this),
 PostTuneResult("PostTuneResult", this)
{
 OldNumInputDendrite = 0;
 InitialSomaPotential.SetCheckEquals(false);
 TipSynapseResistance.SetCheckEquals(false);
 Dataset = NULL;
 Neuron = NULL;
 IsFirstFileStep = true;
 HasUntrainedSnapshot = false;
 HasLoadedInitialSomaPotential = false;
 HasLoadedTipSynapseResistance = false;
 FirstImpulseTime = 0.0;
 PrevFirstImpulseTime = -1.0;
 HasPrevIteration = false;
 PulseIndexInIter = 0;
 ActiveMeasureSoma = -1;
 PrevPulseCounter = 0;
 PrevGenOutput = 0.0;
 IterationActive = false;
 WaitingPeakAfterLastPulse = false;
 LastPulseTime = 0.0;
 HasPrevPeakSnapshot = false;
 ActiveDendrite = 0;
 EstDelayPerSeg = kDelayPerSegDefault;
 LastLengthDelta = 0;
 LastLengthDeltaDendrite = -1;
 IterMinLTZPotential = std::numeric_limits<double>::max();
 IterMaxLTZPotential = 0.0;
 IterLTZTrackingActive = false;
 LastSyncedMinLTZ = 0.0;
 LastSyncedMaxLTZ = 0.0;
 PostTunePatternIndex = 0;
 PostTuneSearchPass = 0;
 PostTuneSearchTip = 0;
 PostTuneSearchMult = 0;
 PostTuneBestGap = -1e300;
 PostTuneSearchReverted = false;
 PostTuneFreeRunActive = false;
 PostTuneInferenceMidPending = false;
 PostTuneInferenceMidDone = false;
 PostTuneLiveSomaMax = 0.0;
 PostTuneLastDatasetIter = -1;
 PostTuneFreeRunStartTime = -1.0;
 PostTuneHaveSavedMatrix = false;
 PostTuneRunInvalid = false;
 PostTuneRunTerminal = PostTrainTune::kResultNone;
 PostTuneResult = PostTrainTune::kResultNone;
 Stage0SepHave = false;
 Stage0SepTgt = std::numeric_limits<double>::quiet_NaN();
 Stage0SepMaxFoil = std::numeric_limits<double>::quiet_NaN();
 Stage0SepGap = std::numeric_limits<double>::quiet_NaN();
 Stage0SepMargin = std::numeric_limits<double>::quiet_NaN();
}


NNeuronTimeLearner::~NNeuronTimeLearner(void)
{
 InterruptNativePostTunePhase("learner_destroyed");
 OldNumInputDendrite = 0;
}

// --------------------------
// Parameter setters
// --------------------------

/// Set StructureBuildMode (0=no rebuild, 1=BuildStructure in ABuild)
bool NNeuronTimeLearner::SetControllerVersion(const int &value)
{
 if(value!=1 && value!=2)return false;
 if(NativeTrainingOwned && value!=ControllerVersion.GetData())return false;
 Ready=false;return true;
}
bool NNeuronTimeLearner::SetControllerConfiguration(const std::string &value)
{
 if(ConfiguredModelInitialized.GetData() && NativeModelDeclaration && value!=ControllerConfiguration.GetData())return false;
 if(TimeLearner::NativeTrainingIsActive(NativeTrainingControl))return false;
 Ready=false;return true;
}
void NNeuronTimeLearner::SetConfiguredNativeEvidenceSinks(TimeLearner::ConfiguredNativeEvidenceSinks sinks)
{
 if(TimeLearner::NativeTrainingIsActive(NativeTrainingControl))throw std::logic_error("configured_evidence_sink_change_during_training");
 NativeConfiguredSinks=std::move(sinks);
}

bool NNeuronTimeLearner::SetStructureBuildMode(const int &value)
{
 if(value > 0)
  Ready = false;
 return true;
}

/// Set DatasetMatrix / generator class name
bool NNeuronTimeLearner::SetPulseGeneratorClassName(const std::string &value)
{
 Ready = false;
 return true;
}

/// Set neuron class name
bool NNeuronTimeLearner::SetNeuronClassName(const std::string &value)
{
 if(NativeModelDeclaration && value!=NativeModelDeclaration->neuronClass)return false;
 Ready = false;
 return true;
}

/// Set synapse class name (reserved)
bool NNeuronTimeLearner::SetSynapseClassName(const std::string &value)
{
 Ready = false;
 return true;
}

/// Clear learned pattern / length / synapse info
bool NNeuronTimeLearner::ZeroingTrainingPattern(void)
{
 MDMatrix<double> zero;
 zero.Assign(NumInputDendrite, 1, 0.0);
 if(Neuron)
  Neuron->TrainingPattern = zero;
 
 MDMatrix<int> temp;
 temp.Assign(NumInputDendrite, 1, 1);
 if(Neuron)
 {
  Neuron->TrainingDendIndexes = temp;
  Neuron->TrainingSynapsisNum = temp;
 }
 return true;
}

/// Restore Untrained* snapshots onto live structure
bool NNeuronTimeLearner::ResetToUntrained(void)
{
 TipResistanceFrozenAfterSync.SetDataDirect(false);
 ResyncAfterNormalizationCount.SetDataDirect(0);
 SyncCapTrimCount.SetDataDirect(0);
 CapTrimSteps.clear();
 CapTrimDelayShift.clear();
 if(SyncCapacitanceTrim.GetData() > 0)
  DendriteCapacitance.SetDataDirect(std::vector<double>());
 CapApplyPending = true;
 const std::vector<double> loaded_tips = LoadedTipSynapseResistance;
 const bool use_loaded_tips = IsParametricNormalization()
  && UseLoadedTipResistanceOnUntrainedReset.GetData()
  && HasLoadedTipSynapseResistance
  && loaded_tips.size() == static_cast<size_t>(NumInputDendrite)
  && std::all_of(loaded_tips.begin(), loaded_tips.end(), [](double r)
     { return std::isfinite(r) && r > 0.0; });
 // Prefer a cold (L<=1) snapshot. StructTrain Parameters ship trained lengths
 // (49 41 25 1) + Initial — never restore that as "untrained".
 const bool snapshot_ok =
  HasUntrainedSnapshot && StructureLooksUntrained(UntrainedDendriteLength);
 
 if(snapshot_ok)
 {
  // SetDataDirect: avoid SetDendriteLength clearing HasUntrainedSnapshot.
  DendriteLength.SetDataDirect(UntrainedDendriteLength);
  NumSynapse.SetDataDirect(UntrainedNumSynapse);
  InitialSomaPotential.SetDataDirect(UntrainedInitialSomaPotential);
  if(UntrainedTipSynapseResistance.size() == static_cast<size_t>(NumInputDendrite))
   TipSynapseResistance.SetDataDirect(UntrainedTipSynapseResistance);
 }
 else
 {
  HasUntrainedSnapshot = false;
  DendriteLength.assign(NumInputDendrite, 1);
  NumSynapse.assign(NumInputDendrite, 1);
  InitialSomaPotential.assign(NumInputDendrite, 0.0);
  TipSynapseResistance.assign(NumInputDendrite, SynapseResistanceBase.GetData());
 }
 if(use_loaded_tips)
 {
  std::vector<double> tips = loaded_tips;
  for(int i = 0; i < NumInputDendrite; ++i)
   tips[static_cast<size_t>(i)] = ClampResistance(i, tips[static_cast<size_t>(i)]);
  TipSynapseResistance.SetDataDirect(tips);
 }
 // Prefer setter path for LTZ; SetDataDirect(true) alone left FixedLTZ on the
 // membrane and the neuron fired through the whole training run.
 TrainingPhase.SetDataDirect(kPhaseSync);
 TrainingFailureReason.SetDataDirect(kFailureNone);
 IsNeedToTrain.SetDataDirect(true);
 ApplyActiveLtzThreshold();
 OldDendriteLength = DendriteLength.GetData();
 DendStatus.assign(NumInputDendrite, 0);
 SynapseStatus.assign(NumInputDendrite, 0);
 ResistanceStatus.assign(NumInputDendrite, 0);
 ResistanceDifference.assign(NumInputDendrite, 0.0);
 PrevAmpError.assign(NumInputDendrite, 0.0);
 PrevResistanceRatio.assign(NumInputDendrite, 1.0);
 NoImproveResistanceCount.assign(NumInputDendrite, 0);
 AmpDtSkipCount.assign(NumInputDendrite, 0);
 RmaxDwellCount.assign(NumInputDendrite, 0);
 RmaxOvershootLengthGrow.assign(NumInputDendrite, false);
 RmaxOvershootLengthCooldown.assign(NumInputDendrite, 0);
 EffectiveResistanceGain.assign(NumInputDendrite, kResistanceAdjustGainDefault);
 if(AutoEstimateAttenuationGamma.GetData())
  AttenuationGamma = kAttenuationGammaAuto;
 if(IsParametricNormalization())
  EnforceParametricSynapseCount();
 MaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 TimeOfMaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 const double period = IterationGap.GetData() > 0.0 ? IterationGap.GetData() : 0.5;
 Dissynchronization.assign(NumInputDendrite, period);
 if(!Dissynchronization.empty())
  Dissynchronization[NumInputDendrite - 1] = 0.0;
 PrevDissynchronization = Dissynchronization;
 AmpDifference.assign(NumInputDendrite, 0.0);
 SomaPeakValid.assign(NumInputDendrite, false);
 PrevInputPattern.Assign(NumInputDendrite, 1, -1.0);
 CountIteration = 0;
 IsFirstBeat = true;
 IterationActive = false;
 HasPrevIteration = false;
 PulseIndexInIter = 0;
 ActiveMeasureSoma = -1;
 WaitingPeakAfterLastPulse = false;
 PrevPulseCounter = 0;
 PrevGenOutput = 0.0;
 PeakLocked.assign(NumInputDendrite, false);
 PeakSeen.assign(NumInputDendrite, false);
 ResizeSyncVectors(NumInputDendrite.GetData());
 CanChangeDendLength = true;
 
 if(Neuron)
 {
  MDMatrix<double> empty_pattern;
  MDMatrix<int> empty_int;
  empty_pattern.Resize(0, 0);
  empty_int.Resize(0, 0);
  Neuron->TrainingPattern = empty_pattern;
  Neuron->TrainingDendIndexes = empty_int;
  Neuron->TrainingSynapsisNum = empty_int;
 }
 
 Ready = false;
 const bool build_ok = BuildStructure();
 if(!build_ok)
  return false;
 AppendTrainingIterationAudit(DendriteLength.GetData(), "reset");
 return true;
}

/// Set active LTZone threshold on the neuron
bool NNeuronTimeLearner::SetLTZThreshold(const double &value)
{
 UEPtr<NPulseNeuron> n_in = GetComponentL<NPulseNeuron>(std::string("Neuron"),true);
 if(!n_in)
  return true;
 
 UEPtr<NLTZone> ltzone = n_in->GetComponentL<NLTZone>("LTZone");
 if(!ltzone)
  return true;
 
 ltzone->Threshold = value;
 if(fabs(value - FixedLTZThreshold) > 0.000001)
 {
  UseFixedLTZThreshold = false;
 }
 return true;
}

/// Raise/clear training flag; applies Training/Fixed LTZ threshold
bool NNeuronTimeLearner::SetIsNeedToTrain(const bool &value)
{
 if(NativeRecognition)return !value;
 if(ControllerVersion.GetData()==2)
 {
  if(NativeTrainingOwned)
  {
   if(value && !IsNeedToTrain.GetData()){NativeTrainingRequestIntent.Clear();NativeTrainingControl.ResetControl();NativeProbeControl.ResetControl();}
   if(!value)NativeTrainingControl.ExternalStop(TimeLearner::BindNativeTraining(*this,NativeProbeControl,NativeTrainingEditDepth));
  }
  return true;
 }
 if(NativeTrainingOwned)
 {
  if(!value)NativeTrainingControl.ExternalStop(TimeLearner::BindNativeTraining(*this,NativeProbeControl,NativeTrainingEditDepth));
  return true;
 }
 if(NativeProbeControl.OwnsControl())
 {
  if(!value)NativeProbeControl.Cancel("external_stop");
  return true;
 }
 if(CalculateMode == 1 && !value)
 {
  if(!(EnablePostTrainTuning.GetData() && TrainingPhase.GetData() == kPhasePostTune
   && !PostTrainTuneComplete.GetData()))
   ZeroingTrainingPattern();
 }
 
 CountIteration = 0;
 IsFirstBeat = true;
 IterationActive = false;
 HasPrevIteration = false;
 PulseIndexInIter = 0;
 ActiveMeasureSoma = -1;
 WaitingPeakAfterLastPulse = false;
 if(value)
 {
  if(IsIntegrationPreflightFailure(TrainingFailureReason.GetData()))
  {
   TrainingPhase = kPhaseFailed;
   CanChangeDendLength = false;
  }
  else
  {
   TrainingPhase = kPhaseSync;
   TrainingFailureReason = kFailureNone;
   CanChangeDendLength = true;
  }
  HasPrevPeakSnapshot = false;
  PostTrainTuneComplete = false;
  PostTunePatternIndex = 0;
  PostTuneSearchPass = 0;
  PostTuneSearchTip = 0;
  PostTuneSearchMult = 0;
  PostTuneBestGap = -1e300;
 PostTuneSearchReverted = false;
  PostTunePatterns.clear();
  PostTuneMetrics.clear();
  PostTuneSampleState.clear();
  PostTuneTargetIsi.clear();
  PostTuneTrialTips.clear();
  PostTuneRunInvalid = false;
  PostTuneRunTerminal = PostTrainTune::kResultNone;
  PostTuneResult = PostTrainTune::kResultNone;
  SetLTZThreshold(TrainingLTZThreshold.GetData());
  LTZThreshold.SetDataDirect(TrainingLTZThreshold.GetData());
 }
 else
 {
  if(EnablePostTrainTuning.GetData() && TrainingPhase.GetData() == kPhasePostTune
   && !PostTrainTuneComplete.GetData())
  {
   // External clear while PostTune runs: keep phase until FinalizePostTuneMid.
   // UProperty still assigns false after return; ACalculate restores Need.
   return true;
  }
  TrainingPhase = kPhaseDone;
  SetLTZThreshold(FixedLTZThreshold.GetData());
  LTZThreshold.SetDataDirect(FixedLTZThreshold.GetData());
 }
 return true;
}

/// Set calculate mode: 0=auto clear IsNeedToTrain after learning; 1=external control
bool NNeuronTimeLearner::SetCalculateMode(const int &value)
{
 if((value != 0) && (value != 1))
  return false;
 CountIteration = 0;
 IsFirstBeat = true;
 return true;
}

/// Set DatasetMatrix.Delay (pause between bursts, sec)
bool NNeuronTimeLearner::SetDelay(const double &value)
{
 if(!std::isfinite(value))return false;
 if(NativeTrainingOwned || NativeModelDeclaration || NativeRecognition || NativeProbeControl.OwnsControl())
  return value==Delay.GetData();
 if(Dataset)
 {
  const double effective=EffectiveDatasetDelaySec(value);
  if(!std::isfinite(effective))return false;
  // Connected properties belong to their source. Do not write through them.
  if(Dataset->Delay.IsConnected() || Dataset->Delay.UsesExternalDataSource())
   return Dataset->Delay.GetData()==effective;
  Dataset->Delay=effective;
 }
 return true;
}

/// Compatibility setter (not used as iteration length)
bool NNeuronTimeLearner::SetSpikesFrequency(const double &value)
{
 (void)value;
 return true;
}

/// Set dendrite/pulse count and resize dependent vectors
bool NNeuronTimeLearner::SetNumInputDendrite(const int &value)
{
 if(NativeTrainingOwned){if(value!=NumInputDendrite.GetData())return false;Ready=false;return true;}
 if(value < 1)
  return false;
 Ready = false;
 OldNumInputDendrite = NumInputDendrite;
 ApplyLoadedAnchorProperties();
 return true;
}

/// Set max cable length (segments)
bool NNeuronTimeLearner::SetMaxDendriteLength(const int &value)
{
 if(NativeModelDeclaration)return value==NativeModelDeclaration->editPolicy.maximumCableLength;
 if(value < 1)
  return false;
 
 // During XML load NumInputDendrite may already be 4 while DendriteLength is still
 // the default size-1 vector — never index past DendriteLength.size().
 const int n = std::min(NumInputDendrite.GetData(), int(DendriteLength.size()));
 for(int i = 0; i < n; i++)
 {
  if(DendriteLength[i] > value)
  {
   DendriteLength[i] = value;
   
   if(!Neuron)
    continue;
   
   if(Neuron->StructureBuildMode != 2)
   {
    Neuron->NumDendriteMembraneParts = 1;
   }
   else
   {
    vector<int> temp;
    temp = Neuron->NumDendriteMembranePartsVec;
    if(i < int(temp.size()))
    {
     temp[i] = value;
     Neuron->NumDendriteMembranePartsVec = temp;
    }
   }
   Neuron->Reset();
   
   UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>(
    MakeLearnerDendriteName(i + 1, DendriteLength[i]), true);
   if(!dendrite)
    continue;
   
   dendrite->NumExcitatorySynapses = (i < int(NumSynapse.size())) ? NumSynapse[i] : 1;
   dendrite->Build();
   RelinkDendriteSynapsesToDataset(i);
   Neuron->Reset();
  }
 }
 return true;
}

/// Set ISI / training pattern and sync DatasetMatrix.MatrixData
bool NNeuronTimeLearner::SetInputPattern(const MDMatrix<double> &value)
{
 if(NativeTrainingOwned)
 {
  if(!Dataset || !TimeLearner::ValidNativeTarget(value,std::size_t(NumInputDendrite.GetData())))return false;
  if(TimeLearner::NativeTrainingPatternEqual(value,InputPattern.GetData()))return true;
  TimeLearner::NativeLearnerLifecycle::InterruptComposite(*this,"training_target_changed");
  NativeTrainingRequestIntent.Clear();NativeProbeControl.Cancel("training_target_changed");NativeTrainingControl.InvalidateTarget();
  NativeTrainingControl.FailConfiguration("training_target_changed_requires_new_plan");
  try{TimeLearner::AssignNativeTarget(*Dataset,value);return true;}
  catch(const std::exception& error){NativeEditFailure=error.what();return false;}
 }
 if(NativeTrainingOwned && !TimeLearner::NativeTrainingPatternEqual(value,InputPattern.GetData()))
 {
  NativeProbeControl.Cancel("training_target_changed");
  NativeTrainingControl.InvalidateTarget();
  NativeTrainingControl.FailConfiguration("training_target_changed_requires_new_plan");
 }
 if(Dataset && !SyncInputPatternToDataset(&value))
  return false;
 IsFirstBeat = true;
 CountIteration = 0;
 IterationActive = false;
 HasPrevIteration = false;
 return true;
}

/// Set reserved additional pattern for experiments
bool NNeuronTimeLearner::SetAdditionalInputPattern(const MDMatrix<double> &value)
{
 (void)value;
 return true;
}

/// Set previous InputPattern snapshot
bool NNeuronTimeLearner::SetPrevInputPattern(const MDMatrix<double> &value)
{
 PrevInputPattern = value;
 return true;
}

/// Set LTZ threshold used while training
bool NNeuronTimeLearner::SetTrainingLTZThreshold(const double &value)
{
 (void)value;
 return true;
}

/// Set post-training / fixed LTZ threshold
bool NNeuronTimeLearner::SetFixedLTZThreshold(const double &value)
{
 (void)value;
 return true;
}

/// Prefer FixedLTZThreshold over TrainingLTZThreshold
bool NNeuronTimeLearner::SetUseFixedLTZThreshold(const bool &value)
{
 if(value)
 {
  SetLTZThreshold(FixedLTZThreshold.GetData());
  LTZThreshold.SetDataDirect(FixedLTZThreshold.GetData());
 }
 return true;
}

/// Auto-calibrate FixedLTZ after EndOfLearning
bool NNeuronTimeLearner::SetAutoCalibrateFixedLTZThreshold(const bool &value)
{
 (void)value;
 return true;
}

/// Calibration mode: 0=gap_fraction, 1=peak_fraction
bool NNeuronTimeLearner::SetCalibrateLTZThresholdMode(const int &value)
{
 (void)value;
 return true;
}

/// Fraction for LTZ calibration
bool NNeuronTimeLearner::SetCalibrateLTZThresholdFraction(const double &value)
{
 (void)value;
 return true;
}

/// Lower clamp for calibrated FixedLTZ
bool NNeuronTimeLearner::SetCalibrateLTZThresholdMin(const double &value)
{
 (void)value;
 return true;
}

/// Upper clamp for calibrated FixedLTZ
bool NNeuronTimeLearner::SetCalibrateLTZThresholdMax(const double &value)
{
 (void)value;
 return true;
}

/// Resistance for extra excitatory synapses (structural mode, k>=2)
bool NNeuronTimeLearner::SetSynapseResistanceStep(const double &value)
{
 if(NativeTrainingOwned || NativeModelDeclaration || NativeRecognition)
  return value==SynapseResistanceStep.GetData();
 if(IsParametricNormalization())
  return true;
 if(NumSynapse.empty() || !Neuron)
  return true;
 
 for(int numdend = 1; numdend <= NumInputDendrite; numdend++)
 {
  for(int numsyn = 2; numsyn <= NumSynapse[numdend - 1]; numsyn++)
  {
   UEPtr<NPulseSynapse> synapse = Neuron->GetComponentL<NPulseSynapse>(
    MakeLearnerExcSynapsePath(numdend, DendriteLength[numdend - 1], numsyn), true);
   if(!synapse)
    continue;
   synapse->Resistance = value;
  }
 }
 return true;
}

/// 0=structural (grow NumSynapse); 1=parametric (tune tip R)
bool NNeuronTimeLearner::SetNormalizationMode(const int &value)
{
 if(NativeModelDeclaration)return value==(NativeModelDeclaration->normalization==TimeLearner::Normalization::SynapseCount?0:1);
 if(value != kNormStructural && value != kNormParametric)
  return false;
 // Resistance bounds are meaningful only while training tip resistance. A model
 // built in the default parametric mode can be switched to structural mode
 // before its next Build; do not leave that derived parametric state visible.
 if(value == kNormStructural)
 {
  ResistanceMin.SetDataDirect(0.0);
  ResistanceMinRatio.SetDataDirect(0.0);
  ResistanceMinByInput.SetDataDirect(std::vector<double>());
  ResistanceMaxByInput.SetDataDirect(std::vector<double>());
  ResistanceMinRatioByInput.SetDataDirect(std::vector<double>());
  ResistanceMax.SetDataDirect(0.0);
 }
 if(value == kNormParametric && Neuron)
 {
  std::vector<double> tips = TipSynapseResistance.GetData();
  if(tips.size() != static_cast<size_t>(NumInputDendrite))
   tips.resize(static_cast<size_t>(NumInputDendrite), SynapseResistanceBase.GetData());
  int synced = 0;
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   if(NPulseSynapseCommon *syn = GetTipSynapse(i))
   {
    tips[static_cast<size_t>(i)] = syn->Resistance;
    synced++;
   }
  }
  // Only adopt neuron tips when every dendrite resolves; partial sync leaves zeros
  // and breaks mid-train Console reload before BuildStructure rebuilds the neuron.
  if(synced == NumInputDendrite)
  {
   bool all_positive = true;
   for(int i = 0; i < NumInputDendrite; ++i)
   {
    if(tips[static_cast<size_t>(i)] <= 0.0)
    {
     all_positive = false;
     break;
    }
   }
   if(all_positive)
    TipSynapseResistance.SetDataDirect(tips);
  }
  EnforceParametricSynapseCount();
 }
 return true;
}

/// Reference tip resistance at L==1
bool NNeuronTimeLearner::SetSynapseResistanceBase(const double &value)
{
 if(value <= 0.0)
  return false;
 return true;
}

/// Validate the configured upper Rs/Rm limit used to compute ResistanceMax.
bool NNeuronTimeLearner::SetMaxSynapseToMembraneResistanceRatio(const double &value)
{
 if(!std::isfinite(value) || value < 1.0)
  return false;
 bool has_live_target_membrane = false;
 if(Neuron && IsParametricNormalization())
  for(int i = 0; i < std::max(0, NumInputDendrite.GetData() - 1); ++i)
   if(GetTargetMembraneResistance(i) > 0.0)
   {
    has_live_target_membrane = true;
    break;
   }
 if(has_live_target_membrane)
 {
  const double previous = MaxSynapseToMembraneResistanceRatio.GetData();
  MaxSynapseToMembraneResistanceRatio.SetDataDirect(value);
  if(!UpdateResistanceBoundsFromMembranes())
  {
   MaxSynapseToMembraneResistanceRatio.SetDataDirect(previous);
   return false;
  }
 }
 return true;
}

/// Upper bound for tip Resistance (parametric)
/// Cable attenuation gamma; <=0 = auto-estimate
bool NNeuronTimeLearner::SetAttenuationGamma(const double &value)
{
 (void)value;
 return true;
}

/// P-regulator gain for parametric R step
bool NNeuronTimeLearner::SetResistanceAdjustGain(const double &value)
{
 if(value <= 0.0 || value > 1.0)
  return false;
 return true;
}

/// Set tip ExcSynapse1 resistance vector (parametric)
bool NNeuronTimeLearner::SetTipSynapseResistance(const std::vector<double> &value)
{
 if(NativeTrainingOwned)return value==TipSynapseResistance.GetData();
 LoadedTipSynapseResistance = value;
 HasLoadedTipSynapseResistance = true;
 const int target_n = std::max(NumInputDendrite.GetData(), int(value.size()));
 std::vector<double> normalized(static_cast<size_t>(target_n), SynapseResistanceBase.GetData());
 const size_t copyCount = std::min(normalized.size(), value.size());
 for(size_t i = 0; i < copyCount; ++i)
  normalized[i] = ClampResistance(static_cast<int>(i), value[i]);
 TipSynapseResistance.SetDataDirect(normalized);
 if(Neuron && IsParametricNormalization())
 {
  const int apply_n = std::min(NumInputDendrite.GetData(), int(normalized.size()));
  for(int i = 0; i < apply_n; ++i)
   SetTipSynapseResistanceOnComponent(i, normalized[static_cast<size_t>(i)]);
 }
 return true;
}

/// Enable/disable experiment path in ACalculate
bool NNeuronTimeLearner::SetExperimentMode(const bool &value)
{
 if(!value)
 {
  Fin.close();
  Fout.close();
  CanChangeDendLength = true;
 }
 else
 {
  ExperimentNum.SetDataDirect(1);
  EpochCur = 1;
 }
 IsFirstFileStep = true;
 return true;
}

/// Set dendrite lengths / pulse attach segments; may rebuild cable
bool NNeuronTimeLearner::SetDendriteLength(const std::vector<int> &value)
{
 if(NativeTrainingOwned){if(value!=DendriteLength.GetData())return false;Ready=false;return true;}
 (void)value;
 // Parameters may override Model after an early snapshot; allow re-snapshot.
 HasUntrainedSnapshot = false;
 OldDendriteLength = DendriteLength;
 if(DendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if(DendriteLength.size() < static_cast<size_t>(NumInputDendrite))
   DendriteLength.resize(NumInputDendrite, 1);
  else
   DendriteLength.resize(NumInputDendrite);
 }
 Ready = false;
 return true;
}

/// Set reference soma amplitude at L==1 per channel
bool NNeuronTimeLearner::SetInitialSomaPotential(const std::vector<double> &value)
{
 LoadedInitialSomaPotential = value;
 HasLoadedInitialSomaPotential = true;
 const int target_n = std::max(NumInputDendrite.GetData(), int(value.size()));
 std::vector<double> normalized(static_cast<size_t>(target_n), 0.0);
 const size_t copyCount = std::min(normalized.size(), value.size());
 for(size_t i = 0; i < copyCount; ++i)
  normalized[i] = value[i];
 InitialSomaPotential.SetDataDirect(normalized);
 return true;
}

/// Set excitatory synapse counts on distal segments
bool NNeuronTimeLearner::SetNumSynapse(const std::vector<int> &value)
{
 (void)value;
 if(NumSynapse.size() != static_cast<size_t>(NumInputDendrite))
 {
  if(NumSynapse.size() < static_cast<size_t>(NumInputDendrite))
   NumSynapse.resize(NumInputDendrite, 1);
  else
   NumSynapse.resize(NumInputDendrite);
 }
 Ready = false;
 return true;
}

/// Min gap after previous first impulse before next burst (sec)
bool NNeuronTimeLearner::SetIterationGap(const double &value)
{
 if(!std::isfinite(value) || value < 0.0)
  return false;
 return true;
}

/// |dt| below this => dendrite synchronized (sec)
bool NNeuronTimeLearner::SetSyncTolerance(const double &value)
{
 if(!std::isfinite(value) || value < 0.0)
  return false;
 return true;
}

/// Half-width of soma peak search window (sec)
bool NNeuronTimeLearner::SetPeakMeasureMargin(const double &value)
{
 if(!std::isfinite(value) || value < 0.0)
  return false;
 return true;
}

 /// Floor for DelayUseOf agree margin (sec)
 bool NNeuronTimeLearner::SetDelayAgreeMarginMin(const double &value)
 {
  if(!std::isfinite(value) || value < 0.0)
   return false;
  return true;
 }

 /// Cable delay per segment (sec); must stay positive for length steps
 bool NNeuronTimeLearner::SetEstDelayPerSeg(const double &value)
 {
  if(!std::isfinite(value) || value <= 0.0)
   return false;
  return true;
 }

 /// One-shot request to reset to untrained structure/state
 bool NNeuronTimeLearner::SetResetToUntrainedState(const bool &value)
{
 (void)value;
 return true;
}

/// Set experiment number (1=PatternRecognition, 2=LearningSecondPattern)
bool NNeuronTimeLearner::SetExperimentNum(const int &value)
{
 (void)value;
 CalculateMode.SetDataDirect(1);
 SetCalculateMode(1);
 IsFirstFileStep = true;
 return true;
}

/// Enable DEBUG logging; value stored in property
bool NNeuronTimeLearner::SetEnableDebug(const bool & /*value*/)
{
 return true;
}

/// Allocate a clean copy of this class
NNeuronTimeLearner* NNeuronTimeLearner::New(void)
{
 return new NNeuronTimeLearner;
}

UComponent* NNeuronTimeLearner::NewStatic(void)
{
 return new NNeuronTimeLearner;
}

// --------------------------
// Component management
// --------------------------

/// Post-actions when a child component was added
bool NNeuronTimeLearner::AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer)
{
 (void)pointer;
 UEPtr<NDatasetMatrix> dataset = dynamic_pointer_cast<NDatasetMatrix>(comp);
 if(dataset)
 {
  Dataset = dataset;
  if(!NativeTrainingOwned)SyncInputPatternToDataset();
 }
 return true;
}

/// Pre-actions when a child component is removed
bool NNeuronTimeLearner::ADelComponent(UEPtr<UContainer> comp)
{
 if(comp.Get()==Dataset.Get())Dataset=0;
 if(comp.Get()==Neuron.Get())Neuron=0;
 return true;
}

// UNet adds a child before LoadComponent assigns its final saved name.
// Resolve roles at lifecycle boundaries, after the complete graph is present.
void NNeuronTimeLearner::BindLegacyGraphRoles()
{
 Neuron = GetComponentL<NPulseNeuron>(std::string("Neuron"), true);
 Dataset = GetComponentL<NDatasetMatrix>(std::string("DatasetMatrix"), true);
}

/// Hook before Build
bool NNeuronTimeLearner::ABeforeBuild(void)
{
 if(!TimeLearner::NativeLearnerLifecycle::HasLegacyLifecycleFailure(*this) && !NativeTrainingEditDepth && NativeTrainingControl.Plan().protocol.schemaVersion==4)
 {const bool detached=NativeTrainingControl.HasDetachedCompositeBoundary();
  TimeLearner::NativeLearnerLifecycle::InterruptComposite(*this,"learner_build");
  if(!detached)NativeTrainingControl.ResetControl();}
 else if(!TimeLearner::NativeLearnerLifecycle::HasLegacyLifecycleFailure(*this) && !NativeTrainingEditDepth && NativeTrainingControl.Plan().protocol.schemaVersion==5)
 {const bool detached=NativeTrainingControl.HasDetachedCompositeBoundary();
  TimeLearner::NativeLearnerLifecycle::InterruptComposite(*this,"learner_build");
  if(!detached)NativeTrainingControl.ResetControl();}
 if(ControllerVersion.GetData()==2 || ConfiguredModelInitialized.GetData())return true;
 if(NativeTrainingOwned)return true;
 BindLegacyGraphRoles();
 if(Dataset)
  SyncInputPatternToDataset();
 return true;
}

// --------------------------
// System / build
// --------------------------

/// Build Dataset + Neuron topology and tip links
bool NNeuronTimeLearner::BuildStructure()
{
 bool res(true);
 try
 {
 ApplyLoadedAnchorProperties();
 
 Neuron = GetComponentL<NPulseNeuron>(std::string("Neuron"), true);
 if(Neuron)
 {
  // Drop stale neuron copied from class prototype / previous save so cable and
  // generator links are rebuilt for current DendriteLength.
  DelComponent(std::string("Neuron"));
  Neuron = NULL;
 }
 Neuron = AddMissingComponent<NPulseNeuron>(std::string("Neuron"), NeuronClassName);
 {
  const std::string ov_msg = ApplyNeuronClassOverrides(Neuron, OverrideMembraneCapacity.GetData(),
   OverrideExcMembraneResistance.GetData(), OverrideInhMembraneResistance.GetData(),
   OverrideExcSynapseResistance.GetData(), OverrideInhSynapseResistance.GetData());
  if(!ov_msg.empty())
   LogMessageEx(RDK_EX_INFO, "NNeuronTimeLearner", ov_msg);
 }
 Neuron->SetCoord(MVector<double,3>(8.7 + 1 * 7, 1.67, 0));
 // Independent dendrite lengths are required for temporal sync.
 Neuron->StructureBuildMode = 2;
 Neuron->NumSomaMembraneParts = NumInputDendrite;
 
 if(DendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if(DendriteLength.size() < static_cast<size_t>(NumInputDendrite))
   DendriteLength.resize(NumInputDendrite, 1);
  else
   DendriteLength.resize(NumInputDendrite);
 }
 for(int i = 0; i < NumInputDendrite; ++i)
 {
  if(DendriteLength[i] < 1)
   DendriteLength[i] = 1;
 }
 
 if(OldDendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if(OldDendriteLength.size() < static_cast<size_t>(NumInputDendrite))
   OldDendriteLength.resize(NumInputDendrite, 1);
  else
   OldDendriteLength.resize(NumInputDendrite);
 }
 
 if(Neuron->StructureBuildMode != 2)
 {
  Neuron->StructureBuildMode = 2;
 }
 Neuron->NumDendriteMembranePartsVec = DendritePartsWithInhHeadroom();
 // Force neuron ABuild so soma/dendrite cables and Pos/Neg generator links match tips.
 Neuron->StructureBuildMode = 2;
 if(!Neuron->Build())
 {
  LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
   "BuildStructure: Neuron->Build failed after length sync");
  return false;
 }
 EnsureInhSynapsesForAllTips();
 Neuron->Reset();
 if(!UpdateResistanceBoundsFromMembranes())
  return false;
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "BuildStructure: DendriteLength=[";
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   if(i) oss << ',';
   oss << DendriteLength[i];
  }
  oss << "] NeuronClass=" << NeuronClassName.GetData();
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 
 // Remove legacy per-dendrite Sources from copied Learner layouts
 for(int i = 0; i < std::max(OldNumInputDendrite, NumInputDendrite.GetData()) + 4; i++)
 {
  DelComponent(std::string("Source") + sntoa(i + 1));
 }
 
 Dataset = AddMissingComponent<NDatasetMatrix>(std::string("DatasetMatrix"), "NDatasetMatrix");
 if(!Dataset)
 {
  LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
   "BuildStructure: failed to create DatasetMatrix (is NDatasetMatrix registered?)");
  return false;
 }
 Dataset->SetCoord(MVector<double,3>(6.7, 1.67, 0));
 if(InputPattern.GetRows() != NumInputDendrite || InputPattern.GetCols() != 1)
  InputPattern.Resize(NumInputDendrite, 1, 0.0);
 if(!SyncInputPatternToDataset())
 {
  LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
   "BuildStructure: failed to sync InputPattern into DatasetMatrix");
  return false;
 }
 Dataset->Build();
 Dataset->Reset();
 if(!SyncInputPatternToDataset())
 {
  LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
   "BuildStructure: failed to sync InputPattern into DatasetMatrix");
  return false;
 }
 
 if(NumInputDendrite != int(NumSynapse.size()))
  NumSynapse.resize(NumInputDendrite, 1);
 if(IsParametricNormalization())
  EnforceParametricSynapseCount();
 
 // Neuron->Build already creates tips with default NumExcitatorySynapses=1.
 // Avoid a blanket tip->Build() here: it historically left ExcSynapse Input dead
 // until a later ApplyPending Invalidate+Relink cycle (amp=0 on L=1 cold start).
 for(int i = 0; i < NumInputDendrite; i++)
 {
  if((i < int(OldDendriteLength.size())) && (i < int(DendriteLength.size())) && (OldDendriteLength[i] < DendriteLength[i]))
  {
   UEPtr<NPulseMembrane> previnputsegmentofdendrite = Neuron->GetComponentL<NPulseMembrane>(
    MakeLearnerDendriteName(i + 1, OldDendriteLength[i]), true);
   if(previnputsegmentofdendrite)
   {
    previnputsegmentofdendrite->NumExcitatorySynapses = 1;
    previnputsegmentofdendrite->Build();
   }
  }
  
  UEPtr<NPulseMembrane> inputsegmentofdendrite = Neuron->GetComponentL<NPulseMembrane>(
   MakeLearnerDendriteName(i + 1, DendriteLength[i]), true);
  if(!inputsegmentofdendrite)
   continue;
  
  if(int(inputsegmentofdendrite->NumExcitatorySynapses) != NumSynapse[i])
  {
   inputsegmentofdendrite->NumExcitatorySynapses = NumSynapse[i];
   inputsegmentofdendrite->Build();
  }
  if(!inputsegmentofdendrite->GetActivity())
   inputsegmentofdendrite->SetActivity(true);
  if(!inputsegmentofdendrite->IsInit())
   inputsegmentofdendrite->Init();
 }
 
 Neuron->Reset();
 Neuron->InvalidateActiveComponentsCache();
 
 NPulseGeneratorTransit *gen = GetDatasetGenerator();
 // Keep non-synapse fan-out (e.g. PatternResponseAnalyzer stimulus tap).
 // RelinkDendriteSynapsesToDataset() already detaches each target synapse input
 // before rebuilding the Generator1 -> ExcSynapse links.
 
 for(int numdend = 0; numdend < NumInputDendrite; numdend++)
 {
  bool linked = RelinkDendriteSynapsesToDataset(numdend);
  if(!linked)
  {
   UEPtr<NPulseMembrane> tip = Neuron->GetComponentL<NPulseMembrane>(
    MakeLearnerDendriteName(numdend + 1, DendriteLength[numdend]), true);
   if(tip)
   {
    tip->NumExcitatorySynapses = NumSynapse[numdend];
    tip->Build();
    // tip->Build creates synapses from Membrane.SynapseClassName (Bio Dissoc);
    // re-apply neuron UED overrides only to the rebuilt tip.
    ApplyElementDefaultsToMembrane(Neuron, tip.Get());
    SetAdditionalSynapseResistance(tip.Get(), SynapseResistanceStep.GetData());
    if(!tip->GetActivity())
     tip->SetActivity(true);
    if(!tip->IsInit())
     tip->Init();
    linked = RelinkDendriteSynapsesToDataset(numdend);
   }
  }
  if(!linked)
   res = false;
 }
 
 if(gen)
  gen->Reset();
 
 // Cold-start: first Relink after Dataset Build often leaves L=1 tips with amp=0
 // (links report connected). A second cable Build+Relink matches the first
 // ApplyPending cycle that historically woke the tips.
 // Preserve external listeners on Generator1.Output across the wake-pass.
 Neuron->NumDendriteMembranePartsVec = DendritePartsWithInhHeadroom();
 Neuron->StructureBuildMode = 2;
 if(!Neuron->Build())
 {
  LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
   "BuildStructure: Neuron->Build wake-pass failed");
  return false;
 }
 Neuron->Reset();
 Neuron->InvalidateActiveComponentsCache();
 EnsureInhSynapsesForAllTips();
 for(int numdend = 0; numdend < NumInputDendrite; numdend++)
 {
  if(!RelinkDendriteSynapsesToDataset(numdend))
   res = false;
  if(IsParametricNormalization())
   SetTipSynapseResistanceOnComponent(numdend, TipSynapseResistance[numdend]);
 }
 if(gen)
  gen->Reset();
 
 Neuron->Reset();
 
 IsFirstBeat = true;
 DendriteNeuronAmplitude.Assign(1 + NumInputDendrite, 1, 0.0);
 SomaNeuronAmplitude.Assign(1 + NumInputDendrite, 1, 0.0);
 DendStatus.assign(NumInputDendrite, 0);
 SynapseStatus.assign(NumInputDendrite, 0);
 
 {
  std::vector<double> cur = InitialSomaPotential.GetData();
  if(cur.size() != static_cast<size_t>(NumInputDendrite))
   cur.resize(static_cast<size_t>(NumInputDendrite), 0.0);
  if(HasUntrainedSnapshot
     && UntrainedInitialSomaPotential.size() == static_cast<size_t>(NumInputDendrite))
  {
   for(int i = 0; i < NumInputDendrite; ++i)
   {
    if(cur[static_cast<size_t>(i)] <= 0.0
       && UntrainedInitialSomaPotential[static_cast<size_t>(i)] > 0.0)
     cur[static_cast<size_t>(i)] = UntrainedInitialSomaPotential[static_cast<size_t>(i)];
   }
  }
  InitialSomaPotential.SetDataDirect(cur);
 }
 
 if(IsParametricNormalization())
 {
  std::vector<double> tips = TipSynapseResistance.GetData();
  if(tips.size() != static_cast<size_t>(NumInputDendrite))
   tips.resize(static_cast<size_t>(NumInputDendrite), SynapseResistanceBase.GetData());
  if(HasUntrainedSnapshot
     && UntrainedTipSynapseResistance.size() == static_cast<size_t>(NumInputDendrite))
  {
   for(int i = 0; i < NumInputDendrite; ++i)
   {
    if(tips[static_cast<size_t>(i)] <= 0.0
       && UntrainedTipSynapseResistance[static_cast<size_t>(i)] > 0.0)
     tips[static_cast<size_t>(i)] = UntrainedTipSynapseResistance[static_cast<size_t>(i)];
   }
   TipSynapseResistance.SetDataDirect(tips);
  }
 }
 
 {
  // First successful cold anchors only (all L<=1). Never snapshot trained lengths.
  if(!HasUntrainedSnapshot && StructureLooksUntrained(DendriteLength.GetData()))
  {
   bool any_initial = false;
   for(int i = 0; i < NumInputDendrite; ++i)
   {
    if(i < int(InitialSomaPotential.size()) && InitialSomaPotential[i] > 0.0)
    {
     any_initial = true;
     break;
    }
   }
   if(any_initial)
   {
    UntrainedDendriteLength = DendriteLength.GetData();
    UntrainedNumSynapse = NumSynapse.GetData();
    UntrainedInitialSomaPotential = InitialSomaPotential.GetData();
    UntrainedTipSynapseResistance = TipSynapseResistance.GetData();
    HasUntrainedSnapshot = true;
   }
  }
 }
 
 TimeOfMaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 MaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 double period = IterationGap > 0.0 ? IterationGap.GetData() : 0.5;
 Dissynchronization.assign(NumInputDendrite, period);
 Dissynchronization[NumInputDendrite - 1] = 0.0;
 PrevDissynchronization = Dissynchronization;
 AmpDifference.assign(NumInputDendrite, 0.0);
 SomaPeakValid.assign(NumInputDendrite, false);
 ResizeSyncVectors(NumInputDendrite.GetData());
 
 InputPattern.Resize(NumInputDendrite, 1, 0.0);
 PrevInputPattern.Assign(NumInputDendrite, 1, -1.0);
 AdditionalInputPattern.Resize(NumInputDendrite, 1, 0.0);
 
 if(IsIntegrationPreflightFailure(TrainingFailureReason.GetData()))
 {
  TrainingPhase = kPhaseFailed;
  CanChangeDendLength = false;
 }
 else
 {
  TrainingPhase = IsNeedToTrain ? kPhaseSync : kPhaseDone;
  if(IsNeedToTrain.GetData())
   CanChangeDendLength = true;
 }
 ApplyActiveLtzThreshold();
 IterationActive = false;
 HasPrevIteration = false;
 PulseIndexInIter = 0;
 ActiveMeasureSoma = -1;
 WaitingPeakAfterLastPulse = false;
 PrevPulseCounter = 0;
 PrevGenOutput = 0.0;
 if(gen)
  PrevPulseCounter = gen->PulseCounter;
 
 OldNumInputDendrite = NumInputDendrite;
 ApplyLoadedAnchorProperties();
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "BuildStructure anchors: Initial=[";
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   if(i) oss << ',';
   oss << ((i < int(InitialSomaPotential.size())) ? InitialSomaPotential[i] : -1.0);
  }
  oss << "] tips=[";
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   if(i) oss << ',';
   oss << ((i < int(TipSynapseResistance.size())) ? TipSynapseResistance[i] : -1.0);
  }
  oss << "]";
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 // BuildStructure can replace the Neuron of an already initialized learner
 // (for example during the scheduler's first Build after a cold Reset).
 // Build alone does not initialize that new subtree. Complete its native
 // lifecycle before the scheduler reaches it; do not calculate it here.
 InvalidateActiveComponentsCache();
 if(Dataset && !Dataset->IsInit())
  Dataset->Init();
 if(Neuron && !Neuron->IsInit())
  Neuron->Init();
 return res;
 }
 catch(const UException &ex)
 {
  try
  {
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "NNeuronTimeLearner::BuildStructure: UException number=" << ex.GetNumber()
        << ", type=" << ex.GetType()
        << ", file=" << ex.GetExFileName()
        << ", line=" << ex.GetExLineNumber()
        << ", what=" << ex.what();
    RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner", oss.str(), ex.GetNumber());
   }
  }
  catch(...)
  {
  }
  throw;
 }
 catch(const std::exception &ex)
 {
  try
  {
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "NNeuronTimeLearner::BuildStructure: std::exception what=" << ex.what();
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, oss.str());
   }
  }
  catch(...)
  {
  }
  throw;
 }
 catch(...)
 {
  try
  {
   if(RDK::GetLogger())
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronTimeLearner::BuildStructure: unknown exception");
  }
  catch(...)
  {
  }
  throw;
 }
}


/// Restore defaults and clear training state
bool NNeuronTimeLearner::ADefault(void)
{
 ControllerVersion.SetDataDirect(1);ControllerConfiguration.SetDataDirect("");ConfiguredModelInitialized.SetDataDirect(false);
 Dataset = NULL;
 StructureBuildMode = 1;
 CalculateMode = 0;
 PulseGeneratorClassName = "NPulseGeneratorTransit";
 NeuronClassName = "NSPNeuronGen";
 OverrideMembraneCapacity = 0.0;
 OverrideExcMembraneResistance = 0.0;
 OverrideInhMembraneResistance = 0.0;
 OverrideExcSynapseResistance = 0.0;
 OverrideInhSynapseResistance = 0.0;
 SynapseClassName = "NPSynapseBio";
 IsNeedToTrain = true;
 ExperimentMode = false;
 Delay = 0.5;
 SpikesFrequency = 1.5;
 NumInputDendrite = 1;
 OldNumInputDendrite = 0;
 MaxDendriteLength = 100;
 IterationGap = 0.5;
 AutoScaleIterationGap = true;
 // ~1 model step (DefaultTimeStep often 2e-3 s); 1e-6 never matched discrete peaks
 SyncTolerance = 0.02;
 PeakMeasureMargin = 0.06;
 DelayAgreeMarginMin = 0.03;
 EstDelayPerSeg = kDelayPerSegDefault;
 TrainingPhase = kPhaseSync;
 TrainingFailureReason = kFailureNone;
 ResetToUntrainedState = false;
 UseLoadedTipResistanceOnUntrainedReset = false;
 HasUntrainedSnapshot = false;
 
 LTZThreshold = 100;
 FixedLTZThreshold = 0.0115;
 TrainingLTZThreshold = 100;
 UseFixedLTZThreshold = false;
 AutoCalibrateFixedLTZThreshold = false;
 CalibrateLTZThresholdMode = kCalibrateGapFraction;
 CalibrateLTZThresholdFraction = 0.85;
 CalibrateLTZThresholdMin = 0.0115;
 CalibrateLTZThresholdMax = 0.05;
 CalibratedFixedLTZThreshold = 0.0;
 IterMinLTZPotential = std::numeric_limits<double>::max();
 IterMaxLTZPotential = 0.0;
 IterLTZTrackingActive = false;
 LastSyncedMinLTZ = 0.0;
 LastSyncedMaxLTZ = 0.0;
 
 InputPattern.Resize(NumInputDendrite, 1);
 AdditionalInputPattern.Resize(NumInputDendrite, 1);
 PrevInputPattern.Assign(NumInputDendrite, 1, -1.0);
 
 DendriteNeuronAmplitude.Assign(NumInputDendrite + 1, 1, 0.0);
 SomaNeuronAmplitude.Assign(NumInputDendrite + 1, 1, 0.0);
 Output.Assign(NumInputDendrite, 1, 0.0);
 
 SynapseResistanceStep = 1.0e9;
 NormalizationMode = kNormParametric;
 AcceptQuantizedAmpUnderTarget = false;
 ResetNeuronBeforeTrainBurst = false;
 RminLengthTolFactor = kRminLengthTolFactor;
 DisableMidbandWalkToRmin = false;
 PreferConfiguredResistanceMinFloor = false;
 ConfiguredResistanceMin = 1.0e6;
 CorrectAttenuationGammaForTipR = false;
 SynapseResistanceBase = kSynapseResistanceBioDefault;
 EnableNextSegmentInhibition = false;
 EnableSegExcInh = false;
 SegExcInhDelta = 8;
 SegExcInhAlpha = 1.0;
 ResistanceMin.SetDataDirect(1.0e6);
 ResistanceMinRatio.SetDataDirect(0.0);
 ResistanceMinByInput.SetDataDirect(std::vector<double>());
 ResistanceMaxByInput.SetDataDirect(std::vector<double>());
 ResistanceMinRatioByInput.SetDataDirect(std::vector<double>());
 ResistanceMax.SetDataDirect(0.0);
 EnableRmaxLengthEscape = false;
 MaxSynapseToMembraneResistanceRatio = 1000.0;
 AttenuationGamma = kAttenuationGammaAuto;
 AutoEstimateAttenuationGamma = true;
 FreezeTipResistanceAfterFirstSync = false;
 TipResistanceFrozenAfterSync = false;
 ResyncAfterNormalization = 0;
 ResyncAfterNormalizationCount = 0;
 SyncCapacitanceTrim = 0;
 SyncCapTrimTolerance = 0.0005;
 SyncCapTrimMaxRel = 0.3;
 SyncCapTrimMinTau = 0.00075;
 SyncCapTrimGain = 0.8;
 SyncCapTrimMaxSteps = 8;
 DendriteCapacitance = std::vector<double>();
 SyncCapTrimCount = 0;
 CapTrimSteps.clear();
 CapTrimDelayShift.clear();
 CapApplyPending = true;
 ResistanceAdjustGain = kResistanceAdjustGainDefault;
 TipSynapseResistance.assign(NumInputDendrite, SynapseResistanceBase.GetData());
 DendriteLength.assign(NumInputDendrite, 1);
 OldDendriteLength.assign(NumInputDendrite, 1);
 NumSynapse.assign(NumInputDendrite, 1);

 EnablePostTrainTuning = true;
 PostTrainTipResistanceMode = PostTrainTune::kPostTipCanonRmin;
 EnablePostTrainMidThreshold = true;
 PostTrainMidMetric = PostTrainTune::kMidMetricAuto;
 TipResistanceCanonFloor = 2.0e7;
 TipResistanceCanonLast = 8.6e7;
 PostTrainSilentThreshold = 1.0;
 UseCandidateMidOnNonSeparableTest = false;
 PostTrainSyntheticFoilCount = 8;
 PostTrainTipSearchIters = 12;
 PostTrainTuneComplete = false;
 PostTunePatternIndex = 0;
 PostTuneSearchPass = 0;
 PostTuneSearchTip = 0;
 PostTuneSearchMult = 0;
 PostTuneBestGap = -1e300;
 PostTuneSearchReverted = false;
 PostTunePatterns.clear();
 PostTuneMetrics.clear();
 PostTuneTargetIsi.clear();
 PostTuneTipSnapshot.clear();
 PostTuneBestTips.clear();
 PostTuneTrialTips.clear();
 PostTuneFreeRunActive = false;
 PostTuneInferenceMidPending = false;
 PostTuneInferenceMidDone = false;
 PostTuneLiveSomaMax = 0.0;
 PostTuneLastDatasetIter = -1;
 PostTuneFreeRunStartTime = -1.0;
 PostTuneHaveSavedMatrix = false;
 
 CountIteration = 0;
 ExperimentNum = 0;
 EpochCur = 0;
 CanChangeDendLength = true;
 IsWritten = false;
 IsFirstBeat = true;
 InitialSomaPotential.assign(NumInputDendrite, 0.0);
 MaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 TimeOfMaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 Dissynchronization.assign(NumInputDendrite, IterationGap + 0.001);
 PrevDissynchronization = Dissynchronization;
 AmpDifference.assign(NumInputDendrite, 0.0);
 StructuralAmpTracker.Reset(static_cast<size_t>(std::max(0, NumInputDendrite.GetData())),
  kMaxSynapsesPerDend);
 SomaPeakValid.assign(NumInputDendrite, false);
 DendStatus.assign(NumInputDendrite, 0);
 SynapseStatus.assign(NumInputDendrite, 0);
 ResistanceStatus.assign(NumInputDendrite, 0);
 ResistanceDifference.assign(NumInputDendrite, 0.0);
 PrevAmpError.assign(NumInputDendrite, 0.0);
 PrevResistanceRatio.assign(NumInputDendrite, 1.0);
 NoImproveResistanceCount.assign(NumInputDendrite, 0);
 AmpDtSkipCount.assign(NumInputDendrite, 0);
 RmaxDwellCount.assign(NumInputDendrite, 0);
 RmaxOvershootLengthGrow.assign(NumInputDendrite, false);
 RmaxOvershootLengthCooldown.assign(NumInputDendrite, 0);
 EffectiveResistanceGain.assign(NumInputDendrite, kResistanceAdjustGainDefault);
 EnableDebug = false;
 EnableTrainingAudit = false;
 ResizeSyncVectors(NumInputDendrite.GetData());
 
 IterationActive = false;
 HasPrevIteration = false;
 PulseIndexInIter = 0;
 ActiveMeasureSoma = -1;
 WaitingPeakAfterLastPulse = false;
 PrevPulseCounter = 0;
 PrevGenOutput = 0.0;
 FirstImpulseTime = 0.0;
 PrevFirstImpulseTime = -1.0;
 LastPulseTime = 0.0;
 return true;
}


/// Build after parameters; may call BuildStructure
bool NNeuronTimeLearner::ABuild(void)
{
 if(NativeRecognition)
 {
  try{TimeLearner::CheckNativeRecognitionHold(*this,*NativeRecognition,true);CapApplyPending=false;}
  catch(const std::exception& error){NativeEditFailure=error.what();}
  return true;
 }
 if(ConfiguredModelInitialized.GetData() && !NativeModelDeclaration)
 {
  NativeTrainingOwned=true;NativeEditFailure="configured_trained_model_requires_explicit_state_import";
  NativeTrainingControl.FailConfiguration(NativeEditFailure);return true;
 }

 if(ControllerVersion.GetData()==2)
 {
  try
  {
   if(NativeConfiguredPlan && NativeConfiguredText!=ControllerConfiguration.GetData())
    throw std::invalid_argument("configured_native_declaration_changed");
   NativeConfiguredPlan=TimeLearner::PrepareConfiguredNativeOwner(*this,false,bool(NativeModelDeclaration));
   NativeConfiguredText=ControllerConfiguration.GetData();ValidateNativeModelDeclaration();CapApplyPending=false;NativeEditFailure.clear();
  }
  catch(const std::exception& error)
  {NativeTrainingOwned=true;NativeEditFailure=error.what();NativeTrainingControl.FailConfiguration(error.what());}
  return true;
 }

 if(NativeTrainingOwned)
 {
  try{ValidateNativeModelDeclaration();CapApplyPending=false;}
  catch(const std::exception& error){NativeEditFailure=error.what();NativeTrainingControl.FailConfiguration(error.what());}
  return true;
 }
 const bool retry_legacy_lifecycle = TimeLearner::NativeLearnerLifecycle::HasLegacyLifecycleFailure(*this);
 bool res(true);
 CapApplyPending = true;
 if(StructureBuildMode == 1)
 {
  res = BuildStructure();
  if(!res)
  {
   TrainingPhase.SetDataDirect(kPhaseFailed);
   return TimeLearner::NativeLearnerLifecycle::RecordLegacyLifecycleFailure(*this,"legacy_lifecycle_build_structure_failed");
  }
 }
 TimeLearner::InitializeLegacyReadouts(*this,NativeEditFailure);
 if(!NativeEditFailure.empty() && !TimeLearner::NativeLearnerLifecycle::HasLegacyLifecycleFailure(*this))return true;
 if(IsParametricNormalization())
 {
  if(Neuron && !UpdateResistanceBoundsFromMembranes())
  {
   TrainingPhase.SetDataDirect(kPhaseFailed);
   return TimeLearner::NativeLearnerLifecycle::RecordLegacyLifecycleFailure(*this,"legacy_lifecycle_build_bounds_failed");
  }
 }
 else
 {
  ResistanceMin.SetDataDirect(0.0);
  ResistanceMinRatio.SetDataDirect(0.0);
  ResistanceMinByInput.SetDataDirect(std::vector<double>());
  ResistanceMaxByInput.SetDataDirect(std::vector<double>());
  ResistanceMinRatioByInput.SetDataDirect(std::vector<double>());
  ResistanceMax.SetDataDirect(0.0);
 }
 // TipR-only Train left silent FixedLTZ: hold Dataset until inference mid runs
 // (parity with NNeuronTimeLearnerBranch::ABuild).
 if(!IsNeedToTrain.GetData()
    && EnablePostTrainTuning.GetData()
    && EnablePostTrainMidThreshold.GetData()
    && FixedLTZThreshold.GetData() >= 0.9
    && Dataset)
  Dataset->StateGeneration = 0;
 if(retry_legacy_lifecycle){NativeEditFailure.clear();NativeTrainingControl.ResetControl();}
 return true;
}

/// Sources (generators) before Neuron — Dataset calc contract
bool NNeuronTimeLearner::ABeforeCalculate(void)
{
 return TimeLearner::NativeLearnerLifecycle::BeforeCalculate(*this, IsIntegrationPreflightFailure);
}

bool NNeuronTimeLearner::ABeforeDefault(void)
{
 return TimeLearner::NativeLearnerLifecycle::BeforeDefault(*this, [this]{UNet::ABeforeDefault();});
}
bool NNeuronTimeLearner::ABeforeReset(void)
{
 return TimeLearner::NativeLearnerLifecycle::BeforeReset(*this, [this]{UNet::ABeforeReset();});
}
bool NNeuronTimeLearner::AAfterReset(void)
{
 UNet::AAfterReset();
 if(TimeLearner::NativeLearnerLifecycle::HasLegacyLifecycleFailure(*this))return true;
 if(NativeTrainingOwned || NativeRecognition || ControllerVersion.GetData()==2 ||
    ConfiguredModelInitialized.GetData() || !TimeLearner::LegacyReadoutsReady(*this))return true;
 std::vector<double> dendrites,somas;
 if(Neuron)for(int i=0;i<NumInputDendrite.GetData();++i)
 {
  auto dendrite=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(i+1,1),true);
  if(!dendrite && i<int(DendriteLength.size()) && DendriteLength[i]>1)
   dendrite=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(i+1,DendriteLength[i]),true);
  auto soma=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerSomaName(i+1),true);
  if(!dendrite || !soma)break;
  dendrites.push_back(dendrite->SumPotential(0,0));somas.push_back(soma->SumPotential(0,0));
 }
 TimeLearner::PublishLegacyResetReadouts(*this,dendrites,somas,false,NativeEditFailure);
 return true;
}
bool NNeuronTimeLearner::Build(void)
{
 if(!IsReady())InterruptNativePostTunePhase("learner_build");
 TimeLearner::NativeLifecycleScope scope(NativeLifecycleDepth);
 if(!IsReady() && NativeTrainingOwned && TimeLearner::NativeTrainingIsActive(NativeTrainingControl))NativeTrainingControl.FailConfiguration("learner_rebuild");
 if(!IsReady())NativeProbeControl.Cancel("learner_rebuild");
 UNet::Build();return true;
}
void NNeuronTimeLearner::UnInit(void)
{
 if(IsInit())TimeLearner::NativeLearnerLifecycle::InterruptComposite(*this,"learner_uninit");
 if(IsInit())InterruptNativePostTunePhase("learner_uninit");
 if(IsInit())
 {
  NativeProbeControl.Cancel("learner_uninit");
  if(NativeTrainingOwned && TimeLearner::NativeTrainingIsActive(NativeTrainingControl))NativeTrainingControl.FailConfiguration("learner_uninit");
 }
 UNet::UnInit();
}
void NNeuronTimeLearner::Init(void)
{
 if(!IsInit() && !NativeTrainingEditDepth)TimeLearner::NativeLearnerLifecycle::InterruptComposite(*this,"learner_init");
 if(!IsInit())InterruptNativePostTunePhase("learner_init");
 TimeLearner::NativeLifecycleScope scope(NativeLifecycleDepth);
 if(!IsInit() && NativeTrainingOwned && TimeLearner::NativeTrainingIsActive(NativeTrainingControl))NativeTrainingControl.FailConfiguration("learner_init");
 if(!IsInit())NativeProbeControl.Cancel("learner_init");
 UNet::Init();
}
TimeLearner::NativeProbeBindings NNeuronTimeLearner::NativeProbeModelBindings()
{
 TimeLearner::NativeProbeBindings bindings;bindings.owner=this;
 bindings.neuron=GetComponentL<NPulseNeuron>("Neuron",true);
 bindings.dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
 bindings.inputCount=NumInputDendrite.GetData();
 bindings.legacyPhysicsPending=CapApplyPending && SyncCapacitanceTrim.GetData()>0;
 bindings.unsafeIntegration=!NativeTrainingOwned && IsIntegrationPreflightFailure(TrainingFailureReason.GetData());
 bindings.postTuneActive=TrainingPhase.GetData()==kPhasePostTune || PostTuneFreeRunActive;
 if(bindings.neuron)for(int i=0;i<bindings.inputCount;++i)
  bindings.somas.push_back(bindings.neuron->GetComponentL<NPulseMembrane>(MakeLearnerSomaName(i+1),true));
 return bindings;
}

std::vector<TimeLearner::InputParameters> NNeuronTimeLearner::ReadNativeParameters()
{
 return TimeLearner::ReadNativeInputParameters(NativeProbeModelBindings(),DendriteLength.GetData());
}
void NNeuronTimeLearner::ValidateNativeModelDeclaration()
{
 Dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);Neuron=GetComponentL<NPulseNeuron>("Neuron",true);
 if(!NativeModelDeclaration)
 {
  TimeLearner::CheckNativeOwnerOverrides(*this);
  if(!Dataset || !TimeLearner::NativeTrainingPatternEqual(InputPattern.GetData(),Dataset->MatrixData.GetData()))
   throw std::invalid_argument("native_model_owner_target_mismatch");
  if(NormalizationMode.GetData()!=0 && NormalizationMode.GetData()!=1)
   throw std::invalid_argument("invalid_native_normalization_mode");
  const auto parameters=ReadNativeParameters();
  auto policy=TimeLearner::NativeOwnerEditSpec(*this,NativeModelDeclaration,parameters,
   PreferConfiguredResistanceMinFloor.GetData()?std::max(0.,ConfiguredResistanceMin.GetData()):0.);
  auto declaration=TimeLearner::DescribeNativeLearnerModel(*this,false,policy.normalization,DendriteLength.GetData(),policy);
  TimeLearner::MirrorNativeModel(*this,declaration,parameters,InputPattern.GetData());
  NativeModelDeclaration.emplace(std::move(declaration));
 }
 TimeLearner::ValidateNativeOwner(*this,*NativeModelDeclaration);
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ConstructNativeModel(TimeLearner::NativeModelSpec specification)
{
 if(NativePostTunePhase && !NativePostTunePhase->Done() && !NativePostTunePhaseDepth)
 {TimeLearner::NativeModelBuildResult result;result.reason="native_owned_post_tune_owns_model";return result;}

 auto result=TimeLearner::InitializeNativeOwnedModel(*this,std::move(specification),false,false,
   NativeTrainingOwned,NativeModelDeclaration,NativeProbeControl,NativeTrainingControl,NativeEditFailure);
 Dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);Neuron=GetComponentL<NPulseNeuron>("Neuron",true);
 if(result.status==TimeLearner::NativeModelBuildStatus::Constructed)
 {
  NativeLearnedCapacitanceState={};
  if(!NativePostTunePhaseDepth)NativePostTunePhase.reset();
  NativeTrainingRequestIntent.Clear();
  NativeRecognition.reset();
  OldDendriteLength=DendriteLength.GetData();LoadedTipSynapseResistance=TipSynapseResistance.GetData();HasLoadedTipSynapseResistance=true;
  CapApplyPending=false;TrainingPhase.SetDataDirect(kPhaseSync);Ready=false;
 }
 return result;
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::InstallNativePreparedModel(TimeLearner::NativeModelSpec specification,
 UEPtr<NPulseNeuron> neuron,UEPtr<NDatasetMatrix> dataset,const std::vector<TimeLearner::InputParameters>& parameters)
{
 if(NativeRecognition || NativePostTunePhase || NativeLiveFinalization || NativeConfiguredPlan || !NativeLearnedCapacitanceState.isEmpty())
 {TimeLearner::NativeModelBuildResult result;result.reason="prepared_model_requires_fresh_owner";return result;}
 auto result=TimeLearner::InstallNativePreparedChildren(*this,std::move(specification),false,neuron,dataset,parameters,
   NativeTrainingOwned,NativeModelDeclaration,NativeProbeControl,NativeTrainingControl,NativeEditFailure);
 Dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);Neuron=GetComponentL<NPulseNeuron>("Neuron",true);
 if(result.status==TimeLearner::NativeModelBuildStatus::Adopted)
 {
  NativeConfiguredText.clear();NativeConfiguredSinks={};NativeTrainingRequestIntent.Clear();
  OldDendriteLength=DendriteLength.GetData();LoadedTipSynapseResistance=TipSynapseResistance.GetData();HasLoadedTipSynapseResistance=true;
  CapApplyPending=false;TrainingPhase.SetDataDirect(kPhaseSync);Ready=false;
 }
 return result;
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::AdoptNativeModel(TimeLearner::NativeModelSpec specification)
{
 if(NativePostTunePhase && !NativePostTunePhase->Done() && !NativePostTunePhaseDepth)
 {TimeLearner::NativeModelBuildResult result;result.reason="native_owned_post_tune_owns_model";return result;}

 if(NativeRecognition)
 {TimeLearner::NativeModelBuildResult result;result.reason="native_recognition_cannot_be_adopted_as_solo";return result;}
 auto result=TimeLearner::InitializeNativeOwnedModel(*this,std::move(specification),false,true,
   NativeTrainingOwned,NativeModelDeclaration,NativeProbeControl,NativeTrainingControl,NativeEditFailure);
 Dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);Neuron=GetComponentL<NPulseNeuron>("Neuron",true);
 if(result.status==TimeLearner::NativeModelBuildStatus::Adopted)
 {
  if(!NativePostTunePhaseDepth)NativePostTunePhase.reset();
  NativeTrainingRequestIntent.Clear();
  OldDendriteLength=DendriteLength.GetData();LoadedTipSynapseResistance=TipSynapseResistance.GetData();HasLoadedTipSynapseResistance=true;
  CapApplyPending=false;TrainingPhase.SetDataDirect(kPhaseSync);Ready=false;
 }
 return result;
}
std::optional<TimeLearner::TrainingCapacitance> NNeuronTimeLearner::ReadNativeTrainingCapacitance()
{
 return TimeLearner::ReadNativeTrainingCapacitance(NativeProbeControl,NativeProbeModelBindings(),
  NativeModelDeclaration,NativeLearnedCapacitanceState);
}
std::optional<TimeLearner::TrainingCapacitanceWitness> NNeuronTimeLearner::ReadNativeTrainingCapacitanceWitness()
{
 return TimeLearner::ReadNativeTrainingCapacitanceWitness(NativeProbeControl,NativeProbeModelBindings(),
  NativeModelDeclaration,NativeLearnedCapacitanceState);
}
QJsonObject NNeuronTimeLearner::BindNativeTrainingCapacitance(double maximumRelativeChange)
{
 if(NativeRecognition)throw std::logic_error("native_recognition_model_is_frozen");
 if(NativeTrainingOwned && TimeLearner::NativeTrainingIsActive(NativeTrainingControl) && !NativeTrainingEditDepth)
  throw std::logic_error("native_training_owns_capacitance_binding");
 if(NativeLearnedCapacitanceState.isEmpty() &&
    (NativeTrainingControl.State()!=TimeLearner::NativeTrainingState::Idle || NativeTrainingControl.References() || NativeTrainingControl.Search()))
  throw std::logic_error("training_capacitance_binding_requires_initial_model_boundary");
 const auto prepared=TimeLearner::PrepareNativeTrainingCapacitanceBinding(NativeProbeControl,NativeProbeModelBindings(),
  NativeModelDeclaration,NativeLearnedCapacitanceState,maximumRelativeChange);
 NativeLearnedCapacitanceState=prepared;
 return NativeLearnedCapacitanceState;
}
TimeLearner::NativeEditResult NNeuronTimeLearner::ApplyNativeTrainingParameters(
 const std::vector<TimeLearner::InputParameters>& requested,
 const std::optional<TimeLearner::TrainingCapacitance>& capacitance)
{
 std::optional<TimeLearner::NativeCapacitanceCorrection> correction;
 try
 {
  correction=TimeLearner::ResolveNativeTrainingCapacitance(NativeProbeControl,NativeProbeModelBindings(),
   NativeModelDeclaration,NativeLearnedCapacitanceState,capacitance);
 }
 catch(const std::exception& error)
 {TimeLearner::NativeEditResult result;result.reason=error.what();return result;}
 // Only preparation above is known to precede all physical mutation. Preserve
 // the existing editor's failure/rollback contract; do not relabel an escaped
 // post-commit exception as an unchanged-model Rejected result.
 return correction?ApplyNativeParameters(requested,*correction):ApplyNativeParameters(requested);
}
QJsonObject NNeuronTimeLearner::ExportNativeLearnedState(const std::string& implementationId)
{
 if(NativeLearnedCapacitanceState.isEmpty())return ExportNativeLearnedStateWithCapacitance(implementationId,nullptr);
 std::string revision;
 const auto correction=TimeLearner::ParseNativeCapacitanceState(QJsonDocument(NativeLearnedCapacitanceState).toJson(QJsonDocument::Compact).toStdString(),revision);
 return ExportNativeLearnedStateWithCapacitance(implementationId,&correction);
}
QJsonObject NNeuronTimeLearner::ExportNativeLearnedState(const std::string& implementationId,const TimeLearner::NativeCapacitanceCorrection& capacitance)
{return ExportNativeLearnedStateWithCapacitance(implementationId,&capacitance);}
TimeLearner::NativeTrainingExport NNeuronTimeLearner::ExportNativeLearnedBoundary(const std::string& implementationId)
{return ExportNativeLearnedBoundary(implementationId,TimeLearner::NativeLearnedStateSink{});}
TimeLearner::NativeTrainingExport NNeuronTimeLearner::ExportNativeLearnedBoundary(const std::string& implementationId,
 const TimeLearner::NativeLearnedStateSink& onStateReady)
{
 TimeLearner::NativeTrainingExport result;
 if(NativeLearnedCapacitanceState.isEmpty())result.learnedState=ExportNativeLearnedStateWithCapacitance(implementationId,nullptr,&result.summary,onStateReady);
 else {
  std::string revision;
  const auto correction=TimeLearner::ParseNativeCapacitanceState(QJsonDocument(NativeLearnedCapacitanceState).toJson(QJsonDocument::Compact).toStdString(),revision);
  result.learnedState=ExportNativeLearnedStateWithCapacitance(implementationId,&correction,&result.summary,onStateReady);
 }
 return result;
}
TimeLearner::NativeTrainingExport NNeuronTimeLearner::ExportNativeLearnedBoundary(const std::string& implementationId,
 const TimeLearner::NativeCapacitanceCorrection& capacitance)
{return ExportNativeLearnedBoundary(implementationId,capacitance,TimeLearner::NativeLearnedStateSink{});}
TimeLearner::NativeTrainingExport NNeuronTimeLearner::ExportNativeLearnedBoundary(const std::string& implementationId,
 const TimeLearner::NativeCapacitanceCorrection& capacitance,const TimeLearner::NativeLearnedStateSink& onStateReady)
{
 TimeLearner::NativeTrainingExport result;
 result.learnedState=ExportNativeLearnedStateWithCapacitance(implementationId,&capacitance,&result.summary,onStateReady);
 return result;
}
QJsonObject NNeuronTimeLearner::ExportNativeLearnedStateWithCapacitance(const std::string& implementationId,
 const TimeLearner::NativeCapacitanceCorrection* capacitance,QJsonObject* trainingSummary,const TimeLearner::NativeLearnedStateSink& onStateReady)
{
 if(NativeRecognition)throw std::logic_error("native_recognition_state_is_not_learned_solo");
 if(NativeProbeControl.Status()==TimeLearner::NativeProbeStatus::Queued || NativeProbeControl.Status()==TimeLearner::NativeProbeStatus::Running)
  throw std::logic_error("native_learned_export_during_probe");
 ValidateNativeModelDeclaration();
 const auto resolved=TimeLearner::ResolveOwnedNativeCapacitance(NativeProbeModelBindings(),NativeModelDeclaration,NativeLearnedCapacitanceState,capacitance);
 capacitance=resolved?&*resolved:nullptr;
 if(NativeConfiguredSinks.onPhysicalModelSnapshot) {
  if(!NativeConfiguredPlan)throw std::logic_error("physical_snapshot_requires_configured_owner");
  auto configuration=*NativeConfiguredPlan;configuration.model=*NativeModelDeclaration;
  const auto snapshot=TimeLearner::CaptureNativePhysicalModelDataAtBoundary(*this,configuration,NativeTrainingControl,
   ReadNativeParameters(),ControllerVersion.GetData(),CalculateMode.GetData(),StructureBuildMode.GetData(),implementationId,capacitance);
  NativeConfiguredSinks.onPhysicalModelSnapshot(snapshot);
 }
 if(trainingSummary) {
  auto exported=TimeLearner::ExportNativeLearnedBoundary(*this,*NativeModelDeclaration,NativeTrainingControl,ReadNativeParameters(),
   ControllerVersion.GetData(),CalculateMode.GetData(),StructureBuildMode.GetData(),implementationId,capacitance,onStateReady);
  *trainingSummary=std::move(exported.summary);return std::move(exported.learnedState);
 }
 if(capacitance)return TimeLearner::ExportNativeLearnedState(*this,*NativeModelDeclaration,NativeTrainingControl,ReadNativeParameters(),
  ControllerVersion.GetData(),CalculateMode.GetData(),StructureBuildMode.GetData(),implementationId,*capacitance);
 return TimeLearner::ExportNativeLearnedState(*this,*NativeModelDeclaration,NativeTrainingControl,ReadNativeParameters(),
  ControllerVersion.GetData(),CalculateMode.GetData(),StructureBuildMode.GetData(),implementationId);
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ImportNativeLearnedState(const QJsonObject& package,const std::string& implementationId)
{
 if(NativePostTunePhase && !NativePostTunePhase->Done() && !NativePostTunePhaseDepth)
 {TimeLearner::NativeModelBuildResult result;result.reason="native_owned_post_tune_owns_model";return result;}

 auto result=TimeLearner::InstallNativeLearnedState(*this,false,package,implementationId,NativeTrainingOwned,NativeModelDeclaration,
  NativeConfiguredPlan,NativeConfiguredText,NativeProbeControl,NativeTrainingControl,NativeEditFailure,NativeLearnedCapacitanceState);
 Dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);Neuron=GetComponentL<NPulseNeuron>("Neuron",true);
 if(result.status==TimeLearner::NativeModelBuildStatus::Adopted)
 {
  if(!NativePostTunePhaseDepth)NativePostTunePhase.reset();
  NativeTrainingRequestIntent.Clear();
  NativeRecognition.reset();
  NativeConfiguredSinks={};
  OldDendriteLength=DendriteLength.GetData();LoadedTipSynapseResistance=TipSynapseResistance.GetData();HasLoadedTipSynapseResistance=true;
  CapApplyPending=false;TrainingPhase.SetDataDirect(NativeTrainingControl.Certificate() && NativeTrainingControl.Certificate()->Exact()?kPhaseDone:kPhaseFailed);Ready=false;
 }
 return result;
}

std::weak_ptr<const void> NNeuronTimeLearner::ObserveNativeRecognitionContext() const
{
 return TimeLearner::NativeRecognitionControl::ObserveNativeRecognitionContext(*this);
}
bool NNeuronTimeLearner::HasNativeRecognitionTrialIdentity(const std::string& runId,const std::string& trialId) const
{
 return TimeLearner::NativeRecognitionControl::HasNativeRecognitionTrialIdentity(*this,runId,trialId);
}
bool NNeuronTimeLearner::IsNativeRecognitionTrialIdle() const
{
 return TimeLearner::NativeRecognitionControl::IsNativeRecognitionTrialIdle(*this);
}
void NNeuronTimeLearner::QueueNativeRecognitionTrial(TimeLearner::NativeRecognitionTrialRequest request)
{
 TimeLearner::NativeRecognitionControl::QueueNativeRecognitionTrial(*this,std::move(request));
}
std::optional<TimeLearner::NativeRecognitionTrialObservation> NNeuronTimeLearner::TakeNativeRecognitionTrialResult()
{
 return TimeLearner::NativeRecognitionControl::TakeNativeRecognitionTrialResult(*this);
}
void NNeuronTimeLearner::CancelNativeRecognitionTrial(const std::string& reason)
{
 TimeLearner::NativeRecognitionControl::CancelNativeRecognitionTrial(*this,reason);
}
QJsonObject NNeuronTimeLearner::ExportNativeRecognitionState(const std::string& implementationId)
{
 return TimeLearner::NativeRecognitionControl::ExportNativeRecognitionState(*this,implementationId);
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ImportNativeRecognitionState(const QJsonObject& package,const std::string& implementationId,TimeLearner::NativeRecognitionProofResolver* resolver)
{
 return ImportNativeRecognitionStateWithBoundary(package,implementationId,{},false,false,resolver);
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ImportNativeFinalizationState(const QJsonObject& package,const std::string& implementationId,
 const TimeLearner::NativeFinalizationBoundary& boundary,TimeLearner::NativeRecognitionProofResolver* resolver)
{
 try{TimeLearner::ValidateNativeFinalizationEntry(*this,boundary,implementationId);}
 catch(const std::exception& error){TimeLearner::NativeModelBuildResult result;result.reason=error.what();return result;}
 return ImportNativeRecognitionStateWithBoundary(package,implementationId,boundary.Document(),false,false,resolver);
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ReplaceNativeRecognitionState(const QJsonObject& package,const std::string& implementationId,TimeLearner::NativeRecognitionProofResolver* resolver)
{
 if(!NativeRecognition){TimeLearner::NativeModelBuildResult result;result.reason="native_recognition_replacement_requires_hold";return result;}
 // Copy before replacement destroys the old hold.
 const auto boundary=NativeRecognition->finalizationBoundary;
 return ImportNativeRecognitionStateWithBoundary(package,implementationId,boundary,false,false,resolver);
}
void NNeuronTimeLearner::BeginNativePostTunePhase(const TimeLearner::NativePostTuneTransactionSpec& spec,const std::string& implementation)
{
 if(NativePostTunePhase && !NativePostTunePhase->Done())throw std::logic_error("native_owned_post_tune_already_running");
 if(!IsReady() || !IsInit() || !NativeRecognition || !NativeEditFailure.empty())
  throw std::logic_error("native_owned_post_tune_requires_initialized_recognition");
 if(NativeRecognition->finalizationClosed)throw std::logic_error("native_finalization_request_already_closed");
 TimeLearner::ValidateNativeOwnedPhaseFrequency(*this);
 NativePostTunePhase=std::make_shared<TimeLearner::NativeOwnedPostTunePhaseImpl<NNeuronTimeLearner>>(*this,spec,implementation);
}
bool NNeuronTimeLearner::NativePostTunePhaseDone() const {return NativePostTunePhase && NativePostTunePhase->Done();}
QJsonObject NNeuronTimeLearner::NativePostTunePhaseReport() const {return NativePostTunePhase?NativePostTunePhase->Report():QJsonObject{};}
QJsonObject NNeuronTimeLearner::NativePostTunePhaseExecution() const {return NativePostTunePhase?NativePostTunePhase->Execution():QJsonObject{};}
void NNeuronTimeLearner::FinishNativePostTunePhase()
{
 if(!NativePostTunePhase || !NativePostTunePhase->Done() || !NativeRecognition || NativeRecognition->finalizationBoundary.isEmpty())return;
 NativeRecognition->finalizationClosed=true;
 const auto controls=NativeRecognition->finalizationBoundary["controls"].toObject()["parameters"].toObject();
 if(controls["CalculateMode"].toInt()==0 && !IsNeedToTrain.IsConnected() && !IsNeedToTrain.UsesExternalDataSource())
  IsNeedToTrain.SetDataDirect(false);
}
void NNeuronTimeLearner::InterruptNativePostTunePhase(const std::string& reason)
{
 if(NativeLiveFinalization && !NativeLiveFinalizationDepth && !NativePostTunePhaseDepth)
  NativeLiveFinalization->Interrupt(reason);
 if(!NativePostTunePhase || NativePostTunePhase->Done())return;
 if(NativePostTunePhaseDepth){NativePostTunePhase->InternalLifecycle(reason);return;}
 NativePostTunePhase->Interrupt(reason);FinishNativePostTunePhase();
}
void NNeuronTimeLearner::CancelNativePostTunePhase(const std::string& reason)
{
 if(!NativePostTunePhase || NativePostTunePhase->Done())return;
 TimeLearner::NativeLifecycleScope scope(NativePostTunePhaseDepth);
 NativePostTunePhase->Cancel(reason);FinishNativePostTunePhase();
}
QJsonObject NNeuronTimeLearner::NativeFinalizationIntent() const
{
 return NativeRecognition?NativeRecognition->finalizationBoundary:QJsonObject{};
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ImportNativeDiagnosticRecognitionState(const QJsonObject& package,const std::string& implementationId)
{
 return ImportNativeRecognitionStateWithBoundary(package,implementationId,{},true);
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ImportNativePhysicalModelData(const QJsonObject& package,const std::string& implementationId)
{
 if(NativePostTunePhaseDepth || (NativeLiveFinalization && !NativeLiveFinalization->Done()))
 {TimeLearner::NativeModelBuildResult result;result.reason="physical_model_data_cannot_enter_owned_finalization";return result;}
 return ImportNativeRecognitionStateWithBoundary(package,implementationId,{},false,true);
}
QJsonObject NNeuronTimeLearner::ExportNativePhysicalModelData(const std::string& implementationId)
{
 return TimeLearner::NativeRecognitionControl::ExportNativePhysicalModelData(*this,implementationId);
}
bool NNeuronTimeLearner::HasNativePhysicalModelData() const
{
 return NativeRecognition && NativeRecognition->physicalDataOnly;
}
TimeLearner::NativeModelBuildResult NNeuronTimeLearner::ImportNativeRecognitionStateWithBoundary(const QJsonObject& package,const std::string& implementationId,
 const QJsonObject& boundary,bool diagnostic,bool physicalData,TimeLearner::NativeRecognitionProofResolver* resolver)
{
 if(NativePostTunePhase && !NativePostTunePhase->Done() && !NativePostTunePhaseDepth)
 {TimeLearner::NativeModelBuildResult result;result.reason="native_owned_post_tune_owns_model";return result;}

 auto result=physicalData?
  TimeLearner::InstallNativePhysicalModelData(*this,false,package,implementationId,NativeTrainingOwned,NativeModelDeclaration,
   NativeConfiguredPlan,NativeConfiguredText,NativeProbeControl,NativeTrainingControl,NativeEditFailure,NativeRecognition):
  TimeLearner::InstallNativeRecognitionState(*this,false,package,implementationId,NativeTrainingOwned,NativeModelDeclaration,
   NativeConfiguredPlan,NativeConfiguredText,NativeProbeControl,NativeTrainingControl,NativeEditFailure,NativeRecognition,boundary,diagnostic,resolver);
 Dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);Neuron=GetComponentL<NPulseNeuron>("Neuron",true);
 if(result.status==TimeLearner::NativeModelBuildStatus::Adopted)
 {
  if(!NativePostTunePhaseDepth)NativePostTunePhase.reset();
  NativeTrainingRequestIntent.Clear();
  if(physicalData){NativeLiveFinalization.reset();NativeLearnedCapacitanceState={};}
  NativeConfiguredSinks={};OldDendriteLength=DendriteLength.GetData();
  LoadedTipSynapseResistance=TipSynapseResistance.GetData();HasLoadedTipSynapseResistance=true;
  CapApplyPending=false;TrainingPhase.SetDataDirect(physicalData?kPhaseSync:kPhaseDone);Ready=false;
 }
 return result;
}
void NNeuronTimeLearner::ConfigureNativeFinalization(const TimeLearner::NativeLiveFinalizationSpec& specification)
{
 if(NativeRecognition || TimeLearner::NativeTrainingIsActive(NativeTrainingControl) ||
    (NativeLiveFinalization && NativeLiveFinalization->Pending()))
  throw std::logic_error("live_finalization_configuration_requires_idle_solo");
 NativeLiveFinalization=std::make_shared<TimeLearner::NativeLiveFinalization>(specification);
}
bool NNeuronTimeLearner::HasNativeFinalizationPlan() const {return bool(NativeLiveFinalization);}
void NNeuronTimeLearner::ValidateNativeFinalizationPlan() const
{
 if(!NativeLiveFinalization)throw std::logic_error("live_finalization_plan_missing");
 NativeLiveFinalization->CheckControls(*this);
}
void NNeuronTimeLearner::CancelNativeLiveFinalization(const std::string& reason)
{
 if(!NativeLiveFinalization || NativeLiveFinalization->Done())return;
 if(TimeLearner::NativeTrainingIsActive(NativeTrainingControl))
 {
  NativeTrainingControl.ExternalStop(TimeLearner::BindNativeTraining(*this,NativeProbeControl,NativeTrainingEditDepth));
  NativeLiveFinalization->TrainingFinished(*this,Environment->GetTime().GetDoubleTime());
 }
 if(NativePostTunePhase && !NativePostTunePhase->Done())CancelNativePostTunePhase(reason);
 NativeLiveFinalization->ObservePhase(*this);
 NativeLiveFinalization->CancelBeforeEntry(reason);
 if(CalculateMode.GetData()==0 && !IsNeedToTrain.IsConnected() && !IsNeedToTrain.UsesExternalDataSource())
  IsNeedToTrain.SetDataDirect(false);
}
bool NNeuronTimeLearner::NativeLiveFinalizationDone() const {return NativeLiveFinalization && NativeLiveFinalization->Done();}
QJsonObject NNeuronTimeLearner::NativeLiveFinalizationReport() const {return NativeLiveFinalization?NativeLiveFinalization->Report():QJsonObject{};}
QJsonObject NNeuronTimeLearner::NativeLiveTrainingSummary() const {return NativeLiveFinalization?NativeLiveFinalization->TrainingSummary():QJsonObject{};}
void NNeuronTimeLearner::BeginNativeTraining(TimeLearner::NativeTrainingPlan plan,bool recaptureReferences)
{
 if(NativeRecognition)throw std::logic_error("native_recognition_requires_explicit_solo_import_or_cold_model");
 if(TimeLearner::NativeTrainingIsActive(NativeTrainingControl))
  throw std::logic_error("native_training_already_active");
 if(NativeLiveFinalization && (IsNeedToTrain.IsConnected() || IsNeedToTrain.UsesExternalDataSource()) && !IsNeedToTrain.GetData())
  throw std::logic_error("live_finalization_external_request_not_active");
 NativeTrainingRequestIntent.Clear();
 NativeTrainingOwned=true;NativeProbeControl.ResetControl();
 if(recaptureReferences)NativeTrainingControl.InvalidateTarget();else NativeTrainingControl.ResetControl();
 if(!NativeLiveFinalization || (!IsNeedToTrain.IsConnected() && !IsNeedToTrain.UsesExternalDataSource()))
  IsNeedToTrain.SetDataDirect(true);
 TrainingPhase.SetDataDirect(kPhaseSync);
 try
 {
  if(!IsReady() || !IsInit())throw std::invalid_argument("native_training_requires_initialized_ready_learner");
  if(!NativeEditFailure.empty())throw std::invalid_argument("native_model_requires_repair_after_failed_edit");
  if(SyncCapacitanceTrim.GetData()>0)throw std::invalid_argument("native_training_capacitance_trim_not_yet_supported");
  if(NativeLiveFinalization)
  {
   ValidateNativeFinalizationPlan();
   NativeLiveFinalization->RequireArmed();
   TimeLearner::ValidateNativeOwnedPhaseFrequency(*this);
   NativeLiveFinalization->CheckTrainingDesign(*this,false);
  }
  else if(EnablePostTrainTuning.GetData() || AutoCalibrateFixedLTZThreshold.GetData())
   throw std::invalid_argument("native_training_post_tune_calibration_not_yet_supported");
  const auto neuron=GetComponentL<NPulseNeuron>("Neuron",true);
  if(!neuron || neuron->UseElementDefaults.GetData())
   throw std::invalid_argument("native_training_requires_storage_owned_physics");
  ValidateNativeModelDeclaration();
  const auto requestControls=TimeLearner::ReadNativeFinalizationControls(*this);
  const double startedTime=Environment->GetTime().GetDoubleTime();
  NativeTrainingControl.Start(std::move(plan),TimeLearner::BindNativeTraining(*this,NativeProbeControl,NativeTrainingEditDepth),
      Environment->GetTime().GetDoubleTime(),TimeLearner::NativeTrainingWallTime());
  NativeTrainingRequestIntent.Capture(requestControls,NativeTrainingControl,startedTime);
  if(NativeLiveFinalization)NativeLiveFinalization->Started(*this);
 }
 catch(const std::exception& error)
 {
  NativeTrainingControl.FailConfiguration(error.what());
  if(NativeLiveFinalization)NativeLiveFinalization->FailConfiguration(error.what());
 }
 catch(...)
 {
  NativeTrainingControl.FailConfiguration("native_training_start_exception");
  if(NativeLiveFinalization)NativeLiveFinalization->FailConfiguration("native_training_start_exception");
 }
}
TimeLearner::ResistanceDomainAssessment NNeuronTimeLearner::AssessNativeTrainingResistanceDomain(
 const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex,
 const std::optional<TimeLearner::TrainingCapacitance>& requested)
{
 std::optional<TimeLearner::NativeCapacitanceCorrection> resolved;
 try
 {
  resolved=TimeLearner::ResolveNativeTrainingCapacitance(NativeProbeControl,NativeProbeModelBindings(),
   NativeModelDeclaration,NativeLearnedCapacitanceState,requested);
 }
 catch(const std::exception& error)
 {
  TimeLearner::ResistanceDomainAssessment failed;failed.geometry=geometry;failed.inputIndex=inputIndex;
  failed.capacitance=requested;failed.reason=error.what();return failed;
 }
 // Preserve native failure/modelMayHaveChanged diagnostics after delegation.
 auto result=AssessNativeResistanceDomainWithCapacitance(geometry,inputIndex,resolved?&*resolved:nullptr,bool(resolved));
 if(requested && result.effectiveCapacitance &&
    !TimeLearner::TrainingCapacitanceReadbackMatches(requested,result.effectiveCapacitance))
 {result.status=TimeLearner::ResistanceDomainStatus::Unsupported;result.reason="training_domain_capacitance_readback_mismatch";}
 result.capacitance=requested;
 return result;
}
TimeLearner::ResistanceDomainAssessment NNeuronTimeLearner::AssessNativeResistanceDomain(
 const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex)
{return AssessNativeResistanceDomainWithCapacitance(geometry,inputIndex,nullptr);}
TimeLearner::ResistanceDomainAssessment NNeuronTimeLearner::AssessNativeResistanceDomain(
 const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex,
 const TimeLearner::NativeCapacitanceCorrection& capacitance)
{return AssessNativeResistanceDomainWithCapacitance(geometry,inputIndex,&capacitance);}
TimeLearner::ResistanceDomainAssessment NNeuronTimeLearner::AssessNativeResistanceDomainWithCapacitance(
 const std::vector<TimeLearner::InputParameters>& geometry,std::size_t inputIndex,
 const TimeLearner::NativeCapacitanceCorrection* capacitance,bool recordTrainingCapacitance)
{
 TimeLearner::ResistanceDomainAssessment result;result.geometry=geometry;result.inputIndex=inputIndex;
 try
 {
  if(NativeTrainingOwned && TimeLearner::NativeTrainingIsActive(NativeTrainingControl) && !NativeTrainingEditDepth)
   throw std::logic_error("native_training_owns_domain_preview");
  if(NormalizationMode.GetData()!=1)throw std::invalid_argument("native_resistance_domain_requires_n1");
  const auto resolved=TimeLearner::ResolveOwnedNativeCapacitance(NativeProbeModelBindings(),NativeModelDeclaration,NativeLearnedCapacitanceState,capacitance);
  capacitance=resolved?&*resolved:nullptr;
  if(capacitance && capacitance->baseline["schema_version"]==QJsonValue(2) &&
   (!NativeModelDeclaration || capacitance->baseline["model_spec"]!=QJsonValue(TimeLearner::EncodeNativeModelSpec(*NativeModelDeclaration))))
   throw std::invalid_argument("capacitance_declaration_mismatch");
  const auto policy=TimeLearner::NativeOwnerEditSpec(*this,NativeModelDeclaration,geometry,
   PreferConfiguredResistanceMinFloor.GetData()?std::max(0.,ConfiguredResistanceMin.GetData()):0.);
  if(capacitance)result=TimeLearner::AssessNativeInputResistanceDomain(NativeProbeControl,NativeProbeModelBindings(),DendriteLength.GetData(),
   geometry,policy,inputIndex,NativeModelDeclaration?NativeModelDeclaration->scaleInhibitionWithInput:true,*capacitance,recordTrainingCapacitance);
  else result=TimeLearner::AssessNativeInputResistanceDomain(NativeProbeControl,NativeProbeModelBindings(),DendriteLength.GetData(),
   geometry,policy,inputIndex,NativeModelDeclaration?NativeModelDeclaration->scaleInhibitionWithInput:true);
  if(result.modelMayHaveChanged)NativeEditFailure=result.reason;
 }
 catch(const std::exception& error){result.reason=error.what();}
 return result;
}
QJsonObject NNeuronTimeLearner::CaptureNativeCapacitanceBaseline()
{
 return TimeLearner::CaptureNativeCapacitanceBaseline(NativeProbeControl,NativeProbeModelBindings());
}
QJsonObject NNeuronTimeLearner::CaptureBoundNativeCapacitanceBaseline()
{
 if(!NativeModelDeclaration)throw std::logic_error("capacitance_requires_native_model_declaration");
 return TimeLearner::CaptureBoundNativeCapacitanceBaseline(NativeProbeControl,NativeProbeModelBindings(),*NativeModelDeclaration);
}
void NNeuronTimeLearner::ValidateAppliedNativeCapacitanceState(const QJsonObject& state)
{
 if(!NativeModelDeclaration)throw std::logic_error("capacitance_requires_native_model_declaration");
 TimeLearner::ValidateAppliedNativeCapacitanceState(NativeProbeModelBindings(),*NativeModelDeclaration,state);
}
TimeLearner::NativeCapacitanceEditResult NNeuronTimeLearner::ApplyNativeCapacitanceScale(const QJsonObject& baseline,
 const std::map<std::string,double>& scales,double maximumRelativeChange)
{
 TimeLearner::NativeCapacitanceEditResult result;
 try
 {
  if(NativeRecognition)throw std::logic_error("native_recognition_model_is_frozen");
  if(NativeTrainingOwned && TimeLearner::NativeTrainingIsActive(NativeTrainingControl) && !NativeTrainingEditDepth)
   throw std::logic_error("native_training_owns_model_editor");
  TimeLearner::NativeLifecycleScope scope(NativeTrainingEditDepth);
  TimeLearner::NativeCapacitanceCorrection requested;requested.baseline=baseline;requested.membraneScales=scales;
  requested.maximumRelativeChange=maximumRelativeChange;
  const auto resolved=TimeLearner::ResolveOwnedNativeCapacitance(NativeProbeModelBindings(),NativeModelDeclaration,NativeLearnedCapacitanceState,&requested);
  if(baseline["schema_version"]==QJsonValue(2) &&
   (!NativeModelDeclaration || baseline["model_spec"]!=QJsonValue(TimeLearner::EncodeNativeModelSpec(*NativeModelDeclaration))))
   throw std::invalid_argument("capacitance_declaration_mismatch");
  result=TimeLearner::ApplyNativeCapacitanceScale(NativeProbeControl,NativeProbeModelBindings(),*resolved);
  if(result.status==TimeLearner::NativeEditStatus::Applied && !result.capacitanceState.isEmpty())
   NativeLearnedCapacitanceState=result.capacitanceState;
  if(result.modelMayHaveChanged && result.status==TimeLearner::NativeEditStatus::Failed)NativeEditFailure=result.reason;
 }
 catch(const std::exception& error){result.reason=error.what();}
 return result;
}

TimeLearner::NativeEditResult NNeuronTimeLearner::ApplyNativeParameters(const std::vector<TimeLearner::InputParameters>& requested)
{return ApplyNativeParametersWithCapacitance(requested,nullptr);}
TimeLearner::NativeEditResult NNeuronTimeLearner::ApplyNativeParameters(const std::vector<TimeLearner::InputParameters>& requested,
 const TimeLearner::NativeCapacitanceCorrection& capacitance)
{return ApplyNativeParametersWithCapacitance(requested,&capacitance);}
TimeLearner::NativeEditResult NNeuronTimeLearner::ApplyNativeParametersWithCapacitance(const std::vector<TimeLearner::InputParameters>& requested,
 const TimeLearner::NativeCapacitanceCorrection* capacitance)
{
 if(NativeRecognition)
 {TimeLearner::NativeEditResult result;result.reason="native_recognition_model_is_frozen";return result;}
 TimeLearner::NativeEditResult result;
 std::unique_ptr<TimeLearner::NativeLifecycleScope> lifecycle;
 std::optional<TimeLearner::NativeCapacitanceCorrection> resolved;
 try
 {
  if(NativeTrainingOwned && TimeLearner::NativeTrainingIsActive(NativeTrainingControl) && !NativeTrainingEditDepth)
   throw std::logic_error("native_training_owns_model_editor");
  resolved=TimeLearner::ResolveOwnedNativeCapacitance(NativeProbeModelBindings(),NativeModelDeclaration,NativeLearnedCapacitanceState,capacitance);
  capacitance=resolved?&*resolved:nullptr;
  if(capacitance)lifecycle=std::make_unique<TimeLearner::NativeLifecycleScope>(NativeTrainingEditDepth);
  if(NormalizationMode.GetData()!=0 && NormalizationMode.GetData()!=1)
   throw std::runtime_error("invalid_native_normalization_mode");
  TimeLearner::CheckNativeParameterMirrorAssignments(*this,requested);
  if(capacitance && capacitance->baseline["schema_version"]==QJsonValue(2) &&
   (!NativeModelDeclaration || capacitance->baseline["model_spec"]!=QJsonValue(TimeLearner::EncodeNativeModelSpec(*NativeModelDeclaration))))
   throw std::invalid_argument("capacitance_declaration_mismatch");
  const auto spec=TimeLearner::NativeOwnerEditSpec(*this,NativeModelDeclaration,requested,
   PreferConfiguredResistanceMinFloor.GetData()?std::max(0.,ConfiguredResistanceMin.GetData()):0.);
  if(capacitance)result=TimeLearner::ApplyNativeInputParameters(NativeProbeControl,NativeProbeModelBindings(),DendriteLength.GetData(),requested,spec,*capacitance);
  else result=TimeLearner::ApplyNativeInputParameters(NativeProbeControl,NativeProbeModelBindings(),DendriteLength.GetData(),requested,spec);
  if(result.status==TimeLearner::NativeEditStatus::Applied)
  {
   // Mirror the verified physical readback without writing connected sources.
   TimeLearner::MirrorNativeParameters(*this,result.effective);
   OldDendriteLength=DendriteLength.GetData();
   LoadedTipSynapseResistance=TipSynapseResistance.GetData();HasLoadedTipSynapseResistance=true;
   if(!result.minimumResistance.empty())
   {
    ResistanceMinByInput.SetDataDirect(result.minimumResistance);ResistanceMaxByInput.SetDataDirect(result.maximumResistance);
    ResistanceMin.SetDataDirect(*std::max_element(result.minimumResistance.begin(),result.minimumResistance.end()));
    ResistanceMax.SetDataDirect(*std::min_element(result.maximumResistance.begin(),result.maximumResistance.end()));
    std::vector<double> ratios;
    for(std::size_t i=0;i<result.minimumResistance.size();++i)
     ratios.push_back(result.minimumResistance[i]/GetTargetMembraneResistance(int(i)));
    ResistanceMinRatioByInput.SetDataDirect(ratios);
    ResistanceMinRatio.SetDataDirect(*std::max_element(ratios.begin(),ratios.end()));
   }
   if(!result.capacitanceState.isEmpty())NativeLearnedCapacitanceState=result.capacitanceState;
   NativeEditFailure.clear();
  }
  else if(result.modelMayHaveChanged)NativeEditFailure=result.reason;
 }
 catch(const std::exception& error)
 {
  result.reason=error.what();
  if(result.modelMayHaveChanged)
  {
   result.status=TimeLearner::NativeEditStatus::Failed;
   NativeEditFailure=result.reason;
  }
 }
 if(capacitance)
 {
  Neuron=GetComponentL<NPulseNeuron>("Neuron",true);
  Dataset=GetComponentL<NDatasetMatrix>("DatasetMatrix",true);
 }
 return result;
}

void NNeuronTimeLearner::UpdateComputationOrder(void)
{
 int position = 0;
 if(Dataset)
  SetComponentPosition(Dataset->GetName(), position++);
 if(Neuron)
  SetComponentPosition(Neuron->GetName(), position++);
}

/// Reset runtime counters / iteration state
bool NNeuronTimeLearner::AReset(void)
{
 if(NativeRecognition)
 {
  NativeRecognition->trials.Cancel("learner_reset");
  CapApplyPending=false;CountIteration=0;IterationActive=false;TrainingPhase.SetDataDirect(kPhaseDone);return true;
 }
 if(NativeTrainingOwned)
 {
  CapApplyPending=false;CountIteration=0;IterationActive=false;
  HasPrevIteration=false;HasPrevPeakSnapshot=false;IsFirstBeat=true;
  TrainingPhase.SetDataDirect(kPhaseSync);
  return true;
 }
 // A dynamics-only Reset cannot repair a rejected graph; retry through Build.
 if(NativeEditFailure.rfind("legacy_lifecycle_",0)==0)return true;
 TipResistanceFrozenAfterSync.SetDataDirect(false);
 ResyncAfterNormalizationCount.SetDataDirect(0);
 CapApplyPending = true;
 ApplyLoadedAnchorProperties();
 
 // Snapshot only a cold topology (all L<=1). Trained samples (L=49 41 25 1 in
 // Parameters_00.xml) must not become the "untrained" baseline.
 const bool do_reset_untrained = ResetToUntrainedState.GetData();
 if(!HasUntrainedSnapshot && !do_reset_untrained
    && StructureLooksUntrained(DendriteLength.GetData()))
 {
  bool any_initial = false;
  for(size_t i = 0; i < InitialSomaPotential.size(); ++i)
  {
   if(InitialSomaPotential[i] > 0.0)
   {
    any_initial = true;
    break;
   }
  }
  if(any_initial)
  {
   UntrainedDendriteLength = DendriteLength.GetData();
   UntrainedNumSynapse = NumSynapse.GetData();
   UntrainedInitialSomaPotential = InitialSomaPotential.GetData();
   UntrainedTipSynapseResistance = TipSynapseResistance.GetData();
   HasUntrainedSnapshot = true;
  }
 }
 
 // Drop a contaminated snapshot taken before this guard existed (trained L).
 if(HasUntrainedSnapshot && !StructureLooksUntrained(UntrainedDendriteLength))
  HasUntrainedSnapshot = false;
 
 if(do_reset_untrained)
 {
  ResetToUntrainedState.SetDataDirect(false);
  if(!ResetToUntrained())
  {
   TrainingPhase.SetDataDirect(kPhaseFailed);
   return TimeLearner::NativeLearnerLifecycle::RecordLegacyLifecycleFailure(*this,"legacy_lifecycle_reset_untrained_failed");
  }
 }
 else
 {
  // Load / ordinary Reset: Parameters may keep IsNeedToTrain=1 with Fixed LTZ.
  ApplyActiveLtzThreshold();
 }
 
 UEPtr<NPulseNeuron> n_in = GetComponentL<NPulseNeuron>(std::string("Neuron"),true);
 if(n_in)
 {
  UEPtr<NLTZone> ltzone = n_in->GetComponentL<NLTZone>("LTZone");
  if(ltzone)
   ltzone->Threshold = LTZThreshold;
 }
 
 if(Dataset)
 {
  Dataset->Reset();
  if(!SyncInputPatternToDataset())
  {
   TrainingPhase.SetDataDirect(kPhaseFailed);
   return TimeLearner::NativeLearnerLifecycle::RecordLegacyLifecycleFailure(*this,"legacy_lifecycle_reset_dataset_failed");
  }
 }
 
 NPulseGeneratorTransit *gen = GetDatasetGenerator();
 if(gen)
  PrevPulseCounter = gen->PulseCounter;
 PrevGenOutput = 0.0;
 IterationActive = false;
 HasPrevIteration = false;
 HasPrevPeakSnapshot = false;
 StructuralAmpTracker.Reset(static_cast<size_t>(std::max(0, NumInputDendrite.GetData())),
  kMaxSynapsesPerDend);
 if(int(DendLastAbsDt.size()) != NumInputDendrite.GetData())
  ResizeSyncVectors(NumInputDendrite.GetData());
 else
 {
  const double large_dt = (IterationGap.GetData() > 0.0 ? IterationGap.GetData() : 0.5) + 0.001;
  std::fill(DendLastAbsDt.begin(), DendLastAbsDt.end(), large_dt);
  std::fill(NoImproveCount.begin(), NoImproveCount.end(), 0);
  if(int(NoImproveResistanceCount.size()) != NumInputDendrite.GetData())
   NoImproveResistanceCount.assign(NumInputDendrite.GetData(), 0);
  else
   std::fill(NoImproveResistanceCount.begin(), NoImproveResistanceCount.end(), 0);
  if(int(AmpDtSkipCount.size()) != NumInputDendrite.GetData())
   AmpDtSkipCount.assign(NumInputDendrite.GetData(), 0);
  else
   std::fill(AmpDtSkipCount.begin(), AmpDtSkipCount.end(), 0);
  if(int(RmaxDwellCount.size()) != NumInputDendrite.GetData())
   RmaxDwellCount.assign(NumInputDendrite.GetData(), 0);
  else
   std::fill(RmaxDwellCount.begin(), RmaxDwellCount.end(), 0);
  if(int(RmaxOvershootLengthGrow.size()) != NumInputDendrite.GetData())
   RmaxOvershootLengthGrow.assign(NumInputDendrite.GetData(), false);
  else
   std::fill(RmaxOvershootLengthGrow.begin(), RmaxOvershootLengthGrow.end(), false);
  if(int(RmaxOvershootLengthCooldown.size()) != NumInputDendrite.GetData())
   RmaxOvershootLengthCooldown.assign(NumInputDendrite.GetData(), 0);
  else
   std::fill(RmaxOvershootLengthCooldown.begin(), RmaxOvershootLengthCooldown.end(), 0);
  if(DendBestEffortSynced.size() != DendLastAbsDt.size())
   DendBestEffortSynced.assign(DendLastAbsDt.size(), false);
  else
   std::fill(DendBestEffortSynced.begin(), DendBestEffortSynced.end(), false);
 }
 PulseIndexInIter = 0;
 ActiveMeasureSoma = -1;
 WaitingPeakAfterLastPulse = false;
 IsFirstBeat = true;
 return true;
}

/// Compare two patterns within tolerance e
bool NNeuronTimeLearner::CompareInputPatterns(MDMatrix<double> prev_input_pattern, MDMatrix<double> input_pattern, double e)
{
 bool res(true);
 for(int i = 0; i < NumInputDendrite; i++)
 {
  if(fabs(prev_input_pattern[i] - input_pattern[i]) > e)
  {
   res = false;
   break;
  }
 }
 return res;
}


// --------------------------
// Structure adaptation
// --------------------------

/// Apply DendStatus length change for dendrite/pulse num
bool NNeuronTimeLearner::ChangeDendriteLength(int num)
{
 if(num < 0 || num >= NumInputDendrite - 1)
  return true;
 if(!DendStatus[num])
  return true;
 
 // Preserve other statuses, apply only this dendrite via the batch path.
 std::vector<int> saved = DendStatus;
 for(int i = 0; i < NumInputDendrite - 1; ++i)
 {
  if(i != num)
   DendStatus[i] = 0;
 }
 const bool ok = ApplyPendingDendriteLengthChanges();
 DendStatus = saved;
 return ok;
}


/// Grow/shrink pending length; synapses applied separately in Finish
bool NNeuronTimeLearner::ApplyPendingDendriteLengthChanges(void)
{
 CapApplyPending = true;
 bool res(true);
 std::vector<int> changed;
 changed.reserve(static_cast<size_t>(std::max(0, NumInputDendrite.GetData() - 1)));
 
 for(int i = 0; i < NumInputDendrite - 1; ++i)
 {
  const bool peak_valid = (i < int(SomaPeakValid.size())) && SomaPeakValid[static_cast<size_t>(i)];
  const bool length_settled = (i < int(DendLastAbsDt.size()))
   && DendLastAbsDt[static_cast<size_t>(i)] <= SyncTolerance.GetData();
 const bool rmax_overshoot_grow = IsParametricNormalization()
  && EnableRmaxLengthEscape.GetData()
   && (i < int(RmaxOvershootLengthGrow.size()))
   && RmaxOvershootLengthGrow[static_cast<size_t>(i)];
  // W3c: forced Rmax-overshoot grow must not be cleared by settle.
  if(peak_valid && length_settled && !rmax_overshoot_grow)
  {
   DendStatus[i] = 0;
   continue;
  }
  // W3c defense: flag alone is enough if restore wiped DendStatus to 0.
  if(!DendStatus[i] && rmax_overshoot_grow)
   DendStatus[i] = 1;
  if(!DendStatus[i])
   continue;
  if((DendStatus[i] == -1) && (DendriteLength[i] < 2))
  {
   DendStatus[i] = 0;
   continue;
  }
  if((DendStatus[i] == 1) && (DendriteLength[i] >= MaxDendriteLength))
  {
   DendStatus[i] = 0;
   if(i < int(RmaxOvershootLengthGrow.size()))
    RmaxOvershootLengthGrow[static_cast<size_t>(i)] = false;
   continue;
  }
  
  if(i >= int(OldDendriteLength.size()))
   OldDendriteLength.resize(static_cast<size_t>(i + 1), DendriteLength[i]);
  OldDendriteLength[i] = DendriteLength[i];
  
  const int direction = (DendStatus[i] > 0) ? 1 : -1;
  int delta = 1;
  if(i < int(Dissynchronization.size()) && EstDelayPerSeg > 1e-9)
  {
   delta = int(std::round(fabs(Dissynchronization[static_cast<size_t>(i)]) / EstDelayPerSeg));
   if(delta < 1)
    delta = 1;
   if(delta > kMaxLengthStep)
    delta = kMaxLengthStep;
  }
  
  // Anti-overshoot: do not jump past needed±SyncTolerance on the cable model.
  if(EstDelayPerSeg > 1e-9 && i < int(Dissynchronization.size()))
  {
   const double delay_now = DelayLenOf(i);
   const double dsyn = Dissynchronization[static_cast<size_t>(i)];
   const double tol = SyncTolerance.GetData();
   if(direction > 0 && dsyn > 0.0)
   {
    const double needed_est = delay_now + dsyn;
    int max_delta = int(std::floor((needed_est + tol - delay_now) / EstDelayPerSeg + 1e-9));
    if(max_delta < 1)
     max_delta = 1;
    if(delta > max_delta)
     delta = max_delta;
   }
   else if(direction < 0 && dsyn < 0.0)
   {
    const double needed_est = delay_now + dsyn; // dsyn negative
    int max_delta = int(std::floor((delay_now - (needed_est - tol)) / EstDelayPerSeg + 1e-9));
    if(max_delta < 1)
     max_delta = 1;
    if(delta > max_delta)
     delta = max_delta;
   }
  }
  // W3c: forced overshoot grow is exactly +1 segment even when Dissync≈0.
  if(rmax_overshoot_grow && direction > 0)
   delta = 1;
  // W3c: never shrink while TipR is pegged at ResistanceMax — cable-model
  // prefer-shorter would undo attenuation DOF and re-freeze overshoot.
  if(IsParametricNormalization() && EnableRmaxLengthEscape.GetData() && direction < 0
     && i < int(TipSynapseResistance.size()))
  {
   const double rmax_ap = GetResistanceMaxForInput(i);
   if(rmax_ap > 0.0
      && TipSynapseResistance[static_cast<size_t>(i)] >= rmax_ap * (1.0 - 1e-9))
   {
    DendStatus[i] = 0;
    continue;
   }
  }
  
  if(direction > 0)
  {
   const int room = MaxDendriteLength.GetData() - DendriteLength[i];
   if(room < 1)
   {
    DendStatus[i] = 0;
    continue;
   }
   if(delta > room)
    delta = room;
  }
  else
  {
   const int room = DendriteLength[i] - 1;
   if(room < 1)
   {
    DendStatus[i] = 0;
    continue;
   }
   if(delta > room)
    delta = room;
  }
  
  DendriteLength[i] += direction * delta;
  LastLengthDelta = delta;
  LastLengthDeltaDendrite = i;
  changed.push_back(i);
 }
 
 if(changed.empty())
  return true;

 // A dendrite-length change can alter the shared soma peak for every input.
 // Cached structural amplitude brackets must be re-measured on the new shape.
 StructuralAmpTracker.InvalidateAll();
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "ApplyPendingDendriteLengthChanges: changed=[";
  for(size_t k = 0; k < changed.size(); ++k)
  {
   if(k) oss << ',';
   oss << changed[k] << ":" << OldDendriteLength[changed[k]]
       << "->" << DendriteLength[changed[k]];
  }
  oss << "] len=[";
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   if(i) oss << ',';
   oss << DendriteLength[i];
  }
  oss << "]";
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 
 if(!Neuron)
  return false;
 
 NPulseGeneratorTransit *gen = GetDatasetGenerator();
 // Preserve external listeners on Generator1.Output while retargeting synapses.
 
 Neuron->NumDendriteMembranePartsVec = DendritePartsWithInhHeadroom();
 Neuron->StructureBuildMode = 2;
 if(!Neuron->Build())
 {
  LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
   "ApplyPendingDendriteLengthChanges: Neuron->Build failed");
  return false;
 }
 EnsureInhSynapsesForAllTips();
 
 // Neuron->Build already creates tip membranes with default NumExcitatorySynapses=1
 // and cable/PosNeg links. Only rebuild a tip when synapse count must change;
 // a blanket tip->Build() after cable linking has left ExcSynapse Input dead
 // for Dataset fan-out on newly added distal segments.
 for(int i : changed)
 {
  UEPtr<NPulseMembrane> tip = Neuron->GetComponentL<NPulseMembrane>(
   MakeLearnerDendriteName(i + 1, DendriteLength[i]), true);
  if(!tip)
  {
   LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
    std::string("ApplyPendingDendriteLengthChanges: missing tip ")
     + MakeLearnerDendriteName(i + 1, DendriteLength[i]));
   return false;
  }
  if(int(tip->NumExcitatorySynapses) != NumSynapse[i])
  {
   tip->NumExcitatorySynapses = NumSynapse[i];
   tip->Build();
   ApplyElementDefaultsToMembrane(Neuron, tip.Get());
   SetAdditionalSynapseResistance(tip.Get(), SynapseResistanceStep.GetData());
  }
  if(!tip->GetActivity())
   tip->SetActivity(true);
  if(!tip->IsInit())
   tip->Init();
  
  if(DendriteLength[i] > OldDendriteLength[i] && DendriteLength[i] > 1)
  {
   UEPtr<NPulseMembrane> prevdendrite = Neuron->GetComponentL<NPulseMembrane>(
    MakeLearnerDendriteName(i + 1, OldDendriteLength[i]), true);
   // Previous tip keeps one ExcSynapse for structure, but must not stay
   // driven by Dataset — RelinkDendriteSynapsesToDataset disconnects it.
   if(prevdendrite && int(prevdendrite->NumExcitatorySynapses) != 1)
   {
    prevdendrite->NumExcitatorySynapses = 1;
    prevdendrite->Build();
   }
  }
 }
 
 Neuron->Reset();
 Neuron->InvalidateActiveComponentsCache();
 if(IsParametricNormalization() && !UpdateResistanceBoundsFromMembranes())
  return false;
 
 for(int d = 0; d < NumInputDendrite; ++d)
 {
  bool linked = RelinkDendriteSynapsesToDataset(d);
  // After length change, a failed tip link often leaves amp=0; one Build+Relink retry.
  if(!linked)
  {
   const bool was_changed = std::find(changed.begin(), changed.end(), d) != changed.end();
   if(was_changed)
   {
    UEPtr<NPulseMembrane> tip = Neuron->GetComponentL<NPulseMembrane>(
     MakeLearnerDendriteName(d + 1, DendriteLength[d]), true);
    if(tip)
    {
     tip->NumExcitatorySynapses = NumSynapse[d];
     tip->Build();
     ApplyElementDefaultsToMembrane(Neuron, tip.Get());
     SetAdditionalSynapseResistance(tip.Get(), SynapseResistanceStep.GetData());
     if(!tip->GetActivity())
      tip->SetActivity(true);
     if(!tip->IsInit())
      tip->Init();
     if(EnableDebug.GetData() && RDK::GetLogger())
     {
      std::ostringstream oss;
      oss << "ApplyPendingDendriteLengthChanges: tip Build+Relink retry dend="
          << d << " L=" << DendriteLength[d] << " Ns=" << NumSynapse[d];
      RDK::GetLogger()->LogMessageEx(RDK_EX_WARNING, "NNeuronTimeLearner", oss.str());
     }
     linked = RelinkDendriteSynapsesToDataset(d);
    }
   }
  }
  res &= linked;
 }
 
 for(int d : changed)
 {
  if(d < 0 || d >= int(DendriteLength.size()) || d >= int(OldDendriteLength.size()))
   continue;
  const int deltaL = DendriteLength[static_cast<size_t>(d)] - OldDendriteLength[static_cast<size_t>(d)];
  const bool rmax_overshoot_grow = IsParametricNormalization()
   && EnableRmaxLengthEscape.GetData()
   && (d < int(RmaxOvershootLengthGrow.size()))
   && RmaxOvershootLengthGrow[static_cast<size_t>(d)];
  if(rmax_overshoot_grow)
  {
   // Keep TipR at ResistanceMax — feedforward would drop R and re-open oscillation.
   const double rmax = GetResistanceMaxForInput(d);
   SetTipSynapseResistanceOnComponent(d, rmax);
   if(d < int(ResistanceStatus.size()))
    ResistanceStatus[static_cast<size_t>(d)] = 1;
   RmaxOvershootLengthGrow[static_cast<size_t>(d)] = false;
   if(d < int(RmaxOvershootLengthCooldown.size()))
    RmaxOvershootLengthCooldown[static_cast<size_t>(d)] = 0;
   if(EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "AmpDtAudit RmaxOvershoot length applied +dL=" << deltaL
        << " dend=" << d << " keep Rmax=" << rmax;
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
   }
  }
  else
   FeedforwardResistanceOnLengthGrow(d, deltaL);
}
 
 if(gen)
  gen->Reset();
 return res;
}


/// Apply SynapseStatus count change for dendrite/pulse num
bool NNeuronTimeLearner::ChangeSynapseNumber(int num)
{
 if(IsParametricNormalization())
 {
  SynapseStatus[num] = 0;
  if(NumSynapse[num] != 1)
  {
   NumSynapse[num] = 1;
   if(Neuron)
   {
    UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>(
     MakeLearnerDendriteName(num + 1, DendriteLength[num]), true);
    if(dendrite && int(dendrite->NumExcitatorySynapses) != 1)
    {
     dendrite->NumExcitatorySynapses = 1;
     dendrite->Build();
     ApplyElementDefaultsToMembrane(Neuron, dendrite.Get());
    }
   }
  }
  return ApplySynapseResistanceChange(num);
 }
 
 bool res(true);
 
 if(!SynapseStatus[num])
  return true;
 
 if((SynapseStatus[num] == -1) && (NumSynapse[num] < 2))
 {
  SynapseStatus[num] = 0;
  return true;
 }
 
 if((SynapseStatus[num] == 1) && (NumSynapse[num] >= kMaxSynapsesPerDend))
 {
  SynapseStatus[num] = 0;
  return true;
 }
 
 NumSynapse[num] += SynapseStatus[num];
 // Changing one input's synapse count changes the shared response of all
 // other inputs, but preserves this input's own adjacent-count bracket.
 StructuralAmpTracker.InvalidateOtherInputs(static_cast<size_t>(num));
 
 UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>(
  MakeLearnerDendriteName(num + 1, DendriteLength[num]), true);
 if(!dendrite)
  return true;
 
 if(SynapseStatus[num] == -1)
 {
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
   std::string("ExcSynapse") + sntoa(NumSynapse[num] + 1), true);
  if(synapse)
   synapse->DisconnectAll();
 }
 
 dendrite->NumExcitatorySynapses = NumSynapse[num];
 dendrite->Build();
 ApplyElementDefaultsToMembrane(Neuron, dendrite.Get());
 SetAdditionalSynapseResistance(dendrite.Get(), SynapseResistanceStep.GetData());
 
 if(SynapseStatus[num] == 1)
 {
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
   std::string("ExcSynapse") + sntoa(NumSynapse[num]), true);
  if(!synapse)
   return true;
  synapse->Resistance = SynapseResistanceStep;
  res &= LinkSynapseToDataset(synapse);
  if(!res)
   return true;
 }
 
 Neuron->Reset();
 return true;
}


/// Sample soma max amp/time for the current tick
bool NNeuronTimeLearner::MeasureMaxPotentialAndTime(void)
{
 if(!IterationActive || !Neuron)
  return true;
 
 const double now = Environment->GetTime().GetDoubleTime();
 const size_t n = static_cast<size_t>(NumInputDendrite.GetData());
 if(PeakLocked.size() != n)
  PeakLocked.assign(n, false);
 if(PeakSeen.size() != n)
  PeakSeen.assign(n, false);
 
 const double pattern_end = ExpectedPulseRelTimes.empty()
  ? 0.0 : ExpectedPulseRelTimes.back();
 // Allow dendritic delay up to settle margin that scales with max length.
 const double settle = SettleMarginSec();
 
 for(int i = 0; i < NumInputDendrite; ++i)
 {
  if(i < int(PeakLocked.size()) && PeakLocked[i])
   continue;
  
  const double t_pulse = FirstImpulseTime
   + ((i < int(ExpectedPulseRelTimes.size())) ? ExpectedPulseRelTimes[i] : 0.0);
  if(now + 1e-12 < t_pulse)
   continue;
  
  // Track own-pulse soma peak near Expected[i]+cable(L), not a later pulse's wave.
  const double delay_est = std::max(0.0,
   (DendriteLength[i] > 1) ? (DendriteLength[i] - 1) * EstDelayPerSeg : 0.0);
  const double expected_i = (i < int(ExpectedPulseRelTimes.size()))
   ? ExpectedPulseRelTimes[static_cast<size_t>(i)] : 0.0;
  // Short-span: honor XML PeakMeasureMargin when tighter than cable floor
  // (otherwise 0.5*kMaxLengthStep*EstDelayPerSeg≈40ms overrides 25ms regimes).
  const double cable_floor = 0.5 * double(kMaxLengthStep) * EstDelayPerSeg;
  const double peak_xml = PeakMeasureMargin.GetData();
  const double margin = (peak_xml > 1e-12 && peak_xml < cable_floor)
   ? peak_xml
   : std::max(peak_xml, cable_floor);
  double t_lo_rel = expected_i + delay_est - margin;
  double t_hi_rel = expected_i + delay_est + margin;
  if(t_lo_rel < 0.0)
   t_lo_rel = 0.0;
  // Allow a little early membrane peak; do not clamp lo up to expected_i.
  if(i + 1 < int(ExpectedPulseRelTimes.size()))
  {
   // Do not enter the next pulse's expected peak band (use next dendrite delay).
   const double next_delay = std::max(0.0,
    (DendriteLength[i + 1] > 1)
     ? (DendriteLength[i + 1] - 1) * EstDelayPerSeg : 0.0);
   const double next_peak =
    ExpectedPulseRelTimes[static_cast<size_t>(i + 1)] + next_delay;
   const double gap_guard = std::min(0.002, std::max(1e-4, 0.25 * EstDelayPerSeg));
   if(t_hi_rel > next_peak - gap_guard)
    t_hi_rel = next_peak - gap_guard;
  }
  else
  {
   const double cap = pattern_end + settle;
   if(t_hi_rel > cap)
    t_hi_rel = cap;
  }
  if(t_hi_rel <= t_lo_rel + 1e-9)
   t_hi_rel = t_lo_rel + 0.01;
  
  if(now + 1e-12 < FirstImpulseTime + t_lo_rel)
   continue;
  
  const double t_end = FirstImpulseTime + t_hi_rel;
  if(now > t_end)
  {
   // Lock only after a real peak; otherwise leave unlocked so IterationGap
   // ends the wait while SomaPeakValid stays false (amp≈0 is not sync).
   if(i < int(PeakSeen.size()) && PeakSeen[i] && i < int(PeakLocked.size()))
   {
    PeakLocked[i] = true;
    // Capture the full maximum only after the measurement window closes.
    // Freezing on the first positive sample records the rising edge, not the peak.
    if(TimeLearnerAmpReference::ShouldCaptureFinalizedSingleSynapsePeakReference(
        TrainingPhase.GetData() != kPhasePostTune,
        DendriteLength[i] == 1,
        NumSynapse[i],
        true,
        true,
        MaxIterSomaAmp[i],
        InitialSomaPotential[i]))
     InitialSomaPotential[i] = MaxIterSomaAmp[i];
   }
   continue;
  }
  
  UEPtr<NPulseMembrane> soma = Neuron->GetComponentL<NPulseMembrane>(MakeLearnerSomaName(i + 1), true);
  if(!soma)
   continue;
  
  const double currentsomaamp = soma->SumPotential(0, 0);
  // Ignore empty traces (broken tip links previously left amp==0 and
  // `>= 0` kept pushing TimeOfMax to the window end).
  if(currentsomaamp <= 1.0e-12)
   continue;
  
  if(currentsomaamp >= MaxIterSomaAmp[i])
  {
   MaxIterSomaAmp[i] = currentsomaamp;
   TimeOfMaxIterSomaAmp[i] = now;
   if(i < int(PeakSeen.size()))
    PeakSeen[i] = true;
   
   if(DendriteLength[i] == 1 && NumSynapse[i] == 1 && IsParametricNormalization())
   {
    if(NPulseSynapseCommon *synapse = GetTipSynapse(i))
    {
     std::vector<double> tips = TipSynapseResistance.GetData();
     if(tips.size() != static_cast<size_t>(NumInputDendrite))
      tips.resize(static_cast<size_t>(NumInputDendrite), SynapseResistanceBase.GetData());
     tips[static_cast<size_t>(i)] = synapse->Resistance;
     TipSynapseResistance.SetDataDirect(tips);
     if(i == 0 || SynapseResistanceBase.GetData() <= 0.0)
      SynapseResistanceBase = synapse->Resistance;
    }
   }
   
   if(EnableDebug.GetData() && RDK::GetLogger()
    && (currentsomaamp > 10.0
     || (InitialSomaPotential[i] > 1e-9
      && currentsomaamp > 50.0 * InitialSomaPotential[i])))
   {
    const int L = (i < int(DendriteLength.size())) ? DendriteLength[i] : -1;
    const double initial = (i < int(InitialSomaPotential.size()))
     ? InitialSomaPotential[i] : 0.0;
    std::ostringstream oss;
    oss << "AmpDtAudit MeasureMaxPotentialAndTime: i=" << i
        << " L=" << L
        << " now=" << now
        << " t_lo_rel=" << t_lo_rel
        << " t_hi_rel=" << t_hi_rel
        << " expected_i=" << expected_i
        << " delay_est=" << delay_est
        << " margin=" << margin
        << " currentsomaamp=" << currentsomaamp
        << " MaxIterSomaAmp=" << MaxIterSomaAmp[i]
        << " InitialSomaPotential=" << initial;
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
   }
  }
  else if(i < int(PeakSeen.size()) && PeakSeen[i]
          && MaxIterSomaAmp[i] > 0.0
          && currentsomaamp < MaxIterSomaAmp[i] * 0.85)
  {
   PeakLocked[i] = true;
  }
 }
 return true;
}


/// Decide grow/shrink for dendrite/pulse num
bool NNeuronTimeLearner::ChangeDendriteStatus(int num)
{
 if(num == NumInputDendrite - 1)
 {
  DendStatus[num] = 0;
  Dissynchronization[num] = 0.0;
  return true;
 }
 
 if(num != ActiveDendrite)
 {
  DendStatus[num] = 0;
  return true;
 }
 
 const int ref = NumInputDendrite - 1;
 const bool num_valid = (num < int(SomaPeakValid.size())) && SomaPeakValid[num];
 const bool prev_ref_valid = HasPrevPeakSnapshot
  && (ref < int(PrevPeakValid.size())) && PrevPeakValid[static_cast<size_t>(ref)];
 
 if(!num_valid || !prev_ref_valid || num >= int(PeakRel.size())
    || ref >= int(PrevPeakRel.size()))
 {
  // Never grow/shrink length without a peak on the active dendrite and a valid
  // Prev ref. Dead tip after cable length is already near needed: accept only.
  DendStatus[num] = 0;
  
  if(!num_valid && prev_ref_valid
     && num < int(ExpectedPulseRelTimes.size())
     && ref < int(PrevPeakRel.size()))
  {
   const double expected_k = ExpectedPulseRelTimes[static_cast<size_t>(num)];
   const double needed = PrevPeakRel[static_cast<size_t>(ref)] - expected_k;
   const double delay_len = DelayLenOf(num);
   const double dt = needed - delay_len;
   Dissynchronization[num] = dt;
   if(num < int(DendLastAbsDt.size()))
    DendLastAbsDt[static_cast<size_t>(num)] = fabs(dt);
   
   const bool amp_low = (num < int(InitialSomaPotential.size()))
    && (InitialSomaPotential[num] > 0.0)
    && (num < int(MaxIterSomaAmp.size()))
    && (MaxIterSomaAmp[num] < kAmpCollapseRatio * InitialSomaPotential[num]);
   const bool synapses_exhausted = (num < int(NumSynapse.size()))
    && (NumSynapse[num] >= kMaxSynapsesPerDend);
   const bool model_ok = fabs(dt) <= SyncTolerance.GetData();
   
   if((amp_low && synapses_exhausted) || model_ok)
   {
    if(num < int(DendLastAbsDt.size()))
     DendLastAbsDt[static_cast<size_t>(num)] =
      std::min(fabs(dt), SyncTolerance.GetData());
    if(num < int(DendBestEffortSynced.size()))
     DendBestEffortSynced[static_cast<size_t>(num)] = true;
    if(EnableDebug.GetData() && RDK::GetLogger())
    {
     std::ostringstream oss;
     oss << "ChangeDendriteStatus: num=" << num
         << " invalid peak accept-only needed=" << needed
         << " delay_len=" << delay_len << " dt=" << dt
         << " amp_collapse=" << ((amp_low && synapses_exhausted) ? 1 : 0)
         << " syn=" << NumSynapse[num];
     RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
    }
    return true;
   }
  }
  
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeDendriteStatus: num=" << num
       << " skip length: no peak (num_valid=" << (num_valid ? 1 : 0)
       << " prev_ref_valid=" << (prev_ref_valid ? 1 : 0) << ")";
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
  return true;
 }
 
 const double expected_k = (num < int(ExpectedPulseRelTimes.size()))
  ? ExpectedPulseRelTimes[static_cast<size_t>(num)] : 0.0;
 const double needed = PrevPeakRel[static_cast<size_t>(ref)] - expected_k;
 const double raw_delay_k = (num < int(DelayFromPulse.size()))
  ? DelayFromPulse[static_cast<size_t>(num)] : 0.0;
 const double pulse_time = FirstImpulseTime + expected_k;
 const double peak_time = (num < int(TimeOfMaxIterSomaAmp.size()))
  ? TimeOfMaxIterSomaAmp[static_cast<size_t>(num)] : pulse_time + raw_delay_k;
 const double delay_k = ClampNegativeDelayRoundoff(raw_delay_k, peak_time, pulse_time);
 if(delay_k < 0.0 || delay_k >= EffectiveIterationGapSec())
 {
  if(DendriteLength[num] <= DendriteLength[ref])
   DendStatus[num] = 1;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeDendriteStatus: num=" << num
       << " bad delay_k=" << delay_k << " raw_delay_k=" << raw_delay_k
       << " DendStatus=" << DendStatus[num];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
  return true;
 }
 const double delay_len = DelayLenOf(num);
 const double delay_use = DelayUseOf(num, expected_k, delay_k);
 const bool meas_agrees = (fabs(delay_use - delay_k) < 1e-15);
 const double measured_dt = needed - delay_k;
 const bool peak_synced = num_valid && (fabs(measured_dt) <= SyncTolerance.GetData());
 const double dt = needed - delay_use;
 const double prev_dt = (num < int(PrevDissynchronization.size()))
  ? PrevDissynchronization[num] : 0.0;
 
 // Did we apply a length change to this dendrite after the previous decision?
 const bool had_length_apply = (LastLengthDeltaDendrite == num && LastLengthDelta > 0);
 const int applied_delta = LastLengthDelta;
 
 // Refine EstDelayPerSeg from previous apply on this dendrite.
 // Reject IterationGap-scale prev errors and non-physical observed steps so a
 // reopen/sentinel |dt| cannot drive EstDelayPerSeg into a peak-blind regime.
 if(had_length_apply && fabs(prev_dt) > 1e-12
    && fabs(prev_dt) < 0.5 * IterationGap.GetData()
    && fabs(dt) < fabs(prev_dt))
 {
  const double observed = (fabs(prev_dt) - fabs(dt)) / double(applied_delta);
  const double est = EstDelayPerSeg.GetData();
  const double max_obs = std::max(0.05, 3.0 * est);
  if(observed > 1e-4 && observed < max_obs)
   EstDelayPerSeg = 0.7 * est + 0.3 * observed;
 }
 if(had_length_apply && IsParametricNormalization())
 {
  if(num < int(NoImproveResistanceCount.size()))
   NoImproveResistanceCount[static_cast<size_t>(num)] = 0;
  if(num < int(PrevAmpError.size()))
   PrevAmpError[static_cast<size_t>(num)] = 0.0;
  if(num < int(PrevResistanceRatio.size()))
   PrevResistanceRatio[static_cast<size_t>(num)] = 1.0;
  if(num < int(EffectiveResistanceGain.size()))
  {
   const double g = (ResistanceAdjustGain.GetData() > 0.0)
    ? ResistanceAdjustGain.GetData() : kResistanceAdjustGainDefault;
   EffectiveResistanceGain[static_cast<size_t>(num)] = g;
  }
 }
 LastLengthDelta = 0;
 LastLengthDeltaDendrite = -1;
 
 // Amp collapse: accept best-effort only if time already ok (and cable model agrees)
 // or synapses exhausted. Do not stop early while delay_len still short of needed.
 const bool amp_low = (num < int(InitialSomaPotential.size()))
  && (InitialSomaPotential[num] > 0.0)
  && (num < int(MaxIterSomaAmp.size()))
  && (MaxIterSomaAmp[num] < kAmpCollapseRatio * InitialSomaPotential[num]);
 const bool time_ok = fabs(dt) <= SyncTolerance.GetData();
 const bool model_still_short = (delay_len + SyncTolerance.GetData()) < needed;
 const bool synapses_exhausted = (num < int(NumSynapse.size()))
  && (NumSynapse[num] >= kMaxSynapsesPerDend);
 
 if(dt > 0.0 && amp_low && (synapses_exhausted || (time_ok && !model_still_short)))
 {
  DendStatus[num] = 0;
  if(num < int(DendLastAbsDt.size()))
   DendLastAbsDt[static_cast<size_t>(num)] = std::min(fabs(dt), SyncTolerance.GetData());
  if(num < int(DendBestEffortSynced.size()))
   DendBestEffortSynced[static_cast<size_t>(num)] = true;
  Dissynchronization[num] = dt;
  if(num < int(NoImproveCount.size()))
   NoImproveCount[static_cast<size_t>(num)] = 0;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeDendriteStatus: num=" << num
       << " amp-collapse accept dt=" << dt
       << " needed=" << needed << " delay_use=" << delay_use
       << " amp=" << MaxIterSomaAmp[num]
       << " init=" << InitialSomaPotential[num]
       << " syn=" << NumSynapse[num];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
  return true;
 }
 
 // Measured peak already within SyncTolerance: do not grow/shrink on cable-model
 // disagreement (prevents L oscillation between adjacent segment counts).
 // Exception: if an adjacent L strictly reduces |needed - delay_len|, prefer it
 // (short-span FORMULA_OFF / PEAK_PREFERS_L_ACTUAL cleanup).
 if(peak_synced)
 {
  const int L = DendriteLength[num];
  const double d_cur = fabs(needed - delay_len);
  double d_m1 = 1e99;
  double d_p1 = 1e99;
  if(L > 1)
   d_m1 = fabs(needed - double(L - 2) * EstDelayPerSeg);
  if(L < MaxDendriteLength.GetData())
   d_p1 = fabs(needed - double(L) * EstDelayPerSeg);
  const double improve_eps = std::max(1e-9, 0.05 * SyncTolerance.GetData());
  if(d_m1 + improve_eps < d_cur)
  {
   DendStatus[num] = -1;
   Dissynchronization[num] = needed - double(L - 2) * EstDelayPerSeg;
   return true;
  }
  if(d_p1 + improve_eps < d_cur)
  {
   DendStatus[num] = 1;
   Dissynchronization[num] = needed - double(L) * EstDelayPerSeg;
   return true;
  }
  DendStatus[num] = 0;
  if(num < int(DendLastAbsDt.size()))
   DendLastAbsDt[static_cast<size_t>(num)] = fabs(measured_dt);
  Dissynchronization[num] = measured_dt;
  if(num < int(NoImproveCount.size()))
   NoImproveCount[static_cast<size_t>(num)] = 0;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeDendriteStatus: num=" << num
       << " peak_synced hold L measured_dt=" << measured_dt
       << " cable_dt=" << dt << " delay_len=" << delay_len
       << " delay_meas=" << delay_k;
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
  return true;
 }
 
 if(dt == 0.0)
  DendStatus[num] = 0;
 else if(fabs(dt) <= SyncTolerance)
  DendStatus[num] = 0;
 else if((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001)
         && (prev_dt * dt < 0.0)
         && (fabs(dt) <= fabs(prev_dt)))
  DendStatus[num] = 0; // sign flip with shrinking |dt| — stop oscillation
 else if(dt > 0)
  DendStatus[num] = 1;
 else
  DendStatus[num] = -1;
 
 if(DendStatus[num] != 0 && num < int(DendBestEffortSynced.size()))
  DendBestEffortSynced[static_cast<size_t>(num)] = false;
 
 // No-improve only after a real length apply on this dendrite failed to reduce |dt|.
 if(num < int(NoImproveCount.size()))
 {
  if(had_length_apply && DendStatus[num] != 0
     && fabs(dt) >= fabs(prev_dt) - 1e-12)
   NoImproveCount[static_cast<size_t>(num)]++;
  else if(fabs(dt) < fabs(prev_dt) - 1e-12 || fabs(dt) <= SyncTolerance.GetData())
   NoImproveCount[static_cast<size_t>(num)] = 0;
  if(NoImproveCount[static_cast<size_t>(num)] >= kNoImproveLimit)
  {
   DendStatus[num] = 0;
   if(num < int(DendBestEffortSynced.size()))
    DendBestEffortSynced[static_cast<size_t>(num)] = true;
  }
 }
 
 if(fabs(dt) <= SyncTolerance.GetData() && num < int(DendBestEffortSynced.size()))
  DendBestEffortSynced[static_cast<size_t>(num)] = false; // real sync supersedes best-effort
 
 if(num < int(DendLastAbsDt.size()))
  DendLastAbsDt[static_cast<size_t>(num)] = fabs(dt);
 Dissynchronization[num] = dt;
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "ChangeDendriteStatus: num=" << num
      << " dt=" << dt
      << " needed=" << needed
      << " delay_meas=" << delay_k
      << " delay_raw=" << raw_delay_k
      << " roundoff_clamped=" << (delay_k != raw_delay_k ? 1 : 0)
      << " delay_len=" << delay_len
      << " delay_use=" << delay_use
      << " agrees=" << (meas_agrees ? 1 : 0)
      << " expected_k=" << expected_k
      << " DendStatus=" << DendStatus[num]
      << " prev_dt=" << prev_dt
      << " estDelayPerSeg=" << EstDelayPerSeg;
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 return true;
}


/// Decide add/remove synapses for dendrite/pulse num
bool NNeuronTimeLearner::ChangeSynapseStatus(int num)
{
 if(IsParametricNormalization())
  return ChangeSynapseResistanceStatus(num);
 
 int dendstatus = DendStatus[num];
 
 // No amp target yet (need a successful L==1 peak) — do not ±1 synapses.
 if(num >= int(InitialSomaPotential.size()) || InitialSomaPotential[num] <= 0.0)
 {
  SynapseStatus[num] = 0;
  AmpDifference[num] = 0.0;
  DendStatus[num] = dendstatus;
  return true;
 }

 // Unmeasured / PeakLocked bursts must not treat MaxAmp==0 as "short of Initial".
 // Measured but subthreshold peaks may still add contacts (dead-tip recovery).
 {
  const bool peak_attempted =
   (num < int(PeakSeen.size()) && PeakSeen[static_cast<size_t>(num)])
   || (num < int(MaxIterSomaAmp.size())
       && MaxIterSomaAmp[static_cast<size_t>(num)] > 1.0e-12);
  if(!peak_attempted)
  {
   SynapseStatus[num] = 0;
   AmpDifference[num] = 0.0;
   DendStatus[num] = dendstatus;
   return true;
  }
 }
 
 double dt = InitialSomaPotential[num] - MaxIterSomaAmp[num];
 
 // A sub-threshold peak does not prove that structural amplitude recovery is
 // impossible: adding contacts is still the active control until the count cap.
 // Treat the dead tip as terminal only after structural capacity is exhausted.
 const bool length_settled = (num < int(DendLastAbsDt.size())
  && DendLastAbsDt[static_cast<size_t>(num)] <= SyncTolerance.GetData())
  || ((num < int(DendBestEffortSynced.size()))
      && DendBestEffortSynced[static_cast<size_t>(num)]);
 const bool synapses_exhausted = num < int(NumSynapse.size())
  && NumSynapse[num] >= kMaxSynapsesPerDend;
 if(!DendStatus[num] && length_settled
    && (num < int(MaxIterSomaAmp.size()))
    && (MaxIterSomaAmp[num] < kMinMeasurableSomaAmp)
    && synapses_exhausted)
 {
  SynapseStatus[num] = 0;
  AmpDifference[num] = dt;
  DendStatus[num] = dendstatus;
  return true;
 }

 const bool length_strictly_settled = !DendStatus[num]
  && num < int(DendLastAbsDt.size())
  && DendLastAbsDt[static_cast<size_t>(num)] <= SyncTolerance.GetData();
 if(AcceptQuantizedAmpUnderTarget.GetData() && !IsParametricNormalization()
    && num < int(DendriteLength.GetData().size())
    && num < int(SomaPeakValid.size()) && SomaPeakValid[static_cast<size_t>(num)]
    && length_strictly_settled)
 {
  StructuralAmpTracker.Observe(static_cast<size_t>(num), NumSynapse[num],
   DendriteLength[num], InitialSomaPotential[num], MaxIterSomaAmp[num],
   SomaPeakValid[static_cast<size_t>(num)], length_strictly_settled,
   kAmpNormEps);
  const int accepted_lower_count = StructuralAmpTracker.AcceptedCount(
   static_cast<size_t>(num), DendriteLength[num], InitialSomaPotential[num]);
  if(accepted_lower_count > 0 && NumSynapse[num] >= accepted_lower_count)
  {
   // When a stable bracket is found while the model sits on the upper count,
   // select the accepted lower count explicitly. The ordinary sign-reversal
   // damping can otherwise hold the upper count and leave EOL false forever.
   SynapseStatus[num] = StructuralAmpQuantizedStepTowardLowerCount(
    NumSynapse[num], accepted_lower_count);
   AmpDifference[num] = dt;
   DendStatus[num] = dendstatus;
   return true;
  }
 }
 
 // Optimum only when dendrite length is settled (!DendStatus); otherwise amp
 // still drives SynapseStatus ±1 in parallel with length (NNeuronLearner-style).
 // Do not lock SynapseStatus=0 solely because it was already 0 (max-cap / prior).
 if((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
          && (fabs(dt) <= kAmpNormEps))
 {
  SynapseStatus[num] = 0;
 }
 else if((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
          && ((dt / fabs(dt)) * (AmpDifference[num] / fabs(AmpDifference[num])) < 0)
          && (fabs(dt) <= fabs(AmpDifference[num])))
 {
  SynapseStatus[num] = 0;
 }
 else
 {
  if(dt > 0.0)
   SynapseStatus[num] = 1;
  else if(dt < 0.0)
   SynapseStatus[num] = -1;
 }
 
 AmpDifference[num] = dt;
 DendStatus[num] = dendstatus;
 return true;
}

/// Recognition pass over patterns from input file
bool NNeuronTimeLearner::PatternRecognition(void)
{
 if(!Neuron)
  return true;
 
 if(TrainingPhase.GetData() != kPhaseDone)
  return true;
 
 const double ltz = ReadLTZonePotential();
 if(ltz > IterMaxLTZPotential)
  IterMaxLTZPotential = ltz;
 
 if(InputPattern.GetRows() > 0 && Neuron->TrainingPattern.GetRows() > 0)
 {
  const bool order_match =
   CompareInputPatterns(Neuron->TrainingPattern, InputPattern, 1e-5);
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "PatternRecognition: order_match=" << (order_match ? 1 : 0)
       << " ltz_peak=" << IterMaxLTZPotential
       << " FixedLTZ=" << FixedLTZThreshold.GetData();
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
 }
 
 return true;
}

/// Experiment: learn additional pattern
bool NNeuronTimeLearner::LearningAdditionalPattern_1_4(MDMatrix<double> second_pattern)
{
 (void)second_pattern;
 return true;
}

/// Experiment: incremental learning path
bool NNeuronTimeLearner::IncrementalLearning(MDMatrix<double> InitialPattern, MDMatrix<double> second_pattern)
{
 (void)InitialPattern;
 (void)second_pattern;
 return true;
}

/// Dispatch experiment by ExperimentNum
bool NNeuronTimeLearner::Experiment(void)
{
 return true;
}

/// True when every dendrite/pulse meets sync criteria
bool NNeuronTimeLearner::AllDendritesSynced(void) const
{
 if(!HasPrevPeakSnapshot)
  return false;
 
 const int n = NumInputDendrite.GetData();
 const int ref = n - 1;
 if(n < 2)
  return true;
 
 if(ref < int(SomaPeakValid.size()) && !SomaPeakValid[static_cast<size_t>(ref)])
  return false;
 if(ref >= int(PrevPeakValid.size()) || !PrevPeakValid[static_cast<size_t>(ref)])
  return false;
 
 const double tol = SyncTolerance.GetData();
 for(int i = 0; i < n - 1; i++)
 {
  const double rmin = GetResistanceMinForInput(i);
  const bool best_effort = (i < int(DendBestEffortSynced.size()))
   && DendBestEffortSynced[static_cast<size_t>(i)];
  if(best_effort)
   continue;
  const bool length_ok = (i < int(DendLastAbsDt.size()))
   && (DendLastAbsDt[static_cast<size_t>(i)] <= tol);
  const bool at_r_min = (i < int(TipSynapseResistance.size()))
   && (TipSynapseResistance[static_cast<size_t>(i)] <= rmin * (1.0 + 1e-6));
  const bool rmin_length_ok = at_r_min
   && (i < int(DendLastAbsDt.size()))
   && (DendLastAbsDt[static_cast<size_t>(i)] <= tol * RminLengthTolFactorValue());
  const bool dead_tip = (i < int(MaxIterSomaAmp.size()))
   && (MaxIterSomaAmp[i] < kMinMeasurableSomaAmp);
  // Dead tip: PeakRel invalid, but cable |needed-delay_len| already within tol.
  if(dead_tip && length_ok)
   continue;
  if(i < int(SomaPeakValid.size()) && !SomaPeakValid[static_cast<size_t>(i)])
   return false;
  if(!length_ok && !rmin_length_ok)
   return false;
 }
 return true;
}

/// True when amp normalization finished for all tips
bool NNeuronTimeLearner::AllSynapsesNormalized(void) const
{
 const double eps = kAmpNormEps;
 // Ref dendrite (N-1) is the length/timing anchor: ChangeSynapseResistanceStatus
 // skips R-tune there, and DendLastAbsDt[ref] stays a large sentinel. Match
 // AllDendritesSynced — only non-ref dendrites gate amp Done.
 const int n_check = std::max(0, NumInputDendrite.GetData() - 1);
 if(IsParametricNormalization())
 {
  const double tol = SyncTolerance.GetData();
  for(int i = 0; i < n_check; i++)
  {
   const double rmin = GetResistanceMinForInput(i);
   const bool at_r_min = (i < int(TipSynapseResistance.size()))
    && (TipSynapseResistance[static_cast<size_t>(i)] <= rmin * (1.0 + 1e-6));
   const bool length_ok = (i < int(DendLastAbsDt.size())
    && DendLastAbsDt[static_cast<size_t>(i)] <= tol)
    || ((i < int(DendBestEffortSynced.size()))
        && DendBestEffortSynced[static_cast<size_t>(i)])
    // AmpNorm(b) asym50: TipR@Rmin with LastAbsDt slightly above tight SyncTol
    // (e.g. 0.0031 vs 0.00208) must not block EOL forever.
    || (at_r_min && (i < int(DendLastAbsDt.size()))
        && (DendLastAbsDt[static_cast<size_t>(i)] <= tol * RminLengthTolFactorValue()));
   
   // W1 E2: TipR@Rmin + length_ok — do not block Done on pending ResistanceStatus.
   if(i < int(ResistanceStatus.size()) && ResistanceStatus[i]
      && !(at_r_min && length_ok))
   {
    if(length_ok && i < int(NoImproveResistanceCount.size())
       && NoImproveResistanceCount[static_cast<size_t>(i)] >= kNoImproveResistanceLimit)
     ; // best-effort: stop blocking on pending resStatus
    else
     return false;
   }
   
   const bool amp_ok = length_ok
    && (i < int(InitialSomaPotential.size()))
    && (i < int(MaxIterSomaAmp.size()))
    && (fabs(InitialSomaPotential[i] - MaxIterSomaAmp[i]) <= eps);
   if(amp_ok)
    continue;
   
   const bool dt_positive = (i < int(InitialSomaPotential.size()))
    && (i < int(MaxIterSomaAmp.size()))
    && (InitialSomaPotential[i] > MaxIterSomaAmp[i] + eps);
   const double abs_dt = (i < int(InitialSomaPotential.size())
    && i < int(MaxIterSomaAmp.size()))
    ? fabs(InitialSomaPotential[i] - MaxIterSomaAmp[i]) : 0.0;
   const bool dead_tip = (i < int(MaxIterSomaAmp.size()))
    && (MaxIterSomaAmp[i] < kMinMeasurableSomaAmp);
   // Require a real peak attempt this burst (PeakSeen): freshly zeroed MaxAmp at
   // BeginTrainingIteration must not count as dead-tip Done.
   const bool peak_attempted = (i < int(PeakSeen.size())) && PeakSeen[static_cast<size_t>(i)];
   if(dead_tip && length_ok && peak_attempted)
    continue;
   if(at_r_min && dt_positive && length_ok)
    continue;
   // W1 E4: at Rmin with amp near target (|dt|<=osc_band), including mild overshoot.
   if(at_r_min && length_ok && abs_dt <= kAmpOscillationBand)
    continue;
   
   const bool oscillation_ok =
    length_ok
    && (i < int(NoImproveResistanceCount.size()))
    && (NoImproveResistanceCount[static_cast<size_t>(i)] >= kNoImproveResistanceLimit)
    && (i < int(InitialSomaPotential.size()))
    && (i < int(MaxIterSomaAmp.size()))
    && (fabs(InitialSomaPotential[i] - MaxIterSomaAmp[i]) < kAmpOscillationBand);
   if(oscillation_ok)
    continue;
   
   const bool no_improve_done =
    length_ok
    && (i < int(NoImproveResistanceCount.size()))
    && (NoImproveResistanceCount[static_cast<size_t>(i)] >= kNoImproveResistanceLimit)
    && at_r_min && dt_positive;
   if(no_improve_done)
    continue;
   
   return false;
  }
  return true;
 }
 
 for(int i = 0; i < n_check; i++)
 {
  if(SynapseStatus[i])
   return false;
  if(AcceptQuantizedAmpUnderTarget.GetData()
     && StructuralAmpTracker.IsAccepted(static_cast<size_t>(i), NumSynapse[i],
        DendriteLength[i], InitialSomaPotential[i]))
   continue;
  const bool at_cap = (i < int(NumSynapse.size()))
   && (NumSynapse[i] >= kMaxSynapsesPerDend);
  const bool amp_ok = (i < int(InitialSomaPotential.size()))
   && (i < int(MaxIterSomaAmp.size()))
   && (fabs(InitialSomaPotential[i] - MaxIterSomaAmp[i]) <= eps);
  if(amp_ok)
   continue;
  if(at_cap)
   continue; // best-effort amp is accepted only after structural capacity is exhausted
  return false;
 }
 return true;
}

/// Finalize training (clear flag, calibrate LTZ)
bool NNeuronTimeLearner::EndOfLearning(void)
{
 if(TrainingPhase == kPhaseFailed)
  return true;
 if(TrainingPhase == kPhaseDone)
  return true;
 if(TrainingPhase == kPhasePostTune)
  return false;
 
 // Joint train: Done only when lengths synced and synapse amps normalized.
 const bool synced = AllDendritesSynced();
 const bool normalized = AllSynapsesNormalized();
 if(EnableDebug.GetData() && RDK::GetLogger() && (!synced || !normalized))
 {
  std::ostringstream oss;
  oss << "EolGateAudit synced=" << (synced ? 1 : 0)
      << " normalized=" << (normalized ? 1 : 0)
      << " phase=" << TrainingPhase
      << " need=" << (IsNeedToTrain.GetData() ? 1 : 0);
  const int n = std::max(0, NumInputDendrite.GetData() - 1);
  for(int i = 0; i < n; ++i)
  {
   const double tip = (i < int(TipSynapseResistance.size()))
    ? TipSynapseResistance[static_cast<size_t>(i)] : 0.0;
   const double dt = (i < int(InitialSomaPotential.size())
    && i < int(MaxIterSomaAmp.size()))
    ? (InitialSomaPotential[i] - MaxIterSomaAmp[i]) : 0.0;
   const double last_dt = (i < int(DendLastAbsDt.size()))
    ? DendLastAbsDt[static_cast<size_t>(i)] : -1.0;
   const int res_st = (i < int(ResistanceStatus.size())) ? ResistanceStatus[i] : -1;
   const int no_imp = (i < int(NoImproveResistanceCount.size()))
    ? NoImproveResistanceCount[static_cast<size_t>(i)] : -1;
   const int peak_seen = (i < int(PeakSeen.size()) && PeakSeen[i]) ? 1 : 0;
   const int best_effort = (i < int(DendBestEffortSynced.size())
    && DendBestEffortSynced[static_cast<size_t>(i)]) ? 1 : 0;
   const int soma_ok = (i < int(SomaPeakValid.size()) && SomaPeakValid[i]) ? 1 : 0;
   oss << " | d" << i << " TipR=" << tip << " dt=" << dt
       << " LastAbsDt=" << last_dt << " ResSt=" << res_st
       << " NoImp=" << no_imp << " PeakSeen=" << peak_seen
       << " BestEffort=" << best_effort << " SomaPeakValid=" << soma_ok;
  }
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 if(!synced || !normalized)
  return false;
 
 Neuron->TrainingPattern = InputPattern;
 
 MDMatrix<int> temp;
 temp.Resize(NumInputDendrite, 1);
 for(int i = 0; i < NumInputDendrite; i++)
  temp(i, 0) = DendriteLength[i];
 Neuron->TrainingDendIndexes.Resize(NumInputDendrite, 1);
 Neuron->TrainingDendIndexes = temp;
 
 for(int i = 0; i < NumInputDendrite; i++)
  temp(i, 0) = NumSynapse[i];
 Neuron->TrainingSynapsisNum.Resize(NumInputDendrite, 1);
 Neuron->TrainingSynapsisNum = temp;
 
 if(EnablePostTrainTuning.GetData())
 {
  EnterPostTunePhase();
  return false;
 }
 
 CalibrateFixedLTZThresholdFromTraining();
 
 TrainingPhase = kPhaseDone;
 CanChangeDendLength = false;
 SetIsNeedToTrain(false);
 IsNeedToTrain = false;
 AppendTrainingDoneAudit();
 if(EnableDebug.GetData() && RDK::GetLogger())
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", "phase -> Done");
 return true;
}

double NNeuronTimeLearner::ReadPostTuneProbeMetric(void) const
{
 const int mode = PostTrainMidMetric.GetData();
 // Soma: max of simultaneous SumPotential over the iteration window (same as free-run).
 if(mode == PostTrainTune::kMidMetricSoma)
  return PostTuneLiveSomaMax > 0.0 ? PostTuneLiveSomaMax : ReadPostTuneLiveMetric();
 // Auto and LTZ → LTZ peak
 return IterMaxLTZPotential;
}

void NNeuronTimeLearner::ApplyPostTrainTipMode(bool use_snapshot_only)
{
 const int n = NumInputDendrite.GetData();
 const int mode = PostTrainTipResistanceMode.GetData();
 const double floor_r = TipResistanceCanonFloor.GetData();
 const double last_r = TipResistanceCanonLast.GetData();

 std::vector<double> tips;
 if(use_snapshot_only || mode == PostTrainTune::kPostTipKeepDone
  || mode == PostTrainTune::kPostTipOff)
 {
  tips = PostTuneTipSnapshot.empty()
   ? TipSynapseResistance.GetData() : PostTuneTipSnapshot;
 }
 else if(mode == PostTrainTune::kPostTipFlatLastR)
  tips = PostTrainTune::MakeFlatLastVector(n, last_r);
 else if(mode == PostTrainTune::kPostTipSearchSynthetic
  && !PostTuneTrialTips.empty())
  tips = PostTuneTrialTips;
 else
  tips = PostTrainTune::MakeCanonRminVector(n, floor_r, last_r);

 if(int(tips.size()) != n)
  tips.resize(static_cast<size_t>(n), floor_r);
 for(int i = 0; i < n; ++i)
  SetTipSynapseResistanceOnComponent(i, tips[static_cast<size_t>(i)]);
}

bool NNeuronTimeLearner::PushPostTunePattern(int index)
{
 if(index < 0 || index >= int(PostTunePatterns.size()))
  return false;
 const std::vector<double> &isi = PostTunePatterns[static_cast<size_t>(index)];
 const int n = NumInputDendrite.GetData();
 MDMatrix<double> matrix;
 matrix.Resize(n, 1, 0.0);
 for(int i = 0; i < n; ++i)
 {
  const double v = (i < int(isi.size())) ? isi[static_cast<size_t>(i)] : 0.0;
  matrix(i, 0) = (v < 0.0) ? 0.0 : v;
 }
 // Evaluation stimulus is transient. InputPattern remains the training goal.
 if(!SyncInputPatternToDataset(&matrix))
  return false;
 if(Dataset)
 {
  Dataset->Reset();
  if(NPulseGeneratorTransit *g = GetDatasetGenerator())
   g->Reset();
 }
 if(Neuron)
  Neuron->Reset();
 PrevPulseCounter = 0;
 PrevGenOutput = 0.0;
 HasPrevIteration = false;
 IterationActive = false;
 PostTunePatternIndex = index;
 PostTuneLiveSomaMax = 0.0;
 return true;
}

double NNeuronTimeLearner::ReadPostTuneLiveMetric(void) const
{
 if(!Neuron)
  return 0.0;
 const int mode = PostTrainMidMetric.GetData();
 const bool use_soma = (mode == PostTrainTune::kMidMetricSoma);
 if(use_soma)
 {
  double sum = 0.0;
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   UEPtr<NPulseMembrane> soma =
    Neuron->GetComponentL<NPulseMembrane>(MakeLearnerSomaName(i + 1), true);
   if(soma)
    sum += soma->SumPotential(0, 0);
  }
  return sum;
 }
 return ReadLTZonePotential();
}

bool NNeuronTimeLearner::SetupPostTuneFreeRunProbes(void)
{
 if(!Dataset || PostTunePatterns.empty())
  return false;

 const int n = NumInputDendrite.GetData();
 const int ns = int(PostTunePatterns.size());
 if(n < 1 || ns < 1)
  return false;

 MDMatrix<double> matrix;
 matrix.Resize(ns * n, 1, 0.0);
 for(int s = 0; s < ns; ++s)
 {
  const std::vector<double> &isi = PostTunePatterns[static_cast<size_t>(s)];
  for(int i = 0; i < n; ++i)
  {
   double v = (i < int(isi.size())) ? isi[static_cast<size_t>(i)] : 0.0;
   if(v < 0.0)
    v = 0.0;
   matrix(s * n + i, 0) = v;
  }
 }

 PostTuneFreeRunActive = true;
 PostTuneMetrics.assign(static_cast<size_t>(ns), 0.0);
 PostTuneSampleState.assign(static_cast<size_t>(ns), PostTrainTune::SampleMetricState());
 PostTuneLiveSomaMax = 0.0;
 PostTuneLastDatasetIter = -1;
 PostTuneFreeRunStartTime = Environment
  ? Environment->GetTime().GetDoubleTime() : 0.0;
 PostTuneRunInvalid = false;
 PostTuneRunTerminal = PostTrainTune::kResultNone;
 IterationActive = false;

 Dataset->PulseGeneratorClassName = PulseGeneratorClassName;
 if(Dataset->MaxSpikesPerFeature != n)
  Dataset->SetMaxSpikesPerFeature(n);
 if(!Dataset->SetMatrixData(matrix))
 {
  PostTuneFreeRunActive = false;
  LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
   "SetupPostTuneFreeRunProbes: SetMatrixData failed");
  return false;
 }
 Dataset->MatrixClasses.Resize(1, ns, 0);
 Dataset->MatrixClasses(0, 0) = 1;
 for(int s = 1; s < ns; ++s)
  Dataset->MatrixClasses(0, s) = 0;
 Dataset->Delay = EffectiveDatasetDelaySec();
 Dataset->AdvanceSampleAfterBurst = true;
 Dataset->LoopSamples = false;
 if(!PostTuneInferenceMidPending)
 {
  if(!Dataset->Build())
  {
   LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner",
    "SetupPostTuneFreeRunProbes: Dataset->Build returned false");
   PostTuneFreeRunActive = false;
   return false;
  }
  for(int d = 0; d < n; ++d)
  {
   if(!RelinkDendriteSynapsesToDataset(d))
   {
    PostTuneFreeRunActive = false;
    return false;
   }
   if(IsParametricNormalization() && d < int(TipSynapseResistance.size()))
    SetTipSynapseResistanceOnComponent(d, TipSynapseResistance[d]);
  }
  ApplyPostTrainTipMode(false);
 }
 Dataset->StateGeneration = 2;
 Dataset->Reset();
 if(NPulseGeneratorTransit *g = GetDatasetGenerator())
  g->Reset();
 if(Neuron)
  Neuron->Reset();
 Dataset->StateGeneration = 2;

 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "SetupPostTuneFreeRunProbes: samples=" << ns
      << " spikes=" << n
      << " delay=" << double(Dataset->Delay)
      << " state_gen=" << int(Dataset->StateGeneration);
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 return true;
}

void NNeuronTimeLearner::UpdatePostTuneFreeRunPeak(void)
{
 if(!PostTuneFreeRunActive)
  return;
 if(!Dataset || !Neuron)
  return;

 const int ns = int(PostTuneMetrics.size());
 if(ns < 1)
  return;
 if(int(PostTuneSampleState.size()) != ns)
  PostTuneSampleState.assign(static_cast<size_t>(ns), PostTrainTune::SampleMetricState());

 const double amp = ReadPostTuneLiveMetric();
 const int iter = int(Dataset->Iteration);
 int curr = PostTuneLastDatasetIter;
 if(curr < 0)
 {
  curr = (iter >= 0 && iter < ns) ? iter : 0;
  PostTuneLastDatasetIter = curr;
 }
 else if(iter != PostTuneLastDatasetIter && iter >= 0 && iter < ns)
 {
  // Commit previous sample peak
  PostTrainTune::SampleMetricState &prev = PostTuneSampleState[static_cast<size_t>(curr)];
  if(prev.finite_ok && prev.observed)
  {
   PostTuneMetrics[static_cast<size_t>(curr)] = PostTuneLiveSomaMax;
   prev.peak = PostTuneLiveSomaMax;
   prev.finished = true;
  }
  else
  {
   PostTuneRunInvalid = true;
   prev.finished = false;
  }
  PostTuneLiveSomaMax = 0.0;
  curr = iter;
  PostTuneLastDatasetIter = curr;
 }
 else if(curr < 0 || curr >= ns)
  curr = 0;

 PostTrainTune::SampleMetricState &S = PostTuneSampleState[static_cast<size_t>(curr)];
 if(!std::isfinite(amp))
 {
  PostTuneRunInvalid = true;
  S.finite_ok = false;
 }
 else
 {
  S.observed = true;
  if(amp > PostTuneLiveSomaMax)
   PostTuneLiveSomaMax = amp;
 }

 const bool playback_done = (int(Dataset->StateGeneration) == 0);
 bool timed_out = false;
 if(!playback_done && Environment && PostTuneFreeRunStartTime >= 0.0)
 {
  const double now = Environment->GetTime().GetDoubleTime();
  const double budget = double(std::max(1, ns))
   * (EffectiveDatasetDelaySec() + PatternSpanSec() + SettleMarginSec() + 0.5);
  if(now - PostTuneFreeRunStartTime > budget)
   timed_out = true;
 }

 if(!playback_done && !timed_out)
  return;

 // Commit last sample
 {
  PostTrainTune::SampleMetricState &last = PostTuneSampleState[static_cast<size_t>(curr)];
  if(last.finite_ok && last.observed)
  {
   if(PostTuneLiveSomaMax > PostTuneMetrics[static_cast<size_t>(curr)])
    PostTuneMetrics[static_cast<size_t>(curr)] = PostTuneLiveSomaMax;
   last.peak = PostTuneMetrics[static_cast<size_t>(curr)];
   last.finished = true;
  }
  else
  {
   PostTuneRunInvalid = true;
   last.finished = false;
  }
 }

 if(timed_out)
 {
  PostTuneRunTerminal = PostTrainTune::kResultTimeout;
  PostTuneResult = PostTrainTune::kResultTimeout;
  for(int i = 0; i < ns; ++i)
  {
   if(!PostTuneSampleState[static_cast<size_t>(i)].finished)
    PostTuneRunInvalid = true;
  }
 }

 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "PostTuneFreeRun done playback=" << (playback_done ? 1 : 0)
      << " timeout=" << (timed_out ? 1 : 0)
      << " invalid=" << (PostTuneRunInvalid ? 1 : 0) << " metrics=[";
  for(size_t i = 0; i < PostTuneMetrics.size(); ++i)
  {
   if(i) oss << ',';
   oss << PostTuneMetrics[i];
  }
  oss << "]";
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }

 FinalizePostTuneMid();
}

void NNeuronTimeLearner::EnterPostTunePhase(void)
{
 const int n = NumInputDendrite.GetData();
 const int mode = PostTrainTipResistanceMode.GetData();
 PostTuneTipSnapshot = TipSynapseResistance.GetData();
 if(int(PostTuneTipSnapshot.size()) != n)
  PostTuneTipSnapshot.resize(static_cast<size_t>(n), SynapseResistanceBase.GetData());

 PostTunePatterns.clear();
 PostTuneMetrics.clear();
 Stage0SepHave = false;
 Stage0SepTgt = std::numeric_limits<double>::quiet_NaN();
 Stage0SepMaxFoil = std::numeric_limits<double>::quiet_NaN();
 Stage0SepGap = std::numeric_limits<double>::quiet_NaN();
 Stage0SepMargin = std::numeric_limits<double>::quiet_NaN();
 PostTuneTargetIsi.assign(static_cast<size_t>(n), 0.0);
 for(int i = 0; i < n; ++i)
 {
  if(InputPattern.GetRows() > i && InputPattern.GetCols() > 0)
   PostTuneTargetIsi[static_cast<size_t>(i)] = InputPattern(i, 0);
 }
 PostTunePatterns = PostTrainTune::BuildRecognitionProbePatterns(
  PostTuneTargetIsi, PostTrainSyntheticFoilCount.GetData());
 PostTuneMetrics.assign(PostTunePatterns.size(), 0.0);

 PostTuneSearchPass = 0;
 PostTuneSearchTip = 0;
 PostTuneSearchMult = -1;
 PostTuneBestGap = -1e300;
 PostTuneSearchReverted = false;
 PostTuneBestTips.clear();
 PostTuneTrialTips.clear();
 PostTuneFreeRunActive = false;
 PostTuneLiveSomaMax = 0.0;
 PostTuneLastDatasetIter = -1;
 PostTuneFreeRunStartTime = -1.0;
 PostTuneSampleState.clear();
 PostTuneRunInvalid = false;
 PostTuneRunTerminal = PostTrainTune::kResultNone;
 PostTuneResult = PostTrainTune::kResultNone;
 if(mode == PostTrainTune::kPostTipSearchSynthetic)
  PostTuneTrialTips = PostTrainTune::MakeCanonRminVector(
   n, TipResistanceCanonFloor.GetData(), TipResistanceCanonLast.GetData());

 ApplyPostTrainTipMode(false);

 TrainingPhase = kPhasePostTune;
 CanChangeDendLength = false;
 PostTrainTuneComplete = false;
 IsNeedToTrain.SetDataDirect(true);

 const double silent = PostTrainSilentThreshold.GetData();
 SetLTZThreshold(silent);
 LTZThreshold.SetDataDirect(silent);
 UseFixedLTZThreshold.SetDataDirect(true);

 // Canon/Flat/Keep/Off: free-run multi-sample Dataset like Test silent mid.
 if(mode != PostTrainTune::kPostTipSearchSynthetic)
 {
  if(!SetupPostTuneFreeRunProbes())
  {
   PostTuneFreeRunActive = false;
   PushPostTunePattern(0);
  }
 }
 else
 {
  PostTuneFreeRunActive = false;
  PushPostTunePattern(0);
 }

 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "phase -> PostTune mode=" << mode
      << " patterns=" << PostTunePatterns.size()
      << " free_run=" << (PostTuneFreeRunActive ? 1 : 0)
      << " silent=" << silent << " tips=[";
  for(int i = 0; i < n && i < int(TipSynapseResistance.size()); ++i)
  {
   if(i) oss << ',';
   oss << TipSynapseResistance[static_cast<size_t>(i)];
  }
  oss << "]";
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
}

void NNeuronTimeLearner::FinalizePostTuneMid(void)
{
 const bool inference = !IsNeedToTrain.GetData()
  && TrainingPhase.GetData() == kPhaseDone;
 if(PostTrainTuneComplete.GetData() && TrainingPhase.GetData() == kPhaseDone
    && FixedLTZThreshold.GetData() < 0.9 && !PostTuneInferenceMidPending
    && !PostTuneFreeRunActive)
  return;

 double mid = FixedLTZThreshold.GetData();
 double gap = 0.0;
 double candidate_mid = std::numeric_limits<double>::quiet_NaN();
 bool landscape_ok = false;
 bool test_applied_candidate_mid = false;
 const double prior_thr = FixedLTZThreshold.GetData();
 const bool have_sample_state = !PostTuneSampleState.empty();
 const bool run_bad = PostTuneRunInvalid
  || PostTuneRunTerminal == PostTrainTune::kResultTimeout
  || PostTuneRunTerminal == PostTrainTune::kResultSetupFailure
  || (have_sample_state && !PostTrainTune::AllSamplesValid(PostTuneSampleState));

 if(EnablePostTrainMidThreshold.GetData() && !PostTuneMetrics.empty())
 {
  if(run_bad)
  {
   mid = PostTrainSilentThreshold.GetData();
   gap = 0.0;
   landscape_ok = false;
   if(PostTuneRunTerminal == PostTrainTune::kResultTimeout)
    PostTuneResult = PostTrainTune::kResultTimeout;
   else if(PostTuneRunTerminal == PostTrainTune::kResultSetupFailure)
    PostTuneResult = PostTrainTune::kResultSetupFailure;
   else
    PostTuneResult = PostTrainTune::kResultInvalidMetrics;
   // No Success claim; keep silent (do not retain prior as "new calibration").
   (void)prior_thr;
   Stage0SepHave = true;
   PostTrainTune::FillSepMarginFields(
    false, 0.0, std::vector<double>(),
    Stage0SepTgt, Stage0SepMaxFoil, Stage0SepGap, Stage0SepMargin);
  }
  else
  {
   const double tgt = PostTuneMetrics[0];
   std::vector<double> foils;
   for(size_t i = 1; i < PostTuneMetrics.size(); ++i)
    foils.push_back(PostTuneMetrics[i]);
   const bool metrics_ok = PostTrainTune::MetricsFinite(tgt, foils);
   landscape_ok = metrics_ok && PostTrainTune::LandscapeOk(tgt, foils);
   Stage0SepHave = true;
   PostTrainTune::FillSepMarginFields(
    metrics_ok, tgt, foils,
    Stage0SepTgt, Stage0SepMaxFoil, Stage0SepGap, Stage0SepMargin);
   if(metrics_ok)
   {
    PostTrainTune::ComputeMidThreshold(tgt, foils, mid, gap);
    if(std::isfinite(mid))
     candidate_mid = mid;
   }
   else
   {
    mid = PostTrainSilentThreshold.GetData();
    gap = 0.0;
   }
   // Tiny-gap: foils all below tgt but gap < 1e-4 — still a usable mid (best-effort).
   // If any foil >= tgt, candidate mid cannot be selective (would fire that foil).
   const bool foils_all_below = metrics_ok
    && PostTrainTune::LandscapeOk(tgt, foils);
   const bool tiny_gap_fail = foils_all_below && gap < 1e-4;
   if(metrics_ok && gap < 1e-4)
    landscape_ok = false;
   // A→B→C: ideal → tiny-gap best-effort mid → KeepDone TipR + silent for Test.
   const int tip_mode = PostTrainTipResistanceMode.GetData();
   const bool search_train_silent = !inference
    && tip_mode == PostTrainTune::kPostTipSearchSynthetic;
   if(search_train_silent)
   {
    mid = PostTrainSilentThreshold.GetData();
    if(!metrics_ok)
     PostTuneResult = PostTrainTune::kResultInvalidMetrics;
    else if(!landscape_ok)
     PostTuneResult = PostTrainTune::kResultNonSeparable;
    else
     PostTuneResult = PostTrainTune::kResultSuccess;
   }
   else if(metrics_ok && landscape_ok)
   {
    PostTuneResult = PostTrainTune::kResultSuccess;
   }
   else if(tiny_gap_fail && std::isfinite(candidate_mid)
           && std::isfinite(tgt) && candidate_mid > 0.0 && candidate_mid < tgt)
   {
    mid = candidate_mid;
    PostTuneResult = PostTrainTune::kResultBestEffort;
   }
   else
   {
    // Leave current TipR (Canon/Flat/…) and silent mid so Test inference mid can
    // run (FixedLTZ≥0.9). Auto TipR→snapshot regresses PASS×3 preinh; use tip-mode
    // KeepDone explicitly for D3-style cases (see A2.1).
    mid = PostTrainSilentThreshold.GetData();
    if(!metrics_ok)
     PostTuneResult = PostTrainTune::kResultInvalidMetrics;
    else
     PostTuneResult = PostTrainTune::kResultNonSeparable;
   }
  }
  test_applied_candidate_mid = PostTrainTune::ApplyCandidateMidOnNonSeparableTest(
   inference,
   UseCandidateMidOnNonSeparableTest.GetData(),
   PostTrainSilentThreshold.GetData(),
   PostTuneResult.GetData(),
   candidate_mid,
   mid);
  FixedLTZThreshold.SetDataDirect(mid);
  CalibratedFixedLTZThreshold.SetDataDirect(mid);
  AutoCalibrateFixedLTZThreshold.SetDataDirect(false);
  UseFixedLTZThreshold.SetDataDirect(true);
 }

 PostTuneFreeRunActive = false;
 PostTuneLiveSomaMax = 0.0;
 PostTuneLastDatasetIter = -1;
 PostTuneFreeRunStartTime = -1.0;
 PostTuneInferenceMidPending = false;
 PostTuneRunInvalid = false;
 PostTuneRunTerminal = PostTrainTune::kResultNone;

 if(!PostTuneTargetIsi.empty() && !inference)
 {
  const int n = NumInputDendrite.GetData();
  MDMatrix<double> matrix;
  matrix.Resize(n, 1, 0.0);
  for(int i = 0; i < n; ++i)
  {
   const double v = (i < int(PostTuneTargetIsi.size()))
    ? PostTuneTargetIsi[static_cast<size_t>(i)] : 0.0;
   matrix(i, 0) = (v < 0.0) ? 0.0 : v;
  }
  InputPattern.SetDataDirect(matrix);
  SyncInputPatternToDataset(&matrix);
 }
 else if(inference && Dataset)
 {
  if(PostTuneHaveSavedMatrix)
  {
   Dataset->SetMatrixData(PostTuneSavedMatrix);
   Dataset->SetMatrixClasses(PostTuneSavedClasses);
   Dataset->LoopSamples = false;
   Dataset->AdvanceSampleAfterBurst = true;
   Dataset->Iteration.SetDataDirect(0);
   Dataset->StateGeneration = 2;
   Dataset->Reset();
   if(NPulseGeneratorTransit *g = GetDatasetGenerator())
    g->Reset();
   if(Neuron)
    Neuron->Reset();
   for(int d = 0; d < NumInputDendrite; ++d)
    RelinkDendriteSynapsesToDataset(d);
   PostTuneHaveSavedMatrix = false;
  }
  if(Environment)
  {
   std::string csv = Environment->GetCurrentDataDir();
   if(!csv.empty() && csv.back() != '/' && csv.back() != '\\')
    csv.push_back('/');
   csv += "SelectivityLog/results.csv";
   std::remove(csv.c_str());
  }
  if(UEPtr<UContainer> parent = GetOwner())
  {
   if(UEPtr<NPatternResponseAnalyzer> ana =
       parent->GetComponentL<NPatternResponseAnalyzer>(
        std::string("PatternResponseAnalyzer"), true))
   {
    ana->Reset();
    ana->Enable = true;
    ana->TrialIndex = 0;
   }
  }
 }

 PostTrainTuneComplete = true;
 TrainingPhase = kPhaseDone;
 CanChangeDendLength = false;
 SetLTZThreshold(FixedLTZThreshold.GetData());
 LTZThreshold.SetDataDirect(FixedLTZThreshold.GetData());
 if(!inference)
 {
  SetIsNeedToTrain(false);
  IsNeedToTrain.SetDataDirect(false);
  AppendTrainingDoneAudit();
 }
 else
  PostTuneInferenceMidDone = true;

 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "phase -> Done (PostTune) mid=" << mid << " gap=" << gap
      << " landscape_ok=" << (landscape_ok ? 1 : 0)
      << " inference=" << (inference ? 1 : 0)
      << " FixedLTZ=" << FixedLTZThreshold.GetData()
      << " probes=" << PostTuneMetrics.size();
  if(!PostTuneMetrics.empty())
  {
   oss << " metrics=[";
   for(size_t i = 0; i < PostTuneMetrics.size(); ++i)
   {
    if(i) oss << ',';
    oss << PostTuneMetrics[i];
   }
   oss << "]";
  }
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 {
  std::string path;
  if(Environment)
   path = Environment->GetCurrentDataDir();
  if(!path.empty())
  {
   if(path.back() != '/' && path.back() != '\\')
    path.push_back('/');
   path += "posttune_complete.flag";
   std::ofstream flag(path.c_str(), std::ios::trunc);
   if(flag)
   {
    flag << std::setprecision(17)
         << "mid=" << mid << " gap=" << gap
         << " landscape_ok=" << (landscape_ok ? 1 : 0)
         << " inference=" << (inference ? 1 : 0)
         << " result=" << int(PostTuneResult.GetData())
         << " FixedLTZ=" << FixedLTZThreshold.GetData();
    if(std::isfinite(candidate_mid))
     flag << " candidate_mid=" << candidate_mid;
    if(test_applied_candidate_mid)
     flag << " test_mid_policy=candidate";
    if(Stage0SepHave)
    {
     flag << " sep_tgt=" << Stage0SepTgt
          << " sep_max_foil=" << Stage0SepMaxFoil
          << " sep_gap=" << Stage0SepGap
          << " sep_margin=" << Stage0SepMargin;
    }
    if(PostTrainTipResistanceMode.GetData()
       == PostTrainTune::kPostTipSearchSynthetic)
     flag << " search_reverted=" << (PostTuneSearchReverted ? 1 : 0);
    flag << "\n";
    {
     const std::vector<double> tipr = TipSynapseResistance.GetData();
     if(!tipr.empty())
     {
      flag << "tipr=";
      for(size_t i = 0; i < tipr.size(); ++i)
       flag << (i ? " " : "") << tipr[i];
      flag << "\n";
     }
    }
    if(!PostTuneTipSnapshot.empty())
    {
     flag << "tipr_snapshot=";
     for(size_t i = 0; i < PostTuneTipSnapshot.size(); ++i)
      flag << (i ? " " : "") << PostTuneTipSnapshot[i];
     flag << "\n";
    }
    if(!PostTuneMetrics.empty())
    {
     flag << "metrics=";
     for(size_t i = 0; i < PostTuneMetrics.size(); ++i)
      flag << (i ? "," : "") << PostTuneMetrics[i];
     flag << "\n";
    }
   }
   {
    std::ofstream dbg("/tmp/posttune_infer_mid_dbg.txt", std::ios::app);
    if(dbg)
     dbg << "Finalize wrote flag path=" << path
         << " mid=" << mid << " inference=" << (inference ? 1 : 0)
         << " ok=" << (flag ? 1 : 0) << "\n";
   }
  }
  else
  {
   std::ofstream dbg("/tmp/posttune_infer_mid_dbg.txt", std::ios::app);
   if(dbg)
    dbg << "Finalize NO CurrentDataDir mid=" << mid
        << " inference=" << (inference ? 1 : 0) << "\n";
  }
 }
}

bool NNeuronTimeLearner::MaybeStartInferenceMidProbes(void)
{
 auto diag = [this](const char *msg) {
  std::string path;
  if(Environment)
   path = Environment->GetCurrentDataDir();
  if(path.empty())
   path = "/tmp/";
  if(path.back() != '/' && path.back() != '\\')
   path.push_back('/');
  path += "posttune_mid_dbg.txt";
  std::ofstream dbg(path.c_str(), std::ios::app);
  if(dbg)
   dbg << msg
       << " Need=" << (IsNeedToTrain.GetData() ? 1 : 0)
       << " TuneEn=" << (EnablePostTrainTuning.GetData() ? 1 : 0)
       << " MidEn=" << (EnablePostTrainMidThreshold.GetData() ? 1 : 0)
       << " FixedLTZ=" << FixedLTZThreshold.GetData()
       << " MidDone=" << (PostTuneInferenceMidDone ? 1 : 0)
       << " FreeRun=" << (PostTuneFreeRunActive ? 1 : 0)
       << "\n";
 };

 if(PostTuneInferenceMidDone || PostTuneFreeRunActive)
 {
  if(PostTuneFreeRunActive)
   diag("MaybeStart: already FreeRun");
  return PostTuneFreeRunActive;
 }
 if(IsNeedToTrain.GetData())
 {
  diag("MaybeStart: skip Need=1");
  return false;
 }
 if(!EnablePostTrainTuning.GetData() || !EnablePostTrainMidThreshold.GetData())
 {
  diag("MaybeStart: skip tuning/mid off");
  if(RDK::GetLogger())
   RDK::GetLogger()->LogMessage(RDK_EX_INFO, "NNeuronTimeLearner",
    "MaybeStartInferenceMid: skip (PostTrainTuning/MidThreshold off)");
  return false;
 }
 if(FixedLTZThreshold.GetData() < 0.9)
 {
  diag("MaybeStart: skip FixedLTZ<0.9");
  return false;
 }
 diag("MaybeStart: enter");
 // TipR already fixed by PostTune (Canon/Flat/KeepDone/Search) — no shape gate.

 const int n = NumInputDendrite.GetData();
 if(n < 1)
  return false;
 // A new saved-matrix inference attempt owns fresh observations. Equal
 // sample cardinality is not evidence that an earlier sample was visited.
 PostTuneSampleState.clear();
 PostTuneRunInvalid = false;
 PostTuneRunTerminal = PostTrainTune::kResultNone;
 PostTuneResult = PostTrainTune::kResultNone;
 PostTrainTuneComplete = false;
 Stage0SepHave = false;
 Stage0SepTgt = Stage0SepMaxFoil = Stage0SepGap = Stage0SepMargin =
  std::numeric_limits<double>::quiet_NaN();
 PostTuneTargetIsi.assign(static_cast<size_t>(n), 0.0);
 if(Dataset && Dataset->MaxSpikesPerFeature.GetData() == n
    && Dataset->MatrixData.GetRows() >= n)
 {
  for(int i = 0; i < n; ++i)
   PostTuneTargetIsi[static_cast<size_t>(i)] = Dataset->MatrixData(i, 0);
 }
 else
 {
  for(int i = 0; i < n; ++i)
  {
   if(InputPattern.GetRows() > i && InputPattern.GetCols() > 0)
    PostTuneTargetIsi[static_cast<size_t>(i)] = InputPattern(i, 0);
  }
 }
 PostTunePatterns = PostTrainTune::BuildRecognitionProbePatterns(
  PostTuneTargetIsi, PostTrainSyntheticFoilCount.GetData());
 PostTuneMetrics.assign(PostTunePatterns.size(), 0.0);
 PostTuneInferenceMidPending = true;
 PostTuneHaveSavedMatrix = false;
 if(Dataset)
 {
  PostTuneSavedMatrix = Dataset->MatrixData.GetData();
  PostTuneSavedClasses = Dataset->MatrixClasses.GetData();
  PostTuneHaveSavedMatrix = (PostTuneSavedMatrix.GetRows() > 0);
 }
 {
  std::string dpath;
  if(Environment)
   dpath = Environment->GetCurrentDataDir();
  if(!dpath.empty())
  {
   if(dpath.back() != '/' && dpath.back() != '\\')
    dpath.push_back('/');
   dpath += "posttune_mid_dbg.txt";
   std::ofstream dbg(dpath.c_str(), std::ios::app);
   if(dbg)
    dbg << "savedMatrix rows=" << PostTuneSavedMatrix.GetRows()
        << " have=" << (PostTuneHaveSavedMatrix ? 1 : 0)
        << " maxSpikes=" << (Dataset ? int(Dataset->MaxSpikesPerFeature) : -1)
        << "\n";
  }
 }
 if(UEPtr<UContainer> parent = GetOwner())
 {
  if(UEPtr<NPatternResponseAnalyzer> ana =
      parent->GetComponentL<NPatternResponseAnalyzer>(
       std::string("PatternResponseAnalyzer"), true))
   ana->Enable = false;
 }
 TrainingPhase = kPhaseDone;
 const double silent = PostTrainSilentThreshold.GetData();
 SetLTZThreshold(silent);
 LTZThreshold.SetDataDirect(silent);
 UseFixedLTZThreshold.SetDataDirect(true);

 if(PostTuneHaveSavedMatrix && Dataset)
 {
  const int nspikes = NumInputDendrite.GetData();
  const int max_spikes = Dataset->MaxSpikesPerFeature.GetData() > 0
   ? int(Dataset->MaxSpikesPerFeature) : nspikes;
  const int ns = PostTuneSavedMatrix.GetRows() / std::max(1, max_spikes);
  if(ns >= 2)
  {
   PostTuneMetrics.assign(static_cast<size_t>(ns), 0.0);
   PostTuneSampleState.assign(static_cast<size_t>(ns), PostTrainTune::SampleMetricState());
   PostTuneFreeRunActive = true;
   PostTuneLiveSomaMax = 0.0;
   PostTuneLastDatasetIter = -1;
   PostTuneFreeRunStartTime = Environment
    ? Environment->GetTime().GetDoubleTime() : 0.0;
   Dataset->SetMatrixData(PostTuneSavedMatrix);
   Dataset->SetMatrixClasses(PostTuneSavedClasses);
   Dataset->Delay = EffectiveDatasetDelaySec();
   Dataset->AdvanceSampleAfterBurst = true;
   Dataset->LoopSamples = false;
   Dataset->Iteration.SetDataDirect(0);
   Dataset->StateGeneration = 2;
   Dataset->Reset();
   if(NPulseGeneratorTransit *g = GetDatasetGenerator())
    g->Reset();
   Dataset->StateGeneration = 2;
   {
    std::string dpath;
    if(Environment)
     dpath = Environment->GetCurrentDataDir();
    if(!dpath.empty())
    {
     if(dpath.back() != '/' && dpath.back() != '\\')
      dpath.push_back('/');
     dpath += "posttune_mid_dbg.txt";
     std::ofstream dbg(dpath.c_str(), std::ios::app);
     if(dbg)
      dbg << "Matrix free_run ns=" << ns
          << " delay=" << double(Dataset->Delay)
          << " gapEff=" << EffectiveIterationGapSec()
          << " auto_gap=" << (AutoScaleIterationGap.GetData() ? 1 : 0)
          << "\n";
    }
   }
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "InferenceMid: Matrix free_run samples=" << ns
        << " delay=" << double(Dataset->Delay)
        << " gapEff=" << EffectiveIterationGapSec()
        << " auto_gap=" << (AutoScaleIterationGap.GetData() ? 1 : 0);
    RDK::GetLogger()->LogMessage(RDK_EX_INFO, "NNeuronTimeLearner", oss.str());
   }
   return true;
  }
 }

 if(!SetupPostTuneFreeRunProbes())
 {
  PostTuneInferenceMidPending = false;
  PostTuneFreeRunActive = false;
  // Do not mark MidDone: allow retry next tick; log loudly.
  if(RDK::GetLogger())
   RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronTimeLearner",
    "InferenceMid: SetupPostTuneFreeRunProbes failed (will retry)");
  return false;
 }
 if(RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "InferenceMid: start free_run patterns=" << PostTunePatterns.size();
  RDK::GetLogger()->LogMessage(RDK_EX_INFO, "NNeuronTimeLearner", oss.str());
 }
 return true;
}

void NNeuronTimeLearner::HandlePostTuneFinishIteration(void)
{
 if(PostTunePatternIndex >= 0 && PostTunePatternIndex < int(PostTuneMetrics.size()))
  PostTuneMetrics[static_cast<size_t>(PostTunePatternIndex)] = ReadPostTuneProbeMetric();

 const int next = PostTunePatternIndex + 1;
 if(next < int(PostTunePatterns.size()))
 {
  PushPostTunePattern(next);
  return;
 }

 double mid = 0.0;
 double gap = 0.0;
 std::vector<double> foils;
 if(!PostTuneMetrics.empty())
 {
  const double tgt = PostTuneMetrics[0];
  for(size_t i = 1; i < PostTuneMetrics.size(); ++i)
   foils.push_back(PostTuneMetrics[i]);
  PostTrainTune::ComputeMidThreshold(tgt, foils, mid, gap);
 }

 const int mode = PostTrainTipResistanceMode.GetData();
 if(mode == PostTrainTune::kPostTipSearchSynthetic)
 {
  const double tgt = PostTuneMetrics.empty() ? 0.0 : PostTuneMetrics[0];
  const bool landscape_ok = !PostTuneMetrics.empty()
   && PostTrainTune::LandscapeOk(tgt, foils);
  if(landscape_ok && gap > PostTuneBestGap)
  {
   PostTuneBestGap = gap;
   PostTuneBestTips = TipSynapseResistance.GetData();
  }
  else if(!landscape_ok && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "SearchSynthetic: skip_candidate landscape_ok=0 gap=" << gap
       << " BestGap=" << PostTuneBestGap;
   RDK::GetLogger()->LogMessage(RDK_EX_INFO, "NNeuronTimeLearner", oss.str());
  }

  const int n = NumInputDendrite.GetData();
  const int max_pass = std::max(1, PostTrainTipSearchIters.GetData());
  ++PostTuneSearchMult;
  if(PostTuneSearchMult > 2)
  {
   PostTuneSearchMult = 0;
   ++PostTuneSearchTip;
  }
  if(PostTuneSearchTip >= n)
  {
   PostTuneSearchTip = 0;
   ++PostTuneSearchPass;
  }

  if(PostTuneSearchPass < max_pass)
  {
   std::vector<double> base = PostTuneBestTips.empty()
    ? TipSynapseResistance.GetData() : PostTuneBestTips;
   if(int(base.size()) != n)
    base.resize(static_cast<size_t>(n), TipResistanceCanonFloor.GetData());
   static const double kMults[3] = {0.5, 1.0, 2.0};
   const double mult = kMults[PostTuneSearchMult];
   PostTuneTrialTips = base;
   PostTuneTrialTips[static_cast<size_t>(PostTuneSearchTip)] =
    ClampResistance(PostTuneSearchTip,
     base[static_cast<size_t>(PostTuneSearchTip)] * mult);
   ApplyPostTrainTipMode(false);
   PostTuneMetrics.assign(PostTunePatterns.size(), 0.0);
   PushPostTunePattern(0);
   return;
  }

  if((PostTuneBestTips.empty() || PostTuneBestGap <= 0.0)
     && !PostTuneTipSnapshot.empty())
  {
   PostTuneTrialTips = PostTuneTipSnapshot;
   ApplyPostTrainTipMode(true);
   PostTuneSearchReverted = true;
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "SearchSynthetic: revert_to_snapshot BestGap=" << PostTuneBestGap;
    RDK::GetLogger()->LogMessage(RDK_EX_INFO, "NNeuronTimeLearner", oss.str());
   }
  }
  else if(!PostTuneBestTips.empty())
  {
   PostTuneTrialTips = PostTuneBestTips;
   ApplyPostTrainTipMode(false);
   PostTuneSearchReverted = false;
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "SearchSynthetic: apply_best_tips gap=" << PostTuneBestGap;
    RDK::GetLogger()->LogMessage(RDK_EX_INFO, "NNeuronTimeLearner", oss.str());
   }
  }

  // Port Branch: recalibrate mid via free-run after Search selection.
  PostTuneMetrics.assign(PostTunePatterns.size(), 0.0);
  if(SetupPostTuneFreeRunProbes())
   return;
  PostTuneResult = PostTrainTune::kResultSetupFailure;
  if(RDK::GetLogger())
   RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronTimeLearner",
    "PostTune: SetupPostTuneFreeRunProbes failed after Search — Complete=false");
  return;
 }

 FinalizePostTuneMid();
}

/// Edge-detect a new Dataset pulse
bool NNeuronTimeLearner::DetectNewImpulse(void)
{
 return DetectNewImpulseCount() > 0;
}

/// How many new pulses since last check
int NNeuronTimeLearner::DetectNewImpulseCount(void)
{
 NPulseGeneratorTransit *gen = GetDatasetGenerator();
 if(!gen)
  return 0;
 
 const int counter = gen->PulseCounter;
 double out = 0.0;
 if(gen->Output.GetRows() > 0 && gen->Output.GetCols() > 0)
  out = gen->Output(0, 0);
 
 return TimeLearner::Legacy::DetectPulses(counter, out, PrevPulseCounter, PrevGenOutput);
}

/// Start a training burst/iteration at time now
void NNeuronTimeLearner::BeginTrainingIteration(double now)
{
 // F3: deterministic membrane IC before each training burst (opt-in).
 // Called only from Training() when starting a pack; Test inference and
 // PostTune free-run do not enter BeginTrainingIteration.
 if(ResetNeuronBeforeTrainBurst.GetData() && Neuron)
  Neuron->Reset();
 StartIterTime = now;
 FirstImpulseTime = now;
 MaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 TimeOfMaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 PulseIndexInIter = 0;
 ActiveMeasureSoma = -1;
 PeakLocked.assign(NumInputDendrite, false);
 PeakSeen.assign(NumInputDendrite, false);
 ExpectedPulseRelTimes.assign(NumInputDendrite, 0.0);
 {
  // FirstImpulseTime is the detected first pulse. Rel times are gaps after that pulse,
  // so Expected[0]=0 (not cumsum including the pre-first ISI — that shifted measure
  // windows +0.01 and missed L=1 peaks at ~FI+0.008).
  ExpectedPulseRelTimes[0] = 0.0;
  // PostTune's single-presentation loop measures the actual transient matrix;
  // its timing windows must not be derived from the immutable training goal.
  const auto& presented = (TrainingPhase.GetData()==kPhasePostTune && Dataset)
   ? Dataset->MatrixData.GetData() : InputPattern.GetData();
  double acc = 0.0;
  for(int i = 1; i < NumInputDendrite; ++i)
  {
   double isi = 0.0;
   if(presented.GetRows() > i && presented.GetCols() > 0)
    isi = presented(i, 0);
   if(isi < 0.0)
    isi = 0.0;
   acc += isi;
   ExpectedPulseRelTimes[static_cast<size_t>(i)] = acc;
  }
 }
 WaitingPeakAfterLastPulse = (NumInputDendrite <= 1);
 LastPulseTime = now;
 IterationActive = true;
 IsFirstBeat = false;
 PeakRel.assign(static_cast<size_t>(NumInputDendrite.GetData()), 0.0);
 DelayFromPulse.assign(static_cast<size_t>(NumInputDendrite.GetData()), 0.0);
 IterMinLTZPotential = std::numeric_limits<double>::max();
 IterMaxLTZPotential = 0.0;
 IterLTZTrackingActive = false;
 
 // Structure changes are applied in FinishTrainingIteration (during the inter-burst
 // gap). Changing length here would Reset() the neuron after pulse 0 and break timing.
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "BeginTrainingIteration: iter=" << CountIteration
      << " phase=" << TrainingPhase.GetData()
      << " t=" << now
      << " N=" << NumInputDendrite.GetData()
      << " gap=" << IterationGap.GetData()
      << " gapEff=" << EffectiveIterationGapSec()
      << " gapPhys=" << (PatternSpanSec() + SettleMarginSec() + kGapSlack)
      << " auto_gap=" << (AutoScaleIterationGap.GetData() ? 1 : 0)
      << " delay=" << Delay.GetData()
      << " span=" << PatternSpanSec()
      << " settle=" << SettleMarginSec()
      << " expected=[";
  for(size_t i = 0; i < ExpectedPulseRelTimes.size(); ++i)
  {
   if(i) oss << ',';
   oss << ExpectedPulseRelTimes[i];
  }
  oss << "]";
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
}

/// Close iteration: decide length/synapse/R updates
void NNeuronTimeLearner::FinishTrainingIteration(void)
{
 PrevDissynchronization = Dissynchronization;
 SomaPeakValid.assign(static_cast<size_t>(NumInputDendrite.GetData()), false);
 for(int i = 0; i < NumInputDendrite; ++i)
 {
  const bool valid = (i < int(MaxIterSomaAmp.size()))
   && (MaxIterSomaAmp[i] > kMinMeasurableSomaAmp)
   && (i < int(PeakSeen.size()) ? PeakSeen[i] : false);
  if(i < int(SomaPeakValid.size()))
   SomaPeakValid[i] = valid;
  if(!valid && EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "FinishTrainingIteration: soma " << (i + 1)
       << " no peak detected (amp="
       << ((i < int(MaxIterSomaAmp.size())) ? MaxIterSomaAmp[i] : 0.0) << ")";
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
 }
 
 // Preserve the single-synapse amplitude reference before any structural
 // update in this iteration can lengthen the cable. MeasureMaxPotentialAndTime
 // may lock an earlier pulse without closing its own window after the active
 // pulse advances; the completed iteration audit still carries the valid peak.
 for(int i = 0; i < NumInputDendrite; ++i)
 {
  const bool window_closed = i < int(PeakLocked.size())
   && PeakLocked[static_cast<size_t>(i)];
  const bool peak_valid = i < int(SomaPeakValid.size())
   && SomaPeakValid[static_cast<size_t>(i)];
  const bool unit_length = i < int(DendriteLength.GetData().size())
   && DendriteLength[static_cast<size_t>(i)] == 1;
  const int synapse_count = i < int(NumSynapse.size())
   ? NumSynapse[static_cast<size_t>(i)] : 0;
  if(i < int(InitialSomaPotential.size()) && i < int(MaxIterSomaAmp.size())
     && TimeLearnerAmpReference::ShouldCaptureFinalizedSingleSynapsePeakReference(
         TrainingPhase.GetData() != kPhasePostTune,
         unit_length,
         synapse_count,
         window_closed,
         peak_valid,
         MaxIterSomaAmp[static_cast<size_t>(i)],
         InitialSomaPotential[static_cast<size_t>(i)]))
   InitialSomaPotential[static_cast<size_t>(i)] = MaxIterSomaAmp[static_cast<size_t>(i)];
 }

 ComputePeakRelAndDelay();
 
 if(TrainingPhase == kPhasePostTune)
 {
  HandlePostTuneFinishIteration();
  CommitPrevPeakSnapshot();
  PrevFirstImpulseTime = FirstImpulseTime;
  HasPrevIteration = true;
  IterationActive = false;
  ActiveMeasureSoma = -1;
  WaitingPeakAfterLastPulse = false;
  IsFirstBeat = true;
  UpdateNormTraces();
  AppendTrainingIterationAudit(DendriteLength.GetData());
  CountIteration++;
  return;
 }
 
 if(TrainingPhase != kPhaseDone && IsNeedToTrain)
 {
  ActiveDendrite = SelectActiveDendrite();
  DendStatus.assign(static_cast<size_t>(NumInputDendrite.GetData()), 0);
  if(!HasPrevPeakSnapshot)
  {
   if(EnableDebug.GetData() && RDK::GetLogger())
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner",
     "FinishTrainingIteration: bootstrap waiting valid ref peak (no growth)");
  }
  else
  {
   ChangeDendriteStatus(ActiveDendrite); // length: one active dendrite
   // Refresh abs-dt / best-effort before synapse status so dead-tip + length_ok
   // can clear SynapseStatus on the same burst (not one rotation later).
   RefreshDendLastAbsDtFromPrevAnchor();
   for(int i = 0; i < NumInputDendrite; i++)
    ChangeSynapseStatus(i); // amp: all somas
  }
 }
 
 for(int i = 0; i < NumInputDendrite; i++)
  PrevInputPattern[i] = InputPattern[i];
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "FinishTrainingIteration: iter=" << CountIteration
      << " phase=" << TrainingPhase.GetData()
      << " active=" << ActiveDendrite
      << " hasPrev=" << (HasPrevPeakSnapshot ? 1 : 0)
      << " pulseIndex=" << PulseIndexInIter
      << " DendStatus=[";
  for(size_t i = 0; i < DendStatus.size(); ++i)
  {
   if(i) oss << ',';
   oss << DendStatus[i];
  }
  oss << "] SynapseStatus=[";
  for(size_t i = 0; i < SynapseStatus.size(); ++i)
  {
   if(i) oss << ',';
   oss << SynapseStatus[i];
  }
  oss << "] NumSynapse=[";
  for(size_t i = 0; i < NumSynapse.size(); ++i)
  {
   if(i) oss << ',';
   oss << NumSynapse[i];
  }
  oss << "] times=[";
  for(size_t i = 0; i < TimeOfMaxIterSomaAmp.size(); ++i)
  {
   if(i) oss << ',';
   oss << TimeOfMaxIterSomaAmp[i];
  }
  oss << "] peakRel=[";
  for(size_t i = 0; i < PeakRel.size(); ++i)
  {
   if(i) oss << ',';
   oss << PeakRel[i];
  }
  oss << "] delay=[";
  for(size_t i = 0; i < DelayFromPulse.size(); ++i)
  {
   if(i) oss << ',';
   oss << DelayFromPulse[i];
  }
  oss << "] prevPeakRel=[";
  for(size_t i = 0; i < PrevPeakRel.size(); ++i)
  {
   if(i) oss << ',';
   oss << PrevPeakRel[i];
  }
  oss << "] amp=[";
  for(size_t i = 0; i < MaxIterSomaAmp.size(); ++i)
  {
   if(i) oss << ',';
   oss << MaxIterSomaAmp[i];
  }
  oss << "] initial=[";
  for(size_t i = 0; i < InitialSomaPotential.size(); ++i)
  {
   if(i) oss << ',';
   oss << InitialSomaPotential[i];
  }
  oss << "] ampDt=[";
  for(size_t i = 0; i < MaxIterSomaAmp.size(); ++i)
  {
   if(i) oss << ',';
   const double initial = (i < InitialSomaPotential.size())
    ? InitialSomaPotential[i] : 0.0;
   oss << (initial - MaxIterSomaAmp[i]);
  }
  oss << "] atCap=[";
  for(size_t i = 0; i < NumSynapse.size(); ++i)
  {
   if(i) oss << ',';
   oss << ((NumSynapse[i] >= kMaxSynapsesPerDend) ? 1 : 0);
  }
  oss << "] resistance=[";
  for(size_t i = 0; i < TipSynapseResistance.size(); ++i)
  {
   if(i) oss << ',';
   oss << TipSynapseResistance[i];
  }
  oss << "] resStatus=[";
  for(size_t i = 0; i < ResistanceStatus.size(); ++i)
  {
   if(i) oss << ',';
   oss << ResistanceStatus[i];
  }
  oss << "] atRMin=[";
  {
   for(size_t i = 0; i < TipSynapseResistance.size(); ++i)
   {
    if(i) oss << ',';
    oss << ((TipSynapseResistance[i] <= GetResistanceMinForInput(static_cast<int>(i)) * (1.0 + 1e-6)) ? 1 : 0);
   }
  }
  oss << "] adjGain=[";
  for(size_t i = 0; i < EffectiveResistanceGain.size(); ++i)
  {
   if(i) oss << ',';
   oss << EffectiveResistanceGain[i];
  }
  oss << "] noImpR=[";
  for(size_t i = 0; i < NoImproveResistanceCount.size(); ++i)
  {
   if(i) oss << ',';
   oss << NoImproveResistanceCount[i];
  }
  oss << "] len=[";
  for(size_t i = 0; i < DendriteLength.size(); ++i)
  {
   if(i) oss << ',';
   oss << DendriteLength[i];
  }
  oss << "] dsyn=[";
  for(size_t i = 0; i < Dissynchronization.size(); ++i)
  {
   if(i) oss << ',';
   oss << Dissynchronization[i];
  }
  oss << "] lastAbsDt=[";
  for(size_t i = 0; i < DendLastAbsDt.size(); ++i)
  {
   if(i) oss << ',';
   oss << DendLastAbsDt[i];
  }
  oss << "] peakValid=[";
  for(size_t i = 0; i < SomaPeakValid.size(); ++i)
  {
   if(i) oss << ',';
   oss << (SomaPeakValid[i] ? 1 : 0);
  }
  oss << "]";
  if(Neuron && !DendriteLength.empty())
  {
   oss << " d0amp=[";
   for(int seg = 1; seg <= DendriteLength[0]; ++seg)
   {
    UEPtr<NPulseMembrane> dmem = Neuron->GetComponentL<NPulseMembrane>(
     MakeLearnerDendriteName(1, seg), true);
    if(seg > 1) oss << ',';
    oss << (dmem ? dmem->SumPotential(0, 0) : -1.0);
   }
   oss << "]";
  }
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
 }
 
 if(AllDendritesSynced() && IterLTZTrackingActive
  && IterMaxLTZPotential > IterMinLTZPotential + 1e-9)
 {
  LastSyncedMinLTZ = IterMinLTZPotential;
  LastSyncedMaxLTZ = IterMaxLTZPotential;
 }
 
  // Detect the R ceiling from the just-measured peak before applying a new R
  // step. Otherwise a step that reaches Rmax could be mistaken for a measured
  // response at Rmax in this same iteration.
  CheckResistanceLimitFailure();

  // Apply length then synapses in one inter-burst gap (tip after Build/relink).
  const std::vector<int> audit_lengths_before = DendriteLength.GetData();
  const std::vector<double> resync_tips_before = TipSynapseResistance.GetData();
  const std::vector<int> resync_synapses_before = NumSynapse.GetData();
  if(TrainingPhase != kPhaseDone && TrainingPhase != kPhaseFailed
     && IsNeedToTrain && CanChangeDendLength)
   ApplyPendingDendriteLengthChanges();
  if(TrainingPhase != kPhaseDone && TrainingPhase != kPhaseFailed && IsNeedToTrain)
 {
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   if(IsParametricNormalization())
    ApplySynapseResistanceChange(i);
   else
    ChangeSynapseNumber(i);
  }
 }
 // ResyncAfterNormalization (default 0 = old): a TipR / N edit changes arrival
 // times, so the sync measured in this burst is stale. Force re-measurement in
 // the next burst before EndOfLearning may declare Done.
 if(ResyncAfterNormalization.GetData() > 0
    && (resync_tips_before != TipSynapseResistance.GetData()
        || resync_synapses_before != NumSynapse.GetData()))
 {
  const int n_rs = NumInputDendrite.GetData();
  const double sentinel = IterationGap.GetData() + 0.001;
  for(int i = 0; i < n_rs - 1; ++i)
  {
   if(i < int(DendLastAbsDt.size()))
    DendLastAbsDt[static_cast<size_t>(i)] = sentinel;
   if(ResyncAfterNormalization.GetData() >= 2 && i < int(DendBestEffortSynced.size()))
    DendBestEffortSynced[static_cast<size_t>(i)] = false;
  }
  ResyncAfterNormalizationCount = ResyncAfterNormalizationCount.GetData() + 1;
  if(RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ResyncAfterNormalization: event " << ResyncAfterNormalizationCount.GetData()
       << " iter=" << CountIteration << " mode=" << ResyncAfterNormalization.GetData();
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronTimeLearner", oss.str());
  }
 }
 
 // SyncCapacitanceTrim (default 0 = old): fine-tune C_k of synced inputs.
 if(SyncCapacitanceTrim.GetData() > 0)
  TrimSyncCapacitances(audit_lengths_before,
   resync_tips_before != TipSynapseResistance.GetData()
   || resync_synapses_before != NumSynapse.GetData());

 // Snapshot this burst for next iteration's Prev* comparison (before CountIteration++).
 CommitPrevPeakSnapshot();
 
 PrevFirstImpulseTime = FirstImpulseTime;
 HasPrevIteration = true;
 IterationActive = false;
 ActiveMeasureSoma = -1;
 WaitingPeakAfterLastPulse = false;
 IsFirstBeat = true;

  UpdateNormTraces();
 AppendTrainingIterationAudit(audit_lengths_before);
 CountIteration++;
 
 if(!CalculateMode)
  EndOfLearning();
}


// --------------------------
// Training / calculate
// --------------------------

/// One training step: detect pulses, measure, sync/norm
bool NNeuronTimeLearner::Training(void)
{
 if(TrainingPhase == kPhaseFailed)
  return true;
 if(!CalculateMode && (CountIteration > 0) && TrainingPhase == kPhaseDone)
  return true;

 if(TrainingPhase.GetData() == kPhasePostTune && PostTuneFreeRunActive)
 {
  UpdatePostTuneFreeRunPeak();
  return true;
 }
 
 if(!Neuron || !Dataset)
  return true;
 
 const double now = Environment->GetTime().GetDoubleTime();
 const int new_pulses = DetectNewImpulseCount();
 
 if(!IterationActive)
 {
  bool can_start = !HasPrevIteration;
  if(HasPrevIteration)
   can_start = (now - PrevFirstImpulseTime) >= EffectiveIterationGapSec();
  
  if(new_pulses > 0 && can_start)
  {
   BeginTrainingIteration(now);
   MeasureMaxPotentialAndTime();
   UpdateIterLTZPotential();
  }
  return true;
 }
 
 // Track how far the burst schedule has progressed (for debug / LastPulseTime).
 {
  int active = NumInputDendrite - 1;
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   const double t0 = FirstImpulseTime + ExpectedPulseRelTimes[i];
   if(now + 1e-12 < t0)
   {
    active = (i > 0) ? (i - 1) : 0;
    break;
   }
   active = i;
  }
  PulseIndexInIter = active;
  ActiveMeasureSoma = active;
  if(active >= NumInputDendrite - 1)
  {
   WaitingPeakAfterLastPulse = true;
   LastPulseTime = FirstImpulseTime + ExpectedPulseRelTimes[NumInputDendrite - 1];
  }
 }
 // R05: accumulate soma/LTZ live peak over the iteration window for PostTune probes.
 if(TrainingPhase.GetData() == kPhasePostTune && !PostTuneFreeRunActive)
 {
  const double amp = ReadPostTuneLiveMetric();
  if(std::isfinite(amp) && amp > PostTuneLiveSomaMax)
   PostTuneLiveSomaMax = amp;
 }
 
 MeasureMaxPotentialAndTime();
 UpdateIterLTZPotential();
 
 const double last_pulse = FirstImpulseTime
  + ((NumInputDendrite > 0 && !ExpectedPulseRelTimes.empty())
     ? ExpectedPulseRelTimes[NumInputDendrite - 1] : 0.0);
 bool all_locked = !PeakLocked.empty();
 for(size_t i = 0; i < PeakLocked.size(); ++i)
 {
  if(!PeakLocked[i])
  {
   all_locked = false;
   break;
  }
 }
 
 // Wait until every soma locked its first post-pulse max, or effective gap.
 // Do not cut shortly after the last ISI — long dendrites need more settle time.
 bool finished = false;
 const double settle = SettleMarginSec();
 if(all_locked && now >= last_pulse + std::max(0.01, settle * 0.25))
  finished = true;
 if((now - FirstImpulseTime) >= EffectiveIterationGapSec())
  finished = true;
 
 if(finished)
  FinishTrainingIteration();
 
 return true;
}


/// Main calculate tick for the learner
bool NNeuronTimeLearner::ACalculate(void)
{
 if(NativeLiveFinalization && NativeLiveFinalization->CancelledBeforeEntry())
 {
  if(auto current=GetComponentL<NPulseNeuron>("Neuron",true))Output=current->Output;
  return true;
 }
 if(NativeRecognition)
 {
  if(!NativeEditFailure.empty())return true;
  try
  {
   TimeLearner::CheckNativeRecognitionHold(*this,*NativeRecognition);
   NativeRecognition->trials.AfterChildren(NativeProbeModelBindings(),Environment->GetTime().GetDoubleTime());
   if(auto current=GetComponentL<NPulseNeuron>("Neuron",true))Output=current->Output;
  }
  catch(const std::exception& error){NativeEditFailure=error.what();NativeRecognition->trials.Cancel(error.what());}
  return true;
 }
 if(!NativeEditFailure.empty())
 {
  if(NativeTrainingOwned)
  {
   TrainingPhase.SetDataDirect(kPhaseFailed);
   if(CalculateMode.GetData()==0)IsNeedToTrain.SetDataDirect(false);
  }
  return true;
 }
 try
 {
  if(NativeTrainingOwned)
  {
   const auto lifetime=ObserveLifecycle();
   NativeProbeControl.AfterChildren(NativeProbeModelBindings(),Environment->GetTime().GetDoubleTime());
   if(!lifetime.IsCurrent())return true;
   NativeTrainingControl.AfterTick(TimeLearner::BindNativeTraining(*this,NativeProbeControl,NativeTrainingEditDepth),
       Environment->GetTime().GetDoubleTime(),TimeLearner::NativeTrainingWallTime());
   if(!lifetime.IsCurrent())return true;
   if(NativeTrainingControl.State()==TimeLearner::NativeTrainingState::Finished)
   {
    if(NativeLiveFinalization)
     NativeLiveFinalization->TrainingFinished(*this,Environment->GetTime().GetDoubleTime());
    TrainingPhase.SetDataDirect(NativeTrainingControl.Outcome()==TimeLearner::TrainingStatus::Exact?kPhaseDone:kPhaseFailed);
    if(CalculateMode.GetData()==0 && (!NativeLiveFinalization || !NativeLiveFinalization->Pending()))
    {
     if(!NativeLiveFinalization || (!IsNeedToTrain.IsConnected() && !IsNeedToTrain.UsesExternalDataSource()))
      IsNeedToTrain.SetDataDirect(false);
    }
   }
   if(auto current=GetComponentL<NPulseNeuron>("Neuron",true))Output=current->Output;
   return true;
  }
  if(NativeProbeControl.OwnsControl())
  {
   NativeProbeControl.AfterChildren(NativeProbeModelBindings(),Environment->GetTime().GetDoubleTime());
   if(auto current=GetComponentL<NPulseNeuron>("Neuron",true))Output=current->Output;
   return true;
  }
  {
   static bool s_acal_logged = false;
   if(!s_acal_logged)
   {
    s_acal_logged = true;
    std::string path;
    if(Environment)
     path = Environment->GetCurrentDataDir();
    if(path.empty())
     path = "/tmp/";
    if(path.back() != '/' && path.back() != '\\')
     path.push_back('/');
    path += "posttune_mid_dbg.txt";
    std::ofstream dbg(path.c_str(), std::ios::app);
    if(dbg)
     dbg << "ACalculate: enter Neuron=" << (Neuron ? 1 : 0)
         << " Need=" << (IsNeedToTrain.GetData() ? 1 : 0)
         << " FixedLTZ=" << FixedLTZThreshold.GetData()
         << " EnvDir=" << (Environment ? Environment->GetCurrentDataDir() : "")
         << "\n";
   }
  }
  if(!Neuron)
   return true;
  // SyncCapacitanceTrim: re-apply per-dendrite C_k after Build / relink / load
  // (class defaults are re-applied to rebuilt membranes).
  if(CapApplyPending && SyncCapacitanceTrim.GetData() > 0)
   ApplyDendriteCapacitances();
  if(TrainingPhase.GetData() == kPhaseFailed)
  {
   Output = Neuron->Output;
   return true;
  }
  
  DendriteNeuronAmplitude(0, 0) = 0;
  for(int i = 0; i < NumInputDendrite; i++)
  {
   // Proximal tip is segment 1; fall back to distal tip by DendriteLength
   // when Model was loaded without StructureBuildMode rebuild.
   UEPtr<NPulseMembrane> dendrite =
    Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(i + 1, 1), true);
   if(!dendrite && i < int(DendriteLength.size()) && DendriteLength[i] > 1)
    dendrite = Neuron->GetComponentL<NPulseMembrane>(
     MakeLearnerDendriteName(i + 1, DendriteLength[i]), true);
   if(!dendrite)
   {
    static bool s_dend_logged = false;
    if(!s_dend_logged)
    {
     s_dend_logged = true;
     std::string path;
     if(Environment)
      path = Environment->GetCurrentDataDir();
     if(!path.empty())
     {
      if(path.back() != '/' && path.back() != '\\')
       path.push_back('/');
      path += "posttune_mid_dbg.txt";
      std::ofstream dbg(path.c_str(), std::ios::app);
      if(dbg)
       dbg << "ACalculate: dendrite null i=" << i
           << " name=" << MakeLearnerDendriteName(i + 1, 1) << "\n";
     }
    }
    return true;
   }
   
   DendriteNeuronAmplitude(i + 1, 0) = dendrite->SumPotential(0, 0);
   DendriteNeuronAmplitude(0, 0) += dendrite->SumPotential(0, 0);
  }
  
  SomaNeuronAmplitude(0, 0) = 0;
  for(int i = 0; i < NumInputDendrite; i++)
  {
   UEPtr<NPulseMembrane> soma =
    Neuron->GetComponentL<NPulseMembrane>(MakeLearnerSomaName(i + 1), true);
   if(!soma)
    return true;
   
   SomaNeuronAmplitude(i + 1, 0) = soma->SumPotential(0, 0);
   SomaNeuronAmplitude(0, 0) += soma->SumPotential(0, 0);
  }

  if(PostTuneFreeRunActive)
   UpdatePostTuneFreeRunPeak();
  else if(!IsNeedToTrain.GetData())
  {
   // One-shot breadcrumb: prove ACalculate reaches mid gate.
   static bool s_mid_tick_logged = false;
   if(!s_mid_tick_logged && FixedLTZThreshold.GetData() >= 0.9)
   {
    s_mid_tick_logged = true;
    std::string path;
    if(Environment)
     path = Environment->GetCurrentDataDir();
    if(!path.empty())
    {
     if(path.back() != '/' && path.back() != '\\')
      path.push_back('/');
     path += "posttune_mid_dbg.txt";
     std::ofstream dbg(path.c_str(), std::ios::app);
     if(dbg)
      dbg << "ACalculate: calling MaybeStart FixedLTZ="
          << FixedLTZThreshold.GetData() << "\n";
    }
   }
   MaybeStartInferenceMidProbes();
  }
  
  // Only evaluate Done between bursts: BeginTrainingIteration zeros MaxIterSomaAmp,
  // which would falsely trip the dead-tip escape in AllSynapsesNormalized mid-burst.
  if(TrainingPhase == kPhasePostTune && !PostTrainTuneComplete.GetData()
   && !IsNeedToTrain.GetData())
   IsNeedToTrain.SetDataDirect(true);

  if(!CalculateMode && (CountIteration > 0) && !IterationActive
     && TrainingPhase != kPhaseDone)
  {
   if(EndOfLearning() && TrainingPhase == kPhaseDone)
    return true;
  }
  
  if(ExperimentMode)
   Experiment();
  
  if(IsNeedToTrain)
   Training();
  
  if(Neuron)
   Output = Neuron->Output;
  
  return true;
 }
 catch(const UException &ex)
 {
  try
  {
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "NNeuronTimeLearner::ACalculate: UException number=" << ex.GetNumber()
        << ", type=" << ex.GetType()
        << ", file=" << ex.GetExFileName()
        << ", line=" << ex.GetExLineNumber()
        << ", what=" << ex.what();
    RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronTimeLearner", oss.str(), ex.GetNumber());
   }
  }
  catch(...)
  {
  }
  throw;
 }
 catch(const std::exception &ex)
 {
  try
  {
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "NNeuronTimeLearner::ACalculate: std::exception what=" << ex.what();
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, oss.str());
   }
  }
  catch(...)
  {
  }
  throw;
 }
 catch(...)
 {
  try
  {
   if(RDK::GetLogger())
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronTimeLearner::ACalculate: unknown exception");
  }
  catch(...)
  {
  }
  throw;
 }
}

}

#endif
