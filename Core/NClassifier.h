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

#ifndef NCLASSIFIER_H
#define NCLASSIFIER_H

#include "NPulseGenerator.h"
#include "NPulseNeuron.h"
#include "NNeuronTrainer.h"
#include "../../../Rdk/Deploy/Include/rdk.h"

namespace NMSDK {

using namespace RDK;

// Класс, создающий классификатор
class RDK_LIB_TYPE NClassifier: public UNet
{
public: // 
/// Режим сборки структуры нейрона
/// 0 - автоматическая сборка не производится
/// 1 - создаём группу нейронов, структурно адаптирующихся для распознавания заданного паттерна
/// Нейроны связываются каждый с каждым по принципу "выход n-ого нейрона -> тормозный вход m-ого нейрона" n != m
/// На вход обученной группе подаётся паттерн. Группа осуществляет его распознавание.
/// Признаком распознавания является активность одного (или нескольких) из обученных нейронов
/// Результатом распознавания является паттерн(-ы), по которому обучался активный нейрон
UProperty<int,NClassifier, ptPubParameter> StructureBuildMode;

/// Режим рвсчёта обучения нейрона
/// 0 - расчёт не производится
/// 1 - обучение путём наращивания длины дендритов путём максимизации амплитуды нейрона
/// 2 (НЕ ОТЛАЖЕНО!!!) - обучение путём наращивания длины дендритов по амплитуде и количества синапсов на дендрите
/// 3 - обучение путём наращивания длины дендритов путём максимального выравнивания времени прихода сигналов на сому
/// 4 - обучение путём наращивания длины дендритов по времени и количества синапсов на дендрите
/// 5 - автоматический подбор порога срабатывания нейрона для каждого автоматичеки сгенерированного паттерна

UProperty<int,NClassifier, ptPubParameter> CalculateMode;

/// Имя класса, создающего генератор импульсов
UProperty<std::string, NClassifier, ptPubParameter> PulseGeneratorClassName;

/// Имя класса, создающего учитель нейрона
UProperty<std::string, NClassifier, ptPubParameter> NeuronTrainerClassName;

/// Имя класса нейрона
UProperty<std::string, NClassifier, ptPubParameter> NeuronClassName;

/// Имя класса синапса
UProperty<std::string, NClassifier, ptPubParameter> SynapseClassName;

/// Признак необходимости обучения
UProperty<bool, NClassifier, ptPubParameter> IsNeedToTrain;

/// Время задержки начала обучения относительно старта системы (сек)
UProperty<double, NClassifier, ptPubParameter> Delay;

/// Частота генераторов (Гц)
UProperty<double, NClassifier, ptPubParameter> SpikesFrequency;

/// Число входных дендритов для каждого нейрона
UProperty<int, NClassifier, ptPubParameter> NumInputDendrite;

/// Максимальная длина дендрита для каждого нейрона
UProperty<int, NClassifier, ptPubParameter> MaxDendriteLength;

/// Паттерны для запоминания нейронами. Содержит запаздывание входного сигнала на текущем
/// дендрите (индекс матрицы), относительно сигнала, который пришёл первым в сек.
/// Задержки для одного нейрона располагаются в одной СТРОКЕ!!!
UProperty<MDMatrix<double>, NClassifier, ptPubParameter> TrainingPatterns;

/// Паттерн для распознавания. Содержит запаздывание входного сигнала на текущем
/// дендрите (индекс матрицы), относительно сигнала, который пришёл первым в сек.
/// Задержки паттерна для распознавания располагаются в одном СТОЛБЦЕ!!!
UProperty<MDMatrix<double>, NClassifier, ptPubParameter> InputPattern;

/// Порог низкопороговой зоны нейрона
UProperty<double, NClassifier, ptPubParameter> LTZThreshold;

/// Фиксированный порог низкопороговой зоны нейрона
UProperty<double, NClassifier, ptPubParameter> FixedLTZThreshold;

/// Порог низкопороговой зоны нейрона для обучения
UProperty<double, NClassifier, ptPubParameter> TrainingLTZThreshold;

/// Признак необходимости использования фиксированного порога низкопороговой зоны нейрона
UProperty<bool, NClassifier, ptPubParameter> UseFixedLTZThreshold;

/// Признак необходимости транзита сигнала от внешнего источника
UProperty<bool,NClassifier, ptPubParameter> UseTransitSignal;

/// Число классифицируемых классов
UProperty<int,NClassifier, ptPubParameter> NumClasses;

/// Число примеров каждого класса обучающей выборки
UProperty<int,NClassifier, ptPubParameter> SizeTrainingSet;

/// Пустой вектор сохраняет старую прямоугольную выборку SizeTrainingSet.
UProperty<std::vector<int>, NClassifier, ptPubParameter> TrainingSetSizes;
int GroupSize(int group) const;
int RowOffset(int group) const;
bool SetTrainingSetSizes(const std::vector<int>& sizes);
/// Indices in the flattened training table. Retain all other trained networks.
bool TrainRows(const std::vector<int>& rows);

/// Признак необходимости чтения и записи данных из файла
UProperty<bool, NClassifier, ptPubParameter> DataFromFile;

/// Включить латеральное торможение
UProperty<bool, NClassifier, ptPubParameter> UseLateralInhibition;
UProperty<bool, NClassifier, ptPubParameter> UseAutoPreset;
/// Zero preserves the original controller setting on old projects.
UProperty<double, NClassifier, ptPubParameter> SynapseResistanceStep;

protected:

 // Старое значение числа классов
 std::vector<int> selectedRows;
 int OldNumClasses;
 // Старое значение числа классов
 int OldSizeTrainingSet;
 // Старое значение числа входных дендритов
 int OldNumInputDendrite;

 // Переменные для чтение и записи данных в файл
 // ------->
 // Признак первой итерации
 bool IsFirstFileStep;
 // Файл с входными данными
 ifstream fin;
 // Файл с выходными данными
 ofstream fout;
 // Входной паттерн импульсов
 MDMatrix<double> inputs;
 // Ответы нейронов
 std::vector<int> outputs;
 // Флаг начала итерации
 bool is_first_iter;
 // Время начала текущей итерации (сек)
 double start_iter_time;
 // <-------

 UEPtr<NPulseNeuron> LogicalOrNeuron;

 // Генераторы импульсов
 std::vector<UEPtr<NPulseGeneratorTransit> > generators;
 // Обученные (обучающиеся) нейроны
 //std::vector<UEPtr<UNet> > trainers;

 // Группы обучающих нейронов
 std::vector<std::vector<UEPtr<UNet> > >groups_trainers;

public: // 
// --------------------------
// Конструкторы и деструкторы
// --------------------------
NClassifier(void);
virtual ~NClassifier(void);
// --------------------------

// --------------------------
// Методы упраления параметрами
// --------------------------
/// Режим сборки структуры нейрона
bool SetStructureBuildMode(const int &value);

/// Режим расчёта нейрона
bool SetCalculateMode(const int &value);

/// Имя класса, создающего генератор импульсов
bool SetPulseGeneratorClassName(const std::string &value);

/// Имя класса, создающего учитель нейрона
bool SetNeuronTrainerClassName(const std::string &value);

/// Имя класса, создающего нейрон
bool SetNeuronClassName(const std::string &value);

/// Имя класса, создающего синапс
bool SetSynapseClassName(const std::string &value);

/// Число нейронов
//bool SetNumNeurons(const int &value);

/// Признак необходимости обучения
bool SetNeedToTrain(const bool &value);

/// Время задержки начала обучения относительно старта системы (сек)
bool SetDelay(const double &value);

/// Частота генераторов (Гц)
bool SetSpikesFrequency(const double &value);

/// Число входных дендритов
bool SetNumInputDendrite(const int &value);

/// Максимальная длина дендрита
bool SetMaxDendriteLength(const int &value);

/// Паттерны для запоминания
bool SetTrainingPatterns(const MDMatrix<double> &value);

/// Паттерн для распознавания.
bool SetInputPattern(const MDMatrix<double> &value);

/// Порог низкопороговой зоны нейрона
bool SetLTZThreshold(const double &value);

/// Фиксированный порог низкопороговой зоны нейрона
bool SetFixedLTZThreshold(const double &value);

/// Порог низкопороговой зоны нейрона для обучения
bool SetTrainingLTZThreshold(const double &value);

/// Признак необходимости использования фиксированного порога низкопороговой зоны нейрона
bool SetUseFixedLTZThreshold(const bool &value);

// Устанавливает необходимость транзита сигнала от внешнего источника
bool SetUseTransitSignal(const bool &value);

/// Число классифицируемых классов
bool SetNumClasses(const int &value);

/// Число примеров каждого класса обучающей выборки
bool SetSizeTrainingSet(const int &value);

// Устанавливает необходимости чтения и записи данных из файла
bool SetDataFromFile(const bool &value);
bool RebuildOutputLayer(void);
bool InitializeOutputSoma(UEPtr<NPulseMembrane> soma, int examples);
bool SetUseLateralInhibition(const bool &value);

// --------------------------

// --------------------------
// Методы доступа к временным переменным
// --------------------------

// --------------------------

// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
virtual NClassifier* New(void);
static UComponent* NewStatic(void);
// --------------------------

// --------------------------
// Скрытые методы управления компонентами
// --------------------------
protected:
// Выполняет завершающие пользовательские действия
// при добавлении дочернего компонента в этот объект
// Метод будет вызван только если comp был
// успешно добавлен в список компонент
virtual bool AAddComponent(UEPtr<UContainer> comp, UEPtr<UIPointer> pointer=0);

// Выполняет предварительные пользовательские действия
// при удалении дочернего компонента из этого объекта
// Метод будет вызван только если comp
// существует в списке компонент
virtual bool ADelComponent(UEPtr<UContainer> comp);
// --------------------------


// --------------------------
// Скрытые методы управления счетом
// --------------------------
protected:
// Функция для работы с файлами.
// Осуществляет чтение входных данных из файла,
// Обработку результатов и запись результатов в файл
bool TreatDataFromFile(void);

/// Осуществляет сборку структуры в соответствии с выбранными именами компонентов
bool BuildStructure(void);

// Восстановление настроек по умолчанию и сброс процесса счета
virtual bool ADefault(void);

// Обеспечивает сборку внутренней структуры объекта
// после настройки параметров
// Автоматически вызывает метод Reset() и выставляет Ready в true
// в случае успешной сборки
virtual bool ABuild(void);

// Сброс процесса счета.
virtual bool AReset(void);

// Выполняет расчет этого объекта
virtual bool ACalculate(void);
// --------------------------
};

}
#endif
