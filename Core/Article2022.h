#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// Standalone reference (dimensionless CSNM potential) for the single-chain experiments. No Rdk objects,
// global state, or calls to PulseLib's channel/synapse implementations.
namespace NMSDK::Article2022 {
struct Parameters {
    int Ns=1, Nd=0, Nsyn=1, Mode=0, ModelVariant=0, IntegrationMethod=0, Substeps=1;
    bool UseAveragePotential=true, UsePresynapticInhibition=false, UseGeneratorInertia=false;
    bool EnableSpikeGeneration=true, UseInitialPotential=false, LocateEvents=true;
    bool ZeroInitialChannels=false, LocateConductanceCuts=false;
    double Gain=1., SecretionTC=.001, DissociationTC=.005, SynapseResistance=2e7;
    double SynapseEMF=-.07, SynapseWeight=1., InhibitionCoeff=1., PulseAmplitude=1.;
    double MembraneResistance=1e7, FeedbackResistance=1e7, MembraneCapacity=1e-9;
    double PositiveRestPotential=.93, NegativeRestPotential=-1., InitialPotential=-.07;
    double ThresholdOn=-.055, ThresholdOff=-.1, GeneratorTimeConstant=.005;
    double FeedbackCoefficient=2., OutputAmplitude=1.;
    double IaFTauM=.01, IaFCm=250e-12, IaFRestPotential=-.07, IaFResetPotential=-.1;
    double IaFThreshold=-.055, IaFRestCurrent=0.;
    // Empty = Nsyn identical synchronous inputs. Otherwise one signed address
    // per input. 1..Nd run from tip towards soma, Nd+1..Nd+Ns are soma.
    // Negative addresses excite the opposing (positive) ionic mechanism.
    std::vector<int> SynapseSites;
    // Explicit NeuroMatlab mask overrides, e.g. N05 uses 0.2 on the motor
    // input. The scalar paper parameter retains its lower bound of 0.5.
    std::vector<double> MaskInhibitionCoefficients;
    double DendriteCapacity=0.; // zero inherits MembraneCapacity
    // N02 Pacemaker Cells: count from the soma towards the tip.
    int DendriteFeedbackDepth=0;
    double SomaResistance=0., AdditionalSomaNegativeOffset=0.;
    double resistance(int i) const {
        return i>=Nd && SomaResistance>0 ? SomaResistance : MembraneResistance;
    }
    double capacity(int i) const {
        return i<Nd && DendriteCapacity>0 ? DendriteCapacity : MembraneCapacity;
    }

    const char *error() const {
        if(Ns<1 || Nd<0 || Nsyn<1 || Ns>65536 || Nd>65536 || Nsyn>65536)
            return "invalid Ns, Nd or Nsyn";
        if(Mode<0 || Mode>3 || ModelVariant<0 || ModelVariant>5 ||
           IntegrationMethod<0 || IntegrationMethod>1 || Substeps<1 || Substeps>65536)
            return "invalid mode, numerical method or substeps";
        if(LocateConductanceCuts && (IntegrationMethod!=0 || !LocateEvents))
            return "conductance cuts require RK4 with event location";
        if(ModelVariant==5 && (Ns!=1 || Nd>1 || Mode>1 || !ZeroInitialChannels))
            return "N02 electric coupling requires one soma, zero or one dendrite and zero ionic integrators";
        if(ModelVariant==4 && (Ns!=1 || Nd!=2 || Mode>1 || !ZeroInitialChannels))
            return "N02 multistate membrane requires two coupled sections, one soma and zero ionic integrators";
        if(ModelVariant==3 && (Nd!=4 || Ns!=1 || Mode>1))
            return "N02 branching cell requires four dendritic sections, one soma and mode 0 or 1";
        if(ModelVariant==2 && (Nd!=4 || Ns>2 || Mode>1))
            return "N01 v0.1 requires four dendritic sections, one or two soma sections and mode 0 or 1";
        if(ZeroInitialChannels && (Mode==2 || UseInitialPotential))
            return "zero channel initialization requires a segmented cell without an explicit initial potential";
        if(Mode==2 && (Ns!=1 || Nd!=0)) return "IaF requires Ns=1, Nd=0";
        if(!SynapseSites.empty() && SynapseSites.size()!=size_t(Nsyn)) return "SynapseSites size must equal Nsyn";
        if(!std::isfinite(DendriteCapacity) || DendriteCapacity<0) return "invalid dendrite capacitance";
        if(DendriteFeedbackDepth<0 || DendriteFeedbackDepth>Nd || (DendriteFeedbackDepth && ModelVariant>=2))
            return "feedback depth must select proximal sections of a linear dendrite";
        if(!std::isfinite(SomaResistance) || SomaResistance<0 || !std::isfinite(AdditionalSomaNegativeOffset)
           || (Ns==1 && AdditionalSomaNegativeOffset!=0) || (Mode==2 && SomaResistance!=0))
            return "invalid soma resistance or additional soma source";
        if(!MaskInhibitionCoefficients.empty()) {
            if(!UsePresynapticInhibition || MaskInhibitionCoefficients.size()!=size_t(Nsyn)
               || (Nsyn>1 && SynapseSites.empty()))
                return "mask coefficients require inhibition and one explicit site per input";
            for(double k:MaskInhibitionCoefficients)
                if(!std::isfinite(k) || k<=0) return "invalid mask inhibition coefficient";
        }
        for(int i:SynapseSites)
            if(!i || i>Ns+Nd || i<-(Ns+Nd)) return "invalid synapse address";
        for(double x:{SecretionTC,DissociationTC,SynapseResistance,PulseAmplitude,MembraneResistance,
                      FeedbackResistance,MembraneCapacity,GeneratorTimeConstant,OutputAmplitude,IaFTauM,IaFCm})
            if(!std::isfinite(x) || x<=0) return "time constants, capacitances, amplitudes and resistances must be positive";
        for(double x:{Gain,SynapseEMF,SynapseWeight,InhibitionCoeff,PositiveRestPotential,
                      NegativeRestPotential,InitialPotential,ThresholdOn,ThresholdOff,FeedbackCoefficient,
                      IaFRestPotential,IaFResetPotential,IaFThreshold,IaFRestCurrent})
            if(!std::isfinite(x)) return "nonfinite parameter";
        if(Gain<0 || SynapseWeight<0 || FeedbackCoefficient<0 ||
           (UsePresynapticInhibition && InhibitionCoeff<.5)) return "invalid gain, weight or inhibition coefficient";
        if(ThresholdOn<=ThresholdOff || IaFThreshold<=IaFResetPotential) return "invalid threshold ordering";
        return nullptr;
    }
};

class Neuron {
    using State=std::vector<double>;
    Parameters p;
    // Negative and positive channel deviations, transmitter fractions, relay filter.
    int n=0, m=0;
    State y,work,k1,k2,k3,k4,next,g,cuts;
    // At fixed input rho tends exponentially to u. For ksi>1 the
    // clipped conductance changes derivative at rho=1/ksi. Each site
    // can reach this boundary at most once in the current substep.
    void locateCuts(double span,const double *input) {
        cuts.clear();
        if(!p.LocateConductanceCuts || !p.UsePresynapticInhibition) return;
        for(int i=0;i<m;++i) {
            double k=p.MaskInhibitionCoefficients.empty()?p.InhibitionCoeff:p.MaskInhibitionCoefficients[i];
            if(k<=1.) continue;
            double target=1./k,q=rho(i),u=input[i]/p.PulseAmplitude;
            if(!((q<target && u>target) || (q>target && u<target))) continue;
            double h=(u>0.?p.SecretionTC:p.DissociationTC)*std::log((q-u)/(target-u));
            if(h>0. && h<span) cuts.push_back(h);
        }
        std::sort(cuts.begin(),cuts.end());
    }
    bool firing=false;
    double rest=0.;
    double electric[2]={0.,0.};
    double voltage(const State &s) const {
        if(p.Mode==2) return rest+s[0];
        double sum=0;
        for(int i=p.Nd;i<n;++i) sum+=s[i]+s[i+n];
        return (p.UseAveragePotential?rest:rest*p.Ns)+sum/(p.UseAveragePotential?p.Ns:1);
    }
    double drive(const State &s) const {
        return p.Mode!=2 && p.UseGeneratorInertia ? s.back() : voltage(s);
    }
    void conductances(const State &s) {
        std::fill(g.begin(),g.end(),0.);
        for(int i=0;i<m;++i) {
            double r=s[2*n+i];
            if(p.UsePresynapticInhibition) {
                double k=p.MaskInhibitionCoefficients.empty()?p.InhibitionCoeff:p.MaskInhibitionCoefficients[i];
                r=std::max(0.,4*k*r*(1-k*r));
            }
            int site=p.SynapseSites.empty()?1:p.SynapseSites[i];
            g[std::abs(site)-1+(site<0?n:0)]+=p.Gain*p.SynapseWeight*(p.SynapseSites.empty()?p.Nsyn:1)*r/p.SynapseResistance;
        }
    }
    void rate(const State &s, const double *input, State &f) {
        for(int i=0;i<m;++i)
            f[2*n+i]=(input[i]/p.PulseAmplitude-s[2*n+i])/(input[i]>0?p.SecretionTC:p.DissociationTC);
        conductances(s);
        if(p.Mode==2) {
            f[0]=-s[0]/p.IaFTauM+(p.IaFRestCurrent-p.SynapseEMF*(g[0]-g[1]))/p.IaFCm;
            f[1]=0;
            f.back()=0;
            return;
        }
        // Eq. (6), Bakhshiev & Demcheva, 2022. Only the first soma segment
        // receives the chain. Recharge acts on BOTH mechanisms of every soma.
        for(int j=0;j<2;++j) for(int i=0;i<n;++i) {
            const int a=j*n+i;
            const bool recharge=firing && i>=p.Nd-p.DendriteFeedbackDepth;
            double R=recharge && p.ModelVariant!=2?p.FeedbackResistance:p.resistance(i);
            double v0=j?p.PositiveRestPotential:p.NegativeRestPotential;
            double target=(i>0 && i<=p.Nd)?s[a-1]:0.;
            if(p.ModelVariant==2) {
                // N01 has a long branch 0->1 and a short branch 2. Their
                // arithmetic mean drives 3, then the first soma section 4.
                if(i==2) target=0.;
                if(i==3) target=.5*(s[a-1]+s[a-2]);
            }
            if(p.ModelVariant==3) {
                // N02 / Branching Dendrites Cell: two independent tips
                // 0,1 drive the shared section 2, then 3 and the soma 4.
                if(i==1) target=0.;
                if(i==2) target=.5*(s[a-1]+s[a-2]);
            }
            if(p.ModelVariant==4) {
                // N02 Multistate Membrane. A receives the opposite channel
                // of B. B receives the like channel of A. Both also receive
                // their own constant source. Soma receives the pair mean.
                if(i==0) target=s[(1-j)*n+1]+(j?p.NegativeRestPotential:p.PositiveRestPotential);
                if(i==1) target=s[j*n]+v0;
                if(i==2) target=.5*(s[j*n]+s[j*n+1]);
            }
            if(p.ModelVariant==5 && i==0) target=.5*(electric[j]-v0);
            if(j==0 && i>p.Nd) target=p.AdditionalSomaNegativeOffset;
            if(recharge) target-=p.FeedbackCoefficient*p.OutputAmplitude;
            const double b=g[a]*R;
            f[a]=(target-b*v0-(1+b)*s[a])*(1+b)/(R*p.capacity(i));
            if(p.ModelVariant==2) f[a]*=1.+std::abs(s[a]-target);
        }
        f.back()=p.UseGeneratorInertia?(voltage(s)-s.back())/p.GeneratorTimeConstant:0.;
    }
    void advance(double h,const double *input) {
        auto shifted=[&](const State &f,double dh) {
            for(size_t i=0;i<y.size();++i) work[i]=y[i]+dh*f[i];
        };
        rate(y,input,k1);
        if(p.IntegrationMethod==1) {
            for(size_t i=0;i<y.size();++i) next[i]=y[i]+h*k1[i];
            return;
        }
        shifted(k1,h*.5);rate(work,input,k2);
        shifted(k2,h*.5);rate(work,input,k3);
        shifted(k3,h);rate(work,input,k4);
        for(size_t i=0;i<y.size();++i) next[i]=y[i]+h*(k1[i]+2*k2[i]+2*k3[i]+k4[i])/6;
    }
public:
    double first=-1,firstOff=-1;
    int eventCount=0;
    bool reset(const Parameters &cfg) {
        if(cfg.error()) return false;
        p=cfg;
        n=p.Ns+p.Nd;
        m=p.SynapseSites.empty()?1:p.Nsyn;
        y.assign(2*n+m+1,0.);
        work=k1=k2=k3=k4=next=y;
        g.assign(2*n,0.);
        rest=p.Mode==2?p.IaFRestPotential:p.PositiveRestPotential+p.NegativeRestPotential;
        // Exact nominal baseline for the published legacy pair of contributions.
        if(p.Mode!=2 && p.PositiveRestPotential==.93 && p.NegativeRestPotential==-1.) rest=-.07;
        double init=p.UseInitialPotential?p.InitialPotential:
            p.Mode==2?p.IaFResetPotential:p.Mode==3?p.ThresholdOff:rest;
        if(p.ModelVariant==2 || p.ZeroInitialChannels) {
            // NeuroMatlab initializes each ionic integrator at zero.
            for(int i=0;i<n;++i) {
                y[i]=-p.NegativeRestPotential;
                y[n+i]=-p.PositiveRestPotential;
            }
            if(p.UseInitialPotential)
                for(int i=p.Nd;i<n;++i) y[i]+=init;
        } else for(int i=p.Nd;i<n;++i)
            y[i]=init-rest+(!p.UseInitialPotential && p.Mode!=3 && i>p.Nd?p.AdditionalSomaNegativeOffset:0.);
        y.back()=p.ModelVariant!=0?0.:voltage(y);
        firing=false;first=firstOff=-1;eventCount=0;
        return true;
    }
    int inputs() const {return m;}
    double voltage() const {return voltage(y);}
    double generator() const {return drive(y);}
    double level() const {return (p.Mode==2?eventCount>0:firing)?p.OutputAmplitude:0.;}
    double rho(int i=0) const {return y[2*n+i];}
    double channel(int i) const {
        return y[i]+(i<n?p.NegativeRestPotential:p.PositiveRestPotential);
    }
    double conductance(int i) const {return g[i];}
    bool step(double dt,const double *input,int width,double negative=0.,double positive=0.) {
        if(!std::isfinite(negative) || !std::isfinite(positive)) return false;
        if(p.ModelVariant!=5 && (negative!=0. || positive!=0.)) return false;
        electric[0]=negative;electric[1]=positive;
        if(m==0 || !input || width!=m || !std::isfinite(dt) || dt<=0) return false;
        for(int i=0;i<m;++i)if(!std::isfinite(input[i]) || input[i]<0 || input[i]>p.PulseAmplitude) return false;
        first=firstOff=-1;eventCount=0;
        for(int sub=0;sub<p.Substeps;++sub) {
            double t=0,span=dt/p.Substeps;
            locateCuts(span,input);
            size_t index=0;
            int switches=0;
            while(t<span) {
                while(index<cuts.size() && cuts[index]<=t) ++index;
                const double end=index<cuts.size()?cuts[index]:span;
                double lo=0,hi=end-t;
                advance(hi,input);
                auto crossed=[&] {
                    return firing?drive(next)<=p.ThresholdOff:drive(next)>=(p.Mode==2?p.IaFThreshold:p.ThresholdOn);
                };
                if(p.Mode==1 || !p.EnableSpikeGeneration || !crossed()) {
                    y.swap(next);
                    t=end;
                    continue;
                }
                if(++switches>256) return false;
                if(p.LocateEvents) {
                    for(int j=0;j<32;++j) {
                        double mid=(lo+hi)*.5;advance(mid,input);
                        if(crossed()) hi=mid; else lo=mid;
                    }
                    advance(hi,input);
                }
                y.swap(next);t+=hi;
                if(!firing) {
                    if(first<0) first=sub*span+t;
                    ++eventCount;
                } else if(firstOff<0.) firstOff=sub*span+t;
                if(p.Mode==2)y[0]=p.IaFResetPotential-rest;
                else firing=!firing;
            }
        }
        for(double v:y)if(!std::isfinite(v))return false;
        conductances(y);
        return true;
    }
};
} // namespace NMSDK::Article2022
