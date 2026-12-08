# AxoneArborObservationStore

Library C++ writer/reader for external Cal/Test observations. It does not
calculate a model, edit parameters, reconstruct spikes, select thresholds or
classify patterns. All potentials and thresholds retain their original model
units. It keeps declared requests and file references, never the history of
raw observation matrices.

Create the store in a fresh absolute directory whose parent already exists.
Only one writer owns that directory. Before Queue/Calculate call DeclareWindow
with independent requests from the design. For joint Cal use the pure
DeclareAxoneArborCalibrationRequests helper; the Cal Queue uses that same helper.
The immutable declaration includes duration explicitly, not inferred end-begin.

StoreWindow writes a private pending directory. One compressed file per receiver
contains its complete native observation and physical before/after identities,
terminal events and output events. A common file contains source/tree/binding
data. Compression is Qt qCompress zlib; both compressed and original JSON bytes
have SHA256 records. The manifest binds the store header, predeclared requests,
phase/ordinal and all files. Its raw SHA256 becomes the published directory name
and returned reference. No existing scientific file is overwritten.

This preserves the complete returned joint-result structure. Terminal data in
that structure are event intervals/peaks, not dense per-tick terminal traces.
A scientific protocol requiring dense terminal samples must additionally record
the existing onSample callback and bind its raw files in the experiment archive;
the store cannot reconstruct such traces from terminal events.

Normal partial/invalid captures are retained. The strict calibration load path
rejects them. An I/O/budget failure leaves the writer faulted and preserves its
unpublished staging; it does not retry or remove completed data. Root/source,
window, per-file and file-count budgets remain the caller's responsibility in
addition to the store limits and the containing process Job.

LoadObservation retrieves one receiver using the independently declared request.
ReadObservation provides the same path for a cold, relocated store and requires
the expected request as an argument. DecodeNativeRecognitionObservation validates
all raw samples/events and exact schema fields. Never take the expected request
from the stored JSON itself. References must come from the trusted caller or
verified experiment archive, not from arbitrary files. File sizes, compressed
length headers and both SHA256 values are checked; loading must still run in a
bounded worker, as other scientific JSON processing does.

AuditWindow checks the full closed file roster, including hidden/system entries,
compressed/original hashes and JSON syntax. It is a file audit, not a Cal/Test
certificate. Ordinary primary-row loading verifies its selected file and manifest;
it does not re-read every other receiver on every load. The caller separately
archives/verifies all windows and freezes the calibrated physical model.

Default caps: 128MiB JSON per file, 512MiB compressed window, 32GiB store,
1024 windows and 50000 files. Callers must reserve suitable external disk capacity
and record their exact limits. Store files and raw data never belong in Git.

Status: new source; no compilation, filesystem round-trip or scientific M4
execution has yet been accepted. The separately frozen first runtime380 still
uses Pulse7e24 and does not include this class.
