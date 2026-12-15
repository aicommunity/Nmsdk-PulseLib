#include "../../../../Rdk/GUI/Qt/UComponentFormRegistry.h"
#include "PulseLibComponentControllerWidget.h"
#include "PulseLibNeuronLearnerComponentControllerWidget.h"
#include "PulseLibNeuronTrainerComponentControllerWidget.h"

#include "StructuralTraining/StructuralTrainingWorkspace.h"

void RegisterPulseLibComponentGuiForms()
{
    auto& registry = UComponentFormRegistry::instance();
    auto add = [&](const QString& name, const QString& id) {
        UComponentFormDescriptor descriptor;
        descriptor.formId = id;
        descriptor.title = QStringLiteral("PulseLib • ") + name;
        descriptor.singleInstance = true;
        descriptor.factory = [](RDK::UApplication* app) -> UVisualControllerWidget* {
            return new NMSDK::structural::ui::StructuralTrainingWorkspace(nullptr,app);
        };
        registry.registerFormFactory(name,descriptor);
    };
    add("NNeuronLearner","pulse.neuron.learner");
    add("NNeuronTrainer","pulse.neuron.trainer");
    add("NClassifier","pulse.classifier.multiclass");
    add("NSpikeClassifier","pulse.classifier.spike");
    add("NPCAClassifier","pulse.classifier.pca");
}
