# Legacy Build/Reset: диагностика отказа

`NNeuronTimeLearner` и `NNeuronTimeLearnerBranch` подтверждают вызовы
Rdk Build/Reset/Calculate значением `true`. Оно не подтверждает корректность
модели или завершение обучения. Это относится также к compatibility-пути
без владения нативным контроллером.

Отказ BuildStructure, расчёта сопротивительных границ, ResetToUntrained
или синхронизации DatasetMatrix записывает операцию в
`NativeModelEditFailure()` с префиксом `legacy_lifecycle_` и переводит
`NativeTrainingController()` в typed `InvalidModel`. Старые детальные
коды интегратора и журнальные сообщения сохраняются. Сертификат Exact
не создаётся; legacy phase становится Failed. Флаг IsNeedToTrain снимается
через SetDataDirect, если его источник допускает запись. При подключённом
источнике решающими остаются ошибка и блокирование расчёта, а не флаг.

Штатный BeforeCalculate пропускает расчёт отклонённого дерева. Последующий
Reset только динамики не снимает эту ошибку и не начинает новое обучение.
После исправления конфигурации явный успешный Build может снять именно
эту legacy-ошибку. Default очищает управление по обычным правилам Rdk;
восстановление исходной структуры не подменяется обычным Reset.

У здорового пути частота, модели storage, параметры, вычислительный порядок,
математическая цель и допуски не меняются. Булевы значения setter и
внутренних проверяющих helpers сохраняют прежний смысл.

Адресная приёмка: реальные storage/Environment, обе топологии, четыре
причины отказа и здоровые Ns/Rs Build→Reset→повтор импульсного отклика.
Исходники тестов находятся в корневом
`Tests/Integration/Libraries/Test_PulseLib_LegacyLifecycleReturn.cpp`.
До выполнения и сверки этих тестов изменение является кандидатом,
а не принятой runtime-проверкой всего legacy-контроллера.

The first candidate native gate (2026-12-05,20 declared cases) did not pass:
12 healthy/affected reset cases passed;8 fault/recovery cases failed. An equal
StructureBuildMode assignment in the fixture could skip the setter, and implicit
Build/reset could replace a recorded failure. The revised fixture explicitly
invalidates through SetStructureBuildMode, checks Ready and actual invalid input,
and declares a1ms delay for its recovery positive control. A lifecycle failure
remains latched through implicit retries until a complete successful Build; failed
retries retain the first operation diagnostic. The failed candidate is retained,
not counted as runtime acceptance. A new exact-source gate is required.

Scoped runtime result: the revised library at61e76f1edb5fe683574bfc899e2513ac25f32595
passed all20 real-component cases on M40 with fixture Root
37b1241632608834e8afc6d8c876e237c9be5b4f. All8 fault operations retained typed
InvalidModel/first diagnostic, blocked invalid calculation and recovered after
a legal Build;4 healthy Ns/Rs replays and8 existing physical reset cases passed.
The full library SDK used Rootfb617d0056336836965cb9b95131810ffe6399ac;
only the test translation unit was replaced in a new executable. Original
SDK/source/cache/runtime files remained unchanged. This is scoped lifecycle
acceptance, not a new scientific training result or whole-plan completion.

The preceding fixed-endpoint recovery checks all saw counter0 at80 ticks.
The accepted first-positive observation instead records counter2 at21 ticks
for each fault case, within the earlier window. Thus the original endpoint
check missed a transient positive counter; a1.55s effective inter-sample gap
is not evidence that the first recovered pulse occurs after1.55s. The actual
gap only bounds the observation horizon. Earlier failed gate bytes are retained.
