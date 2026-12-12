#pragma once
#include "NConstGenerator.h"
#include "NPulseSynapse.h"
#include "NPulseChannel.h"
#include "NPulseMembrane.h"
#include "NPulseNeuron.h"
#include "NPulseLTZone.h"
#include <cmath>

namespace NMSDK {
// Standard NPulseNeuron schedules sources after the soma. Make the
// selected constant available before the first channel calculation.
class NPulseRestSource final : public NConstGenerator {
public:
    NPulseRestSource *New() override { return new NPulseRestSource; }
protected:
    bool AReset() override {
        if(!NConstGenerator::AReset()) return false;
        Output.Assign(1,1,Amplitude.GetData());
        return true;
    }
};
// CSNM 2022: constant amplitude during a tick. The synapse exports the
// midpoint conductance. PreOutput remains the end-of-tick concentration.
// Reuse the stock input, clipping and weight logic, including pulse mode.
class NPulseSynapseMidpoint final : public NPulseSynapse {
public:
    NPulseSynapseMidpoint *New() override { return new NPulseSynapseMidpoint; }
protected:
    bool ACalculate2() override {
        if(!(TimeStep>0 && SecretionTC.GetData()>0 && DissociationTC.GetData()>0)) return false;
        VSecretionTC=-1./std::expm1(-.5/(TimeStep*SecretionTC.GetData()));
        VDissociationTC=-1./std::expm1(-.5/(TimeStep*DissociationTC.GetData()));
        const double start=PreOutput.GetData();
        const bool active=UsePulseSignal.GetData() ? (InputPulseSignal.GetData()?TypicalPulseDuration.GetData()*TimeStep>=1.:PulseCounter>0)
            : (Input.IsConnected() && Input->GetSize() && (*Input)(0,0)>0);
        if(!NPulseSynapse::ACalculate2()) return false;
        const double mid=PreOutput.GetData();
        const double factor=active?VSecretionTC:VDissociationTC;
        PreOutput=mid+(mid-start)*(1.-1./factor);
        return true;
    }
};

// Zero-valued ionic integrators. A constant source is available throughout
// the interval. For a preceding compartment interpolate its two endpoints.
class NPulseChannelMidpoint final : public NPulseChannel {
    double begin=0.,start=0.,left=0.,right=0.,g=0.,feedback=0.;
public:
    UProperty<bool,NPulseChannelMidpoint,ptPubParameter> UpstreamSegment{"UpstreamSegment",this};
    NPulseChannelMidpoint *New() override { return new NPulseChannelMidpoint; }
    double evolve(double a,double b,double value,double fb) const {
        const double r=fb==0.?Resistance.GetData():FBResistance.GetData();
        const double target=(left+.5*(a+b)*(right-left)-fb)/(1.+g*r);
        // The stock channel divides by Ti=C/(g+1/R) and multiplies
        // the state by (1+gR) in the numerator as well.
        const double ratio=(b-a)*(1.+g*r)*(g+1./r)/(TimeStep*Capacity.GetData());
        return value+(value-target)*std::expm1(-ratio);
    }
    double beforeSwitch(double fraction) const { return evolve(begin,fraction,start,feedback); }
    double applySwitch(double fraction,double fb) {
        start=beforeSwitch(fraction);
        begin=fraction;
        feedback=fb;
        const double end=beforeSwitch(1.);
        Output(0,0)=end;
        const double r=fb==0.?Resistance.GetData():FBResistance.GetData();
        TimeConstant=Capacity.GetData()/(g+1./r);
        return end;
    }
protected:
    bool ADefault() override {
        if(!NPulseChannel::ADefault()) return false;
        UpstreamSegment=false;
        return true;
    }
    bool AReset() override {
        if(!NPulseChannel::AReset()) return false;
        right=0.;
        Output(0,0)=0.;
        return true;
    }
    bool ACalculate2() override {
        auto membrane=dynamic_pointer_cast<NPulseMembrane>(Owner);
        if(!membrane || !(TimeStep>0 && Capacity.GetData()>0 && Resistance.GetData()>0 && FBResistance.GetData()>0)) return false;
        g=0.;
        for(const auto &q:SynapticInputs.GetData()) if(q.GetSize()) g+=q.Data[0];
        if(UseAverageSynapsis && !SynapticInputs->empty()) g/=SynapticInputs->size();
        left=right;
        right=0.;
        size_t count=0;
        for(const auto &q:ChannelInputs.GetData()) {
            for(size_t j=0;j<q.GetSize();++j) right+=q.Data[j];
            count+=q.GetSize();
        }
        if(UseAveragePotential && count) right/=count;
        if(!UpstreamSegment.GetData()) left=right;
        begin=0.;
        start=Output(0,0);
        channel_input=SumChannelInput(0,0)=.5*(left+right);
        SumSynapticInput(0,0)=g;
        auto &signal=membrane->InputFeedbackSignal;
        feedback=signal.IsConnected() && signal->GetSize()?(*signal)(0,0)*membrane->FeedbackGain.GetData():0.;
        applySwitch(0.,feedback);
        return true;
    }
};

// Instantaneous relay. Only the soma receives feedback. On a threshold
// crossing, ask each real soma channel to finish the remainder of the
// interval with the new feedback. No extra UNet tick or synapse update.
class NPulseLTZoneMidpoint final : public NPulseLTZoneThreshold {
    bool high=false;
    struct Part {
        NPulseMembrane *membrane;
        NPulseChannelMidpoint *a,*b;
    };
public:
    UProperty<MDMatrix<double>,NPulseLTZoneMidpoint,ptOutput | ptPubState> SwitchOffset{"SwitchOffset",this};
    NPulseLTZoneMidpoint *New() override { return new NPulseLTZoneMidpoint; }
    bool CheckPulseOn() override {return high;}
    bool CheckPulseOff() override {return !high;}
protected:
    bool AReset() override {
        if(!NPulseLTZoneThreshold::AReset()) return false;
        high=false;
        SwitchOffset.Assign(1,2,-1.);
        return true;
    }
    bool ACalculate2() override {
        // Columns store separate on/off events, even for an entire
        // short pulse that occurs between two observations.
        SwitchOffset(0,0)=SwitchOffset(0,1)=-1.;
        if(!(Threshold.GetData()>ThresholdOff.GetData())) return false;
        const auto crossed=[&](double v){return high?v<ThresholdOff.GetData():v>=Threshold.GetData();};
        if(crossed(Potential.GetData())) {
            auto neuron=dynamic_pointer_cast<NPulseNeuron>(Owner);
            if(!neuron || !(TimeStep>0)) return false;
            std::vector<Part> body;
            for(size_t i=0;i<neuron->GetNumMembranes();++i) {
                auto p=neuron->GetMembrane(i);
                if(!p || !p->InputFeedbackSignal.IsConnected()) continue;
                if(p->GetNumChannels()!=2) return false;
                auto a=dynamic_cast<NPulseChannelMidpoint*>(p->GetChannel(0));
                auto b=dynamic_cast<NPulseChannelMidpoint*>(p->GetChannel(1));
                if(!a || !b) return false;
                body.push_back({p,a,b});
            }
            if(body.empty() || 2*body.size()!=Inputs->size() || NumChannelsInGroup.GetData()!=2) return false;
            const double scale=UseAveragePotential.GetData()?1./body.size():1.;
            const auto potential=[&](double f){
                double sum=0.;
                for(auto &p:body) sum+=p.a->beforeSwitch(f)+p.b->beforeSwitch(f);
                return sum*scale;
            };
            double begin=0.;
            for(int edge=0;edge<2;++edge) {
                double lo=begin,hi=crossed(potential(begin))?begin:1.;
                for(int j=0;j<32 && hi>lo;++j) {
                    const double mid=(lo+hi)*.5;
                    if(crossed(potential(mid))) hi=mid; else lo=mid;
                }
                high=!high;
                double sum=0.;
                for(auto &p:body) {
                    const double fb=high?PulseAmplitude.GetData()*p.membrane->FeedbackGain.GetData():0.;
                    const double value=p.a->applySwitch(hi,fb)+p.b->applySwitch(hi,fb);
                    p.membrane->SumPotential(0,0)=value;
                    p.membrane->Feedback=fb;
                    sum+=value;
                }
                SwitchOffset(0,high?0:1)=hi/TimeStep;
                NeuralPotential=sum*scale;
                Potential=NeuralPotential.GetData();
                if(!crossed(Potential.GetData())) break;
                // Two more transitions would exceed the two-column output.
                if(edge==1) return false;
                PulseFlag=high;
                if(high) AvgFrequencyCounter->push_back(GetTime().GetDoubleTime());
                begin=hi;
            }
        }
        return NPulseLTZoneThreshold::ACalculate2();
    }
};
} // namespace NMSDK
