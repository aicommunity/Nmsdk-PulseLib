# ConstructAxoneLearnerModel

Cold graph builder for a network-owned packet source, NAxoneTreeChain,
short independent receiving banks and NNeuronAxoneTimeLearner version 2.
The API is declared in Core/TimeLearner/AxoneNativeModelBuilder.h.

The caller registers receiver and axonal LT class images, supplies a complete
NativeModelSpec with M=2..16 inputs at dendritic position one, and provides an
empty top-level network at the same clock. The builder creates the ordinary
NDatasetMatrix/NPulseGeneratorTransit source, one regenerative stem and one
private NAxoneChainAndDelay leaf per bank. Every synapse of each bank is linked
to that leaf's full output. The trainer owns no physical children.

Axonal node capacity is an explicit construction value applied to both channels
of every node, including the stem. The builder performs native Init/Reset,
checks operation failures and effective capacities/clock/source controls, then
returns physical bindings and a semantic model identity. It never Calculate-s
the network or runs training. The caller remains responsible for setting time,
resetting the root between presentations, advancing time, and saving evidence.

Validation rejects long dendritic allocations before graph mutation. Failures
after construction begins carry modelMayHaveChanged=true. Such a partial cold
network must be discarded; this API does not promise transactional rollback or
replace an existing graph. It does not change defaults, class images, or other
receivers. Shared-stem plasticity and structural growth are separate operations.

Capacity is currently an overlay on the existing nodes, not a derived membrane
class image inherited by future nodes. Direct growth through the underlying
chain would therefore not preserve this recipe automatically. Before enabling
structural learning, introduce an immutable node membrane image or an explicit
uniform construction policy, validate every new node, and commit the connected
tree through the declared structural transaction. The managed pilot changes
only existing private delay buffers and receiving banks.

Two native builder checks and four M=4 scientific pilot conditions are prepared
in P2-managed-m4-pilot-v1. This source documentation does not imply their server
acceptance or successful M=4 learning.
