/* ***********************************************************
@Copyright Alexander V. Bakhshiev, 2009.
E-mail:            alexab@ailab.ru
url:            http://ailab.ru
Version:        1.0.0

This file - part of the project: NMSDK

File License:        BSD License
Project License:    GNU GPLv3 License
See file license.txt for more information
*********************************************************** */
#ifndef NPULSE_LIBRARY_CPP
#define NPULSE_LIBRARY_CPP

#include "NPulseLibrary.h"
#include "NAxoneRelayChain.h"
#include "NArticleNeuron.h"
#include "NPulseSchedule.h"
#include "NPulseProfile.h"
#include "NPulseGridChannels.h"
#include "NPulseChannelV01.h"
#ifndef NMSDK_HISTORICAL_PULSE_GENERATOR
#include "NPulseGeneratorGrid.h"
#endif

namespace NMSDK {   

NPulseLibrary PulseLibrary;


	  /*
bool CreateNeuronLifeObject(UEPtr<NNeuronLife> &life, UStorage *storage)
{
 if(life || !storage)
  return false;

 life=static_pointer_cast<NNeuronLife>(storage->TakeObject("NEmptyNeuronLife"));
 if(!life)
  return false;

 UEPtr<NSum> sum=static_pointer_cast<NSum>(storage->TakeObject("NSum"));
 if(!sum)
  return false;

 sum->SetName("ExternalEnergyBonus");

 if(life->AddComponent(sum,&life->ExternalEnergyBonus) == ForbiddenId)
  return false;

 return true;
}         */


// --------------------------
// Конструкторы и деструкторы
// --------------------------
NPulseLibrary::NPulseLibrary(void)
 : ULibrary("PulseLibrary","1.0", GetGlobalVersion())
{
}
// --------------------------

// --------------------------
// Методы заполенения бибилиотеки
// --------------------------
// Заполняет массив ClassSamples готовыми экземплярами образцов и их именами.
// Не требуется предварительная очистка массива и уборка памяти.
void NPulseLibrary::CreateClassSamples(UStorage *storage)
{

 {
 UContainer *cont;

 cont=new NPulseRestSource;
 cont->SetName("Source");
 cont->Default();
 UploadClass("NPulseRestSource",cont);
 cont=new NPulseSynapseMidpoint;
 cont->SetName("Synapse");
 cont->Default();
 UploadClass("NPulseSynapseMidpoint",cont);
 cont=new NPulseSynapseEdges;
 cont->SetName("Synapse");
 cont->Default();
 UploadClass("NPulseSynapseEdges",cont);
 cont=new NPulseLTZoneProfile;
 cont->SetName("PulseLTZone");
 cont->Default();
 UploadClass("NPulseLTZoneProfile",cont);
 cont=new NPulseChannelCascade;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelCascade",cont);
 cont=new NPulseChannelProfile;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelProfile",cont);
 cont=new NPulseSynapseProfile;
 cont->SetName("Synapse");
 cont->Default();
 UploadClass("NPulseSynapseProfile",cont);
 cont=new NPulseChannelMidpoint;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelMidpoint",cont);
 cont=new NPulseChannelRestMidpoint;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelRestMidpoint",cont);
 cont=new NPulseLTZoneMidpoint;
 cont->SetName("PulseLTZone");
 cont->Default();
 UploadClass("NPulseLTZoneMidpoint",cont);
 cont=new NPulseChannelZeroStart;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelZeroStart",cont);
 cont=new NPulseChannelV01;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelV01",cont);
 cont=new NPulseChannelV01Midpoint;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelV01Midpoint",cont);
 cont=new NPulseChannelGrid;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelGrid",cont);
 cont=new NPulseChannelIaFGrid;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelIaFGrid",cont);
 cont=new NPulseLTZoneIaFGrid;
 cont->SetName("PulseLTZone");
 cont->Default();
 UploadClass("NPulseLTZoneIaFGrid",cont);

 cont=new NPulseSchedule;
 cont->SetName("PulseSchedule");
 cont->Default();
 UploadClass("NPulseSchedule",cont);

 cont=new NArticleNeuron;
 cont->SetName("ArticleNeuron");
 cont->Default();
 UploadClass("NArticleNeuron",cont);

 // Editable initial settings. The 2015 relay uses a filtered, zero-based
 // potential. Historical experiments provide their own physical parameters.
 auto article2015=new NArticleNeuron;
 article2015->Default();
 article2015->SetName("Article2015");
 article2015->ModelVariant=1;
 article2015->UseGeneratorInertia=true;
 article2015->PositiveRestPotential=1.;
 article2015->ThresholdOn=.0117;
 article2015->ThresholdOff=0.;
 article2015->Build();
 UploadClass("NArticleNeuron2015",article2015);

 // N01 / SimpleNeuronTest. Unit input/output levels represent the MDL
 // pulses of 100. The feedback gain restores their original amplitude.
 auto early=new NArticleNeuron;
 early->Default();
 early->SetName("ArticleN01");
 early->ModelVariant=2;
 early->Nd=4;
 early->UseGeneratorInertia=true;
 early->UsePresynapticInhibition=true;
 early->InhibitionCoeff=1.;
 early->SynapseResistance=1.;
 early->MembraneResistance=1.;
 early->FeedbackResistance=1.;
 early->MembraneCapacity=.1;
 early->DissociationTC=.1;
 early->PositiveRestPotential=100.;
 early->NegativeRestPotential=-100.;
 early->ThresholdOn=10.;
 early->ThresholdOff=0.;
 early->FeedbackCoefficient=100.;
 early->Build();
 UploadClass("NArticleNeuronN01",early);

 auto article2022=new NArticleNeuron;
 article2022->Default();
 article2022->SetName("Article2022");
 article2022->UsePresynapticInhibition=true;
 article2022->UseGeneratorInertia=true;
 article2022->Build();
 UploadClass("NArticleNeuron2022Table",article2022);

 cont=new NNet;
 cont->SetName("Net");
 cont->Default();
 UploadClass("NNet",cont);

 cont=new NModel;
 cont->SetName("Model");
 cont->Default();
 UploadClass("NModel",cont);

 cont=new NNeuron;
 cont->SetName("Neuron");
 cont->Default();
 UploadClass("NNeuron",cont);

 cont=new NSource;
 cont->SetName("Source");
 cont->Default();
 UploadClass("NSource",cont);

 cont=new NReceiver;
 cont->SetName("Receiver");
 cont->Default();
 UploadClass("NReceiver",cont);


 cont=new NMExtrapolator;
 cont->SetName("MExtrapolator");
 cont->Default();
 UploadClass("NMExtrapolator",cont);

 cont=new NSum;
 cont->SetName("Sum");
 cont->Default();
 UploadClass("NSum",cont);



  cont=new NPulseGenerator;
 cont->SetName("PGenerator");
 cont->Default();
 UploadClass("NPGenerator",cont);

 cont=new NConstGenerator;
 cont->SetName("CGenerator");
 cont->Default();
 UploadClass("NCGenerator",cont);

 cont=new NSinusGenerator;
 cont->SetName("SinusGenerator");
 cont->Default();
 UploadClass("NSinusGenerator",cont);

 cont=new NFileGenerator;
 cont->SetName("FileGenerator");
 cont->Default();
 UploadClass("NFileGenerator",cont);

 cont=new NPulseGeneratorTransit;
 cont->SetName("PGenerator");
 cont->Default();
 UploadClass("NPulseGeneratorTransit",cont);

#ifndef NMSDK_HISTORICAL_PULSE_GENERATOR
 cont=new NPulseGeneratorGrid;
 cont->SetName("PGeneratorGrid");
 cont->Default();
 UploadClass("NPulseGeneratorGrid",cont);
#endif

 cont=new NPulseGeneratorMulti;
 cont->SetName("PGeneratorMulti");
 cont->Default();
 UploadClass("NPulseGeneratorMulti",cont);

 cont=new NPattern;
 cont->SetName("Pattern");
 cont->Default();
 UploadClass("NPattern",cont);

 cont=new NPulseGeneratorDelay;
 cont->SetName("PGeneratorDelay");
 cont->Default();
 UploadClass("NPGeneratorDelay",cont);

 cont=new NPulseDelay;
 cont->SetName("PDelay");
 cont->Default();
 UploadClass("NPDelay",cont);



 cont=new NPulseLTZoneThreshold;
 cont->SetName("LTZone");
 cont->Default();
 UploadClass("NPulseLTZoneThreshold",cont);

 cont=new NPulseLTZoneThreshold;
 cont->SetName("LTZone");
 cont->Default();
 {
  NPulseLTZoneThreshold *ltzonet=dynamic_cast<NPulseLTZoneThreshold *>(cont);
  ltzonet->Threshold=-0.055;
  ltzonet->ThresholdOff=-0.1;
 }
 UploadClass("NPulseLTZoneThresholdBio",cont);

 cont=new NPulseLTZoneThreshold;
 cont->SetName("LTZone");
 cont->Default();
 {
  NPulseLTZoneThreshold *ltzonet=dynamic_cast<NPulseLTZoneThreshold *>(cont);
  ltzonet->Threshold=-0.055;
  ltzonet->ThresholdOff=-0.07;
 }
 UploadClass("NPulseLTZoneThresholdBio2",cont);

 cont=new NPulseLTZone;
 cont->SetName("LTZone");
 cont->Default();
 UploadClass("NPLTZone",cont);

 cont=new NContinuesLTZone;
 cont->SetName("CLTZone");
 cont->Default();
 UploadClass("NCLTZone",cont);

 cont=new NPulseSimpleLTZone;
 cont->SetName("LTZone");
 cont->Default();
 UploadClass("NPSimpleLTZone",cont);

 cont=new NContinuesSimpleLTZone;
 cont->SetName("CLTZone");
 cont->Default();
 UploadClass("NCSimpleLTZone",cont);

 // Axons base/delay after LTZone; Segment/Chain registered later after NPMembraneBio + PosCGenerator
 cont=new NAperiodicLink;
 cont->SetName("AperiodicLink");
 cont->Default();
 UploadClass("NAperiodicLink",cont);

 cont=new NAxoneCommon;
 cont->SetName("AxoneCommon");
 cont->Default();
 UploadClass("NAxoneCommon",cont);

 cont=new NAxoneDelay;
 cont->SetName("AxoneDelay");
 cont->Default();
 UploadClass("NAxoneDelay",cont);

 cont=new NPulseChannel;
 cont->SetName("PChannel");
 cont->Default();
 UploadClass("NPChannel",cont);

 cont=new NPulseSynapse;
 cont->SetName("PSynapse");
 cont->Default();
 UploadClass("NPSynapse",cont);

 NPulseSynapse *syn=dynamic_pointer_cast<NPulseSynapse>(dynamic_cast<UStorage*>(storage)->TakeObject("NPSynapse"));
 syn->Resistance=2e7*4.3;
 syn->DissociationTC=0.005;
 UploadClass("NPSynapseBio",syn);

 // Presynaptic-inhibition Bio variants (peak-normalized C=4k/R); same R/DissociationTC as Bio
 {
  const double preinh_ks[] = {
   0.5, 1.0, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 10.0, 1.8, 2.1, 2.2,
   2.4, 2.6, 2.7};
  const char *preinh_syn_names[] = {
   "NPSynapseBioPreinh0_5", "NPSynapseBioPreinh", "NPSynapseBioPreinh2_0",
   "NPSynapseBioPreinh2_5", "NPSynapseBioPreinh3_0", "NPSynapseBioPreinh4_0",
   "NPSynapseBioPreinh5_0", "NPSynapseBioPreinh6_0", "NPSynapseBioPreinh10_0",
   "NPSynapseBioPreinh1_8", "NPSynapseBioPreinh2_1", "NPSynapseBioPreinh2_2",
   "NPSynapseBioPreinh2_4", "NPSynapseBioPreinh2_6", "NPSynapseBioPreinh2_7"};
  const int preinh_n = int(sizeof(preinh_ks) / sizeof(preinh_ks[0]));
  for(int pi = 0; pi < preinh_n; ++pi)
  {
   syn=dynamic_pointer_cast<NPulseSynapse>(dynamic_cast<UStorage*>(storage)->TakeObject("NPSynapseBio"));
   syn->UsePresynapticInhibition = true;
   syn->InhibitionCoeff = preinh_ks[pi];
   syn->Resistance = syn->Resistance.GetData();
   UploadClass(preinh_syn_names[pi], syn);
  }
 }

 syn=dynamic_pointer_cast<NPulseSynapse>(dynamic_cast<UStorage*>(storage)->TakeObject("NPSynapse"));
 syn->Resistance=86000000;
 syn->DissociationTC=0.005;
 UploadClass("NPSynapseBio2",syn);

 cont=new NPulseSynChannel;
 cont->SetName("PChannel");
 cont->Default();
 UploadClass("NPSynChannel",cont);

 cont=new NContinuesSynChannel;
 cont->SetName("CChannel");
 cont->Default();
 UploadClass("NCSynChannel",cont);

 cont=new NPulseHebbSynapse;
 cont->SetName("Synapse");
 cont->Default();
 UploadClass("NPHebbSynapse",cont);

 UEPtr<NPulseChannel> ch, ch_pos, ch_neg;
 
 // Регистрация NPNeuronChannel как конфигурационного варианта NPChannel
 // для использования в LT-мембранах новых нейронов
 ch=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch->SetName("PChannel");
 ch->Default();
 // Параметры идентичны NPChannel, но зарегистрирован как отдельный класс
 // для использования в InhChannel и ExcChannel новых нейронов
 UploadClass("NPNeuronChannel",ch);
 
 // Модели ионного механизма обычных участков мембраны
 ch_pos=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch_pos->SetName("ExcChannel");
 ch_pos->Type=-1;
 UploadClass("NPExcChannel",ch_pos);

 ch_neg=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch_neg->SetName("InhChannel");
 ch_neg->Type=1;
 UploadClass("NPInhChannel",ch_neg);

 ch_pos=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch_pos->SetName("ExcChannel");
 ch_pos->Type=-1;
 ch_pos->FBResistance=1e7;
 UploadClass("NPExcChannelBio",ch_pos);

 ch_pos=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch_pos->SetName("ExcChannel");
 ch_pos->Type=-1;
 ch_pos->FBResistance=3000000;
 ch_pos->Resistance=16000000;
 ch_pos->RestingResistance=3000000;
 ch_pos->Capacity = 2.5e-10;

 UploadClass("NPExcChannelBio2",ch_pos);

 ch_neg=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch_neg->SetName("InhChannel");
 ch_neg->Type=1;
 ch_neg->FBResistance=1e7;
 UploadClass("NPInhChannelBio",ch_neg);

 ch_neg=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch_neg->SetName("InhChannel");
 ch_neg->Type=1;
 ch_neg->FBResistance=3000000;
 ch_neg->Resistance=16000000;
 ch_neg->RestingResistance=3000000;
 ch_neg->Capacity = 2.5e-10;
 UploadClass("NPInhChannelBio2",ch_neg);


 ch_pos=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPSynChannel"));
 ch_pos->SetName("ExcChannel");
 ch_pos->Type=-1;
 UploadClass("NPSynExcChannel",ch_pos);

 ch_neg=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPSynChannel"));
 ch_neg->SetName("InhChannel");
 ch_neg->Type=1;
 UploadClass("NPSynInhChannel",ch_neg);

 ch_pos=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NCSynChannel"));
 ch_pos->SetName("ExcChannel");
 ch_pos->Type=-1;
 UploadClass("NCSynExcChannel",ch_pos);

 ch_neg=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NCSynChannel"));
 ch_neg->SetName("InhChannel");
 ch_neg->Type=1;
 UploadClass("NCSynInhChannel",ch_neg);

 // Модели ионного механизма низкопороговой зоны
 ch=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPChannel"));
 ch->Capacity=1e-8;
 ch->RestingResistance=1e6;
 ch->SetName("PChannel");
 UploadClass("NPLTChannel",ch);

 ch_pos=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPLTChannel"));
 ch_pos->SetName("ExcChannel");
 ch_pos->Type=-1;
 UploadClass("NPLTExcChannel",ch_pos);

 ch_neg=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPLTChannel"));
 ch_neg->SetName("InhChannel");
 ch_neg->Type=1;
 UploadClass("NPLTInhChannel",ch_neg);

 ch=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPSynChannel"));
 ch->Capacity=1e-8;
 ch->RestingResistance=1e6;
 ch->SetName("PChannel");
 UploadClass("NPLTSynChannel",ch);

 ch_pos=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPLTSynChannel"));
 ch_pos->SetName("ExcChannel");
 ch_pos->Type=-1;
 UploadClass("NPLTSynExcChannel",ch_pos);

 ch_neg=dynamic_pointer_cast<NPulseChannel>(dynamic_cast<UStorage*>(storage)->TakeObject("NPLTSynChannel"));
 ch_neg->SetName("InhChannel");
 ch_neg->Type=1;
 UploadClass("NPLTSynInhChannel",ch_neg);

 // Классические участки мембраны
 UEPtr<NPulseMembrane> membr;
 cont=new NPulseMembrane;
 cont->SetName("PMembrane");
 cont->Default();
 UploadClass("NPMembrane",cont);

 // Регистрация NPNeuronMembrane как конфигурационного варианта NPMembrane
 // для стандартных нейронов (обратная совместимость со старыми конфигурациями)
 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->Default();
 // Используем стандартные каналы по умолчанию (NPExcChannel, NPInhChannel)
 // Параметры идентичны NPMembrane, но зарегистрирован как отдельный класс
 UploadClass("NPNeuronMembrane",membr);

 // Регистрация NPNewNeuronMembrane как конфигурационного варианта NPMembrane
 // для новых нейронов (NNewSPNeuron, NNewLPNeuron и др.)
 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->Default();
 // Параметры идентичны NPMembrane, но зарегистрирован как отдельный класс
 // для использования в новых нейронах
 UploadClass("NPNewNeuronMembrane",membr);

 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->ExcChannelClassName="NPExcChannelBio";
 membr->SynapseClassName="NPSynapseBio";
 membr->InhChannelClassName="NPInhChannelBio";
 UploadClass("NPMembraneBio",membr);

 {
  const char *preinh_syn_names[] = {
   "NPSynapseBioPreinh0_5", "NPSynapseBioPreinh", "NPSynapseBioPreinh2_0",
   "NPSynapseBioPreinh2_5", "NPSynapseBioPreinh3_0", "NPSynapseBioPreinh4_0",
   "NPSynapseBioPreinh5_0", "NPSynapseBioPreinh6_0", "NPSynapseBioPreinh10_0",
   "NPSynapseBioPreinh1_8", "NPSynapseBioPreinh2_1", "NPSynapseBioPreinh2_2",
   "NPSynapseBioPreinh2_4", "NPSynapseBioPreinh2_6", "NPSynapseBioPreinh2_7"};
  const char *preinh_mem_names[] = {
   "NPMembraneBioPreinh0_5", "NPMembraneBioPreinh", "NPMembraneBioPreinh2_0",
   "NPMembraneBioPreinh2_5", "NPMembraneBioPreinh3_0", "NPMembraneBioPreinh4_0",
   "NPMembraneBioPreinh5_0", "NPMembraneBioPreinh6_0", "NPMembraneBioPreinh10_0",
   "NPMembraneBioPreinh1_8", "NPMembraneBioPreinh2_1", "NPMembraneBioPreinh2_2",
   "NPMembraneBioPreinh2_4", "NPMembraneBioPreinh2_6", "NPMembraneBioPreinh2_7"};
  const int preinh_n = int(sizeof(preinh_syn_names) / sizeof(preinh_syn_names[0]));
  for(int pi = 0; pi < preinh_n; ++pi)
  {
   membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembraneBio"));
   membr->SynapseClassName = preinh_syn_names[pi];
   UploadClass(preinh_mem_names[pi], membr);
  }
 }

 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->ExcChannelClassName="NPExcChannelBio2";
 membr->SynapseClassName="NPSynapseBio2";
 membr->InhChannelClassName="NPInhChannelBio2";
 membr->FeedbackGain = 0.02;
 UploadClass("NPMembraneBio2",membr);

 // Участки мембраны низкопороговой зоны
 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("LTMembrane");
 membr->ExcChannelClassName="NPLTExcChannel";
 membr->InhChannelClassName="NPLTInhChannel";
 UploadClass("NPLTZoneNeuronMembrane",membr);

 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->ExcChannelClassName="NPLTSynExcChannel";
 membr->InhChannelClassName="NPLTSynInhChannel";
 UploadClass("NPLTZoneSynNeuronMembrane",membr);

 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->ExcChannelClassName="NPSynExcChannel";
 membr->InhChannelClassName="NPSynInhChannel";
 UploadClass("NPSynNeuronMembrane",membr);

 // Участок мембраны непрерывного нейрона
 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->ExcChannelClassName="NCSynExcChannel";
 membr->InhChannelClassName="NCSynInhChannel";
 UploadClass("NCSynNeuronMembrane",membr);

 // Формируем синапсы хебба и участки мембраны с ними
 membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->Default();
 membr->SynapseClassName="NPHebbSynapse";
 membr->Build();
 UploadClass("NPNeuronHebbMembrane",membr);

 cont=new NEyeMuscle;
 cont->SetName("EyeMuscle");
 cont->Default();
 UploadClass("NEyeMuscle",cont);

 cont=new NMuscle;
 cont->SetName("Muscle");
 cont->Default();
 UploadClass("NMuscle",cont);

 cont=new NPac;
 cont->SetName("Pac");
 cont->Default();
 UploadClass("NPac",cont);

 cont=new NReceptor;
 cont->SetName("Receptor");
 cont->Default();
 UploadClass("NReceptor",cont);

 cont=new NCPac;
 cont->SetName("Pac");
 cont->Default();
 dynamic_pointer_cast<NCPac>(UEPtr<UContainer>(cont))->TCMode=0;
 UploadClass("NCPac",cont);

 // Содержимое старой библиотеки PulseItemsLibrary
 cont=dynamic_pointer_cast<UContainer>(dynamic_cast<UStorage*>(storage)->TakeObject("NCGenerator"));
 cont->SetName("PNeuronNegCGenerator");
 dynamic_cast<NConstGenerator*>(cont)->Amplitude=-1;
 UploadClass("NPNeuronNegCGenerator",cont);

 cont=dynamic_pointer_cast<UContainer>(dynamic_cast<UStorage*>(storage)->TakeObject("NCGenerator"));
 cont->SetName("PNeuronPosCGenerator");
 dynamic_cast<NConstGenerator*>(cont)->Amplitude=1;
 UploadClass("NPNeuronPosCGenerator",cont);

 // Regenerative axon segment/chain need NPMembraneBio + PosCGenerator (UploadClass calls Build)
 cont=new NAxoneSegment;
 cont->SetName("AxoneSegment");
 cont->Default();
 UploadClass("NAxoneSegment",cont);

 cont=new NAxoneChain;
 cont->SetName("AxoneChain");
 cont->Default();
 UploadClass("NAxoneChain",cont);

 cont=new NAxoneChainAndDelay;
 cont->SetName("AxoneChainAndDelay");
 cont->Default();
 UploadClass("NAxoneChainAndDelay",cont);

 cont=new NAxoneTreeChain;
 cont->SetName("AxoneTreeChain");
 cont->Default();
 UploadClass("NAxoneTreeChain",cont);

 cont=dynamic_pointer_cast<UContainer>(dynamic_cast<UStorage*>(storage)->TakeObject("NCGenerator"));
 cont->SetName("PNeuronNegCGenerator");
 dynamic_cast<NConstGenerator*>(cont)->Amplitude=-2;
 UploadClass("NCNeuronNegCGenerator",cont);

 cont=dynamic_pointer_cast<UContainer>(dynamic_cast<UStorage*>(storage)->TakeObject("NCGenerator"));
 cont->SetName("PNeuronPosCGenerator");
 dynamic_cast<NConstGenerator*>(cont)->Amplitude=2;
 UploadClass("NCNeuronPosCGenerator",cont);

 cont=dynamic_pointer_cast<UContainer>(dynamic_cast<UStorage*>(storage)->TakeObject("NCGenerator"));
 cont->SetName("NegGenerator");
 dynamic_cast<NConstGenerator*>(cont)->Amplitude=-1;
 UploadClass("NPNeuronNegCGeneratorBio",cont);

 cont=dynamic_pointer_cast<UContainer>(dynamic_cast<UStorage*>(storage)->TakeObject("NCGenerator"));
 cont->SetName("PosGenerator");
 dynamic_cast<NConstGenerator*>(cont)->Amplitude=0.93;
 UploadClass("NPNeuronPosCGeneratorBio",cont);

 cont=dynamic_pointer_cast<UContainer>(dynamic_cast<UStorage*>(storage)->TakeObject("NCGenerator"));
 cont->SetName("PNeuronPosCGenerator");
 dynamic_cast<NConstGenerator*>(cont)->Amplitude=-70e-3;
 UploadClass("NPNeuronPosCGeneratorCable",cont);

 cont=new NPulseNeuron;
 cont->SetName("PNeuron");
 cont->Default();
 UploadClass("NPNeuron",cont);

 cont=new NPulseNeuron;
 cont->SetName("PHebbNeuron");
 cont->Default();
 dynamic_cast<NPulseNeuron*>(cont)->MembraneClassName="NPNeuronHebbMembrane";
 UploadClass("NPHebbNeuron",cont);

 cont=new NPulseNeuron;
 cont->Default();
 dynamic_cast<NPulseNeuron*>(cont)->MembraneClassName="NCSynNeuronMembrane";
 dynamic_cast<NPulseNeuron*>(cont)->LTMembraneClassName="";
 dynamic_cast<NPulseNeuron*>(cont)->LTZoneClassName="NCLTZone";
 dynamic_cast<NPulseNeuron*>(cont)->ExcGeneratorClassName="NCNeuronNegCGenerator";
 dynamic_cast<NPulseNeuron*>(cont)->InhGeneratorClassName="NCNeuronPosCGenerator";
 cont->SetName("CNeuron");
 UploadClass("NCNeuron",cont);


/* cont=new NPulseLifeNeuron("PLifeNeuron");
 cont->Default();
 UploadClass("NPLifeNeuron",cont);
  */
 cont=new NAfferentNeuron;
 cont->SetName("AfferentNeuron");
 cont->Default();
 UploadClass("NAfferentNeuron",cont);

 cont=new NPulseSynapseStdp;
 cont->SetName("SynapseStdp");
 cont->Default();
 UploadClass("NPulseSynapseStdp",cont);


  cont=new NPulseChannelIzhikevich;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelIzhikevich",cont);

 cont=new NPulseSynapse;
 cont->SetName("Synapse");
 cont->Default();
 static_cast<NPulseSynapse*>(cont)->SecretionTC=0.001;
 static_cast<NPulseSynapse*>(cont)->DissociationTC=0.005;
 static_cast<NPulseSynapse*>(cont)->UsePresynapticInhibition=false;
 static_cast<NPulseSynapse*>(cont)->Resistance=86000000;
 UploadClass("NSynapseIaF",cont);

 cont=new NPulseSynapse;
 cont->SetName("Synapse");
 cont->Default();
 static_cast<NPulseSynapse*>(cont)->SecretionTC=0.001;
 static_cast<NPulseSynapse*>(cont)->DissociationTC=0.005;
 static_cast<NPulseSynapse*>(cont)->UsePresynapticInhibition=false;
 static_cast<NPulseSynapse*>(cont)->Resistance=86000000;
 UploadClass("NSynapseCable",cont);

 cont=new NPulseSynapse;
 cont->SetName("Synapse");
 cont->Default();
 static_cast<NPulseSynapse*>(cont)->SecretionTC=0.001;
 static_cast<NPulseSynapse*>(cont)->DissociationTC=0.005;
 static_cast<NPulseSynapse*>(cont)->UsePresynapticInhibition=false;
 static_cast<NPulseSynapse*>(cont)->Resistance=86000000;
 UploadClass("NSynapseCableMulti",cont);

 cont=new NPulseChannelIaF;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelIaF",cont);

 cont=new NPulseLTZoneThreshold;
 cont->SetName("PulseLTZone");
 cont->Default();
 dynamic_cast<NLTZone*>(cont)->Threshold=30;
 UploadClass("NPulseLTZoneIzhikevich",cont);

 cont=new NPulseLTZoneThreshold;
 cont->SetName("PulseLTZone");
 cont->Default();
 dynamic_cast<NPulseLTZoneThreshold*>(cont)->Threshold=-0.055;
 dynamic_cast<NPulseLTZoneThreshold*>(cont)->ThresholdOff=-0.07;
 static_cast<NPulseLTZoneThreshold*>(cont)->NumChannelsInGroup=1;
 UploadClass("NPulseLTZoneIaF",cont);

 cont=new NPulseLTZoneThreshold;
 cont->SetName("PulseLTZone");
 cont->Default();
 dynamic_cast<NPulseLTZoneThreshold*>(cont)->Threshold=-0.055;
 dynamic_cast<NPulseLTZoneThreshold*>(cont)->ThresholdOff=-0.07;
 static_cast<NPulseLTZoneThreshold*>(cont)->NumChannelsInGroup=1;
 UploadClass("NPulseLTZoneCable",cont);

 cont=new NPulseMembrane;
 cont->Default();
 cont->SetName("PulseMembrane");
 dynamic_cast<NPulseMembrane*>(cont)->ExcChannelClassName="NPulseChannelIzhikevich";
 dynamic_cast<NPulseMembrane*>(cont)->InhChannelClassName="";
 dynamic_cast<NPulseMembrane*>(cont)->SynapseClassName="NPulseSynapseStdp";
 cont->Build();
 UploadClass("NPulseMembraneIzhikevich",cont);

 cont=new NPulseMembrane;
 cont->Default();
 cont->SetName("PulseMembrane");
 dynamic_cast<NPulseMembrane*>(cont)->ExcChannelClassName="NPulseChannelIaF";
 dynamic_cast<NPulseMembrane*>(cont)->InhChannelClassName="";
 dynamic_cast<NPulseMembrane*>(cont)->SynapseClassName="NSynapseIaF";
 cont->Build();
 UploadClass("NPulseMembraneIaF",cont);


 cont=new NPulseChannelCable;
 cont->SetName("Channel");
 cont->Default();
 //dynamic_cast<NPulseChannelCable*>(cont)->CalcMode = true;
 //dynamic_cast<NPulseChannelCable*>(cont)->Cm = 1.0e-9;
 //dynamic_cast<NPulseChannelCable*>(cont)->CompartmentR = 1;
 //dynamic_cast<NPulseChannelCable*>(cont)->D = 0.00002;
 //dynamic_cast<NPulseChannelCable*>(cont)->EL = -0.07;
 //dynamic_cast<NPulseChannelCable*>(cont)->ModelMaxLength = 0.0002;
 //dynamic_cast<NPulseChannelCable*>(cont)->Ri = 100000;
 //dynamic_cast<NPulseChannelCable*>(cont)->Rm = 1000;
 //dynamic_cast<NPulseChannelCable*>(cont)->SynapticR = 1.0;
// dynamic_cast<NPulseChannelCable*>(cont)->dt = 1.0e-8;
 //dynamic_cast<NPulseChannelCable*>(cont)->dx = 1.0e-5;
 UploadClass("NPulseChannelCable",cont);

 cont=new NPulseChannelCable;
 cont->SetName("Channel");
 cont->Default();
 UploadClass("NPulseChannelCableMulti",cont);

 cont=new NPulseMembrane;
 cont->Default();
 cont->SetName("PulseMembrane");
 dynamic_cast<NPulseMembrane*>(cont)->ExcChannelClassName="NPulseChannelCable";
 dynamic_cast<NPulseMembrane*>(cont)->InhChannelClassName="";
 dynamic_cast<NPulseMembrane*>(cont)->SynapseClassName="NSynapseCable";
 dynamic_cast<NPulseMembrane*>(cont)->FeedbackGain=0.7;
 cont->Build();
 UploadClass("NPulseMembraneCable",cont);

 cont=new NPulseMembrane;
 cont->Default();
 cont->SetName("PulseMembrane");
 dynamic_cast<NPulseMembrane*>(cont)->ExcChannelClassName="NPulseChannelCableMulti";
 dynamic_cast<NPulseMembrane*>(cont)->InhChannelClassName="";
 dynamic_cast<NPulseMembrane*>(cont)->SynapseClassName="NSynapseCableMulti";
 dynamic_cast<NPulseMembrane*>(cont)->FeedbackGain=0.7;
 cont->Build();
 UploadClass("NPulseMembraneCableMulti",cont);

 cont=new NSynapseTrainerStdp;
 cont->SetName("Trainer");
 cont->Default();
 UploadClass("NSynapseTrainerStdp",cont);

 cont=new NSynapseTrainerStdpTD;
 cont->SetName("TrainerTD");
 cont->Default();
 UploadClass("NSynapseTrainerStdpTD",cont);

 cont=new NSynapseTrainerStdpWD;
 cont->SetName("TrainerWD");
 cont->Default();
 UploadClass("NSynapseTrainerStdpWD",cont);

 cont=new NSynapseTrainerStdpLobov;
 cont->SetName("TrainerLobov");
 cont->Default();
 UploadClass("NSynapseTrainerStdpLobov",cont);

 cont=new NSynapseTrainerStdpClassicDiscrete;
 cont->SetName("TrainerClassicDiscrete");
 cont->Default();
 UploadClass("NSynapseTrainerStdpClassicDiscrete",cont);

 cont=new NSynapseTrainerStdpClassicIntegrated;
 cont->SetName("TrainerClassicIntegrated");
 cont->Default();
 UploadClass("NSynapseTrainerStdpClassicIntegrated",cont);

 cont=new NSynapseTrainerStdpTriplet;
 cont->SetName("TrainerTriplet");
 cont->Default();
 UploadClass("NSynapseTrainerStdpTriplet",cont);

 cont=new NSynapseTrainerStdpMirror;
 cont->SetName("TrainerMirror");
 cont->Default();
 UploadClass("NSynapseTrainerStdpMirror",cont);

 cont=new NSynapseTrainerStdpProbabilistic;
 cont->SetName("TrainerProbabilistic");
 cont->Default();
 UploadClass("NSynapseTrainerStdpProbabilistic",cont);

 cont=new NSynapseTrainerStdpStable;
 cont->SetName("TrainerStable");
 cont->Default();
 UploadClass("NSynapseTrainerStdpStable",cont);


 UEPtr<NPulseSynapse> sinStdp=dynamic_pointer_cast<NPulseSynapse>(storage->TakeObject("NPSynapse"));
 sinStdp->TrainerClassName="NSynapseTrainerStdp";
 UploadClass("NPSynapseStdp",sinStdp);

 UEPtr<NPulseMembrane> mem=dynamic_pointer_cast<NPulseMembrane>(storage->TakeObject("NPulseMembraneIaF"));
 mem->SynapseClassName="NPSynapseStdp";
 mem->Build();
 UploadClass("NPulseMembraneIaFStdp",mem);

 cont=new NIntegrateAndFireNeuron;
 cont->SetName("PulseIntegrateAndFireNeuron");
 cont->Default();
 UploadClass("NIntegrateAndFireNeuron",cont);

 cont=new NSynapseStdp;
 cont->SetName("SynapseStdp");
 cont->Default();
 UploadClass("NSynapseStdp",cont);

 cont=new NSynapseClassic;
 cont->SetName("Synapse");
 cont->Default();
 UploadClass("NSynapseClassic",cont);

 cont=new NSynapseClassicSlv;
 cont->SetName("Synapse");
 cont->Default();
 UploadClass("NSynapseClassicSlv",cont);

 UEPtr<NPulseNeuron> n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->Default();
 n->MembraneClassName="NPulseMembraneIzhikevich";
 n->LTMembraneClassName="";
 n->LTZoneClassName="NPulseLTZoneIzhikevich";
 n->ExcGeneratorClassName="";
 n->InhGeneratorClassName="";
 n->NumSomaMembraneParts=1;
 n->SetName("IzhikevichNeuron");
 n->Build();
 UploadClass("NPulseNeuronIzhikevich",n);

 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->Default();
 n->MembraneClassName="NPulseMembraneIaF";
 n->LTMembraneClassName="";
 n->LTZoneClassName="NPulseLTZoneIaF";
 n->ExcGeneratorClassName="";
 n->InhGeneratorClassName="";
 n->NumSomaMembraneParts=1;
 n->SetName("IaFNeuron");
 n->Build();
 UploadClass("NPulseNeuronIaF",n);

 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPulseNeuronIaF"));
 n->MembraneClassName="NPulseMembraneIaFStdp";
 n->Build();
 UploadClass("NPulseNeuronIaFStdp",n);

 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->Default();
 n->MembraneClassName="NPulseMembraneCable";
 n->LTMembraneClassName="";
 n->LTZoneClassName="NPulseLTZoneCable";
 n->ExcGeneratorClassName="";
 n->InhGeneratorClassName="NPNeuronPosCGeneratorCable";
 n->NumSomaMembraneParts=1;
 n->SetName("CableNeuron");
 n->Build();
 UploadClass("NPulseNeuronCable",n);

 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->Default();
 n->MembraneClassName="NPulseMembraneCableMulti";
 n->LTMembraneClassName="";
 n->LTZoneClassName="NPulseLTZoneCable";
 n->ExcGeneratorClassName="";
 n->InhGeneratorClassName="NPNeuronPosCGeneratorCable";
 n->NumSomaMembraneParts=1;
 n->SetName("CableNeuron");
 n->Build();
 UploadClass("NPulseNeuronCableMulti",n);


/*
 cont=new NPulseHebbLifeSynapse;
 cont->SetName("Synapse");
 cont->Default();
 UploadClass("NPHebbLifeSynapse",cont);

 cont=new NNeuronLife;
 cont->SetName("NeuronLife");
 cont->Default();
 UploadClass("NNeuronLife",cont);

 cont=new NLifeNet;
 cont->SetName("LifeNet");
 cont->Default();
 UploadClass("NLifeNet",cont);

 // Формируем синапсы хебба и участки мембраны с ними
 UEPtr<NPulseMembrane> membr=dynamic_pointer_cast<NPulseMembrane>(dynamic_cast<UStorage*>(storage)->TakeObject("NPMembrane"));
 membr->SetName("PMembrane");
 membr->Default();
 membr->SynapseClassName="NPHebbLifeSynapse";
 membr->Build();
 UploadClass("NPNeuronHebbLifeMembrane",membr);

 cont=new NPulseLifeNeuron;
 cont->SetName("PLifeNeuron");
 cont->Default();
 dynamic_cast<NPulseNeuron*>(cont)->MembraneClassName="NPNeuronHebbLifeMembrane";
 UploadClass("NPLifeNeuron",cont);
*/
	/*
 UEPtr<NNeuronLife> life;
 if(CreateNeuronLifeObject(life,dynamic_cast<UStorage*>(storage)))
 {
  life->Default();
  UploadClass("NNeuronLife",life);
 }           */

 }

{
 UEPtr<UContainer> cont;

 // Классический афферентный нейрон
 UEPtr<NAfferentNeuron> an=dynamic_pointer_cast<NAfferentNeuron>(storage->TakeObject("NAfferentNeuron"));
 an->StructureBuildMode=1;
 an->Build();
 UploadClass("NSAfferentNeuron",an);

 // Классический афферентный нейрона с непрерывным выходом
 an=dynamic_pointer_cast<NAfferentNeuron>(storage->TakeObject("NAfferentNeuron"));
 an->MembraneClassName="NCSynNeuronMembrane";
 an->LTZoneClassName="NCLTZone";
 an->ExcGeneratorClassName="NCNeuronNegCGenerator";
 an->StructureBuildMode=1;
 an->Build();
 UEPtr<NReceptor> receptor=dynamic_pointer_cast<NReceptor>(an->GetComponent("Receptor"));
 if(receptor)
 {
  receptor->ExpCoeff=100;
  receptor->Gain=2;
  receptor->SumCoeff=2;
  receptor->MaxOutputRange=1;
  receptor->OutputAdaptationMode=4;
  receptor->InputAdaptationMode=0;
 }
 UploadClass("NContinuesSAfferentNeuron",an);

 // Простой афферентный нейрон
 an=dynamic_pointer_cast<NAfferentNeuron>(storage->TakeObject("NAfferentNeuron"));
 an->LTZoneClassName="NPSimpleLTZone";
 an->StructureBuildMode=2;
 an->Build();
 receptor=dynamic_pointer_cast<NReceptor>(an->GetComponent("Receptor"));
 if(receptor)
 {
  receptor->ExpCoeff=10e-5;
  receptor->Gain=1;
  receptor->SumCoeff=2;
  receptor->MaxOutputRange=100;
  receptor->OutputAdaptationMode=0;
  receptor->InputAdaptationMode=0;
 }
 UploadClass("NSimpleAfferentNeuron",an);

 // Простой афферентный нейрона с непрерывным выходом
 an=dynamic_pointer_cast<NAfferentNeuron>(storage->TakeObject("NAfferentNeuron"));
 an->LTZoneClassName="NCSimpleLTZone";
 an->StructureBuildMode=2;
 an->Build();
 receptor=dynamic_pointer_cast<NReceptor>(an->GetComponent("Receptor"));
 if(receptor)
 {
  receptor->ExpCoeff=100;
  receptor->Gain=2;
  receptor->SumCoeff=2;
  receptor->MaxOutputRange=1;
  receptor->OutputAdaptationMode=4;
  receptor->InputAdaptationMode=0;
 }
 UploadClass("NContinuesSimpleAfferentNeuron",an);

 // Создаем мелкий нейрон
 UEPtr<NPulseNeuron> n;
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->Build();
 UploadClass("NSPNeuron",n);

 // Создаем крупный нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->NumSomaMembraneParts=3;
 n->Build();
 UploadClass("NLPNeuron",n);

 // Создаем мотонейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->NumSomaMembraneParts=3;
 n->SetName("Motoneuron");
 n->Build();
 UploadClass("NMotoneuron",n);

 // Создаем клетку Реншоу
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->NumSomaMembraneParts=1;
 n->SetName("RenshowCell");
 n->Build();
 UploadClass("NRenshowCell",n);

 // Нейроны с оптимизированными синапсами
 // Создаем мелкий нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=1;
 n->Build();
 UploadClass("NSynSPNeuron",n);

 // Создаем крупный нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=3;
 n->Build();
 UploadClass("NSynLPNeuron",n);

 // Создаем мотонейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=3;
 n->SetName("Motoneuron");
 n->Build();
 UploadClass("NSynMotoneuron",n);

 // Создаем клетку реншоу
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=1;
 n->SetName("RenshowCell");
 n->Build();
 UploadClass("NSynRenshowCell",n);

 // Создаем мелкий нейрон с синапсами хебба
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPHebbNeuron"));
 n->LTMembraneClassName="";
 n->NumSomaMembraneParts=1;
 n->Build();
 UploadClass("NSPHebbNeuron",n);

 // Создаем крупный нейрон с синапсами хебба
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPHebbNeuron"));
 n->LTMembraneClassName="";
 n->NumSomaMembraneParts=3;
 n->Build();
 UploadClass("NLPHebbNeuron",n);

 // ============================================================================
 // Новые нейроны
 // ----------------------------------------------------------------------------
 // Создаем мелкий нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->NumSomaMembraneParts=1;
 n->Build();
 UploadClass("NNewSPNeuron",n);

 // Создаем крупный нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->NumSomaMembraneParts=3;
 n->Build();
 UploadClass("NNewLPNeuron",n);

 // Создаем мотонейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->NumSomaMembraneParts=3;
 n->SetName("Motoneuron");
 n->Build();
 UploadClass("NNewMotoneuron",n);

 // Создаем клетку реншоу
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->NumSomaMembraneParts=1;
 n->SetName("RenshowCell");
 n->Build();
 UploadClass("NNewRenshowCell",n);

 // Нейроны с оптимизированными синапсами
 // Создаем мелкий нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=1;
 n->Build();
 UploadClass("NNewSynSPNeuron",n);

 // Создаем крупный нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=3;
 n->Build();
 UploadClass("NNewSynLPNeuron",n);

 // Создаем мотонейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=3;
 n->SetName("Motoneuron");
 n->Build();
 UploadClass("NNewSynMotoneuron",n);

 // Создаем клетку реншоу
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->MembraneClassName="NPSynNeuronMembrane";
 n->NumSomaMembraneParts=1;
 n->SetName("RenshowCell");
 n->Build();
 UploadClass("NNewSynRenshowCell",n);
 // Конец нейронов с оптимизирванными синапсами

  // Создаем мелкий нейрон с синапсами хебба
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPHebbNeuron"));
 n->NumSomaMembraneParts=1;
 n->Build();
 UploadClass("NNewSPHebbNeuron",n);

 // Создаем крупный нейрон с синапсами хебба
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPHebbNeuron"));
 n->NumSomaMembraneParts=3;
 n->Build();
 UploadClass("NNewLPHebbNeuron",n);
 // ============================================================================


  // Непрерывные нейроны с оптимизированными синапсами
 // Создаем мелкий нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NCNeuron"));
 n->NumSomaMembraneParts=1;
 n->Build();
 UploadClass("NContinuesSynSPNeuron",n);

 // Создаем крупный нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NCNeuron"));
 n->NumSomaMembraneParts=3;
 n->Build();
 UploadClass("NContinuesSynLPNeuron",n);

 // Создаем мотонейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NCNeuron"));
 n->NumSomaMembraneParts=3;
 n->SetName("Motoneuron");
 n->Build();
 UploadClass("NContinuesSynMotoneuron",n);

 // Создаем клетку реншоу
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NCNeuron"));
 n->NumSomaMembraneParts=1;
 n->SetName("RenshowCell");
 n->Build();
 UploadClass("NContinuesSynRenshowCell",n);
 // Конец непрерывных нейронов с оптимизирванными синапсами

 // Создаем нейроны с упрощенным генератором спайков
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->MembraneClassName="NPMembraneBio";
 n->LTZoneClassName="NPulseLTZoneThreshold";
// n->ExcGeneratorClassName="NPNeuronPosCGeneratorBio";
// n->InhGeneratorClassName="NPNeuronNegCGeneratorBio";
 n->Build();
 n->LTZone->Threshold=0.0117;
 UploadClass("NSPNeuronGen",n);

 // SymInh alias: Rm_inh = Rm_exc (both Bio 1e7). For SegEI campaign; not AsymRm.
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->MembraneCapacity=1e-9;
  n->SynapseDissociationTC=0.005;
  n->Build();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenSymInhC1e9",n);
 }

 // Fast-response grid: DissociationTC x MembraneCapacity (opt-in UseElementDefaults).
 // Names without '_'. Does not alter NSPNeuronGen (flag stays false).
 {
  struct FastCell { const char *name; double dissoc; double cap; };
  static const FastCell kFast[] = {
   {"NSPNeuronGenD005C5e10", 0.005, 5e-10},
   {"NSPNeuronGenD005C25e11", 0.005, 5e-10},
   {"NSPNeuronGenD002C1e9", 0.002, 1e-9},
   {"NSPNeuronGenD002C5e10", 0.002, 5e-10},
   {"NSPNeuronGenD002C25e11", 0.002, 2.5e-10},
   {"NSPNeuronGenD001C1e9", 0.001, 1e-9},
   {"NSPNeuronGenD001C5e10", 0.001, 5e-10},
   {"NSPNeuronGenD001C25e11", 0.001, 2.5e-10},
  };
  const int fast_n = int(sizeof(kFast) / sizeof(kFast[0]));
  for(int fi = 0; fi < fast_n; ++fi)
  {
   n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
   n->LTMembraneClassName="";
   n->MembraneClassName="NPMembraneBio";
   n->LTZoneClassName="NPulseLTZoneThreshold";
   n->Build();
   n->LTZone->Threshold=0.0117;
   n->UseElementDefaults=true;
   n->SynapseDissociationTC=kFast[fi].dissoc;
   n->MembraneCapacity=kFast[fi].cap;
   n->Build();
   n->LTZone->Threshold=0.0117;
   UploadClass(kFast[fi].name, n);
  }
 }


 {
  const char *preinh_mem_names[] = {
   "NPMembraneBioPreinh0_5", "NPMembraneBioPreinh", "NPMembraneBioPreinh2_0",
   "NPMembraneBioPreinh2_5", "NPMembraneBioPreinh3_0", "NPMembraneBioPreinh4_0",
   "NPMembraneBioPreinh5_0", "NPMembraneBioPreinh6_0", "NPMembraneBioPreinh10_0",
   "NPMembraneBioPreinh1_8", "NPMembraneBioPreinh2_1", "NPMembraneBioPreinh2_2",
   "NPMembraneBioPreinh2_4", "NPMembraneBioPreinh2_6", "NPMembraneBioPreinh2_7"};
  const char *preinh_neu_names[] = {
   "NSPNeuronGenPreinh0_5", "NSPNeuronGenPreinh", "NSPNeuronGenPreinh2_0",
   "NSPNeuronGenPreinh2_5", "NSPNeuronGenPreinh3_0", "NSPNeuronGenPreinh4_0",
   "NSPNeuronGenPreinh5_0", "NSPNeuronGenPreinh6_0", "NSPNeuronGenPreinh10_0",
   "NSPNeuronGenPreinh1_8", "NSPNeuronGenPreinh2_1", "NSPNeuronGenPreinh2_2",
   "NSPNeuronGenPreinh2_4", "NSPNeuronGenPreinh2_6", "NSPNeuronGenPreinh2_7"};
  const int preinh_n = int(sizeof(preinh_neu_names) / sizeof(preinh_neu_names[0]));
  for(int pi = 0; pi < preinh_n; ++pi)
  {
   n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
   n->LTMembraneClassName="";
   n->MembraneClassName=preinh_mem_names[pi];
   n->LTZoneClassName="NPulseLTZoneThreshold";
   n->Build();
   n->LTZone->Threshold=0.0117;
   UploadClass(preinh_neu_names[pi], n);
  }
 }

 // Preinh k=2.5 + FastResponse pair (DissociationTC=0.002, Capacity=2.5e-10).
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBioPreinh2_5";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.002;
  n->MembraneCapacity=2.5e-10;
  // Second Build() is a no-op while Ready — apply Cap/TC to children explicitly.
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenPreinh2_5D002C25e11", n);
 }

 // AsymRm Pack A: Dissoc/Secr=0.001, C=2.5e-11, Exc Rm=1e7 / Inh Rm=1e8,
 // Exc Rsyn=8.6e7 / Inh Rsyn=8.6e8 (Inh τ ≈ 10× Exc at same C).
 // Call ApplyElementDefaults directly: second Build() is a no-op while Ready.
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=2.5e-11;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenAsymRmD001C25e12", n);
 }

 // AsymRm span25-valid: same AsymRm pack as C25e12 but C=2.5e-10 (τ≈2.5 мс).
 // Prefer for short-span last-pulse crown; see ChannelRcSweep / DIAG_LAST_PULSE.
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=2.5e-10;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenAsymRmD001C25e11", n);
 }

 // AsymRm + PhaseA-scale C=1e-9 (τ≈10 мс). DIAG: C25e11 still mid-pattern;
 // match Bio/PhaseA membrane integration for span25 last-pulse crown.
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=1e-9;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenAsymRmD001C1e9", n);
 }

 // Preinh k=2.5 + AsymRm Pack A at C=1e-9 (span25 last-pulse recipe twin of C1e9).
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBioPreinh2_5";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=1e-9;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenPreinh2_5AsymRmD001C1e9", n);
 }

 // Preinh k=2.5 + AsymRm Pack A.
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBioPreinh2_5";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=2.5e-11;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenPreinh2_5AsymRmD001C25e12", n);
 }

 // AsymRm Pack B: C=1e-11, ExcRm=1e7, ExcRsyn=5e7, Inh=10×.
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=1e-11;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=5e7;
  n->InhSynapseResistance=5e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenAsymRmD001C1e11", n);
 }
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBioPreinh2_5";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=1e-11;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=5e7;
  n->InhSynapseResistance=5e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenPreinh2_5AsymRmD001C1e11", n);
 }

 // AsymRm Pack C: C=2.5e-11, ExcRm=5e6, ExcRsyn=8.6e7, Inh=10×.
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=2.5e-11;
  n->ExcMembraneResistance=5e6;
  n->InhMembraneResistance=5e7;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenAsymRmD001C25e12Rm5e6", n);
 }
 {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName="NPMembraneBioPreinh2_5";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=2.5e-11;
  n->ExcMembraneResistance=5e6;
  n->InhMembraneResistance=5e7;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass("NSPNeuronGenPreinh2_5AsymRmD001C25e12Rm5e6", n);
 }

 // H0 TauCm per Span (AGENT_PLAN 2026-10-23): AsymRm Pack A Rm, Cm = τ/Rm.
 // Legacy C25e12 / C25e11 / C1e9 above stay read-only demos; these are new names only.
 // S25 τ=0.5 мс → Cm=5e-11; S50 τ=1 мс → 1e-10; S100 τ=2.5 мс → 2.5e-10;
 // S200 τ=5 мс → 5e-10; S480 τ=10 мс → 1e-9.
 auto upload_h0_asymrm = [&](const char *class_name, double cm, bool preinh) {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName=preinh ? "NPMembraneBioPreinh2_5" : "NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001;
  n->SynapseSecretionTC=0.001;
  n->MembraneCapacity=cm;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass(class_name, n);
 };
 upload_h0_asymrm("NSPNeuronGenAsymRmD001C5e11TauH0_S25", 5e-11, false);
 upload_h0_asymrm("NSPNeuronGenPreinh2_5AsymRmD001C5e11TauH0_S25", 5e-11, true);
 upload_h0_asymrm("NSPNeuronGenAsymRmD001C1e10TauH0_S50", 1e-10, false);
 upload_h0_asymrm("NSPNeuronGenPreinh2_5AsymRmD001C1e10TauH0_S50", 1e-10, true);
 upload_h0_asymrm("NSPNeuronGenAsymRmD001C25e11TauH0_S100", 2.5e-10, false);
 upload_h0_asymrm("NSPNeuronGenPreinh2_5AsymRmD001C25e11TauH0_S100", 2.5e-10, true);
 upload_h0_asymrm("NSPNeuronGenAsymRmD001C5e10TauH0_S200", 5e-10, false);
 upload_h0_asymrm("NSPNeuronGenPreinh2_5AsymRmD001C5e10TauH0_S200", 5e-10, true);
 upload_h0_asymrm("NSPNeuronGenAsymRmD001C1e9TauH0_S480", 1e-9, false);
 upload_h0_asymrm("NSPNeuronGenPreinh2_5AsymRmD001C1e9TauH0_S480", 1e-9, true);

 // H-sim (PLAN 2026-10-25 Q1): exact time-similarity twins of AsymRmD001C1e9.
 // Every time constant x k: Cm, synaptic Secretion/Dissociation TC, TypicalPulseDuration.
 // S50 -> k=2, S100 -> k=4, S480 -> k=19.2 (pattern times and generator PulseLength x k in config).
 auto upload_sim_asymrm = [&](const char *class_name, double k, bool preinh) {
  n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  n->LTMembraneClassName="";
  n->MembraneClassName=preinh ? "NPMembraneBioPreinh2_5" : "NPMembraneBio";
  n->LTZoneClassName="NPulseLTZoneThreshold";
  n->Build();
  n->LTZone->Threshold=0.0117;
  n->UseElementDefaults=true;
  n->SynapseDissociationTC=0.001*k;
  n->SynapseSecretionTC=0.001*k;
  n->SynapseTypicalPulseDuration=0.001*k;
  n->MembraneCapacity=1e-9*k;
  n->ExcMembraneResistance=1e7;
  n->InhMembraneResistance=1e8;
  n->ExcSynapseResistance=8.6e7;
  n->InhSynapseResistance=8.6e8;
  n->ApplyElementDefaults();
  n->LTZone->Threshold=0.0117;
  UploadClass(class_name, n);
 };
 upload_sim_asymrm("NSPNeuronGenAsymRmD001C1e9Sim1", 1.0, false);
 upload_sim_asymrm("NSPNeuronGenAsymRmD001C1e9Sim2", 2.0, false);
 upload_sim_asymrm("NSPNeuronGenAsymRmD001C1e9Sim4", 4.0, false);
 upload_sim_asymrm("NSPNeuronGenAsymRmD001C1e9Sim19_2", 19.2, false);
 upload_sim_asymrm("NSPNeuronGenPreinh2_5AsymRmD001C1e9Sim2", 2.0, true);
 upload_sim_asymrm("NSPNeuronGenPreinh2_5AsymRmD001C1e9Sim4", 4.0, true);

 // Создаем мелкий нейрон с биологически правдоподобными параметрами
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->MembraneClassName="NPMembraneBio";
 n->LTZoneClassName="NPulseLTZoneThresholdBio";
 n->ExcGeneratorClassName="NPNeuronPosCGeneratorBio";
 n->InhGeneratorClassName="NPNeuronNegCGeneratorBio";
 n->Build();
 UploadClass("NSPNeuronBio",n);

 // Создаем мелкий нейрон с биологически правдоподобными параметрами
 // Версия 2, совместимая с кабельной моделью
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->MembraneClassName="NPMembraneBio2";
 n->LTZoneClassName="NPulseLTZoneThresholdBio2";
 n->ExcGeneratorClassName="NPNeuronPosCGeneratorBio";
 n->InhGeneratorClassName="NPNeuronNegCGeneratorBio";
 n->Build();
 UploadClass("NSPNeuronBio2",n);

 // Создаем мелкий нейрон с биологически правдоподобными параметрами
/* n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->LTZoneClassName="NPulseLTZoneThreshold";
 n->Build();
 n->PosGenerator->Amplitude=0.93;
 NPulseLTZoneThreshold *ltzonet=dynamic_cast<NPulseLTZoneThreshold *>(n->LTZone);
 ltzonet->Threshold=-0.055;
 ltzonet->ThresholdOff=-0.1;
 UploadClass("NGenBioNeuron",n);
  */

 // конец нейронов с упрощенным генератором спайков

 // ============================================================================
 // Нейроны как в статьях
 // ============================================================================
 {
  int paper_neurons_dl[] = {4,1,1,1};
  std::vector<int> papers_dendrit_length (paper_neurons_dl, paper_neurons_dl + sizeof(paper_neurons_dl) / sizeof(int) );
  n=CreateCustomSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
  "NPNeuronPosCGenerator","NPNeuronNegCGenerator",4,1,1,papers_dendrit_length);
  n->SetName("Neuron");
  UploadClass("NPNeuron4x1",n);
 }

 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->NumSomaMembraneParts=4;
 n->NumDendriteMembraneParts=3;
 n->Build();
 UploadClass("NPNeuron4x4",n);

 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
 n->LTMembraneClassName="";
 n->NumSomaMembraneParts=1;
 n->NumDendriteMembraneParts=3;
 n->Build();
 UploadClass("NPNeuron1x4",n);
 // ============================================================================
/*
 // Живые нейроны
 // Создаем мелкий живой нейрон
  // Создаем мелкий нейрон с синапсами хебба
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPLifeNeuron"));
 n->NumSomaMembraneParts=1;
 n->SetName("SPLifeNeuron");
 n->MembraneClassName="NPMembrane";
 n->LTMembraneClassName="";
 n->Build();
 UploadClass("NSPLifeNeuron",n);


 // Создаем крупный живой нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPLifeNeuron"));
 n->NumSomaMembraneParts=3;
 n->SetName("LPLifeNeuron");
 n->MembraneClassName="NPMembrane";
 n->LTMembraneClassName="";
 n->Build();
 UploadClass("NLPLifeNeuron",n);

 // Создаем мелкий живой нейрон с синапсами хебба //смотри
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPLifeNeuron"));
 n->SetName("SPLifeHebbNeuron");
 n->LTMembraneClassName="";
 n->Build();
 UploadClass("NSPLifeHebbNeuron",n);

 // Создаем мелкий живой нейрон с синапсами хебба и дендритом
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPLifeNeuron"));
 n->NumDendriteMembraneParts=3;
 n->LTMembraneClassName="";
 n->SetName("SPDendriteLifeHebbNeuron");
 n->Build();
 UploadClass("NSPDendriteLifeHebbNeuron",n);

 // Создаем крупный живой нейрон с синапсами хебба
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPLifeNeuron"));
 n->NumSomaMembraneParts=3;
 n->LTMembraneClassName="";
 n->SetName("LPLifeHebbNeuron");
 n->Build();
 UploadClass("NLPLifeHebbNeuron",n);

  // Создаем мелкий живой нейрон
 n=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPLifeNeuron"));
 n->NumSomaMembraneParts=1;
 n->SetName("SPLifeNeuron");
 n->Build();
 UploadClass("NNewSPLifeNeuron",n);
*/
   // Создаем группу афферентных нейронов
 cont=new NNeuronFreqGroup;
 cont->SetName("NeuronFreqGroup");
 cont->Default();
 cont->Build();
 UploadClass("NNeuronFreqGroup",cont);

	// Создаем слой групп афферентных нейронов
 cont=new NNeuronFreqGroupLayer;
 cont->SetName("NeuronFreqGroupLayer");
 cont->Default();
 cont->Build();
 UploadClass("NNeuronFreqGroupLayer",cont);

   // Создаем нейрон, способный оптимизировать сруктуру для распознования паттернов по значениям флагов
cont=new NNeuronLearner;
cont->SetName("NeuronLearner");
cont->Default();
cont->Build();
UploadClass("NNeuronLearner",cont);

	// Создаем слой нейронов
 cont=new NNeuronsLayer;
 cont->SetName("NeuronsLayer");
 cont->Default();
 cont->Build();
 UploadClass("NNeuronsLayer",cont);

 UEPtr<NNeuronsLayer> layer=dynamic_pointer_cast<NNeuronsLayer>(storage->TakeObject("NNeuronsLayer"));
 layer->NeuronsClassName="NPulseNeuronIaFStdp";
 layer->Build();
 UploadClass("NNeuronsLayerIaF",layer);

	// Создаем импульсный персептрон
 cont=new NPulsePerseptron;
 cont->SetName("PulsePerseptron");
 cont->Default();
 cont->Build();
 UploadClass("NPulsePerseptron",cont);

 UEPtr<NPulsePerseptron> pers=dynamic_pointer_cast<NPulsePerseptron>(storage->TakeObject("NPulsePerseptron"));
 pers->NeuronsLayerClassName="NNeuronsLayerIaF";
 pers->Build();
 UploadClass("NPulsePerseptronIaF",pers);

	// Создаем нейрон со структурой, оптимизованной для распознавания заданного паттерна импульсов
 cont=new NNeuronTrainer;
 cont->SetName("NeuronTrainer");
 cont->Default();
 cont->Build();
 UploadClass("NNeuronTrainer",cont);

	// Создаем группу обученных нейронов для распознавания заданного паттерна импульсов
 cont=new NSpikeClassifier;
 cont->SetName("SpikeClassifier");
 cont->Default();
 cont->Build();
 UploadClass("NSpikeClassifier",cont);

	// Создаем классификатор
 cont=new NClassifier;
 cont->SetName("Classifier");
 cont->Default();
 cont->Build();
 UploadClass("NClassifier",cont);

 // Создаем группу нейронов для моделирования условного рефлекса
 cont=new NConditionedReflex;
 cont->SetName("ConditionedReflex");
 cont->Default();
 cont->Build();
 UploadClass("NConditionedReflex",cont);

 // Создаем группу нейронов для моделирования упрощенного болевого рефлекса
 cont=new NPainReflexSimple;
 cont->SetName("PainReflexSimple");
 cont->Default();
 cont->Build();
 UploadClass("NPainReflexSimple",cont);


	// Создаем группу нейронов для моделирования формирования ассоциативных связей
 cont=new NAssociationFormer;
 cont->SetName("AssociationTrainer");
 cont->Default();
 cont->Build();
 UploadClass("NAssociationFormer",cont);

 // Создаем группу нейронов для моделирования болевого ощущения (логическое НЕ)
cont=new NLogicalNot;
cont->SetName("LogicalNot");
cont->Default();
cont->Build();
UploadClass("NLogicalNot",cont);

// Создаем простой предиктор
cont=new NPredictor;
cont->SetName("Predictor");
cont->Default();
cont->Build();
UploadClass("NPredictor",cont);

 // File dataset: UploadClass always Build(); missing default file is idle OK in ABuild
 cont=new NDataset;
 cont->SetName("Dataset");
 cont->Default();
 UploadClass("NDataset",cont);

 // Matrix dataset: ADefault seeds valid 1x1 matrices so Build succeeds
 cont=new NDatasetMatrix;
 cont->SetName("DatasetMatrix");
 cont->Default();
 UploadClass("NDatasetMatrix",cont);

 // TimeLearner после NDatasetMatrix: BuildStructure создаёт дочерний DatasetMatrix
 cont=new NNeuronTimeLearner;
 cont->SetName("NeuronTimeLearner");
 cont->Default();
 cont->Build();
 UploadClass("NNeuronTimeLearner",cont);

 cont=new NNeuronTimeLearnerBranch;
 cont->SetName("NeuronTimeLearnerBranch");
 cont->Default();
 cont->Build();
 UploadClass("NNeuronTimeLearnerBranch",cont);

 // A controller over explicitly bound network-owned physical components.
 // Default/Build do not construct or reset an external source or neuron.
 cont=new NNeuronAxoneTimeLearner;
 cont->SetName("NeuronAxoneTimeLearner");
 cont->Default();
 cont->Build();
 UploadClass("NNeuronAxoneTimeLearner",cont);

 cont=new NMultiInputPatternLearner;
 cont->SetName("MultiInputPatternLearner");
 cont->Default();
 cont->Build();
 UploadClass("NMultiInputPatternLearner",cont);

 cont=new NSegmentedPatternLearner;
 cont->SetName("SegmentedPatternLearner");
 cont->Default();
 cont->Build();
 UploadClass("NSegmentedPatternLearner",cont);

 cont=new NFixedTopologyLearner;
 cont->SetName("FixedTopologyLearner");
 cont->Default();
 cont->Build();
 UploadClass("NFixedTopologyLearner",cont);

 cont=new NResponseWidthLearner;
 cont->SetName("ResponseWidthLearner");
 cont->Default();
 cont->Build();
 UploadClass("NResponseWidthLearner",cont);

 cont=new NPatternResponseAnalyzer;
 cont->SetName("PatternResponseAnalyzer");
 cont->Default();
 UploadClass("NPatternResponseAnalyzer",cont);

 cont=new NClassifierDynamicsRecorder;
 cont->SetName("ClassifierDynamicsRecorder");
 cont->Default();
 UploadClass("NClassifierDynamicsRecorder",cont);

// Создаем предиктор состояния
cont=new NStatePredictor;
cont->SetName("StatePredictor");
cont->Default();
cont->Build();
UploadClass("NStatePredictor",cont);

// Создаем классификатор с использованием PCA
cont=new NPCAClassifier;
cont->SetName("PCAClassifier");
cont->Default();
cont->Build();
UploadClass("NPCAClassifier",cont);

#ifdef RDK_USE_ODESOLVER
cont=new NOdeSolver;
cont->SetName("OdeSolver");
cont->Default();
cont->Build();
UploadClass("NOdeSolver",cont);

#endif

 // Append the opt-in link after the existing class images.
 cont=new NAxoneRecoveryLink;
 cont->SetName("AxoneRecoveryLink");
 cont->Default();
 UploadClass("NAxoneRecoveryLink",cont);
 // The historical 1x4 and 4x4 prototypes set only the scalar length.
 // Keep them available for projects that inherit their original topology.
 // Mode 2 reads one dendrite length per soma compartment.
 auto registerDendrites = [&](const char *name,int soma) {
  auto cell=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject("NPNeuron"));
  cell->LTMembraneClassName="";
  cell->StructureBuildMode=2;
  cell->NumSomaMembraneParts=soma;
  cell->NumDendriteMembranePartsVec=std::vector<int>(soma,3);
  if(cell->Build())
   UploadClass(name,cell);
 };
 registerDendrites("NPNeuron1x4Dendrites",1);
 registerDendrites("NPNeuron4x4Dendrites",4);

 // Preserve the registration order of the existing class images.
 cont=new NAxoneRelayChain;
 cont->SetName("AxoneRelayChain");
 cont->Default();
 UploadClass("NAxoneRelayChain",cont);

 return;

 // Создаем самый мелкий нейрон
 /*
 UEPtr<NPulseNeuron> n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,1,1);
 n->SetName("SPNeuron");
 n->DelComponent("PNeuronMembrane.InhChannel.Synapse2");
 n->DelComponent("PNeuronMembrane.InhChannel.Synapse3");
 n->DelComponent("PNeuronMembrane.ExcChannel.Synapse2");
 n->DelComponent("PNeuronMembrane.ExcChannel.Synapse3");
 UploadClass("NSPMinNeuron",n);
          */
 // Создаем мелкий нейрон
 /*
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("SPNeuron");
 UploadClass("NSPNeuron",n);

 // Создаем крупный нейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,1,1);
 n->SetName("LPNeuron");
 UploadClass("NLPNeuron",n);

 // Создаем мотонейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,10,10);
 n->SetName("Motoneuron");
 UploadClass("NMotoneuron",n);

 // Создаем клетку реншоу
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("RenshowCell");
 UploadClass("NRenshowCell",n);

 // Нейроны с оптимизированными синапсами
 // Создаем мелкий нейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("SPNeuron");
 UploadClass("NSynSPNeuron",n);

 // Создаем крупный нейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,1,1);
 n->SetName("LPNeuron");
 UploadClass("NSynLPNeuron",n);
                         */

			   /*
 // Создаем мотонейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,10,10);
 n->SetName("Motoneuron");
 UploadClass("NSynMotoneuron",n);

 // Создаем клетку реншоу
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("RenshowCell");
 UploadClass("NSynRenshowCell",n);
 // Конец нейронов с оптимизирванными синапсами
                  */
							/*
 // Непрерывные нейроны с оптимизированными синапсами
 // Создаем мелкий нейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NCSynNeuronMembrane","NCLTZone",
 "NCNeuronPosCGenerator","NCNeuronNegCGenerator",1,5,5);
 n->SetName("SPNeuron");
 UploadClass("NContinuesSynSPNeuron",n);

 // Создаем крупный нейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NCSynNeuronMembrane","NCLTZone",
 "NCNeuronPosCGenerator","NCNeuronNegCGenerator",3,1,1);
 n->SetName("LPNeuron");
 UploadClass("NContinuesSynLPNeuron",n);

 // Создаем мотонейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NCSynNeuronMembrane","NCLTZone",
 "NCNeuronPosCGenerator","NCNeuronNegCGenerator",3,10,10);
 n->SetName("Motoneuron");
 UploadClass("NContinuesSynMotoneuron",n);

 // Создаем клетку реншоу
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NCSynNeuronMembrane","NCLTZone",
 "NCNeuronPosCGenerator","NCNeuronNegCGenerator",1,5,5);
 n->SetName("RenshowCell");
 UploadClass("NContinuesSynRenshowCell",n);
 // Конец непрерывных нейронов с оптимизирванными синапсами
 */
			 /*
 // Создаем мелкий нейрон с синапсами хебба
 n=CreateSimplePulseHebbNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 1,1,1);
 n->SetName("SPHebbNeuron");
 UploadClass("NSPHebbNeuron",n);

 // Создаем крупный нейрон с синапсами хебба
 n=CreateSimplePulseHebbNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 3,1,1);
 n->SetName("LPHebbNeuron");
 UploadClass("NLPHebbNeuron",n);
				  */
				  /*
 // Создаем мелкий живой нейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPLifeNeuron","NPNeuronMembrane","NPLTZone","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 1,1,1);
 n->SetName("SPLifeNeuron");
 UploadClass("NSPLifeNeuron",n);


 // Создаем крупный живой нейрон
 n=CreateSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPLifeNeuron","NPNeuronMembrane","NPLTZone","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 3,1,1);
 n->SetName("LPLifeNeuron");
 UploadClass("NLPLifeNeuron",n);

 // Создаем мелкий живой нейрон с синапсами хебба
 n=CreateSimplePulseHebbNeuron(dynamic_cast<UStorage*>(storage),"NPLifeNeuron","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 1,1,1);
 n->SetName("SPLifeHebbNeuron");
 UploadClass("NSPLifeHebbNeuron",n);

 // Создаем мелкий живой нейрон с синапсами хебба и дендритом
 n=CreateSimplePulseHebbNeuron(dynamic_cast<UStorage*>(storage),"NPLifeNeuron","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 1,1,1,4);
 n->SetName("SPDendriteLifeHebbNeuron");
 UploadClass("NSPDendriteLifeHebbNeuron",n);

 // Создаем крупный живой нейрон с синапсами хебба
 n=CreateSimplePulseHebbNeuron(dynamic_cast<UStorage*>(storage),"NPLifeNeuron","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 3,1,1);
 n->SetName("LPLifeHebbNeuron");
 UploadClass("NLPLifeHebbNeuron",n);
			   */
 /*
 // ============================================================================
 // Новые нейроны
 // ----------------------------------------------------------------------------
 // Создаем мелкий нейрон
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewNeuronMembrane","NPLTZoneNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("SPNeuron");
 UploadClass("NNewSPNeuron",n);

 // Создаем крупный нейрон
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewNeuronMembrane","NPLTZoneNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,1,1);
 n->SetName("LPNeuron");
 UploadClass("NNewLPNeuron",n);

 // Создаем мотонейрон
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewNeuronMembrane","NPLTZoneNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,10,10);
 n->SetName("Motoneuron");
 UploadClass("NNewMotoneuron",n);

 // Создаем клетку реншоу
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewNeuronMembrane","NPLTZoneNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("RenshowCell");
 UploadClass("NNewRenshowCell",n);
				 */
				 /*
  // Создаем мелкий живой нейрон
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPLifeNeuron","NPNewNeuronMembrane","NPLTZoneNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator", 1,1,1);
 n->SetName("SPLifeNeuron");
 UploadClass("NNewSPLifeNeuron",n);      */
					   /*
 // Нейроны с оптимизированными синапсами
 // Создаем мелкий нейрон
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewSynNeuronMembrane","NPLTZoneSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("SPNeuron");
 UploadClass("NNewSynSPNeuron",n);

 // Создаем крупный нейрон
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewSynNeuronMembrane","NPLTZoneSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,1,1);
 n->SetName("LPNeuron");
 UploadClass("NNewSynLPNeuron",n);
								 */
 // Создаём нейрон для уровня TCN (ранее исполняемый код отключён, чтобы избежать unreachable warnings)
#if 0
 int dl[] = {4,1,1,1};
 std::vector<int> dendrit_length (dl, dl + sizeof(dl) / sizeof(int) );
 n=CreateCustomSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",4,1,1,dendrit_length);
 n->SetName("TCNNeuron");
 UploadClass("NSynTCNNeuron",n);

 //Создаём нейрон для уровня TCN
 int new_dl[] = {4,1,1,1};
 std::vector<int> new_dendrit_length (new_dl, new_dl + sizeof(new_dl) / sizeof(int) );
 n=CreateCustomNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewSynNeuronMembrane","NPLTZoneSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",4,1,1,new_dendrit_length);
 n->SetName("TCNNeuron");
 UploadClass("NNewSynTCNNeuron",n);
#endif
  /*
 // Создаем мотонейрон
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewSynNeuronMembrane","NPLTZoneSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,10,10);
 n->SetName("Motoneuron");
 UploadClass("NNewSynMotoneuron",n);

 // Создаем клетку реншоу
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNewSynNeuronMembrane","NPLTZoneSynNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("RenshowCell");
 UploadClass("NNewSynRenshowCell",n);

  // Создаем мелкий нейрон с синапсами хебба
  n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronHebbMembrane","NPLTZoneNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,5,5);
 n->SetName("SPNeuron");
 UploadClass("NNewSPHebbNeuron",n);

 // Создаем крупный нейрон с синапсами хебба
 n=CreateNewSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronHebbMembrane","NPLTZoneNeuronMembrane","NPLTZone",
 "NPNeuronPosCGenerator","NPNeuronNegCGenerator",3,1,1);
 n->SetName("LPNeuron");
 UploadClass("NNewLPHebbNeuron",n);

 // Конец нейронов с оптимизирванными синапсами
 // ============================================================================
*/

 // ============================================================================
 // Нейроны как в статьях
 // ============================================================================
 {
  int paper_neurons_dl[] = {4,1,1,1};
  std::vector<int> papers_dendrit_length (paper_neurons_dl, paper_neurons_dl + sizeof(paper_neurons_dl) / sizeof(int) );
  n=CreateCustomSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
  "NPNeuronPosCGenerator","NPNeuronNegCGenerator",4,1,1,papers_dendrit_length);
  n->SetName("Neuron");
  UploadClass("NPNeuron4x1",n);
 }

 {
  int paper_neurons_dl[] = {4,4,4,4};
  std::vector<int> papers_dendrit_length (paper_neurons_dl, paper_neurons_dl + sizeof(paper_neurons_dl) / sizeof(int) );
  n=CreateCustomSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
  "NPNeuronPosCGenerator","NPNeuronNegCGenerator",4,1,1,papers_dendrit_length);
  n->SetName("Neuron");
  UploadClass("NPNeuron4x4",n);
 }

 {
  int paper_neurons_dl[] = {4};
  std::vector<int> papers_dendrit_length (paper_neurons_dl, paper_neurons_dl + sizeof(paper_neurons_dl) / sizeof(int) );
  n=CreateCustomSimplePulseNeuron(dynamic_cast<UStorage*>(storage),"NPNeuron","NPNeuronMembrane","NPLTZone",
  "NPNeuronPosCGenerator","NPNeuronNegCGenerator",1,1,1,papers_dendrit_length);
  n->SetName("Neuron");
  UploadClass("NPNeuron1x4",n);
 }
 // ============================================================================
          /*
 // Создаем афферентный нейрон
 an=CreateAfferentNeuron(dynamic_cast<UStorage*>(storage),"NPNeuronMembrane","NPLTZone","NPNeuronPosCGenerator","NPNeuronNegCGenerator",
 1);
 an->SetName("AfferentNeuron");
 UploadClass("NSAfferentNeuron",an);

 an=CreateAfferentNeuron(dynamic_cast<UStorage*>(storage),"NCSynNeuronMembrane","NCLTZone","NCNeuronPosCGenerator","NCNeuronNegCGenerator",
 1);
 an->SetName("AfferentNeuron");
 receptor=dynamic_pointer_cast<NReceptor>(an->GetComponent("Receptor"));
 if(receptor)
 {
  receptor->ExpCoeff=100;
  receptor->Gain=2;
  receptor->MaxOutputRange=1;
  receptor->OutputAdaptationMode=4;
  receptor->InputAdaptationMode=0;
 }
 UploadClass("NContinuesSAfferentNeuron",an);

 an=CreateSimpleAfferentNeuron(dynamic_cast<UStorage*>(storage),"NPSimpleLTZone",200);
 an->SetName("AfferentNeuron");
 receptor=dynamic_pointer_cast<NReceptor>(an->GetComponent("Receptor"));
 if(receptor)
 {
  receptor->ExpCoeff=10e-5;
  receptor->Gain=1;
  receptor->MaxOutputRange=100;
  receptor->OutputAdaptationMode=0;
  receptor->InputAdaptationMode=0;
 }
 UploadClass("NSimpleAfferentNeuron",an);
							 */
							 /*
 an=CreateSimpleAfferentNeuron(dynamic_cast<UStorage*>(storage),"NCSimpleLTZone",1);
 an->SetName("AfferentNeuron");
 receptor=dynamic_pointer_cast<NReceptor>(an->GetComponent("Receptor"));
 if(receptor)
 {
  receptor->ExpCoeff=100;
  receptor->Gain=2;
  receptor->MaxOutputRange=1;
  receptor->OutputAdaptationMode=4;
  receptor->InputAdaptationMode=0;
 }
 UploadClass("NContinuesSimpleAfferentNeuron",an);
                    */

}

}
// --------------------------

// --------------------------
// Методы создания составных моделей
// --------------------------
// Метод формирования модели простого импульсного нейрона
UEPtr<NPulseNeuron> NPulseLibrary::CreateNewSimplePulseNeuron(UStorage *storage, const string &neuronclass, const string &membraneclass, const string &ltzonemembraneclass, const string &ltzone_class, const string &pos_gen_class, const string &neg_gen_class, int num_membranes,
					int num_stimulates, int num_arresting, int dendrite_length)
{
 UEPtr<UContainer> membr=0,ltmembr=0;
 UEPtr<NPulseChannel> channel1, channel2, ltchannel1,ltchannel2;
 UEPtr<NPulseNeuron> n;
 UEPtr<UNet> ltzone;
 bool res;
 RDK::ULinkSide item,conn;
 vector<UEPtr<NPulseHebbSynapse> > synapse_list;


 if(!storage)
  return 0;

 n=static_pointer_cast<NPulseNeuron>(storage->TakeObject(neuronclass));
 if(!n)
  return 0;


 ltzone=dynamic_pointer_cast<UNet>(storage->TakeObject(ltzone_class));
 if(!ltzone)
  return 0;
 ltzone->SetName("LTZone");
 n->AddComponent(ltzone);//,&n->LTZone);

 UEPtr<NConstGenerator> gen_pos,gen_neg;
 gen_pos=static_pointer_cast<NConstGenerator>(storage->TakeObject(pos_gen_class));
 res=n->AddComponent(gen_pos);
 gen_neg=static_pointer_cast<NConstGenerator>(storage->TakeObject(neg_gen_class));
 n->AddComponent(gen_neg);

 ltmembr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(ltzonemembraneclass));
 ltmembr->SetName("LTMembrane");
 res=n->AddComponent(ltmembr);

 ltchannel1=static_pointer_cast<NPulseChannel>(ltmembr->GetComponent("InhChannel"));
 ltchannel2=static_pointer_cast<NPulseChannel>(ltmembr->GetComponent("ExcChannel"));
 item.Index=0;
 conn.Index=-1;

 // Устанавливаем обратную связь
 item.Id=ltzone->GetLongId(n);
 conn.Id=ltmembr->GetLongId(n);
 res=n->CreateLink(item,conn);

 // Устанавливаем связь генератора с мембраной
 item.Id=ltchannel1->GetLongId(n);
 conn.Id=ltzone->GetLongId(n);
 res=n->CreateLink(item,conn);
 item.Id=ltchannel2->GetLongId(n);
 res=n->CreateLink(item,conn);


 synapse_list.clear();
 for(int i=0;i<num_membranes;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));
  for(int j=0;j<channel1->GetNumComponents();j++)
  {
   UEPtr<NPulseHebbSynapse> hebb_syn=dynamic_pointer_cast<NPulseHebbSynapse>(channel1->GetComponentByIndex(j));
   if(hebb_syn)
	synapse_list.push_back(hebb_syn);
  }

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));
  for(int j=0;j<channel2->GetNumComponents();j++)
  {
   UEPtr<NPulseHebbSynapse> hebb_syn=dynamic_pointer_cast<NPulseHebbSynapse>(channel2->GetComponentByIndex(j));
   if(hebb_syn)
	synapse_list.push_back(hebb_syn);
  }
  item.Index=0;
  conn.Index=-1;

  // Устанавливаем связь генератора с мембраной
  item.Id=channel1->GetLongId(n);
  conn.Id=ltchannel1->GetLongId(n);
  res=n->CreateLink(item,conn);
  item.Id=channel2->GetLongId(n);
  conn.Id=ltchannel2->GetLongId(n);
  res=n->CreateLink(item,conn);

  // Связь между начальными значениями мощностей ионных каналов и каналами
  item.Id=gen_neg->GetLongId(n);
  conn.Id=channel1->GetLongId(n);
  res=n->CreateLink(item,conn);

  item.Id=gen_pos->GetLongId(n);
  conn.Id=channel2->GetLongId(n);
  res=n->CreateLink(item,conn);
 }


 for(int i=1;i<dendrite_length;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));
  for(int j=0;j<channel1->GetNumComponents();j++)
  {
   UEPtr<NPulseHebbSynapse> hebb_syn=dynamic_pointer_cast<NPulseHebbSynapse>(channel1->GetComponentByIndex(j));
   if(hebb_syn)
	synapse_list.push_back(hebb_syn);
  }

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));
  for(int j=0;j<channel2->GetNumComponents();j++)
  {
   UEPtr<NPulseHebbSynapse> hebb_syn=dynamic_pointer_cast<NPulseHebbSynapse>(channel2->GetComponentByIndex(j));
   if(hebb_syn)
	synapse_list.push_back(hebb_syn);
  }
 }

 UStringLinkSide sitem, sconn;
 if(!synapse_list.empty())
 {
   // Устанавливаем связь генератора с синапсами хебба
  sitem.Id=ltzone->GetLongName(n);
  sitem.Name="DataOutput0";
  sconn.Name="DataInput1";
  item.Id=ltzone->GetLongId(n);
  item.Index=0;
  conn.Index=1;
  for(size_t j=0;j<synapse_list.size();j++)
  {
   if(synapse_list[j])
   {
	sconn.Id=synapse_list[j]->GetLongName(n);
	conn.Id=synapse_list[j]->GetLongId(n);
	res=n->CreateLink(item,conn);
   }
  }
 }
/*
 UEPtr<NPulseLifeNeuron> lifeneuron=dynamic_pointer_cast<NPulseLifeNeuron>(n);
 if(lifeneuron)
 {
  UEPtr<NNeuronLife> nlife=dynamic_pointer_cast<NNeuronLife>(storage->TakeObject("NNeuronLife"));
  lifeneuron->AddComponent(nlife);

  item.Id=ltzone->GetLongId(n);
  item.Index=0;//1;
  conn.Id=nlife->GetLongId(n);
  conn.Index=0;
  res=n->CreateLink(item,conn);
 }
*/
 if(!res)
  return 0;

 return dynamic_pointer_cast<NPulseNeuron>(n);
}
// Метод формирования модели простого импульсного нейрона с произвольной дендритной структурой
UEPtr<NPulseNeuron> NPulseLibrary::CreateCustomNewSimplePulseNeuron(UStorage *storage, const string &neuronclass, const string &membraneclass, const string &ltzonemembraneclass, const string &ltzone_class, const string &pos_gen_class, const string &neg_gen_class, int num_membranes,
					int num_stimulates, int num_arresting, vector<int> &dendrite_length)
{
 UEPtr<UContainer> membr=0,ltmembr=0;
 UEPtr<NPulseChannel> channel1, channel2, ltchannel1,ltchannel2, channel1temp,channel2temp;
 UEPtr<NPulseNeuron> n;
 UEPtr<UNet> ltzone;
 bool res;
 RDK::ULinkSide item,conn;


 if(!storage)
  return 0;

 n=static_pointer_cast<NPulseNeuron>(storage->TakeObject(neuronclass));
 if(!n)
  return 0;


 ltzone=dynamic_pointer_cast<UNet>(storage->TakeObject(ltzone_class));
 if(!ltzone)
  return 0;
 ltzone->SetName("LTZone");
 n->AddComponent(ltzone);//,&n->LTZone);

 UEPtr<NConstGenerator> gen_pos,gen_neg;
 gen_pos=static_pointer_cast<NConstGenerator>(storage->TakeObject(pos_gen_class));
 res=n->AddComponent(gen_pos);
 gen_neg=static_pointer_cast<NConstGenerator>(storage->TakeObject(neg_gen_class));
 n->AddComponent(gen_neg);

 ltmembr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(ltzonemembraneclass));
 ltmembr->SetName("LTMembrane");
 res=n->AddComponent(ltmembr);

 ltchannel1=static_pointer_cast<NPulseChannel>(ltmembr->GetComponent("InhChannel"));
 ltchannel2=static_pointer_cast<NPulseChannel>(ltmembr->GetComponent("ExcChannel"));
 item.Index=0;
 conn.Index=-1;

 // Устанавливаем обратную связь
 item.Id=ltzone->GetLongId(n);
 conn.Id=ltmembr->GetLongId(n);
 res=n->CreateLink(item,conn);

 // Устанавливаем связь генератора с мембраной
 item.Id=ltchannel1->GetLongId(n);
 conn.Id=ltzone->GetLongId(n);
 res=n->CreateLink(item,conn);
 item.Id=ltchannel2->GetLongId(n);
 res=n->CreateLink(item,conn);



 for(int i=0;i<num_membranes;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

  item.Index=0;
  conn.Index=-1;

  // Устанавливаем связь генератора с мембраной
  item.Id=channel1->GetLongId(n);
  conn.Id=ltchannel1->GetLongId(n);
  res=n->CreateLink(item,conn);
  item.Id=channel2->GetLongId(n);
  conn.Id=ltchannel2->GetLongId(n);
  res=n->CreateLink(item,conn);

  for(int j=1;j<dendrite_length[i];j++)
  {
   membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
   res=n->AddComponent(membr);

   channel1temp=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));
   channel2temp=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

   item.Id=channel1temp->GetLongId(n);
   conn.Id=channel1->GetLongId(n);
   res=n->CreateLink(item,conn);
   item.Id=channel2temp->GetLongId(n);
   conn.Id=channel2->GetLongId(n);
   res=n->CreateLink(item,conn);

   channel1 = channel1temp;
   channel2 = channel2temp;

  }

  // Связь между начальными значениями мощностей ионных каналов и каналами
  item.Id=gen_neg->GetLongId(n);
  conn.Id=channel1->GetLongId(n);
  res=n->CreateLink(item,conn);

  item.Id=gen_pos->GetLongId(n);
  conn.Id=channel2->GetLongId(n);
  res=n->CreateLink(item,conn);
 }
/*

 UEPtr<NPulseLifeNeuron> lifeneuron=dynamic_pointer_cast<NPulseLifeNeuron>(n);
 if(lifeneuron)
 {
  UEPtr<NNeuronLife> nlife=dynamic_pointer_cast<NNeuronLife>(storage->TakeObject("NNeuronLife"));
  lifeneuron->AddComponent(nlife);

  item.Id=ltzone->GetLongId(n);
  item.Index=0;//1;
  conn.Id=nlife->GetLongId(n);
  conn.Index=0;
  res=n->CreateLink(item,conn);
 }*/

 if(!res)
  return 0;

 return dynamic_pointer_cast<NPulseNeuron>(n);
}

// Метод формирования модели простого импульсного нейрона
UEPtr<NPulseNeuron> NPulseLibrary::CreateSimplePulseNeuron(UStorage *storage, const string &neuronclass, const string &membraneclass, const string &ltzone_class, const string &pos_gen_class, const string &neg_gen_class, int num_membranes,
					int num_stimulates, int num_arresting, int dendrite_length)
{
 UEPtr<UContainer> membr=0;
 UEPtr<NPulseChannel> channel1, channel2;
 UEPtr<NPulseNeuron> n;
 UEPtr<UNet> ltzone;
 bool res;
 RDK::ULinkSide item,conn;


 if(!storage)
  return 0;

 n=static_pointer_cast<NPulseNeuron>(storage->TakeObject(neuronclass));
 if(!n)
  return 0;


 ltzone=dynamic_pointer_cast<UNet>(storage->TakeObject(ltzone_class));
 if(!ltzone)
  return 0;
 ltzone->SetName("LTZone");
 n->AddComponent(ltzone);//,&n->LTZone);

 UEPtr<NConstGenerator> gen_pos,gen_neg;
 gen_pos=static_pointer_cast<NConstGenerator>(storage->TakeObject(pos_gen_class));
 res=n->AddComponent(gen_pos);
 gen_neg=static_pointer_cast<NConstGenerator>(storage->TakeObject(neg_gen_class));
 n->AddComponent(gen_neg);

 for(int i=0;i<num_membranes;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

  item.Index=0;
  conn.Index=-1;

  // Устанавливаем обратную связь
  item.Id=ltzone->GetLongId(n);
  conn.Id=membr->GetLongId(n);
  res=n->CreateLink(item,conn);

  // Устанавливаем связь генератора с мембраной
  item.Id=channel1->GetLongId(n);
  conn.Id=ltzone->GetLongId(n);
  res=n->CreateLink(item,conn);
  item.Id=channel2->GetLongId(n);
  res=n->CreateLink(item,conn);

  // Связь между начальными значениями мощностей ионных каналов и каналами
  item.Id=gen_neg->GetLongId(n);
  conn.Id=channel1->GetLongId(n);
  res=n->CreateLink(item,conn);

  item.Id=gen_pos->GetLongId(n);
  conn.Id=channel2->GetLongId(n);
  res=n->CreateLink(item,conn);
 }

 for(int i=1;i<dendrite_length;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

 }
/*
 UEPtr<NPulseLifeNeuron> lifeneuron=dynamic_pointer_cast<NPulseLifeNeuron>(n);
 if(lifeneuron)
 {
  UEPtr<NNeuronLife> nlife=dynamic_pointer_cast<NNeuronLife>(storage->TakeObject("NNeuronLife"));
  lifeneuron->AddComponent(nlife);

  item.Id=ltzone->GetLongId(n);
  item.Index=0;//1;
  conn.Id=nlife->GetLongId(n);
  conn.Index=0;
  res=n->CreateLink(item,conn);
 }
*/
 if(!res)
  return 0;

 return dynamic_pointer_cast<NPulseNeuron>(n);
}

// Метод формирования модели простого импульсного нейрона с произвольной дендритной структурой
UEPtr<NPulseNeuron> NPulseLibrary::CreateCustomSimplePulseNeuron(UStorage *storage, const string &neuronclass, const string &membraneclass, const string &ltzone_class, const string &pos_gen_class, const string &neg_gen_class, int num_membranes,
					int num_stimulates, int num_arresting, std::vector<int> dendrite_length)
{
 UEPtr<UContainer> membr=0;
 UEPtr<NPulseChannel> channel1, channel2, channel1temp, channel2temp;
 UEPtr<NPulseNeuron> n;
 UEPtr<UNet> ltzone;
 bool res;
 RDK::ULinkSide item,conn;


 if(!storage)
  return 0;

 n=static_pointer_cast<NPulseNeuron>(storage->TakeObject(neuronclass));
 if(!n)
  return 0;


 ltzone=dynamic_pointer_cast<UNet>(storage->TakeObject(ltzone_class));
 if(!ltzone)
  return 0;
 ltzone->SetName("LTZone");
 n->AddComponent(ltzone);//,&n->LTZone);

 UEPtr<NConstGenerator> gen_pos,gen_neg;
 gen_pos=static_pointer_cast<NConstGenerator>(storage->TakeObject(pos_gen_class));
 res=n->AddComponent(gen_pos);
 gen_neg=static_pointer_cast<NConstGenerator>(storage->TakeObject(neg_gen_class));
 n->AddComponent(gen_neg);

 for(int i=0;i<num_membranes;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

  item.Index=0;
  conn.Index=-1;

  // Устанавливаем обратную связь
  item.Id=ltzone->GetLongId(n);
  conn.Id=membr->GetLongId(n);
  res=n->CreateLink(item,conn);

  // Устанавливаем связь генератора с мембраной
  item.Id=channel1->GetLongId(n);
  conn.Id=ltzone->GetLongId(n);
  res=n->CreateLink(item,conn);
  item.Id=channel2->GetLongId(n);
  res=n->CreateLink(item,conn);

  for(int j=1;j<dendrite_length[i];j++)
  {
   membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass/*"NPNeuronMembrane"*/));
   res=n->AddComponent(membr);

   channel1temp=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));
   channel2temp=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

   item.Id=channel1temp->GetLongId(n);
   conn.Id=channel1->GetLongId(n);
   res=n->CreateLink(item,conn);
   item.Id=channel2temp->GetLongId(n);
   conn.Id=channel2->GetLongId(n);
   res=n->CreateLink(item,conn);

   channel1 = channel1temp;
   channel2 = channel2temp;

  }

  // Связь между начальными значениями мощностей ионных каналов и каналами
  item.Id=gen_neg->GetLongId(n);
  conn.Id=channel1->GetLongId(n);
  res=n->CreateLink(item,conn);

  item.Id=gen_pos->GetLongId(n);
  conn.Id=channel2->GetLongId(n);
  res=n->CreateLink(item,conn);
 }

/*
 UEPtr<NPulseLifeNeuron> lifeneuron=dynamic_pointer_cast<NPulseLifeNeuron>(n);
 if(lifeneuron)
 {
  UEPtr<NNeuronLife> nlife=dynamic_pointer_cast<NNeuronLife>(storage->TakeObject("NNeuronLife"));
  lifeneuron->AddComponent(nlife);

  item.Id=ltzone->GetLongId(n);
  item.Index=0;//1;
  conn.Id=nlife->GetLongId(n);
  conn.Index=0;
  res=n->CreateLink(item,conn);
 }
*/
 if(!res)
  return 0;

 return dynamic_pointer_cast<NPulseNeuron>(n);
}

// Метод формирования модели простого импульсного нейрона с синапсами хебба
UEPtr<NPulseNeuron> NPulseLibrary::CreateSimplePulseHebbNeuron(UStorage *storage, const string &neuronclass, const string &pos_gen_class, const string &neg_gen_class, int num_membranes,
					int num_stimulates, int num_arresting, int dendrite_length)
{
 UEPtr<UContainer> membr;
 UEPtr<NPulseChannel> channel1, channel2;
 UEPtr<NPulseChannel> dchannel1, dchannel2;

 UEPtr<NPulseNeuron> n;
 UEPtr<NPulseLTZone> ltzone;
 bool res;
 RDK::ULinkSide item,conn;
 vector<UEPtr<NPulseHebbSynapse> > synapse_list;

 if(!storage)
  return 0;

 n=static_pointer_cast<NPulseNeuron>(storage->TakeObject(neuronclass));
 if(!n)
  return 0;


 ltzone=static_pointer_cast<NPulseLTZone>(storage->TakeObject("NPLTZone"));
 ltzone->SetName("LTZone");
 n->AddComponent(ltzone);//,&n->LTZone);

 NConstGenerator *gen_pos,*gen_neg;
 gen_pos=static_pointer_cast<NConstGenerator>(storage->TakeObject(pos_gen_class));
 res=n->AddComponent(gen_pos);
 gen_neg=static_pointer_cast<NConstGenerator>(storage->TakeObject(neg_gen_class));
 n->AddComponent(gen_neg);

 synapse_list.clear();
 for(int i=0;i<num_membranes;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject("NPNeuronHebbMembrane"));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));

  for(int j=0;j<channel1->GetNumComponents();j++)
   synapse_list.push_back(dynamic_pointer_cast<NPulseHebbSynapse>(channel1->GetComponentByIndex(j)));

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

  for(int j=0;j<channel2->GetNumComponents();j++)
   synapse_list.push_back(dynamic_pointer_cast<NPulseHebbSynapse>(channel2->GetComponentByIndex(j)));


  item.Index=0;
  conn.Index=-1;

  // Устанавливаем обратную связь
  item.Id=ltzone->GetLongId(n);
  conn.Id=membr->GetLongId(n);
  res=n->CreateLink(item,conn);

  // Устанавливаем связь генератора с мембраной
  item.Id=channel1->GetLongId(n);
  conn.Id=ltzone->GetLongId(n);
  res=n->CreateLink(item,conn);
  item.Id=channel2->GetLongId(n);
  res=n->CreateLink(item,conn);

  if(dendrite_length == 1 || i != 0)
  {
   // Связь между начальными значениями мощностей ионных каналов и каналами
   item.Id=gen_neg->GetLongId(n);
   conn.Id=channel1->GetLongId(n);
   res=n->CreateLink(item,conn);

   item.Id=gen_pos->GetLongId(n);
   conn.Id=channel2->GetLongId(n);
   res=n->CreateLink(item,conn);
  }

  if(i == 0)
  {
   dchannel1=channel1;
   dchannel2=channel2;
  }
 }

 for(int i=1;i<dendrite_length;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject("NPNeuronHebbMembrane"));
  res=n->AddComponent(membr);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));

  for(int j=0;j<channel1->GetNumComponents();j++)
   synapse_list.push_back(dynamic_pointer_cast<NPulseHebbSynapse>(channel1->GetComponentByIndex(j)));


  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));

  for(int j=0;j<channel2->GetNumComponents();j++)
   synapse_list.push_back(dynamic_pointer_cast<NPulseHebbSynapse>(channel2->GetComponentByIndex(j)));

   // Связь между каналами в цепочке
   item.Id=channel1->GetLongId(n);
   conn.Id=dchannel1->GetLongId(n);
   res=n->CreateLink(item,conn);

   item.Id=channel2->GetLongId(n);
   conn.Id=dchannel2->GetLongId(n);
   res=n->CreateLink(item,conn);

   dchannel1=channel1;
   dchannel2=channel2;
 }

 // Связь между начальными значениями мощностей ионных каналов и каналами
 item.Id=gen_neg->GetLongId(n);
 conn.Id=channel1->GetLongId(n);
 res=n->CreateLink(item,conn);

 item.Id=gen_pos->GetLongId(n);
 conn.Id=channel2->GetLongId(n);
 res=n->CreateLink(item,conn);


  // Устанавливаем связь генератора с синапсами хебба
  item.Id=ltzone->GetLongId(n);
  item.Index=0;
  conn.Index=1;
  for(size_t j=0;j<synapse_list.size();j++)
  {
   if(synapse_list[j])
   {
    conn.Id=synapse_list[j]->GetLongId(n);
    res=n->CreateLink(item,conn);
   }
  }
/*
 UEPtr<NPulseLifeNeuron> lifeneuron=dynamic_pointer_cast<NPulseLifeNeuron>(n);
 if(lifeneuron)
 {
  UEPtr<NNeuronLife> nlife=dynamic_pointer_cast<NNeuronLife>(storage->TakeObject("NNeuronLife"));
  lifeneuron->AddComponent(nlife);

  item.Id=ltzone->GetLongId(n);
  item.Index=0;//1;
  conn.Id=nlife->GetLongId(n);
  conn.Index=0;
  res=n->CreateLink(item,conn);
 }*/

 if(!res)
  return 0;

 return dynamic_pointer_cast<NPulseNeuron>(n);
}

// Метод формирования модели афферентного нейрона
UEPtr<NAfferentNeuron> NPulseLibrary::CreateAfferentNeuron(UStorage *storage, const string &membraneclass, const string &ltzone_class, const string &pos_gen_class, const string &neg_gen_class, int num_membranes)
{
 UEPtr<UContainer> membr;
 UEPtr<NPulseChannel> channel1, channel2;
 UEPtr<NAfferentNeuron> n;
 UEPtr<NLTZone> ltzone;
 UEPtr<NReceptor> receptor;
 bool res;
 RDK::ULinkSide item,conn;

 item.Index=0;
 conn.Index=-1;

 if(!storage)
  return 0;

 n=static_pointer_cast<NAfferentNeuron>(storage->TakeObject("NAfferentNeuron"));
 if(!n)
  return 0;

 ltzone=static_pointer_cast<NLTZone>(storage->TakeObject(ltzone_class));
 ltzone->SetName("LTZone");
 n->AddComponent(ltzone);//,&n->LTZone);
 ltzone->Threshold=0;

 UEPtr<NConstGenerator> gen_pos,gen_neg;
 gen_pos=static_pointer_cast<NConstGenerator>(storage->TakeObject(pos_gen_class));
 res=n->AddComponent(gen_pos);
 gen_neg=static_pointer_cast<NConstGenerator>(storage->TakeObject(neg_gen_class));
 n->AddComponent(gen_neg);

 bool linkres=true;
 for(int i=0;i<num_membranes;i++)
 {
  membr=static_pointer_cast<NPulseMembrane>(storage->TakeObject(membraneclass));
  res=n->AddComponent(membr);

  receptor=static_pointer_cast<NReceptor>(storage->TakeObject("NReceptor"));
  receptor->ExpCoeff=0.01;
  receptor->Gain=1;
  res=n->AddComponent(receptor);

  channel1=static_pointer_cast<NPulseChannel>(membr->GetComponent("InhChannel"));//(storage->TakeObject("NPChannel"));
//  channel1->SetNumInputs(2);

  channel2=static_pointer_cast<NPulseChannel>(membr->GetComponent("ExcChannel"));//(storage->TakeObject("NPChannel"));
  // Устанавливаем обратную связь
  item.Id=ltzone->GetLongId(n);
  conn.Id=membr->GetLongId(n);
  linkres&=n->CreateLink(item,conn);

  // Устанавливаем связь генератора с мембраной
  item.Id=channel1->GetLongId(n);
  conn.Id=ltzone->GetLongId(n);
  linkres&=n->CreateLink(item,conn);
  item.Id=channel2->GetLongId(n);
//  conn.Index=1;
  linkres&=res=n->CreateLink(item,conn);
//  conn.Index=0;

  // Связь между начальными значениями мощностей ионных каналов и каналами
  item.Id=gen_neg->GetLongId(n);
  conn.Id=channel1->GetLongId(n);
  conn.Index=0;
  linkres&=n->CreateLink(item,conn);

  item.Id=receptor->GetLongId(n);
  conn.Id=channel2->GetLongId(n);
  conn.Index=0;
  linkres&=n->CreateLink(item,conn);

//  item.Id=gen_pos->GetLongId(n);
//  conn.Id=channel2->GetLongId(n);
//  linkres=n->CreateLink(item,conn);
 }

 if(!linkres)
  return 0;

 if(!res)
  return 0;

 return dynamic_pointer_cast<NAfferentNeuron>(n);
}


// Метод формирования модели простого афферентного нейрона
UEPtr<NAfferentNeuron> NPulseLibrary::CreateSimpleAfferentNeuron(UStorage *storage, const string &ltzone_class, double max_output)
{
 UEPtr<UContainer> membr;
 UEPtr<NPulseChannel> channel1, channel2;
 UEPtr<NAfferentNeuron> n;
 UEPtr<NLTZone> ltzone;
 UEPtr<NReceptor> receptor;
 bool res;
 RDK::ULinkSide item,conn;

 item.Index=0;
 conn.Index=-1;

 if(!storage)
  return 0;

 n=static_pointer_cast<NAfferentNeuron>(storage->TakeObject("NAfferentNeuron"));
 if(!n)
  return 0;

 ltzone=static_pointer_cast<NLTZone>(storage->TakeObject(ltzone_class));
 ltzone->SetName("LTZone");
 n->AddComponent(ltzone);//,&n->LTZone);
 ltzone->Threshold=0;

 bool linkres=true;

  receptor=static_pointer_cast<NReceptor>(storage->TakeObject("NReceptor"));
  receptor->Gain=1;
  receptor->OutputAdaptationMode=0;
  receptor->InputAdaptationMode=0;
  receptor->MinOutputRange=0;
  receptor->MaxOutputRange=max_output;
  res=n->AddComponent(receptor);

  item.Id=receptor->GetLongId(n);
  conn.Id=ltzone->GetLongId(n);
  conn.Index=-1;
  linkres&=n->CreateLink(item,conn);

 if(!linkres)
  return 0;

 if(!res)
  return 0;

 return dynamic_pointer_cast<NAfferentNeuron>(n);
}

// --------------------------


}

#endif

