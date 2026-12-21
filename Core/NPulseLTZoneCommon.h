// ===========================================================
// Version:        3.0.3
// ===========================================================
/* ***********************************************************
@Copyright Alexander V. Bakhshiev, 2016.
E-mail:		alexab@ailab.ru
url:            http://ailab.ru

This file - part of the project: Neuro Modeler Software Developer Kit (NMSDK)

File License:        BSD License
Project License:     BSD License
See file license.txt for more information
*********************************************************** */

#ifndef NPULSE_LTZONE_COMMON_H
#define NPULSE_LTZONE_COMMON_H

#include "NPulseGenerator.h"

namespace NMSDK {

class NPulseNeuron;

class RDK_LIB_TYPE NLTZone: public UNet
{
public: //  
/// Порог возбуждения нейрона
UProperty<double,NLTZone, ptPubParameter> Threshold;

/// Порог завершения генерации импульса нейроном
UProperty<double,NLTZone, ptPubParameter> ThresholdOff;

/// Признак наличия усреднения в выходных данных нейрона
UProperty<bool,NLTZone, ptPubParameter> UseAveragePotential;

public: //   
/// Данные с ионных механизмов участков мембраны
UProperty<std::vector<MDMatrix<double>>,NLTZone, ptInput | ptPubState> Inputs;

/// Выход источника сигнала
UProperty<MDMatrix<double>, NLTZone, ptOutput | ptPubState> Output;

public: // 
/// Потенциал нейрона, сравниваемый с порогом
UProperty<double,NLTZone, ptPubState> Potential;


/// Нейрон владелец мембраны канала
//NPulseNeuron* Neuron;

protected: //  

protected: //  
/// Число подключенных синапсов к этой низкопороговой зоне
int CachedNumAConnectors;

public: // 
// --------------------------
// --------------------------
// Конструкторы и деструкторы
// --------------------------
// --------------------------
NLTZone(void);
virtual ~NLTZone(void);
// --------------------------

// --------------------------
// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
// Устанавливает порог нейрона
// --------------------------
bool SetThreshold(const double &value);

// Устанавливает порог завершения генерации импульса нейроном
bool SetThresholdOff(const double &value);
// --------------------------

// --------------------------
// --------------------------
// Скрытые методы управления счетом
// --------------------------
// --------------------------
protected:
// Восстановление настроек по умолчанию и сброс процесса счета
virtual bool ADefault(void);

// Сброс процесса счета.
virtual bool AReset(void);
// --------------------------
};


class RDK_LIB_TYPE NPulseLTZoneCommon: public NLTZone
{
public: //  
/// Число ионных механизмов в группе
/// (используется при нормировке суммарного входного потенциала)
/// Например если участок мембраны всегда состоит из 2 ионых механизмов
/// дающих вклад разных знаков, то параметр равен 2. Иначе 1.
UProperty<int,NPulseLTZoneCommon, ptPubParameter> NumChannelsInGroup;

/// Амплитуда импульсов
UProperty<double,NPulseLTZoneCommon, ptPubParameter> PulseAmplitude;

/// Длительность импульса
UProperty<double,NPulseLTZoneCommon, ptPubParameter> PulseLength;

/// Интервал времени оценки частоты генерации
UProperty<double,NPulseLTZoneCommon, ptPubParameter> AvgInterval;

public: //   
/// Потенциал (для этого компонента копирует PulseOutput) (1)
UProperty<MDMatrix<double>,NPulseLTZoneCommon, ptOutput | ptPubState> OutputPotential;

/// Частота (2)
UProperty<MDMatrix<double>,NPulseLTZoneCommon, ptOutput | ptPubState> OutputFrequency;

/// Массив моментов времени начала импульсов (3)
UProperty<MDMatrix<double>,NPulseLTZoneCommon, ptOutput | ptPubState> OutputPulseTimes;

public: // 
/// Промежуточное значение потенциала
/// Следует использовать эту переменную для сохранения состояния мембранного потенциала
UProperty<double,NPulseLTZoneCommon,ptPubState> PrePotential;

protected: //  

protected: //  
// Суммарный потенциал
RDK::UProperty<double,NPulseLTZoneCommon,ptPubState> NeuralPotential;

/// Флаг наличия генерации
UProperty<int,NPulseLTZoneCommon,ptPubState> PulseCounter;

/// Средняя частота за заданный интервал времени
UProperty<list<double>,NPulseLTZoneCommon,ptPubState> AvgFrequencyCounter;

/// Признак текущей генерации импульса
UProperty<bool,NPulseLTZoneCommon,ptPubState> PulseFlag;

public: // 
// --------------------------
// --------------------------
// Конструкторы и деструкторы
// --------------------------
// --------------------------
NPulseLTZoneCommon(void);
virtual ~NPulseLTZoneCommon(void);
// --------------------------

// --------------------------
// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
// Устанавливает амплитуду импульсов
// --------------------------
bool SetPulseAmplitude(const double &value);
// --------------------------

// --------------------------
// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
// --------------------------
virtual NPulseLTZoneCommon* New(void);

// Actual summed input before an optional LT-zone integrator or stabilizer.
// Read-only observation; Potential/PrePotential can represent later stages.
double GetNeuralPotential(void) const { return NeuralPotential.GetData(); }
// --------------------------

// --------------------------
// --------------------------
// Методы доступа к компонентам
// --------------------------
// Метод проверяет на допустимость объекта данного типа
// в качестве компоненты данного объекта
// Метод возвращает 'true' в случае допустимости
// и 'false' в случае некорректного типа
// --------------------------
virtual bool CheckComponentType(UEPtr<UContainer> comp) const;
// --------------------------


// --------------------------
// --------------------------
// Скрытые методы управления счетом
// --------------------------
// --------------------------
protected:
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
virtual bool ACalculate2(void);

/// Возвращает true если условие для генерации импульса выполнено
virtual bool CheckPulseOn(void);

/// Возвращает true если условие для генерации имульса не выполнено
virtual bool CheckPulseOff(void);
// --------------------------
};


}
#endif
