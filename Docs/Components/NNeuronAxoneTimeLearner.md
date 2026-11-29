# NNeuronAxoneTimeLearner

Самостоятельный компонент управления без физических дочерних компонентов.
Источник, NAxoneTreeChain и NPulseNeuron принадлежат корневой сети.
Компонент хранит ссылки, исключительное право изменения частных задержек,
журнал поиска и результат проверки. Удаление или Free тренера не удаляет
эти физические компоненты.

Версия 1 выполняет диагностику терминальных фронтов. Версия 2 соединяет
полные физические измерения, подбор задержек и нормализации и свежую
финальную проверку. Исполнение версии 2 пока не проверено; она находится
в рабочей ветке. Версия 1 не выдаёт IsTrained=true.

## Привязки и параметры

| Свойство | Смысл |
|---|---|
| ControllerVersion | 1 — терминальная диагностика; 2 — управляемый поиск |
| SourcePath | Генератор относительно корневой сети; по умолчанию DatasetMatrix.Generator1 |
| TreePath / ReceiverPath | Дерево и получатель; по умолчанию Axon / Neuron |
| PathBindings | Строгий JSON привязок стабильных портов, банков и изменяемых междоузлий |
| MaximumPresentations | Общий предел запросов сессии, не больше 2048 |
| MaximumInternodeDelay | Максимальная задержка одного изменяемого междоузлия, секунды |
| AlignmentTolerance | Временной допуск диагностики версии 1; версия 2 использует tolerances своей конфигурации |

Пример PathBindings:

```json
{"schema_version":1,"paths":[
  {"port":"first","membrane":"Dendrite1_1","internode":1},
  {"port":"last","membrane":"Dendrite2_1","internode":1}
]}
```

Для каждого пути требуется отдельная конечная секция NAxoneChainAndDelay
и соответствующий участок Soma1, Soma2, … в физическом порядке входов.
Междоузлие нумеруется с 1, максимальный индекс меньше NumNodes. Секции
должны быть частными листьями: посторонние потребители любого их выхода,
включая основной Output дерева и OutInCopy, не допускаются. Общие секции
дерева и генератор не изменяются. Последний путь является фиксированной
опорой. Поддерживается 2–16 путей.

Текущая версия 2 использует NDatasetMatrix с одним обычным
NPulseGeneratorTransit, непосредственно питающим вход дерева. Каждый
терминал передаёт всю пачку. Скрытого распределения импульсов по номерам
нет. StateGeneration=2, LoopSamples=false, AdvanceSampleAfterBurst=false,
Amplitude=1, FrequencyDeviation=0, UseTransitSignal=false,
UsePatternOutput=false. Delay набора данных должен превышать полное
окно измерения как минимум на два такта.

## Внешний координатор версии 2

AxoneManagedTrainingConfig задаёт VerificationProtocol схемы 3 с явным
AxoneFullBurst, OrderedWholeBurst и AssignedBurstWave, sourceIsi, endTick,
бюджет, границы нормализации и допуски. Идентификаторы входов протокола
имеют вид axon_<port> и идут в порядке PathBindings; каждый связан со
своим фактическим импульсом. Первая величина sourceIsi — задержка первого
импульса, последующие — межимпульсные интервалы, в секундах.

maximumPresentations должен совпадать со свойством компонента;
maximumDelayTicks — с floor(MaximumInternodeDelay × частота).
maximumSynapses находится в диапазоне 1–128. В режиме TipResistance
каждый банк содержит ровно один синапс. Образ синапса должен быть
плоским, одинаковым для всех элементов банка, без WeightInput и Trainer.

Корневая сеть рассчитывает источник, дерево, получателя, затем тренер.
Тренер сам наблюдает текущий такт в ACalculate. Координатор не должен
дополнительно вызывать AxoneNativeProbe::Observe для той же пробы.

```cpp
trainer->ControllerVersion = 2;
trainer->MaximumPresentations = int(configuration.maximumPresentations);
trainer->BeginManagedTraining(runId, configuration);
while (const auto request = trainer->NextManagedPresentation()) {
    environment->GetTime().SetTime(0);
    network->Reset();
    trainer->BeginManagedPresentation();
    const auto marker = network->OperationFailureSequence();
    for (unsigned tick = 0; tick <= request->request.endTick; ++tick) {
        network->Calculate();
        if (network->HasOperationFailureSince(marker)) break;
        environment->IncreaseModelTimeByStep();
    }
    const auto measured = trainer->FinishManagedPresentation();
    // Сохранить measured и первичные отсчёты configuration.onSample.
    if (!measured.captureComplete || !measured.evidence.observation.valid) break;
}
const auto report = trainer->ManagedTrainingReport();
```

NextManagedPresentation возвращает план текущего запроса. Повторное чтение
того же плана не расходует ещё одно предъявление. Внутренний callback
измерения наружу не возвращается. BeginManagedPresentation требует нового
корневого Reset. Сброс во время наблюдения аннулирует его. Изменения
задержек и банков выполняются между предъявлениями, без вложенного
Calculate и без Reset корневой сети из ACalculate.

## Измерения, поиск и результат

Сначала записываются отдельные исходные полные предъявления для каждого
входа. Собственная исходная выбранная амплитуда каждого входа остаётся
его целью. Шаг поиска использует свежую опорную и отдельную измеряемую
пробу при одной физической версии. Сначала предлагается целое число
тактов задержки, затем число синапсов либо сопротивление. Предложения
проверяются реальным расчётом; интерполяция не принимает решение за него.

После раунда выполняется отдельный свежий проход FinalVerificationSession
по всем входам. Приоритеты и бюджет изложены в протоколе исследования.
Потеря терминального события, отсутствие отдельной волны, подмена ранней
вершины поздним максимумом и неполное окно не образуют допустимое
измерение. Неизвестное число выходных спайков не записывается как ноль.

RequestedPresentations, ActualPresentations и CompletedObservations считают
соответственно запросы, фактическое начало сигнала источника и завершённые
достоверные наблюдения. В общий предел входят исходные, опорные,
поисковые и финальные предъявления. Запас для полного финального прохода
резервируется внутри этого предела.

Финальные состояния различают Exact, OutsideTolerance, BudgetExhausted,
InvalidObservation и ExternalStop. IsTrained проверяет Exact и актуальность
сертификата относительно реальной структуры, параметров, источника,
текущего образца и эпохи. Одного наличия final_certificate недостаточно:
отрицательный финальный проход тоже имеет диагностический сертификат.
TerminalAlignmentVerified относится только к версии 1.

В версии 2 сохраняются типизированные идентичности полного дерева и
получателя, объединённая идентичность и полные измерения. Эти документы
не являются переносимым доказательством обучения всей сети. Классификация,
локальное правило, общий изменяемый ствол и перенос полного обученного
состояния требуют следующих этапов исследования.
