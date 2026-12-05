## RU

**Проверка Delay завершена24.11.2026:** все18 адресных случаев обеих
топологий прошли, включая связанные свойства и native-владение. Новый
аргумент применяется до штатной записи свойства Rdk; AutoScale и прежняя
граница1,55с сохранены. Первоначальный набор132 имел130 pass и две ошибки
подготовки связи; он не переименовывается в132/132.
[Контракт](../Analysis/TimeLearnerDelayOwnership.ru.md) и
[первичные результаты/ограничения](../../../../Docs/StructTrain/TimeLearner/DelayConnectedFixture-20261124.ru.md).

**Актуальность06.12.2026:** алгоритмические и lifecycle-контракты
[A1–A8/L1–L8/H1 приняты](../../../../Docs/StructTrain/TimeLearner/AlgorithmLifecycleAccepted-20261203.ru.md),
дополнительно приняты исправления legacy bool и проверки scalar Build.
Полноту исходного плана определяет
[поэлементная ведомость](../../../../Docs/StructTrain/TimeLearner/FinalPlanRequirementLedger-20261206.ru.md),
а не исторические статусы ниже. Число импульсов в научном описании —M;
старые имена API и конфигураций сохраняются.

**Актуальное разделение режимов (07.11.2026):** отсутствие `ControllerVersion`
означает legacy1; явная версия2 использует подключённый configured native service.
См. [общий контракт версий, lifecycle и полного Train→Test](TimeLearnerControllerModes.ru.md)
и [актуальную приёмку](../../../../Docs/StructTrain/TimeLearner/ImplementationStatus.ru.md).
Ниже формулы, фазы и список legacy-свойств описывают совместимый путь версии1.
Они не заменяют ModelSpec/search и certificate gate версии2.

**Сверка 2026-09-22:** EnablePostTrainTuning=true и AutoScaleIterationGap=true по умолчанию. gap=span+settle+slack; dataset delay=settle+slack; при AutoScale=0 берётся max с заданным значением. Калибровка на Test Matrix не является независимым тестом. [Контракт и ограничения](../../../../Bin/Configs/SpikeSamples/StructTrain/AUDIT_2026-09-22.md).


## NNeuronTimeLearner — обучение временному паттерну

**Уточнение lifecycle 2026-10-26:** при live Build новый Neuron теперь проходит
native Init в конце BuildStructure. Ранее правильные связи и Ready=true могли
сочетаться с Init=false и нулевой динамикой после cold Reset. Это исправление
не меняет математическую цель. Частота корневой модели 20000 сама по себе не
доказывает частоту новых legacy-элементов; uniform-rate/growth остаётся отдельной
проверкой. [Причина, контракт и область проверки](../Analysis/TimeLearnerLiveRebuildInit.ru.md).

**Класс**: `NNeuronTimeLearner` — контейнер (`UNet`) с внутренним `NPulseNeuron` и дочерним `NDatasetMatrix`.
**Регистрация**: `NPulseLibrary.cpp` → `UploadClass("NNeuronTimeLearner", ...)`.
**База кода**: копия/адаптация [`NNeuronLearner`](NNeuronLearner.md).
**Алгоритм (подробно)**: [`Bin/Configs/SpikeSamples/StructTrain/TimeNeuronTimeLearner/ALGORITHM.md`](../../../../Bin/Configs/SpikeSamples/StructTrain/TimeNeuronTimeLearner/Train/ALGORITHM.md).
**Вариант с одним дендритом**: [`NNeuronTimeLearnerBranch`](NNeuronTimeLearnerBranch.md).

### Идея

Один генератор датасета подаёт **последовательность из N импульсов** одновременно на дистальные возбуждающие синапсы **всех** дендритов (fan-out): `DatasetMatrix.Generator1` → tip `ExcSynapse` каждого дендрита.

- Импульс `k` влияет на рост только дендрита `k` (пик измеряется на `Soma{k+1}`).
- **Последний** дендрит (`N−1`) — опора синхронизации: его длина не наращивается, к времени его пика подстраиваются дендриты `0..N-2`.
- **Joint train** (фаза 0): в одной пачке — подбор длины активного дендрита (round-robin) плюс нормализация амплитуд (parametric R по умолчанию). Фаза 1 в коде **не выставляется**. Переход к завершению использует `AllDendritesSynced() ∧ AllSynapsesNormalized()`; эти предикаты допускают best-effort выходы. При включённом PostTune перед Done выполняется фаза 3. Done не доказывает точную синхронизацию или избирательность.

### Ключевые параметры

| Свойство | Смысл |
|----------|--------|
| `NumInputDendrite` | Число дендритов = `MaxSpikesPerFeature` датасета |
| `InputPattern` | ISI-матрица `N×1` → `DatasetMatrix.MatrixData` |
| `Delay` | Пауза датасета между пачками |
| `IterationGap` (`t`) | Мин. время после первого импульса прошлой итерации до старта следующей |
| `SyncTolerance` | Допуск одновременности пиков (сек); default **0.02** |
| `PeakMeasureMargin` | Полуокно поиска пика вокруг `Expected[i]+cable delay` (default 0.06) |
| `DelayAgreeMarginMin` | Пол agree в `DelayUseOf`: `max(SyncTolerance, DelayAgreeMarginMin)` (default 0.03) |
| `TrainingPhase` | **0** joint train (длина+амплитуда); **1** legacy unused; **2** Done; **3** PostTune |
| `NormalizationMode` | **0** structural (±`NumSynapse`); **1** parametric tip R (default) |
| `TrainingLTZThreshold` / `FixedLTZThreshold` | Порог при обучении / после |
| `AutoCalibrateFixedLTZThreshold` | После Done: выставить `FixedLTZThreshold` по min/max LTZ последней synced-итерации |
| `CalibrateLTZThresholdMode` | 0 = gap_fraction (`min + f*(max-min)`), 1 = peak_fraction (`max*f`) |
| `CalibrateLTZThresholdFraction` | Доля (default 0.85) |
| `CalibratedFixedLTZThreshold` | Результат калибровки (state); при `-S` также отражается в `FixedLTZThreshold` в XML |

### Исторический legacy-протокол Sync / inference (SelectivityLtzCalibrate)

В исторической серии веса и `FixedLTZThreshold` переносились из
**Train/Parameters_00.xml**, поскольку Train Model мог содержать старые L;
применялся `merge_train_model.py`. Это описание прежнего эксперимента,
**не инструкция для нового V2 Train→Test**. Новый путь использует полный native
export/import с проверкой модели, см. общий контракт выше. Исторический источник:
[`SelectivityLtzCalibrate/ALGORITHM.md`](../../../../Bin/Configs/SpikeSamples/StructTrain/SelectivityLtzCalibrate/ALGORITHM.md).

### Критерий длины (coincidence)

```
needed[k] = PrevPeakRel[ref] - Expected[k]
delay_len = (L-1)·EstDelayPerSeg
delay_use = DelayFromPulse  если согласован с delay_len / peak_model (±agree_margin)
          иначе delay_len
dt = needed - delay_use
```

Пока нет valid peak опоры (`HasPrevPeakSnapshot` только при `PrevPeakValid[N−1]`) — **роста нет** (bootstrap).

### Lifecycle

- **ADefault** — defaults (`IterationGap=0.5`, `SyncTolerance=0.02`, `NormalizationMode=1`, высокий `TrainingLTZThreshold=100`). `SyncTolerance=1e-6` не ловит дискретные пики при `DefaultTimeStep=2000` (2000 шагов/с, dt=0.0005 с).
- **ABuild** → `BuildStructure`: `Neuron` (`NumSomaMembraneParts=N`, независимые длины) + `DatasetMatrix`, fan-out `Generator1` на все дистальные `ExcSynapse`.
- **ACalculate** → амплитуды; при `IsNeedToTrain` — `Training()`. Done проверяется **между** пачками.

### Config snippet

```ini
[Component]
ClassName = NNeuronTimeLearner
Name = NeuronTimeLearner1
NumInputDendrite = 4
IterationGap = 1.5
SyncTolerance = 0.02
NormalizationMode = 1
```

Внутренний `DatasetMatrix`: `NumFeatures=1`, `MaxSpikesPerFeature=NumInputDendrite`, `StateGeneration=2`.

Sample: `Bin/Configs/SpikeSamples/StructTrain/TimeNeuronTimeLearner`.

### Связанные документы

- [Общие legacy-политики контроллера и сохранённые ограничения](../Analysis/TimeLearnerSharedPolicies.ru.md)
- [Новый контур final verification и границы его подключения](../Analysis/TimeLearnerFinalVerification.ru.md)
- [Внутренний C++ исполнитель native-проб и ограничения нового пути](../Analysis/TimeLearnerNativeExecution.ru.md)
- [`NNeuronTimeLearnerBranch`](NNeuronTimeLearnerBranch.md)
- [`NNeuronLearner`](NNeuronLearner.md)
- [`NDatasetMatrix`](NDatasetMatrix.md)
- Эталон wiring: `Bin/Configs/Users/user/TimePatternDetectionTest01`


Перенос owned C₀ и его проверенные границы описаны в
[TimeLearnerCapacitanceStateTransfer](../Analysis/TimeLearnerCapacitanceStateTransfer.ru.md).
Ранняя заметка о неподтверждённом candidate schema3 относилась к снимку его
разработки. Актуальный объём runtime приёмки, включая последующие схемы,
проверяйте по корневой сводке; полная C-trim/physics matrix этим не закрывается.


### Контракт выбора пика, уточнение07.11.2026

В Train измеряется максимум отклика закреплённого за входом импульса;
глобальный максимум полной пачки его не заменяет. В Test амплитудная
характеристика относится к паттерну целиком, а качество классификации — к
реальным выходным спайкам, включая поздние ложные ответы. Общий пик слившихся
откликов консервативно считается неоднозначным для раздельного назначения;
научный вопрос не объявляется окончательно решённым. Несколько меньших
экстремумов от одного одиночного импульса не запрещают уникальный наибольший
максимум. [Диагностическая schema5, проверенный scope и ограничения](../Analysis/TimeLearnerSingleImpulseMaximum.ru.md)
не заменяет обучение штатной пачкой и не выдаёт TrainingCertificate.
