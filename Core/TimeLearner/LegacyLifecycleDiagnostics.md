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
