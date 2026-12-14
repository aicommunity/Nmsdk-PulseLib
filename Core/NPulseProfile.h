#pragma once
#include "NPulseMidpoint.h"
#include "PulseProfile.h"

namespace NMSDK {
// CEUR 1452. Optional components for N05 with one binary
// synapse per active channel. The ordinary output remains available
// to the recorder. Only a profile channel reads the intrastep curve.
class NPulseSynapseProfile final : public NPulseSynapseEdges {
    bool prior=false;
    bool supported() const {
        return !UsePulseSignal.GetData() && PulseAmplitude.GetData()>0. && Resistance.GetData()>0. &&
            Weight.GetData()>=0. && (!UsePresynapticInhibition.GetData() ||
            (InhibitionCoeff.GetData()>0. && (InhibitionCoeff.GetData()<=1. || UseClippedInhibition.GetData())));
    }
public:
    PulseProfile curve;
    NPulseSynapseProfile *New() override {return new NPulseSynapseProfile;}
protected:
    bool ADefault() override {
        if(!NPulseSynapseEdges::ADefault())return false;
        // A prototype must accept its own defaults before XML overrides.
        UsePulseSignal=false;
        return true;
    }
    bool ABuild() override {
        if(!supported()) {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": expected binary levels, nonnegative weight and clipped inhibition for coefficient > 1");
            return false;
        }
        return NPulseSynapseEdges::ABuild();
    }
    bool AReset() override {
        prior=false;
        curve.count=0;
        return NPulseSynapseEdges::AReset();
    }
    bool ACalculate2() override {
        curve.count=0;
        if(!supported() || (Input.IsConnected() && Input->GetSize()!=1))return false;
        const double initial=PreOutput.GetData();
        if(!NPulseSynapseEdges::ACalculate2())return false;
        const bool timed=InputSwitchOffset.IsConnected();
        const double level=Input.IsConnected() && Input->GetSize()?(*Input)(0,0):0.;
        const bool high=level!=0.;
        const double coeff=UsePresynapticInhibition.GetData()?InhibitionCoeff.GetData():0.;
        if(high && level!=PulseAmplitude.GetData()) {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": expected zero or PulseAmplitude");
            return false;
        }
        const bool ok=curve.calculate(1./TimeStep,SecretionTC.GetData(),DissociationTC.GetData(),coeff,
            Weight.GetData()/Resistance.GetData(),initial,timed?prior:high,
            timed?(*InputSwitchOffset)(0,0):-1.,timed?(*InputSwitchOffset)(0,1):-1.);
        prior=high;
        return ok;
    }
};

class NPulseChannelProfile final : public NPulseChannelMidpoint {
    PulseProfile curve;
public:
    NPulseChannelProfile *New() override {return new NPulseChannelProfile;}
    double evolve(double a,double b,double value,double fb) const override {
        const double r=fb==0.?Resistance.GetData():FBResistance.GetData();
        return curve.evolve(a,b,value,right-fb,r,Capacity.GetData());
    }
protected:
    bool ACalculate2() override {
        std::vector<UCItem> sources;
        GetCItem("SynapticInputs",sources);
        auto s=sources.size()==1?dynamic_cast<NPulseSynapseProfile*>(sources[0].Item):nullptr;
        if(UpstreamSegment.GetData() || !s || !s->curve.count || s->curve.dt!=1./TimeStep ||
           ChannelInputs->size()!=1 || sources[0].Name!="Output") {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": expected a single profile synapse and a constant source");
            return false;
        }
        // Keep the exponent over a full tick in the resolved range for
        // either resistance. Disallow coarse grids in this optional mode.
        const auto validRate=[&](double r) {
            const double scale=1.+r*s->curve.scale;
            return r>0. && scale*scale<=.25*TimeStep*r*Capacity.GetData();
        };
        if(!validRate(Resistance.GetData()) || !validRate(FBResistance.GetData())) {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": decrease the integration step for the profile channel");
            return false;
        }
        curve=s->curve;
        return NPulseChannelMidpoint::ACalculate2();
    }
};
// Passive downstream compartment. The midpoint comes from its actual
// upstream channel, evaluated before the soma feedback switch.
class NPulseChannelCascade final : public NPulseChannelMidpoint {
    double midpoint=0.;
public:
    NPulseChannelCascade *New() override {return new NPulseChannelCascade;}
    double evolve(double a,double b,double value,double fb) const override {
        const double r=fb==0.?Resistance.GetData():FBResistance.GetData();
        const double h=(b-a)/(TimeStep*r*Capacity.GetData());
        const auto drive=[&](double u) {
            const double t=a+u*(b-a);
            const double d=left+t*(right-left)+4.*t*(1.-t)*(midpoint-.5*(left+right));
            return (d-fb)*std::exp(h*(u-1.));
        };
        constexpr double z=.28867513459481288225;
        return value*std::exp(-h)+.5*h*(drive(.5-z)+drive(.5+z));
    }
protected:
    bool ACalculate2() override {
        std::vector<UCItem> sources;
        GetCItem("ChannelInputs",sources);
        auto s=sources.size()==1?dynamic_cast<NPulseChannelMidpoint*>(sources[0].Item):nullptr;
        if(!UpstreamSegment.GetData() || !s || sources[0].Name!="Output") {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": expected one upstream midpoint channel");
            return false;
        }
        for(const auto &q:SynapticInputs.GetData()) if(q.GetSize() && q.Data[0]!=0.) {
            LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": cascade requires a passive compartment");
            return false;
        }
        midpoint=s->beforeSwitch(.5);
        return NPulseChannelMidpoint::ACalculate2();
    }
};

// Integrate the actual trajectory of the soma up to the trial relay time.
class NPulseLTZoneProfile final : public NPulseLTZoneMidpoint {
    std::vector<NPulseChannelMidpoint*> inputs;
public:
    NPulseLTZoneProfile *New() override {return new NPulseLTZoneProfile;}
protected:
    double filtered(double fraction,double,double x1,double z0,double offset) const override {
        if(TimeConstant.GetData()==0.)return x1;
        if(fraction==0.)return z0;
        const double r=fraction/TimeStep/TimeConstant.GetData();
        constexpr double nodes[]={.06943184420297371,.33000947820757187,.6699905217924281,.9305681557970262};
        constexpr double weights[]={.17392742256872693,.32607257743127305,.32607257743127305,.17392742256872693};
        double sum=0.;
        for(int i=0;i<4;i++) {
            double v=0.;
            for(auto p:inputs)v+=p->beforeSwitch(offset+fraction*nodes[i]);
            sum+=weights[i]*v*std::exp(r*(nodes[i]-1.));
        }
        if(UseAveragePotential.GetData())sum*=2./inputs.size();
        return z0*std::exp(-r)+r*sum;
    }
    bool ACalculate2() override {
        std::vector<UCItem> sources;
        GetCItem("Inputs",sources);
        inputs.clear();
        for(auto &src:sources) {
            auto c=dynamic_cast<NPulseChannelMidpoint*>(src.Item);
            if(!c || src.Name!="Output")return false;
            inputs.push_back(c);
        }
        if(inputs.empty() || inputs.size()%2 || NumChannelsInGroup.GetData()!=2)return false;
        const bool ok=NPulseLTZoneMidpoint::ACalculate2();
        inputs.clear();
        return ok;
    }
};
} // namespace NMSDK
