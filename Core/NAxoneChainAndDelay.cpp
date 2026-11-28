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

#ifndef NAXONE_CHAIN_AND_DELAY_CPP
#define NAXONE_CHAIN_AND_DELAY_CPP

#include "NAxoneChainAndDelay.h"
#include <sstream>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace NMSDK {

NAxoneChainAndDelay::NAxoneChainAndDelay(void)
 : NumNodes("NumNodes",this,&NAxoneChainAndDelay::SetNumNodes),
   InternodeDelayTime("InternodeDelayTime",this,&NAxoneChainAndDelay::SetInternodeDelayTime),
   MembraneClassName("MembraneClassName",this,&NAxoneChainAndDelay::SetMembraneClassName),
   LTZoneClassName("LTZoneClassName",this,&NAxoneChainAndDelay::SetLTZoneClassName),
   PosGeneratorClassName("PosGeneratorClassName",this,&NAxoneChainAndDelay::SetPosGeneratorClassName)
{
}

NAxoneChainAndDelay::~NAxoneChainAndDelay(void)
{
}

std::string NAxoneChainAndDelay::SegmentName(int index_1based) const
{
 std::ostringstream os;
 os << "Segment" << index_1based;
 return os.str();
}

std::string NAxoneChainAndDelay::DelayName(int index_1based) const
{
 std::ostringstream os;
 os << "Delay" << index_1based;
 return os.str();
}

void NAxoneChainAndDelay::PropagateSegmentParams(UEPtr<NAxoneSegment> seg)
{
 if(!seg)
  return;
 seg->MembraneClassName = MembraneClassName.GetData();
 seg->LTZoneClassName = LTZoneClassName.GetData();
 seg->PosGeneratorClassName = PosGeneratorClassName.GetData();
}

bool NAxoneChainAndDelay::SetNumNodes(const int &value)
{
 if(value < 1)
  return false;
 Ready=false;
 return true;
}

bool NAxoneChainAndDelay::SetInternodeDelayTime(const double &value)
{
 if(!std::isfinite(value) || value <= 0.0 ||
    !std::isfinite(value * GetTimeStep()) ||
    value * GetTimeStep() > std::numeric_limits<int>::max())
  return false;
 const int n = NumNodes.GetData();
 // Preflight every existing buffer before changing any child.
 for(int i=1;i<n;++i)
 {
  auto delay = dynamic_pointer_cast<NAxoneDelay>(GetComponent(DelayName(i), true));
  if(delay && (!std::isfinite(value * delay->GetTimeStep()) ||
               value * delay->GetTimeStep() > std::numeric_limits<int>::max()))
   return false;
 }
 Ready=false;
 for(int i=1;i<n;++i)
 {
  UEPtr<NAxoneDelay> d =
   dynamic_pointer_cast<NAxoneDelay>(GetComponent(DelayName(i), true));
  if(d)
   d->DelayTime = value;
 }
 return true;
}

bool NAxoneChainAndDelay::SetMembraneClassName(const std::string &value)
{
 if(value.empty())
  return false;
 Ready=false;
 const int n = NumNodes.GetData();
 for(int i=1;i<=n;++i)
 {
  UEPtr<NAxoneSegment> seg =
   dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(i), true));
  if(seg)
   seg->MembraneClassName = value;
 }
 return true;
}

bool NAxoneChainAndDelay::SetLTZoneClassName(const std::string &value)
{
 if(value.empty())
  return false;
 Ready=false;
 const int n = NumNodes.GetData();
 for(int i=1;i<=n;++i)
 {
  UEPtr<NAxoneSegment> seg =
   dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(i), true));
  if(seg)
   seg->LTZoneClassName = value;
 }
 return true;
}

bool NAxoneChainAndDelay::SetPosGeneratorClassName(const std::string &value)
{
 if(value.empty())
  return false;
 Ready=false;
 const int n = NumNodes.GetData();
 for(int i=1;i<=n;++i)
 {
  UEPtr<NAxoneSegment> seg =
   dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(i), true));
  if(seg)
   seg->PosGeneratorClassName = value;
 }
 return true;
}

NAxoneChainAndDelay* NAxoneChainAndDelay::New(void)
{
 return new NAxoneChainAndDelay;
}

bool NAxoneChainAndDelay::CheckComponentType(UEPtr<UContainer> comp) const
{
 if(dynamic_pointer_cast<NAxoneSegment>(comp))
  return true;
 if(dynamic_pointer_cast<NAxoneDelay>(comp))
  return true;
 return false;
}

bool NAxoneChainAndDelay::ADefault(void)
{
 NumNodes=1;
 InternodeDelayTime=0.001;
 MembraneClassName="NPMembraneBio";
 LTZoneClassName="NPulseLTZoneThreshold";
 PosGeneratorClassName="NPNeuronPosCGenerator";
 return NAxoneCommon::ADefault();
}

bool NAxoneChainAndDelay::ABuild(void)
{
 if(!BuildStructure())
  throw std::runtime_error("NAxoneChainAndDelay: invalid node/internode structure");
 return true;
}

bool NAxoneChainAndDelay::Build(void)
{
 ApplyDiagramLayout();
 return UContainer::Build();
}

void NAxoneChainAndDelay::ApplyDiagramLayout(void)
{
 const int n = NumNodes.GetData();
 if(n < 1)
  return;
 const double seg_w = 16.0;
 const double del_w = 4.0;
 const double gap = 2.0;
 const double period = seg_w + gap + del_w + gap;
 for(int i=1;i<=n;++i)
 {
  UEPtr<NAxoneSegment> seg =
   dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(i), true));
  if(seg)
  {
   seg->SetCoord(MVector<double,3>((i - 1) * period, 0.0, 0.0));
   seg->ApplyDiagramLayout();
  }
  if(i < n)
  {
   UEPtr<NAxoneDelay> d =
    dynamic_pointer_cast<NAxoneDelay>(GetComponent(DelayName(i), true));
   if(d)
    d->SetCoord(MVector<double,3>((i - 1) * period + seg_w + gap, 4.5, 0.0));
  }
 }
}

bool NAxoneChainAndDelay::BuildStructure(void)
{
 bool res=true;
 const int n = NumNodes.GetData();
 if(n < 1)
  return false;

 for(int i=1;i<=n;++i)
 {
  const std::string seg_name = SegmentName(i);
  auto seg = dynamic_pointer_cast<NAxoneSegment>(GetComponent(seg_name, true));
  const bool existingSegment = bool(seg);
  if(!seg)
   seg = AddMissingComponent<NAxoneSegment>(seg_name, "NAxoneSegment");
  if(!seg)
  {
   LogMessage(RDK_EX_WARNING,
    std::string("NAxoneChainAndDelay::BuildStructure failed to create ")+seg_name);
   return false;
  }
  if(!existingSegment)
   PropagateSegmentParams(seg);
  // UContainer::Build walks existing children before ABuild; segments
  // created here must Build() explicitly (same pattern as Soma in NAxoneSegment).
  const auto segmentFailure = seg->OperationFailureSequence();
  seg->Build();
  if(IsInit() && !seg->IsInit())
   seg->Init();
  if(!seg->IsReady() || (IsInit() && !seg->IsInit()) ||
     seg->HasOperationFailureSince(segmentFailure))
  {
   LogMessage(RDK_EX_WARNING,
    std::string("NAxoneChainAndDelay::BuildStructure: ")+seg_name+
    std::string("->Build failed"));
   return false;
  }

  if(i < n)
  {
   const std::string d_name = DelayName(i);
   auto d = dynamic_pointer_cast<NAxoneDelay>(GetComponent(d_name, true));
   const bool existingDelay = bool(d);
   if(!d)
    d = AddMissingComponent<NAxoneDelay>(d_name, "NAxoneDelay");
   if(!d)
   {
    LogMessage(RDK_EX_WARNING,
     std::string("NAxoneChainAndDelay::BuildStructure failed to create ")+d_name);
    return false;
   }
   // Preserve heterogeneous learned internodes. An explicit assignment to
   // InternodeDelayTime still deliberately updates all existing internodes.
   if(!existingDelay)
    d->DelayTime = InternodeDelayTime.GetData();
   const auto delayFailure = d->OperationFailureSequence();
   d->Build();
   if(IsInit() && !d->IsInit())
    d->Init();
   if(!d->IsReady() || (IsInit() && !d->IsInit()) ||
      d->HasOperationFailureSince(delayFailure))
   {
    LogMessage(RDK_EX_WARNING,
     std::string("NAxoneChainAndDelay::BuildStructure: ")+d_name+
     std::string("->Build failed"));
    return false;
   }
  }
 }

 ApplyDiagramLayout();

 for(int i=n+1;;++i)
 {
  if(!GetComponent(SegmentName(i), true))
   break;
  DelComponent(SegmentName(i));
 }
 for(int i=n;;++i)
 {
  if(!GetComponent(DelayName(i), true))
   break;
  DelComponent(DelayName(i));
 }

 for(int i=1;i<n;++i)
 {
  UEPtr<NAxoneSegment> seg_a =
   dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(i), true));
  UEPtr<NAxoneDelay> d =
   dynamic_pointer_cast<NAxoneDelay>(GetComponent(DelayName(i), true));
  UEPtr<NAxoneSegment> seg_b =
   dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(i+1), true));
  if(!seg_a || !d || !seg_b)
   return false;
  res &= CreateLink(seg_a->GetLongName(this), "Output",
                    d->GetLongName(this), "Input");
  res &= CreateLink(d->GetLongName(this), "Output",
                    seg_b->GetLongName(this), "Input");
 }
 return res;
}

bool NAxoneChainAndDelay::AReset(void)
{
 ApplyDiagramLayout();
 return NAxoneCommon::AReset();
}

bool NAxoneChainAndDelay::Calculate(void)
{
 UEPtr<NAxoneSegment> first =
  dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(1), true));
 if(first)
  *first->Input = *Input;
 return NAxoneCommon::Calculate();
}

bool NAxoneChainAndDelay::ACalculate(void)
{
 const int n = NumNodes.GetData();
 UEPtr<NAxoneSegment> last =
  dynamic_pointer_cast<NAxoneSegment>(GetComponent(SegmentName(n), true));
 if(last)
  *Output = *last->Output;
 else
  Output.ToZero();
 return true;
}

}
#endif
