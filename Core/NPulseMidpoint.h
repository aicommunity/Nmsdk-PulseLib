#pragma once
#include "NConstGenerator.h"
#include "NPulseSynapse.h"
#include "NPulseChannel.h"
#include "NPulseMembrane.h"
#include "NPulseNeuron.h"
#include "V01Response.h"
#include "SynapseInterval.h"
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
class NPulseSynapseMidpoint : public NPulseSynapse {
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

// Optional timing from a presynaptic relay. The level and both timestamps
// must come from the same source tick. Existing model order is unchanged.
class NPulseSynapseEdges : public NPulseSynapseMidpoint {
    bool wasHigh=false;
    bool valid() const {
        return !InputSwitchOffset.IsConnected() ||
            (!UsePulseSignal.GetData() && PulseAmplitude.GetData()>0. && Resistance.GetData()>0. &&
             (!UsePresynapticInhibition.GetData() || (InhibitionCoeff.GetData()>0. &&
              (InhibitionCoeff.GetData()<=1. || UseClippedInhibition.GetData()))));
    }
public:
    UProperty<MDMatrix<double>,NPulseSynapseEdges,ptInput | ptPubState> InputSwitchOffset{"InputSwitchOffset",this};
    UProperty<bool,NPulseSynapseEdges,ptPubParameter> UseMeanConductance{"UseMeanConductance",this};
    NPulseSynapseEdges *New() override { return new NPulseSynapseEdges; }
protected:
    bool ADefault() override {
        if(!NPulseSynapseMidpoint::ADefault()) return false;
        UseMeanConductance=false;
        return true;
    }
    bool ABuild() override {
        if(!valid()) {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": expected binary input and clipped inhibition for coefficient > 1");
            return false;
        }
        return NPulseSynapseMidpoint::ABuild();
    }
    bool AReset() override {
        wasHigh=false;
        return NPulseSynapseMidpoint::AReset();
    }
    bool ACalculate2() override {
        if(!InputSwitchOffset.IsConnected()) return NPulseSynapseMidpoint::ACalculate2();
        if(!valid() || TimeStep<=0 || !Input.IsConnected() || Input->GetSize()!=1 ||
           InputSwitchOffset->GetRows()!=1 || InputSwitchOffset->GetCols()!=2) return false;
        const double level=(*Input)(0,0);
        const bool high=level!=0.;
        if(high && level!=PulseAmplitude.GetData()) return false;
        SynapseInterval response;
        if(!response.calculate(1./TimeStep,SecretionTC.GetData(),DissociationTC.GetData(),
            UsePresynapticInhibition.GetData()?InhibitionCoeff.GetData():0.,wasHigh,high,
            (*InputSwitchOffset)(0,0),(*InputSwitchOffset)(0,1),PreOutput.GetData())) {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": inconsistent presynaptic level or edge times");
            return false;
        }
        // Keep the stock activity counters. The common calculation applies
        // Weight exactly once after this method returns.
        if(!NPulseSynapseMidpoint::ACalculate2()) return false;
        PreOutput=response.rho;
        Output(0,0)=(UseMeanConductance.GetData()?response.mean:response.middle)/Resistance.GetData();
        wasHigh=high;
        return true;
    }
};

// Zero-valued ionic integrators. A constant source is available throughout
// the interval. For a preceding compartment interpolate its two endpoints.
class NPulseChannelMidpoint : public NPulseChannel {
protected:
    double begin=0.,start=0.,left=0.,right=0.,g=0.,feedback=0.;
public:
    UProperty<bool,NPulseChannelMidpoint,ptPubParameter> UpstreamSegment{"UpstreamSegment",this};
    NPulseChannelMidpoint *New() override { return new NPulseChannelMidpoint; }
    virtual double evolve(double a,double b,double value,double fb) const {
        const double r=fb==0.?Resistance.GetData():FBResistance.GetData();
        const double target=(left+.5*(a+b)*(right-left)-fb)/(1.+g*r);
        // The stock channel divides by Ti=C/(g+1/R) and multiplies
        // the state by (1+gR) in the numerator as well.
        const double ratio=(b-a)*(1.+g*r)*(g+1./r)/(TimeStep*Capacity.GetData());
        return value+(value-target)*std::expm1(-ratio);
    }
    double beforeSwitch(double fraction) const { return evolve(begin,fraction,start,feedback); }
    virtual double applySwitch(double fraction,double fb) {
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

// NPulseChannel resistance selection (389e5e2f) with midpoint conductance.
// Freeze the selected resistance on each interval between feedback events.
class NPulseChannelRestMidpoint final : public NPulseChannelMidpoint {
    bool validRest() const {
        return RestingResistance.GetData()>0. && std::isfinite(RestingResistance.GetData());
    }
    double step(double a,double b,double value,double fb,double *tau) const {
        const double input=left+.5*(a+b)*(right-left)-fb;
        const double type=Type.GetData();
        const bool restoring=(value<input && type==1.) || (value>input && type==-1.);
        const double r=std::abs(fb)>=1.e-3 ? FBResistance.GetData() :
            (restoring ? RestingResistance.GetData() : Resistance.GetData());
        const double rate=g+1./r;
        if(tau) *tau=Capacity.GetData()/rate;
        const double scale=1.+g*r;
        const double ratio=(b-a)*scale*rate/(TimeStep*Capacity.GetData());
        return value+(value-input/scale)*std::expm1(-ratio);
    }
protected:
    bool ABuild() override {
        return validRest() && NPulseChannel::ABuild();
    }
    bool ACalculate2() override {
        return validRest() && NPulseChannelMidpoint::ACalculate2();
    }
public:
    NPulseChannelRestMidpoint *New() override { return new NPulseChannelRestMidpoint; }
    double evolve(double a,double b,double value,double fb) const override {
        return step(a,b,value,fb,nullptr);
    }
    double applySwitch(double fraction,double fb) override {
        start=beforeSwitch(fraction);
        begin=fraction;
        feedback=fb;
        double tau;
        const double end=step(begin,1.,start,feedback,&tau);
        Output(0,0)=end;
        TimeConstant=tau;
        return end;
    }
};

// N01 uses a nonlinear time constant. Use the same wiring and event
// subdivision but retain the native, unshifted +100 / -100 source scale.
class NPulseChannelV01Midpoint final : public NPulseChannelMidpoint {
public:
    NPulseChannelV01Midpoint *New() override { return new NPulseChannelV01Midpoint; }
    double evolve(double a,double b,double value,double fb) const override {
        const double v=left+.5*(a+b)*(right-left)-fb;
        const double r=Resistance.GetData();
        const double scale=1.+g*r;
        return V01Response(value,v,v/scale,(b-a)*scale*scale/(TimeStep*r*Capacity.GetData()));
    }
    double applySwitch(double fraction,double fb) override {
        const double end=NPulseChannelMidpoint::applySwitch(fraction,fb);
        TimeConstant=Capacity.GetData()/((1./Resistance.GetData()+g)*(1.+std::abs(end-(right-fb))));
        return end;
    }
};

// Relay with optional first-order filter. Use actual generator inputs to distinguish soma from feedback-only branches. On a threshold
// crossing, ask each real soma channel to finish the remainder of the
// interval with the new feedback. No extra UNet tick or synapse update.
class NPulseLTZoneMidpoint : public NPulseLTZoneThreshold {
    bool high=false;
    double previousBody=0.;
    bool validFilter() const {
        return TimeConstant.GetData()>=0. && std::isfinite(TimeConstant.GetData());
    }
    // Exact first-order response to linear drive over a fraction of a tick.
protected:
    virtual double filtered(double fraction,double x0,double x1,double z0,double /*offset*/=0.) const {
        if(TimeConstant.GetData()==0.) return x1;
        if(fraction==0.) return z0;
        const double r=fraction/TimeStep/TimeConstant.GetData();
        const double a=-std::expm1(-r);
        const double b=r<1.e-4?r*(.5-r*(1./6.-r/24.)):1.-a/r;
        return z0+(x0-z0)*a+(x1-x0)*b;
    }
    struct Part {
        NPulseMembrane *membrane;
        NPulseChannelMidpoint *a,*b;
    };
public:
    UProperty<double,NPulseLTZoneMidpoint,ptPubParameter> TimeConstant{"TimeConstant",this};
    UProperty<MDMatrix<double>,NPulseLTZoneMidpoint,ptOutput | ptPubState> SwitchOffset{"SwitchOffset",this};
    NPulseLTZoneMidpoint *New() override { return new NPulseLTZoneMidpoint; }
    bool CheckPulseOn() override {return high;}
    bool CheckPulseOff() override {return !high;}
protected:
    bool ADefault() override {
        if(!NPulseLTZoneThreshold::ADefault()) return false;
        TimeConstant=0.;
        return true;
    }
    bool ABuild() override {
        return validFilter() && NPulseLTZoneThreshold::ABuild();
    }
    bool AReset() override {
        if(!validFilter() || !NPulseLTZoneThreshold::AReset()) return false;
        previousBody=0.;
        high=false;
        SwitchOffset.Assign(1,2,-1.);
        return true;
    }
    bool ACalculate2() override {
        // Columns store separate on/off events, even for an entire
        // short pulse that occurs between two observations.
        SwitchOffset(0,0)=SwitchOffset(0,1)=-1.;
        if(!(Threshold.GetData()>ThresholdOff.GetData() && TimeStep>0) || !validFilter()) return false;
        double x0=previousBody,z0=PrePotential.GetData();
        Potential=filtered(1.,x0,NeuralPotential.GetData(),z0);
        const auto crossed=[&](double v){return high?v<ThresholdOff.GetData():v>=Threshold.GetData();};
        if(crossed(Potential.GetData())) {
            auto neuron=dynamic_pointer_cast<NPulseNeuron>(Owner);
            if(!neuron || !(TimeStep>0)) return false;
            std::vector<Part> body,branches;
            std::vector<UCItem> sources;
            GetCItem("Inputs",sources);
            auto drivesRelay=[&](NPulseChannelMidpoint *channel) {
                for(const auto &src:sources) if(src.Item==channel) return true;
                return false;
            };
            for(size_t i=0;i<neuron->GetNumMembranes();++i) {
                auto p=neuron->GetMembrane(i);
                if(!p || !p->InputFeedbackSignal.IsConnected()) continue;
                if(p->GetNumChannels()!=2) return false;
                auto a=dynamic_cast<NPulseChannelMidpoint*>(p->GetChannel(0));
                auto b=dynamic_cast<NPulseChannelMidpoint*>(p->GetChannel(1));
                if(!a || !b) return false;
                const bool soma=drivesRelay(a);
                if(soma!=drivesRelay(b)) return false;
                (soma?body:branches).push_back({p,a,b});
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
                const auto drive=[&](double f){return filtered(f-begin,x0,potential(f),z0,begin);};
                double lo=begin,hi=crossed(drive(begin))?begin:1.;
                for(int j=0;j<32 && hi>lo;++j) {
                    const double mid=(lo+hi)*.5;
                    if(crossed(drive(mid))) hi=mid; else lo=mid;
                }
                z0=drive(hi);
                x0=potential(hi);
                high=!high;
                double sum=0.;
                const auto update=[&](Part &p) {
                    const double fb=high?PulseAmplitude.GetData()*p.membrane->FeedbackGain.GetData():0.;
                    const double value=p.a->applySwitch(hi,fb)+p.b->applySwitch(hi,fb);
                    p.membrane->SumPotential(0,0)=value;
                    p.membrane->Feedback=fb;
                    return value;
                };
                for(auto &p:body) sum+=update(p);
                for(auto &p:branches) update(p);
                SwitchOffset(0,high?0:1)=hi/TimeStep;
                NeuralPotential=sum*scale;
                Potential=filtered(1.-hi,x0,NeuralPotential.GetData(),z0,hi);
                if(!crossed(Potential.GetData())) break;
                // Two more transitions would exceed the two-column output.
                if(edge==1) return false;
                PulseFlag=high;
                if(high) AvgFrequencyCounter->push_back(GetTime().GetDoubleTime());
                begin=hi;
            }
        }
        previousBody=NeuralPotential.GetData();
        PrePotential=Potential.GetData();
        return NPulseLTZoneThreshold::ACalculate2();
    }
};
} // namespace NMSDK
