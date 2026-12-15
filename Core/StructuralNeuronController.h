#pragma once

#include "NNeuronLearner.h"
#include "NNeuronTrainer.h"

namespace NMSDK
{
// A short-lived typed view. Do not retain child pointers across a rebuild.
// CalculateMode is a different enumeration in each of the two models.
class StructuralNeuronController
{
    RDK::UEPtr<RDK::UNet> node;
public:
    explicit StructuralNeuronController(RDK::UEPtr<RDK::UNet> value) : node(value) {}

    static bool supported(const std::string& name)
    {
        return name == "NNeuronTrainer" || name == "NNeuronLearner";
    }

    template<class F> bool visit(F action) const
    {
        if (!node) return false;
        if (auto* learner = dynamic_cast<NNeuronLearner*>(node.Get()))
            action(*learner);
        else if (auto* trainer = dynamic_cast<NNeuronTrainer*>(node.Get()))
            action(*trainer);
        else return false;
        return true;
    }

    bool training() const
    {
        bool active = false;
        visit([&](auto& n) { active = n.IsNeedToTrain.GetData(); });
        return active;
    }

    void mode(int trainerMode) const
    {
        if (auto* trainer = dynamic_cast<NNeuronTrainer*>(node.Get()))
            trainer->CalculateMode = trainerMode;
        if (auto* learner = dynamic_cast<NNeuronLearner*>(node.Get()))
            learner->CalculateMode = 0;
    }

    bool matches(const MDMatrix<double>& pattern) const
    {
        bool same = false;
        visit([&](auto& n) {
            const auto& existing = n.InputPattern.GetData();
            same = existing.GetRows() == pattern.GetRows() && existing.GetCols() == 1;
            for (int i = 0; same && i < pattern.GetRows(); ++i)
                same = existing(i, 0) == pattern(i, 0);
        });
        return same;
    }

    template<class Classifier>
    bool configure(Classifier& classifier, int row, int trainerMode, bool train) const
    {
        const int inputs = classifier.NumInputDendrite.GetData();
        MDMatrix<double> pattern;
        pattern.Resize(inputs, 1);
        for (int k = 0; k < inputs; ++k)
            pattern[k] = classifier.TrainingPatterns(row, k);
        if (!node || !supported(node->GetCompClassName())) return false;
        if (train)
        {
            visit([&](auto& n) {
                if (n.NumInputDendrite.GetData() != inputs) n.NumInputDendrite = inputs;
            });
            mode(trainerMode);
            if (auto* learner = dynamic_cast<NNeuronLearner*>(node.Get()))
            {
                learner->ExperimentMode = false;
                learner->UseAutoPreset = classifier.UseAutoPreset.GetData();
                learner->DendriteLength = std::vector<int>(inputs, 1);
                learner->NumSynapse = std::vector<int>(inputs, 1);
            }
        }
        // On replay use the saved graph, including normalized synapses. In
        // particular, writing true to Trainer.IsNeedToTrain deletes its children.
        if (!visit([&](auto& n) {
            n.TrainingLTZThreshold = classifier.TrainingLTZThreshold.GetData();
            n.FixedLTZThreshold = classifier.FixedLTZThreshold.GetData();
            if (train || n.IsNeedToTrain.GetData()) n.IsNeedToTrain = train;
            if (n.NumInputDendrite.GetData() != inputs) n.NumInputDendrite = inputs;
            if (classifier.SynapseResistanceStep.GetData() > 0)
                n.SynapseResistanceStep = classifier.SynapseResistanceStep.GetData();
            if (train) n.MaxDendriteLength = classifier.MaxDendriteLength.GetData();
            n.SpikesFrequency = classifier.SpikesFrequency.GetData();
            n.Delay = classifier.Delay.GetData();
            if (train || !matches(pattern)) n.InputPattern = pattern;
            n.LTZThreshold = train ? n.TrainingLTZThreshold.GetData() : n.FixedLTZThreshold.GetData();
        })) return false;
        return node->Reset();
    }
};
}

