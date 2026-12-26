## RU

**Обучение на временной паттерн (PacketMode = 1).** Независимые дендриты, выборка трудных паттернов и направленный перенос синапсов включаются отдельными свойствами: [описание](../TimeLearner/PacketRefinedTraining.ru.md).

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
означает legacy1; версия2 подключает общий configured native service и Branch
adapter. См. [контракт версий, lifecycle и полного Train→Test](TimeLearnerControllerModes.ru.md)
и [актуальный scope проверок](../../../../Docs/StructTrain/TimeLearner/ImplementationStatus.ru.md).
Следующие исторические фазы и legacy helper calls относятся к версии1.

**Сверка 2026-09-22:** фаза 0 — совместная настройка длины/амплитуды; 1 не назначается; 2 Done; 3 legacy CalibrateLtz при PostTune OFF; 4 PostTune. Defaults: EnablePostTrainTuning=true, AutoScaleIterationGap=true. SearchSynthetic вызывает ScaleTipR для snapshot. Done допускает best-effort. [Текущий контракт и ограничения](../../../../Bin/Configs/SpikeSamples/StructTrain/AUDIT_2026-09-22.md).


## NNeuronTimeLearnerBranch — обучение паттерну на одном дендрите

**Класс**: `NNeuronTimeLearnerBranch` — контейнер (`UNet`) с внутренним `NPulseNeuron` (1 сома + 1 дендрит) и `NDatasetMatrix` (как у `NNeuronTimeLearner`: `NumFeatures=1`, `MaxSpikesPerFeature=N`, один `Generator1`, ISI N×1).
**Регистрация**: `NPulseLibrary.cpp` → `UploadClass("NNeuronTimeLearnerBranch", ...)`.
**База**: независимая копия [`NNeuronTimeLearner`](NNeuronTimeLearner.md) (не наследник).
**Алгоритм**: [`Bin/Configs/SpikeSamples/StructTrain/TimeNeuronTimeLearnerBranch/ALGORITHM.md`](../../../../Bin/Configs/SpikeSamples/StructTrain/TimeNeuronTimeLearnerBranch/Train/ALGORITHM.md).

### Идея

`NumInputDendrite = N` — число **импульсов**, не дендритов. Физически: `Soma1` + цепь `Dendrite1_1 … Dendrite1_Lmax`.

`DendriteLength[k]` — **сегмент синапса импульса k** на `Dendrite1_{seg}` (`≥1`; на `Soma1` входов нет).

Обучение **в обратном порядке**: сначала якорь N−1, затем N−2 … 0. Нормализация амплитуды идёт вместе с синхронизацией текущего импульса. На время обучения `ApplyPulseGeneratorMute` оставляет активным только сегмент текущего импульса. В структурном режиме к `Generator1` подключаются все физические ExcSynapse этого сегмента, поскольку их число задаётся структурным обучением; в параметрическом режиме на сегменте остаётся один ExcSynapse. Остальные сегменты отключены, чтобы текущий импульс воздействовал только на одну точку кабеля. Это уточнение внесено в рабочую реализацию 2026-10-15 и ожидает окончания парной W03-проверки.

### Ключевые параметры

Как у `NNeuronTimeLearner`, плюс семантика `DendriteLength` как сегментов импульсов. Cold: `[1,1,1,1]` при N=4.

Sample: `Bin/Configs/SpikeSamples/StructTrain/TimeNeuronTimeLearnerBranch`.

Общие вычисления задержки, пиков, импульсов и Rs вынесены в
[legacy-политики контроллера](../Analysis/TimeLearnerSharedPolicies.ru.md).
Само механическое выделение legacy helpers не реализовало версию2.
В текущем коде версия2 подключена отдельно; её критерии и управление
нельзя выводить из перечисленных legacy helper calls.

Отдельный [FinalVerificationSession](../Analysis/TimeLearnerFinalVerification.ru.md)
реализует fresh all-input проверку и используется native service версии2.
Legacy AllSynapsesNormalized/EndOfLearning сохраняются для совместимого пути;
его старый Done не следует объявлять сертификатом нового контроллера.

Для обоих классов добавлен внутренний [API native-проб](../Analysis/TimeLearnerNativeExecution.ru.md),
включая временный Branch solo routing и lifecycle validation. Самостоятельный
API не переключает старую конфигурацию автоматически: для нового bounded
service явно выбирают ControllerVersion=2 и ControllerConfiguration.


### Уточнение 2026-09-23 (9a6cee0b)

Search после выбора Tips запускает отдельный free-run; при плохом landscape возвращает snapshot. При включённом mid Search Train оставляет silent-порог, Finalize запрещает второй inference-mid в этом процессе; следующий Test использует новый процесс/reset. Обычный finite inference failure также оставляет silent, но Complete не означает успешную калибровку. Остаются NaN/setup/fallback-metric проблемы и неподдержанный выбор LTZ в free-run. Same-Matrix mid (sample 0 — target) принят как текущая особенность A07. [Текущий контракт](../../../../Bin/Configs/SpikeSamples/StructTrain/AUDIT_2026-09-22.md).


Перенос owned C₀ описан в
[TimeLearnerCapacitanceStateTransfer](../Analysis/TimeLearnerCapacitanceStateTransfer.ru.md).
Раннее описание candidate schema3 не является текущим статусом всех codecs.
Объём серверной приёмки и оставшаяся C-trim/physics matrix указаны в корневой
сводке; её нельзя заменить фактом наличия одного API.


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
