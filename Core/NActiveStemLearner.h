#pragma once
#include "NFixedTopologyLearner.h"
#include "NAxoneSegment.h"
#include "NPulseChannel.h"
#include "NPulseLTZone.h"
#include <algorithm>
#include <locale>
#include <sstream>

namespace NMSDK {
// One regenerative stage per input. Branches keep receiving complete trains.
// This component only adapts the relay counts of a finished width design.
class NActiveStemLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    using Stems=std::map<int,UEPtr<NAxoneSegment>>;
    using Trains=std::map<int,std::vector<int>>;
    struct Result {
        std::vector<Path> paths;
        std::vector<int> shifts;
        int offset=0;
        bool admitted=false;
        std::string design;
    };
    static constexpr double threshold=.019279869369902336;

    static UEPtr<NAxoneSegment> Create(UNet& owner,const std::string& name,double gain) {
        using MultiInput::require;
        require(owner.GetTimeStep()==20000 && (gain==1.2 || gain==1.6),"E10 profile");
        auto node=dynamic_pointer_cast<NAxoneSegment>(owner.GetStorage()->TakeObject("NAxoneSegment"));
        require(bool(node),"missing NAxoneSegment");
        node->Name=name;
        node->SetEnvironment(owner.GetEnvironment());
        node->UnInit();
        node->SetGlobalTimeStep(20000);
        UEPtr<UContainer> base=node;
        require(owner.AddComponent(base)!=ForbiddenId,"attach active segment");
        node->LTZoneClassName="NPLTZone";
        const auto mark=node->OperationFailureSequence();
        node->Build();
        node->UnInit();
        require(node->Inertial && node->Soma && node->LTZone,"active segment children");
        node->Inertial->Tau=.001;
        node->Inertial->Bias=-1.;
        require(node->ConfigureLocalRecovery(.00025),"local recovery");
        node->Build();
        auto zone=dynamic_pointer_cast<NPulseLTZone>(node->LTZone);
        require(bool(zone),"active zone");
        zone->Threshold=threshold;
        zone->ThresholdOff=0.;
        zone->TimeConstant=.00144;
        zone->PulseAmplitude=1.;
        zone->UseLTZIntegtation=true;
        zone->UseSpikeStabilizer=true;
        zone->UseAveragePotential=true;
        zone->NumChannelsInGroup=2;
        node->Soma->FeedbackGain=gain;
        for(auto* c:{node->Soma->GetPosChannel(0),node->Soma->GetNegChannel(0)}) {
            auto* channel=dynamic_cast<NPulseChannel*>(c);
            require(channel!=nullptr,"active channel");
            channel->Capacity=25.e-12;
            channel->Resistance=1.e7;
            channel->FBResistance=1.e7;
            channel->RestingResistance=1.e7;
        }
        node->Build();
        require(!node->HasOperationFailureSince(mark),"native active build");
        Verify(node,gain);
        return node;
    }

    static void Verify(UEPtr<NAxoneSegment> node,double gain) {
        using MultiInput::require;
        require(node && node->Soma && node->GetTimeStep()==20000,"active segment");
        auto link=dynamic_pointer_cast<NAxoneRecoveryLink>(node->Inertial);
        auto zone=dynamic_pointer_cast<NPulseLTZone>(node->LTZone);
        require(link && link->RecoveryTau.GetData()==.00025 && link->Tau.GetData()==.001 &&
                link->Bias.GetData()==-1. && node->Soma->FeedbackGain.GetData()==gain &&
                zone && zone->Threshold.GetData()==threshold && zone->ThresholdOff.GetData()==0. &&
                zone->TimeConstant.GetData()==.00144 && zone->PulseAmplitude.GetData()==1. &&
                zone->UseLTZIntegtation.GetData() && zone->UseSpikeStabilizer.GetData() &&
                zone->UseAveragePotential.GetData() && zone->NumChannelsInGroup.GetData()==2,"active profile");
        for(auto* c:{node->Soma->GetPosChannel(0),node->Soma->GetNegChannel(0)}) {
            auto* channel=dynamic_cast<NPulseChannel*>(c);
            require(channel && channel->Capacity.GetData()==25.e-12 &&
                    channel->Resistance.GetData()==1.e7 && channel->FBResistance.GetData()==1.e7 &&
                    channel->RestingResistance.GetData()==1.e7,"axonal RC");
        }
    }

    // Install once on a freshly constructed frozen learner. Discard the graph
    // on connection failure. No mutation of designs already used in a trial.
    static void Bind(NFixedTopologyLearner& learner,const NFixedTopologyLearner::Drivers& inputs,
                     const Stems& stems) {
        using MultiInput::require;
        require(learner.Finished() && stems.size()==inputs.size(),"finished receiver required");
        std::vector<NAxoneSegment*> seen;
        for(const auto& [id,src]:inputs) {
            require(src && stems.count(id) && stems.at(id),"missing active input");
            auto node=stems.at(id);
            require(!node->Input.IsConnected() &&
                    std::find(seen.begin(),seen.end(),node.Get())==seen.end(),"invalid shared stage");
            seen.push_back(node.Get());
        }
        learner.Attach(inputs);
        for(const auto& [id,node]:stems) {
            int slot=0;
            require(inputs.at(id)->Connect(dynamic_pointer_cast<UConnector>(node),"Output","Input",slot),
                    "source to active segment");
        }
        int index=0;
        for(const auto& p:learner.Paths()) {
            auto relay=learner.GetComponentL<NAxoneRelayChain>("Relay"+std::to_string(++index),true);
            require(relay && p.relays>0,"frozen relay required");
            auto dest=dynamic_pointer_cast<UConnector>(relay);
            inputs.at(p.address)->Disconnect(dest,"Output","Input",0);
            require(!relay->Input.IsConnected(),"disconnect direct driver");
            int slot=0;
            require(stems.at(p.address)->Connect(dest,"Output","Input",slot),"stem to branch");
        }
    }

    // Input trains are the demonstration and the measured rising edges.
    // The fitted paths store nominal lags. All delays remain causal.
    static Result Fit(const std::vector<Path>& paths,const Trains& before,const Trains& after) {
        using MultiInput::require;
        Result result;
        require(!paths.empty() && !before.empty() && before.size()==after.size(),"training schema");
        int minimum=641;
        size_t j=0;
        for(const auto& [id,x]:before) {
            require(after.count(id) && !x.empty(),"missing train");
            const auto& y=after.at(id);
            if(x.size()!=y.size()) return {};
            for(size_t i=0;i<x.size();++i,++j) {
                require(j<paths.size() && paths[j].address==id && x[i]>=0 &&
                        (i==0 || x[i]>x[i-1]) && paths[j].relays>=1 && paths[j].relays<=641,
                        "training path order");
                if(y[i]<x[i] || (i && y[i]<=y[i-1]) || (i+1<x.size() && y[i]>=x[i+1])) return {};
                const int shift=y[i]-x[i];
                auto p=paths[j];
                if(shift>1600) return {};
                p.relays-=shift;
                minimum=std::min(minimum,p.relays);
                result.paths.push_back(p);
                result.shifts.push_back(shift);
            }
        }
        require(j==paths.size(),"training coverage");
        result.offset=std::max(0,1-minimum);
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s<<"U05W1 W "<<before.size();
        for(const auto& entry:before) s<<' '<<entry.first;
        s<<' '<<j;
        for(auto& p:result.paths) {
            p.relays+=result.offset;
            if(p.relays<1 || p.relays>641) return {};
            s<<' '<<p.address<<' '<<p.lag<<' '<<p.length<<' '<<p.contacts<<' '<<p.relays;
        }
        result.design=s.str();
        result.admitted=true;
        return result;
    }
};
} // namespace NMSDK
