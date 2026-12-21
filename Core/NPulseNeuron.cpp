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

#ifndef NPULSE_NEURON_CPP
#define NPULSE_NEURON_CPP

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include "NPulseNeuron.h"
#include "NNeuronLearner.h"
#include "NPulseMembrane.h"
#include "NPulseLTZone.h"
#include "NPulseSynapse.h"
#include "NPulseChannel.h"
#include "NConstGenerator.h"

#include "PulseChildLayout.h"

namespace NMSDK {

namespace {
constexpr double kDendritePitchX = 11.0;  // was 8.0 — wider for Modern Diagram cards
constexpr double kSomaRowPitchY  = 2.0;
constexpr double kNeuronBaseX   = 12.7;
constexpr double kNeuronBaseY   = 4.67;
} // namespace

// ћетоды
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NPulseNeuron::NPulseNeuron(void)
: StructureBuildMode("StructureBuildMode",this,&NPulseNeuron::SetStructureBuildMode),
  MembraneClassName("MembraneClassName",this,&NPulseNeuron::SetMembraneClassName),
  LTMembraneClassName("LTMembraneClassName",this,&NPulseNeuron::SetLTMembraneClassName),
  LTZoneClassName("LTZoneClassName",this,&NPulseNeuron::SetLTZoneClassName),
  ExcGeneratorClassName("ExcGeneratorClassName",this,&NPulseNeuron::SetExcGeneratorClassName),
  InhGeneratorClassName("InhGeneratorClassName",this,&NPulseNeuron::SetInhGeneratorClassName),
  NumSomaMembraneParts("NumSomaMembraneParts",this,&NPulseNeuron::SetNumSomaMembraneParts),
  NumDendriteMembraneParts("NumDendriteMembraneParts",this,&NPulseNeuron::SetNumDendriteMembraneParts),
  NumDendriteMembranePartsVec("NumDendriteMembranePartsVec",this,&NPulseNeuron::SetNumDendriteMembranePartsVec),
  TrainingPattern("TrainingPattern",this,&NPulseNeuron::SetTrainingPattern),
  TrainingDendIndexes("TrainingDendIndexes",this,&NPulseNeuron::SetTrainingDendIndexes),
  TrainingSynapsisNum("TrainingSynapsisNum",this,&NPulseNeuron::SetTrainingSynapsisNum),
  UseElementDefaults("UseElementDefaults",this,&NPulseNeuron::SetUseElementDefaults),
  MembraneCapacity("MembraneCapacity",this,&NPulseNeuron::SetMembraneCapacity),
  SynapseDissociationTC("SynapseDissociationTC",this,&NPulseNeuron::SetSynapseDissociationTC),
  ExcMembraneResistance("ExcMembraneResistance",this,&NPulseNeuron::SetExcMembraneResistance),
  InhMembraneResistance("InhMembraneResistance",this,&NPulseNeuron::SetInhMembraneResistance),
  ExcSynapseResistance("ExcSynapseResistance",this,&NPulseNeuron::SetExcSynapseResistance),
  InhSynapseResistance("InhSynapseResistance",this,&NPulseNeuron::SetInhSynapseResistance),
  SynapseSecretionTC("SynapseSecretionTC",this,&NPulseNeuron::SetSynapseSecretionTC),
  SynapseTypicalPulseDuration("SynapseTypicalPulseDuration",this,&NPulseNeuron::SetSynapseTypicalPulseDuration)
{
 PosGenerator=0;
 NegGenerator=0;
 MainOwner=this;
 OldNumDendrites=OldNumSoma=0;
 OldStructureBuildMode=0;
}

NPulseNeuron::~NPulseNeuron(void)
{
 Soma.clear();
}
// --------------------------

// --------------------------
// ћетоды доступа к временным переменным
// --------------------------
// Возвращает указатель на модель источника возбуждаюшего потенциала
NConstGenerator* NPulseNeuron::GetPosGenerator(void)
{
 return PosGenerator;
}

// Возвращает указатель на модель источника тормозного потенциала
NConstGenerator* NPulseNeuron::GetNegGenerator(void)
{
 return NegGenerator;
}

/// Доступ к участкам мембраны
size_t NPulseNeuron::GetNumMembranes(void) const
{
 return Membranes.size();
}

NPulseMembrane* NPulseNeuron::GetMembrane(size_t i)
{
 return dynamic_cast<NPulseMembrane*>(Membranes[i]);
}
// --------------------------

// --------------------------
// Методы упраления параметрами
// --------------------------
/// Режим сборки структуры нейрона
bool NPulseNeuron::SetStructureBuildMode(const int &value)
{
 if(value==0 && StructureBuildMode.GetData()!=0)
  Ready=false;
 if(value >0) // ѕересборка структуры нужна только если StructureBuildMode не 0
 {
  OldStructureBuildMode=StructureBuildMode;
  Ready=false;

  if(value == 2)
  {
   ChangeLookupPropertyType("NumDendriteMembraneParts",ptState);
   ChangeLookupPropertyType("NumDendriteMembranePartsVec",ptPubParameter);
   std::vector<int> vecs;
   vecs.assign(NumSomaMembraneParts.GetData(),NumDendriteMembraneParts.GetData());
   NumDendriteMembranePartsVec=vecs;
  }
  else
  {
   ChangeLookupPropertyType("NumDendriteMembraneParts",ptPubParameter);
   ChangeLookupPropertyType("NumDendriteMembranePartsVec",ptState);

   if(!NumDendriteMembranePartsVec.empty())
	NumDendriteMembraneParts=NumDendriteMembranePartsVec[0];
   else
    NumDendriteMembraneParts=0;
  }
 }
 return true;
}

/// Имя класса участка мембраны
bool NPulseNeuron::SetMembraneClassName(const std::string &value)
{
 Ready=false;
 return true;
}

/// Имя класса выделенного участка мембраны для генераторной зоны
bool NPulseNeuron::SetLTMembraneClassName(const std::string &value)
{
 Ready=false;
 return true;
}

/// Имя класса генераторной зоны
bool NPulseNeuron::SetLTZoneClassName(const std::string &value)
{
 Ready=false;
 return true;
}


/// Имя класса источника задающего сигнала для возбуждающего ионного механизма
bool NPulseNeuron::SetExcGeneratorClassName(const std::string &value)
{
 Ready=false;
 return true;
}

/// Имя класса источника задающего сигнала для тормозного ионного механизма
bool NPulseNeuron::SetInhGeneratorClassName(const std::string &value)
{
 Ready=false;
 return true;
}

bool NPulseNeuron::SetUseElementDefaults(const bool &value)
{
 (void)value;
 // Do not clear Ready: Cap/TC are applied in ApplyElementDefaults after ABuild.
 return true;
}

bool NPulseNeuron::SetMembraneCapacity(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}

bool NPulseNeuron::SetSynapseDissociationTC(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}

bool NPulseNeuron::SetExcMembraneResistance(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}

bool NPulseNeuron::SetInhMembraneResistance(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}

bool NPulseNeuron::SetExcSynapseResistance(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}

bool NPulseNeuron::SetInhSynapseResistance(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}

bool NPulseNeuron::SetSynapseSecretionTC(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}

bool NPulseNeuron::SetSynapseTypicalPulseDuration(const double &value)
{
 if(value < 0.0)
  return false;
 return true;
}


/// Число участков мембраны тела нейрона
bool NPulseNeuron::SetNumSomaMembraneParts(const int &value)
{
 if(value<0)
  return false;
 OldNumSoma=NumSomaMembraneParts;
 OldNumDendritesVec=NumDendriteMembranePartsVec;
 NumDendriteMembranePartsVec->resize(value,0);
 Ready=false;
 return true;
}

/// Число участков мембраны дендритов (исключая участок тела)
bool NPulseNeuron::SetNumDendriteMembraneParts(const int &value)
{
 OldNumDendrites=NumDendriteMembraneParts;
 Ready=false;
 return true;
}


/// Число участков мембраны дендритов (исключая участок тела)
bool NPulseNeuron::SetNumDendriteMembranePartsVec(const std::vector<int> &value)
{
 OldNumDendritesVec=NumDendriteMembranePartsVec;
 Ready=false;
 return true;
}

/// ѕаттерн, которому обучен нейрон
/// (если нейрон не обучен Size = 0)
/// НАЗНАЧАЕТСЯ ПРОГРАММНО! НЕ ДОЛЖЕН МЕНЯТЬСЯ ПОЛЬЗОВАТЕЛЕМ!!!
bool NPulseNeuron::SetTrainingPattern(const MDMatrix<double> &value)
{
 return true;
}

/// Индексы входных участков на дендритах
/// (если нейрон не обучен Size = 0)
/// НАЗНАЧАЕТСЯ ПРОГРАММНО! НЕ ДОЛЖЕН МЕНЯТЬСЯ ПОЛЬЗОВАТЕЛЕМ!!!
bool NPulseNeuron::SetTrainingDendIndexes(const MDMatrix<int> &value)
{
 return true;
}

/// Количество синапсов на входных участков на дендритах
/// (если нейрон не обучен Size = 0)
/// НАЗНАЧАЕТСЯ ПРОГРАММНО! НЕ ДОЛЖЕН МЕНЯТЬСЯ ПОЛЬЗОВАТЕЛЕМ!!!
bool NPulseNeuron::SetTrainingSynapsisNum(const MDMatrix<int> &value)
{
 return true;
}
// --------------------------

// --------------------------
// Методы управления структурой объекта
// --------------------------
// Удлинняет заданный участок мембраны, добавляя к нему новый участок мембраны,
// и переключая входы заданного участка на входы нового
// Возвращает указатель на созданный участок
NPulseMembraneCommon* NPulseNeuron::ElongateDendrite(const std::string &name, bool feedback)
{
 if(!Storage)
  return 0;

 UEPtr<UContainer> cont=GetComponent(name);
 if(!cont)
  return 0;


 UEPtr<UContainer> newcont=static_pointer_cast<UContainer>(Storage->TakeObject(cont->GetClass()));
 if(!newcont)
  return 0;


 return 0;
}

// Разветвляет заданный участок мембраны, добавляя к точке его подключения
// дополнительно новый участок мембраны
// Возвращает указатель на созданный участок
NPulseMembraneCommon* NPulseNeuron::BranchDendrite(const std::string &name, bool feedback)
{
 if(!Storage)
  return 0;

 UEPtr<NPulseMembrane> dendrite=dynamic_pointer_cast<NPulseMembrane>(GetComponent(name));
 if(!dendrite)
  return 0;

 UEPtr<NPulseMembrane> new_dendrite=dynamic_pointer_cast<NPulseMembrane>(Storage->TakeObject(dendrite->GetClass()));
 if(!AddComponent(new_dendrite))
 {
  new_dendrite->Free();
  return 0;
 }

 RDK::ULinkSide item, link_conn;
 bool res=true;

 // Устанавливаем обратную связь
 if(feedback)
 {
  res&=CreateLink(GetLTZone()->GetLongName(this),"Output", new_dendrite->GetLongName(this),"InputFeedbackSignal");
 }

 // Подключаемся каналами к приемникам
 int size=dendrite->GetNumComponents();
 if(size>new_dendrite->GetNumComponents())
  size=new_dendrite->GetNumComponents();
 for(int k=0;k<size;k++)
 {
  UEPtr<NPulseChannelCommon> channel=dynamic_pointer_cast<NPulseChannelCommon>(dendrite->GetComponentByIndex(k));
  if(!channel)
	continue;
  UEPtr<NPulseChannelCommon> new_channel=dynamic_pointer_cast<NPulseChannelCommon>(new_dendrite->GetComponentL(channel->GetName(),true));
  if(!new_channel)
  	continue;
 /* for(int i=0;i<channel->Output. ;i++)
  {
   NPulseSynapseCommon* synapse=dynamic_cast<NPulseSynapseCommon*>(channel->Inputs.GetItem(i));
   if(!synapse)
	res&=CreateLink(Inputs.GetItem(i)->GetLongName(this),Inputs.GetItemOutputName(i),);
  }                */

  int num_connectors=int(channel->Output.GetNumConnectors());
  for(int i=0;i<num_connectors;i++)
  {
   UConnector* conn=channel->Output.GetConnector(i);
   if(!conn)
	continue;
   std::string conn_input_prop_name=channel->Output.GetConnectorInputName(i);

   res &=CreateLink(new_channel->GetLongName(this),"Output",conn->GetLongName(this),conn_input_prop_name);
  }

   /*
  for(int i=0;i<channel->GetNumOutputs();i++)
   for(int j=0;j<channel->GetNumAConnectors(i);j++)
   {
//	item.Id=new_dendrite->GetComponentByIndex(k)->GetLongId(this);
	item.Id=new_dendrite->GetComponent(channel->GetName())->GetLongId(this);
	item.Index=0;
	conn.Id=channel->GetAConnectorByIndex(int(i),j)->GetLongId(this);
	conn.Index=-1;
	res&=CreateLink(item,conn);
   }    */
 }

 // ѕодключаем источники мембранных потенциалов
 //UEPtr<NPulseMembrane> membrane=static_pointer_cast<NPulseMembrane>(cont);
 for(size_t k=0;k<new_dendrite->GetNumNegChannels();k++)
 {
  res&=CreateLink(PosGenerator->GetLongName(this),"Output",new_dendrite->GetNegChannel(k)->GetLongName(this),"Inputs");
 /* item.Id=PosGenerator->GetLongName(this);
  item.Index=0;
  conn.Id=membrane->GetNegChannel(k)->GetLongId(this);
  conn.Index=-1;
  res&=CreateLink(item,conn); */
 }

 for(size_t k=0;k<new_dendrite->GetNumPosChannels();k++)
 {
  res&=CreateLink(NegGenerator->GetLongName(this),"Output",new_dendrite->GetPosChannel(k)->GetLongName(this),"Inputs");
 /*
  item.Id=NegGenerator->GetLongId(this);
  item.Index=0;
  conn.Id=membrane->GetPosChannel(k)->GetLongId(this);
  conn.Index=-1;
  res&=CreateLink(item,conn);        */
 }


 if(!res)
 {
  new_dendrite->Free();
//  Storage->ReturnObject(cont);
  return 0;
 }
 return new_dendrite;
}

// Удаляет заданный участок мембраны
// Если full == true, то удаляет и все другие участки, подключенные к нему
// Иначе перенаправляет связи со входов на свои выходы
bool NPulseNeuron::EraseDendrite(const std::string &name)
{
 return true;
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NPulseNeuron* NPulseNeuron::New(void)
{
 return new NPulseNeuron;
}

UComponent* NPulseNeuron::NewStatic(void)
{
 return new NPulseNeuron;
}
// --------------------------

// --------------------------
// ћетоды доступа к компонентам
// --------------------------
// Метод проверяет на допустимость объекта данного типа
// в качестве компоненты данного объекта
// ћетод возвращает 'true' в случае допустимости
// и 'false' в случае некорректного типа
bool NPulseNeuron::CheckComponentType(UEPtr<UContainer> comp) const
{
 if(dynamic_pointer_cast<NPulseMembraneCommon>(comp) ||
	dynamic_pointer_cast<NLTZone>(comp) ||
//	dynamic_cast<const NPulseSynapse*>(comp) ||
	dynamic_pointer_cast<NConstGenerator>(comp))
  return true;

 return false;
}
// --------------------------

// --------------------------
// Скрытые методы управления компонентами
// --------------------------
// Выполняет завершающие пользовательские действия
// при добавлении дочернего компонента в этот объект
// ћетод будет вызван только если comp был
// успешно добавлен в список компонент
bool NPulseNeuron::AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer)
{
 if(!NPulseNeuronCommon::AAddComponent(comp,pointer))
  return false;

 comp->SetMainOwner(this,-1);

  UEPtr<NConstGenerator> temp=dynamic_pointer_cast<NConstGenerator>(comp);

  if(temp && temp->Amplitude()>0)
  {
   if(PosGenerator)
	return false;
   PosGenerator=temp;
   return true;
  }
  else
  if(temp && temp->Amplitude()<0)
  {
   if(NegGenerator)
	return false;
   NegGenerator=temp;
   return true;
  }

 return true;
}

// Выполняет предварительные пользовательские действия
// при удалении дочернего компонента из этого объекта
// ћетод будет вызван только если comp
// существует в списке компонент
bool NPulseNeuron::ADelComponent(UEPtr<UContainer> comp)
{
 if(comp == PosGenerator)
  PosGenerator=0;
 else
 if(comp == NegGenerator)
  NegGenerator=0;

 return NPulseNeuronCommon::ADelComponent(comp);
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Осуществляет сборку структуры в соответствии с выбранными именами компонентов
bool NPulseNeuron::BuildStructure(const string &membraneclass, const string &ltzonemembraneclass,
								  const string &ltzone_class, const string &pos_gen_class,
								  const string &neg_gen_class, int num_soma_membranes, int dendrite_mode,
								  int dendrite_length, const vector<int> &dendrite_length_vec, int num_stimulates, int num_arresting)
{
 PulseChildLayout layout(*this);
 UEPtr<NPulseMembraneCommon> membr=0,ltmembr=0;
 UEPtr<NPulseChannelCommon> channel1, channel2, ltchannel1,ltchannel2, channel1temp,channel2temp;
 UEPtr<NLTZone> ltzone;
 bool res(true);
  RDK::ULinkSide item, link_conn;

 if(dendrite_mode == 2)
 {
  dendrite_length=0;
  for(size_t i=0;i<dendrite_length_vec.size();i++)
   if(dendrite_length<dendrite_length_vec[i])
	dendrite_length=dendrite_length_vec[i];

  if(int(OldNumDendritesVec.size()) != std::max(OldNumSoma, num_soma_membranes))
  {
   OldNumDendritesVec.resize(std::max(OldNumSoma, num_soma_membranes),0);
  }
 }

 ltzone=AddMissingComponent<NLTZone>("LTZone", ltzone_class);//dynamic_pointer_cast<NLTZone>(Storage->TakeObject(ltzone_class));
 if(!ltzone)
 {
  LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
    std::string("Failed to create LTZone with class: ")+ltzone_class);
  return false;
 }
 layout.place(*ltzone,27.3+dendrite_length*11,4.67);

 UEPtr<UNet> gen_pos,gen_neg;
 if(!ExcGeneratorClassName->empty())
 {
  gen_pos=AddMissingComponent<UNet>("PosGenerator", pos_gen_class);//dynamic_pointer_cast<UNet>(Storage->TakeObject(pos_gen_class));
  if(!gen_pos)
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
     std::string("Failed to create PosGenerator with class: ")+pos_gen_class);
   return false;
  }
  layout.place(*gen_pos,4,2);
  gen_pos->DisconnectAll("Output");
 }
 else
  DelComponent("PosGenerator");

 if(!InhGeneratorClassName->empty())
 {
  gen_neg=AddMissingComponent<UNet>("NegGenerator", neg_gen_class);//dynamic_pointer_cast<UNet>(Storage->TakeObject(neg_gen_class));
  if(!gen_neg)
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
     std::string("Failed to create NegGenerator with class: ")+neg_gen_class);
   return false;
  }
  layout.place(*gen_neg,4,7.3+(num_soma_membranes-1)*2);
  gen_neg->DisconnectAll("Output");
 }
 else
  DelComponent("NegGenerator");

 for(int i=NumSomaMembraneParts;i<OldNumSoma;i++)
 {
  DelComponent(std::string("Soma")+sntoa(i+1));

  int current_num_dendrite_parts(0), old_num_dendrite_parts(0);
  if(OldStructureBuildMode == 1)
  {
   if(int(NumDendriteMembranePartsVec.size())>i)
    current_num_dendrite_parts=NumDendriteMembranePartsVec[i];

   old_num_dendrite_parts=NumDendriteMembraneParts;
  }
  else
  if(OldStructureBuildMode == 2)
  {
   current_num_dendrite_parts=NumDendriteMembraneParts;
   if(int(NumDendriteMembranePartsVec.size())>i)
    old_num_dendrite_parts=NumDendriteMembranePartsVec[i];
  }
  else
  if(dendrite_mode == 1)
  {
   current_num_dendrite_parts=NumDendriteMembraneParts;
   old_num_dendrite_parts=OldNumDendrites;
  }
  else
  {
   if(int(NumDendriteMembranePartsVec.size())>i)
    current_num_dendrite_parts=NumDendriteMembranePartsVec[i];
   old_num_dendrite_parts=OldNumDendritesVec[i];
  }

  for(int j=0;j<((old_num_dendrite_parts == 0)?current_num_dendrite_parts:old_num_dendrite_parts);j++)
   DelComponent(std::string("Dendrite")+sntoa(i+1)+std::string("_")+sntoa(j+1));
 }

 int num_soma=(OldNumSoma>NumSomaMembraneParts)?OldNumSoma:NumSomaMembraneParts;
 for(int i=0;i<num_soma;i++)
 {
  int current_num_dendrite_parts(0), old_num_dendrite_parts(0);
  if(OldStructureBuildMode == 1)
  {
   if(int(NumDendriteMembranePartsVec.size())>i)
    current_num_dendrite_parts=NumDendriteMembranePartsVec[i];

   old_num_dendrite_parts=NumDendriteMembraneParts;
  }
  else
  if(OldStructureBuildMode == 2)
  {
   current_num_dendrite_parts=NumDendriteMembraneParts;
   if(int(NumDendriteMembranePartsVec.size())>i)
    old_num_dendrite_parts=NumDendriteMembranePartsVec[i];
  }
  else
  if(dendrite_mode == 1)
  {
   current_num_dendrite_parts=NumDendriteMembraneParts;
   old_num_dendrite_parts=OldNumDendrites;
  }
  else
  {
   if(int(NumDendriteMembranePartsVec.size())>i)
    current_num_dendrite_parts=NumDendriteMembranePartsVec[i];
   old_num_dendrite_parts=OldNumDendritesVec[i];
  }

  for(int j=current_num_dendrite_parts;j<old_num_dendrite_parts;j++)
   DelComponent(std::string("Dendrite")+sntoa(i+1)+std::string("_")+sntoa(j+1));
 }

 // Случай, если задана выделенная часть мембраны генераторной зоны
 if(!ltzonemembraneclass.empty())
 {
  ltmembr=AddMissingComponent<NPulseMembrane>("LTMembrane", ltzonemembraneclass);//dynamic_pointer_cast<NPulseMembrane>(Storage->TakeObject(ltzonemembraneclass));
  if(!ltmembr)
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
     std::string("Failed to create LTMembrane with class: ")+ltzonemembraneclass);
   return false;
  }
  layout.place(*ltmembr,20+dendrite_length*11,4.67);
  if(!ltmembr->BuildForWiring())
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__, "Failed to Build LTMembrane");
   return false;
  }

  ltchannel1=dynamic_pointer_cast<NPulseChannelCommon>(ltmembr->GetComponent("ExcChannel",true));
  ltchannel2=dynamic_pointer_cast<NPulseChannelCommon>(ltmembr->GetComponent("InhChannel",true));

  // Устанавливаем обратную связь
  res&=CreateLink(ltzone->GetLongName(this),"Output",ltmembr->GetLongName(this),"InputFeedbackSignal");

  // Устанавливаем связь мембраны с низкопороговой зоной
  if(ltchannel1)
   res&=CreateLink(ltchannel1->GetLongName(this),"Output",ltzone->GetLongName(this),"Inputs");
  if(ltchannel2)
   res&=CreateLink(ltchannel2->GetLongName(this),"Output",ltzone->GetLongName(this),"Inputs");
 }
 else
  DelComponent("LTMembrane");

 Soma.resize(num_soma_membranes);
 for(int i=0;i<num_soma_membranes;i++)
 {
  membr=AddMissingComponent<NPulseMembrane>(std::string("Soma")+sntoa(i+1), membraneclass);//dynamic_pointer_cast<NPulseMembrane>(Storage->TakeObject(membraneclass));
  if(!membr)
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
     std::string("Failed to create Soma")+sntoa(i+1)+std::string(" with class: ")+membraneclass);
   return false;
  }
  layout.place(*membr,12.7+dendrite_length*11,4.67+i*2);
  if(!membr->BuildForWiring())
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
     std::string("Failed to Build Soma")+sntoa(i+1));
   return false;
  }
  // TakeObject clones often keep Activity=false; Calculate() would skip them.
  if(!membr->GetActivity())
   membr->SetActivity(true);
  if(!membr->IsInit())
   membr->Init();
  Soma[i]=membr;

  channel1=dynamic_pointer_cast<NPulseChannelCommon>(membr->GetComponent("ExcChannel",true));
  channel2=dynamic_pointer_cast<NPulseChannelCommon>(membr->GetComponent("InhChannel",true));

  // Случай, если задана выделенная часть мембраны генераторной зоны
  // тогда подключаем сому к ней
  if(!ltzonemembraneclass.empty())
  {
   if(channel1)
	res&=CreateLink(channel1->GetLongName(this),"Output",ltchannel1->GetLongName(this),"ChannelInputs");
   if(channel2)
	res&=CreateLink(channel2->GetLongName(this),"Output",ltchannel2->GetLongName(this),"ChannelInputs");
  }
  else // иначе подключаем сому напр€мую к низкопороговой зоне
  {
   if(channel1)
	res&=CreateLink(channel1->GetLongName(this),"Output",ltzone->GetLongName(this),"Inputs");
   if(channel2)
	res&=CreateLink(channel2->GetLongName(this),"Output",ltzone->GetLongName(this),"Inputs");

   // Устанавливаем обратную связь
   res&=CreateLink(ltzone->GetLongName(this),"Output",membr->GetLongName(this),"InputFeedbackSignal");
  }

  int current_dendrite_length(0);
  if(dendrite_mode == 1)
   current_dendrite_length=dendrite_length;
  else if(static_cast<size_t>(i)<dendrite_length_vec.size())
   current_dendrite_length=dendrite_length_vec[i];


  for(int j=0;j<current_dendrite_length;j++)
  {
   membr=AddMissingComponent<NPulseMembrane>(std::string("Dendrite")+sntoa(i+1)+std::string("_")+sntoa(j+1), membraneclass);//dynamic_pointer_cast<NPulseMembrane>(Storage->TakeObject(membraneclass));
   if(!membr)
   {
    LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
      std::string("Failed to create Dendrite")+sntoa(i+1)+std::string("_")+sntoa(j+1)+std::string(" with class: ")+membraneclass);
    return false;
   }
   layout.place(*membr,12.7+(dendrite_length-j-1)*11,4.67+i*2);
   if(!membr->BuildForWiring())
   {
    LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
      std::string("Failed to Build Dendrite")+sntoa(i+1)+std::string("_")+sntoa(j+1));
    return false;
   }
   // Newly added segments from TakeObject may be inactive — Calculate would no-op.
   if(!membr->GetActivity())
    membr->SetActivity(true);
   if(!membr->IsInit())
    membr->Init();

   channel1temp=dynamic_pointer_cast<NPulseChannelCommon>(membr->GetComponent("ExcChannel",true));
   channel2temp=dynamic_pointer_cast<NPulseChannelCommon>(membr->GetComponent("InhChannel",true));

   if(channel1temp)
	res&=CreateLink(channel1temp->GetLongName(this),"Output",channel1->GetLongName(this),"ChannelInputs");
   if(channel2temp)
    res&=CreateLink(channel2temp->GetLongName(this),"Output",channel2->GetLongName(this),"ChannelInputs");

   channel1 = channel1temp;
   channel2 = channel2temp;
  }

  // Связь между начальными значениями мощностей ионных каналов и каналами
  if(channel1 && gen_neg)
   res&=CreateLink(gen_neg->GetLongName(this),"Output",channel1->GetLongName(this),"ChannelInputs");
  if(channel2 && gen_pos)
  res&=CreateLink(gen_pos->GetLongName(this),"Output",channel2->GetLongName(this),"ChannelInputs");
 }

  /*
 UEPtr<NPulseLifeNeuron> lifeneuron=dynamic_pointer_cast<NPulseLifeNeuron>(this);
 if(lifeneuron)
 {
  UEPtr<NNeuronLife> nlife=dynamic_pointer_cast<NNeuronLife>(Storage->TakeObject("NNeuronLife"));
  res&=lifeneuron->AddComponent(nlife);
  res&=n->CreateLink(ltzone->GetLongName(this),"Output",nlife->GetLongId(this),"Input1");
 }  */

 if(!res)
  return false;

 return true;
}

void NPulseNeuron::ApplyElementDefaults(void)
{
 if(!UseElementDefaults.GetData())
  return;

 const double cap = MembraneCapacity.GetData();
 const double dissoc = SynapseDissociationTC.GetData();
 const double secr = SynapseSecretionTC.GetData();
 const double tpd = SynapseTypicalPulseDuration.GetData();
 const double exc_rm = ExcMembraneResistance.GetData();
 const double inh_rm = InhMembraneResistance.GetData();
 const double exc_rsyn = ExcSynapseResistance.GetData();
 const double inh_rsyn = InhSynapseResistance.GetData();
 if(cap <= 0.0 && dissoc <= 0.0 && secr <= 0.0
    && exc_rm <= 0.0 && inh_rm <= 0.0
    && exc_rsyn <= 0.0 && inh_rsyn <= 0.0 && tpd <= 0.0)
  return;

 for(size_t mi = 0; mi < Membranes.size(); ++mi)
 {
  NPulseMembraneCommon *mcommon = Membranes[mi];
  if(!mcommon)
   continue;
  if(mcommon->GetName() == "LTMembrane")
   continue;

  NPulseMembrane *membr = dynamic_cast<NPulseMembrane*>(mcommon);
  if(!membr)
   continue;

  if(cap > 0.0 || exc_rm > 0.0 || inh_rm > 0.0)
  {
   UEPtr<UContainer> exc_c = membr->GetComponent("ExcChannel", true);
   if(NPulseChannel *exc = dynamic_cast<NPulseChannel*>((UContainer*)exc_c))
   {
    if(cap > 0.0)
     exc->Capacity = cap;
    if(exc_rm > 0.0)
    {
     exc->Resistance = exc_rm;
     exc->RestingResistance = exc_rm;
    }
   }
   UEPtr<UContainer> inh_c = membr->GetComponent("InhChannel", true);
   if(NPulseChannel *inh = dynamic_cast<NPulseChannel*>((UContainer*)inh_c))
   {
    if(cap > 0.0)
     inh->Capacity = cap;
    if(inh_rm > 0.0)
    {
     inh->Resistance = inh_rm;
     inh->RestingResistance = inh_rm;
    }
   }
  }

  if(dissoc > 0.0 || secr > 0.0 || exc_rsyn > 0.0 || inh_rsyn > 0.0 || tpd > 0.0)
  {
   const int nexc = int(membr->NumExcitatorySynapses);
   const int ninh = int(membr->NumInhibitorySynapses);
   for(int i = 0; i < nexc; ++i)
   {
    UEPtr<UContainer> sc = membr->GetComponent(std::string("ExcSynapse")+sntoa(i+1), true);
    if(NPulseSynapse *syn = dynamic_cast<NPulseSynapse*>((UContainer*)sc))
    {
     if(dissoc > 0.0)
      syn->DissociationTC = dissoc;
     if(secr > 0.0)
      syn->SecretionTC = secr;
     if(tpd > 0.0)
      syn->TypicalPulseDuration = tpd;
     if(exc_rsyn > 0.0)
      syn->Resistance = exc_rsyn;
    }
   }
   for(int i = 0; i < ninh; ++i)
   {
    UEPtr<UContainer> sc = membr->GetComponent(std::string("InhSynapse")+sntoa(i+1), true);
    if(NPulseSynapse *syn = dynamic_cast<NPulseSynapse*>((UContainer*)sc))
    {
     if(dissoc > 0.0)
      syn->DissociationTC = dissoc;
     if(secr > 0.0)
      syn->SecretionTC = secr;
     if(tpd > 0.0)
      syn->TypicalPulseDuration = tpd;
     if(inh_rsyn > 0.0)
      syn->Resistance = inh_rsyn;
    }
   }
  }
 }
}

// Восстановление настроек по умолчанию и сброс процесса счета
bool NPulseNeuron::ADefault(void)
{
 if(!NPulseNeuronCommon::ADefault())
  return false;

 StructureBuildMode=2;
 MembraneClassName="NPMembrane";
 LTMembraneClassName="NPLTZoneNeuronMembrane";
 LTZoneClassName="NPLTZone";
 ExcGeneratorClassName="NPNeuronPosCGenerator";
 InhGeneratorClassName="NPNeuronNegCGenerator";
 NumSomaMembraneParts=1;
 NumDendriteMembraneParts=0;
 TrainingPattern.Resize(0,0);
 TrainingDendIndexes.Resize(0,0);
 TrainingSynapsisNum.Resize(0,0);
 UseElementDefaults = false;
 MembraneCapacity = 0.0;
 SynapseDissociationTC = 0.0;
 ExcMembraneResistance = 0.0;
 InhMembraneResistance = 0.0;
 ExcSynapseResistance = 0.0;
 InhSynapseResistance = 0.0;
 SynapseSecretionTC = 0.0;
 SynapseTypicalPulseDuration = 0.0;

 return true;
}

// ќбеспечивает сборку внутренней структуры объекта
// после настройки параметров
// Автоматически вызывает метод Reset() и выставляет Ready в true
// в случае успешной сборки
bool NPulseNeuron::ABuild(void)
{
 if(StructureBuildMode == 1)
 {
  bool res=BuildStructure(MembraneClassName, LTMembraneClassName, LTZoneClassName,
							ExcGeneratorClassName, InhGeneratorClassName,
							NumSomaMembraneParts, 1,
							NumDendriteMembraneParts, NumDendriteMembranePartsVec,
							1, 1);
  if(!res)
   return false;
 }
 else
 if(StructureBuildMode == 2)
 {
  bool res=BuildStructure(MembraneClassName, LTMembraneClassName, LTZoneClassName,
							ExcGeneratorClassName, InhGeneratorClassName,
							NumSomaMembraneParts, 2,
							NumDendriteMembraneParts, NumDendriteMembranePartsVec,
							1, 1);
  if(!res)
   return false;
 }

 OldNumDendrites=0;
 OldNumSoma=0;
 OldStructureBuildMode=0;

 if(!NPulseNeuronCommon::ABuild())
  return false;

 ApplyElementDefaults();
 return true;
}

// Сброс процесса счета.
bool NPulseNeuron::AReset(void)
{
 if(!NPulseNeuronCommon::AReset())
  return false;

 return true;
}

// Выполняет расчет этого объекта
bool NPulseNeuron::ACalculate(void)
{
 if(!NPulseNeuronCommon::ACalculate())
  return false;

 // Считаем суммарный выходной потеницал всех дендритов и участков сомы
 DendriticSumPotential(0,0)=0;
 SomaSumPotential(0,0)=0;

 int channel_divisor=1;
 UEPtr<NPulseLTZoneCommon> zone = dynamic_pointer_cast<NPulseLTZoneCommon>(LTZone);
 if(zone && zone->NumChannelsInGroup.GetData() > 0)
  channel_divisor = zone->NumChannelsInGroup.GetData();

 int full_ch_counter(0);
 for(size_t i=0;i<Soma.size();i++)
 {
  if(Soma[i])
  {
   int soma_ch_counter(0);
   for(size_t j=0;j<Soma[i]->GetNumChannels();j++)
   {
    DendriticSumPotential(0,0)+=Soma[i]->GetChannel(j)->SumChannelInput(0,0);
    SomaSumPotential(0,0)+=Soma[i]->GetChannel(j)->Output(0,0);
    ++soma_ch_counter;
   }
   full_ch_counter += soma_ch_counter;
  }
 }

 int div_coeff = full_ch_counter/channel_divisor;
 if(div_coeff > 0)
 {
  SomaSumPotential(0,0) /= div_coeff;
  DendriticSumPotential(0,0) /= div_coeff;
 }

 return true;
}


// Устанавливает компоненты в требуемый порядок расчета
void NPulseNeuron::UpdateComputationOrder(void)
{
 // Build and XML import can replace every membrane while keeping the parent.
 // Use the final sibling order for the public membrane index and for copies.
 auto refreshIndex=[this]() {
  Membranes.clear();
  for(int j=0;j<GetNumComponents();++j)
  {
   auto m=dynamic_pointer_cast<NPulseMembraneCommon>(GetComponentByIndex(j));
   if(m) Membranes.push_back(m.Get());
  }
 };
 int num_soma=NumSomaMembraneParts;
 if(StructureBuildMode==0)
 {
  // A manual graph defines its own computation order. Resolve its actual
  // soma nodes, since BuildStructure only populates Soma for automatic graphs.
  Soma.clear();
  for(int i=0;i<num_soma;++i)
  {
   auto m=dynamic_pointer_cast<NPulseMembraneCommon>(GetComponent(std::string("Soma")+sntoa(i+1),true));
   if(m) Soma.push_back(m);
  }
  refreshIndex();
  return;
 }
 int position = 0;
 // The order is derived from the owning learner, including after loading
 // XML, copying and growing a dendrite. Never rearrange a manual graph.
 const auto learner = dynamic_pointer_cast<NNeuronLearner>(GetOwner());
 const bool somaFirst = StructureBuildMode==2 && learner && learner->HistoricalCompatibility.GetData()!=0;
 auto placeSomas = [&](){
  for(int i=0;i<num_soma;++i)
   SetComponentPosition(std::string("Soma")+sntoa(i+1),position++);
 };
 if(somaFirst) placeSomas();
 for(int i=0;i<num_soma;i++)
 {
  if(StructureBuildMode == 2)
  {
   if(static_cast<size_t>(i)>=NumDendriteMembranePartsVec.size())
    continue;
   const int count=NumDendriteMembranePartsVec[i];
   for(int k=0;k<count;++k)
   {
    const int j=somaFirst ? k+1 : count-k;
    std::string dendrite_name=std::string("Dendrite")+sntoa(i+1)+std::string("_")+sntoa(j);
    SetComponentPosition(dendrite_name, position++);
   }
  }
  else
  if(StructureBuildMode == 1)
  {
   for(int j=NumDendriteMembraneParts;j>0;--j)
   {
    std::string dendrite_name=std::string("Dendrite")+sntoa(i+1)+std::string("_")+sntoa(j);
    SetComponentPosition(dendrite_name, position++);
   }
  }
 }

 if(!somaFirst) placeSomas();

 if(!LTMembraneClassName->empty())
  SetComponentPosition("LTMembrane", position++);

 if(GetLTZone())
  SetComponentPosition(GetLTZone()->GetName(), position++);
 refreshIndex();
}
// --------------------------

int NPulseNeuron::GetNumOfConnectedSynToPosCh(NPulseMembrane* membr)
{
  int temp=0;
  for(size_t i=0;i<membr->GetNumPosChannels();i++)
  {
   NPulseChannel *ch=dynamic_cast<NPulseChannel*>(membr->GetPosChannel(i));
   temp+=ch->NumConnectedSynapsis;
  }
  return temp;
}

int NPulseNeuron::GetNumOfConnectedSynToNegCh(NPulseMembrane* membr)
{
  int temp=0;
  for(size_t i=0;i<membr->GetNumNegChannels();i++)
  {
   NPulseChannel *ch=dynamic_cast<NPulseChannel*>(membr->GetNegChannel(i));
   temp+=ch->NumConnectedSynapsis;
  }
  return temp;
}

}
#endif
