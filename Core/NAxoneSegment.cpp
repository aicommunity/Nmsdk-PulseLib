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

#ifndef NAXONE_SEGMENT_CPP
#define NAXONE_SEGMENT_CPP

#include "NAxoneSegment.h"
#include <stdexcept>

namespace NMSDK {

namespace {
// Minimal segment (Inertial→Soma, no synapses): first-step LTZ potential ~0.025.
// StructTrain neuron default 0.0115 is too low here and syncs with the generator.
const double kAxoneSegmentLTZThreshold = 0.03;
}

NAxoneSegment::NAxoneSegment(void)
 : MembraneClassName("MembraneClassName",this,&NAxoneSegment::SetMembraneClassName),
   LTZoneClassName("LTZoneClassName",this,&NAxoneSegment::SetLTZoneClassName),
   PosGeneratorClassName("PosGeneratorClassName",this,&NAxoneSegment::SetPosGeneratorClassName)
{
 Inertial=0;
 Soma=0;
 LTZone=0;
 PosGenerator=0;
}

NAxoneSegment::~NAxoneSegment(void)
{
}

bool NAxoneSegment::SetMembraneClassName(const std::string &value)
{
 if(value.empty())
  return false;
 Ready=false;
 return true;
}

bool NAxoneSegment::SetLTZoneClassName(const std::string &value)
{
 if(value.empty())
  return false;
 Ready=false;
 return true;
}

bool NAxoneSegment::SetPosGeneratorClassName(const std::string &value)
{
 if(value.empty())
  return false;
 Ready=false;
 return true;
}

NAxoneSegment* NAxoneSegment::New(void)
{
 return new NAxoneSegment;
}

bool NAxoneSegment::CheckComponentType(UEPtr<UContainer> comp) const
{
 if(!comp)
  return false;
 if(dynamic_pointer_cast<NAperiodicLink>(comp))
  return true;
 if(dynamic_pointer_cast<NPulseMembrane>(comp))
  return true;
 if(dynamic_pointer_cast<NLTZone>(comp))
  return true;
 if(dynamic_pointer_cast<NConstGenerator>(comp))
  return true;
 return false;
}

bool NAxoneSegment::ADefault(void)
{
 MembraneClassName="NPMembraneBio";
 LTZoneClassName="NPulseLTZoneThreshold";
 PosGeneratorClassName="NPNeuronPosCGenerator";
 Inertial=0;
 Soma=0;
 LTZone=0;
 PosGenerator=0;
 // UContainer::Default resets children before ADefault. This is an explicit
 // factory reset, unlike Build, Reset, layout or loading an existing graph.
 auto zone = dynamic_pointer_cast<NLTZone>(GetComponent("LTZone", true));
 if(zone)
 {
  zone->Threshold = kAxoneSegmentLTZThreshold;
  zone->ThresholdOff = 0.0;
 }
 return NAxoneCommon::ADefault();
}

bool NAxoneSegment::ABuild(void)
{
 if(!BuildStructure())
  throw std::runtime_error("NAxoneSegment: invalid regenerative structure");
 return true;
}

bool NAxoneSegment::Build(void)
{
 ApplyDiagramLayout();
 return UContainer::Build();
}

void NAxoneSegment::ApplyDiagramLayout(void)
{
 // Refresh aliases after native load/copy or child replacement.
 Inertial = dynamic_pointer_cast<NAperiodicLink>(GetComponent("Inertial", true));
 PosGenerator = dynamic_pointer_cast<NConstGenerator>(GetComponent("PosGenerator", true));
 Soma = dynamic_pointer_cast<NPulseMembrane>(GetComponent("Soma", true));
 LTZone = dynamic_pointer_cast<NLTZone>(GetComponent("LTZone", true));

 if(Inertial)
  Inertial->SetCoord(MVector<double,3>(2.0, 6.5, 0.0));
 if(PosGenerator)
  PosGenerator->SetCoord(MVector<double,3>(2.0, 2.0, 0.0));
 if(Soma)
  Soma->SetCoord(MVector<double,3>(8.0, 4.5, 0.0));
 if(LTZone)
 {
  LTZone->SetCoord(MVector<double,3>(14.0, 4.5, 0.0));
 }
}

bool NAxoneSegment::BuildStructure(void)
{
 bool res=true;

 std::string membr_class = MembraneClassName.GetData();
 if(membr_class.empty())
  membr_class="NPMembraneBio";

 std::string ltz_class = LTZoneClassName.GetData();
 if(ltz_class.empty())
  ltz_class="NPulseLTZoneThreshold";

 std::string pos_class = PosGeneratorClassName.GetData();
 if(pos_class.empty())
  pos_class="NPNeuronPosCGenerator";

 // Drop legacy InputBridge from older models
 if(GetComponent("InputBridge", true))
  DelComponent("InputBridge");

 Inertial = AddMissingComponent<NAperiodicLink>("Inertial", "NAperiodicLink");
 if(!Inertial)
 {
  LogMessage(RDK_EX_WARNING,
   "NAxoneSegment::BuildStructure failed to create Inertial (NAperiodicLink)");
  return false;
 }

 PosGenerator = AddMissingComponent<NConstGenerator>("PosGenerator", pos_class);
 if(!PosGenerator)
 {
  LogMessage(RDK_EX_WARNING,
   std::string("NAxoneSegment::BuildStructure failed to create PosGenerator: ")+pos_class);
  return false;
 }

 Soma = AddMissingComponent<NPulseMembrane>("Soma", membr_class);
 if(!Soma)
 {
  LogMessage(RDK_EX_WARNING,
   std::string("NAxoneSegment::BuildStructure failed to create Soma: ")+membr_class);
  return false;
 }
 const auto somaFailure = Soma->OperationFailureSequence();
 Soma->Build();
 if(!Soma->IsReady() || Soma->HasOperationFailureSince(somaFailure))
 {
  LogMessage(RDK_EX_WARNING, "NAxoneSegment::BuildStructure: Soma->Build failed");
  return false;
 }

 auto previousZone = dynamic_pointer_cast<NLTZone>(GetComponent("LTZone", true));
 const bool existingZone = previousZone && previousZone->GetCompClassName() == ltz_class;
 LTZone = AddMissingComponent<NLTZone>("LTZone", ltz_class);
 if(!LTZone)
 {
  LogMessage(RDK_EX_WARNING,
   std::string("NAxoneSegment::BuildStructure failed to create LTZone: ")+ltz_class);
  return false;
 }

 // The stock threshold image is shared with neurons. Set the axon factory
 // threshold once, without rewriting loaded nodes or custom class images.
 if(!existingZone && ltz_class == "NPulseLTZoneThreshold")
 {
  LTZone->Threshold = kAxoneSegmentLTZThreshold;
  LTZone->ThresholdOff = 0.0;
 }
 ApplyDiagramLayout();

 NPulseChannelCommon *exc = Soma->GetPosChannel(0);
 NPulseChannelCommon *inh = Soma->GetNegChannel(0);
 if(!exc || !inh)
 {
  LogMessage(RDK_EX_WARNING,
   "NAxoneSegment::BuildStructure: Soma missing ExcChannel/InhChannel");
  return false;
 }

 // Instead of NegGenerator(-1): Inertial.Output (y+Bias) → ExcChannel
 res &= CreateLink(Inertial->GetLongName(this), "Output",
                   exc->GetLongName(this), "ChannelInputs");
 // PosGenerator(+1) → InhChannel (as in NPulseNeuron)
 res &= CreateLink(PosGenerator->GetLongName(this), "Output",
                   inh->GetLongName(this), "ChannelInputs");
 // Channels → LTZone
 res &= CreateLink(exc->GetLongName(this), "Output",
                   LTZone->GetLongName(this), "Inputs");
 res &= CreateLink(inh->GetLongName(this), "Output",
                   LTZone->GetLongName(this), "Inputs");
 // Feedback LTZone → Soma
 res &= CreateLink(LTZone->GetLongName(this), "Output",
                   Soma->GetLongName(this), "InputFeedbackSignal");

 // Build may create children after the parent has already been initialized.
 // Init only the new/uninitialized children, after all links exist.
 if(res && IsInit())
  for(int i=0;i<GetNumComponents();++i)
  {
   auto child = GetComponentByIndex(i);
   const auto marker = child->OperationFailureSequence();
   if(!child->IsInit())
    child->Init();
   if(!child->IsReady() || !child->IsInit() || child->HasOperationFailureSince(marker))
    return false;
  }
 return res;
}

bool NAxoneSegment::AReset(void)
{
 ApplyDiagramLayout();
 return NAxoneCommon::AReset();
}

bool NAxoneSegment::Calculate(void)
{
 if(!Inertial)
  Inertial = dynamic_pointer_cast<NAperiodicLink>(GetComponent("Inertial", true));
 if(Inertial)
  *Inertial->Input = *Input;
 return NAxoneCommon::Calculate();
}

bool NAxoneSegment::ACalculate(void)
{
 if(!LTZone)
  LTZone = dynamic_pointer_cast<NLTZone>(GetComponent("LTZone", true));
 if(LTZone)
  *Output = *LTZone->Output;
 else
  Output.ToZero();
 return true;
}

}
#endif
