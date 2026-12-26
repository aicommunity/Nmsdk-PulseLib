#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NMSDK::structural
{
using Values = std::vector<double>;
enum class Split { Train, Calibration, Test };
enum class Role { Target, Distractor };
enum class Rule { Native, First, MostSpikes, Potential };
enum class Criterion { Balanced, FewestErrors, LimitFalsePositives };

struct SpikePattern
{
    std::string id, label;
    Role role = Role::Target;
    Split split = Split::Train;
    Values seconds; // Last input is the calibration pulse, never a feature.
    Values features;
};

struct FeatureEncodingProfile
{
    Values minimum, maximum, first, last;
    double calibration = .03;
    bool clamp = false;
    void fit(const std::vector<SpikePattern>& rows);
    Values encode(const Values& input) const;
};

struct PatternDataset
{
    std::vector<SpikePattern> rows;
    FeatureEncodingProfile profile;
    void validate(bool checkLeakage = true) const;
    void stratify(double calibrationShare, double testShare, std::uint32_t seed);
    SpikePattern average(const std::vector<int>& indices, const std::string& id) const;
    SpikePattern jitter(int index, double radius, std::uint32_t seed, const std::string& id) const;
};

struct TrainingConfiguration
{
    double step = .0005, delay = .1, frequency = 1.5, limit = 100;
    double trainingThreshold = 100, threshold = .0115, outputThreshold = .0115;
    double pulseLength = .001, amplitude = 1;
    double resistance = 86e6, addedResistance = 86e6, weight = 1;
    double membraneResistance = 1e7, capacitance = 1e-9;
    double tolerance = 1e-6;
    int maxLength = 100, normalization = 0, maxSynapses = 0;
    bool preset = false, lateral = true, learner = true;
    int compatibility = 0; // NNeuronLearner::Compatibility, scoped to a single neuron.
    // Unspecified values leave preconfigured learners untouched, including
    // sessions started by legacy clients and models loaded from older reports.
    std::optional<bool> refinedSynapseLock, discreteStart;
};

struct NeuronStructureSnapshot
{
    std::vector<int> lengths, synapses;
    Values target;
    // Each dendrite contains all membrane (R,C) pairs and input synapse (R,w) pairs.
    std::vector<Values> membrane, transmission;
    bool sameGraph(const NeuronStructureSnapshot& other) const;
};

struct Sample
{
    double time = 0, sum = 0, output = 0;
    Values sources, dendrites, somas, classes, potentials, prototypes;
    // Per prototype: LTZ, sum, then soma/dendrite/input triples.
    Values details;
};

struct TrainingIterationRecord
{
    double time = 0;
    NeuronStructureSnapshot structure;
    Values peaks, times;
    std::vector<Sample> trace;
    bool effective = false, probe = false, rollback = false;
    double maxTimeError() const;
    double maxAmplitudeError() const;
};

struct SpikeTrain
{
    std::vector<double> rises;
    double peak = 0;
    bool high = false;
    void observe(double time, double signal, double potential);
};

struct PatternResponse
{
    SpikePattern pattern;
    std::string stage;
    double threshold = 0, seconds = 0, outputThreshold = 0;
    std::vector<SpikeTrain> outputs, prototypes;
    std::vector<Sample> trace;
    std::vector<int> decision(Rule rule = Rule::Native) const;
};

struct ThresholdScore
{
    double threshold = 0;
    int tp = 0, tn = 0, fp = 0, fn = 0;
    double balanced() const;
};

struct ExperimentResult
{
    std::string id, backend, pattern;
    TrainingConfiguration config;
    std::vector<TrainingIterationRecord> history;
    std::vector<PatternResponse> responses;
    std::vector<std::string> labels, prototypeIds;
    std::vector<int> counts;
    NeuronStructureSnapshot initial, finalStructure;
    int effective = 0;
    double seconds = 0;
    bool complete = false;
    void classifySteps();
};

std::vector<ThresholdScore> sweep(const std::vector<PatternResponse>& calibration,
                                  const std::string& target);
ThresholdScore choose(const std::vector<ThresholdScore>& scores, Criterion criterion, double maxFpr);
}
