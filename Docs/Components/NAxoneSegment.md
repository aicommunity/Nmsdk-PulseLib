# NAxoneSegment — регенеративный сегмент аксона

**Каталог:** [Component-Catalog.md](../Component-Catalog.md).

## RU

### Назначение

**Класс**: `NAxoneSegment` — минимальный регенеративный узел (как сома+LTZone нейрона).  
**Регистрация**: `NPulseLibrary.cpp` → `UploadClass("NAxoneSegment", ...)` (после `NPMembraneBio` / `NPNeuronPosCGenerator`).

Дети (`BuildStructure` + `AddMissingComponent`):

1. `Inertial` (`NAperiodicLink`, `Bias=-1`) — вход сегмента
2. `PosGenerator` (`NPNeuronPosCGenerator`, Amplitude=+1)
3. `Soma` (`NPMembraneBio`)
4. `LTZone` (`NPulseLTZoneThreshold`, `Threshold=0.03`, `ThresholdOff=0`)

Линки:

- `Inertial.Output` → `Soma.ExcChannel.ChannelInputs` (вместо NegGenerator −1)
- `PosGenerator.Output` → `Soma.InhChannel.ChannelInputs`
- `Soma.Exc/InhChannel.Output` → `LTZone.Inputs`
- `LTZone.Output` → `Soma.InputFeedbackSignal`

Feed-in: `Calculate()` пишет `Input` → `Inertial.Input`. Feed-out: `ACalculate` копирует `LTZone.Output`.

### Свойства

| Свойство | Default | Описание |
|----------|---------|----------|
| `MembraneClassName` | NPMembraneBio | Класс сомы |
| `LTZoneClassName` | NPulseLTZoneThreshold | Класс LTZone |
| `PosGeneratorClassName` | NPNeuronPosCGenerator | Класс +1 генератора |

Фабричный порог `Threshold=0.03`, `ThresholdOff=0` задаётся при создании нового стандартного LT-узла и при явном `Default`. `Build`, `Reset` и `ApplyDiagramLayout` сохраняют индивидуальные пороги существующего узла; раскладка меняет только координаты и обновляет указатели на детей. Собственный образ LT-зоны сохраняет свои исходные значения.

Историческое обоснование значения 0.03: у минимального сегмента (Inertial→Soma, без синапсов) приводилась оценка пика LTZ на первом шаге около 0.025. Рабочий диапазон и зависимость проведения от шага времени требуют новых измерений P1. Изменения lifecycle пока подготовлены в исходниках, без сборки и исполняемых проверок.

## Источники

[Literature-References.md](../Literature-References.md): **[26]**, **[29]**, **[C]**.

---

## EN

Regenerative axon segment: inertial link (Bias=-1) + soma + PosGenerator(+1) + LTZone feedback, same pattern as minimal `NPulseNeuron`.
