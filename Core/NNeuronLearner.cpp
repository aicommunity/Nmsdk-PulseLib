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

#ifndef NNEURONLEARNER_CPP
#define NNEURONLEARNER_CPP

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <cmath>
#include <sstream>
#include "NNeuronLearner.h"
#include "AutoPreset.h"
#include "AmplitudeNormalization.h"
#include "../../Nmsdk-PulseLib/Deploy/Include/Lib.h"
#include "../../Nmsdk-PulseLib/Core/NPulseChannel.h"
#include "../../Nmsdk-PulseLib/Core/NPulseChannelCable.h"
#include "../../Nmsdk-PulseLib/Core/NPulseLTZoneCommon.h"
#include "../../Rdk/Deploy/Include/rdk_cpp_init.h"


namespace NMSDK {

namespace {
std::string MakeLearnerSourceName(const int index1)
{
 return std::string("Source") + sntoa(index1);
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

double GetSafeIterationLength(const double spikes_frequency, const int time_step)
{
 const double kMinIterationLength = 1.0e-6;
 if(spikes_frequency <= 0.0 || time_step <= 0)
  return kMinIterationLength;
 
 const double raw_length = (1.0 / spikes_frequency) - (1.0 / static_cast<double>(time_step));
 if(raw_length < kMinIterationLength)
  return kMinIterationLength;
 
 return raw_length;
}
}

// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------

NNeuronLearner::NNeuronLearner(void):
 StructureBuildMode("StructureBuildMode",this,&NNeuronLearner::SetStructureBuildMode),
 PulseGeneratorClassName("PulseGeneratorClassName",this,&NNeuronLearner::SetPulseGeneratorClassName),
 NeuronClassName("NeuronClassName",this,&NNeuronLearner::SetNeuronClassName),
 SynapseClassName("SynapseClassName",this,&NNeuronLearner::SetSynapseClassName),
 CalculateMode("CalculateMode",this, &NNeuronLearner::SetCalculateMode),
 IsNeedToTrain("IsNeedToTrain",this,&NNeuronLearner::SetIsNeedToTrain),
 UseAutoPreset("UseAutoPreset",this,&NNeuronLearner::SetUseAutoPreset),
 Delay("Delay",this,&NNeuronLearner::SetDelay),
 SpikesFrequency("SpikesFrequency",this,&NNeuronLearner::SetSpikesFrequency),
 NumInputDendrite("NumInputDendrite",this,&NNeuronLearner::SetNumInputDendrite),
 MaxDendriteLength("MaxDendriteLength",this,&NNeuronLearner::SetMaxDendriteLength),
 InputPattern("InputPattern",this,&NNeuronLearner::SetInputPattern),
 AdditionalInputPattern("AdditionalInputPattern",this,&NNeuronLearner::SetAdditionalInputPattern),
 DendriteNeuronAmplitude("DendriteNeuronAmplitude",this),
 SomaNeuronAmplitude("SomaNeuronAmplitude",this),
 LTZThreshold("LTZThreshold",this,&NNeuronLearner::SetLTZThreshold),
 FixedLTZThreshold("FixedLTZThreshold",this,&NNeuronLearner::SetFixedLTZThreshold),
 TrainingLTZThreshold("TrainingLTZThreshold",this,&NNeuronLearner::SetTrainingLTZThreshold),
 UseFixedLTZThreshold("UseFixedLTZThreshold",this,&NNeuronLearner::SetUseFixedLTZThreshold),
 Output("Output",this),
 SynapseResistanceStep("SynapseResistanceStep", this, &NNeuronLearner::SetSynapseResistanceStep),
 DendriteLength("DendriteLength", this, &NNeuronLearner::SetDendriteLength),
 InitialSomaPotential("InitialSomaPotential", this, &NNeuronLearner::SetInitialSomaPotential),
 NumSynapse("NumSynapse", this, &NNeuronLearner::SetNumSynapse),
 ExperimentNum("ExperimentNum", this, &NNeuronLearner::SetExperimentNum),
 ExperimentMode("ExperimentMode", this, &NNeuronLearner::SetExperimentMode),
 EnableDebug("EnableDebug", this, &NNeuronLearner::SetEnableDebug)
{
 OldNumInputDendrite = 0;
 AutoPresetApplied = false;
 AutoPresetAwaitingEvaluation = false;
 Generators.clear();
 Neuron = NULL;
 
 // Флаг необходимости открыть файл с входными данными
 IsFirstFileStep = true;
}


NNeuronLearner::~NNeuronLearner(void)
{
 OldNumInputDendrite = 0;
}

// --------------------------



// --------------------------
// Методы управления параметрами
// --------------------------

/// Установка режима сборки структуры нейрона
bool NNeuronLearner::SetStructureBuildMode(const int &value)
{
 if(value > 0)
  Ready = false;
 return true;
}

/// Установка имени класса генераторов импульсов
bool NNeuronLearner::SetPulseGeneratorClassName(const std::string &value)
{
 Ready = false;
 return true;
}

/// Установка имени класса нейрона
bool NNeuronLearner::SetNeuronClassName(const std::string &value)
{
 Ready = false;
 return true;
}

/// Установка имени класса синапсов
bool NNeuronLearner::SetSynapseClassName(const std::string &value)
{
 Ready = false;
 return true;
}

/// Обнуление информации о паттерне, которому обучен нейрон, длинах дендритов и числе синапсов
bool NNeuronLearner::ZeroingTrainingPattern(void)
{
 // Паттерн, которому обучен нейрон
 MDMatrix<double> zero;
 zero.Assign(NumInputDendrite, 1, 0.0);
 if(Neuron)
  Neuron->TrainingPattern = zero;
 
 // Информация о структуре
 MDMatrix<int> temp;
 temp.Assign(NumInputDendrite, 1, 1);
 if(Neuron)
 {
  // Количество сегментов в дендритах
  Neuron->TrainingDendIndexes = temp;
  // Количество синапсов на входных сегментах дендритов
  Neuron->TrainingSynapsisNum = temp;
 }
 
 
 return true;
}

/// Установка используемого порога низкопороговой зоны нейрона
bool NNeuronLearner::SetLTZThreshold(const double &value)
{
 UEPtr<NPulseNeuron> n_in = GetComponentL<NPulseNeuron>(std::string("Neuron"),true);
 if(!n_in)
  return true;
 
 UEPtr<NLTZone> ltzone = n_in->GetComponentL<NLTZone>("LTZone");//GetLTZone();
 if(!ltzone)
  return true;
 
 ltzone->Threshold = value;
 if(fabs(value - FixedLTZThreshold) > 0.000001)
 {
  UseFixedLTZThreshold = false;
 }
 
 return true;
}

/// Установка (поднятие или опускание) флага необходимости обучения некоторому паттерну
bool NNeuronLearner::SetIsNeedToTrain(const bool &value)
{
 if(CalculateMode == 1 && !value)
 {
  ZeroingTrainingPattern();
 }
 
 CountIteration = 0;  // Обнуляем счетчик итераций
 IsFirstBeat = true;
 
 // При поднятии флага надо установить порогу LTZone учебное значение
 if(value)
 {
  SetLTZThreshold(TrainingLTZThreshold.GetData());
  LTZThreshold.SetDataDirect(TrainingLTZThreshold.GetData());
 }
 // При опускании флага надо установить фиксированное значение
 else
 {
  SetLTZThreshold(FixedLTZThreshold.GetData());
  LTZThreshold.SetDataDirect(FixedLTZThreshold.GetData());
 }
 return true;
}

bool NNeuronLearner::SetUseAutoPreset(const bool & /*value*/)
{
 Ready = false;
 return true;
}

/// Установка режима работы (обучение, распознавание) нейрона:
/// при поднятом флаге IsNeedToTrain происходит обучение, иначе - распознавание
/// 0 - аналог работы NeuronTrainer: после того, как нейрон изучил пример,
/// автоматически опускается флаг IsNeedToTrain, затем происходит распознавание
/// 1 - флаг IsNeedToTrain автоматически не опускается, режим предполагает внешнее управление флагом
bool NNeuronLearner::SetCalculateMode(const int &value)
{
 // Проверка корректности введённого значения
 if((value != 0) && (value != 1))
  return false;

// // Поднимаем флаг необходимости обучения
// SetIsNeedToTrain(true);
// IsNeedToTrain = true;

 CountIteration = 0;  // Обнуляем счетчик итераций
 IsFirstBeat = true;
 
 return true;
}

/// Установка времени задержки начала обучения относительно старта системы (сек)
bool NNeuronLearner::SetDelay(const double &value)
{
 for(int i = 0; i < int(Generators.size()); i++)
 {
  Generators[i]->Delay = value + InputPattern[i];
  Generators[i]->Reset();
 }
 return true;
}

/// Установка частоты генераторов (Гц)
bool NNeuronLearner::SetSpikesFrequency(const double &value)
{
 for(size_t i = 0; i < Generators.size(); i++)
 {
  Generators[i]->Frequency = value;
  Generators[i]->Reset();
 }
 
 return true;
}

/// Установка числа входных дендритов
bool NNeuronLearner::SetNumInputDendrite(const int &value)
{
 if(value < 1)
  return false;
 Ready = false;
 OldNumInputDendrite = NumInputDendrite;
 return true;
}

/// Установка значения максимальной длины дендритов (= числа сегментов в дендритах)
bool NNeuronLearner::SetMaxDendriteLength(const int &value)
{
 if(value < 1)
  return false;
 
 // Проверяем в нейроне соответствие новому условию
 for(int i = 0; i < NumInputDendrite; i++)
 {
  if(DendriteLength.empty())
   return true;
  
  // Если найдётся дендрит длиннее, чем теперь разрешено,
  // то укоротим дендрит до текущей максимальной возможной длины
  if(DendriteLength[i] > value)
  {
   DendriteLength[i] = value;
   
   // Удаляем связи генератора
   Generators[i]->DisconnectAll("Output");
   
   if(!Neuron)
    return true;
   
   // Обновляем информацию в нейроне о длинах дендритов
   if(Neuron->StructureBuildMode != 2)
   {
    Neuron->NumDendriteMembraneParts = 1;
   }
   else
   {
    vector<int> temp;
    temp = Neuron->NumDendriteMembranePartsVec;
    temp[i] = value;
    Neuron->NumDendriteMembranePartsVec = temp;
   }
   // Neuron->GetStorage()->FreeObjectsStorage();
   Neuron->Reset();
   // Neuron->GetStorage()->FreeObjectsStorage();
   
   // Находим последний фрагмент дендрита
   UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>(
    MakeLearnerDendriteName(i + 1, DendriteLength[i]), true);
   if(!dendrite)
    return true;
   
   // Меняем число синапсов на дендрите. Устанавливается то же, что и было
   dendrite->NumExcitatorySynapses = NumSynapse[i];
//   dendrite->GetStorage()->FreeObjectsStorage();
   dendrite->Build();
//   dendrite->GetStorage()->FreeObjectsStorage();

   // Для каждого синапса, кроме нулевого, так как он сразу создаётся с нужными настройками,
   // добавляем связь с генератором и меняем сопротивление
   for(int k = 0; k < NumSynapse[i]; k++)
   {
    NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
        std::string("ExcSynapse") + sntoa(k + 1), true);
    if(!synapse)
     continue;
    
    // Добавляем связь между текущим генератором и синапсом
    bool res = CreateLink(MakeLearnerSourceName(i + 1), "Output", synapse->GetLongName(this), "Input");
    
    if(!res || k == 0)
     continue;
    
    synapse->Resistance = SynapseResistanceStep;
   }
   Neuron->Reset();
  }
 }
 
 return true;
}

/// Установка паттерна для запоминания, закодированного по TTFS (содержит запаздывания входных сигналов для каждого дендрита)
bool NNeuronLearner::SetInputPattern(const MDMatrix<double> &value)
{
 for(int i = 0; i < int(Generators.size()); i++)
 {
  Generators[i]->Delay = Delay + value[i];
  Generators[i]->Reset();
 }
 
 // Поднимаем флаг первого такта итерации
 IsFirstBeat = true;
 // При смене паттерна обнуляем счётчик итераций
 CountIteration = 0;
 return true;
}

 /// Установка дополнительного паттерна, который изучается в экспериментах для получения промежуточных структур
bool NNeuronLearner::SetAdditionalInputPattern(const MDMatrix<double> &value)
{
 return true;
}

/// Установка значения порога низкопороговой зоны нейрона, устанавливаемого на время обучения
bool NNeuronLearner::SetTrainingLTZThreshold(const double &value)
{
 return true;
}

/// Установка фиксированного значения (значения по умолчанию) порога низкопороговой зоны нейрона
bool NNeuronLearner::SetFixedLTZThreshold(const double &value)
{
 return true;
}

/// Установка признака необходимости использования фиксированного порога низкопороговой зоны нейрона
bool NNeuronLearner::SetUseFixedLTZThreshold(const bool &value)
{
 if(value)
 {
  SetLTZThreshold(FixedLTZThreshold.GetData());
  LTZThreshold.SetDataDirect(FixedLTZThreshold.GetData());
 }
 
 return true;
}

/// Установка значения сопротивления добавляемых в процессе обучения возбуждающих синапсов
bool NNeuronLearner::SetSynapseResistanceStep(const double &value)
{

 // Меняем сопротивления у существующих нарощенных синапсов
 // Предполагается, что такие синапсы есть только на входных сегментах дендритов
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

/// Установка режима проведения экспериментов
bool NNeuronLearner::SetExperimentMode(const bool &value)
{
 if(!value)
 {
  Fin.close();
  Fout.close();
  CanChangeDendLength = true;
 }
 else
 {
  ExperimentNum.SetDataDirect(1);  // По умолчанию включаем 1-й эксперимент
  EpochCur = 1;
 }
 IsFirstFileStep = true;
 return true;
}

/// Установка значения массива длин дендритов (количеств сегментов в дендритах)
bool NNeuronLearner::SetDendriteLength(const std::vector<int> &value)
{
 OldDendriteLength = DendriteLength;
 
 // Нормализуем размер DendriteLength относительно текущего NumInputDendrite.
 // Сам вектор уже обновлён свойством до вызова сеттера, поэтому работаем
 // с текущим содержимым DendriteLength, а не с параметром value.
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

/// Массив значений максимумов потенциалов на выходах сегментов сомы,
/// когда нейрон находится в исходном состоянии, то есть все дендриты
/// состоят из одного сегмента и имеют только по одному тормозному и возбуждающему синапсу
bool NNeuronLearner::SetInitialSomaPotential(const std::vector<double> &value)
{
 // InitialSomaPotential уже содержит данные, скопированные из value до вызова сеттера.
 // Здесь гарантируем согласованный размер с NumInputDendrite.
 if(InitialSomaPotential.size() != static_cast<size_t>(NumInputDendrite))
 {
  std::vector<double> normalized(NumInputDendrite, 0.0);
  const size_t copyCount = std::min(normalized.size(), value.size());
  for(size_t i = 0; i < copyCount; ++i)
   normalized[i] = value[i];
  // Важно: чтобы избежать рекурсии через SetData, используем SetDataDirect.
  InitialSomaPotential.SetDataDirect(normalized);
 }
 return true;
}

/// Установка значения массива количеств возбуждающих синапсов на дендритах
bool NNeuronLearner::SetNumSynapse(const std::vector<int> &value)
{
 // NumSynapse уже обновлён свойством. Нормализуем размер, чтобы он совпадал
 // с текущим числом входных дендритов.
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

/// Установка номера эксперимента
/// 1 - PatternRecognition()
/// 2 - LearningSecondPattern()
bool NNeuronLearner::SetExperimentNum(const int &value)
{
 CalculateMode.SetDataDirect(1);
 SetCalculateMode(1);
 IsFirstFileStep = true;
 if(value == 1)
 {
  IsNeedToTrain.SetDataDirect(false);
  SetIsNeedToTrain(false);
 }
 if(value == 2)
 {
  IsNeedToTrain.SetDataDirect(true);
  SetIsNeedToTrain(true);
 }
 return true;
}

/// Установка флага включения DEBUG-логирования.
/// Само значение уже сохранено в свойстве, дополнительных действий не требуется.
bool NNeuronLearner::SetEnableDebug(const bool & /*value*/)
{
 return true;
}

// --------------------------



// --------------------------
// Системные методы управления объектом
// --------------------------

/// Выделяет память для новой чистой копии объекта этого класса
NNeuronLearner* NNeuronLearner::New(void)
{
 return new NNeuronLearner;
}

UComponent* NNeuronLearner::NewStatic(void)
{
 return new NNeuronLearner;
}

// --------------------------



// --------------------------
// Скрытые методы управления компонентами
// --------------------------

/// Выполняет завершающие пользовательские действия
/// при добавлении дочернего компонента в этот объект
// Метод будет вызван только если comp был успешно добавлен в список компонент
bool NNeuronLearner::AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer)
{
 return true;
}

/// Выполняет предварительные пользовательские действия
/// при удалении дочернего компонента из этого объекта
// Метод будет вызван только если comp существует в списке компонент
bool NNeuronLearner::ADelComponent(UEPtr<UContainer> comp)
{
 return true;
}

// --------------------------



// --------------------------
// Скрытые методы управления счетом
// --------------------------

/// Осуществляет сборку структуры в соответствии с выбранными значениями параметров
bool NNeuronLearner::BuildStructure()
{
 bool res(true);
 try
 {
 // Preserve a configured input pattern across structural rebuilds. It is also
 // used to estimate the initial topology when UseAutoPreset is enabled.
 std::vector<double> configured_input_pattern;
 if(InputPattern.GetCols() > 0)
 {
  const int copy_count = std::min(NumInputDendrite.GetData(), InputPattern.GetRows());
  configured_input_pattern.resize(static_cast<size_t>(std::max(0, copy_count)), 0.0);
  for(int i = 0; i < copy_count; ++i)
   configured_input_pattern[static_cast<size_t>(i)] = InputPattern(i, 0);
 }

 // Cоздаём нейрон
 Neuron = AddMissingComponent<NPulseNeuron>(std::string("Neuron"), NeuronClassName);
 Neuron->SetCoord(MVector<double,3>(8.7 + 1 * 7, 1.67, 0));
 
 // Устанавливаем количество сом
 Neuron->NumSomaMembraneParts = NumInputDendrite;
 
 // Перед настройкой дендритов синхронизируем размер векторов,
 // завязанных на NumInputDendrite, чтобы избежать выхода за границы
 // при последующей работе с DendriteLength/OldDendriteLength.
 if(DendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if(DendriteLength.size() < static_cast<size_t>(NumInputDendrite))
   DendriteLength.resize(NumInputDendrite, 1);
  else
   DendriteLength.resize(NumInputDendrite);
 }
 
 if(OldDendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if(OldDendriteLength.size() < static_cast<size_t>(NumInputDendrite))
   OldDendriteLength.resize(NumInputDendrite, 1);
  else
   OldDendriteLength.resize(NumInputDendrite);
 }
 
 // Устанавливаем количество и длину дендритов
 if(Neuron->StructureBuildMode != 2)
 {
  Neuron->NumDendriteMembraneParts = 1;
 }
 else
 {
  // Обновляем информацию в нейроне
  Neuron->NumDendriteMembranePartsVec = DendriteLength;
 }
 // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
// if(Neuron && Neuron->GetStorage())
  // Neuron->GetStorage()->FreeObjectsStorage();

// Удаляем лишние генераторы
for(int i = NumInputDendrite; i < OldNumInputDendrite; i++)
{
 DelComponent(std::string("Source") + sntoa(i + 1));
}

// Инициализируем генераторы импульсов
 Generators.resize(NumInputDendrite);
 for(int i = 0; i < NumInputDendrite; i++)
 {
  Generators[i] = AddMissingComponent<NPulseGeneratorTransit>(std::string("Source") + sntoa(i + 1), PulseGeneratorClassName);
  Generators[i]->SetCoord(MVector<double,3>(6.7, 1.67 + i * 2, 0));
  Generators[i]->Frequency = SpikesFrequency;
 }
 
 // Разрываем выходные связи генераторов
 for(int i = 0; i < NumInputDendrite; i++)
 {
  Generators[i]->DisconnectAll("Output");
 }
 
 // Массив количества синапсов на дендрите
 // При необходимости меняем размер
 if(NumInputDendrite != NumSynapse.size())
  NumSynapse.resize(NumInputDendrite, 1);
 
 // Устанавливаем на дендритах необходиме количество синапсов
 for(int i = 0; i < NumInputDendrite; i++)
 {
  // Удаляем избыточные синапсы на сегменте дендрита, который раньше был входным
  if((i < OldDendriteLength.size()) && (i < DendriteLength.size()) && (OldDendriteLength[i] < DendriteLength[i]))
  {
   UEPtr<NPulseMembrane> previnputsegmentofdendrite = Neuron->GetComponentL<NPulseMembrane>("Dendrite" + sntoa(i + 1) +
    "_" + sntoa(OldDendriteLength[i]), true);
   if(previnputsegmentofdendrite)
   {
    previnputsegmentofdendrite->NumExcitatorySynapses = 1;
    previnputsegmentofdendrite->Build();
   }
  }
  
  // Находим входной сегмент дендрита
  UEPtr<NPulseMembrane> inputsegmentofdendrite = Neuron->GetComponentL<NPulseMembrane>("Dendrite" + sntoa(i + 1) +
   + "_" + sntoa(DendriteLength[i]), true);
  if(!inputsegmentofdendrite)
   continue;
  
  // Меняем число синапсов на дендрите. Устанавливается то же, что и было
  inputsegmentofdendrite->NumExcitatorySynapses = NumSynapse[i];
//  dendrite->GetStorage()->FreeObjectsStorage();
  inputsegmentofdendrite->Build();
//  dendrite->GetStorage()->FreeObjectsStorage();
 }
 
 // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
 // Neuron->GetStorage()->FreeObjectsStorage();
 
 // Добавляем связи между генераторами и синапсами, меняем сопротивление синапсов
 for(int numdend = 0; numdend < NumInputDendrite; numdend++)
 {
  // Находим входной сегмент дендрита
  UEPtr<NPulseMembrane> segmentofdendrite = Neuron->GetComponentL<NPulseMembrane>("Dendrite" + sntoa(numdend + 1) +
   + "_" + sntoa(DendriteLength[numdend]), true);
  // Для каждого синапса
  for(int numsyn = 0; numsyn < NumSynapse[numdend]; numsyn++)
  {
   NPulseSynapseCommon *synapse = segmentofdendrite->GetComponentL<NPulseSynapseCommon>(
       std::string("ExcSynapse") + sntoa(numsyn + 1), true);
   
   if(!synapse)
   {
    LogMessageEx(RDK_EX_DEBUG, __FUNCTION__, std::string("Can't create link because synapse not exists: "));
    continue;
   }
   
   // Меняем сопротивление
   if(numsyn != 0)
    synapse->Resistance = SynapseResistanceStep;
   
   // Устанавливаем связь
   if(!CheckLink("Source" + sntoa(numdend + 1), "Output", synapse->GetLongName(this), "Input"))
    res &= CreateLink("Source" + sntoa(numdend + 1), "Output", synapse->GetLongName(this), "Input");
   
   if(!res)
    continue;
  }
 }
 // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
 // Neuron->GetStorage()->FreeObjectsStorage();

 if(!InitializeDendriteSubtrees())
  return false;
 
 // Задаём размеры и начальные значения параметров обучения
 IsFirstBeat = true; // Флаг первого такта в рамках итерации расчёта нейрона
 // Максимальная суммарная амплитуда нейрона, снятая на дендрите
 DendriteNeuronAmplitude.Assign(1 + NumInputDendrite, 1, 0.0);
 // Максимальная суммарная амплитуда нейрона, снятая на соме
 SomaNeuronAmplitude.Assign(1 + NumInputDendrite, 1, 0.0);
 
 // Для первой итерации устанавливаем,
 // что все дендриты не должны расти
 DendStatus.assign(NumInputDendrite, 0);
 // как и синапсы
 SynapseStatus.assign(NumInputDendrite, 0);

// Массив значений потенциалов на выходах дендритов при их единичной длине
{
 std::vector<double> cur = InitialSomaPotential; // локальная копия текущих значений
 if(cur.size() != static_cast<size_t>(NumInputDendrite))
 {
  // сохраняем первые элементы, просто меняя размер
  cur.resize(NumInputDendrite, 0.0);
  // без повторного вызова сеттера, чтобы не вызвать рекурсию
  InitialSomaPotential.SetDataDirect(cur);
 }
}

 // Время для каждой сомы, когда амплитуда выходного сигнала на ней максимальна в течение итерации
 TimeOfMaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 MaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 double period = 1.0 / SpikesFrequency + 0.001;
 // Текущая рассинхронизация сигналов на сомах
 Dissynchronization.assign(NumInputDendrite, period);
 Dissynchronization[NumInputDendrite - 1] = 0.0;
 // Разница между текущей амплитудой на соме и исходной
 AmpDifference.assign(NumInputDendrite, 0.0);
 
 
 InputPattern.Resize(NumInputDendrite, 1, 0.0);
 for(size_t i = 0; i < configured_input_pattern.size() && i < static_cast<size_t>(NumInputDendrite); ++i)
  InputPattern(static_cast<int>(i), 0) = configured_input_pattern[i];
 PrevInputPattern.Assign(NumInputDendrite, 1, -1.0);  // Начальное значение предыдущего паттерна
 AdditionalInputPattern.Resize(NumInputDendrite, 1, 0.0);
 return true;
 }
 catch(const UException &ex)
 {
  try
  {
   if(RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "NNeuronLearner::BuildStructure: UException number=" << ex.GetNumber()
        << ", type=" << ex.GetType()
        << ", file=" << ex.GetExFileName()
        << ", line=" << ex.GetExLineNumber()
        << ", what=" << ex.what();
    RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronLearner", oss.str(), ex.GetNumber());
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
   oss << "NNeuronLearner::BuildStructure: std::exception what=" << ex.what()
       << ", NumInputDendrite=" << NumInputDendrite.GetData()
       << ", OldNumInputDendrite=" << OldNumInputDendrite
       << ", DendriteLength.size=" << DendriteLength.size()
       << ", OldDendriteLength.size=" << OldDendriteLength.size()
       << ", NumSynapse.size=" << NumSynapse.size();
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
   {
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronLearner::BuildStructure: unknown exception");
   }
  }
  catch(...)
  {
  }
  throw;
 }
}


/// Восстановление настроек по умолчанию и сброс процесса счета
bool NNeuronLearner::ADefault(void)
{
 Generators.clear();
 StructureBuildMode = 1;
 CalculateMode = 0;
 PulseGeneratorClassName = "NPulseGeneratorTransit";
 NeuronClassName = "NSPNeuronGen";
 SynapseClassName = "NPSynapseBio";
 IsNeedToTrain = true;
 ExperimentMode = false;
 Delay = 0.1;
 SpikesFrequency = 1.5;
 NumInputDendrite = 1;
 OldNumInputDendrite = 0;
 MaxDendriteLength = 100;
 UseAutoPreset = false;
 AutoPresetApplied = false;
 AutoPresetAwaitingEvaluation = false;
 
 // Настройки порога
 LTZThreshold = 100;
 FixedLTZThreshold = 0.0115;
 TrainingLTZThreshold = 100;
 UseFixedLTZThreshold = false;
 
 // Паттерны
 InputPattern.Resize(NumInputDendrite, 1);
 AdditionalInputPattern.Resize(NumInputDendrite, 1);
 PrevInputPattern.Assign(NumInputDendrite, 1, -1.0);
 
 // Для графиков
 DendriteNeuronAmplitude.Assign(NumInputDendrite, 1, 0.0);
 SomaNeuronAmplitude.Assign(NumInputDendrite, 1, 0.0);
 Output.Assign(NumInputDendrite, 1, 0.0);
 
 SynapseResistanceStep = 1.0e9;
 DendriteLength.assign(NumInputDendrite, 1);
 OldDendriteLength.assign(NumInputDendrite, 1);
 NumSynapse.assign(NumInputDendrite, 1);
 
 CountIteration = 0;
 ExperimentNum = 0;  // номер по умолчанию, эксперимента нет
 EpochCur = 0;
 CanChangeDendLength = true;
 
 IsWritten = false; // Флаг позволяющий записать выходные данные в файл
 
 // Задаём размеры и начальные значения параметров обучения
 IsFirstBeat = true; // Флаг первого такта в рамках итерации расчёта нейрона
 
 // Максимальная суммарная амплитуда нейрона, снятая на дендрите
 DendriteNeuronAmplitude.Assign(NumInputDendrite + 1, 1, 0.0);
 // Максимальная суммарная амплитуда нейрона, снятая на соме
 SomaNeuronAmplitude.Assign(NumInputDendrite + 1, 1, 0.0);
 InitialSomaPotential.assign(NumInputDendrite, 0.0);
 // Максимальные амплитуды выходного сигнала на сомах для данной итерации
 MaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 // Время для каждой сомы, когда амплитуда выходного сигнала на ней максимальна в течение итерации
 TimeOfMaxIterSomaAmp.assign(NumInputDendrite, 0.0);
 // Текущая рассинхронизация сигналов на сомах
 Dissynchronization.assign(NumInputDendrite, 1.0 / SpikesFrequency + 0.001);
 // Разница между текущей амплитудой на соме и исходной
 AmpDifference.assign(NumInputDendrite, 0.0);
 
 // Для первой итерации устанавливаем, что все дендриты не должны расти
 DendStatus.assign(NumInputDendrite, 0);
 // как и синапсы
 SynapseStatus.assign(NumInputDendrite, 0);
 
 return true;
}

/// Инициализирует новый сегмент дендрита вместе с каналом и синапсами.
/// Reset() перестраивает контейнер, но не вызывает Init() для компонентов,
/// которые были добавлены после первичной инициализации нейрона.
bool NNeuronLearner::InitializeDendriteSubtrees(const int dendrite_index)
{
 if(!Neuron)
  return false;

 const int first_dendrite = (dendrite_index >= 0) ? dendrite_index : 0;
 const int end_dendrite = (dendrite_index >= 0) ? dendrite_index + 1 : NumInputDendrite;
 if(first_dendrite < 0 || end_dendrite > NumInputDendrite)
  return false;

 for(int current_dendrite = first_dendrite; current_dendrite < end_dendrite; ++current_dendrite)
 {
  int dendrite_length = Neuron->NumDendriteMembraneParts;
  if(Neuron->StructureBuildMode == 2)
  {
   if(current_dendrite >= static_cast<int>(Neuron->NumDendriteMembranePartsVec.size()))
    return false;
   dendrite_length = Neuron->NumDendriteMembranePartsVec[static_cast<size_t>(current_dendrite)];
  }

  for(int segment_index = 1; segment_index <= dendrite_length; ++segment_index)
  {
   UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>(
       MakeLearnerDendriteName(current_dendrite + 1, segment_index), true);
   if(!dendrite)
   {
    LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
        std::string("Missing dendrite segment: ") +
        MakeLearnerDendriteName(current_dendrite + 1, segment_index));
    return false;
   }

   if(!dendrite->IsInit())
    dendrite->Init();

   UEPtr<NPulseChannelCommon> exc_channel =
       dendrite->GetComponentL<NPulseChannelCommon>("ExcChannel", true);
   if(!exc_channel)
   {
    LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
        std::string("Missing excitatory channel in dendrite subtree: ") +
        MakeLearnerDendriteName(current_dendrite + 1, segment_index));
    return false;
   }
   if(!exc_channel->IsInit())
    exc_channel->Init();

   for(int synapse_index = 1; synapse_index <= dendrite->NumExcitatorySynapses; ++synapse_index)
   {
    UEPtr<NPulseSynapseCommon> synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
        std::string("ExcSynapse") + sntoa(synapse_index), true);
    if(!synapse)
    {
     LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
         std::string("Missing excitatory synapse in dendrite subtree: ") +
         MakeLearnerDendriteName(current_dendrite + 1, segment_index) +
         ".ExcSynapse" + sntoa(synapse_index));
     return false;
    }
    if(!synapse->IsInit())
     synapse->Init();
    if(!synapse->IsInit())
    {
     LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
         std::string("Failed to initialize excitatory synapse in dendrite subtree: ") +
         MakeLearnerDendriteName(current_dendrite + 1, segment_index) +
         ".ExcSynapse" + sntoa(synapse_index));
     return false;
    }
   }

   if(!dendrite->IsInit() || !exc_channel->IsInit())
   {
    LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
        std::string("Failed to initialize dendrite subtree: ") +
        MakeLearnerDendriteName(current_dendrite + 1, segment_index));
    return false;
   }
  }
 }

 return true;
}


/// Обеспечивает сборку внутренней структуры объекта после настройки параметров
// Автоматически вызывает метод Reset() и выставляет Ready в true
// в случае успешной сборки
bool NNeuronLearner::ABuild(void)
{
 bool res(true);
 if(StructureBuildMode == 1)
 {
  res = BuildStructure();
  if(!res)
   return false;
 }
 
 return true;
}

void NNeuronLearner::UpdateComputationOrder(void)
{
 int position = 0;
 for(size_t i = 0; i < Generators.size(); ++i)
 {
  if(Generators[i])
   SetComponentPosition(Generators[i]->GetName(), position++);
 }
 if(Neuron)
  SetComponentPosition(Neuron->GetName(), position++);
}


/// Сброс процесса счета
bool NNeuronLearner::AReset(void)
{
 // Устанавливаем значение порога по умолчанию
 UEPtr<NPulseNeuron> n_in = GetComponentL<NPulseNeuron>(std::string("Neuron"),true);
 if(!n_in)
  return true;
 
 UEPtr<NLTZone> ltzone = n_in->GetComponentL<NLTZone>("LTZone");
 if(!ltzone)
  return true;
 
 ltzone->Threshold = LTZThreshold;
 
 // Задаём воходной паттерн на генераторах
 for(size_t i = 0; i < Generators.size(); i++)
 {
  Generators[i]->Delay = Delay + InputPattern[i];
  Generators[i]->Frequency = SpikesFrequency;
  Generators[i]->Reset();
 }
 Output.ToZero();
 
 return true;
}

bool NNeuronLearner::ApplyAutoPresetToFreshNeuron()
{
 if(AutoPresetApplied || !UseAutoPreset || !IsNeedToTrain)
  return true;

 // Estimate only for a cold one-segment/one-synapse topology. Saved or
 // incrementally learned structures are deliberately left unchanged.
 bool is_fresh = DendriteLength.size() == static_cast<size_t>(NumInputDendrite)
              && NumSynapse.size() == static_cast<size_t>(NumInputDendrite);
 for(int i = 0; is_fresh && i < NumInputDendrite; ++i)
  is_fresh = DendriteLength[static_cast<size_t>(i)] == 1
          && NumSynapse[static_cast<size_t>(i)] == 1;

 if(!is_fresh)
 {
  AutoPresetApplied = true;
  if(RDK::GetLogger())
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner::ApplyAutoPresetToFreshNeuron",
    "Skipped: the configured topology is not a fresh one-segment/one-synapse structure.");
  return true;
 }

 AutoPresetApplied = true;
 std::string failure;
 std::vector<int> estimated_lengths(static_cast<size_t>(NumInputDendrite), 1);

 if(NumInputDendrite < 1)
  failure = "NumInputDendrite must be positive";
 else if(InputPattern.GetRows() != NumInputDendrite || InputPattern.GetCols() != 1)
  failure = "InputPattern shape does not match NumInputDendrite x 1";
 else if(!Neuron || Neuron->StructureBuildMode != 2)
  failure = "the neuron must use per-dendrite StructureBuildMode=2";
 else if(Generators.size() != static_cast<size_t>(NumInputDendrite))
  failure = "input generators are not ready";

 std::vector<double> pattern;
 std::vector<double> membrane_time_constants;
 double pulse_length = 0.0;
 if(failure.empty())
 {
  pattern.resize(static_cast<size_t>(NumInputDendrite));
  membrane_time_constants.resize(static_cast<size_t>(NumInputDendrite));
  for(int i = 0; i < NumInputDendrite; ++i)
  {
   const double delay = InputPattern(i, 0);
   if(!std::isfinite(delay))
   {
    failure = "InputPattern contains a non-finite delay";
    break;
   }
   pattern[static_cast<size_t>(i)] = delay;

   UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>(
    MakeLearnerDendriteName(i + 1, 1), true);
   if(!dendrite)
   {
    failure = "an initial dendrite membrane is missing";
    break;
   }

   UEPtr<NPulseChannel> exc_channel = dendrite->GetComponentL<NPulseChannel>("ExcChannel", true);
   if(exc_channel)
   {
    membrane_time_constants[static_cast<size_t>(i)] =
     exc_channel->Resistance.GetData() * exc_channel->Capacity.GetData();
   }
   else
   {
    UEPtr<NPulseChannelCable> cable_channel =
     dendrite->GetComponentL<NPulseChannelCable>("ExcChannel", true);
    if(!cable_channel)
    {
     failure = "the excitatory membrane channel does not expose an RC time constant";
     break;
    }
    membrane_time_constants[static_cast<size_t>(i)] =
     cable_channel->CableMembraneResistance.GetData() * cable_channel->Cm.GetData();
   }

   if(!std::isfinite(membrane_time_constants[static_cast<size_t>(i)])
      || membrane_time_constants[static_cast<size_t>(i)] <= 0.0)
   {
    failure = "an excitatory membrane RC time constant is not positive and finite";
    break;
   }
  }
 }

 if(failure.empty())
 {
  if(!Generators[0])
   failure = "the first input generator is missing";
  else
   pulse_length = Generators[0]->PulseLength.GetData();
  if(failure.empty() && (!std::isfinite(pulse_length) || pulse_length < 0.0))
   failure = "the input pulse length is invalid";
  for(size_t i = 1; failure.empty() && i < Generators.size(); ++i)
  {
   if(!Generators[i]
      || !std::isfinite(Generators[i]->PulseLength.GetData())
      || std::fabs(Generators[i]->PulseLength.GetData() - pulse_length) > 1.0e-12)
    failure = "input generators use different pulse lengths";
  }
 }

 if(failure.empty())
 {
  const double maximum_delay = *std::max_element(pattern.begin(), pattern.end());
  for(size_t i = 0; i < pattern.size(); ++i)
  {
   const double bias = maximum_delay - pattern[i];
   if(bias < 0.0 || (bias != 0.0 && bias < pulse_length))
   {
    failure = "input delay spread is shorter than the input pulse length";
    break;
   }
  }
 }

 if(failure.empty())
 {
  try
  {
   Auto_Preset estimator;
   PushParam preset_input;
   preset_input.pattern = pattern;
   preset_input.vectorT = membrane_time_constants;
   preset_input.tau = pulse_length;
   estimator.setFirstState(preset_input);
   const GetRecParam estimate = estimator.getResult();
   if(estimate.recomDendriteLength.size() != static_cast<size_t>(NumInputDendrite))
    failure = "Auto_Preset returned an invalid number of dendrite lengths";
   else
   {
    const int max_length = std::max(1, MaxDendriteLength.GetData());
    for(int i = 0; i < NumInputDendrite; ++i)
    {
     const double length = estimate.recomDendriteLength[static_cast<size_t>(i)];
     if(!std::isfinite(length))
     {
      failure = "Auto_Preset returned a non-finite dendrite length";
      break;
     }
     const double bounded_length = std::max(1.0, std::min(static_cast<double>(max_length), length));
     estimated_lengths[static_cast<size_t>(i)] = static_cast<int>(std::round(bounded_length));
    }
    // The last input is the synchronization reference in NNeuronLearner.
    estimated_lengths.back() = 1;
   }
  }
  catch(const std::exception &ex)
  {
   failure = std::string("Auto_Preset failed: ") + ex.what();
  }
  catch(...)
  {
   failure = "Auto_Preset failed with an unknown exception";
  }
 }

 if(!failure.empty())
 {
  std::fill(estimated_lengths.begin(), estimated_lengths.end(), 1);
  if(RDK::GetLogger())
   RDK::GetLogger()->LogMessageEx(RDK_EX_WARNING, "NNeuronLearner::ApplyAutoPresetToFreshNeuron",
    std::string("Initial dendrite estimate failed; using lengths of 1: ") + failure);
 }
 else if(RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "Auto_Preset initial DendriteLength=[";
  for(size_t i = 0; i < estimated_lengths.size(); ++i)
  {
   if(i) oss << ',';
   oss << estimated_lengths[i];
  }
  oss << "] (NumSynapse unchanged).";
  RDK::GetLogger()->LogMessageEx(RDK_EX_INFO, "NNeuronLearner::ApplyAutoPresetToFreshNeuron", oss.str());
 }

 // The cold-start topology before estimation has one segment per dendrite.
 OldDendriteLength.assign(static_cast<size_t>(NumInputDendrite), 1);
 DendriteLength.SetDataDirect(estimated_lengths);
 if(failure.empty() && !BuildStructure())
  return false;
 return true;
}


/// Сравнивает поэлементно значения входных паттернов
/// prev_input_pattern - входной паттерн на предыдущей итерации обучения
/// input_pattern - входной паттерн на текущей итерации обучения
/// e - допустимая погрешность различия элементов, при непревышении которой элементы считаются одинаковыми
bool NNeuronLearner::CompareInputPatterns(MDMatrix<double> prev_input_pattern, MDMatrix<double> input_pattern, double e)
{
 bool res(true);
 for(int i = 0; i < NumInputDendrite; i++)
 {
  // Если хотя бы для одного входа разница превышает допустимую погрешность,
  // то считаем, что паттерны разные
  if(fabs(prev_input_pattern[i] - input_pattern[i]) > e)
  {
   res = false;
   break;
  }
 }
 return res;
}


/// Изменение длины дендрита (числа сегментов в дендрите) num
bool NNeuronLearner::ChangeDendriteLength(int num)
{
 bool res(true); // Переменная для возвращения результата функции
 
 // Если не нужно менять длину дендритов - ничего не делаем
 if(!DendStatus[num])
 {
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeDendriteLength: num=" << num
       << " skipped, DendStatus=0, length=" << DendriteLength[num];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
  }
  return true;
 }
 
 
 // Если требуется удалить единственный оставшийся блок дендрита, то
 // считаем, что достигнута оптимальная длина дендрита
 if((DendStatus[num] == -1) && (DendriteLength[num] < 2))
 {
  DendStatus[num] = 0;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeDendriteLength: num=" << num
       << " can't shrink below 1, length=" << DendriteLength[num];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
  }
  return true;
 }
 
 
 // Необходимо увеличить длину дендрита
 if(DendStatus[num] == 1)
 {
  // Проверяем условие на максимальную длину дендритов
  if(DendriteLength[num] >= MaxDendriteLength)
  {
   DendStatus[num] = 0;
   if(EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "ChangeDendriteLength: num=" << num
        << " reached MaxDendriteLength=" << MaxDendriteLength.GetData()
        << " current length=" << DendriteLength[num];
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
   }
   return true;
  }
 }
 
 
 // Изменяем информацию о числе дендритов в NeuronLearner
 OldDendriteLength[num] = DendriteLength[num];
 DendriteLength[num] += DendStatus[num];
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "ChangeDendriteLength: num=" << num
      << " new length=" << DendriteLength[num]
      << " old length=" << OldDendriteLength[num]
      << " DendStatus=" << DendStatus[num];
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
 }
 
 
 // Удаляем связи генератора с синапсами
 Generators[num]->DisconnectAll("Output");
 
 
 // Изменяем информацию о числе участков дендритов в модели нейрона
 if(Neuron->StructureBuildMode != 2)
 {
  if(Neuron->NumDendriteMembraneParts != DendriteLength[num])
  {
   Neuron->NumDendriteMembraneParts = DendriteLength[num];
   // Neuron->GetStorage()->FreeObjectsStorage();
   Neuron->Reset();
   // Neuron->GetStorage()->FreeObjectsStorage();
  }
 }
 else
 {
  Neuron->NumDendriteMembranePartsVec = DendriteLength;
  // Neuron->GetStorage()->FreeObjectsStorage();
  Neuron->Reset();
  // Neuron->GetStorage()->FreeObjectsStorage();
  
  // Убеждаемся, что длина изменилась корректно
  int templength = Neuron->NumDendriteMembranePartsVec[num];
  if(DendriteLength[num] != templength)
  {
   LogMessageEx(RDK_EX_WARNING, __FUNCTION__, "Incorrect dendtic length after INCREASE. Need " +
    sntoa(DendriteLength[num]) + " current length " + sntoa(templength));
  }
 }
 
 
 // Если добавился дендрит, то на предыдущем нужно оставить только 1 синапс
 if((DendStatus[num] == 1) && (DendriteLength[num] > 1))
 {
  UEPtr<NPulseMembrane> prevdendrite = Neuron->GetComponentL<NPulseMembrane>("Dendrite" + sntoa(num + 1) +
   "_" + sntoa(DendriteLength[num] - 1), true);
  if(!prevdendrite)
   return true;
  
  prevdendrite->NumExcitatorySynapses = 1;
//  prevdendrite->GetStorage()->FreeObjectsStorage();
  prevdendrite->Build();
//  prevdendrite->GetStorage()->FreeObjectsStorage();
 }
 
 
 // Изменяем количество синапсов в новом дендрите
 UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>("Dendrite" + sntoa(num + 1) +
  "_" + sntoa(DendriteLength[num]), true);
 if(!dendrite)
  return true;
 dendrite->NumExcitatorySynapses = NumSynapse[num];
// dendrite->GetStorage()->FreeObjectsStorage();
 dendrite->Build();
// dendrite->GetStorage()->FreeObjectsStorage();


 // Добавляем связи между текущим генератором и синапсами на новом дендрите
 for(int i = 0; i < NumSynapse[num]; i++)
 {
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
      std::string("ExcSynapse") + sntoa(i + 1), true);
  if(!synapse)
   return true;
  
  res &= CreateLink("Source" + sntoa(num + 1), "Output", synapse->GetLongName(this), "Input");
  if(!res)
   return true;
  
  if(i > 0)
   synapse->Resistance = SynapseResistanceStep;

  // Synapses added to an already initialized dendrite are not initialized by
  // AddComponent(). Without Init(), Calculate() returns before ACalculate2(),
  // so the new synapse is present in the model and linked but never emits.
  if(!synapse->IsInit())
   synapse->Init();
  if(!synapse->IsInit())
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
       "Failed to initialize synapse " + synapse->GetLongName(this));
   return false;
  }
 }
 
 // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
 // Neuron->GetStorage()->FreeObjectsStorage();

 if(!InitializeDendriteSubtrees(Neuron->StructureBuildMode == 2 ? num : -1))
  return false;
 
 return true;
}


/// Изменение числа возбуждающих синапсов на входном сегменте дендрита num
bool NNeuronLearner::ChangeSynapseNumber(int num)
{
 bool res(true); // Переменная для возвращения результата функции
 
 // Если не нужно менять число синапсов - ничего не делаем
 if(!SynapseStatus[num])
 {
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeSynapseNumber: num=" << num
       << " skipped, SynapseStatus=0, NumSynapse=" << NumSynapse[num];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
  }
  return true;
 }
 
 // Если требуется удалить единственный оставшийся синапс, то
 // считаем, что достигнуто оптимальное количество синапсов
 if((SynapseStatus[num] == -1) && (NumSynapse[num] < 2))
 {
  SynapseStatus[num] = 0;
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ChangeSynapseNumber: num=" << num
       << " can't shrink below 1, NumSynapse=" << NumSynapse[num];
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
  }
  return true;
 }
 
 // Изменяем информацию о количестве синапсов в NeuronLearner
 NumSynapse[num] += SynapseStatus[num];
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "ChangeSynapseNumber: num=" << num
      << " new NumSynapse=" << NumSynapse[num]
      << " SynapseStatus=" << SynapseStatus[num];
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
 }
 
 // Находим последний фрагмент дендрита
 UEPtr<NPulseMembrane> dendrite = Neuron->GetComponentL<NPulseMembrane>("Dendrite" + sntoa(num + 1) +
  "_" + sntoa(DendriteLength[num]), true);
 if(!dendrite)
  return true;
 
 // Если надо удалить синапс, то прежде разрываем его связи
 if(SynapseStatus[num] == -1)
 {
  // NumSynapse[num] already decremented above; disconnect the synapse that will be removed (old last = newCount+1).
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
      std::string("ExcSynapse") + sntoa(NumSynapse[num] + 1), true);
  if(synapse)
   synapse->DisconnectAll();
 }
 
 // Изменяем количество синапсов в дендрите
 dendrite->NumExcitatorySynapses = NumSynapse[num];
// dendrite->GetStorage()->FreeObjectsStorage();
 dendrite->Build();
// dendrite->GetStorage()->FreeObjectsStorage();

 // Если добавился синапс
 if(SynapseStatus[num] == 1)
 {
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
      std::string("ExcSynapse") + sntoa(NumSynapse[num]), true);
  if(!synapse)
   return true;
  
  // Меняем у него сопротивление
  synapse->Resistance = SynapseResistanceStep;
  
  // Создаём связь
  if(!CheckLink("Source" + sntoa(num + 1), "Output", synapse->GetLongName(this), "Input"))
   res &= CreateLink("Source" + sntoa(num + 1), "Output", synapse->GetLongName(this), "Input");
  
  if(!res)
   return true;

  // A component added to an already initialized dendrite is not initialized
  // automatically. Make the new synapse calculable before resetting the
  // neuron; otherwise its serialized links exist while Calculate() skips it.
  if(!synapse->IsInit())
   synapse->Init();
  if(!synapse->IsInit())
  {
   LogMessageEx(RDK_EX_ERROR, __FUNCTION__,
       "Failed to initialize synapse " + synapse->GetLongName(this));
   return false;
  }
 }

  // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
 // Neuron->GetStorage()->FreeObjectsStorage();
 
 return true;
}


/// Измерение значение потенциала на выходе сегментов сомы. Вызывается на каждом такте,
/// чтобы определить максимальное значение потенциала и время его фиксации
/// в течение текущей итерации
bool NNeuronLearner::MeasureMaxPotentialAndTime(void)
{
 // Текущее значение амплитуды сомы
 double currentsomaamp;
 
 // Для каждой сомы ищем максимальную амплитуду
 for(int i = 0; i < NumInputDendrite; i++)
 {
  // Находим сому
  UEPtr<NPulseMembrane> soma = Neuron->GetComponentL<NPulseMembrane>("Soma"+sntoa(i+1),true);
  
  if(!soma)
   return true;
  
  // Снимаем амплитуду
  currentsomaamp = soma->SumPotential(0,0);
  
  // Проверяем условие на максимум
  if(currentsomaamp >= MaxIterSomaAmp[i])
  {
   // Запоминаем новые значения максимума и его времени
   MaxIterSomaAmp[i] = currentsomaamp;
   TimeOfMaxIterSomaAmp[i] = Environment->GetTime().GetDoubleTime();
   
   if(EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "MeasureMaxPotentialAndTime: soma=" << i
        << " amp=" << currentsomaamp
        << " t=" << TimeOfMaxIterSomaAmp[i];
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
   }
   
   // Для начального участка дендрита запоминаем выходную амплитуду
   if(DendriteLength[i] == 1 && NumSynapse[i] && currentsomaamp > InitialSomaPotential[i])
    InitialSomaPotential[i] = currentsomaamp;
  }
 }
 return true;
}


/// Изменение статусов дендритов для изменения структуры на следующей итерации.
/// Вызывается в конце каждой итерации
bool NNeuronLearner::ChangeDendriteStatus(int num)
{
 // Текущий рассинхронизация сигналов на калибровочном дендрите и текущем
 double dt = TimeOfMaxIterSomaAmp[NumInputDendrite - 1] - TimeOfMaxIterSomaAmp[num];
 
 // Считаем, что длина оптимальна, если:
 // 1. рассинхронизация нулевая
 // 2. при одинаковых предыдущем и текущем паттернах рассинхронизация сменила знак
 // и уменьшилась по модулю
 // 3. при одинаковых предыдущем и текущем паттернах уже стоит нулевой статус
 if(dt == 0.0)
 {
  DendStatus[num] = 0;
 }
 else if((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001)
          && ((((dt / fabs(dt)) * (Dissynchronization[num] / fabs(Dissynchronization[num])) < 0)
          && (fabs(dt) <= fabs(Dissynchronization[num]))) || (DendStatus[num] == 0)))
 {
  DendStatus[num] = 0;
 }
 else
 {
  // Текущий импульс пришёл раньше калибровочного, нужно растить дендрит
  if(dt > 0)
   DendStatus[num] = 1;
  // Текущий импульс пришёл позже калибровочного, нужно укорачивать дендрит
  else if(dt < 0)
   DendStatus[num] = -1;
 }
 
 // Запоминаем рассинхронизацию
 Dissynchronization[num] = dt;
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "ChangeDendriteStatus: num=" << num
      << " dt=" << dt
      << " DendStatus=" << DendStatus[num]
      << " Dissynchronization=" << Dissynchronization[num]
      << " PrevInput=" << PrevInputPattern[num]
      << " Input=" << InputPattern[num];
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
 }
 
 return true;
}


/// Изменение статусов синапсов для изменения структуры на следующей итерации.
/// Вызывается в конце каждой итерации
bool NNeuronLearner::ChangeSynapseStatus(int num)
{
 // Разница исходной амплитуды на соме и текущей
 double dt = InitialSomaPotential[num] - MaxIterSomaAmp[num];
 
 // Надстройка для эксперимента с обучением второму примеру - необходимо, чтобы
 // определялось соответствующее число синапсов для каждого промежуточного числа дендритов
 int dendstatus = DendStatus[num];
 if(ExperimentNum == 2 && !CanChangeDendLength)
  DendStatus[num] = 0;
 
 // Считаем, что количество синапсов оптимально, если
 // при одинаковых предыдущем и текущем паттернах и уже нулевом статусе дендрита:
 // 1. уже стоит нулевой статус у синапса
 // 2. разница в амплитудах не больше 0.000005
 // 3. разница в амплитудах сменила знак и уменьшилась по модулю
 if((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
    && !SynapseStatus[num])
 {
  SynapseStatus[num] = 0;
 }
 else if((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
          && (fabs(dt) <= 0.000005))
 {
  SynapseStatus[num] = 0;
 }
 else if ((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
          && amplitude::Crossed(dt, AmpDifference[num])
          && (fabs(dt) <= fabs(AmpDifference[num])))
 {
  SynapseStatus[num] = 0;
 }
 else
 {
  // Текущая амплитуда меньше исходной, поэтому добавляем синапсы
  if(dt > 0.0)
   SynapseStatus[num] = 1;
  // Текущая амплитуда больше исходной, поэтому удаляем синапсы
  else if(dt < 0.0)
   SynapseStatus[num] = -1;
 }
 
 // Запоминаем рассинхронизацию
 AmpDifference[num] = dt;
 
 DendStatus[num] = dendstatus;
 
 if(EnableDebug.GetData() && RDK::GetLogger())
 {
  std::ostringstream oss;
  oss << "ChangeSynapseStatus: num=" << num
      << " dt=" << dt
      << " SynapseStatus=" << SynapseStatus[num]
      << " AmpDifference=" << AmpDifference[num]
      << " InitialSomaPotential=" << InitialSomaPotential[num]
      << " MaxIterSomaAmp=" << MaxIterSomaAmp[num];
  RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
 }
 
 return true;
}

/// Функция, реализующая распознавание выборки паттернов из входного файла
bool NNeuronLearner::PatternRecognition(void)
{
 // Первое открытие файла с тестовыми примерами
 if(IsFirstFileStep)
 {
  // Подготовка к работе с файлами
  Fin.open(Environment->GetCurrentDataDir()+"input_data.txt");
  Fout.open(Environment->GetCurrentDataDir()+"output_data"+sntoa(EpochCur)+".txt");
  Inputs.Assign(NumInputDendrite, 1, 0.0);  // Входные данные
  Outputs.assign(NumInputDendrite, 0);  // Выходные данные
  
  // Записываем информацию о структуре нейрона, которой осуществляется распознавание
  Fout << "Структура нейрона, при которой происходит распознавание:" << std::endl;
  for(int i = 0; i < NumInputDendrite; i++)  // длины дендритов
  {
   Fout << DendriteLength[i] << "\t";
  }
  for(int i = 0; i < NumInputDendrite; i++)  // число синапсов
  {
   Fout << NumSynapse[i] << "\t";
  }
  Fout << std::endl;
  Fout << "Результаты распознавания:" << std::endl;
  IsFirstFileStep = false;
 }
 
 // Установка нового входного примера для распознавания
 // Обязательно устанавливаем при поднятом флаге первого такта. Так паттерн
 // будет заменён после полного окончания предыдущей итерации и перед началом новой
 if(IsFirstBeat)
 {
  StartIterTime = Environment->GetTime().GetDoubleTime();
  IterLength = GetSafeIterationLength(SpikesFrequency.GetData(), TimeStep);
  
  // Если достигли конца файла - завершаем режим распознавания
  if(Fin.eof())
  {
   Fin.close();
   Fout.close();
   IsFirstFileStep = true;
  }
  
  // (конец файла не достигнут - продолжение распознавания)
  // Считываем входной пример из файла
  for(int i = 0; i < NumInputDendrite; i++)
  {
   double in;
   Fin >> in;
   Inputs[i] = in;
  }
  
  // Устанавливаем пример для распознавания
  InputPattern = Inputs;
  SetInputPattern(Inputs);
  Outputs[0] = 0;
  IsWritten = false;
  IsFirstBeat = false;
 }
 
 // Снимаем результат распознавания входного примера
 UEPtr<NPulseNeuron> neuron = this->GetComponent<NPulseNeuron>(std::string("Neuron"), true);
 if(!neuron)
  return true;
 UEPtr<NLTZone> ltzone = neuron->GetComponent<NLTZone>("LTZone");
 if(!ltzone)
  return true;
 if(ltzone->Output(0,0) > 0.001)
  Outputs[0]= 1;
 
 // Записываем результат распознавания в выходной файл
 double currentitertime = Environment->GetTime().GetDoubleTime() - StartIterTime;
 if((currentitertime - IterLength >= 0) && !IsWritten)
 {
  Fout << Outputs[0] << std::endl;
  IsWritten = true;
  IsFirstBeat = true;
 }
 
 return true;
}

/// Код, реализующий обучение дополнительному примеру
/// До использования функции нейрон полностью обучается первому примеру. Далее в ф-ии последовательно изучает дополнительный.
/// Каждая эпоха обучения строится следующим образом: на первой итерации эпохи происходит изменение числа сегментов в дендритах и
/// числа синапсов, на других 4-х итерациях происходит изменение только числа синапсов, чтобы в конце каждой эпохи
/// число синапсов соответствовало числу сегментов в дендритах, далее распознавание примеров из файла input_data.txt
bool NNeuronLearner::LearningAdditionalPattern_1_4(MDMatrix<double> additional_pattern)
{
 // Обучение дополнительному примеру
 if(IsNeedToTrain)
 {
  if(IsFirstBeat)
  {
   // Установка паттерна обучения при первом вхождении в функцию
   if(CountIteration == 0 && EpochCur == 1)
   {
    InputPattern = additional_pattern;
    SetInputPattern(InputPattern);
   }
   // После 5 итерации переходим к распознаванию
   if(CountIteration >= 5)
   {
    IsFirstFileStep = true;
    IsNeedToTrain = false;
   }
   // После 1 итреции обучения не меняем длины дендритов
   else if(CountIteration >= 1)
   {
    CanChangeDendLength = false;
   }
  }
 }
 // Распознавание тестовых примеров из файла input_data.txt в конце эпохи
 else
 {
  // Распознавание паттернов из файла
  PatternRecognition();
  
  // Когда закончено распознавание паттернов из файла (поднятый IsFirstFileStep
  // - косвенный признак этого), необходимо либо перейти к обучению
  // дополнительному примеру, либо завершить эксперимент
  if(IsFirstFileStep)
  {
   // Если полностью изучили дополнительный пример - завершаем эксперимент
   if(EndOfLearning())
   {
    ExperimentMode = false;
    SetExperimentMode(false);
   }
   // Иначе продолжаем изучение дополнительного примера
   else
   {
    IsNeedToTrain = true;
    CountIteration = 0;
    CanChangeDendLength = true;
    EpochCur++;
    PrevInputPattern = additional_pattern;
    InputPattern = additional_pattern;
    SetInputPattern(additional_pattern);
    for(int i = 0; i < NumInputDendrite - 1; i++)
    {
     SynapseStatus[i] = 1;
    }
    return true;
   }
  }
 }
 
 return true;
}

/// Реализуется инкрментное обучение:
/// нейрон изучает дополнительный паттерн, ища оптимальную структуру по заданному критерию
bool NNeuronLearner::IncrementalLearning(MDMatrix<double> initial_pattern, MDMatrix<double> additional_pattern)
{
 if(!IsFirstBeat)
  return true;
 
 // Установка паттерна для обучения при первом вхождении в функцию
 if(CountIteration == 0 && EpochCur == 1)
 {
  InputPattern = additional_pattern;
  SetInputPattern(additional_pattern);
  Fout.open(Environment->GetCurrentDataDir()+"output_data"+sntoa(EpochCur)+".txt");
 }
 
 // После 5 итерации меняем входной паттерн на исходный,
 // чтобы вычислить для него сумму потенциалов
 if(CountIteration == 5)
 {
  // (пока ещё не была обнулена MaxIterSomaAmp)
  // Вычисляем сумму максимумов потенциалов для предыдущей итерации,
  // те для паттерна additional_pattern
  for(int k = 0; k < NumInputDendrite; k++)
  {
   SumMaxIterSomaAmp += MaxIterSomaAmp[k];
  }
  
  InputPattern = initial_pattern;
  SetInputPattern(initial_pattern);
  CountIteration = 5;  // устанавливаем значение, тк SetInputPattern() его обнулила
 }
 
 // Проверка условия оптимальности
 else if(CountIteration == 6)
 {
  // Добавляем сумму максимумов потенциалов для предыдущей итерации,
  // те для паттерна initial_pattern
  double suminitialpattern = 0;
  for(int k = 0; k < NumInputDendrite; k++)
  {
   suminitialpattern += MaxIterSomaAmp[k];
  }
  SumMaxIterSomaAmp += suminitialpattern;
  
  // Записываем измерения для additional_pattern, initial_pattern и суммы
  Fout << "Итерация обучения" + sntoa(EpochCur) + ":" << "\t" << SumMaxIterSomaAmp;
  Fout << "\t" << suminitialpattern << "\t" << SumMaxIterSomaAmp << std::endl;
  
  // Структура лучше описывает оба примера, продолжаем в том же направлении
  if(SumMaxIterSomaAmp > PrevSumMaxIterSomaAmp)
  {
   PrevInputPattern = additional_pattern;
  InputPattern = additional_pattern;
   SetInputPattern(InputPattern);
   CanChangeDendLength = true;
   EpochCur++;
   for(int i = 0; i < NumInputDendrite - 1; i++)
   {
    SynapseStatus[i] = 1;
   }
  }
  // Стало хуже - возращаем предыдущую структуру и заканчиваем обучение
  else
  {
   Fout.close();
  }
 
 PrevSumMaxIterSomaAmp = SumMaxIterSomaAmp;
  SumMaxIterSomaAmp = 0;
 }
 
 // После 1 итерации обучения не меняем длины дендритов
 else if(CountIteration >= 1)
 {
  CanChangeDendLength = false;
 }
 
 return true;
}

/// Функция для проведения экспериментов с моделью, в т.ч. происходит работа с файлами
/// 1 эксперимент - PatternRecognition() - распознавание выборки из файла
/// 2 эксперимент - LearningAdditionalPattern_1_4() - обучение дополнительному примеру
/// 3 эксперимент - IncrementalLearning() - Инкрементное обучение
bool NNeuronLearner::Experiment(void)
{
 switch(ExperimentNum)
 {
 case 1:  // Распознавание данных из файла
 {
  PatternRecognition();
  // Когда закончено распознавание паттернов из файла (поднятый IsFirstFileStep
  // - косвенный признак этого), завершаем эксперимент
  if(IsFirstFileStep)
  {
   ExperimentMode = false;
   SetExperimentMode(false);
  }
  break;
 }
 case 2:  // Обучение дополнительному примеру
 {
  // Нейрон должен быть обучен некоторому примеру,
  // после чего может использоваться данная функция
  LearningAdditionalPattern_1_4(AdditionalInputPattern);
  break;
 }
 case 3:  // Инкрементное обучение путём нахождения оптимального положения между двумя паттернами
 {
  // Нейрон должен быть обучен некоторому примеру,
  // после чего может использоваться данная функция
  IncrementalLearning(InputPattern, AdditionalInputPattern);
  break;
 }
 default:
  break;
 }
 return true;
}


/// Завершающие обучение действия
bool NNeuronLearner::EndOfLearning(void)
{
 // Проверка обученности нейрона предыдущему импульсу
 bool istrained = true;
 for(int i = 0; i < NumInputDendrite; i++)
 {
  // Если есть хотя бы один дендрит или сома, длину кот-х надо изменить,
  // то нейрон ещё не изучил паттерн
  if(DendStatus[i] || SynapseStatus[i])
  {
   istrained = false;
   break;
  }
 }
 
 // Если нейрон уже изучил паттерн, то обновляем информацию
 if(istrained)
 {
  // Паттерн, которому обучен нейрон
  Neuron->TrainingPattern = InputPattern;
  
  // Длины дендритов
  MDMatrix<int> temp;
  temp.Resize(NumInputDendrite, 1);
  for(int i = 0; i < NumInputDendrite; i++)
  {
   temp(i, 0) = DendriteLength[i];
  }
  Neuron->TrainingDendIndexes.Resize(NumInputDendrite, 1);
  Neuron->TrainingDendIndexes = temp;
  
  // Количество синапсов на входных участках дендритов
  for(int i = 0; i < NumInputDendrite; i++)
  {
   temp(i, 0) = NumSynapse[i];
  }
  Neuron->TrainingSynapsisNum.Resize(NumInputDendrite, 1);
  Neuron->TrainingSynapsisNum = temp;
  
  SetIsNeedToTrain(false);
  IsNeedToTrain = false;
  
  return true;
 }
 
 return false;
}


/// Часть процесса расчёта NeuronLearner - обучение модели
// Под итерацией подразумевается промежуток времени между приходами паттернов
// За время итерации вызов функции происходит многократно
// Каждый такой вызов функции называем тактом
bool NNeuronLearner::Training(void)
{
 // Первый проход на исходной структуре нужен для измерения амплитуд,
 // относительно которых ChangeSynapseStatus подбирает число синапсов.
 // После него Auto_Preset может изменить длины дендритов, не оставляя
 // InitialSomaPotential равным нулю для удлинённых ветвей.
 if(IsFirstBeat && CountIteration > 0 && UseAutoPreset && !AutoPresetApplied && IsNeedToTrain)
 {
  if(!ApplyAutoPresetToFreshNeuron())
   return false;
  AutoPresetAwaitingEvaluation = true;
 }

 // Если 0 режим обучения и не 0 итерация, то можем завершить обучение
 if(!AutoPresetAwaitingEvaluation && !CalculateMode && (CountIteration > 0))
 {
  if(EndOfLearning())
   return true;
 }
 
 
 // Действия только для первого такта итерации
 if(IsFirstBeat)
 {
  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "Training: iteration=" << CountIteration
       << " NumInputDendrite=" << NumInputDendrite.GetData()
       << " CanChangeDendLength=" << (CanChangeDendLength ? 1 : 0)
       << " CalculateMode=" << CalculateMode.GetData()
       << " IsNeedToTrain=" << (IsNeedToTrain.GetData() ? 1 : 0);
   oss << " DendriteLength=[";
   for(size_t i = 0; i < DendriteLength.size(); ++i)
   {
    oss << DendriteLength[i];
    if(i + 1 < DendriteLength.size())
     oss << ",";
   }
   oss << "] NumSynapse=[";
   for(size_t i = 0; i < NumSynapse.size(); ++i)
   {
    oss << NumSynapse[i];
    if(i + 1 < NumSynapse.size())
     oss << ",";
   }
   oss << "]";
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
  }
  
  // Измеряем время начала текущей итерации и вычисляем её длительность
  StartIterTime = Environment->GetTime().GetDoubleTime();
  IterLength = GetSafeIterationLength(SpikesFrequency.GetData(), TimeStep);
  
  // Обнуляем максимальные амплитуды выходного сигнала на сомах для данной итерации
  MaxIterSomaAmp.assign(NumInputDendrite, 0.0);
  TimeOfMaxIterSomaAmp.assign(NumInputDendrite, 0.0);
  
  // Изменяем структуру нейрона
  for(int i = 0; i < NumInputDendrite - 1; i++)
  {
   // Изменяем длину дендрита по значению его статуса
   if(CanChangeDendLength) // запрет на изменение длины используется в LearningSecondPattern
    ChangeDendriteLength(i);
   // Изменяем число синапсов по значению статуса
   ChangeSynapseNumber(i);
  }
  
  IsFirstBeat = false;
  
  // Досрочно завершаем такт
  return true;
 }
 
 
 // Вычисляем амплитуду потенциала на соме, чтобы найти максимум и его время
 MeasureMaxPotentialAndTime();
 
 
 // Действия при завершении итерации
 // Текущая длительность итерации - сколько прошло времени от начала итерации
 double currentitertime = Environment->GetTime().GetDoubleTime() - StartIterTime;
 
 if(currentitertime - IterLength >= 0)
 {
  // Меняем статусы всех дендритов и синапсов, кроме калибровочных
  for(int i = 0; i < NumInputDendrite; i++)
  {
   ChangeDendriteStatus(i);
   ChangeSynapseStatus(i);
   // Запоминаем текущий паттерн перед началом следующей итерации
   PrevInputPattern[i] = InputPattern[i];
  }

  // Только теперь статусы относятся к измеренной структуре после Auto_Preset.
  AutoPresetAwaitingEvaluation = false;
  
  // Поднимаем для следующей итерации флаг первого такта
  IsFirstBeat = true;
  // Увеличиваем счётчик итераций.
  CountIteration++;
 }
 
 return true;
}


/// Выполняет расчет этого объекта
// Под итерацией подразумевается промежуток времени между приходами паттернов
// За время итерации вызов функции происходит многократно
// Каждый такой вызов функции называем тактом
bool NNeuronLearner::ACalculate(void)
{
 try
 {
  // Если нет нейрона, то ничего делать не надо
  if(!Neuron)
   return true;
  
  // Вычисляем значения потенциалов на дендритах и сомах
  DendriteNeuronAmplitude(0, 0) = 0;
  for(int i = 0; i < NumInputDendrite; i++)
  {
   UEPtr<NPulseMembrane> dendrite =
    Neuron->GetComponentL<NPulseMembrane>("Dendrite"+sntoa(i + 1)+"_1", true);
   if(!dendrite)
    return true;
   
   DendriteNeuronAmplitude(i + 1, 0) = dendrite->SumPotential(0, 0);
   DendriteNeuronAmplitude(0, 0) += dendrite->SumPotential(0, 0);
  }
  
  SomaNeuronAmplitude(0, 0) = 0;
  for(int i = 0; i < NumInputDendrite; i++)
  {
   UEPtr<NPulseMembrane> soma =
    Neuron->GetComponentL<NPulseMembrane>("Soma"+sntoa(i + 1), true);
   if(!soma)
    return true;
   
   SomaNeuronAmplitude(i + 1, 0) = soma->SumPotential(0, 0);
   SomaNeuronAmplitude(0, 0) += soma->SumPotential(0, 0);
  }
  
  // Если 0 режим обучения и не 0 итерация, то можем завершить обучение
  if(!AutoPresetAwaitingEvaluation && !CalculateMode && (CountIteration > 0))
  {
   // Проверяем обученность нейрона предыдущему импульсу
   bool istrained = true;
   for(int i = 0; i < NumInputDendrite; i++)
   {
    // Если есть хотя бы один дендрит или сома, длину кот-х надо изменить,
    // то нейрон ещё не изучил паттерн
    if(DendStatus[i] || SynapseStatus[i])
    {
     istrained = false;
     break;
    }
   }
   
   // Если нейрон уже изучил паттерн, то обновляем информацию
   if(istrained)
   {
    // Паттерн, которому обучен нейрон
    Neuron->TrainingPattern = InputPattern;
    
    // Длины дендритов
    MDMatrix<int> temp;
    temp.Resize(NumInputDendrite, 1);
    for(int i = 0; i < NumInputDendrite; i++)
    {
     temp(i, 0) = DendriteLength[i];
    }
    Neuron->TrainingDendIndexes.Resize(NumInputDendrite, 1);
    Neuron->TrainingDendIndexes = temp;
    
    // Количество синапсов на входных участках дендритов
    for(int i = 0; i < NumInputDendrite; i++)
    {
     temp(i, 0) = NumSynapse[i];
    }
    Neuron->TrainingSynapsisNum.Resize(NumInputDendrite, 1);
    Neuron->TrainingSynapsisNum = temp;
    
    SetIsNeedToTrain(false);
    IsNeedToTrain = false;
    
    // Досрочно завершаем этот такт
    return true;
   }
  }
  
  // Функция для работы с файлами.
  // Осуществляет чтение входных данных из файла,
  // Обработку результатов и запись результатов в файл
  if(ExperimentMode)
   Experiment();
  
  // В функции происходит обучение нейрона
  if(IsNeedToTrain)
  {
   if(EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "ACalculate: call Training, iteration=" << CountIteration
        << " CalculateMode=" << CalculateMode.GetData()
        << " ExperimentMode=" << (ExperimentMode.GetData() ? 1 : 0)
        << " IsNeedToTrain=" << (IsNeedToTrain.GetData() ? 1 : 0);
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
   }
   Training();
  }
  
  // Подаём информацию с выхода нейрона на выход NNeuronLearner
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
    oss << "NNeuronLearner::ACalculate: UException number=" << ex.GetNumber()
        << ", type=" << ex.GetType()
        << ", file=" << ex.GetExFileName()
        << ", line=" << ex.GetExLineNumber()
        << ", what=" << ex.what();
    RDK::GetLogger()->LogMessageEx(RDK_EX_ERROR, "NNeuronLearner", oss.str(), ex.GetNumber());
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
    oss << "NNeuronLearner::ACalculate: std::exception what=" << ex.what();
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
   {
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronLearner::ACalculate: unknown exception");
   }
  }
  catch(...)
  {
  }
  throw;
 }
}

// --------------------------

}

#endif
