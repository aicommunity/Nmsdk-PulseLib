#ifndef NSYNAPSE_TRAINER_STDP_CPP
#define NSYNAPSE_TRAINER_STDP_CPP

#include "NSynapseTrainerStdp.h"

#if defined(NMSDK_STDP_TRACE_DIRECTORY) && !defined(NMSDK_PUBLIC_PROFILE)
#include <filesystem>
#include <fstream>
#endif

namespace NMSDK {

///Родительский класс STDP
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdp::NSynapseTrainerStdp(void)
: APlus("APlus",this,&NSynapseTrainerStdp::SetAPlus),
  AMinus("AMinus",this,&NSynapseTrainerStdp::SetAMinus),
  WMin("WMin",this,&NSynapseTrainerStdp::SetWMin),
  WMax("WMax",this,&NSynapseTrainerStdp::SetWMax),
  IsTrainEnable("IsTrainEnable",this),
  TPre("TPre",this),
  TPost("TPost",this),
  TPreOld("TPreOld",this),
  TPostOld("TPostOld",this),
  TDiff("TDiff",this),
  XYDiff("XYDiff",this),
  IsInputPulseActive("IsInputPulseActive",this),
  IsOutputPulseActive("IsOutputPulseActive",this)
{
}

NSynapseTrainerStdp::~NSynapseTrainerStdp(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdp* NSynapseTrainerStdp::New(void)
{
 return new NSynapseTrainerStdp;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
bool NSynapseTrainerStdp::SetAPlus(const double &value)
{
 return true;
}

bool NSynapseTrainerStdp::SetAMinus(const double &value)
{
 return true;
}

bool NSynapseTrainerStdp::SetWMin(const double &value)
{
 return true;
}

bool NSynapseTrainerStdp::SetWMax(const double &value)
{
 return true;
}
// --------------------------
// Файловая диагностика включается только для отдельной внутренней сборки.
bool NSynapseTrainerStdp::WriteIntoFile(double deltaT, double deltaW)
{
#if defined(NMSDK_STDP_TRACE_DIRECTORY) && !defined(NMSDK_PUBLIC_PROFILE)
 const std::filesystem::path folder(NMSDK_STDP_TRACE_DIRECTORY);
 if (!folder.is_absolute())
  return false;
 std::ofstream fileDeltaW(folder / "DeltaW.txt", std::ios::app);
 std::ofstream fileDeltaT(folder / "DeltaT.txt", std::ios::app);
 if (!fileDeltaW || !fileDeltaT)
  return false;
 fileDeltaW << deltaW << std::endl;
 fileDeltaT << deltaT << std::endl;
 return fileDeltaW.good() && fileDeltaT.good();
#else
 (void)deltaT;
 (void)deltaW;
 return false;
#endif
}

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdp::ADefault(void)
{
 WeightOutput.Assign(1,1,1.0);
 IsTrainEnable=true;
 TPre=0.0;
 TPost=0.0;
 TPreOld=0.0;
 TPostOld=0.0;
 TDiff=0.0;
 XYDiff=0.0;
 WMin=-2.0;
 WMax=2.0;
 return true;
}


bool NSynapseTrainerStdp::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdp::AReset(void)
{
 TPre=0.0;
 TPost=0.0;
 TPreOld=0.0;
 TPostOld=0.0;
 TDiff=0.0;
 XYDiff=0.0;
 WeightOutput(0,0) = WMin + (double)rand()/RAND_MAX*(WMax-WMin);
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdp::ACalculate(void)
{

 IsInputPulseActive = false;
 IsOutputPulseActive = false;

 if(!IsTrainEnable)
  return true;

 if(!PreSynInput.IsConnected() || PreSynInput->GetCols()<=0)
 {
  WeightOutput(0,0)=1;
  return true;
 }

 if(!PostSynInput.IsConnected() || PostSynInput->GetCols()<=0)
 {
  WeightOutput(0,0)=1;
  return true;
 }

 if((*PreSynInput)(0,0)>0 && Environment->GetTime().GetDoubleTime()>TPre+(1.0/TimeStep))
 {
  IsInputPulseActive=true;
  TPreOld=TPre;
  TPre=Environment->GetTime().GetDoubleTime();
 }

 if((*PostSynInput)(0,0)>0 && Environment->GetTime().GetDoubleTime()>TPre+(1.0/TimeStep))
 {
   IsOutputPulseActive=true;
   TPostOld=TPost;
   TPost=Environment->GetTime().GetDoubleTime();
 }
 return true;
}
// --------------------------

///STDP, зависящий от времени напрямую
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpTD::NSynapseTrainerStdpTD(void)
: TauX("TauX",this, &NSynapseTrainerStdpTD::SetTauX),
  TauY("TauY",this, &NSynapseTrainerStdpTD::SetTauY),
  TauMinus("TauMinus",this,&NSynapseTrainerStdpTD::SetTauMinus),
  TauPlus("TauPlus",this,&NSynapseTrainerStdpTD::SetTauPlus),
  XAvg("XAvg",this,&NSynapseTrainerStdpTD::SetXAvg),
  YAvg("YAvg",this,&NSynapseTrainerStdpTD::SetYAvg),
  WRange("WRange",this)
{
}

NSynapseTrainerStdpTD::~NSynapseTrainerStdpTD(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpTD* NSynapseTrainerStdpTD::New(void)
{
 return new NSynapseTrainerStdpTD;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
bool NSynapseTrainerStdpTD::SetTauX(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpTD::SetTauY(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpTD::SetTauMinus(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpTD::SetTauPlus(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpTD::SetXAvg(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpTD::SetYAvg(const double &value)
{
 return true;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpTD::ADefault(void)
{
 NSynapseTrainerStdp::ADefault();
 XAvg=0.0;
 YAvg=0.0;
 WRange=WMax-WMin;
 return true;
}


bool NSynapseTrainerStdpTD::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpTD::AReset(void)
{
 NSynapseTrainerStdp::AReset();
 XAvg=0.0;
 YAvg=0.0;
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpTD::ACalculate(void)
{
 NSynapseTrainerStdp::ACalculate();
 return true;
}
// --------------------------

///STDP, зависящий от веса напрямую
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpWD::NSynapseTrainerStdpWD(void)
{
}

NSynapseTrainerStdpWD::~NSynapseTrainerStdpWD(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpWD* NSynapseTrainerStdpWD::New(void)
{
 return new NSynapseTrainerStdpWD;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpWD::ADefault(void)
{
 NSynapseTrainerStdp::ADefault();
 return true;
}


bool NSynapseTrainerStdpWD::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpWD::AReset(void)
{
 NSynapseTrainerStdp::AReset();
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpWD::ACalculate(void)
{
 NSynapseTrainerStdp::ACalculate();
 return true;
}
// --------------------------

/// STDP - изначальный (не работает, по Лобову)
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpLobov::NSynapseTrainerStdpLobov(void)
: XModCoeff("XModCoeff",this, &NSynapseTrainerStdpLobov::SetXModCoeff),
  YModCoeff("YModCoeff",this, &NSynapseTrainerStdpLobov::SetYModCoeff),
  StartWeight("StartWeight",this,&NSynapseTrainerStdpLobov::SetStartWeight)
{
}

NSynapseTrainerStdpLobov::~NSynapseTrainerStdpLobov(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpLobov* NSynapseTrainerStdpLobov::New(void)
{
 return new NSynapseTrainerStdpLobov;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
bool NSynapseTrainerStdpLobov::SetXModCoeff(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpLobov::SetYModCoeff(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpLobov::SetStartWeight(const double &value)
{
 return true;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpLobov::ADefault(void)
{
 NSynapseTrainerStdpTD::ADefault();
 XModCoeff=1;
 YModCoeff=1;
 APlus=5;
 AMinus=1;
 TauX=1e-2;
 TauY=5e-3;
 return true;
}


bool NSynapseTrainerStdpLobov::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpLobov::AReset(void)
{
 NSynapseTrainerStdpTD::AReset();
 StartWeight = WeightOutput(0,0);
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpLobov::ACalculate(void)
{
 NSynapseTrainerStdpTD::ACalculate();

 double tauXVal = TauX.GetData();
 double tauYVal = TauY.GetData();
 double xModCoeffVal = XModCoeff.GetData();
 double yModCoeffVal = YModCoeff.GetData();
 double aPlusVal = APlus.GetData();
 double aMinusVal = AMinus.GetData();
 
 // Кэшируем текущие значения для оптимизации
 double xAvg = XAvg.GetData();
 double yAvg = YAvg.GetData();
 
 if(IsOutputPulseActive)
  xAvg = xAvg + (xModCoeffVal - xAvg)/(tauXVal*TimeStep);
 else
  xAvg = xAvg - xAvg/(tauXVal*TimeStep);
 XAvg = xAvg;

 if(IsInputPulseActive)
  yAvg = yAvg + (yModCoeffVal - yAvg)/(tauYVal*TimeStep);
 else
  yAvg = yAvg - yAvg/(tauYVal*TimeStep);
 YAvg = yAvg;

 double x_avg_res=(IsOutputPulseActive)?xAvg*aPlusVal:0;
 double y_avg_res=(IsInputPulseActive)?yAvg*aMinusVal:0;;

 const double xyDiff = XYDiff.GetData();
 XYDiff = xyDiff + (x_avg_res-y_avg_res)/TimeStep;

 double oldW=WeightOutput(0,0);

 WeightOutput(0,0)=(StartWeight-XYDiff.GetData());
 if (WeightOutput(0,0) < WMin) WeightOutput(0,0)=WMin;
 if (WeightOutput(0,0) > WMax) WeightOutput(0,0)=WMax;

 // Запись в файл
 if ((IsOutputPulseActive || IsInputPulseActive) && (WeightOutput(0,0)-oldW)!=0 && WeightOutput(0,0) != WMin && WeightOutput(0,0) !=WMax)
 {
  NSynapseTrainerStdp::WriteIntoFile(TPost-TPre, WeightOutput(0,0)-oldW);
 }

 return true;
}
// --------------------------

///STDP - классический, лобовая реализация
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpClassicDiscrete::NSynapseTrainerStdpClassicDiscrete(void)
: Mu("Mu",this)
{
}

NSynapseTrainerStdpClassicDiscrete::~NSynapseTrainerStdpClassicDiscrete(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpClassicDiscrete* NSynapseTrainerStdpClassicDiscrete::New(void)
{
 return new NSynapseTrainerStdpClassicDiscrete;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpClassicDiscrete::ADefault(void)
{
 NSynapseTrainerStdpTD::ADefault();
 Mu=10;
 APlus=5.0;
 AMinus=-5.0;
 TauPlus=0.01;
 TauMinus=0.02;
 return true;
}


bool NSynapseTrainerStdpClassicDiscrete::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpClassicDiscrete::AReset(void)
{
 NSynapseTrainerStdpTD::AReset();
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpClassicDiscrete::ACalculate(void)
{
 NSynapseTrainerStdpTD::ACalculate();

 if((IsOutputPulseActive || IsInputPulseActive) && TPre!=0 && TPost!=0)
 {
  TDiff=TPost-TPre;

  if(TDiff>0)
  {
    double aPlusVal = APlus.GetData();
    double tauPlusVal = TauPlus.GetData();
    XYDiff = aPlusVal*pow((1-((WeightOutput(0,0)-WMin)/WRange)),Mu)*exp(-TDiff/tauPlusVal);
  }
  if(TDiff<0)
  {
    double aMinusVal = AMinus.GetData();
    double tauMinusVal = TauMinus.GetData();
    XYDiff = aMinusVal*pow(((WeightOutput(0,0)-WMin)/WRange),Mu)*exp(TDiff/tauMinusVal);
  }

  double oldW=WeightOutput(0,0);

  WeightOutput(0,0)+=XYDiff.GetData();
  if (WeightOutput(0,0) < WMin) WeightOutput(0,0)=WMin;
  if (WeightOutput(0,0) > WMax) WeightOutput(0,0)=WMax;

  if ((WeightOutput(0,0)-oldW)!=0 && WeightOutput(0,0) != WMin && WeightOutput(0,0) !=WMax)
  {
   NSynapseTrainerStdp::WriteIntoFile(TPost-TPre, WeightOutput(0,0)-oldW);
  }
 }
 return true;
}
// --------------------------

///STDP - классический, интегрирование
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpClassicIntegrated::NSynapseTrainerStdpClassicIntegrated(void)
: MuPlus("MuPlus",this),
  MuMinus("MuMinus",this)
{
}

NSynapseTrainerStdpClassicIntegrated::~NSynapseTrainerStdpClassicIntegrated(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpClassicIntegrated* NSynapseTrainerStdpClassicIntegrated::New(void)
{
 return new NSynapseTrainerStdpClassicIntegrated;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpClassicIntegrated::ADefault(void)
{
 NSynapseTrainerStdpTD::ADefault();
 MuPlus=0.5;
 MuMinus=-4;
 TauX=1e-2;
 TauY=5e-3;
 APlus=5.0;
 AMinus=1.0;
 return true;
}


bool NSynapseTrainerStdpClassicIntegrated::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpClassicIntegrated::AReset(void)
{
 NSynapseTrainerStdpTD::AReset();
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpClassicIntegrated::ACalculate(void)
{
 NSynapseTrainerStdpTD::ACalculate();

 double tauXVal = TauX.GetData();
 double tauYVal = TauY.GetData();
 double aPlusVal = APlus.GetData();
 double aMinusVal = AMinus.GetData();
 
 // Кэшируем текущие значения для оптимизации
 double xAvg = XAvg.GetData();
 double yAvg = YAvg.GetData();
 
 if(IsInputPulseActive)
  xAvg = xAvg + 1;
 xAvg = xAvg - xAvg/(tauXVal*TimeStep);
 XAvg = xAvg;

 if(IsOutputPulseActive)
  yAvg = yAvg + 1;
 yAvg = yAvg - yAvg/(tauYVal*TimeStep);
 YAvg = yAvg;

 double oldW=WeightOutput(0,0);

 WeightOutput(0,0) += (aPlusVal*pow((1-((WeightOutput(0,0)-WMin)/WRange)),MuPlus)*xAvg*((IsOutputPulseActive)?1:0)-aMinusVal*pow((WeightOutput(0,0)-WMin+0.0001)/WRange,MuMinus)*yAvg*((IsInputPulseActive)?1:0))/TimeStep;
 if (WeightOutput(0,0) < WMin) WeightOutput(0,0)=WMin;
 if (WeightOutput(0,0) > WMax) WeightOutput(0,0)=WMax;

 if ((IsOutputPulseActive || IsInputPulseActive) && (WeightOutput(0,0)-oldW)!=0 && WeightOutput(0,0) != WMin && WeightOutput(0,0) !=WMax)
 {
  NSynapseTrainerStdp::WriteIntoFile(TPost-TPre, WeightOutput(0,0)-oldW);
 }
 return true;
}
// --------------------------

///STDP Triplet
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpTriplet::NSynapseTrainerStdpTriplet(void)
: APlus3("XModCoeff",this, &NSynapseTrainerStdpTriplet::SetAPlus3),
  AMinus3("YModCoeff",this, &NSynapseTrainerStdpTriplet::SetAMinus3)
{
}

NSynapseTrainerStdpTriplet::~NSynapseTrainerStdpTriplet(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpTriplet* NSynapseTrainerStdpTriplet::New(void)
{
 return new NSynapseTrainerStdpTriplet;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
bool NSynapseTrainerStdpTriplet::SetAPlus3(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpTriplet::SetAMinus3(const double &value)
{
 return true;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpTriplet::ADefault(void)
{
 NSynapseTrainerStdpTD::ADefault();
 APlus=0.01;
 AMinus=0.01;
 APlus3=0.01;
 AMinus3=0.01;
 TauPlus=0.01;
 TauMinus=0.01;
 TauX=0.01;
 TauY=0.01;
 return true;
}


bool NSynapseTrainerStdpTriplet::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpTriplet::AReset(void)
{
 NSynapseTrainerStdpTD::AReset();
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpTriplet::ACalculate(void)
{
 NSynapseTrainerStdpTD::ACalculate();

 if((IsInputPulseActive || IsOutputPulseActive) && TPreOld!=0 && TPostOld!=0)
 {
  double delta_t1=TPost-TPre;
  double delta_t2=TPost-TPostOld;
  double delta_t3=TPre-TPreOld;

  double oldW=WeightOutput(0,0);

  if(IsOutputPulseActive)
   WeightOutput(0,0)+=exp(-delta_t1/TauPlus)*(APlus+APlus3*exp(-delta_t2/TauY));
  if(IsInputPulseActive)
   WeightOutput(0,0)-=exp(delta_t1/TauMinus)*(AMinus+AMinus3*exp(-delta_t3/TauX));

  if (WeightOutput(0,0) < WMin) WeightOutput(0,0)=WMin;
  if (WeightOutput(0,0) > WMax) WeightOutput(0,0)=WMax;

  if ((WeightOutput(0,0)-oldW)!=0 && WeightOutput(0,0) != WMin && WeightOutput(0,0) !=WMax)
  {
   NSynapseTrainerStdp::WriteIntoFile(TPost-TPre, WeightOutput(0,0)-oldW);
  }
  }
  return true;
 }
// --------------------------

///STDP Mirror
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpMirror::NSynapseTrainerStdpMirror(void)
: APlus3("XModCoeff",this, &NSynapseTrainerStdpMirror::SetAPlus3),
  AMinus3("YModCoeff",this, &NSynapseTrainerStdpMirror::SetAMinus3),
  o1("o1",this),
  o2("o2",this),
  r1("r1",this),
  r2("r2",this)
{
}

NSynapseTrainerStdpMirror::~NSynapseTrainerStdpMirror(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpMirror* NSynapseTrainerStdpMirror::New(void)
{
 return new NSynapseTrainerStdpMirror;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
bool NSynapseTrainerStdpMirror::SetAPlus3(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpMirror::SetAMinus3(const double &value)
{
 return true;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpMirror::ADefault(void)
{
 NSynapseTrainerStdpTD::ADefault();
 o1=0;
 o2=0;
 r1=0;
 r2=0;
 APlus=0.046;
 AMinus=0.03;
 APlus3=0.091;
 AMinus3=0.075;
 TauPlus=0.0168;
 TauMinus=0.0337;
 TauX=0.575;
 TauY=0.047;
 return true;
}


bool NSynapseTrainerStdpMirror::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpMirror::AReset(void)
{
 NSynapseTrainerStdpTD::AReset();
 o1=0;
 o2=0;
 r1=0;
 r2=0;
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpMirror::ACalculate(void)
{
 NSynapseTrainerStdpTD::ACalculate();
 double tauMinusVal = TauMinus.GetData();
 double tauYVal = TauY.GetData();
 double tauPlusVal = TauPlus.GetData();
 double tauXVal = TauX.GetData();
 
 // Кэшируем текущие значения для оптимизации
 double o1Val = o1.GetData();
 double o2Val = o2.GetData();
 double r1Val = r1.GetData();
 double r2Val = r2.GetData();
 
 o1Val = o1Val - (1/(TimeStep*tauMinusVal))*o1Val;
 o2Val = o2Val - (1/(TimeStep*tauYVal))*o2Val;
 r1Val = r1Val - (1/(TimeStep*tauPlusVal))*r1Val;
 r2Val = r2Val - (1/(TimeStep*tauXVal))*r2Val;
 
 o1 = o1Val;
 o2 = o2Val;
 r1 = r1Val;
 r2 = r2Val;

 double oldW=WeightOutput(0,0);

 if(IsInputPulseActive)
 {
  WeightOutput(0,0)-=o1Val*(AMinus+AMinus3*r2Val);
  r1 = r1Val + 1;
  r2 = r2Val + 1;
 }
 if(IsOutputPulseActive)
 {
  WeightOutput(0,0)-=r1Val*(APlus+APlus3*o2Val);
  o1 = o1Val + 1;
  o2 = o2Val + 1;
 }
 if (WeightOutput(0,0) < WMin) WeightOutput(0,0)=WMin;
 if (WeightOutput(0,0) > WMax) WeightOutput(0,0)=WMax;

 if ((IsOutputPulseActive || IsInputPulseActive) && (WeightOutput(0,0)-oldW)!=0 && WeightOutput(0,0) != WMin && WeightOutput(0,0) !=WMax)
 {
  NSynapseTrainerStdp::WriteIntoFile(TPost-TPre, WeightOutput(0,0)-oldW);
 }

 return true;
}
// --------------------------

///Вероятностный STDP
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpProbabilistic::NSynapseTrainerStdpProbabilistic(void)
{
}

NSynapseTrainerStdpProbabilistic::~NSynapseTrainerStdpProbabilistic(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpProbabilistic* NSynapseTrainerStdpProbabilistic::New(void)
{
 return new NSynapseTrainerStdpProbabilistic;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpProbabilistic::ADefault(void)
{
 NSynapseTrainerStdpWD::ADefault();
 APlus=0.01;
 AMinus=0.01;
 return true;
}


bool NSynapseTrainerStdpProbabilistic::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpProbabilistic::AReset(void)
{
 NSynapseTrainerStdpWD::AReset();
 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpProbabilistic::ACalculate(void)
{
 NSynapseTrainerStdpWD::ACalculate();

 if((IsInputPulseActive || IsOutputPulseActive) && TPre>0 && TPost>0)
 {
  TDiff=TPost-TPre;

  if(abs(TDiff)>=0.1)
   return true;

  if(TDiff>0)
  {
   XYDiff = APlus*exp(-WeightOutput(0,0));
  }
  if(TDiff<0)
  {
   XYDiff = -AMinus;
  }

  double oldW=WeightOutput(0,0);

  WeightOutput(0,0)+=XYDiff.GetData();
  if (WeightOutput(0,0) < WMin) WeightOutput(0,0)=WMin;
  if (WeightOutput(0,0) > WMax) WeightOutput(0,0)=WMax;

  if ((WeightOutput(0,0)-oldW)!=0 && WeightOutput(0,0) != WMin && WeightOutput(0,0) !=WMax)
  {
   NSynapseTrainerStdp::WriteIntoFile(TPost-TPre, WeightOutput(0,0)-oldW);
  }
 }

 return true;
}
// --------------------------

///Стабильный STDP
// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSynapseTrainerStdpStable::NSynapseTrainerStdpStable(void)
: TauLTP("TauLTP",this, &NSynapseTrainerStdpStable::SetTauLTP),
  TauLTD("TauLTD",this, &NSynapseTrainerStdpStable::SetTauLTD)
{
}

NSynapseTrainerStdpStable::~NSynapseTrainerStdpStable(void)
{
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSynapseTrainerStdpStable* NSynapseTrainerStdpStable::New(void)
{
 return new NSynapseTrainerStdpStable;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
bool NSynapseTrainerStdpStable::SetTauLTP(const double &value)
{
 return true;
}

bool NSynapseTrainerStdpStable::SetTauLTD(const double &value)
{
 return true;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NSynapseTrainerStdpStable::ADefault(void)
{
 NSynapseTrainerStdpWD::ADefault();
 APlus=0.01;
 AMinus=0.01;
 TauLTP=0.02;
 TauLTD=0.0;
 return true;
}


bool NSynapseTrainerStdpStable::ABuild(void)
{
 return true;
}

// Сброс процесса счета.
bool NSynapseTrainerStdpStable::AReset(void)
{
 NSynapseTrainerStdpWD::AReset();

 return true;
}

// Выполняет расчет этого объекта
bool NSynapseTrainerStdpStable::ACalculate(void)
{
 NSynapseTrainerStdpWD::ACalculate();

 if((IsInputPulseActive || IsOutputPulseActive) && TPre>0 && TPost>0)
 {
  double oldW=WeightOutput(0,0);

  if(TPost-TPre<TauLTP && TPost-TPre > TauLTD)
   WeightOutput(0,0)+=APlus*exp(-WeightOutput(0,0));
  if(TPost-TPre>TauLTP || TPre-TPost < TauLTD)
   WeightOutput(0,0)-=AMinus*exp(WeightOutput(0,0));

  if (WeightOutput(0,0) < WMin) WeightOutput(0,0)=WMin;
  if (WeightOutput(0,0) > WMax) WeightOutput(0,0)=WMax;

  if ((WeightOutput(0,0)-oldW)!=0 && WeightOutput(0,0) != WMin && WeightOutput(0,0) !=WMax)
  {
   NSynapseTrainerStdp::WriteIntoFile(TPost-TPre, WeightOutput(0,0)-oldW);
  }
 }

 return true;
}
// --------------------------

}
#endif



