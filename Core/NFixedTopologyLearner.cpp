#include "NFixedTopologyLearner.h"
#include "TimeLearner/NativeOperationChecks.h"
#include "TimeLearner/StorageProfiles.h"
#include "NPulseSynapse.h"
#include <locale>
#include <sstream>

namespace NMSDK {
using MultiInput::require;
namespace {
bool delays(char mode) { return mode=='A' || mode=='H'; }
bool synapses(char mode) { return mode=='S' || mode=='R' || mode=='H'; }
bool fixed(char mode) { return mode=='I' || mode=='F'; }
bool known(char mode) { return delays(mode) || synapses(mode) || fixed(mode) || mode=='D'; }
std::string terminal(size_t i,int n) {
    return "Dendrite"+std::to_string(i+1)+"_"+std::to_string(n);
}
std::string relayName(size_t i) { return "Relay"+std::to_string(i+1); }
}
NFixedTopologyLearner::NFixedTopologyLearner():Design("Design",this) {}
NFixedTopologyLearner* NFixedTopologyLearner::New() { return new NFixedTopologyLearner; }
UComponent* NFixedTopologyLearner::NewStatic() { return new NFixedTopologyLearner; }

bool NFixedTopologyLearner::ADefault() {
    somas_.clear();
    if (GetComponent("Neuron",true)) DelComponent(std::string("Neuron"));
    for (size_t i=0;i<paths_.size();++i)
        if (GetComponent(relayName(i),true)) DelComponent(relayName(i));
    tracks_.clear(); ids_.clear(); paths_.clear(); peaks_.clear(); decisions_.clear();
    mode_=0;
    probes_=step_=0;
    bound_=finished_=recording_=false;
    Design=std::string();
    return true;
}

UEPtr<NPulseNeuron> NFixedTopologyLearner::Begin(const MultiInput::Pattern& p,char mode) {
    require(known(mode) && paths_.empty() && GetNumComponents()==0,"start with empty learner");
    const auto plan=NSegmentedPatternLearner::CalculatePaths(p);
    for (const auto& edge:plan) require(edge.lag<=572,"lag outside U05 profile");
    mode_=mode;
    ids_=MultiInput::addresses(p);
    for (const auto& edge:plan)
        paths_.push_back({edge.address,int(edge.lag),(mode=='F'||mode=='R')?edge.length:1,1,int(delays(mode))});
    tracks_.resize(paths_.size());
    return create();
}

void NFixedTopologyLearner::save() {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<(mode_=='W'?"U05W1 ":"U05V1 ")<<mode_<<' '<<ids_.size();
    for (int id:ids_) s<<' '<<id;
    s<<' '<<paths_.size();
    for (const auto& p:paths_)
        s<<' '<<p.address<<' '<<p.lag<<' '<<p.length<<' '<<p.contacts<<' '<<p.relays;
    Design=s.str();
}

UEPtr<NPulseNeuron> NFixedTopologyLearner::RestoreDesign(const std::string& record) {
    require(paths_.empty() && GetNumComponents()==0,"restore into empty learner");
    std::istringstream s(record);
    s.imbue(std::locale::classic());
    std::string tag;
    char mode=0;
    size_t n=0;
    require(bool(std::operator>>(s,tag)>>mode>>n) && ((tag=="U05V1" && known(mode)) || (tag=="U05W1" && mode=='W')) &&
            n && n<=record.size(),"invalid design header");
    std::vector<int> ids;
    for (size_t i=0;i<n;++i) {
        int id=-1;
        require(bool(s>>id) && id>=0 && (!i || ids.back()<id),"bad address");
        ids.push_back(id);
    }
    require(bool(s>>n) && n && n<=record.size() && n<size_t(std::numeric_limits<int>::max()/2),
            "invalid path count");
    std::vector<Path> paths;
    bool reference=false;
    for (size_t i=0;i<n;++i) {
        Path p{};
        require(bool(s>>p.address>>p.lag>>p.length>>p.contacts>>p.relays) &&
                std::binary_search(ids.begin(),ids.end(),p.address) && p.lag>=0 && p.lag<=572 &&
                p.length>=1 && p.length<=144 && p.contacts>=1 && p.contacts<=8 &&
                ((delays(mode) || mode=='W')?p.relays>=1 && p.relays<=641:p.relays==0) &&
                (!i || paths.back().address<p.address ||
                    (paths.back().address==p.address && paths.back().lag-p.lag>20)),
                "invalid path");
        if (mode=='W') require(p.length<=26 && p.contacts<=3,"invalid width profile");
        if (!p.lag) {
            if (mode!='W') require(p.length==1 && p.contacts==1 && p.relays==int(delays(mode)),"invalid reference");
            reference=true;
        }
        paths.push_back(p);
    }
    s>>std::ws;
    require(s.eof() && reference,"invalid record end");
    mode_=mode;
    ids_=std::move(ids); paths_=std::move(paths);
    finished_=true; // cold reconstruction, not resumption of an optimizer
    return create();
}

UEPtr<NPulseNeuron> NFixedTopologyLearner::create() {
    auto storage=GetStorage();
    auto env=GetEnvironment();
    require(bool(storage) && bool(env) && int(GetTimeStep())==20000,"expected 20 kHz model");
    const auto attach=[&](UEPtr<UContainer> node) {
        require(AddComponent(node)!=ForbiddenId,"attachment failed");
    };
    TimeLearner::StorageProfileSpec profile;
    profile.name="U05Independent20kHzV01";
    profile.frequencyHz=20000;
    profile.neuronBaseClass="NSPNeuronGen";
    profile.initialThreshold=1.;
    profile.body.feedbackGain=2.;
    profile.body.excChannel.capacity=profile.body.inhChannel.capacity=25.e-12;
    const auto name=profile.name+"_Neuron";
    if (!storage->CheckClass(name)) TimeLearner::RegisterStorageProfile(storage,env,profile);
    std::vector<int> lengths;
    for (size_t i=0;i<paths_.size();++i) {
        lengths.push_back(paths_[i].length);
        if (!paths_[i].relays) continue;
        auto r=dynamic_pointer_cast<NAxoneRelayChain>(storage->TakeObject("NAxoneRelayChain"));
        require(bool(r),"missing relay");
        r->Name=relayName(i);
        r->SetEnvironment(env);
        r->SetGlobalTimeStep(20000);
        r->RelayCount=paths_[i].relays;
        r->Build();
        UEPtr<UContainer> node=r;
        attach(node);
    }
    auto neuron=dynamic_pointer_cast<NPulseNeuron>(storage->TakeObject(name));
    require(bool(neuron) && !neuron->UseElementDefaults.GetData(),"native profile");
    neuron->Name="Neuron";
    neuron->SetEnvironment(env);
    neuron->UnInit();
    neuron->SetGlobalTimeStep(20000);
    neuron->StructureBuildMode=2;
    neuron->NumSomaMembraneParts=int(paths_.size());
    neuron->NumDendriteMembranePartsVec=lengths;
    neuron->Build();
    UEPtr<UContainer> node=neuron;
    attach(node);
    save();
    return neuron;
}

void NFixedTopologyLearner::Attach(const Drivers& sources) {
    require(!paths_.empty() && !bound_,"already bound or no design");
    wire(sources,paths_,false);
}

void NFixedTopologyLearner::wire(const Drivers& sources,const std::vector<Path>& next,bool edit) {
    auto neuron=GetComponentL<NPulseNeuron>("Neuron",true);
    require(bool(neuron) && sources.size()==ids_.size() && next.size()==paths_.size(),"driver schema");
    std::vector<NPulseGeneratorTransit*> used;
    for (int id:ids_) {
        auto slot=sources.find(id);
        require(slot!=sources.end() && bool(slot->second),"missing source");
        auto src=slot->second;
        require(src->GetTimeStep()==20000 && src->PulseLength.GetData()==.001 && src->Amplitude.GetData()==1. &&
                std::find(used.begin(),used.end(),src.Get())==used.end(),"driver settings");
        used.push_back(src.Get());
    }
    auto marker=OperationFailureSequence();
    std::vector<UEPtr<NSource>> outputs;
    std::vector<int> lengths;
    for (size_t i=0;i<paths_.size();++i) {
        lengths.push_back(next[i].length);
        auto src=sources.at(paths_[i].address);
        UEPtr<NSource> output=src;
        if (paths_[i].relays) {
            auto r=GetComponentL<NAxoneRelayChain>(relayName(i),true);
            require(bool(r),"missing axonal path");
            if (!edit) {
                int slot=0;
                require(src->Connect(dynamic_pointer_cast<UConnector>(r),"Output","Input",slot),"source to relay");
            }
            const auto links=r->Input.GetDataSources();
            require(links.size()==1 && links.front()==&src->Output,"wrong relay driver");
            output=r;
        }
        outputs.push_back(output);
        if (edit) for (int j=1;j<=paths_[i].contacts;++j) {
            const auto key=terminal(i,paths_[i].length)+".ExcSynapse"+std::to_string(j);
            auto syn=neuron->GetComponentL<NPulseSynapse>(key,true);
            require(bool(syn),"missing old contact");
            const auto links=syn->Input.GetDataSources();
            require(links.size()==1 && links.front()==&output->Output,"unexpected driver");
        }
    }
    bound_=false;
    somas_.clear();
    if (edit) {
        for (size_t i=0;i<paths_.size();++i) {
            auto tip=neuron->GetComponentL<NPulseMembrane>(terminal(i,paths_[i].length),true);
            for (int k=1;k<=paths_[i].contacts;++k) {
                auto syn=tip->GetComponentL<NPulseSynapse>("ExcSynapse"+std::to_string(k),true);
                outputs[i]->Disconnect(dynamic_pointer_cast<UConnector>(syn),"Output","Input",0);
                require(!syn->Input.IsConnected(),"detach old tip");
            }
            if (next[i].length!=paths_[i].length && paths_[i].contacts>1) {
                tip->NumExcitatorySynapses=1;
                tip->Build();
            }
            if (next[i].relays!=paths_[i].relays) {
                auto r=GetComponentL<NAxoneRelayChain>(relayName(i),true);
                r->RelayCount=next[i].relays;
                r->Build();
            }
        }
        if (neuron->NumDendriteMembranePartsVec.GetData()!=lengths) {
            neuron->NumDendriteMembranePartsVec=lengths;
            neuron->Build();
        }
    }
    for (size_t i=0;i<next.size();++i) {
        auto tip=neuron->GetComponentL<NPulseMembrane>(terminal(i,next[i].length),true);
        require(bool(tip),"new tip missing");
        if (tip->NumExcitatorySynapses.GetData()!=next[i].contacts) {
            tip->NumExcitatorySynapses=next[i].contacts;
            tip->Build();
        }
        for (int k=1;k<=next[i].contacts;++k) {
            auto syn=tip->GetComponentL<NPulseSynapse>("ExcSynapse"+std::to_string(k),true);
            require(bool(syn) && !syn->Input.IsConnected() && syn->Resistance.GetData()==86.e6,"new contact");
            int slot=0;
            require(outputs[i]->Connect(dynamic_pointer_cast<UConnector>(syn),"Output","Input",slot),"attach synapse");
        }
        auto soma=neuron->GetComponentL<NPulseMembrane>("Soma"+std::to_string(i+1),true);
        require(bool(soma),"missing soma");
        somas_.push_back(soma);
    }
    if (edit) {
        NmsdkTools::InitializeAndResetNative(neuron);
        neuron->InvalidateActiveComponentsCache();
    }
    NmsdkTools::RequireNativeOperationsUnchanged(*this,marker);
    if (edit) paths_=next;
    save();
    bound_=true;
}

void NFixedTopologyLearner::StartProbe() {
    require(bound_ && !finished_ && !recording_ && probes_<20,"probe unavailable");
    peaks_.assign(paths_.size(),Peak{});
    step_=0;
    recording_=true;
}
void NFixedTopologyLearner::ObserveProbe() {
    require(recording_ && step_<1600,"invalid probe clock");
    for (size_t i=0;i<paths_.size();++i) {
        const double v=somas_[i]->SumPotential(0,0);
        require(std::isfinite(v),"nonfinite potential");
        if (v>peaks_[i].value) peaks_[i]={step_,v};
    }
    ++step_;
}

bool NFixedTopologyLearner::Adjust(const Drivers& sources) {
    require(mode_!='W' && recording_ && step_==1600 && bound_,"incomplete probe");
    for (const auto& p:peaks_) require(p.tick>=20 && p.value>0.,"missing response");
    recording_=false;
    ++probes_;
    auto next=paths_;
    decisions_.assign(paths_.size(),"held");
    const auto ref=peaks_[std::find_if(paths_.begin(),paths_.end(),
        [](const Path& p){return !p.lag;})-paths_.begin()];
    bool active=false;
    for (size_t i=0;i<next.size();++i) {
        const Path current=paths_[i];
        auto& tr=tracks_[i];
        if (tr.done) continue;
        tr.tried.push_back(current);
        const int error=current.lag-(peaks_[i].tick-ref.tick);
        const int miss=std::max(0,std::abs(error)-(delays(mode_)?0:2));
        const double ratio=peaks_[i].value/ref.value;
        // Outside the timing band, timing has priority. Inside it, minimize
        // amplitude error, retaining the earlier state on a tie.
        const double amplitude=std::abs(1.-ratio);
        const double cost=miss+amplitude/(1.+amplitude);
        const bool improved=cost<tr.cost;
        if (improved) { tr.cost=cost; tr.best=current; }
        auto stop=[&](const char* reason) {
            decisions_[i]=reason;
            tr.done=true;
            next[i]=tr.best;
        };
        if (fixed(mode_) || !current.lag) { stop("fixed");continue; }
        if (probes_>=20) { stop("budget");continue; }
        auto& p=next[i];
        if (miss>0) {
            const int sign=error>0?1:-1;
            if (mode_=='H') {
                const int d=std::min(8,std::abs(error)/8)*sign;
                p.length=std::clamp(current.length+d,1,144);
                const int r=error-4*(p.length-current.length);
                p.relays=std::clamp(p.relays+std::clamp(r,-32,32),1,641);
            } else if (mode_=='A')
                p.relays=std::clamp(p.relays+std::clamp(error,-64,64),1,641);
            else p.length=std::clamp(p.length+std::min(16,(std::abs(error)+2)/4)*sign,1,144);
            decisions_[i]="time";
        } else if (!synapses(mode_)) { stop("aligned");continue; }
        else if (!improved) { stop("no_gain");continue; }
        else if (ratio>=1.) { stop("crossing");continue; }
        else if (p.contacts==8) { stop("limit");continue; }
        else { ++p.contacts; decisions_[i]="contact"; }
        if (p==current) { stop("limit"); continue; }
        if (std::find(tr.tried.begin(),tr.tried.end(),p)!=tr.tried.end()) {
            stop("cycle"); continue;
        }
        active=true;
    }
    if (paths_!=next) wire(sources,next,true);
    finished_=!active;
    return finished_;
}
} // namespace NMSDK
