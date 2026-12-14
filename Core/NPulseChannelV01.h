#pragma once
#include "NPulseChannel.h"
#include "NPulseMembrane.h"

namespace NMSDK {
// NeuroMatlab / Neuron Elements / Ion System v0.1. Signals retain the
// original dimensionless scale (+100 and -100 at the two source ports).
class NPulseChannelV01 final : public NPulseChannel {
public:
    NPulseChannelV01 *New() override { return new NPulseChannelV01; }
protected:
    bool AReset() override {
        if(!NPulseChannel::AReset()) return false;
        Output(0,0)=0.;
        return true;
    }
    bool ACalculate2() override {
        auto membrane=dynamic_pointer_cast<NPulseMembrane>(Owner);
        const double r=Resistance.GetData(), c=Capacity.GetData();
        if(!membrane || !(TimeStep>0) || !(c>0.) || !(r>0.)) return false;
        double g=0., input=0.;
        for(const auto &m:SynapticInputs.GetData())
            if(m.GetSize()) g+=m.Data[0];
        if(UseAverageSynapsis && !SynapticInputs->empty()) g/=SynapticInputs->size();
        int count=0;
        for(const auto &m:ChannelInputs.GetData())
            for(int j=0;j<m.GetSize();++j) {
                input+=m.Data[j];
                ++count;
            }
        if(!count) return false;
        if(UseAveragePotential) input/=count;
        SumSynapticInput(0,0)=g;
        SumChannelInput(0,0)=input;
        auto &signal=membrane->InputFeedbackSignal;
        if(signal.IsConnected() && signal->GetSize())
            input-=(*signal)(0,0)*membrane->FeedbackGain.GetData();
        double &u=Output(0,0);
        const double tau=c/((1./r+g)*(1.+std::abs(u-input)));
        if(!(tau>0.)) return false;
        TimeConstant=tau;
        u+=(input-(1.+r*g)*u)/(TimeStep*tau);
        return std::isfinite(u);
    }
};
}
