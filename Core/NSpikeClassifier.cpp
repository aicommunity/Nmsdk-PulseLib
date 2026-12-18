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

#ifndef NSPIKECLASSIFIER_CPP
#define NSPIKECLASSIFIER_CPP

#include "NSpikeClassifier.h"
#include "StructuralNeuronController.h"
#include "../../Nmsdk-PulseLib/Deploy/Include/Lib.h"
#include "../../Nmsdk-PulseLib/Core/NPulseLTZoneCommon.h"
#include "../../Nmsdk-PulseLib/Core/NPulseNeuron.h"

// Класс, создающий группу обученных нейронов для распознавания заданного паттерна импульсов
namespace NMSDK {

// Методы
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NSpikeClassifier::NSpikeClassifier(void)
: StructureBuildMode("StructureBuildMode",this,&NSpikeClassifier::SetStructureBuildMode),
  PulseGeneratorClassName("PulseGeneratorClassName",this,&NSpikeClassifier::SetPulseGeneratorClassName),
  NeuronTrainerClassName("NeuronTrainerClassName",this,&NSpikeClassifier::SetNeuronTrainerClassName),
  NeuronClassName("NeuronClassName",this,&NSpikeClassifier::SetNeuronClassName),
  SynapseClassName("SynapseClassName",this,&NSpikeClassifier::SetSynapseClassName),
  NumNeurons("NumNeurons",this,&NSpikeClassifier::SetNumNeurons),
  IsNeedToTrain("IsNeedToTrain",this,&NSpikeClassifier::SetNeedToTrain),
  Delay("Delay",this,&NSpikeClassifier::SetDelay),
  SpikesFrequency("SpikesFrequency",this,&NSpikeClassifier::SetSpikesFrequency),
  NumInputDendrite("NumInputDendrite",this,&NSpikeClassifier::SetNumInputDendrite),
  MaxDendriteLength("MaxDendriteLength",this,&NSpikeClassifier::SetMaxDendriteLength),
  TrainingPatterns("TrainingPatterns",this,&NSpikeClassifier::SetTrainingPatterns),
  InputPattern("InputPattern",this,&NSpikeClassifier::SetInputPattern),
  LTZThreshold("LTZThreshold",this,&NSpikeClassifier::SetLTZThreshold),
  FixedLTZThreshold("FixedLTZThreshold",this,&NSpikeClassifier::SetFixedLTZThreshold),
  TrainingLTZThreshold("TrainingLTZThreshold",this,&NSpikeClassifier::SetTrainingLTZThreshold),
  UseFixedLTZThreshold("UseFixedLTZThreshold",this,&NSpikeClassifier::SetUseFixedLTZThreshold),
  UseTransitSignal("UseTransitSignal",this,&NSpikeClassifier::SetUseTransitSignal),
  DataFromFile("DataFromFile",this,&NSpikeClassifier::SetDataFromFile),
  UseLateralInhibition("UseLateralInhibition",this,&NSpikeClassifier::SetUseLateralInhibition),
  UseAutoPreset("UseAutoPreset",this),
  SynapseResistanceStep("SynapseResistanceStep",this)
{
 OldNumNeurons=0;
 OldNumInputDendrite=0;
 LateralInhibitionBuilt=false;
 generators.clear();
 trainers.clear();

 // Переменные для чтение и записи данных в файл
 // ------->
 // Признак первой итерации
 IsFirstFileStep = true;
 // <-------
}

NSpikeClassifier::~NSpikeClassifier(void)
{
}
// --------------------------

// --------------------------
// Методы доступа к временным переменным
// --------------------------
// --------------------------

// --------------------------
// Методы упраления параметрами
// --------------------------
/// Режим сборки структуры нейрона
bool NSpikeClassifier::SetStructureBuildMode(const int &value)
{
 if(value >0) // Пересборка структуры нужна только если StructureBuildMode не 0
  Ready=false;
 return true;
}

/// Имя класса, создающего генератор импульсов
bool NSpikeClassifier::SetPulseGeneratorClassName(const std::string &value)
{
 Ready=false;
 return true;
}

/// Имя класса, создающего учитель нейрона
bool NSpikeClassifier::SetNeuronTrainerClassName(const std::string &value)
{
 if (!StructuralNeuronController::supported(value)) return false;
 Ready=false;
 return true;
}

/// Имя класса, создающего нейрон
bool NSpikeClassifier::SetNeuronClassName(const std::string &value)
{
 Ready=false;
 return true;
}

/// Имя класса, создающего синапс
bool NSpikeClassifier::SetSynapseClassName(const std::string &value)
{
 Ready=false;
 return true;
}

/// Число нейронов
bool NSpikeClassifier::SetNumNeurons(const int &value)
{
 Ready=false;

 OldNumNeurons = NumNeurons;
 TrainingPatterns.Resize(value,NumInputDendrite);

 return true;
}

/// Признак необходимости обучения
bool NSpikeClassifier::SetNeedToTrain(const bool &value)
{
 if(value)
 {
  OldNumNeurons=0;
  OldNumInputDendrite=0;
  generators.clear();
  trainers.clear();
  DelAllComponents();
  Ready=false;
 }
 else
 {
  UEPtr<UNet> trainer;
  UEPtr<NPulseGeneratorTransit> generator;
  for(int i = 0; i < NumNeurons; i++)
  {
   trainer = GetComponentL<UNet>(std::string("NeuronTrainer"+sntoa(i+1)),true);
   if(!trainer)
	return true;
   for(int j = 0; j < NumInputDendrite; j++)
   {
	generator = trainer->GetComponentL<NPulseGeneratorTransit>(std::string("Source"+sntoa(j+1)),true);
	if(!generator)
	 return true;

	generator->UseTransitSignal = (value)? false : true;
   }
  }
 }
 return true;
}

/// Время задержки начала обучения относительно старта системы (сек)
bool NSpikeClassifier::SetDelay(const double &value)
{
 for(size_t i = 0; i < trainers.size(); i++)
  StructuralNeuronController(trainers[i]).visit([&](auto& n) { n.Delay = value; });

 for(size_t i = 0; i < generators.size(); i++)
 {
  generators[i]->Delay = value + InputPattern[i];
  generators[i]->Reset();
 }
 return true;
}

/// Частота генераторов (Гц)
bool NSpikeClassifier::SetSpikesFrequency(const double &value)
{
 for(size_t i = 0; i < trainers.size(); i++)
  StructuralNeuronController(trainers[i]).visit([&](auto& n) { n.SpikesFrequency = value; });

 for(size_t i = 0; i < generators.size(); i++)
 {
  generators[i]->Frequency = value;
  generators[i]->Reset();
 }

 return true;
}

/// Число входных дендритов
bool NSpikeClassifier::SetNumInputDendrite(const int &value)
{
 Ready=false;

 OldNumInputDendrite = NumInputDendrite;
 InputPattern.Resize(value,1);

 TrainingPatterns.Resize(NumNeurons,value);

 return true;
}

/// Максимальная длина дендрита
bool NSpikeClassifier::SetMaxDendriteLength(const int &value)
{
 for(size_t i = 0; i < trainers.size(); i++)
  StructuralNeuronController(trainers[i]).visit([&](auto& n) { n.MaxDendriteLength = value; });

 return true;
}

/// Паттерн для запоминания
bool NSpikeClassifier::SetTrainingPatterns(const MDMatrix<double> &value)
{
    if (IsNeedToTrain) Ready = false;

 return true;
}

/// Паттерн для распознавания
bool NSpikeClassifier::SetInputPattern(const MDMatrix<double> &value)
{
 if (value.GetRows() < int(generators.size()) || value.GetCols() != 1) return false;
 for(size_t i = 0; i < generators.size(); i++)
 {
  generators[i]->Delay = Delay + value[int(i)];
  generators[i]->Reset();
 }

 return true;
}

/// Порог низкопороговой зоны нейрона
bool NSpikeClassifier::SetLTZThreshold(const double &value)
{
 for(size_t i = 0; i < trainers.size(); i++)
  StructuralNeuronController(trainers[i]).visit([&](auto& n) { n.LTZThreshold = value; });

 return true;
}

/// Порог низкопороговой зоны нейрона для этапа обучения
bool NSpikeClassifier::SetTrainingLTZThreshold(const double &value)
{
 for(size_t i = 0; i < trainers.size(); i++)
  StructuralNeuronController(trainers[i]).visit([&](auto& n) { n.TrainingLTZThreshold = value; });

 return true;
}

/// Фиксированный порог низкопороговой зоны нейрона
bool NSpikeClassifier::SetFixedLTZThreshold(const double &value)
{
 for(size_t i = 0; i < trainers.size(); i++)
  StructuralNeuronController(trainers[i]).visit([&](auto& n) { n.FixedLTZThreshold = value; });

 return true;
}

/// Признак необходимости использования фиксированного порога низкопороговой зоны нейрона
bool NSpikeClassifier::SetUseFixedLTZThreshold(const bool &value)
{
 if(value)
 {
  double threshold = FixedLTZThreshold;
  LTZThreshold.SetDataDirect(threshold);
 }

 for(size_t i = 0; i < trainers.size(); i++)
  StructuralNeuronController(trainers[i]).visit([&](auto& n) { n.UseFixedLTZThreshold = value; });

 return true;
}

// Устанавливает необходимость транзита сигнала от внешнего источника
bool NSpikeClassifier::SetUseTransitSignal(const bool &value)
{
 for(size_t i = 0; i < generators.size(); i++)
 {
  generators[i]->UseTransitSignal = value;
 }

 return true;
}

// Устанавливает необходимость транзита сигнала от внешнего источника
bool NSpikeClassifier::SetDataFromFile(const bool &value)
{
 if(!value)
 {
  fin.close();
  fout.close();
  IsFirstFileStep = true;
 }

 return true;
}

bool NSpikeClassifier::SetUseLateralInhibition(const bool &value)
{
	if(!value && LateralInhibitionBuilt)
	{
		ClearLateralInhibition();
		LateralInhibitionBuilt=false;
	}
	return true;
}
// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
NSpikeClassifier* NSpikeClassifier::New(void)
{
 return new NSpikeClassifier;
}

UComponent* NSpikeClassifier::NewStatic(void)
{
 return new NSpikeClassifier;
}
// --------------------------

// --------------------------
// Скрытые методы управления компонентами
// --------------------------
// Выполняет завершающие пользовательские действия
// при добавлении дочернего компонента в этот объект
// Метод будет вызван только если comp был
// успешно добавлен в список компонент
bool NSpikeClassifier::AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer)
{

 return true;
}

// Признак необходимости чтения и записи данных из файла
bool NSpikeClassifier::ADelComponent(UEPtr<UContainer> comp)
{

 return true;
}
// --------------------------

// --------------------------
// Скрытые методы управления счетом
// --------------------------
// Сброс процесса счета.
bool NSpikeClassifier::AReset(void)
{
 LateralInhibitionBuilt=false;
 ClearLateralInhibition();
 // Loading a complete component replaces its children. The calculation
 // order, delay setters and threshold setters must use the live graph.
 if (StructureBuildMode>0)
 {
    generators.resize(NumInputDendrite);
    trainers.resize(NumNeurons);
    for(int i=0;i<NumInputDendrite;++i)
    {
        generators[i]=GetComponentL<NPulseGeneratorTransit>("Source"+sntoa(i+1),true);
        if(!generators[i]) return false;
        if(!UseTransitSignal && InputPattern.GetRows()==NumInputDendrite &&
            generators[i]->Delay.GetData()!=Delay.GetData()+InputPattern[i])
        {
            generators[i]->Delay=Delay.GetData()+InputPattern[i];
            generators[i]->Reset();
        }
    }
    for(int i=0;i<NumNeurons;++i)
    {
        trainers[i]=GetComponentL<UNet>("NeuronTrainer"+sntoa(i+1),true);
        if(!trainers[i]) return false;
    }
 }
 for(auto& child:trainers)
 {
    if(!IsNeedToTrain && !StructuralNeuronController(child).visit([&](auto& n) {
        n.LTZThreshold=FixedLTZThreshold.GetData();
        if (SynapseResistanceStep.GetData()>0 &&
            n.SynapseResistanceStep.GetData()!=SynapseResistanceStep.GetData())
            n.SynapseResistanceStep=SynapseResistanceStep.GetData();
    })) return false;
 }

 return true;
}

// Восстановление настроек по умолчанию и сброс процесса счета
bool NSpikeClassifier::ADefault(void)
{
 LateralInhibitionBuilt=false;
 StructureBuildMode=1;
 PulseGeneratorClassName="NPulseGeneratorTransit";
 NeuronTrainerClassName="NNeuronTrainer";
 NeuronClassName="NSPNeuronGen";
 SynapseClassName="NPSynapseBio";    // NPSynapse
 NumNeurons = 1;
 IsNeedToTrain = true;
 Delay = 0.1;
 SpikesFrequency = 1.5;
 NumInputDendrite = 1;
 MaxDendriteLength = 100;
 LTZThreshold = 0.0117;
 TrainingLTZThreshold=100;
 FixedLTZThreshold = 0.0117;
 UseFixedLTZThreshold = true;
 UseTransitSignal = false;
 TrainingPatterns.Assign(1,1,0.0);
 InputPattern.Assign(1,1,0.0);
 DataFromFile = false;
 UseLateralInhibition = true;
 UseAutoPreset = false;
 SynapseResistanceStep = 0.;

 return true;
}

// Осуществляет сборку структуры в соответствии с выбранными именами компонентов
bool NSpikeClassifier::BuildStructure(void)
{
 // 1 - создаём группу нейронов, структурно адаптирующихся для распознавания заданного паттерна
 if(StructureBuildMode == 1)
 {
    if (!StructuralNeuronController::supported(NeuronTrainerClassName.GetData()) ||
        NumNeurons < 1 || NumInputDendrite < 1 || TrainingPatterns.GetRows() != NumNeurons ||
        TrainingPatterns.GetCols() != NumInputDendrite || InputPattern.GetRows() != NumInputDendrite ||
        InputPattern.GetCols() != 1) return false;
	for(int i = NumNeurons; i < OldNumNeurons; i++)
	{
		DelComponent(std::string("NeuronTrainer")+sntoa(i+1));
	}
	// Инициализируем нейроны с возможностью обучения
	OldNumNeurons = int(trainers.size());
	trainers.resize(NumNeurons);
	for(int i = 0; i < NumNeurons; i++)
	{
		trainers[i] = AddMissingComponent<UNet>(std::string("NeuronTrainer")+sntoa(i+1), NeuronTrainerClassName);
        auto child = trainers[i];
        if (!child) return false;
        child->SetCoord(MVector<double,3>(15.7,1.67+i*2,0));
        if (!StructuralNeuronController(child).configure(*this, i, 6, IsNeedToTrain.GetData()))
            return false;

	}

	// Удаляем старые генераторы
	for(int i = NumInputDendrite; i < OldNumInputDendrite; i++)
	{
		DelComponent(std::string("Source")+sntoa(i+1));
	}
	// Инициализируем генераторы импульсов
    //OldNumInputDendrite = int(generators.size());
	generators.resize(NumInputDendrite);
	for(int i = 0; i < NumInputDendrite; i++)
	{
		generators[i] = AddMissingComponent<NPulseGeneratorTransit>(std::string("Source")+sntoa(i+1), PulseGeneratorClassName);
		generators[i]->SetCoord(MVector<double,3>(6.7,1.67+i*2,0));
		generators[i]->UseTransitSignal = UseTransitSignal;
		generators[i]->Delay = Delay + InputPattern[i];
		generators[i]->Frequency = SpikesFrequency;
  		generators[i]->Reset();
	}
	// Разрываем выходные связи генераторов
	for(int i = 0; i < NumInputDendrite; i++)
	{
		generators[i]->DisconnectAll("Output");
	}

	// Добаляем связи между генераторами и нейронами с возможностью обучения
	UEPtr<UNet> trainer; // нейрон с возможностью обучения
	UEPtr<NPulseGeneratorTransit> gen_in; // соответствующий вход нейрона с возможностью обучения
	for(int i = 0; i < NumInputDendrite; i++)
	{
	 for(int j = 0; j < NumNeurons; j++)
	 {
	  trainer = GetComponentL<UNet>(std::string("NeuronTrainer"+sntoa(j+1)),true);
	  if(!trainer)
	   return false;
	  gen_in = trainer->GetComponentL<NPulseGeneratorTransit>(std::string("Source"+sntoa(i+1)),true);
	  if(!gen_in)
	   return false;

	  gen_in->UseTransitSignal=(IsNeedToTrain.GetData())? false : true;

	  bool res(true);
	  res&=CreateLink("Source"+sntoa(i+1),"Output",gen_in->GetLongName(this),"Input");
	  if(!res)
	   return false;
	 }
	 }
 }

 return true;
}

void NSpikeClassifier::ClearLateralInhibition(void)
{
	for(int target_idx = 0; target_idx < NumNeurons; target_idx++)
	{
		UEPtr<NPulseNeuron> neuron = GetComponentL<NPulseNeuron>(
		    std::string("NeuronTrainer")+sntoa(target_idx+1)+".Neuron", true);
		if(!neuron)
			continue;

		for(int dendrite_idx = 0; dendrite_idx < NumInputDendrite; dendrite_idx++)
		{
			UEPtr<NPulseMembrane> soma = neuron->GetComponentL<NPulseMembrane>(
			    std::string("Soma")+sntoa(dendrite_idx+1), true);
			if(!soma)
				continue;

			const int num_inhibitory_synapses = soma->NumInhibitorySynapses.GetData();
			for(int synapse_idx = 1; synapse_idx <= num_inhibitory_synapses; synapse_idx++)
			{
				UEPtr<NPulseSynapseCommon> synapse = soma->GetComponentL<NPulseSynapseCommon>(
				    std::string("InhSynapse")+sntoa(synapse_idx), true);
				if(!synapse)
					continue;
				synapse->Input.DetachFrom();
				synapse->DisconnectAllItems();
			}
		}
	}
}

bool NSpikeClassifier::BuildLateralInhibition(void)
{
	// Build the required one-synapse-per-competitor fan-in on every input soma.
	for(int target_idx = 0; target_idx < NumNeurons; target_idx++)
	{
		UEPtr<NPulseNeuron> neuron = GetComponentL<NPulseNeuron>(
		    std::string("NeuronTrainer")+sntoa(target_idx+1)+".Neuron", true);
		if(!neuron)
			return false;

		for(int dendrite_idx = 0; dendrite_idx < NumInputDendrite; dendrite_idx++)
		{
			UEPtr<NPulseMembrane> soma = neuron->GetComponentL<NPulseMembrane>(
			    std::string("Soma")+sntoa(dendrite_idx+1), true);
			if(!soma)
				return false;

			soma->NumInhibitorySynapses = NumNeurons - 1;
			if(!soma->Reset())
				return false;
		}
	}

	ClearLateralInhibition();

	std::vector<int> inhibitory_synapse_counter(NumNeurons, 1);
	for(int source_idx = 0; source_idx < NumNeurons; source_idx++)
	{
		UEPtr<UNet> source_trainer = GetComponentL<UNet>(
		    std::string("NeuronTrainer")+sntoa(source_idx+1), true);
		if(!source_trainer)
			return false;
		UEPtr<NPulseNeuron> source_neuron = source_trainer->GetComponentL<NPulseNeuron>("Neuron", true);
		if(!source_neuron)
			return false;
		UEPtr<NLTZone> source_ltz = source_neuron->GetComponentL<NLTZone>("LTZone", true);
		if(!source_ltz)
			return false;

		for(int target_idx = 0; target_idx < NumNeurons; target_idx++)
		{
			if(source_idx == target_idx)
				continue;

			UEPtr<NPulseNeuron> target_neuron = GetComponentL<NPulseNeuron>(
			    std::string("NeuronTrainer")+sntoa(target_idx+1)+".Neuron", true);
			if(!target_neuron)
				return false;

			for(int dendrite_idx = 0; dendrite_idx < NumInputDendrite; dendrite_idx++)
			{
				UEPtr<NPulseMembrane> soma = target_neuron->GetComponentL<NPulseMembrane>(
				    std::string("Soma")+sntoa(dendrite_idx+1), true);
				if(!soma)
					return false;
				UEPtr<NPulseSynapseCommon> synapse = soma->GetComponentL<NPulseSynapseCommon>(
				    std::string("InhSynapse")+sntoa(inhibitory_synapse_counter[target_idx]), true);
				if(!synapse || !CreateLink(source_ltz->GetLongName(this), "Output", synapse->GetLongName(this), "Input"))
					return false;
			}
			++inhibitory_synapse_counter[target_idx];
		}
	}

	return true;
}

// Обеспечивает сборку внутренней структуры объекта
// после настройки параметров
// Автоматически вызывает метод Reset() и выставляет Ready в true
// в случае успешной сборки
bool NSpikeClassifier::ABuild(void)
{
 if(StructureBuildMode>0)
 {
  bool res=BuildStructure();
  if(!res)
   return false;
 }

 OldNumNeurons=0;
 OldNumInputDendrite=0;
 return true;
}

// Функция для работы с файлами.
// Осуществляет чтение входных данных из файла,
// Обработку результатов и запись результатов в файл
bool NSpikeClassifier::TreatDataFromFile(void)
{
	// Признак первого входа в функцию
	if(IsFirstFileStep)
	{
        // Открываем файл для чтения данных
        fin.open(Environment->GetCurrentDataDir()+"input_data.txt");
        // Открываем файл для записи данных
        fout.open(Environment->GetCurrentDataDir()+"output_data.txt");
        // Флаг начала итерации
		is_first_iter = true;
		// Входные данные
		inputs.Assign(NumInputDendrite, 1, 0.0);

		IsFirstFileStep = false;
	}

	// Признак начала новой итерации
	if(is_first_iter)
	{
		// Время начала текущей итерации (сек)
		start_iter_time = Environment->GetTime().GetDoubleTime();
		// Ответы нейронов
		outputs.assign(NumNeurons,0);
		// Считываем входной вектор
		if(fin.eof())
		{
			fin.close();
			fout.close();
			IsFirstFileStep = true;
			DataFromFile = false;
			return true;
		}
		for(int i = 0; i < NumInputDendrite; i++)
		{
			double in = 0.0;
			if(!(fin >> in))
			{
				fin.close();
				fout.close();
				IsFirstFileStep = true;
				DataFromFile = false;
				return true;
			}
			inputs(i,0) = in;
		}
        InputPattern = inputs;

		is_first_iter = false;
	}

	// Фиксируем выходы нейронов
	UEPtr<UNet> trainer; // нейрон с возможностью обучения
	UEPtr<NPulseNeuron> neuron;
	UEPtr<NLTZone> ltzone;
	for(int i= 0; i < NumNeurons; i++)
	{
		trainer = GetComponentL<UNet>(std::string("NeuronTrainer"+sntoa(i+1)),true);
		if(!trainer)
			return true;

		neuron  = trainer->GetComponentL<NPulseNeuron>(std::string("Neuron"),true);
		if(!neuron)
			return true;

		ltzone = neuron->GetComponentL<NLTZone>("LTZone");
		if(!ltzone)
			return true;

		if(ltzone->Output(0,0) > 0.00001)
			outputs[i] = 1;
	}

	// Проверяем окончание итерации
    double iter_time = Environment->GetTime().GetDoubleTime() - start_iter_time; // Текущее время итерации
	double iter_length = (1.0 / SpikesFrequency) - (1.0 / double(TimeStep)); // Длина одной итерации
	if(iter_time >= iter_length)
	{
		// Записываем результаты в файл
		for(int i = 0; i < NumNeurons; i++)
		{
			fout << outputs[i] << "\t";
		}
		fout << std::endl;

		is_first_iter = true;
	}

	return true;
}

// Выполняет расчет этого объекта
bool NSpikeClassifier::ACalculate(void)
{
	UEPtr<UNet> trainer; // нейрон с возможностью обучения
	UEPtr<NPulseGeneratorTransit> generator;  // генератор

	// Процесс обучения
	if(IsNeedToTrain)
	{
	 if(LateralInhibitionBuilt)
	 {
	  ClearLateralInhibition();
	  LateralInhibitionBuilt=false;
	 }

	 bool is_trained(true);

	 // Проверяем обученность всех нейронов
	 for(int i = 0; i < NumNeurons; i++)
	 {
	  trainer = GetComponentL<UNet>(std::string("NeuronTrainer"+sntoa(i+1)),true);
	  if(!trainer)
	   return true;

	  if(StructuralNeuronController(trainer).training())
	  {
	   is_trained = false;
	   break;
	  }
	 }

	 if(is_trained)
	 {
	  IsNeedToTrain = false;

	  // Переводим все генераторы в режим транзита
      for(int i = 0; i < NumNeurons; i++)
	  {
	   trainer = GetComponentL<UNet>(std::string("NeuronTrainer"+sntoa(i+1)),true);
	   if(!trainer)
		return true;

       StructuralNeuronController(trainer).visit([&](auto& n) { n.LTZThreshold = FixedLTZThreshold.GetData(); });

	   for(int j = 0; j < NumInputDendrite; j++)
	   {
		generator = trainer->GetComponentL<NPulseGeneratorTransit>(std::string("Source"+sntoa(j+1)),true);
		if(!generator)
		 return true;

		generator->UseTransitSignal = true;
	   }

	  }
	  if(UseLateralInhibition)
	  {
	   if(!BuildLateralInhibition())
	    return false;
	   LateralInhibitionBuilt=true;
	  }
	 }

	 return true;
	}
    // Процесс распознавания
	else
	{
	 bool is_trained(true);

	 // Проверяем обученность всех нейронов
	 for(int i = 0; i < NumNeurons; i++)
	 {
	  trainer = GetComponentL<UNet>(std::string("NeuronTrainer"+sntoa(i+1)),true);
	  if(!trainer)
	   return true;

	  if(StructuralNeuronController(trainer).training())
	  {
	   is_trained = false;
	   break;
	  }
	 }

	 if(!is_trained)
	 {
	  IsNeedToTrain.SetDataDirect(true);
	  ClearLateralInhibition();
	  LateralInhibitionBuilt=false;

	  // Переводим все генераторы в режим генерации
      for(int i = 0; i < NumNeurons; i++)
	  {
	   trainer = GetComponentL<UNet>(std::string("NeuronTrainer"+sntoa(i+1)),true);
	   if(!trainer)
		return true;

	   for(int j = 0; j < NumInputDendrite; j++)
	   {
		generator = trainer->GetComponentL<NPulseGeneratorTransit>(std::string("Source"+sntoa(j+1)),true);
		if(!generator)
		 return true;

		generator->UseTransitSignal = false;
	   }
	  }

	  return true;
	 }

	 if(UseLateralInhibition && !LateralInhibitionBuilt)
	 {
	  if(!BuildLateralInhibition())
	   return false;
	  LateralInhibitionBuilt=true;
	 }
	 else if(!UseLateralInhibition && LateralInhibitionBuilt)
	 {
	  ClearLateralInhibition();
	  LateralInhibitionBuilt=false;
	 }

		// Функция для работы с файлами.
		// Осуществляет чтение входных данных из файла,
		// Обработку результатов и запись результатов в файл
		if(DataFromFile)
			TreatDataFromFile();
	}

	return true;
}

// Устанавливает компоненты в требуемый порядок расчета
void NSpikeClassifier::UpdateComputationOrder(void)
{
 int position=0;
 for(size_t i=0;i<generators.size();i++)
  SetComponentPosition(generators[i]->GetName(),position++);
 for(size_t i=0;i<trainers.size();i++)
  SetComponentPosition(trainers[i]->GetName(),position++);
}
// --------------------------

}
#endif
