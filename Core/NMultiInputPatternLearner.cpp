#include "NMultiInputPatternLearner.h"
#include <iomanip>
#include <locale>
#include <sstream>

namespace NMSDK {
using MultiInput::require;

namespace {
UnifiedPacket::Packet singleLine(const MultiInput::Pattern& p,int id)
{
    MultiInput::addresses(p);
    require(p.hz==20000 && p.window==1600 && p.lines.size()==1 &&
            p.lines[0].address==id && p.lines[0].events.size()==4,"invalid packet input");
    UnifiedPacket::Packet ticks;
    for (size_t i=0;i<ticks.size();++i) {
        const auto& e=p.lines[0].events[i];
        require(e.width==20,"packet width");
        ticks[i]=static_cast<int>(e.tick);
    }
    return ticks;
}

std::string encode(const MultiInput::Structure& graph)
{
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<"U03G "<<graph.hz<<' '<<graph.ids.size();
    for (int id : graph.ids) s<<' '<<id;
    s<<' '<<graph.branches.size();
    for (const auto& branch : graph.branches) {
        s<<' '<<branch.size();
        for (const auto& path : branch) s<<' '<<path.first<<' '<<path.second;
    }
    return s.str();
}

template<class T> T read(std::istream& s)
{
    T value{};
    require(bool(s>>value),"invalid learned structure");
    return value;
}
}

NMultiInputPatternLearner::NMultiInputPatternLearner()
    : Signals("Signals",this), InputAddresses("InputAddresses",this),
      LearnedStructure("LearnedStructure",this), Listen("Listen",this),
      Detection("Detection",this), InputError("InputError",this) {}

NMultiInputPatternLearner* NMultiInputPatternLearner::New() { return new NMultiInputPatternLearner; }
UComponent* NMultiInputPatternLearner::NewStatic() { return new NMultiInputPatternLearner; }

void NMultiInputPatternLearner::ResetObservation()
{
    stream_.reset();
    recording_=false;
    captured_={};
    Detection.Assign(1,1,0.);
    InputError=std::string();
}

bool NMultiInputPatternLearner::ADefault()
{
    Listen=false;
    InputAddresses=std::vector<int>{};
    LearnedStructure=std::string();
    structure_={};
    packet_={};
    packetAddress_=-1;
    loaded_.clear();
    ResetObservation();
    return true;
}

void NMultiInputPatternLearner::Restore(const std::string& record)
{
    require(!recording_ && GetNumComponents()==0,"finish recording or use a fresh instance");
    std::istringstream s(record);
    s.imbue(std::locale::classic());
    MultiInput::Structure graph;
    UnifiedPacket::Model packet;
    int address=-1;
    // RDK's string extractor consumes a whole line. Only the tag is a token.
    std::string tag;
    require(bool(std::operator>>(s,tag)),"missing structure version");
    if (tag=="U03G") {
        graph.hz=read<int>(s);
        auto count=read<size_t>(s);
        require(graph.hz>0 && count>0 && count<=record.size(),"invalid inputs");
        for (size_t i=0;i<count;++i) {
            const int id=read<int>(s);
            require(id>=0 && (!i || id>graph.ids.back()),"invalid address");
            graph.ids.push_back(id);
        }
        count=read<size_t>(s);
        require(count>0 && count<=record.size(),"invalid branches");
        for (size_t k=0;k<count;++k) {
            MultiInput::Branch branch;
            const auto paths=read<size_t>(s);
            require(paths>0 && paths<=record.size(),"invalid paths");
            for (size_t j=0;j<paths;++j) {
                const auto lag=read<MultiInput::Tick>(s);
                const int id=read<int>(s);
                MultiInput::Path path{lag,id};
                require(lag>=0 && (j ? branch.back()<path : lag==0) &&
                        std::binary_search(graph.ids.begin(),graph.ids.end(),id),"invalid path");
                branch.push_back(path);
            }
            graph.span=std::max(graph.span,branch.back().first);
            graph.branches.push_back(std::move(branch));
        }
    } else {
        require(tag=="U03P","unknown model version");
        address=read<int>(s);
        packet.axon=read<bool>(s);
        packet.passes=read<int>(s);
        packet.low=read<double>(s);
        packet.high=read<double>(s);
        packet.threshold=read<double>(s);
        for (auto& i : packet.sites) i=read<int>(s);
        require(address>=0,"packet address");
        packet.ready=true;
        UnifiedPacket::ValidateModel(packet);
    }
    s>>std::ws;
    require(s.eof(),"unexpected data after structure");
    if (!graph.ids.empty()) {
        auto bound=InputAddresses.GetData();
        if (bound.empty()) InputAddresses=graph.ids;
        else {
            std::sort(bound.begin(),bound.end());
            require(bound==graph.ids,"new schema requires explicit rebinding");
        }
    }
    structure_=std::move(graph);
    packet_=packet;
    packetAddress_=address;
    loaded_=record;
    LearnedStructure=loaded_;
    ResetObservation();
}

bool NMultiInputPatternLearner::reload()
{
    const auto text=LearnedStructure.GetData();
    if (text==loaded_) return true;
    if (text.empty()) {
        structure_={};
        packet_={};
        packetAddress_=-1;
        loaded_.clear();
        ResetObservation();
        return true;
    }
    try { Restore(text); return true; }
    catch (const std::invalid_argument& e) { InputError=std::string(e.what()); return false; }
}

bool NMultiInputPatternLearner::ABuild() { return reload(); }

bool NMultiInputPatternLearner::AReset()
{
    ResetObservation();
    return reload();
}

void NMultiInputPatternLearner::BeginRecording()
{
    require(!recording_ && GetNumComponents()==0,"recording unavailable");
    MultiInput::Pattern pending{int(GetTimeStep()),1,{}};
    for (int id : InputAddresses.GetData())
        pending.lines.push_back({id,MultiInput::Availability::Observed,{}});
    MultiInput::addresses(pending);
    pending.window=0;
    ResetObservation();
    captured_=std::move(pending);
    recording_=true;
}

void NMultiInputPatternLearner::capture(const std::vector<int>& levels)
{
    const auto now=captured_.window;
    const auto& ids=InputAddresses.GetData();
    require(now<std::numeric_limits<MultiInput::Tick>::max() && ids.size()==captured_.lines.size()
            && levels.size()==ids.size(),"recording dimensions");
    for (size_t j=0;j<ids.size();++j) {
        auto& line=captured_.lines[j];
        require(line.address==ids[j],"rewiring during recording");
        if (!levels[j]) continue;
        auto& events=line.events;
        if (!events.empty() && events.back().tick+events.back().width==now)
            ++events.back().width;
        else
            events.push_back({now,1,double(now)/captured_.hz});
    }
    ++captured_.window;
}

MultiInput::Pattern NMultiInputPatternLearner::EndRecording()
{
    require(recording_ && InputError.GetData().empty(),"no valid recording");
    MultiInput::addresses(captured_);
    auto result=std::move(captured_);
    ResetObservation();
    return result;
}

void NMultiInputPatternLearner::LearnPatterns(const std::vector<MultiInput::Pattern>& training)
{
    auto graph=MultiInput::Structure::learn(training);
    Restore(encode(graph));
}

bool NMultiInputPatternLearner::Observe(const std::vector<int>& levels)
{
    require(!recording_ && loaded_==LearnedStructure.GetData() && !structure_.branches.empty(),"model not loaded");
    const bool match=stream_.advance(structure_,InputAddresses.GetData(),levels);
    Detection(0,0)=match ? 1. : 0.;
    return match;
}

bool NMultiInputPatternLearner::ACalculate()
{
    Detection(0,0)=0.;
    if (!Listen.GetData() && !recording_) {
        stream_.reset();
        return true;
    }
    if (!InputError.GetData().empty()) return false;
    try {
        const int hz=recording_ ? captured_.hz : structure_.hz;
        require(hz>0 && int(GetTimeStep())==hz,"wrong input frequency");
        require(Signals.GetDataSources().size()==InputAddresses.GetData().size(),"disconnected input");
        std::vector<int> levels;
        for (const auto& m : Signals.GetData()) {
            require(m.GetRows()==1 && m.GetCols()==1 &&
                    (m(0,0)==0. || m(0,0)==1.),"expected a binary input per line");
            levels.push_back(int(m(0,0)));
        }
        if (recording_) capture(levels);
        else Observe(levels);
        return true;
    } catch (const std::invalid_argument& e) {
        InputError=std::string(e.what());
        return false;
    }
}

UnifiedPacket::Model NMultiInputPatternLearner::LearnPackets(
    const std::vector<MultiInput::Labelled>& training,
    const std::vector<MultiInput::Labelled>& calibration,bool axon,bool pair,bool groups)
{
    require(!recording_ && GetNumComponents()==0,"finish recording or use a fresh instance");
    require(!training.empty() && training.front().pattern.lines.size()==1,"missing packet line");
    const int address=training.front().pattern.lines.front().address;
    auto convert=[address](const auto& data) {
        std::vector<UnifiedPacket::Example> rows;
        for (const auto& row : data)
            rows.push_back({singleLine(row.pattern,address),row.positive});
        return rows;
    };
    const auto model=UnifiedPacket::Train(convert(training),convert(calibration),axon,pair,groups);
    Listen=false;
    if (!model.ready) {
        LearnedStructure=std::string();
        reload();
        ResetObservation();
        return model;
    }
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<std::setprecision(17)<<"U03P "<<address<<' '<<model.axon<<' '<<model.passes
     <<' '<<model.low<<' '<<model.high<<' '<<model.threshold;
    for (auto i : model.sites) s<<' '<<i;
    Restore(s.str());
    return model;
}

int NMultiInputPatternLearner::FirstResponse(const MultiInput::Pattern& observation) const
{
    require(loaded_==LearnedStructure.GetData() && packet_.ready,"no admitted packet model");
    return UnifiedPacket::First(packet_,singleLine(observation,packetAddress_));
}

UEPtr<NNeuronLearner> NMultiInputPatternLearner::ConfigureAlignment(
    const MultiInput::Pattern& observation,int compatibility)
{
    require(!recording_ && GetNumComponents()==0 && LearnedStructure.GetData().empty() && loaded_.empty(),
            "alignment needs a fresh instance");
    const auto ids=MultiInput::addresses(observation);
    require(compatibility>=0 && compatibility<=2 && observation.hz==2000 &&
            int(GetTimeStep())==2000 && ids==std::vector<int>({1,2,3,4,5}),"Iris configuration");
    MDMatrix<double> delays;
    delays.Assign(5,1,0.);
    for (const auto& line : observation.lines) {
        require(line.events.size()==1 && line.events[0].width==2,"Iris requires one pulse per line");
        const auto& e=line.events[0];
        require(e.seconds<=.2 && (line.address!=5 || e.seconds==.2),"invalid Iris delay");
        const double time=.1+(compatibility==2 ? std::round(e.seconds*10000.)/10000. : e.seconds);
        // Reject inputs the historical generator would deliver on a different tick.
        // Checking the two neighbours avoids ceil(time*hz) rounding.
        require(e.tick>0 && e.tick<=601 && e.tick*500/1.e6>=time &&
                (e.tick-1)*500/1.e6<time,"Iris effective tick differs");
        delays(line.address-1,0)=e.seconds;
    }
    auto storage=GetStorage();
    require(bool(storage) && storage->CheckClass("NNeuronLearner"),"missing alignment component");
    auto child=dynamic_pointer_cast<NNeuronLearner>(storage->TakeObject("NNeuronLearner"));
    require(bool(child),"wrong alignment component");
    child->Name="Alignment";
    child->SetEnvironment(GetEnvironment());
    child->SetGlobalTimeStep(2000);
    child->NumInputDendrite=5;
    child->HistoricalCompatibility=compatibility;
    child->SynapseResistanceStep=1.e9;
    child->RefinedSynapseLock=false;
    child->UseDiscreteStart=false;
    child->InputPattern=delays;
    child->DendriteLength=std::vector<int>(5,1);
    child->NumSynapse=std::vector<int>(5,1);
    UEPtr<UContainer> node=child;
    require(AddComponent(node)!=ForbiddenId,"attach alignment");
    Listen=false;
    Ready=false;
    return child;
}
} // namespace NMSDK
