# NAxoneDelay — феноменологическая задержка аксона

**Каталог:** [Component-Catalog.md](../Component-Catalog.md).

## RU

### Назначение

**Класс**: `NAxoneDelay` — задержка `Input` на `DelayTime` секунд (буфер как у `NPulseDelay`).  
**Не путать** с `NPDelay` / `NPulseDelay`.  
**Регистрация**: `NPulseLibrary.cpp` → `UploadClass("NAxoneDelay", ...)`.

Default `DelayTime = 0.001` (≈ длительность спайка). Pass-through только при `desired_buffer_length==0` или `DelayTime<=0` (порог 0.001 **не** используется, чтобы 1 мс реально задерживал).

### Свойства

| Свойство | Default | Описание |
|----------|---------|----------|
| `DelayTime` | 0.001 | Задержка [с]; целое N = `int(DelayTime*TimeStep)`; фактическая задержка при N>0 — **N** тактов (дробная часть отбрасывается) |

## Источники

[Literature-References.md](../Literature-References.md): **[14]**, **[25]**; SNM §2.6.

---

## EN

Registered as `NAxoneDelay` in `NPulseLibrary.cpp`. Buffer length is N=`int(DelayTime*TimeStep)` ticks (TimeStep is frequency in steps/s). At 2000 steps/s, DelayTime=0.001 produces 1 ms (2 ticks). Fractional DelayTime*TimeStep is truncated.

## Cached frequency correction

The first server baseline exposed a stale queue length when DelayTime kept its 1ms factory value and the native frequency changed from 2000Hz to 20000/40000Hz. UContainer::SetGlobalTimeStep does not invalidate Ready, and equality checking can skip the DelayTime setter. The new source synchronizes its cached frequency/delay in Reset and Calculate as well as Build. A changed frequency discards buffered samples, including changes that keep the same integer queue length; samples from different clock grids are not reinterpreted. This is not a continuous-state checkpoint transfer. Physical tests must keep frequency fixed within a declared presentation.

Status: correction prepared after the 45-case server baseline; requires a new native build and replay. The former failed observations remain archived.
