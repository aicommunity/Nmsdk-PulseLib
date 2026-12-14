// ===========================================================
// Version:        1.0.0
// ===========================================================
/* ***********************************************************
@Copyright Alexander V. Bakhshiev, 2009.
E-mail:		alexab@ailab.ru
url:            http://ailab.ru

This file - part of the project: Neuro Modeler Software Developer Kit (NMSDK)

File License:        BSD License
Project License:     BSD License
See file license.txt for more information
*********************************************************** */
#ifndef NPAC_H
#define NPAC_H

#include "NNet.h"


namespace NMSDK {

class RDK_LIB_TYPE NPac: public UNet
{
public: //  
/// Амплитуда входных импульсов
UProperty<vector<vector<double> >,NPac, ptPubParameter> PulseAmplitude;

/// Постоянная времени выделения медиатора
UProperty<vector<vector<double> >,NPac, ptPubParameter> SecretionTC;

/// Постоянная времени распада медиатора
UProperty<vector<vector<double> >,NPac, ptPubParameter> DissociationTC;

/// Коэффициент усиления
UProperty<vector<vector<double> >,NPac, ptPubParameter> Gain;

/// Режим работы
/// 0 - Обычный режим
/// 1 - Со сбросом при одновременной активации обоих каналов
UProperty<int,NPac, ptPubParameter> Mode;

/// Режим накопления
/// 0 - Выключен
/// 1 - Включен
UProperty<int,NPac, ptPubParameter> TCMode;

public: //   
UProperty<std::vector<MDMatrix<double>>, NPac, ptPubInput> Inputs;

UProperty<MDMatrix<double>, NPac, ptOutput | ptPubState> Output;

protected: //  
/// Промежуточное значение эффективности синапса
UProperty<vector<vector<double> >,NPac, ptPubState> PreOutput;

public: // 
// --------------------------
// --------------------------
// Конструкторы и деструкторы
// --------------------------
// --------------------------
NPac(void);
virtual ~NPac(void);
// --------------------------

protected:
// --------------------------
// --------------------------
// Методы управления общедоступными свойствами
// --------------------------
// Устанавливает амплитуду импульсов
// --------------------------
bool SetPulseAmplitude(const vector<vector<double> > &value);

// Постоянная времени выделения медиатора
bool SetSecretionTC(const vector<vector<double> > &value);

// Постоянная времени распада медиатора
bool SetDissociationTC(const vector<vector<double> > &value);

// Усиление
bool SetGain(const vector<vector<double> > &value);
// --------------------------

public:
// --------------------------
// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
// --------------------------
virtual NPac* New(void);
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

private:
bool CheckParameters(size_t width, double rate);
// --------------------------
};

class RDK_LIB_TYPE NCPac: public NPac
{
public:
// --------------------------
// --------------------------
// Системные методы управления объектом
// --------------------------
// Выделяет память для новой чистой копии объекта этого класса
// --------------------------
virtual NCPac* New(void);
// --------------------------

};

}
#endif
