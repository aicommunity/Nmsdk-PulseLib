#include "NSegmentedPatternLearner.h"
#include "TimeLearner/StorageProfiles.h"
#include "NPulseSynapse.h"
#include <iomanip>
#include <locale>
#include <sstream>

namespace NMSDK {
using MultiInput::require;
using MultiInput::Tick;

NSegmentedPatternLearner::NSegmentedPatternLearner() : Design("Design",this) {}
NSegmentedPatternLearner* NSegmentedPatternLearner::New() { return new NSegmentedPatternLearner; }
UComponent* NSegmentedPatternLearner::NewStatic() { return new NSegmentedPatternLearner; }

bool NSegmentedPatternLearner::ADefault()
{
    // Storage calls Default() on a pooled instance. A simulation reset,
    // in contrast, must keep the graph and its input connections intact.
    if (GetComponent("Neuron",true)) DelComponent(std::string("Neuron"));
    paths_.clear();
    addresses_.clear();
    Design=std::string();
    return true;
}

std::vector<NSegmentedPatternLearner::Path>
NSegmentedPatternLearner::CalculatePaths(const MultiInput::Pattern& p)
{
    MultiInput::addresses(p);
    require(p.hz==20000,"U04 profile requires 20 kHz");
    Tick last=-1;
    for (const auto& line:p.lines)
        if (!line.events.empty()) last=std::max(last,line.events.back().tick);
    require(last>=0,"cannot align a silent example");
    std::vector<Path> paths;
    for (const auto& line:p.lines) {
        for (const auto& spike:line.events) {
            require(spike.width==20,"U04 profile requires 1 ms pulses");
            const auto lag=last-spike.tick;
            // alpha=dt/RC=0.2. The passive section shifts the centroid by
            // (1-alpha)/alpha=4 ticks. It does not impose a pure time delay.
            const auto length=1+lag/4+(lag%4>=2);
            require(length<std::numeric_limits<int>::max(),"native dendrite length overflow");
            paths.push_back({line.address,lag,static_cast<int>(length)});
        }
    }
    require(paths.size()<size_t(std::numeric_limits<int>::max()/2),"native channel count overflow");
    std::sort(paths.begin(),paths.end(),[](const auto& a,const auto& b) {
        return a.address!=b.address ? a.address<b.address : a.lag>b.lag;
    });
    return paths;
}

UEPtr<NPulseNeuron> NSegmentedPatternLearner::Form(const MultiInput::Pattern& p)
{
    return assemble(p);
}

UEPtr<NPulseNeuron> NSegmentedPatternLearner::RestoreDesign(const std::string& record)
{
    std::istringstream s(record);
    s.imbue(std::locale::classic());
    MultiInput::Pattern p{};
    std::string tag;
    size_t lines=0;
    require(bool(std::operator>>(s,tag)>>p.hz>>p.window>>lines) && tag=="U04D1" &&
            lines>0 && lines<=record.size(),"invalid design header");
    for (size_t j=0;j<lines;++j) {
        MultiInput::Line line{0,MultiInput::Availability::Observed,{}};
        size_t count=0;
        require(bool(s>>line.address>>count) && count<=record.size(),"invalid line");
        for (size_t k=0;k<count;++k) {
            MultiInput::Spike e{};
            require(bool(s>>e.tick>>e.width>>e.seconds),"invalid event");
            line.events.push_back(e);
        }
        p.lines.push_back(std::move(line));
    }
    const auto paths=CalculatePaths(p);
    for (const auto& path:paths) {
        int address=0,length=0;
        Tick lag=0;
        require(bool(s>>address>>lag>>length) && address==path.address &&
                lag==path.lag && length==path.length,"inconsistent physical path");
    }
    s>>std::ws;
    require(s.eof(),"unexpected design suffix");
    return assemble(p);
}

UEPtr<NPulseNeuron> NSegmentedPatternLearner::assemble(const MultiInput::Pattern& p)
{
    require(GetNumComponents()==0 && paths_.empty(),"use an empty instance");
    auto paths=CalculatePaths(p);
    auto ids=MultiInput::addresses(p);
    require(int(GetTimeStep())==p.hz,"different model frequency");
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<std::setprecision(17)<<"U04D1 "<<p.hz<<' '<<p.window<<' '<<p.lines.size();
    for (const auto& line:p.lines) {
        s<<' '<<line.address<<' '<<line.events.size();
        for (const auto& e:line.events) s<<' '<<e.tick<<' '<<e.width<<' '<<e.seconds;
    }
    std::vector<int> lengths;
    for (const auto& path:paths) {
        s<<' '<<path.address<<' '<<path.lag<<' '<<path.length;
        lengths.push_back(path.length);
    }

    auto storage=GetStorage();
    auto env=GetEnvironment();
    require(bool(storage) && bool(env),"missing model environment");
    TimeLearner::StorageProfileSpec profile;
    profile.name="U04Independent20kHzV01";
    profile.frequencyHz=20000;
    profile.neuronBaseClass="NSPNeuronGen";
    profile.initialThreshold=1.;
    profile.body.feedbackGain=2.;
    profile.body.excChannel.capacity=profile.body.inhChannel.capacity=25.e-12;
    const auto name=profile.name+"_Neuron";
    if (!storage->CheckClass(name))
        TimeLearner::RegisterStorageProfile(storage,env,profile);
    auto neuron=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject(name));
    require(bool(neuron) && !neuron->UseElementDefaults.GetData(),"native profile unavailable");
    neuron->Name="Neuron";
    neuron->SetEnvironment(env);
    neuron->UnInit();
    neuron->SetGlobalTimeStep(p.hz);
    neuron->StructureBuildMode=2;
    neuron->NumSomaMembraneParts=static_cast<int>(lengths.size());
    neuron->NumDendriteMembranePartsVec=lengths;
    neuron->Build();
    require(neuron->NumDendriteMembranePartsVec.GetData()==lengths,"lengths changed");
    UEPtr<UContainer> child=neuron;
    require(AddComponent(child)!=ForbiddenId,"cannot attach neuron");
    paths_=std::move(paths);
    addresses_=std::move(ids);
    Design=s.str();
    return neuron;
}

void NSegmentedPatternLearner::ConnectInputs(const Drivers& sources)
{
    auto neuron=GetComponentL<NPulseNeuron>("Neuron",true);
    require(bool(neuron) && !paths_.empty() && sources.size()==addresses_.size(),"input schema");
    std::vector<NPulseGeneratorTransit*> used;
    for (int id:addresses_) {
        auto slot=sources.find(id);
        require(slot!=sources.end() && bool(slot->second),"missing address");
        auto src=slot->second;
        require(int(src->GetTimeStep())==20000 && src->PulseLength.GetData()==.001 &&
                src->Amplitude.GetData()==1. && std::find(used.begin(),used.end(),src.Get())==used.end(),
                "invalid or aliased generator");
        used.push_back(src.Get());
    }
    std::vector<UEPtr<NPulseSynapse>> contacts;
    for (size_t i=0;i<paths_.size();++i) {
        const auto key="Dendrite"+std::to_string(i+1)+"_"+std::to_string(paths_[i].length);
        auto contact=neuron->GetComponentL<NPulseSynapse>(key+".ExcSynapse1",true);
        require(bool(contact) && !contact->Input.IsConnected() &&
                contact->Resistance.GetData()==86.e6,"invalid distal contact");
        contacts.push_back(contact);
    }
    for (size_t i=0;i<contacts.size();++i) {
        int slot=0;
        auto src=sources.at(paths_[i].address);
        require(src->Connect(dynamic_pointer_cast<UConnector>(contacts[i]),"Output","Input",slot),
                "cannot connect to distal contact");
    }
}
} // namespace NMSDK
