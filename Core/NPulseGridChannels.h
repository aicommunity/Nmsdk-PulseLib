#pragma once
#include "NPulseChannel.h"
#include "NPulseChannelIaF.h"
#include "NPulseLTZone.h"
#include "NPulseMembrane.h"

namespace NMSDK {
// Keep the ordinary sequential PulseLib update. Only the initial state
// changes, matching the two zero-valued integrators in the SLX compartment.
class NPulseChannelZeroStart final : public NPulseChannel {
public:
    NPulseChannelZeroStart *New() override { return new NPulseChannelZeroStart; }
protected:
    bool AReset() override {
        if(!NPulseChannel::AReset()) return false;
        Output(0,0)=0.;
        return true;
    }
};
// Optional single-chain variant of eq. (6) in Bakhshiev & Demcheva, 2022.
// A membrane visits its synapses before its channels. The upstream segment
// also runs first. Cache both values to implement *simultaneous* forward Euler.
// The LT zone runs last, so its output is already from the previous tick.
class NPulseChannelGrid final : public NPulseChannel {
    double previousG=0., previousV=0.;
public:
    UProperty<double,NPulseChannelGrid,ptPubParameter> RestContribution{"RestContribution",this};
    UProperty<double,NPulseChannelGrid,ptPubParameter> InitialContribution{"InitialContribution",this};
    UProperty<bool,NPulseChannelGrid,ptPubParameter> UpstreamSegment{"UpstreamSegment",this};
    NPulseChannelGrid *New() override { return new NPulseChannelGrid; }
protected:
    bool ADefault() override {
        if(!NPulseChannel::ADefault()) return false;
        RestContribution=-1.;
        InitialContribution=-1.;
        UpstreamSegment=false;
        return true;
    }
    bool AReset() override {
        if(!NPulseChannel::AReset()) return false;
        previousG=0.;
        previousV=RestContribution.GetData();
        Output(0,0)=InitialContribution.GetData();
        return true;
    }
    bool ACalculate2() override {
        auto membrane=dynamic_pointer_cast<NPulseMembrane>(Owner);
        if(!membrane || !(TimeStep>0) || !(Capacity.GetData()>0)) return false;
        const double g=previousG;
        previousG=0.;
        for(const auto &m:SynapticInputs.GetData())
            if(m.GetSize()) previousG+=m.Data[0];
        if(UseAverageSynapsis && !SynapticInputs->empty()) previousG/=SynapticInputs->size();
        const double u=previousV;
        if(UpstreamSegment) {
            if(ChannelInputs->size()!=1 || !ChannelInputs[0].GetSize()) return false;
            previousV=ChannelInputs[0](0,0);
        }
        double feedback=0.;
        auto &signal=membrane->InputFeedbackSignal;
        if(signal.IsConnected() && signal->GetSize())
            feedback=(*signal)(0,0)*membrane->FeedbackGain.GetData();
        const double r=feedback==0.?Resistance.GetData():FBResistance.GetData();
        if(!(r>0)) return false;
        SumSynapticInput(0,0)=g;
        SumChannelInput(0,0)=u;
        const double tau=Capacity.GetData()/(1./r+g);
        TimeConstant=tau;
        Output(0,0)+=(u-feedback-(1.+g*r)*Output(0,0))/(tau*TimeStep);
        return true;
    }
};

// One current input, instantaneous post-threshold reset, no refractory hold.
// Emit the pre-reset value to the detector and carry the reset value as Vm.
class NPulseChannelIaFGrid final : public NPulseChannelIaF {
    double previousI=0.;
public:
    UProperty<double,NPulseChannelIaFGrid,ptPubParameter> SpikeThreshold{"SpikeThreshold",this};
    // With NPulseSynapseMidpoint the present input already represents
    // the middle of this interval. The legacy grid uses the previous sample.
    UProperty<bool,NPulseChannelIaFGrid,ptPubParameter> UseMidpointCurrent{"UseMidpointCurrent",this};
    NPulseChannelIaFGrid *New() override { return new NPulseChannelIaFGrid; }
protected:
    bool ADefault() override {
        if(!NPulseChannelIaF::ADefault()) return false;
        SpikeThreshold=-.055;
        UseMidpointCurrent=false;
        return true;
    }
    bool AReset() override {
        if(!NPulseChannelIaF::AReset()) return false;
        Vm(0,0)=VReset.GetData();
        Output(0,0)=Vm(0,0);
        previousI=0.;
        return true;
    }
    bool ACalculate2() override {
        if(!(TimeStep>0) || !(TauM.GetData()>0) || !(Cm.GetData()>0)) return false;
        double v=Vm(0,0);
        const double current=UseMidpointCurrent.GetData()?SumSynapticInput(0,0):previousI;
        v+=((EL.GetData()-v)/TauM.GetData()+current/Cm.GetData())/TimeStep;
        previousI=SumSynapticInput(0,0);
        Output(0,0)=v;
        Vm(0,0)=v>=SpikeThreshold.GetData()?VReset.GetData():v;
        return true;
    }
};

class NPulseLTZoneIaFGrid final : public NPulseLTZoneThreshold {
public:
    NPulseLTZoneIaFGrid *New() override { return new NPulseLTZoneIaFGrid; }
protected:
    bool CheckPulseOff() override { return Potential.GetData()<Threshold.GetData(); }
    bool ACalculate2() override {
        if(!NPulseLTZoneThreshold::ACalculate2()) return false;
        // ThresholdOff stores V_reset for this particular detector.
        if(Output(0,0)>0) OutputPotential(0,0)=ThresholdOff.GetData();
        return true;
    }
};
} // namespace NMSDK
