# AxoneNativeReadout

Passive native readout for the axonal recognition stage. The number of source
events is independent of the number of learned paths, so prefix and omission
patterns do not require false training-wave assignments. Every path still
receives the whole ordinary generator stream.

The caller freezes complete tree and receiver semantic hashes before its
evaluation series. It records the training lineage, cancels/removes the trainer,
sets the declared NDatasetMatrix pattern, resets the root, then calls Begin.
Observe runs after each root Calculate and before the external clock advance.
Finish accepts a complete finite uniformly sampled window with the declared
source events. Missing, additional or censored terminal/receiver responses are
returned as measured events; they do not make a scientifically negative
response an incomplete recording.

The adapter records source, terminals, somatic potentials, actual LT input and
receiver output through AxoneNativeSample. It checks native operation failures,
object lifetimes, clocks, scheduler order, actual whole-bank connections,
one-shot controls and frozen full physical semantics. Source Frequency/Delay
are normalized only in semantic comparisons and independently checked as
native one-shot controls. All other generator parameters remain protected.
Duplicate trial IDs, partial windows, missing ticks, graph/pattern mutation,
unexpected Reset and sample-sink failures cannot yield captureComplete.

Version 1 requires exactly three root components: dataset, tree and receiver.
It provides no coupled-receiver or physical-teacher scope, continuity between
presentations, training certificate, peak assignment, threshold calibration,
classification label or automatic TP/FP decision. Its outputEventThreshold is
an explicit signal-event threshold; it does not edit the receiver's LT threshold.
Training AxoneNativeProbe admission and verification remain unchanged.

Source-prepared implementation. Native compilation and execution are pending.
