# AxoneNetworkArchive

ExportAxoneNetworkArchive records a complete passive source/tree/receiver
network through native XML and full typed ModelIdentity, including immutable
class-image definitions and their dependencies. It preserves cross-root links
and structural selectors for later growth. It uses the existing native snapshot,
image registry and serializer validation; the neuron archive path retains its
own training/calibration schema.

The caller cancels/removes the controller and explicitly resets the root first.
Export does not reset or calculate the live model. The source must be the
declared single-feature ordinary NDatasetMatrix/NPulseGeneratorTransit stream,
with one-shot controls and a full stream at every receiving bank. Exactly three
root components and uniform native clocks are required. The exported graph has
fresh reset dynamics. Persistent delay and membrane/synapse overlays remain.

ImportAxoneNetworkArchive loads into the current empty, uninitialized top-level
network at its archived frequency. It verifies the package, native snapshot,
image fingerprints and complete dependency order, validates/registers immutable
images, loads the whole native graph, initializes/resets it and verifies all
semantics and actual source/tree/receiver bindings. Existing conflicting images
are never overwritten. A late failure can leave images or part of the new
owner; discard that owner/import storage before retrying. This is not a live
replacement transaction or a rollback API.

The package explicitly has training_attested=false and dynamic_checkpoint=false.
Optional lineage contains external run/source/report/archive references; it is
not a portable training certificate. No controller, edit lease, recognition
decision, threshold calibration, coupled-receiver scope or history checkpoint
is created or restored.

Prepared engineering tests cover unchanged export, same-storage full-waveform
roundtrip, malformed packages, owner preconditions, and a fresh native process
without the parent private images. The common neuron serializer has 25 declared
regressions. Compilation, execution and independent evidence checks are pending.
