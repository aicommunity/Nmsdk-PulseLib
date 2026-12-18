#pragma once
#include "StructuralTraining.h"
#include <memory>

namespace NMSDK::structural
{
enum class ModelKind { Learner, Trainer, Multiclass, Spike, PCA };
enum class Initial { Unit, Manual, Analytical, Existing };
enum class Phase { Ready, Training, Checking, Complete, Limit, Stopped };

struct TrainingRequest
{
    TrainingConfiguration config;
    Initial initial = Initial::Unit;
    std::vector<SpikePattern> examples;
    std::vector<int> lengths, synapses, selectedRows;
    // 0 = train normally, 2/3 = native second-pattern protocols.
    int additional = 0;
    bool train = true;
};

// Single tick of the native file protocol. A negative answer means no
// completed presentation. The last answer of an epoch precedes the EOF tick.
struct HistoricalFrame
{
    Sample sample;
    int epoch = 0, answer = -1;
    bool trained = false, training = false, active = false, primary = false;
    NeuronStructureSnapshot structure; // populated only at event boundaries
};

struct SessionView
{
    ModelKind kind = ModelKind::Learner;
    int excitatoryLinks = 0, inhibitoryLinks = 0;
    TrainingConfiguration config;
    PatternDataset dataset;
    std::vector<NeuronStructureSnapshot> structures;
    bool training = false;
    bool normalizationLimited = false;
};

// One caller owns a stopped RDK channel for a sequence of engine ticks. No model
// pointer crosses an event-loop boundary, including the pause/resume boundary.
std::vector<std::pair<std::string,std::string>> trainingSubjects(int channel);

class StructuralTrainingSession
{
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    StructuralTrainingSession(int channel, std::string path);
    ~StructuralTrainingSession();
    SessionView inspect() const;
    std::string save(bool wholeModel = false) const;
    void restore(const std::string& xml, double step = 0);
    void reset();
    void applyThreshold(double threshold, double outputThreshold);
    void begin(const TrainingRequest& request);
    void present(const SpikePattern& pattern, double threshold, double duration,
                 const std::string& stage, double outputThreshold = 0);
    void tick();
    void beginHistorical(int protocol, double limit);
    HistoricalFrame tickHistorical();
    void stop();
    Phase phase() const;
    double elapsed() const;
    unsigned long long modelTick() const;
    const ExperimentResult& result() const;
    const TrainingIterationRecord& current() const;
    const PatternResponse& response() const;
};
}
