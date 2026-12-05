# Общая диспетчеризация lifecycle TimeLearner

Механическое выделение из Pulse `cc97149c90ce98ff24ca688452f4a40d54e0e63d`
имеет [реальную приёмку18/133 и сравнение700 CSV](../../../../Docs/StructTrain/TimeLearner/SharedLifecycleNormalAcceptance.ru.md).
Это ограниченный A/B конкретного inventory, а не утверждение равенства
всех протоколов. К06.12.2026 также приняты
[конечные A/L контракты](../../../../Docs/StructTrain/TimeLearner/AlgorithmLifecycleAccepted-20261203.ru.md)
и [legacy-диагностика bool](../../../../Docs/StructTrain/TimeLearner/LegacyLifecycleBoolAccepted-20261205.ru.md).
Первоначальная постановка проверок ниже сохранена как описание своего снимка.

Оба компонентных класса сохраняют виртуальные ABeforeCalculate/ABeforeDefault/ABeforeReset. Общий NativeLearnerLifecycle выполняет прежний порядок действий с теми же полями состояния:

- BeforeCalculate: вход в live finalization, PostTune, recognition, configured training, training/probe before-children, затем legacy readiness и preflight.
- BeforeDefault: прерывание PostTune и освобождение связанных состояний, инвалидация target/control, затем квалифицированный базовый hook.
- BeforeReset: прерывание PostTune; явный Reset очищает управление, implicit Reset инвалидирует активную пробу; восстановление legacy readout и базовый hook.

Rdk вызывает эти hooks и рассчитывает детей своим scheduler. Все пути диспетчера возвращают true; ошибки остаются в NativeEditFailure, состояниях training/probe и ForceSkipComponentCalculation. Конкретные классы передают базовые hooks лямбдами, сохраняя квалифицированный вызов UNet.

Integration-preflight predicate остаётся в каждом .cpp: Classic использует failure codes2/3/4, Branch4/5/6. Одинаковый текст прежних hooks не означал одинаковых числовых кодов. Общий helper принимает сам predicate и не дублирует эту таблицу.

В inverse text check три тела методов возвращаются к исходным байтам после обратной замены owner и callback-параметров; ABI полей и публичные properties сохраняются. Это только механическое свидетельство. На момент постановки требовались реальные scheduler/native gates, canaries пропуска нестабильной сомы, interruption/reset/default и A/B с исходным SDK; фактические результаты перечислены в ссылках выше. Математические изменения поиска проходят отдельными commits.
