# AxoneArborIndependentEvaluation

Passive post-Cal evaluation of every recipient during one common source window.
Uses AxoneArborRecognitionCapture; performs no Calculate, time advancement,
learning, threshold edits or classification. Potentials retain model units.

The caller supplies fingerprints from a separately verified physical export:
source parameters (except per-packet Frequency/Delay), tree, complete ordered
bindings, receiver models and actual thresholds. Export/Cal SHA references are
preserved but their external archive authenticity is not attested by this class.
Terminal diagnostic Cal outcomes stay distinct from Confirmed.

One instance owns one declared phase. IndependentTest projects each receiver's
own target and common independent foils; other receivers' positive windows are
still fully acquired. HistoricalReadout preserves its original global order and
separate interpretation. ColdTargetReplay contains exactly one target window:
after each fresh import construct a new instance with new actual bindings and
the same frozen fingerprints. Never bypass a stale old instance's identity check.

Next returns an idempotent declaration. Prepare the exact complete ordinary
source packet and quiescent root, then Queue; its declareWindow callback receives
independent expected requests before capture is armed. Reset the whole root,
Begin, perform external Calculate/Observe/time advancement, then Finish.
Capture's existing revision guards check unchanged physics during every sample.
Absolute clocks cannot rewind between this instance's windows.

Finish passes the full joint result to storeWindow BEFORE advancing; incomplete
captures are retained, then rejected. An I/O error is terminal, never a request
to replay the model. The required onSample callback supports dense terminal
traces, which ObservationStore's event lists cannot reconstruct. Its actual file
persistence and byte/scalar/file-count admission remain external obligations.

The component does not retain prior raw matrices or calculate Test metrics.
Its journal holds references and observation hashes. A bounded independent
reader must audit all archived windows and primary projections. Configs must be
decoded/bound to the full 400-panel scientific manifest separately. Small M2
engineering fixtures are not the M4/20kHz scientific series or a training proof.

Source syntax scope verified on .15 on 9 December 2026: both MSVC /Zs
operations returned zero and a separate closed readback verified all 636
source files. The original source Job remained negative because its VCTIP
auxiliary timed out; that history is preserved. No fixture bodies or models
ran. A new runtime, actual 27 engineering checks and the scientific M4 series
are still required. See the root protocol P8NativeIndependentEvaluation429.
