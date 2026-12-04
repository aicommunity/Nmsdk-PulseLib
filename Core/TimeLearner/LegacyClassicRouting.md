# Legacy Classic stimulus routing at a structural boundary

`NNeuronTimeLearner::RelinkDendriteSynapsesToDataset` is called by the
existing legacy structure/synapse update path. The current distal membrane
receives the Dataset generator through its declared excitatory bank: `Ns`
synapses in count normalization, one synapse in resistance normalization.

Growing the cable retains intermediate membranes. Every former distal tip
must lose its obsolete Dataset input, including tips other than segment1.
The cleanup enumerates actual children of this dendrite, removes only an
obsolete excitatory Input whose sole source is this learner's generator,
and sets that detached stimulus to zero. It does not disconnect synapse
outputs, internal cable connections, unrelated input sources or other
listeners of the generator. Existing current-bank resistance and inhibition
setup follows the cleanup without changing storage recipes or lifecycle.

The root integration fixture `Test_PulseLib_LegacyGrowthRouting.cpp` uses
real legacy Calculate/growth from the initial structure, checks the complete
actual generator target set at each length/Ns change, and protects a separate
listener and a foreign silent input. It requires two tip moves of the same
dendrite and a following burst. Its old-library failure and corrected-library
acceptance are separate evidence; code preparation alone is not runtime
acceptance. See the root document
`Docs/StructTrain/TimeLearner/LegacyClassicGrowthRoutingAcceptance-20261204.ru.md`.

This changes erroneous legacy growth behavior for new execution. Historical
archived models remain unchanged and their results describe their actual
connections. Exact historical replay uses the original Git commit. The
common native model editor has its own owned-stimulus routing; this change
does not replace or reimplement that controller.
