#include "StructuralTrainingSession.h"
#include "StructuralNeuronController.h"
#include "NClassifier.h"
#include "NSpikeClassifier.h"
#include "NPCAClassifier.h"
#include "NPulseMembrane.h"
#include "NPulseChannel.h"
#include "../../../Rdk/Deploy/Include/rdk_init.h"
#include "../../../Rdk/Deploy/Include/rdk_cpp_init.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace NMSDK::structural
{
using namespace RDK;
namespace
{
void check(bool good, std::string message)
{
    if (!good) throw std::runtime_error(std::move(message));
}
void activateSubtree(UContainer* node)
{
    if (!node) return;
    node->Activity = true;
    node->InvalidateActiveComponentsCache();
    for (int i=0; i<node->GetNumComponents(); ++i)
    {
        auto child = node->GetComponentByIndex(i);
        if (child) activateSubtree(child.Get());
    }
}
void ensureSubjectActive(UContainer* subject)
{
    if (!subject || subject->GetActivity()) return;
    for (auto* anc = subject->GetOwner().Get(); anc; anc = anc->GetOwner().Get())
    {
        if (!anc->GetActivity()) anc->Activity = true;
        anc->InvalidateActiveComponentsCache();
    }
    activateSubtree(subject);
}
void initialize(UContainer* node)
{
    if (!node->GetActivity()) return;
    if (!node->IsInit()) node->Init();
    check(node->IsInit(),"Initialization failed: "+node->GetName());
    for (int i=0; i<node->GetNumComponents(); ++i)
    {
        auto child = node->GetComponentByIndex(i);
        if (child) initialize(child.Get());
    }
}

using Net = UEPtr<UNet>;
template<class T> UEPtr<T> need(Net parent, const std::string& path)
{
    auto component = parent->GetComponentL<T>(path, true);
    check(bool(component), "Missing component: " + path);
    return component;
}

template<class T> double value(T& property)
{
    return property.GetRows() && property.GetCols() ? property(0,0) : 0.;
}
MDMatrix<double> column(const Values& input)
{
    MDMatrix<double> m;
    m.Resize(int(input.size()),1);
    for (int i = 0; i < int(input.size()); ++i) m(i,0) = input[i];
    return m;
}
template<class Property, class T> void update(Property& field, const T& v)
{
    if (field.GetData() != v) field = v;
}

struct Network
{
    Net subject;
    NClassifier* multi;
    NSpikeClassifier* spike;
    ModelKind kind;
    int inputs = 0;
    std::vector<Net> nodes;
    std::vector<int> counts;
    std::vector<UEPtr<NLTZone>> outputs;
    explicit Network(Net component) : subject(component)
    {
        const bool pca = dynamic_cast<NPCAClassifier*>(subject.Get()) != nullptr;
        if (pca) subject = need<UNet>(subject, "SpikeClassifier");
        multi = dynamic_cast<NClassifier*>(subject.Get());
        spike = dynamic_cast<NSpikeClassifier*>(subject.Get());
        if (multi) kind = ModelKind::Multiclass;
        else if (spike) kind = pca ? ModelKind::PCA : ModelKind::Spike;
        else if (dynamic_cast<NNeuronLearner*>(subject.Get())) kind = ModelKind::Learner;
        else if (dynamic_cast<NNeuronTrainer*>(subject.Get())) kind = ModelKind::Trainer;
        else throw std::runtime_error("Unsupported component");
    }
    template<class F> void visit(F f) const
    {
        if (multi) f(*multi);
        else if (spike) f(*spike);
        else StructuralNeuronController(subject).visit(f);
    }
    void bind()
    {
        visit([&](auto& n){ inputs = n.NumInputDendrite.GetData(); });
        const int classes = multi ? multi->NumClasses.GetData() : spike ? spike->NumNeurons.GetData() : 1;
        for (int i = 0; i < classes; ++i)
        {
            const int count = multi ? multi->GroupSize(i) : 1;
            counts.push_back(count);
            check(count > 0, "Empty class");
            for (int j = 0; j < count; ++j)
            {
                auto name = std::string("NeuronTrainer")+std::to_string(i+1);
                if (multi) name += "_"+std::to_string(j+1);
                nodes.push_back((multi || spike) ? need<UNet>(subject,name) : subject);
            }
            outputs.push_back(multi ? need<NLTZone>(subject,"OrNeuron"+std::to_string(i+1)+".LTZone")
                                    : need<NLTZone>(nodes.back(),"Neuron.LTZone"));
        }
        check(!nodes.empty(), "Empty network");
    }
    bool training() const
    {
        bool flag = false;
        visit([&](auto& n){ flag = n.IsNeedToTrain.GetData(); });
        return flag;
    }
    void threshold(double v, double output)
    {
        visit([&](auto& n){ update(n.FixedLTZThreshold,v); update(n.LTZThreshold,v); });
        for (auto& node : nodes)
        {
            StructuralNeuronController(node).visit([&](auto& n) {
                update(n.FixedLTZThreshold,v);
                update(n.LTZThreshold,v);
            });
            update(need<NLTZone>(node,"Neuron.LTZone")->Threshold,v);
        }
        if (multi) for (auto& zone : outputs) update(zone->Threshold,output);
    }
};

NeuronStructureSnapshot graph(Net node, const TrainingConfiguration* write = nullptr)
{
    auto neuron = need<NPulseNeuron>(node, "Neuron");
    NeuronStructureSnapshot snap;
    const int count = neuron->NumSomaMembraneParts.GetData();
    if (auto* l = dynamic_cast<NNeuronLearner*>(node.Get()))
        snap.target = l->InitialSomaPotential.GetData();
    if (auto* t = dynamic_cast<NNeuronTrainer*>(node.Get()))
        snap.target = t->TrainingTargets();
    snap.target.resize(count,0);
    for (int i = 0; i < count; ++i)
    {
        auto& lengths = neuron->NumDendriteMembranePartsVec.GetData();
        const int length = neuron->StructureBuildMode == 2 && i < int(lengths.size()) ?
            lengths[i] : neuron->NumDendriteMembraneParts.GetData();
        snap.lengths.push_back(length);
        snap.membrane.emplace_back();
        snap.transmission.emplace_back();
        snap.synapses.push_back(0);
        for (int j = 1; j <= length; ++j)
        {
            const auto part = "Neuron.Dendrite"+std::to_string(i+1)+"_"+std::to_string(j);
            auto segment = need<NPulseMembrane>(node,part);
            auto channel = need<NPulseChannel>(node,part+".ExcChannel");
            if (write && !write->preset)
            {
                update(channel->Resistance, write->membraneResistance);
                update(channel->Capacity, write->capacitance);
            }
            snap.membrane.back().push_back(channel->Resistance.GetData());
            snap.membrane.back().push_back(channel->Capacity.GetData());
            if (j != length) continue;
            const int synapses = segment->NumExcitatorySynapses.GetData();
            snap.synapses.back() = synapses;
            for (int k = 1; k <= synapses; ++k)
            {
                auto syn = need<NPulseSynapseCommon>(node,part+".ExcSynapse"+std::to_string(k));
                if (write)
                {
                    if (!write->preset)
                        update(syn->Resistance, k == 1 ? write->resistance : write->addedResistance);
                    update(syn->Weight,write->weight);
                }
                snap.transmission.back().push_back(syn->Resistance.GetData());
                snap.transmission.back().push_back(syn->Weight.GetData());
            }
        }
    }
    return snap;
}

void pulse(Net node, int inputs, const TrainingConfiguration& config)
{
    for (int i = 1; i <= inputs; ++i)
    {
        auto source = need<NPulseGeneratorTransit>(node,"Source"+std::to_string(i));
        update(source->PulseLength,config.pulseLength);
        update(source->Amplitude,config.amplitude);
    }
}

template<class T> void common(T& n, int inputs, const TrainingConfiguration& config)
{
    update(n.NumInputDendrite,inputs);
    update(n.Delay,config.delay);
    update(n.SpikesFrequency,config.frequency);
    update(n.MaxDendriteLength,config.maxLength);
    update(n.TrainingLTZThreshold,config.trainingThreshold);
    update(n.FixedLTZThreshold,config.threshold);
}

template<class T> void setupClassifier(T& n, const TrainingRequest& request, ExperimentResult& result)
{
    const auto& config = request.config;
    const auto& rows = request.examples;
    const int inputs = int(rows.front().seconds.size());
    std::vector<int> order;
    for (auto& row : rows)
    {
        check(!row.label.empty(), "Missing class: "+row.id);
        if (std::find(result.labels.begin(), result.labels.end(), row.label) == result.labels.end())
            result.labels.push_back(row.label);
    }
    for (auto& label : result.labels)
    {
        int count = 0;
        for (int i = 0; i < int(rows.size()); ++i)
            if (rows[i].label == label)
            {
                result.prototypeIds.push_back(rows[i].id);
                order.push_back(i);
                ++count;
            }
        result.counts.push_back(count);
    }
    const int classes = int(result.labels.size());
    MDMatrix<double> table;
    table.Resize(int(rows.size()),inputs);
    for (int i = 0; i < int(rows.size()); ++i)
        for (int j = 0; j < inputs; ++j)
            table(i,j) = rows[order[i]].seconds[j];
    const bool partial = !request.selectedRows.empty();
    if (!partial)
    {
        // Explicit new experiment. Reset even if RDK suppresses an equal true write.
        n.SetNeedToTrain(true);
        n.IsNeedToTrain.SetDataDirect(true);
    }
    common(n,inputs,config);
    update(n.NeuronTrainerClassName,std::string(config.learner ? "NNeuronLearner" : "NNeuronTrainer"));
    update(n.UseAutoPreset,config.preset && config.learner);
    update(n.SynapseResistanceStep,config.addedResistance);
    update(n.UseLateralInhibition,config.lateral);
    update(n.DataFromFile,false);
    update(n.UseTransitSignal,false);
    if constexpr (std::is_same_v<T,NClassifier>)
    {
        update(n.CalculateMode,6);
        update(n.NumClasses,classes);
        update(n.TrainingSetSizes,result.counts);
    }
    else
    {
        check(!partial && classes == int(rows.size()), "NSpikeClassifier: one prototype per class");
        update(n.NumNeurons,classes);
    }
    n.InputPattern = column(rows.front().seconds);
    n.TrainingPatterns = table;
    if constexpr (std::is_same_v<T,NClassifier>)
    {
        if (partial)
        {
            check(n.TrainRows(request.selectedRows),"Other prototypes changed or are untrained");
            return;
        }
    }
    check(n.Reset(),"Classifier build failed");
}

void setupNeuron(Net node, const TrainingRequest& request)
{
    const auto& config = request.config;
    const int inputs = int(request.examples.front().seconds.size());
    auto* learner = dynamic_cast<NNeuronLearner*>(node.Get());
    auto* trainer = dynamic_cast<NNeuronTrainer*>(node.Get());
    const bool existing = request.initial == Initial::Existing;
    check(learner || (trainer && !request.additional && (request.initial == Initial::Unit || existing)),
          "Unsupported Trainer initialization");
    check(!trainer || request.train || existing,"Trainer needs a trained structure");
    if (existing)
    {
        StructuralNeuronController(node).visit([&](auto& n) {
            check(n.NumInputDendrite.GetData()==inputs, "Existing input count differs");
            check(!trainer || !request.train || n.IsNeedToTrain.GetData(),
                  "Trainer cannot resume an already trained structure");
        });
    }
    if (learner)
    {
        update(learner->ExperimentMode,false);
        check(config.compatibility>=0 && config.compatibility<=2,"Invalid HistoricalCompatibility");
        update(learner->HistoricalCompatibility,config.compatibility);
        if(config.refinedSynapseLock)update(learner->RefinedSynapseLock,*config.refinedSynapseLock);
        if(config.discreteStart)update(learner->UseDiscreteStart,*config.discreteStart);
        if (!existing)
        {
            learner->ClearTrainingStructure();
        }
        update(learner->CalculateMode,0);
        common(*learner,inputs,config);
        if (!existing)
        {
            learner->UseAutoPreset = config.preset;
            learner->DendriteLength.SetDataDirect(request.initial == Initial::Manual ?
                request.lengths : std::vector<int>(inputs,1));
            learner->NumSynapse.SetDataDirect(request.initial == Initial::Manual ?
                request.synapses : std::vector<int>(inputs,1));
            learner->InitialSomaPotential.SetDataDirect(Values(inputs,0));
        }
    }
    if (trainer)
    {
        update(trainer->CalculateMode,6);
        if (!existing) trainer->SetNeedToTrain(true);
        common(*trainer,inputs,config);
        update(trainer->AmplitudeNormalizationMode,config.normalization);
        update(trainer->AmplitudeNormalizationTolerance,config.tolerance);
        update(trainer->MaxNormalizationSynapses,config.maxSynapses);
    }
    StructuralNeuronController(node).visit([&](auto& n) {
        update(n.SynapseResistanceStep,config.addedResistance);
        n.InputPattern = column(request.examples.front().seconds);
        update(n.IsNeedToTrain, request.train);
        update(n.LTZThreshold, request.train ? config.trainingThreshold : config.threshold);
    });
    if (learner && request.additional)
    {
        learner->AdditionalInputPattern = column(request.examples.at(1).seconds);
        learner->StartAdditionalPresentation(request.additional);
    }
    if (learner && !existing)
        check(learner->ForceRebuildStructure(),"Learner rebuild failed");
    else check(node->Reset(),"Neuron reset failed");
}
}

std::vector<std::pair<std::string,std::string>> trainingSubjects(int channel)
{
    std::vector<std::pair<std::string,std::string>> found;
    auto model=RDK::GetModelLock<UNet>(channel);
    if(!model)return found;
    auto visit=[&](auto& self,UContainer* node,const std::string& prefix)->void {
        for(int i=0;i<node->GetNumComponents();++i){
            auto child=node->GetComponentByIndex(i);
            if(!child)continue;
            const auto path=prefix+child->GetName();
            const auto name=child->GetCompClassName();
            if(name=="NClassifier" || name=="NSpikeClassifier" || name=="NPCAClassifier" ||
               name=="NNeuronLearner" || name=="NNeuronTrainer")found.emplace_back(path,name);
            else self(self,child.Get(),path+".");
        }
    };
    visit(visit,model.Get(),"");
    return found;
}

struct StructuralTrainingSession::Impl
{
    int channel;
    std::string path;
    Phase state = Phase::Ready;
    double now = 0, limit = 0;
    ExperimentResult result;
    TrainingIterationRecord current;
    PatternResponse response;
    std::vector<NeuronStructureSnapshot> frozen;
    std::vector<unsigned long long> previous;
    MDMatrix<double> priorPattern;
    double priorThreshold=0, priorOutput=0;
    void finishPresentation(Network& net)
    {
        net.visit([&](auto& n){ n.InputPattern = priorPattern; });
        net.threshold(priorThreshold,priorOutput);
    }
    bool writeGraph = false;
    bool adjustNext = false;
    bool additional = false;
    int historical = 0;
    unsigned long long historyCounter = 0;
    template<class F> void access(F f) const
    {
        auto model = RDK::GetModelLock<UNet>(channel);
        check(bool(model),"Missing channel");
        auto node = model->GetComponentL<UNet>(path,true);
        check(bool(node),"Missing component: "+path);
        Network net(node);
        f(net,*model.Get());
    }
    void restart()
    {
        check(MEnv_Reset(channel,nullptr)==RDK_SUCCESS,"Model reset failed");
        now = 0;
    }
};

StructuralTrainingSession::StructuralTrainingSession(int channel, std::string path)
    : p(new Impl)
{
    p->channel = channel;
    p->path = std::move(path);
}

StructuralTrainingSession::~StructuralTrainingSession() = default;
Phase StructuralTrainingSession::phase() const { return p->state; }
unsigned long long StructuralTrainingSession::modelTick() const { return MModel_GetTime(p->channel); }
double StructuralTrainingSession::elapsed() const { return p->now; }
const ExperimentResult& StructuralTrainingSession::result() const { return p->result; }
const TrainingIterationRecord& StructuralTrainingSession::current() const { return p->current; }
const PatternResponse& StructuralTrainingSession::response() const { return p->response; }

std::string StructuralTrainingSession::save(bool wholeModel) const
{
    auto xml = MModel_SaveComponent(p->channel,wholeModel ? "" : p->path.c_str(),ptPubParameter | ptPubSysParameter);
    check(xml && *xml,"Snapshot failed");
    return xml;
}
void StructuralTrainingSession::restore(const std::string& xml,double step)
{
    p->state = Phase::Ready;
    if(step!=0)
    {
        check(step>=1e-6 && step<=1,"Invalid snapshot step");
        p->access([&](Network&,UNet& model){
            const auto rate=static_cast<unsigned>(std::round(1./step));
            if(model.GetTimeStep()!=rate) check(model.SetGlobalTimeStep(rate),"Step restore failed");
        });
    }
    check(!xml.empty() && MModel_LoadComponent(p->channel,p->path.c_str(),xml.c_str()) == RDK_SUCCESS,
          "Snapshot restore failed");
    p->access([](Network& net,UNet&){initialize(net.subject.Get());});
    reset();
}
void StructuralTrainingSession::stop()
{
    if (p->historical){
        p->access([](Network& net,UNet&){
            if(auto n=dynamic_cast<NNeuronLearner*>(net.subject.Get()))n->ExperimentMode=false;
        });
        p->historical=0;
    }
    else if (p->state == Phase::Checking)
        p->access([&](Network& net,UNet&){ net.bind(); p->finishPresentation(net); });
    p->state = Phase::Stopped;
}
void StructuralTrainingSession::reset()
{
    if(p->historical)stop();
    p->restart();
    p->state = Phase::Ready;
    p->current = {};
}
SessionView StructuralTrainingSession::inspect() const
{
    SessionView view;
    auto& config = view.config;
    p->access([&](Network& net, UNet& model) {
        view.kind = net.kind;
        view.training = net.training();
        config.step = 1./model.GetTimeStep();
        auto read = [&](auto& n) {
            config.frequency = n.SpikesFrequency.GetData();
            config.delay = n.Delay.GetData();
            config.maxLength = n.MaxDendriteLength.GetData();
            config.trainingThreshold = n.TrainingLTZThreshold.GetData();
            config.threshold = n.FixedLTZThreshold.GetData();
        };
        net.visit(read);
        net.bind();
        config.learner = dynamic_cast<NNeuronLearner*>(net.nodes.front().Get()) != nullptr;
        if (net.multi)
        {
            config.outputThreshold = net.outputs.front()->Threshold.GetData();
            for (int i=0;i<int(net.counts.size());++i)
            {
                auto soma = need<UNet>(net.subject,"OrNeuron"+std::to_string(i+1)+".Soma1");
                auto connected=[&](const std::string& name){
                    return int(need<UNet>(soma,name)->GetNumActiveInputs("Input"));
                };
                for(int j=1;j<=net.counts[i];++j)
                    view.excitatoryLinks+=connected("ExcSynapse"+std::to_string(j));
                for(int j=1;j<int(net.counts.size());++j)
                    view.inhibitoryLinks+=connected("InhSynapse"+std::to_string(j));
            }
        }
        if (net.spike || net.multi)
            config.lateral = net.multi ? net.multi->UseLateralInhibition.GetData() : net.spike->UseLateralInhibition.GetData();
        auto gen = need<NPulseGeneratorTransit>(net.subject,"Source1");
        config.pulseLength = gen->PulseLength.GetData();
        config.amplitude = gen->Amplitude.GetData();
        int index = 0;
        for (int i = 0; i < int(net.counts.size()); ++i)
        {
            for (int j = 0; j < net.counts[i]; ++j,++index)
            {
                auto node = net.nodes[index];
                auto snap = graph(node);
                if (index == 0 && !snap.transmission.empty() && !snap.transmission[0].empty())
                {
                    config.resistance = snap.transmission[0][0];
                    config.weight = snap.transmission[0][1];
                    config.membraneResistance = snap.membrane[0][0];
                    config.capacitance = snap.membrane[0][1];
                }
                view.structures.push_back(std::move(snap));
                SpikePattern row;
                row.id = std::to_string(index+1);
                row.label = std::to_string(i+1);
                StructuralNeuronController(node).visit([&](auto& n) {
                    for (int k = 0; k < n.InputPattern.GetRows(); ++k)
                        row.seconds.push_back(n.InputPattern(k,0));
                    config.addedResistance = n.SynapseResistanceStep.GetData();
                });
                if (auto* l = dynamic_cast<NNeuronLearner*>(node.Get()))
                {
                    config.preset = l->UseAutoPreset.GetData();
                    config.compatibility = l->HistoricalCompatibility.GetData();
                    if(net.kind==ModelKind::Learner){
                        config.refinedSynapseLock=l->RefinedSynapseLock.GetData();
                        config.discreteStart=l->UseDiscreteStart.GetData();
                    }
                }
                if (auto* t = dynamic_cast<NNeuronTrainer*>(node.Get()))
                {
                    config.normalization = t->AmplitudeNormalizationMode.GetData();
                    config.tolerance = t->AmplitudeNormalizationTolerance.GetData();
                    config.maxSynapses = t->MaxNormalizationSynapses.GetData();
                    view.normalizationLimited |= t->NormalizationLimited.GetData();
                }
                view.dataset.rows.push_back(std::move(row));
            }
        }
    });
    return view;
}
void StructuralTrainingSession::applyThreshold(double threshold, double output)
{
    check(std::isfinite(threshold) && threshold>0 && std::isfinite(output) && output>0,"Invalid threshold");
    p->access([&](Network& net, UNet&) {
        check(!net.training(),"Training not finished");
        net.bind();
        net.threshold(threshold,output);
    });
}

void StructuralTrainingSession::begin(const TrainingRequest& request)
{
    const auto& rows = request.examples;
    check(!rows.empty(),"Empty training set");
    PatternDataset{rows}.validate();
    const int inputs = int(rows[0].seconds.size());
    // A one-input archive can be inspected and presented, but has no
    // independent timing reference for structural training.
    check(inputs>=2,"Training needs an informative input and a reference");
    auto config = request.config;
    if (request.initial != Initial::Existing) config.preset = request.initial == Initial::Analytical;
    check(config.step >= 1e-6 && config.step <= 1 && config.limit > 0 && config.delay >= 0 &&
          config.frequency > 0 && config.frequency*config.step < 1 && config.trainingThreshold > 0 &&
          config.threshold > 0 && config.outputThreshold > 0 && config.pulseLength > 0 &&
          config.amplitude > 0 && config.maxLength > 0 && config.resistance > 0 &&
          config.addedResistance > 0 && config.capacitance > 0 && config.membraneResistance > 0 &&
          config.weight > 0, "Invalid physical or timing parameters");
    for (auto& row : rows)
    {
        check(row.split == Split::Train && row.role == Role::Target,"Excluded training row: "+row.id);
        check(*std::max_element(row.seconds.begin(),row.seconds.end())+config.delay+config.pulseLength <
              1./config.frequency, "Spike falls outside presentation: "+row.id);
    }
    if (request.initial == Initial::Manual)
    {
        check(int(request.lengths.size()) == inputs && int(request.synapses.size()) == inputs,
              "Enter a length and synapse count for every input");
        for (int i = 0; i < inputs; ++i)
            check(request.lengths[i] > 0 && request.lengths[i] <= config.maxLength &&
                  request.synapses[i] > 0, "Invalid structure");
    }
    if (request.additional)
        check((request.additional == 2 || request.additional == 3) && rows.size() == 2 &&
              request.train && request.initial == Initial::Existing,"Two trained/target patterns required");
    p->state = Phase::Ready;
    p->current = {};
    p->response = {};
    p->result = {};
    p->previous.clear();
    p->additional = request.additional != 0;
    p->limit = config.limit;
    p->result.pattern = rows[0].id;
    const auto rate = static_cast<unsigned>(std::round(1./config.step));
    config.step = 1./rate;
    p->result.config = config;
    p->writeGraph = request.initial != Initial::Existing && request.selectedRows.empty();
    p->adjustNext = false;
    p->access([&](Network& net, UNet& model) {
        check(net.kind != ModelKind::PCA,"Use the PCA replay protocol");
        check(request.initial != Initial::Existing || !request.additional || !net.training(),
              "Train the first pattern before continuing");
        if (rate != model.GetTimeStep())
            check(model.SetGlobalTimeStep(rate),"Step change failed");
        p->result.backend = net.subject->GetCompClassName();
        auto job = request;
        job.config = config;
        if (net.multi || net.spike)
        {
            check(request.train,"Use recognition on a trained classifier");
            if (net.multi) setupClassifier(*net.multi,job,p->result);
            else setupClassifier(*net.spike,job,p->result);
        }
        else
        {
            check(request.additional || rows.size() == 1,"One pattern per independent run");
            setupNeuron(net.subject,job);
            if(auto* learner=dynamic_cast<NNeuronLearner*>(net.subject.Get())){
                p->result.config.refinedSynapseLock=learner->RefinedSynapseLock.GetData();
                p->result.config.discreteStart=learner->UseDiscreteStart.GetData();
            }
            p->result.labels.push_back(rows[0].label);
            p->result.prototypeIds.push_back(rows[0].id);
            p->result.counts.push_back(1);
        }
        ensureSubjectActive(net.subject.Get());
        initialize(net.subject.Get());
    });
    p->restart();
    p->access([&](Network& net, UNet&) {
        net.bind();
        pulse(net.subject,net.inputs,config);
        for (int k = 0; k < int(net.nodes.size()); ++k)
        {
            auto node = net.nodes[k];
            const bool selected = request.selectedRows.empty() ||
                std::find(request.selectedRows.begin(),request.selectedRows.end(),k) != request.selectedRows.end();
            if (selected)
            {
                pulse(node,net.inputs,config);
                StructuralNeuronController(node).visit([&](auto& n){
                    update(n.SynapseResistanceStep,config.addedResistance);
                });
                if (auto* trainer = dynamic_cast<NNeuronTrainer*>(node.Get()))
                {
                    update(trainer->AmplitudeNormalizationMode,config.normalization);
                    update(trainer->AmplitudeNormalizationTolerance,config.tolerance);
                    update(trainer->MaxNormalizationSynapses,config.maxSynapses);
                }
                if (auto* l = dynamic_cast<NNeuronLearner*>(node.Get()))
                    check(!config.preset || l->HasAnalyticalSeed(),"Analytical preset unavailable");
            }
            StructuralNeuronController(node).visit([&](auto& n){
                p->previous.push_back(n.CompletedPresentations());
            });
            auto snap = graph(node,selected && request.initial != Initial::Existing ? &config : nullptr);
            check(int(snap.lengths.size()) == net.inputs,"Dendrite count differs from input count");
            if (!k) p->result.initial = std::move(snap);
        }
        if (net.multi)
            for (auto& out : net.outputs) update(out->Threshold,config.outputThreshold);
    });
    p->state = request.train ? Phase::Training : Phase::Complete;
    if (!request.train)
    {
        p->result.complete = true;
        p->result.finalStructure = p->result.initial;
    }
}

void StructuralTrainingSession::present(const SpikePattern& pattern, double threshold,
                                       double duration, const std::string& stage, double outputThreshold)
{
    check(p->state != Phase::Training && p->state != Phase::Checking,"Session busy");
    check(threshold>0 && std::isfinite(threshold),"Invalid threshold");
    PatternDataset{{pattern}}.validate(false);
    check(duration > 0 && std::isfinite(duration),"Invalid presentation duration");
    p->frozen.clear();
    p->current = {};
    p->access([&](Network& net, UNet&) {
        check(!net.training(),"Cannot test an unfinished network");
        ensureSubjectActive(net.subject.Get());
        initialize(net.subject.Get());
        net.bind();
        check(int(pattern.seconds.size())==net.inputs,"Pattern width differs from model");
        for (auto& node : net.nodes) p->frozen.push_back(graph(node));
        net.visit([&](auto& n){
            p->priorPattern=n.InputPattern.GetData();
            p->priorThreshold=n.FixedLTZThreshold.GetData();
        });
        p->priorOutput=net.multi ? net.outputs.front()->Threshold.GetData() : 0;
        net.threshold(threshold,outputThreshold>0 ? outputThreshold : p->priorOutput);
        net.visit([&](auto& n){ n.InputPattern = column(pattern.seconds); });
        p->response = {};
        p->response.pattern = pattern;
        p->response.stage = stage;
        p->response.threshold = threshold;
        p->response.outputThreshold = outputThreshold>0 ? outputThreshold : p->priorOutput;
        p->response.outputs.resize(net.outputs.size());
        p->response.prototypes.resize(net.nodes.size());
    });
    p->state = Phase::Checking;
    p->restart();
    p->access([&](Network& net,UNet&){
        net.visit([&](auto& n){
            if (net.kind==ModelKind::PCA) return;
            for(int i=0;i<int(pattern.seconds.size());++i)
            {
                auto source=need<NPulseGeneratorTransit>(net.subject,"Source"+std::to_string(i+1));
                double expected=pattern.seconds[i];
                if(auto* learner=dynamic_cast<NNeuronLearner*>(net.subject.Get()))
                    expected=learner->EffectiveDelay(expected);
                check(std::abs(source->Delay.GetData()-n.Delay.GetData()-expected)<1e-10,
                    "Generator did not receive pattern "+pattern.id+", input "+std::to_string(i+1));
            }
        });
    });
    p->limit = duration;
}

void StructuralTrainingSession::beginHistorical(int protocol, double limit)
{
    check((protocol==1 || protocol==2 || protocol==4 || protocol==5) && limit>0,"Invalid file protocol");
    check(modelTick()==0,"Open a fresh working copy before replay");
    p->access([&](Network& net, UNet&){
        auto n=dynamic_cast<NNeuronLearner*>(net.subject.Get());
        check(n && n->ExperimentMode.GetData() && n->ExperimentNum.GetData()==protocol,
              "Loaded model and native protocol differ");
        check(n->FileExperimentEpoch()==1 && n->IsNeedToTrain.GetData()==(protocol!=1),
              "Invalid initial training state");
        p->historyCounter=n->CompletedPresentations();
        p->state=protocol!=1?Phase::Training:Phase::Checking;
    });
    // Do not call begin(): it configures a managed presentation and would
    // replace both the initial neuron and the native input-file sequence.
    p->historical=protocol;p->now=0;p->limit=limit;
}

HistoricalFrame StructuralTrainingSession::tickHistorical()
{
    check(p->historical && (p->state==Phase::Training || p->state==Phase::Checking),"Inactive file protocol");
    HistoricalFrame event;
    auto& frame=event.sample;
    frame.time=MModel_GetDoubleTime(p->channel);
    check(MEnv_Calculate(p->channel,nullptr)==RDK_SUCCESS,"Calculation failed");
    p->now=MModel_GetDoubleTime(p->channel);
    check(p->now>frame.time,"Model clock stopped");
    p->access([&](Network& net, UNet&){
        auto n=dynamic_cast<NNeuronLearner*>(net.subject.Get());
        check(n && n->NumInputDendrite.GetData()==5,"Unexpected historical neuron");
        event.epoch=n->FileExperimentEpoch();
        event.primary=n->PrimaryPending();
        event.active=n->ExperimentMode.GetData();
        event.training=n->IsNeedToTrain.GetData();
        event.trained=n->CompletedPresentations()!=p->historyCounter;
        p->historyCounter=n->CompletedPresentations();
        if(!event.training)event.answer=n->FileExperimentAnswer();
        frame.sum=value(n->SomaNeuronAmplitude);
        frame.output=value(n->Output);
        for(int j=1;j<=5;++j){
            frame.somas.push_back(n->SomaNeuronAmplitude(j,0));
            frame.dendrites.push_back(n->DendriteNeuronAmplitude(j,0));
            frame.sources.push_back(value(need<NPulseGeneratorTransit>(net.subject,"Source"+std::to_string(j))->Output));
        }
        if(event.answer>=0 || event.trained){
            event.structure.lengths=n->DendriteLength.GetData();
            event.structure.synapses=n->NumSynapse.GetData();
        }
        p->state=!event.active ? Phase::Complete : p->now>=p->limit ? Phase::Limit :
                 event.training ? Phase::Training : Phase::Checking;
    });
    return event;
}

void StructuralTrainingSession::tick()
{
    const bool training = p->state == Phase::Training;
    if (!training && p->state != Phase::Checking) return;
    const double t = MModel_GetDoubleTime(p->channel);
    check(MEnv_Calculate(p->channel,nullptr)==RDK_SUCCESS,"Calculation failed");
    p->now = MModel_GetDoubleTime(p->channel);
    check(p->now>t,"Model clock stopped");
    p->access([&](Network& net, UNet&) {
        net.bind();
        const int count = int(net.nodes.size());
        Sample frame;
        frame.time = t;
        bool endIteration = false;
        for (int i = 0; i < count; ++i)
        {
            auto node = net.nodes[i];
            StructuralNeuronController(node).visit([&](auto& n) {
                if (training)
                {
                    check(i < int(p->previous.size()),"Model changed during training");
                    endIteration |= n.CompletedPresentations() != p->previous[i];
                    p->previous[i] = n.CompletedPresentations();
                }
                const double output = value(n.Output);
                const double sum = value(n.SomaNeuronAmplitude);
                frame.prototypes.push_back(output);
                // LTZ can average and filter the somatic sum before thresholding.
                const double potential = net.multi ? need<NLTZone>(node,"Neuron.LTZone")->Potential.GetData()
                                                   : net.outputs.at(i)->Potential.GetData();
                if (!training) p->response.prototypes.at(i).observe(t,output,potential);
                if (!net.multi) frame.potentials.push_back(potential);
                if (count>1)
                {
                    if (!i) frame.details.reserve(count*(2+3*net.inputs));
                    frame.details.push_back(potential);
                    frame.details.push_back(sum);
                }
                if (!i) { frame.sum = sum; frame.output = output; }
                for (int j = 0; j < net.inputs; ++j)
                {
                    const double soma=n.SomaNeuronAmplitude(j+1,0);
                    double dendrite;
                    if constexpr (std::is_same_v<std::decay_t<decltype(n)>,NNeuronLearner>)
                        dendrite=n.DendriteNeuronAmplitude(j+1,0);
                    else dendrite=n.NeuronAmplitude(j+1,0);
                    auto src=need<NPulseGeneratorTransit>(node,"Source"+std::to_string(j+1));
                    const double signal=value(src->Output);
                    if (count>1)
                    {
                        frame.details.push_back(soma);
                        frame.details.push_back(dendrite);
                        frame.details.push_back(signal);
                    }
                    if (!i)
                    {
                        frame.somas.push_back(soma);
                        frame.dendrites.push_back(dendrite);
                        frame.sources.push_back(signal);
                    }
                }
            });
        }
        for (int i = 0; i < int(net.outputs.size()); ++i)
        {
            frame.classes.push_back(value(net.outputs[i]->Output));
            if (net.multi)
            {
                frame.potentials.push_back(net.outputs[i]->Potential.GetData());
            }
            if (!training) p->response.outputs.at(i).observe(t,frame.classes[i],frame.potentials[i]);
        }
        if (!training)
        {
            check(!net.training(),"Unexpected training during verification");
            p->response.trace.push_back(std::move(frame));
            if (p->now + 1e-12 < p->limit) return;
            check(net.nodes.size()==p->frozen.size(),"Prototype count changed");
            for (int i = 0; i < count; ++i)
                check(p->frozen[i].sameGraph(graph(net.nodes[i])),"Verification changed structure");
            p->finishPresentation(net);
            p->response.seconds = p->now;
            p->state = Phase::Complete;
            return;
        }

        auto& current = p->current;
        if (p->adjustNext && p->writeGraph)
            for (auto& node : net.nodes) graph(node,&p->result.config);
        p->adjustNext = endIteration;
        if (current.peaks.empty())
        {
            current.peaks.resize(net.inputs);
            current.times.resize(net.inputs);
        }
        for (int j = 0; j < net.inputs; ++j)
            if (frame.somas[j] > current.peaks.at(j))
            {
                current.peaks[j] = frame.somas[j];
                current.times[j] = t;
            }
        current.trace.push_back(std::move(frame));
        if (endIteration)
        {
            current.structure = graph(net.nodes.front());
            current.time = p->now;
            p->result.history.push_back(std::move(current));
            current = {};
        }
        // ACalculate saw t. The environment advances its clock after this tick.
        p->result.seconds = net.training() ? p->now : t;
        if (!net.training() || p->now >= p->limit)
        {
            p->result.complete = !net.training();
            p->result.finalStructure = graph(net.nodes.front());
            p->result.classifySteps();
            p->state = p->result.complete ? Phase::Complete : Phase::Limit;
        }
    });
}
}
