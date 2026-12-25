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
#include <typeinfo>
#include "NNeuronLearner.h"
#include "AmplitudeNormalization.h"
#include "DiscreteStart.h"
#include "NConstGenerator.h"
#include "../../Nmsdk-PulseLib/Deploy/Include/Lib.h"
#include "../../Nmsdk-PulseLib/Core/NPulseLTZoneCommon.h"
#include "../../Rdk/Deploy/Include/rdk_cpp_init.h"


namespace NMSDK {

namespace {

// Research lifecycle factor: initialize newly built descendants only.
// No reset, stimulus, parameter, or stopping-criterion change is made here.
bool InitNewTrainingComponents(UContainer* node)
{
 if(!node)
  return false;
 if(node->GetActivity() && !node->IsInit())
 {
  node->Init();
  if(!node->IsInit())
   return false;
 }
 for(int i = 0; i < node->GetNumComponents(); ++i)
 {
  auto child = node->GetComponentByIndex(i);
  if(child && !InitNewTrainingComponents(child.Get()))
   return false;
 }
 return true;
}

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

double GetSafeIterationLength(const double spikes_frequency, const int time_step, bool historicalWindow)
{
 const double kMinIterationLength = 1.0e-6;
 if(spikes_frequency <= 0.0 || time_step <= 0)
  return kMinIterationLength;

 const double raw_length = (1.0 / spikes_frequency) - (1.0 / static_cast<double>(time_step));
 if(raw_length < kMinIterationLength)
  return kMinIterationLength;

 // Compare elapsed time halfway between the last two grid points.
 // The left endpoint counts as the first sample. This avoids an extra
 // sample from cancellation at large absolute model times.
 if(historicalWindow)
 {
  const double ticks = std::floor(time_step / spikes_frequency);
  if(ticks>=2) return (ticks-1.5)/time_step;
 }
 return raw_length;
}
}

// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------

NNeuronLearner::NNeuronLearner(void):
 HistoricalCompatibility("HistoricalCompatibility",this,&NNeuronLearner::SetHistoricalCompatibility),
 StructureBuildMode("StructureBuildMode",this,&NNeuronLearner::SetStructureBuildMode),
 PulseGeneratorClassName("PulseGeneratorClassName",this,&NNeuronLearner::SetPulseGeneratorClassName),
 NeuronClassName("NeuronClassName",this,&NNeuronLearner::SetNeuronClassName),
 SynapseClassName("SynapseClassName",this,&NNeuronLearner::SetSynapseClassName),
 CalculateMode("CalculateMode",this, &NNeuronLearner::SetCalculateMode),
 IsNeedToTrain("IsNeedToTrain",this,&NNeuronLearner::SetIsNeedToTrain),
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
 UseAutoPreset("UseAutoPreset",this,&NNeuronLearner::SetUseAutoPreset),
 RefinedSynapseLock("RefinedSynapseLock",this),
 UseDiscreteStart("UseDiscreteStart",this,&NNeuronLearner::SetUseDiscreteStart),
 EnableDebug("EnableDebug", this, &NNeuronLearner::SetEnableDebug),
 AutoPresetResistance("AutoPresetResistance",this),
 AutoPresetCapacity("AutoPresetCapacity",this),
 AutoPresetContacts("AutoPresetContacts",this),
 AutoPresetBaseR("AutoPresetBaseR",this),
 AutoPresetBaseC("AutoPresetBaseC",this),
 AutoPresetInputs("AutoPresetInputs",this),
 DiscreteStartInputs("DiscreteStartInputs",this)
{
 OldNumInputDendrite = 0;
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
// Методы упраления параметрами
// --------------------------

/// Выбор условий воспроизведения для данного Learner.
bool NNeuronLearner::SetHistoricalCompatibility(const int& value)
{
 if(value<Current || value>Iris2022) return false;
 Ready = false;
 return true;
}

double NNeuronLearner::EffectiveDelay(double seconds) const
{
 // Round only the effective delay. Switching back retains the original
 // full-precision pattern and never accumulates a correction on reload.
 return (HistoricalCompatibility.GetData()==Iris2022
        ? std::round(seconds*10000.)/10000. : seconds);
}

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
 if (Neuron)
  Neuron->TrainingPattern = zero;

 // Информация о структуре
 MDMatrix<int> temp;
 temp.Assign(NumInputDendrite, 1, 1);
 if (Neuron)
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

/// Установка режима работы (обучение, распознование) нейрона:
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
  Generators[i]->Delay = value + EffectiveDelay(InputPattern[i]);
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
 for (int i = 0; i < NumInputDendrite; i++)
 {
  if (DendriteLength.empty())
   return true;

  // Если найдётся дендрит длинее, чем теперь разрешено,
  // то укоротим дендрит до текущей максимальной возможной длины
  if (DendriteLength[i] > value)
  {
   DendriteLength[i] = value;

   // Удаляем связи генератора
   Generators[i]->DisconnectAll("Output");

   if (!Neuron)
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

    // Добаляем связь между текущим генератором и синапсом
    bool res = CreateLink(MakeLearnerSourceName(i + 1), "Output", synapse->GetLongName(this), "Input");

    if(!res || k == 0 || IsPresetContact(i,k))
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
  Generators[i]->Delay = Delay.GetData() + EffectiveDelay(value[i]);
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
 // Предполгается, что такие синапсы есть только на входных сегментах дендритов
 if (!Neuron || int(NumSynapse.size())<NumInputDendrite ||
     int(DendriteLength.size())<NumInputDendrite)
  return true;

 for(int numdend = 1; numdend <= NumInputDendrite; numdend++)
 {
  for(int numsyn = 2; numsyn <= NumSynapse[numdend - 1]; numsyn++)
  {
  UEPtr<NPulseSynapse> synapse = Neuron->GetComponentL<NPulseSynapse>(
   MakeLearnerExcSynapsePath(numdend, DendriteLength[numdend - 1], numsyn), true);
   if(!synapse)
    continue;

   if(!IsPresetContact(numdend-1,numsyn-1))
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
  primaryPending_ = false;
  CanChangeDendLength = true;
 }
 else
 {
  if (ExperimentNum.GetData() <= 0)
   ExperimentNum.SetDataDirect(1);  // По умолчанию включаем 1-й эксперимент только если номер не задан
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
 if (DendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if (DendriteLength.size() < static_cast<size_t>(NumInputDendrite))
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
 if (InitialSomaPotential.size() != static_cast<size_t>(NumInputDendrite))
 {
  std::vector<double> normalized(NumInputDendrite, 0.0);
  const size_t copyCount = std::min(normalized.size(), value.size());
  for (size_t i = 0; i < copyCount; ++i)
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
 if (NumSynapse.size() != static_cast<size_t>(NumInputDendrite))
 {
  if (NumSynapse.size() < static_cast<size_t>(NumInputDendrite))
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
 if (value == 1)
 {
  IsNeedToTrain.SetDataDirect(false);
  SetIsNeedToTrain(false);
 }
 primaryPending_ = value==4 || value==5;
 if (value == 2 || primaryPending_)
 {
  IsNeedToTrain.SetDataDirect(true);
  SetIsNeedToTrain(true);
 }
 return true;
}

/// Установка признака необходимости предварительного расчёта начальных параметров структуры нейрона.
/// Само значение уже сохранено в свойстве; требуется пересборка структуры при следующем Build
bool NNeuronLearner::SetUseAutoPreset(const bool & /*value*/)
{
 Ready = false;
 return true;
}

/// Установка признака дискретного расчёта начальной структуры
bool NNeuronLearner::SetUseDiscreteStart(const bool & /*value*/)
{
 Ready = false;
 return true;
}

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

bool NNeuronLearner::IsPresetContact(int dendrite, int index)
{
 return UseAutoPreset.GetData() && dendrite>=0 && static_cast<size_t>(dendrite)<AutoPresetContacts.size()
     && index<AutoPresetContacts.GetData()[dendrite];
}

// Discard only a previously installed seed. Never erase a classical saved project.
void NNeuronLearner::ClearAutoPreset()
{
 if(!AutoPresetContacts.empty())
 {
  const int n=NumInputDendrite.GetData();
  DendriteLength.SetDataDirect(std::vector<int>(n,1));
  NumSynapse.SetDataDirect(std::vector<int>(n,1));
  InitialSomaPotential.SetDataDirect(std::vector<double>(n,0.0));
  CountIteration=0;
  if(Neuron && AutoPresetBaseR.GetData()>0 && AutoPresetBaseC.GetData()>0)
   for(int i=1;i<=n;++i)
   {
    auto part=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(i,1),true);
    if(!part) continue;
    auto c=part->GetComponentL<NPulseChannel>("ExcChannel",true);
    if(c) {c->Resistance=AutoPresetBaseR.GetData(); c->Capacity=AutoPresetBaseC.GetData();}
   }
 }
 AutoPresetResistance.SetDataDirect({});
 AutoPresetCapacity.SetDataDirect({});
 AutoPresetContacts.SetDataDirect({});
 AutoPresetInputs.SetDataDirect({});
 AutoPresetBaseR.SetDataDirect(0.0);
 AutoPresetBaseC.SetDataDirect(0.0);
}

/// Предварительный (однократный) расчёт начальных параметров структуры нейрона
/// модулями Auto_Preset и Normalization. Вызывается из BuildStructure() при поднятом
/// UseAutoPreset до установки длин дендритов на нейроне.
/// Auto_Preset по паттерну TTFS и длительности импульса рассчитывает длины дендритов
/// (число сегментов) и постоянные времени, Normalization - число возбуждающих синапсов
/// и параметры мембраны (R_m, C_m), при которых пиковые амплитуды на сомах совпадают
/// с эталоном односегментного дендрита. При ошибке расчёта сохраняется исходное
/// состояние: все дендриты из одного сегмента с одним возбуждающим синапсом.
bool NNeuronLearner::ComputeInitialStructureByAutoPreset(void)
{
 // Флаг не поднят - предварительный расчёт не производится
 if(!UseAutoPreset.GetData())
 {
  ClearAutoPreset();
  return true;
 }

 const int n = NumInputDendrite.GetData();
 if(n <= 0 || !Neuron || Generators.empty())
  return true;

 // Build may run several times during project loading. A persisted seed owns
 // its original synapses and RC, while current lengths/counts belong to learning.
 const size_t size=static_cast<size_t>(n);
 std::vector<double> inputs;
 if(InputPattern.GetRows()==n && InputPattern.GetCols()==1)
 {
  for(int i=0;i<n;++i)
   inputs.push_back(InputPattern[i]);
  inputs.push_back(Generators[0]->PulseLength.GetData());
  inputs.push_back(Generators[0]->Amplitude.GetData());
  inputs.push_back(MaxDendriteLength.GetData());
 }
 bool reuse=!inputs.empty() && inputs==AutoPresetInputs.GetData() && Neuron->StructureBuildMode==2
     && DendriteLength.size()==size && AutoPresetContacts.size()==size && AutoPresetResistance.size()==size
     && AutoPresetCapacity.size()==size && NumSynapse.size()==size && InitialSomaPotential.size()==size
     && AutoPresetBaseR.GetData()>0 && AutoPresetBaseC.GetData()>0;
 for(int i=0;reuse && i<n;++i)
 {
  const double r=AutoPresetResistance[i], c=AutoPresetCapacity[i];
  reuse=std::isfinite(r) && std::isfinite(c) && ((r==0 && c==0) || (r>0 && c>0))
        && DendriteLength[i]>=1 && DendriteLength[i]<=MaxDendriteLength.GetData()
        && AutoPresetContacts[i]>=1 && AutoPresetContacts[i]<=NumSynapse[i];
 }
 if(reuse) return true;
 ClearAutoPreset();
 DendriteLength.SetDataDirect(std::vector<int>(n,1));
 NumSynapse.SetDataDirect(std::vector<int>(n,1));
 InitialSomaPotential.SetDataDirect(std::vector<double>(n,0.0));
 if(InputPattern.GetRows()!=n || InputPattern.GetCols()!=1 || Neuron->StructureBuildMode!=2)
 {
  LogMessageEx(RDK_EX_WARNING,__FUNCTION__,"UseAutoPreset: need one delay per input and variable dendrite lengths");
  return true;
 }

 // Длительность импульса и амплитуда входа берутся из первого генератора
 const double tau = Generators[0]->PulseLength.GetData();
 const double E = Generators[0]->Amplitude.GetData();
 if(tau <= 0.0 || E <= 0.0)
 {
  LogMessageEx(RDK_EX_WARNING, __FUNCTION__,
   "UseAutoPreset: длительность или амплитуда импульса первого генератора не заданы, старт в исходном состоянии");
  return true;
 }

 // Входной паттерн (TTFS-задержки), по одному значению на дендрит
 std::vector<double> pattern(n, 0.0);
 const int rows = InputPattern.GetRows();
 for(int i = 0; i < n; i++)
 {
  if(i < rows)
   pattern[i] = InputPattern[i];
 }

 // Базовые параметры исходного состояния (дендрит из одного сегмента):
 // сопротивление и ёмкость мембраны, проводимость одного возбуждающего синапса.
 // Считываются из первого участка дендрита после временной сборки структуры с единичными длинами.
 double base_R(0.0), base_C(0.0), base_gw(0.0);
 {
  std::vector<int> unit(n, 1);
  Neuron->NumDendriteMembranePartsVec = unit;
  Neuron->Reset();

  UEPtr<NPulseMembrane> seg = Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(1, 1), true);
  if(seg)
  {
   UEPtr<NPulseChannel> channel = seg->GetComponentL<NPulseChannel>("ExcChannel", true);
   if(channel)
   {
    base_R = channel->Resistance.GetData();
    base_C = channel->Capacity.GetData();
   }

   UEPtr<NPulseSynapseCommon> synapse = seg->GetComponentL<NPulseSynapseCommon>("ExcSynapse1", true);
   if(synapse)
   {
    const double r_syn = synapse->Resistance.GetData();
    if(r_syn > 0.0)
     base_gw = synapse->Weight.GetData() / r_syn;
   }
  }
 }

 if(base_R <= 0.0 || base_C <= 0.0 || base_gw <= 0.0)
 {
  LogMessageEx(RDK_EX_WARNING, __FUNCTION__,
   "UseAutoPreset: не удалось прочитать базовые параметры мембраны или синапса, старт в исходном состоянии");
  return true;
 }

 try
 {
  // Auto_Preset: длины дендритов и постоянные времени
  PushParam pp;
  pp.tau = tau;
  pp.pattern = pattern;
  pp.R = base_R;
  pp.C = base_C;
  Auto_Preset preset;
  preset.setFirstState(pp);
  GetRecParam rec = preset.getResult();

  // Normalization: число синапсов и параметры мембраны для каждого дендрита.
  // Эталон - амплитуда односегментного дендрита (InitialSomaPotential исходного состояния)
  NormParams np;
  np.tau = tau;
  np.E = E;
  np.base.g = base_gw;
  np.base.w = 1.0;
  np.base.n = 1;
  np.base.C_m = base_C;
  np.ref = RefMode::OneSegment;
  np.exactRC = true;
  // Normalize only physically realizable lengths. Keep the requested peak
  // with the same inverse formula after clipping, or use a unit fallback.
  const int limit=std::max(1,MaxDendriteLength.GetData());
  const double latest=*std::max_element(pattern.begin(),pattern.end());
  for(int i=0;i<n;++i)
   if(rec.recomDendriteLength[i]>limit)
   {
    rec.recomDendriteLength[i]=limit;
    rec.recom_T[i]=limit==1 ? 0.0 : -tau/((limit-1)*std::log1p(-tau/(latest-pattern[i])));
    LogMessageEx(RDK_EX_WARNING,__FUNCTION__,"UseAutoPreset: clipped dendrite "+sntoa(i+1));
   }
  NormOutput norm = normalize(np, rec);

  // Применяем результаты: длины дендритов (с ограничением MaxDendriteLength),
  // число синапсов, эталонные амплитуды и целевые параметры мембраны

  std::vector<int> lengths(n, 1);
  std::vector<int> synapses(n, 1);
  std::vector<double> ref_amp(n, 0.0);
  std::vector<double> target_r(n, 0.0);
  std::vector<double> target_c(n, 0.0);

  for(int i = 0; i < n; i++)
  {
   if(i >= static_cast<int>(rec.recomDendriteLength.size()))
    continue;

   lengths[i] = std::max(1,static_cast<int>(std::lround(rec.recomDendriteLength[i])));
   if(i>=static_cast<int>(norm.details.size()))
    throw std::runtime_error("Incomplete normalization result");
   const bool ok = (i < static_cast<int>(norm.details.size())) && norm.details[i].ok;
   if(!ok)
   {
    // Для этого дендрита нормализация не выполнена - оставляем исходное состояние.
    // InitialSomaPotential будет измерено при обучении, так как длина равна 1
    LogMessageEx(RDK_EX_WARNING, __FUNCTION__,
     "UseAutoPreset: дендрит " + sntoa(i + 1) + " не нормализован: " + norm.details[i].message);
    lengths[i] = 1;
    continue;
   }

   synapses[i] = std::max(1, norm.n[i]);
   ref_amp[i] = norm.details[i].ampRef;
   target_r[i] = norm.R_m[i];
   target_c[i] = norm.C_m[i];
  }

  DendriteLength.SetDataDirect(lengths);
  NumSynapse.SetDataDirect(synapses);
  InitialSomaPotential.SetDataDirect(ref_amp);
  AutoPresetResistance.SetDataDirect(target_r);
  AutoPresetCapacity.SetDataDirect(target_c);
  AutoPresetContacts.SetDataDirect(synapses);
  AutoPresetInputs.SetDataDirect(inputs);
  AutoPresetBaseR.SetDataDirect(base_R);
  AutoPresetBaseC.SetDataDirect(base_C);

  if(EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "ComputeInitialStructureByAutoPreset: tau=" << tau << " E=" << E
       << " base_R=" << base_R << " base_C=" << base_C << " base_gw=" << base_gw;
   oss << " DendriteLength=[";
   for(int i = 0; i < n; i++)
   {
    oss << lengths[i];
    if(i + 1 < n)
     oss << ",";
   }
   oss << "] NumSynapse=[";
   for(int i = 0; i < n; i++)
   {
    oss << synapses[i];
    if(i + 1 < n)
     oss << ",";
   }
   oss << "]";
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
  }
 }
 catch(const std::exception &ex)
 {
  // При ошибке расчёта стартуем в исходном состоянии (все дендриты из одного сегмента)
  ClearAutoPreset();
  try
  {
   if(RDK::GetLogger())
    RDK::GetLogger()->LogMessageEx(RDK_EX_WARNING, "NNeuronLearner",
     std::string("UseAutoPreset: ошибка расчёта начальных параметров: ") + ex.what());
  }
  catch(...) {}
 }

 return true;
}


/// Дискретный расчёт начальной структуры. Вызывается из BuildStructure() перед
/// установкой длин дендритов. Отклики рассчитываются по уравнениям модели с её
/// текущими параметрами, шагом и порядком вычисления сегментов. Параметры мембраны
/// и синапсов не меняются. Если расчёт невозможен, структура остаётся прежней.
bool NNeuronLearner::ComputeDiscreteStart(void)
{
 if(!UseDiscreteStart.GetData())
 {
  DiscreteStartInputs.SetDataDirect({});
  return true;
 }
 // Recognition and the second pattern of an experiment work with a learned structure.
 if(!IsNeedToTrain.GetData() || (ExperimentMode.GetData() && !primaryPending_))
  return true;

 auto skip=[this](const std::string& reason) {
  LogMessageEx(RDK_EX_WARNING,"NNeuronLearner::ComputeDiscreteStart",
   "UseDiscreteStart: "+reason+", the structure is left as is");
  return true;
 };
 const int n=NumInputDendrite.GetData();
 if(UseAutoPreset.GetData())
  return skip("UseAutoPreset is on and changes the membrane");
 if(!Neuron || Neuron->StructureBuildMode!=2 || Generators.empty()
    || InputPattern.GetRows()!=n || InputPattern.GetCols()!=1)
  return skip("need one delay per input and variable dendrite lengths");

 // The first segment and the first synapse exist at any length; the unit
 // structure is what the learner itself would start from.
 auto segment=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(1,DendriteLength[0]),true);
 if(!segment)
 {
  Neuron->NumDendriteMembranePartsVec=std::vector<int>(n,1);
  Neuron->Reset();
  segment=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(1,1),true);
 }
 auto soma=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerSomaName(1),true);
 if(!segment || !soma)
  return skip("no dendrite or soma segment");
 auto channel=segment->GetComponentL<NPulseChannel>("ExcChannel",true);
 auto somaChannel=soma->GetComponentL<NPulseChannel>("ExcChannel",true);
 auto synapse=segment->GetComponentL<NPulseSynapse>("ExcSynapse1",true);
 auto drive=Neuron->GetNegGenerator();
 auto offset=Neuron->GetPosGenerator();
 if(!channel || !somaChannel || !synapse || !drive || !offset
    || typeid(*channel.Get())!=typeid(NPulseChannel) || typeid(*somaChannel.Get())!=typeid(NPulseChannel)
    || channel->UseAverageSynapsis.GetData() || !synapse->UsePulseSignal.GetData())
  return skip("the segment model is not supported");

 discrete_start::Model m;
 m.dendrite={channel->Resistance.GetData(),channel->RestingResistance.GetData(),channel->Capacity.GetData()};
 m.soma={somaChannel->Resistance.GetData(),somaChannel->RestingResistance.GetData(),somaChannel->Capacity.GetData()};
 m.drive=drive->Amplitude.GetData();
 m.offset=offset->Amplitude.GetData();
 m.firstResistance=synapse->Resistance.GetData();
 m.stepResistance=SynapseResistanceStep.GetData();
 m.weight=synapse->Weight.GetData();
 m.rate=static_cast<double>(TimeStep.GetData());
 m.secretion=synapse->SecretionTC.GetData()*m.rate;
 m.dissociation=synapse->DissociationTC.GetData()*m.rate;
 m.pulse=int(synapse->TypicalPulseDuration.GetData()*m.rate);
 m.inhibited=synapse->UsePresynapticInhibition.GetData();
 m.clipped=synapse->UseClippedInhibition.GetData();
 m.inhibition=synapse->InhibitionCoeff.GetData();
 m.window=SpikesFrequency.GetData()>0 ? int(m.rate/SpikesFrequency.GetData()) : 0;
 m.somaFirst=HistoricalCompatibility.GetData()!=Current;
 m.maxLength=MaxDendriteLength.GetData();

 // Learning synchronises every branch with the last, calibration one.
 std::vector<double> delays(n);
 for(int i=0;i<n;++i)
  delays[i]=EffectiveDelay(InputPattern[n-1])-EffectiveDelay(InputPattern[i]);

 std::vector<double> inputs=delays;
 inputs.insert(inputs.end(),{m.dendrite.resistance,m.dendrite.resting,m.dendrite.capacity,
  m.soma.resistance,m.soma.resting,m.soma.capacity,m.drive,m.offset,m.firstResistance,m.stepResistance,
  m.weight,m.secretion,m.dissociation,double(m.pulse),double(m.inhibited),double(m.clipped),m.inhibition,
  m.rate,double(m.window),double(m.somaFirst),double(m.maxLength)});
 if(inputs==DiscreteStartInputs.GetData())
  return true;

 discrete_start::Structure start;
 if(!discrete_start::Find(m,delays,start))
  return skip("invalid model parameters");
 DendriteLength.SetDataDirect(start.lengths);
 NumSynapse.SetDataDirect(start.synapses);
 // A longer branch cannot measure the reference amplitude by itself.
 InitialSomaPotential.SetDataDirect(std::vector<double>(n,start.reference));
 DiscreteStartInputs.SetDataDirect(inputs);
 CountIteration=0;

 // Former input segments keep a single synapse.
 Neuron->NumDendriteMembranePartsVec=std::vector<int>(n,1);
 Neuron->Reset();
 for(int i=0;i<n;++i)
 {
  auto first=Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(i+1,1),true);
  if(first && first->NumExcitatorySynapses.GetData()!=1)
  {
   first->NumExcitatorySynapses=1;
   first->Build();
  }
 }
 return true;
}


/// Применение рассчитанных модулем Normalization параметров мембраны (R_m, C_m)
/// ко всем сегментам дендрита num. Вызывается после сборки структуры и после
/// изменения длины дендрита в процессе обучения
bool NNeuronLearner::ApplyAutoPresetSegmentParams(int num)
{
 if(num < 0 || num >= NumInputDendrite.GetData())
  return true;

 if(!UseAutoPreset.GetData() || num >= static_cast<int>(AutoPresetResistance.size()))
  return true;

 const double r = AutoPresetResistance[num];
 const double c = (num < static_cast<int>(AutoPresetCapacity.size())) ? AutoPresetCapacity[num] : 0.0;
 // Значение <= 0 означает, что для этого дендрита расчёт не выполнен
 if(r <= 0.0 || c <= 0.0)
  return true;

 for(int j = 1; j <= DendriteLength[num]; j++)
 {
  UEPtr<NPulseMembrane> segment = Neuron->GetComponentL<NPulseMembrane>(MakeLearnerDendriteName(num + 1, j), true);
  if(!segment)
   continue;

  UEPtr<NPulseChannel> channel = segment->GetComponentL<NPulseChannel>("ExcChannel", true);
  if(channel)
  {
   channel->Resistance = r;
   channel->Capacity = c;
  }
 }

 return true;
}


/// Осуществляет сборку структуры в соответствии с выбранными значениями параметров
bool NNeuronLearner::BuildStructure()
{
 bool res(true);
 try
 {
 // Cоздаём нейрон
 // Keep the configured delays across a structural rebuild and a matrix resize.
 std::vector<double> configured_input_pattern;
 if(InputPattern.GetCols() > 0)
 {
  const int copy_count = std::min(NumInputDendrite.GetData(), InputPattern.GetRows());
  configured_input_pattern.resize(static_cast<size_t>(std::max(0, copy_count)), 0.0);
  for(int i = 0; i < copy_count; ++i)
   configured_input_pattern[static_cast<size_t>(i)] = InputPattern(i, 0);
 }

 Neuron = AddMissingComponent<NPulseNeuron>(std::string("Neuron"), NeuronClassName);
 Neuron->SetCoord(MVector<double,3>(8.7 + 1 * 7, 1.67, 0));
 
 // Устанавливаем количество сом
 Neuron->NumSomaMembraneParts = NumInputDendrite;

 // Перед настройкой дендритов синхронизируем размер векторов,
 // завязанных на NumInputDendrite, чтобы избежать выхода за границы
 // при последующей работе с DendriteLength/OldDendriteLength.
 if (DendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if (DendriteLength.size() < static_cast<size_t>(NumInputDendrite))
   DendriteLength.resize(NumInputDendrite, 1);
  else
   DendriteLength.resize(NumInputDendrite);
 }

 if (OldDendriteLength.size() != static_cast<size_t>(NumInputDendrite))
 {
  if (OldDendriteLength.size() < static_cast<size_t>(NumInputDendrite))
   OldDendriteLength.resize(NumInputDendrite, 1);
  else
   OldDendriteLength.resize(NumInputDendrite);
 }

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

// Предварительный расчёт начальных параметров структуры (UseAutoPreset):
// DendriteLength, NumSynapse, InitialSomaPotential и целевые параметры мембраны
ComputeInitialStructureByAutoPreset();

// Дискретный расчёт начальной структуры (UseDiscreteStart)
ComputeDiscreteStart();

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

 // Массив количества синапсов на дендрите
 // При необходимости меняем размер
 if (NumInputDendrite != NumSynapse.size())
  NumSynapse.resize(NumInputDendrite, 1);

 // Устанавливаем на дендритах необходиме количество синапсов
 for (int i = 0; i < NumInputDendrite; i++)
 {
  // Удаляем избыточные синапсы на сегменте дендрита, который раньше был входным
  if ((i < OldDendriteLength.size()) && (i < DendriteLength.size()) && (OldDendriteLength[i] < DendriteLength[i]))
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

 // Добаляем связи между генераторами и синапсами, меняем сопротивление синапсов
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

   // Synapses added by structural learning use the same increment as classical learning.
   if(numsyn != 0 && !IsPresetContact(numdend,numsyn))
     synapse->Resistance = SynapseResistanceStep;

   // Устанавливаем связь
   if (!CheckLink("Source" + sntoa(numdend + 1), "Output", synapse->GetLongName(this), "Input"))
    res &= CreateLink("Source" + sntoa(numdend + 1), "Output", synapse->GetLongName(this), "Input");

   if(!res)
    continue;
  }
 }
 // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
 // Neuron->GetStorage()->FreeObjectsStorage();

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
 MeasuredDendriteLength.assign(NumInputDendrite, 0);

// Массив значений потенциалов на выходах дендритов при их единичной длине
{
 std::vector<double> cur = InitialSomaPotential; // локальная копия текущих значений
 if (cur.size() != static_cast<size_t>(NumInputDendrite))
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
 // Применяем рассчитанные параметры мембраны (R_m, C_m) к сегментам дендритов
  for(int i = 0; i < NumInputDendrite; i++)
   ApplyAutoPresetSegmentParams(i);

  AdditionalInputPattern.Resize(NumInputDendrite, 1, 0.0);
 return true;
 }
 catch (const UException &ex)
 {
  try
  {
   if (RDK::GetLogger())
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
  catch (...) {}
  throw;
 }
 catch (const std::exception &ex)
 {
  try
  {
   if (RDK::GetLogger())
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
  catch (...) {}
  throw;
 }
 catch (...)
 {
  try
  {
   if (RDK::GetLogger())
   {
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronLearner::BuildStructure: unknown exception");
   }
  }
  catch (...) {}
  throw;
 }
}


/// Восстановление настроек по умолчанию и сброс процесса счета
bool NNeuronLearner::ADefault(void)
{
 HistoricalCompatibility = Current;
 Generators.clear();
 StructureBuildMode = 1;
 CalculateMode = 0;
 PulseGeneratorClassName = "NPulseGeneratorTransit";
 NeuronClassName = "NSPNeuronGen";
 SynapseClassName = "NPSynapseBio";
 IsNeedToTrain = true;
 ExperimentMode = false;
 UseAutoPreset = false;
 RefinedSynapseLock = false;
 UseDiscreteStart = false;
 DiscreteStartInputs.SetDataDirect({});
 Delay = 0.1;
 SpikesFrequency = 1.5;
 NumInputDendrite = 1;
 OldNumInputDendrite = 0;
 MaxDendriteLength = 100;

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
 ExperimentNum = 0;  // номер по умлочанию, эксперимента нет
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
 MeasuredDendriteLength.assign(NumInputDendrite, 0);

 //  DEBUG-  ( )
 AutoPresetContacts.SetDataDirect({});
 ClearAutoPreset();

 EnableDebug = false;

 return true;
}


// Принудительная пересборка внутренней структуры независимо от состояния Ready.
// Базовый Build() сразу возвращает true, если компонент уже собран,
// поэтому сначала снимаем флаг Ready и затем вызываем Build().
void NNeuronLearner::ClearTrainingStructure()
{
 ClearAutoPreset();
 DiscreteStartInputs.SetDataDirect({});
 Generators.clear();
 Neuron = 0;
 DelAllComponents();
 OldNumInputDendrite = 0;
 OldDendriteLength.clear();
 managedPresentation = false;
 CanChangeDendLength = true;
 CountIteration = 0;
 IsFirstBeat = true;
 Ready = false;
}

// Use the native two-pattern schedules, but hand verification back to the
// session instead of opening the legacy input_data/output_data files.
void NNeuronLearner::StartAdditionalPresentation(int protocol)
{
 managedPrimary = InputPattern.GetData();
 managedPresentation = true;
 PrevSumMaxIterSomaAmp = SumMaxIterSomaAmp = 0;
 ExperimentMode = true;
 ExperimentNum = protocol;
 EpochCur = 1;
 SetIsNeedToTrain(true);
 IsNeedToTrain.SetDataDirect(true);
}

bool NNeuronLearner::ForceRebuildStructure(void)
{
 Ready = false;
 const bool ok = Build();
 return ok && Reset();
}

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
 if(ExperimentMode && (ExperimentNum==1 || ExperimentNum==2 || ExperimentNum==4 || ExperimentNum==5))
 {
  Fin.close(); Fout.close();
  IsFirstFileStep = true;
  CanChangeDendLength = true;
  EpochCur = 1;
  SetExperimentNum(ExperimentNum.GetData());
 }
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
  Generators[i]->SetReplayOrigin(0);
  Generators[i]->Delay = Delay.GetData() + EffectiveDelay(InputPattern[i]);
  Generators[i]->Frequency = SpikesFrequency;
  Generators[i]->Reset();
 }
 Output.ToZero();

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
  if (EnableDebug.GetData() && RDK::GetLogger())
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
  if (EnableDebug.GetData() && RDK::GetLogger())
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
   if (EnableDebug.GetData() && RDK::GetLogger())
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

 if (EnableDebug.GetData() && RDK::GetLogger())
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


 // Добаляем связи между текущим генератором и синапсами на новом дендрите
 for (int i = 0; i < NumSynapse[num]; i++)
 {
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
      std::string("ExcSynapse") + sntoa(i + 1), true);
  if(!synapse)
   return true;

  res &= CreateLink("Source" + sntoa(num + 1), "Output", synapse->GetLongName(this), "Input");
  if(!res)
   return true;

  if(i > 0 && !IsPresetContact(num,i))
   synapse->Resistance = SynapseResistanceStep;
 }

 // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
 if(!InitNewTrainingComponents(Neuron.Get()))
  return false;
 // Neuron->GetStorage()->FreeObjectsStorage();

 ApplyAutoPresetSegmentParams(num);
 return true;
}


/// Изменение числа возбуждающих синапсов на входном сегменте дендрита num
bool NNeuronLearner::ChangeSynapseNumber(int num)
{
 bool res(true); // Переменная для возвращения результата функции

 // Если не нужно менять число синапсов - ничего не делаем
 if(!SynapseStatus[num])
 {
  if (EnableDebug.GetData() && RDK::GetLogger())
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
  if (EnableDebug.GetData() && RDK::GetLogger())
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
 if(IsPresetContact(num,NumSynapse[num]))
  AutoPresetContacts[num]=NumSynapse[num];

 if (EnableDebug.GetData() && RDK::GetLogger())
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
 if (SynapseStatus[num] == -1)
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
 if (SynapseStatus[num] == 1)
 {
  NPulseSynapseCommon *synapse = dendrite->GetComponentL<NPulseSynapseCommon>(
      std::string("ExcSynapse") + sntoa(NumSynapse[num]), true);
  if(!synapse)
   return true;

  // Меняем у него сопротивление
  synapse->Resistance = SynapseResistanceStep;

  // Создаём связь
  if (!CheckLink("Source" + sntoa(num + 1), "Output", synapse->GetLongName(this), "Input"))
   res &= CreateLink("Source" + sntoa(num + 1), "Output", synapse->GetLongName(this), "Input");

  if(!res)
   return true;
 }

 // Neuron->GetStorage()->FreeObjectsStorage();
 Neuron->Reset();
 if(!InitNewTrainingComponents(Neuron.Get()))
  return false;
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

   if (EnableDebug.GetData() && RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "MeasureMaxPotentialAndTime: soma=" << i
        << " amp=" << currentsomaamp
        << " t=" << TimeOfMaxIterSomaAmp[i];
    RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
   }

   // Для начального участка дендрита запоминаем выходную амплитуду
   // Прежнее правило принимает за эталон и реакцию с добавленными синапсами;
   // в новых режимах эталон - реакция одного сегмента с одним синапсом
   const bool unit = RefinedSynapseLock.GetData() || UseDiscreteStart.GetData()
                     ? NumSynapse[i] == 1 : NumSynapse[i] != 0;
   if(DendriteLength[i] == 1 && unit && currentsomaamp > InitialSomaPotential[i])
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
 else if ((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001)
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

 if (EnableDebug.GetData() && RDK::GetLogger())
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
 if ((ExperimentNum == 2 || ExperimentNum == 4) && !CanChangeDendLength)
  DendStatus[num] = 0;

 // Считаем, что количество синапсов оптимально, если
 // при одинаковых предыдущем и текущем паттернах и уже нулевом статусе дендрита:
 // 1. уже стоит нулевой статус у синапса
 // 2. разница в амплитудах не больше 0.000005
 // 3. разница в амплитудах сменила знак и уменьшилась по модулю
 // Условия 1 и 3 опираются на предыдущее измерение. При RefinedSynapseLock
 // оно учитывается, только если выполнено при той же длине дендрита
 const bool comparable = !RefinedSynapseLock.GetData()
                         || MeasuredDendriteLength[num] == DendriteLength[num];
 if((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
    && !SynapseStatus[num] && comparable)
 {
  SynapseStatus[num] = 0;
 }
 else if ((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
          && (fabs(dt) <= 0.000005))
 {
  SynapseStatus[num] = 0;
 }
 else if ((fabs(PrevInputPattern[num] - InputPattern[num]) < 0.0001) && !DendStatus[num]
          && comparable && amplitude::Crossed(dt, AmpDifference[num])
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

 if (EnableDebug.GetData() && RDK::GetLogger())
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
  IterLength = GetSafeIterationLength(SpikesFrequency.GetData(), TimeStep, HistoricalCompatibility==Iris2022);

  // The legacy protocol spends one tick switching to the next training epoch.
  // Keep that boundary, but never present a partial or uninitialised vector.
  auto finishFile = [this]() {
   Fin.close();
   Fout.close();
   IsFirstFileStep = true;
   IsFirstBeat = false;
   IsWritten = false;
  };
  if(!Fin.eof())
   Fin >> std::ws;
  if(Fin.eof())
  {
   finishFile();
   return true;
  }
  for(int i = 0; i < NumInputDendrite; i++)
  {
   double in = 0.0;
   if(!(Fin >> in))
   {
    LogMessageEx(RDK_EX_WARNING, __FUNCTION__, "Invalid or incomplete pattern in input_data.txt");
    finishFile();
    return true;
   }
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
/// число синапсов соответствовало числу сегментов в деднритах, далее распознавание примеров из файла input_data.txt
bool NNeuronLearner::LearningAdditionalPattern_1_4(MDMatrix<double> additional_pattern)
{
 // Обучение дополнительному примеру
 if (IsNeedToTrain)
 {
  if(IsFirstBeat)
  {
   // Установка паттерна обучения при первом вхождении в функцию
   if (CountIteration == 0 && EpochCur == 1)
   {
    InputPattern = additional_pattern;
    SetInputPattern(InputPattern);
   }
   // После 5 итерации переходим к распознаванию
   if (CountIteration >= 5)
   {
    if (managedPresentation) { ExperimentMode = false; managedPresentation = false; CalculateMode = 0; }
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
  if (IsFirstFileStep)
  {
   // Если полностью изучили дополнительный пример - завершаем эксперимент
   if (EndOfLearning())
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
    for (int i = 0; i < NumInputDendrite - 1; i++)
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
 if (CountIteration == 0 && EpochCur == 1)
 {
  InputPattern = additional_pattern;
  SetInputPattern(additional_pattern);
  if (!managedPresentation) Fout.open(Environment->GetCurrentDataDir()+"output_data"+sntoa(EpochCur)+".txt");
 }

 // После 5 итерации меняем входной паттерн на исходный,
 // чтобы вычислить для него сумму потенциалов
 if (CountIteration == 5)
 {
  // (пока ещё не была обнулена MaxIterSomaAmp)
  // Вычисляем сумму максимумов потенциалов для предыдущей итерации,
  // те для паттерна additional_pattern
  for (int k = 0; k < NumInputDendrite; k++)
  {
   SumMaxIterSomaAmp += MaxIterSomaAmp[k];
  }

  InputPattern = initial_pattern;
  SetInputPattern(initial_pattern);
  CountIteration = 5;  // устанавливаем значение, тк SetInputPattern() его обнулила
 }

 // Проверка условия оптимальности
 else if (CountIteration == 6)
 {
  // Добавляем сумму максимумов потенциалов для предыдущей итерации,
  // те для паттерна initial_pattern
  double suminitialpattern = 0;
  for (int k = 0; k < NumInputDendrite; k++)
  {
   suminitialpattern += MaxIterSomaAmp[k];
  }
  SumMaxIterSomaAmp += suminitialpattern;

  // Записываем измерения для additional_pattern, initial_pattern и суммы
  if (!managedPresentation) Fout << "Итерация обучения" + sntoa(EpochCur) + ":" << "\t" << SumMaxIterSomaAmp;
  Fout << "\t" << suminitialpattern << "\t" << SumMaxIterSomaAmp << std::endl;

  // Структура лучше описывает оба примера, продолжаем в том же направлении
  if (SumMaxIterSomaAmp > PrevSumMaxIterSomaAmp)
  {
   PrevInputPattern = additional_pattern;
  InputPattern = additional_pattern;
   SetInputPattern(InputPattern);
   CanChangeDendLength = true;
   EpochCur++;
   for (int i = 0; i < NumInputDendrite - 1; i++)
   {
    SynapseStatus[i] = 1;
   }
  }
  // Стало хуже - возращаем предыдущую структуру и заканчиваем обучение
  else
  {
   Fout.close();
   if (managedPresentation)
   {
    ExperimentMode = false;
    managedPresentation = false;
    CalculateMode = 0;
    IsNeedToTrain = false;
   }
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
 // Protocols 4/5 replace the historical save/reload between the primary
 // training and the file experiment. Preserve the actual learned graph and
 // normalization targets. Only the local source clock and transient state
 // restart. No dimensions, labels or decisions are supplied by an archive.
 if(primaryPending_)
 {
  if(!CountIteration || !EndOfLearning()) return true;
  primaryPending_ = false;
  PrevInputPattern.Assign(NumInputDendrite,1,-1.0);
  Dissynchronization.assign(NumInputDendrite,1.0 / SpikesFrequency + 0.001);
  Dissynchronization.back()=0.;
  AmpDifference.assign(NumInputDendrite,0.);
  Neuron->Reset();
  for(auto& generator:Generators)
   generator->SetReplayOrigin(Environment->GetTime().GetTime());
  if(ExperimentNum==4) IsNeedToTrain = true;
 }
 switch (ExperimentNum.GetData()) {
 case 5:
 case 1:  // Распознавание данных из файла
 {
  PatternRecognition();
  // Когда закончено распознавание паттернов из файла (поднятый IsFirstFileStep
  // - косвенный признак этого), завершаем эксперимент
  if (IsFirstFileStep)
  {
   ExperimentMode = false;
   SetExperimentMode(false);
  }
  break;
 }
 case 4:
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
  IncrementalLearning(managedPresentation ? managedPrimary : InputPattern.GetData(), AdditionalInputPattern);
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
 // Если 0 режим обучения и не 0 итерация, то можем завершить обучение
 if(!CalculateMode && (CountIteration > 0))
 {
  if (EndOfLearning())
   return true;
 }


 // Действия только для первого такта итерации
 if(IsFirstBeat)
 {
  if (EnableDebug.GetData() && RDK::GetLogger())
  {
   std::ostringstream oss;
   oss << "Training: iteration=" << CountIteration
       << " NumInputDendrite=" << NumInputDendrite.GetData()
       << " CanChangeDendLength=" << (CanChangeDendLength ? 1 : 0)
       << " CalculateMode=" << CalculateMode.GetData()
       << " IsNeedToTrain=" << (IsNeedToTrain.GetData() ? 1 : 0);
   oss << " DendriteLength=[";
   for (size_t i = 0; i < DendriteLength.size(); ++i)
   {
    oss << DendriteLength[i];
    if (i + 1 < DendriteLength.size())
     oss << ",";
   }
   oss << "] NumSynapse=[";
   for (size_t i = 0; i < NumSynapse.size(); ++i)
   {
    oss << NumSynapse[i];
    if (i + 1 < NumSynapse.size())
     oss << ",";
   }
   oss << "]";
   RDK::GetLogger()->LogMessageEx(RDK_EX_DEBUG, "NNeuronLearner", oss.str());
  }

  // Измеряем время начала текущей итерации и вычисляем её длительность
  StartIterTime = Environment->GetTime().GetDoubleTime();
  IterLength = GetSafeIterationLength(SpikesFrequency.GetData(), TimeStep, HistoricalCompatibility==Iris2022);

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
   MeasuredDendriteLength[i] = DendriteLength[i];
  }

  // Поднимаем для следующей итерации флаг первого такта
  IsFirstBeat = true;
  // Увеличиваем счётчик итераций.
  CountIteration++;
  ++completedPresentations_;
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
  if(!CalculateMode && (CountIteration > 0))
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
  if (IsNeedToTrain)
  {
   if (EnableDebug.GetData() && RDK::GetLogger())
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
 catch (const UException &ex)
 {
  try
  {
   if (RDK::GetLogger())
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
  catch (...) {}
  throw;
 }
 catch (const std::exception &ex)
 {
  try
  {
   if (RDK::GetLogger())
   {
    std::ostringstream oss;
    oss << "NNeuronLearner::ACalculate: std::exception what=" << ex.what();
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, oss.str());
   }
  }
  catch (...) {}
  throw;
 }
 catch (...)
 {
  try
  {
   if (RDK::GetLogger())
   {
    RDK::GetLogger()->LogMessage(RDK_EX_ERROR, "NNeuronLearner::ACalculate: unknown exception");
   }
  }
  catch (...) {}
  throw;
 }
}

// --------------------------

}

#endif
