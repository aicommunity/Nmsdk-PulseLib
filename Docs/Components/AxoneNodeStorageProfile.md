# RegisterAxoneNodeStorageProfile

Creates immutable membrane and LT images for existing and future axonal
nodes. The declaration is in Core/TimeLearner/AxoneNodeStorageProfile.h.
It retains complete native channel parameters from the chosen membrane,
changes capacity, and derives a membrane image using those channel images.
LT threshold, off threshold, integration time, pulse amplitude, integration
and spike stabilization are explicit recipe values.

Supply the returned membraneClass and ltZoneClass to the corresponding
properties of NAxoneChain or NAxoneChainAndDelay before construction.
Nodes subsequently created by the chain then use the same images. The helper
does not apply factory defaults to a live graph or register a second model
of regeneration. It does not implement connected tree replacement, leases,
receiver rewiring or transactional growth.

Channel copies are private and disconnected from their construction template.
Class image registration performs its existing native-copy checks. Repeated
names require equivalent images. Registration itself is not an atomic rollback
of the complete class namespace; a failed later publication may leave unused
immutable images. Perform registration before constructing scientific graphs.

P2-uniform-node-profile-v1 prepares four server checks: base-image immutability
and name conflicts, invalid input, and complete model/waveform comparison plus
quiescent 3-to-7-node growth for each carrier. The checks record node output,
soma potential and LT input before and after growth. No training or connected
receiver transaction is claimed. Native compilation and execution remain pending.
