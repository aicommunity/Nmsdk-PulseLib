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

#ifndef NAXONE_DELAY_CPP
#define NAXONE_DELAY_CPP

#include <cmath>
#include <limits>
#include <stdexcept>
#include "NAxoneDelay.h"

namespace NMSDK {

namespace {
bool DelaySteps(double delay, double frequency, int& steps)
{
 if(!std::isfinite(delay) || delay <= 0.0 ||
    !std::isfinite(frequency) || frequency < 0.0)
  return false;
 const double requested = delay * frequency;
 if(!std::isfinite(requested) || requested > std::numeric_limits<int>::max())
  return false;
 steps = static_cast<int>(requested);
 return true;
}
}

NAxoneDelay::NAxoneDelay(void)
 : DelayTime("DelayTime",this,&NAxoneDelay::SetDelayTime)
{
 desired_buffer_length=0;
 buffer_frequency=0;
 buffer_delay=0.;
}

NAxoneDelay::~NAxoneDelay(void)
{
}

bool NAxoneDelay::SetDelayTime(const double &value)
{
 int steps = 0;
 if(!DelaySteps(value, TimeStep.GetData(), steps))
  return false;
 desired_buffer_length = steps;
 buffer_frequency = TimeStep.GetData();
 buffer_delay = value;
 buffer.clear();
 return true;
}

NAxoneDelay* NAxoneDelay::New(void)
{
 return new NAxoneDelay;
}

bool NAxoneDelay::CheckComponentType(UEPtr<UContainer> comp) const
{
 (void)comp;
 return false;
}

bool NAxoneDelay::ADefault(void)
{
 DelayTime = 0.001;
 if(!DelaySteps(DelayTime.GetData(), TimeStep.GetData(), desired_buffer_length))
  throw std::runtime_error("NAxoneDelay: invalid factory delay");
 buffer_frequency = TimeStep.GetData();
 buffer_delay = DelayTime.GetData();
 buffer.clear();
 return NAxoneCommon::ADefault();
}

void NAxoneDelay::SynchronizeBuffer(bool reset)
{
 const auto frequency = TimeStep.GetData();
 const double delay = DelayTime.GetData();
 if(!reset && frequency == buffer_frequency && delay == buffer_delay)
  return;
 int steps = 0;
 if(frequency <= 0 || !DelaySteps(delay, frequency, steps))
  throw std::runtime_error("NAxoneDelay: invalid delay/frequency or step overflow");
 // Buffered samples belong to their original clock grid. Never reinterpret
 // them at a changed frequency, even when floor(delay*frequency) is unchanged.
 buffer.clear();
 desired_buffer_length = steps;
 buffer_frequency = frequency;
 buffer_delay = delay;
}

bool NAxoneDelay::ABuild(void)
{
 SynchronizeBuffer(false);
 return true;
}

bool NAxoneDelay::AReset(void)
{
 SynchronizeBuffer(true);
 Output.ToZero();
 return NAxoneCommon::AReset();
}

bool NAxoneDelay::ACalculate(void)
{
 SynchronizeBuffer(false);
 // Pass-through only when no delay steps (do not use 0.001 threshold —
 // default DelayTime is 0.001 and must actually delay).
 if(desired_buffer_length==0 || DelayTime <= 0.0)
 {
  *Output=*Input;
  return true;
 }

 int s = int(buffer.size());
 if(s<desired_buffer_length)
 {
  buffer.push_front(Input);
  Output.ToZero();
 }
 else
 {
  std::list<MDMatrix<double> >::iterator lst = buffer.end();
  --lst;
  MDMatrix<double> m = *lst;
  Output = m;
  buffer.pop_back();
  buffer.push_front(Input);
 }
 return true;
}

}
#endif
