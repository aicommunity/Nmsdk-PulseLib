# Native terminal measured-state selection

## Current contract (source reviewed 2026-12-01)

This section describes PulseLib
`0d001c5cd3d658bd96c6d49efc3bcda8d4fcfdb8`. The development notes below retain
their original evidence snapshots; earlier statements about unavailable cold
configuration or Python readers are historical, not current restrictions.

The operation is explicitly selected by `NativeTrainingPlan::terminalSelection`.
Configured training supports `terminal_selection`: configuration schema9 wraps
`terminal_base_schema_version` and rejects recursive terminal declarations.
This is not a new scalar learner property or a legacy default.

`NativeTrainingService::Finish` enters `Finalizing` only for `BudgetExhausted`,
with an explicit policy, a retained measured boundary, the search controller
and no certificate. Finalization runs at the next ordinary before-children
boundary. Its short authority, native import/readback, finite wall allowance
and reserved commit/rollback edits do not replenish search or probe budgets.
Successful restore preserves the stopped outcome and creates no fresh all-input
certificate or calibration authority. `already_current` means that the selected
graph already matches the actual graph; it does not mean convergence.

`InvalidObservation`, `ExternalStop` and explicit Reset do not enter this
budget-only path. A diagnostic stop may retain the actual edited graph whose
last attempted measurement was invalid. Summary9 can have `terminal_event =
null` and an empty journal. Consumers must read the actual exported graph and
outcome; they must not replace it with an initial template or call it a best
measured model. Summary `closed_boundary` and execution `completed_boundary`
have different meanings; a closed physical boundary does not prove convergence.

Package schema8 and summary9 separate the actual physical model from historical
search evidence. Python supports auditing/projection, explicit native recognition
conversion/import and frozen physical evaluation of these states. Evaluation
remains diagnostic when training did not converge; it does not resume a mid-probe
controller or transfer a certificate to a changed model.

Source trace: `NativeTrainingService.cpp::Finish`,
`NativeTrainingServiceTerminal.cpp::FinalizeMeasuredBoundary`, and
`ConfiguredNativeTraining.cpp` schema9 codec. The Branch/Rs C=1/C=0.25 nF pair
demonstrates actual stopped DATA, native roundtrips and complete baseline,
confirmation and Test observations, with poor selectivity and the original
budget outcomes retained. See the
[dated root report](https://github.com/aicommunity/Nmsdk/blob/3d35eaf2212f644b7b66346daedefcf490646a67/Docs/StructTrain/TimeLearner/BranchRsCapacityPairAndMetadataRecovery-20261201.ru.md)
and its external primary references. This does not accept every lifecycle,
topology, C-state or PostTune combination in the full plan.

## Historical development notes (through the first portable A2 follow-up)

The following implementation/test/pending statements describe those earlier
commits. They are retained for traceability, not as the current support matrix.

This is an explicit `NativeTrainingPlan::terminalSelection` capability, currently
for native validation. Existing cold JSON configurations do not enable it.
It is not yet a complete experimental release: the new versioned portable
boundary is implemented but still requires native validation and cold/runtime
and analysis integration.

After a budget stop with a retained controller-selected measured boundary, the
service enters `Finalizing`. The old actor's control lifetime is revoked. The
next ordinary before-children call grants one short-lived permit, validates the
actual terminal model against the stopped search and reserves two transactions
from the remaining declared edit allowance: one commit and one possible rollback.
No probes, iterations, model time or measurement budgets are replenished.

The adapter verifies the original owner lifetime, target/configuration, image
closure and quiet physical boundary. It builds private children through native
snapshot import, checks the permit and finalization wall allowance immediately
before attachment, then restores graph, Dataset, computing order, owner mirrors
and owned C-state. It reads back complete semantic identities. No nested
Calculate, shared prototype mutation, parent-C fallback or mid-probe checkpoint
is used. A bounded rollback retains the pre-transaction model on a rejected
candidate; failure to verify rollback remains an invalid model.

External stop or explicit Reset before the transaction does not trigger a
restore. A successful restore preserves BudgetExhausted and has no certificate.
Search history keeps its original epoch; the physical epoch advances by the
charged native transactions. Old observations are never rebound to the new
epoch. The event records source/selected/actual identities, charges and outcome.

Terminal scopes now dispatch to learned-state schema8 and summary schema9.
Schema8 nests the original schema1–7 historical search package separately
from the actual native graph, Dataset, individual parameters and owned C-state.
It validates both through their original native/proof paths. Import creates a
closed Finished DATA boundary, never a controller/dynamics checkpoint or live
authority. A restored graph cannot inherit the historical certificate.
Reset/warm control retains the terminal DATA journal; explicit cold retarget
starts a new evidence scope. Returning an old-format package describing the
restored graph as an ordinary terminal search state would be incorrect.

Native integration cases cover both topologies and N0/N1 with a real wall
deadline after a real unmeasured edit, response replay, owned C-state, external
stop, Reset, insufficient edit reservation and failed attachment. These cases
passed14/14 independently on Elder and as part of44/44 on M40 at
Root3c5bfe01609a6e6bd290aa9697938e885d5904b6 /
Pulse1d8fc24cdb19b4b0e399483d198314b84548f9ea. Workers and whole child groups
are closed; both primary archives are externally published on M40. This does
not finish portable export/replay or the full TimeLearner refactoring plan.
Later source-retention/assertion and historical-export changes are not covered
by those accepted gates.

The earlier snapshot-only M40 gate ran all30 cases:26 passed and four ordinary
empty-C snapshots failed their independent C-state equality. Non-const JSON
lookup had inserted a null baseline while collecting image dependencies.
Capture now uses value() lookup, preserving absent C-state. The original
failures remain evidence; all six snapshot cases passed in the new M4044 gate.

Terminal finalization also retains the physical SOURCE immediately before the
transaction, separately from the selected measured destination. Full native
neuron/Dataset snapshots and owned C-state are retained as immutable DATA;
the public source view exposes no Restore method or permit. Capture is bounded
to64MiB, uses the already declared finalization wall allowance, and precedes
edit-budget admission. Retention exhaustion stops without a physical edit and
keeps BudgetExhausted. Source identity/C-state are linked into the event.
Reset and a new control session release this transient source boundary.

This is the foundation for exporting historical search against its original
graph while separately exporting the restored actual graph. The portable
factory now exports the separate actual and historical boundaries. Additional integration
assertions compare the source snapshot with independent pre-transition
readbacks, including rollback and insufficient-edit cases. Those assertions
were not present in the accepted Root3c5/Pulse1d8 jobs.

Historical export plumbing now has a read-only, factory-created context. The
existing protocol3, composite4 and candidate-window5 exporters can validate a
private historical graph and use the stopped transcript epoch. They continue
their original native/proof/C0/image checks; primary records are referenced
from the original service rather than copying the whole controller or its raw
sample journal. The schema8 factory uses this context; ordinary schema1–7
exports do not silently reinterpret a terminal transition. Event schema2
retains source/selected/actual bindings and charged transactions. Its journal
is bounded to4096 entries, with plain probe evidence or references to the
retained composite family measurements.

The new code and its expanded tests are not covered by the earlier44/14 gates.
The pending native gate includes fresh-process response comparison, altered
actual epoch/parameters/images, external stop, failed attachment, edit-budget
exhaustion, warm control, and unchanged completed/stopped boundaries in both
topologies and protocol4/5. Large heterogeneous C0 growth/warm coverage and
aggregate memory accounting remain required. Cold/runtime declarations and
Python DATA/scorer/publishing support are still open; no public configuration
enables this capability yet.

The first portable A2 SDK built and ran all56 cases:44 passed and12 failed.
All12 new composite boundaries passed. The twelve plain child-process checks
attempted warm Start before the fresh owner's ordinary Build/Init sequence and
were rejected by the ready/initialized guard. The corrected fixture starts warm
control only after that existing sequence; it adds no learner-specific wake-up
Build. The original rejected gate and its full primary remain archived.

The current follow-up adds `historical_summary` to summary9, retaining the
original transcript epoch, trial identities, C0 witnesses and counters rather
than relabelling them as actual-epoch measurements. Ordinary summary signatures
and semantics remain unchanged. Legacy plain completed packages did not store
a reason: schema8 retains that terminal diagnostic without inventing an absent
historical reason binding, while all certificate/outcome/model checks remain.
Four new plain completed no-transition controls cover Classic/Branch and N0/N1;
their broad sync.2 is explicitly an engineering transport fixture. This follow-up
and the new Python DATA reader are not covered by the rejected A2 gate.
