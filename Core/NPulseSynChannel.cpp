// ===========================================================
// Version:        3.0.3
// ===========================================================
/* ***********************************************************
@Copyright Alexander V. Bakhshiev, 2002.
E-mail:        alexab@ailab.ru
url:            http://ailab.ru

This file - part of the project: Neuro Modeler Software Developer Kit (NMSDK)

File License:        BSD License
Project License:     BSD License
See file license.txt for more information
*********************************************************** */

#ifndef NPULSE_SYN_CHANNEL_CPP
#define NPULSE_SYN_CHANNEL_CPP

#include "NPulseSynChannel.h"
#include <algorithm>
#include <cmath>
#include "NPulseMembrane.h"
#include "NPulseNeuron.h"
#include "NPulseLifeNeuron.h"
#include "NPulseSynapse.h"
#include "NReceptor.h"


namespace NMSDK {

namespace {
// Resolve the role of each input once at reset. Raw levels occupy stable
// slots even if a source has not yet published a matrix on the first tick.
template<class Channel>
void resetIntegratedInputs(Channel &c,std::vector<SynChannelInput> &roles,bool pulse)
{
 c.VSecretionTC=c.SecretionTC.GetData()*c.TimeStep.GetData();
 c.VDissociationTC=c.DissociationTC.GetData()*c.TimeStep.GetData();
 c.NumConnectedSynapsis=0;
 const int mode=c.SynapticInputMode.GetData();
 roles.clear();
 for(size_t n=0;n<c.ChannelInputs->size();++n)
 {
  auto *src=c.ChannelInputs.GetItem(int(n));
  // Mode 0 reproduces the former classification by the parent of the source.
  UContainer *item=src;
  if(mode==0 && src)
   item=src->GetOwner();
  const bool level=pulse ?
   !(dynamic_cast<NPulseChannel*>(item) || dynamic_cast<NReceptor*>(item) || dynamic_cast<NConstGenerator*>(item))
   : dynamic_cast<NPulseSynapseCommon*>(item)!=nullptr;
  roles.push_back(mode!=2 && level ? SynChannelInput::Level : SynChannelInput::Potential);
 }
 if(mode==2)
 {
  for(size_t n=0;n<c.SynapticInputs->size();++n)
  {
   auto *src=c.SynapticInputs.GetItem(int(n));
   const bool g=dynamic_cast<NPulseSynapseCommon*>(src) &&
                c.SynapticInputs.GetItemOutputName(int(n))=="Output";
   roles.push_back(g ? SynChannelInput::Conductance : SynChannelInput::Level);
  }
 }
 c.PreOutput->assign(std::count(roles.begin(),roles.end(),SynChannelInput::Level),0.);
}

template<class Channel>
bool integratedInputs(Channel &c,const std::vector<SynChannelInput> &roles,double &drive,double &g,int &active,double *last)
{
 const auto channels=c.ChannelInputs->size();
 const auto extra=c.SynapticInputMode.GetData()==2 ? c.SynapticInputs->size() : 0;
 if(roles.size()!=channels+extra)return false;
 double amplitude=c.PulseAmplitude.GetData();
 const double resistance=c.SynapseResistance.GetData();
 if(!(amplitude>0. && resistance>0. && c.VSecretionTC>0. && c.VDissociationTC>0.))return false;
 size_t count=0,levels=0,inputs=0;
 drive=g=0.;
 active=0;
 if(last)*last=0.;
 auto &rho=*c.PreOutput;
 for(size_t n=0;n<roles.size();++n)
 {
  const auto &m=n<channels ? c.ChannelInputs[n] : c.SynapticInputs[n-channels];
  const auto role=roles[n];
  if(!m.GetSize())
  {
   if(role==SynChannelInput::Level)++levels;
   continue;
  }
  if(role==SynChannelInput::Potential)
  {
   for(int j=0;j<int(m.GetCols());++j)drive+=m.Data[j];
   ++count;
   continue;
  }
  ++inputs;
  const double input=m.Data[0];
  double contribution=input;
  if(role==SynChannelInput::Level)
  {
   if(levels>=rho.size())return false;
   ++active;
   double &x=rho[levels++];
   if(input>0.)x+=(input/amplitude-x)/c.VSecretionTC;
   else x-=x/c.VDissociationTC;
   contribution=last ? PresynapticInhibitionConductance(c.OutputConstData,c.InhibitionCoeff.GetData(),x,input>0.)
                     : x/resistance;
  }
  if(last)*last=contribution;
  if(contribution>0.)g+=contribution;
 }
 c.NumConnectedSynapsis=int(inputs);
 if(c.UseAveragePotential && count)drive/=count;
 if(c.UseAverageSynapsis && inputs)g/=inputs;
 c.SumChannelInput(0,0)=drive;
 c.SumSynapticInput(0,0)=g;
 return true;
}
} // namespace

// Методы NPulseSynChannel
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NPulseSynChannel::NPulseSynChannel(void)
//: NPulseChannel(name),
: PulseAmplitude("PulseAmplitude",this,&NPulseSynChannel::SetPulseAmplitude),
SynapticInputMode("SynapticInputMode",this,&NPulseSynChannel::SetSynapticInputMode),
ZeroInitialPotential("ZeroInitialPotential",this,&NPulseSynChannel::SetZeroInitialPotential),
SecretionTC("SecretionTC",this,&NPulseSynChannel::SetSecretionTC),
DissociationTC("DissociationTC",this,&NPulseSynChannel::SetDissociationTC),
InhibitionCoeff("InhibitionCoeff",this,&NPulseSynChannel::SetInhibitionCoeff),
SynapseResistance("SynapseResistance",this,&NPulseSynChannel::SetSynapseResistance),

PreOutput("PreOutput",this)
{
 VSecretionTC=1;
 VDissociationTC=1;
 OutputConstData=0;
 syn_output=0;
}

NPulseSynChannel::~NPulseSynChannel(void)
{
}
// --------------------------


// --------------------------
// Методы управления специфическими компонентами
// --------------------------
// Возвращает число синапсов
int NPulseSynChannel::GetNumSynapses(void) const
{
 return 0;
// return GetNumComponents();
}

// Возвращает синапс по индексу
NPulseSynapse* NPulseSynChannel::GetSynapse(size_t i)
{
// return static_cast<NPulseSynapse*>(GetComponentByIndex(i));
 return 0;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
// Устанавливает амплитуду импульсов
bool NPulseSynChannel::SetPulseAmplitude(const double &value)
{
 return std::isfinite(value) && value>0.;
}

bool NPulseSynChannel::SetZeroInitialPotential(const bool &)
{
 Ready=false;
 return true;
}

bool NPulseSynChannel::SetSynapticInputMode(const int &value)
{
 if(value<0 || value>2)return false;
 Ready=false;
 return true;
}

// Постоянная времени выделения медиатора
bool NPulseSynChannel::SetSecretionTC(const double &value)
{
 if(!std::isfinite(value) || value<=0.)return false;
 if(TimeStep!=0)VSecretionTC=value*TimeStep;
 return true;
}

// Постоянная времени распада медиатора
bool NPulseSynChannel::SetDissociationTC(const double &value)
{
 if(!std::isfinite(value) || value<=0.)return false;
 if(TimeStep!=0)VDissociationTC=value*TimeStep;
 return true;
}

// Коэффициент пресинаптического торможения
bool NPulseSynChannel::SetInhibitionCoeff(const double &value)
{
 double synapseResistanceVal = SynapseResistance.GetData();
 if(synapseResistanceVal > 0)
 {
  // Channel always uses quadratic output; C=4k/R peak-normalizes to 1/R.
  if(value>0)
   OutputConstData=4.0*value/synapseResistanceVal;
  else
   OutputConstData=1.0/synapseResistanceVal;
 }
 else
  OutputConstData=0;

 return true;
}

// Вес (эффективность синапса) синапса
bool NPulseSynChannel::SetSynapseResistance(const double &value)
{
 if(!std::isfinite(value) || value<=0)
  return false;

 double inhibitionCoeffVal = InhibitionCoeff.GetData();
 if(inhibitionCoeffVal>0)
  OutputConstData=4.0*inhibitionCoeffVal/value;
 else
  OutputConstData=1.0/value;

 return true;
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NPulseSynChannel* NPulseSynChannel::New(void)
{
 return new NPulseSynChannel;
}
// --------------------------

// --------------------------
// Методы доступа к компонентам
// --------------------------
// Метод проверяет на допустимость объекта данного типа
// в качестве компоненты данного объекта
// Метод возвращает 'true' в случае допустимости
// и 'false' в случае некорректного типа
bool NPulseSynChannel::CheckComponentType(UEPtr<UContainer> comp) const
{
// if(dynamic_cast<const NPulseSynapse*>(comp))
//  return true;

 return false;
}
// --------------------------

// --------------------------
// Скрытые методы управления компонентами
// --------------------------
// Выполняет завершающие пользовательские действия
// при добавлении дочернего компонента в этот объект
// Метод будет вызван только если comp был
// успешно добавлен в список компонент
/*bool NPulseSynChannel::AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer)
{
 InstallHebbSynapses(comp);
 return true;
}     */

// Выполняет предварительные пользовательские действия
// при удалении дочернего компонента из этого объекта
// Метод будет вызван только если comp
// существует в списке компонент
/*bool NPulseSynChannel::ADelComponent(UEPtr<UContainer> comp)
{
 return true;
}                     */
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
double NPulseSynChannel::GetSynOutput()
{
    return syn_output;
}

bool NPulseSynChannel::ResetOut()
{
//	POutputData[0].Double[0]=channel_input; // TODO: тут что то другое теперь
    return true;
}
// Восстановление настроек по умолчанию и сброс процесса счета
bool NPulseSynChannel::ADefault(void)
{
 if(!NPulseChannel::ADefault())
  return false;

 // Начальные значения всем параметрам
 // Амплитуда входных импульсов
 PulseAmplitude=1;
 SynapticInputMode=0;
 ZeroInitialPotential=false;

 // Постоянная времени выделения медиатора
 SecretionTC=0.001;

 // Постоянная времени распада медиатора
 DissociationTC=0.01;

 // Коэффициент пресинаптического торможения
 InhibitionCoeff=0;

 // Вес (эффективность синапса) синапса
 SynapseResistance=1.e8;

// SetNumInputs(1);

 return true;
}

// Обеспечивает сборку внутренней структуры объекта
// после настройки параметров
// Автоматически вызывает метод Reset() и выставляет Ready в true
// в случае успешной сборки
bool NPulseSynChannel::ABuild(void)
{
 if(!NPulseChannel::ABuild())
  return false;

 VSecretionTC=SecretionTC*TimeStep;
 VDissociationTC=DissociationTC*TimeStep;
 return true;
}

// Сброс процесса счета.
bool NPulseSynChannel::AReset(void)
{
 if(!NPulseChannel::AReset())return false;
 if(ZeroInitialPotential.GetData())Output(0,0)=0.;
 else if(SynapticInputMode.GetData()==0 && Type.GetData()==0.)Output(0,0)=-1.;
 syn_output=0.;
 resetIntegratedInputs(*this,InputRoles,true);
 return true;
}

// Выполняет расчет этого объекта
bool NPulseSynChannel::ACalculate2(void)
{
 double G=0.;
 int active=0;
 if(!integratedInputs(*this,InputRoles,channel_input,G,active,&syn_output))return false;
 if(active && MainOwner && Owner)
 {
  auto neuron=dynamic_pointer_cast<NPulseNeuron>(MainOwner);
  if(neuron)
  {
   auto &counter=Type()<0 ? neuron->NumActivePosInputs : neuron->NumActiveNegInputs;
   counter=counter.GetData()+active;
  }
 }

 auto membrane=dynamic_pointer_cast<NPulseMembrane>(Owner);
 double feedback=membrane ? membrane->Feedback.GetData() : 0.;
 channel_input-=feedback;

 // Расчет
 double *out=&Output(0,0);
 double Ti(0.0),sum_u(0.0);

 // Проверяем необходимость сброса
// if(RestingFlag)
// {
//  if(G<RestingThreshold)
//  {
//   *out=channel_input;
//  }
// }

 if(!feedback)
 {
  double resistance(0.0);
  if((*out<channel_input && Type == 1) || (*out>channel_input && Type == -1))
   resistance=RestingResistance.GetData();
  else
   resistance=Resistance.GetData();

  Ti=Capacity/(G+1.0/resistance);
  sum_u=(1.0+G*resistance);
 }
 else
 {
  Ti=Capacity/(G+1.0/FBResistance);
  sum_u=(1.0+G*FBResistance);
 }

 TimeConstant=Ti;
 *out+=(channel_input-(*out)*sum_u)/(Ti*TimeStep);

 return true;
}
// --------------------------


// Методы NContinuesSynChannel
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NContinuesSynChannel::NContinuesSynChannel(void)
//: NPulseChannel(name),
: PulseAmplitude("PulseAmplitude",this,&NContinuesSynChannel::SetPulseAmplitude),
SynapticInputMode("SynapticInputMode",this,&NContinuesSynChannel::SetSynapticInputMode),
SecretionTC("SecretionTC",this,&NContinuesSynChannel::SetSecretionTC),
DissociationTC("DissociationTC",this,&NContinuesSynChannel::SetDissociationTC),
InhibitionCoeff("InhibitionCoeff",this,&NContinuesSynChannel::SetInhibitionCoeff),
SynapseResistance("SynapseResistance",this,&NContinuesSynChannel::SetSynapseResistance),

PreOutput("PreOutput",this)
{
 VSecretionTC=1;
 VDissociationTC=1;
 OutputConstData=0;
}

NContinuesSynChannel::~NContinuesSynChannel(void)
{
}
// --------------------------


// --------------------------
// Методы управления специфическими компонентами
// --------------------------
// Возвращает число синапсов
int NContinuesSynChannel::GetNumSynapses(void) const
{
 return 0;
// return GetNumComponents();
}

// Возвращает синапс по индексу
NPulseSynapse* NContinuesSynChannel::GetSynapse(size_t i)
{
// return static_cast<NPulseSynapse*>(GetComponentByIndex(i));
 return 0;
}
// --------------------------

// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
// Устанавливает амплитуду импульсов
bool NContinuesSynChannel::SetPulseAmplitude(const double &value)
{
 return std::isfinite(value) && value>0.;
}

bool NContinuesSynChannel::SetSynapticInputMode(const int &value)
{
 if(value<0 || value>2)return false;
 Ready=false;
 return true;
}

// Постоянная времени выделения медиатора
bool NContinuesSynChannel::SetSecretionTC(const double &value)
{
 if(!std::isfinite(value) || value<=0.)return false;
 if(TimeStep!=0)VSecretionTC=value*TimeStep;
 return true;
}

// Постоянная времени распада медиатора
bool NContinuesSynChannel::SetDissociationTC(const double &value)
{
 if(!std::isfinite(value) || value<=0.)return false;
 if(TimeStep!=0)VDissociationTC=value*TimeStep;
 return true;
}

// Коэффициент пресинаптического торможения
bool NContinuesSynChannel::SetInhibitionCoeff(const double &value)
{
 const double synapseResistance = SynapseResistance.GetData();
 if(synapseResistance > 0)
 {
  if(value > 0)
   OutputConstData=4.0*value/synapseResistance;
  else
   OutputConstData=1.0/synapseResistance;
 }
 else
  OutputConstData=0;

 return true;
}

// Вес (эффективность синапса) синапса
bool NContinuesSynChannel::SetSynapseResistance(const double &value)
{
 if(!std::isfinite(value) || value<=0)
  return false;

 const double inhibitionCoeff = InhibitionCoeff.GetData();
 OutputConstData=4.0*inhibitionCoeff/value;

 return true;
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NContinuesSynChannel* NContinuesSynChannel::New(void)
{
 return new NContinuesSynChannel;
}
// --------------------------

// --------------------------
// Методы доступа к компонентам
// --------------------------
// Метод проверяет на допустимость объекта данного типа
// в качестве компоненты данного объекта
// Метод возвращает 'true' в случае допустимости
// и 'false' в случае некорректного типа
bool NContinuesSynChannel::CheckComponentType(UEPtr<UContainer> comp) const
{
// if(dynamic_cast<const NPulseSynapse*>(comp))
//  return true;

 return false;
}
// --------------------------

// --------------------------
// Скрытые методы управления компонентами
// --------------------------
// Выполняет завершающие пользовательские действия
// при добавлении дочернего компонента в этот объект
// Метод будет вызван только если comp был
// успешно добавлен в список компонент
/*bool NContinuesSynChannel::AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer)
{
 InstallHebbSynapses(comp);
 return true;
}     */

// Выполняет предварительные пользовательские действия
// при удалении дочернего компонента из этого объекта
// Метод будет вызван только если comp
// существует в списке компонент
/*bool NContinuesSynChannel::ADelComponent(UEPtr<UContainer> comp)
{
 return true;
}                     */
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Восстановление настроек по умолчанию и сброс процесса счета
bool NContinuesSynChannel::ADefault(void)
{
 if(!NPulseChannel::ADefault())
  return false;

 // Начальные значения всем параметрам
 // Амплитуда входных импульсов
 PulseAmplitude=1;
 SynapticInputMode=0;

 // Постоянная времени выделения медиатора
 SecretionTC=0.001;

 // Постоянная времени распада медиатора
 DissociationTC=0.01;

 // Коэффициент пресинаптического торможения
 InhibitionCoeff=1;

 // Вес (эффективность синапса) синапса
 SynapseResistance=1.0e8;

// SetNumInputs(1);

 return true;
}

// Обеспечивает сборку внутренней структуры объекта
// после настройки параметров
// Автоматически вызывает метод Reset() и выставляет Ready в true
// в случае успешной сборки
bool NContinuesSynChannel::ABuild(void)
{
 if(!NPulseChannel::ABuild())
  return false;

 VSecretionTC=SecretionTC*TimeStep;
 VDissociationTC=DissociationTC*TimeStep;
 return true;
}

// Сброс процесса счета.
bool NContinuesSynChannel::AReset(void)
{
 if(!NPulseChannel::AReset())return false;
 resetIntegratedInputs(*this,InputRoles,false);
 return true;
}

// Выполняет расчет этого объекта
bool NContinuesSynChannel::ACalculate2(void)
{
 double channel_input_sum=0.;
 double G=0.;
 int active=0;
 if(!integratedInputs(*this,InputRoles,channel_input_sum,G,active,nullptr))return false;
 if(active && MainOwner && Owner)
 {
  auto neuron=dynamic_pointer_cast<NPulseNeuron>(MainOwner);
  if(neuron)
  {
   auto &counter=Type()<0 ? neuron->NumActivePosInputs : neuron->NumActiveNegInputs;
   counter=counter.GetData()+active;
  }
 }

 // Расчет
 double *out=&Output(0,0);
 double Ti(0.0),sum_u(0.0);


 // Проверяем необходимость сброса
// if(RestingFlag)
// {
//  if(G<RestingThreshold)
//  {
//   *out=channel_input;
//  }
// }

 double resistance(0.0);
 if((*out<channel_input_sum && Type == 1) || (*out>channel_input_sum && Type == -1))
  resistance=RestingResistance.GetData();
 else
  resistance=Resistance.GetData();

 Ti=Capacity/(G+1.0/resistance);
 sum_u=(1.0+G*resistance);

 TimeConstant=Ti;
 *out+=(channel_input_sum-(*out)*sum_u)/(Ti*TimeStep);

 return true;
}
// --------------------------
}

#endif

