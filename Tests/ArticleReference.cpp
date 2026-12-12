// Standalone tests. Build with C++17 or newer. Assertions stay active in Release.
#include "../Core/Article2022.h"
#include <iostream>
#include <stdexcept>
using namespace NMSDK::Article2022;
static void check(bool ok,const char *label) {
    if(!ok) throw std::runtime_error(label);
    std::cout << "PASS " << label << '\n';
}
int main() {
    Parameters p;
    Neuron a,b;
    p.Mode=1;
    double pulse=1.,zero=0.;
    check(a.reset(p),"init");
    for(int i=0;i<100;++i)a.step(1.e-5,&pulse,1);
    check(std::abs(a.rho()-(1.-std::exp(-1.)))<1.e-10,"secretion");
    for(int i=0;i<500;++i)a.step(1.e-5,&zero,1);
    check(std::abs(a.rho()-(1.-std::exp(-1.))*std::exp(-1.))<1.e-10,"decay");
    p.Nsyn=3;p.Ns=6;p.Nd=7;
    a.reset(p);
    p.SynapseSites={1,1,1};
    check(b.reset(p),"six soma, seven dendrite segments");
    double x[3];
    for(int i=0;i<1600;++i) {
        double u=(i<8 || (i>=40 && i<48))?1.:0.;
        x[0]=x[1]=x[2]=u;
        if(!a.step(.000125,&u,1) || !b.step(.000125,x,3) || std::abs(a.voltage()-b.voltage())>1.e-13)
            throw std::runtime_error("parallel synapses");
    }
    check(true,"separate and synchronous inputs, two pulses");
    p.SynapseSites={1,-2,10};
    b.reset(p);x[0]=0.;x[1]=1.;x[2]=0.;b.step(.000125,x,3);
    check(b.conductance(14)>0 && !b.conductance(0),"inhibitory address");
    check(!b.step(.000125,x,1),"incorrect input width rejected");
    p.SynapseSites={14,0,-1};
    check(!b.reset(p),"invalid sites rejected");
    p=Parameters{};p.MembraneCapacity=0;check(!a.reset(p),"zero capacitance rejected");
    p=Parameters{};p.ThresholdOff=p.ThresholdOn;check(!a.reset(p),"threshold order");
    p=Parameters{};p.Nd=0;p.UsePresynapticInhibition=true;
    a.reset(p);
    for(int i=0;i<100;++i)a.step(.00001,&pulse,1);
    check(std::abs(a.conductance(0)*2.e7-4*a.rho()*(1-a.rho()))<1e-12,"inhibition");
    p.InhibitionCoeff=.2;
    check(!a.reset(p),"scalar paper range retained");
    p.InhibitionCoeff=2;p.MaskInhibitionCoefficients={.2,2.};
    check(!a.reset(p),"mask count mismatch");
    p.Nsyn=2;p.SynapseSites={1,-1};
    check(a.reset(p),"N05 distinct mask coefficients");
    double pair[]={1.,1.};
    for(int i=0;i<100;++i)a.step(.00001,pair,2);
    check(std::abs(a.conductance(0)*2.e7-.8*a.rho()*(1-.2*a.rho()))<1e-12 &&
          a.conductance(1)==0.,"N05 return conductance clipped independently");
    p.MaskInhibitionCoefficients[0]=0.;
    check(!a.reset(p),"invalid mask rejected");
    p=Parameters{};p.Nd=1;p.Mode=1;p.MembraneCapacity=1e-7;
    a.reset(p);
    p.DendriteCapacity=1e-9;b.reset(p);
    for(int i=0;i<100;++i){a.step(.00001,&pulse,1);b.step(.00001,&pulse,1);}
    check(b.channel(0)>a.channel(0) && b.voltage()>a.voltage(),"N03 separate dendrite capacitance");
    p.DendriteCapacity=-1.;
    check(!b.reset(p),"negative dendrite capacitance rejected");
    p=Parameters{};p.Substeps=4;a.reset(p);
    p.Substeps=1;b.reset(p);
    a.step(.0005,&pulse,1);
    for(int i=0;i<4;++i)b.step(.000125,&pulse,1);
    check(std::abs(a.voltage()-b.voltage())<1.e-13,"substeps");
    p=Parameters{};p.Mode=2;p.EnableSpikeGeneration=false;
    a.reset(p);
    for(int i=0;i<100;++i)a.step(.0001,&zero,1);
    check(std::abs(a.voltage()+.07+.03*std::exp(-1.))<1.e-10,"IaF passive recovery");
    p=Parameters{};p.Mode=1;p.Nsyn=2;
    a.reset(p);
    for(int i=0;i<3000;++i)a.step(.0001,&pulse,1);
    check(std::abs(a.voltage()-.43)<1.e-10,"constant conductance asymptote");
    p=Parameters{};a.reset(p);
    int spikes=0;
    for(int i=0;i<1600;++i){
        a.step(.000125,i<8?&pulse:&zero,1);
        spikes+=a.eventCount;
    }
    check(spikes>0 && !a.level(),"relay feedback and recovery");
    p=Parameters{};p.Nd=3;p.ZeroInitialChannels=true;
    check(a.reset(p) && std::abs(a.voltage())<1.e-14 && !a.channel(0) && !a.channel(7),
          "zero initial ion contributions in dendrite and soma");
    spikes=0;
    for(int i=0;i<16000;++i) {
        if(!a.step(1./32000,&zero,1)) throw std::runtime_error("initial response");
        spikes+=a.eventCount;
    }
    check(spikes==5 && std::abs(a.voltage()+.07)<1.e-10,"SLX spontaneous startup and relaxation");
    p.UseInitialPotential=true;
    check(!a.reset(p),"reject conflicting initial conditions");
    p=Parameters{};p.Mode=2;p.ZeroInitialChannels=true;
    check(!a.reset(p),"IaF does not have two ionic states");
    p=Parameters{};p.ModelVariant=2;
    check(!a.reset(p),"N01 rejects a linear dendrite");
    p.Nd=4;p.PositiveRestPotential=100.;p.NegativeRestPotential=-100.;
    p.UseGeneratorInertia=true;p.UsePresynapticInhibition=true;
    p.SynapseResistance=p.MembraneResistance=p.FeedbackResistance=1.;
    p.MembraneCapacity=p.DissociationTC=.1;p.FeedbackCoefficient=100.;
    p.ThresholdOn=10.;p.ThresholdOff=0.;
    check(a.reset(p) && a.channel(0)==0 && a.channel(5)==0 && !a.generator(),"N01 zero integrator states");
    a.step(.00001,&zero,1);
    // u'=-(u+100)(1+|u+100|)/0.1 on the isolated negative branch.
    const double exact=1./(1.-100./101.*std::exp(-.0001))-101.;
    check(std::abs(a.channel(0)-exact)<1e-8 && a.channel(2)==a.channel(0)
        && std::abs(a.channel(1))<.001,"N01 nonlinear branch and delay");
    a.reset(p);spikes=0;
    for(int i=0;i<3200;++i){
        if(!a.step(.000125,i>=320 && i<328?&pulse:&zero,1))
            throw std::runtime_error("N01 integration");
        spikes+=a.eventCount;
    }
    check(spikes==8,"N01 SimpleNeuronTest, one pulse at 40 ms");
    p=Parameters{};p.ModelVariant=3;
    check(!a.reset(p),"reject missing N02 branches");
    p.Nd=4;p.Mode=1;p.Nsyn=2;p.SynapseSites={1,2};
    check(a.reset(p) && b.reset(p),"N02 symmetric topology");
    double left[]={1.,0.},right[]={0.,1.};
    for(int i=0;i<800;++i) {
        if(!a.step(.000125,left,2) || !b.step(.000125,right,2))
            throw std::runtime_error("N02 integration");
    }
    check(a.channel(0)>a.channel(1) && a.channel(1)==-1. &&
          a.channel(0)==b.channel(1) && a.voltage()==b.voltage() && a.voltage()>-.07,
          "N02 isolated tips and symmetric merge");
    p.DendriteFeedbackDepth=1;
    check(!a.reset(p),"reject feedback depth in a branching cell");
    p=Parameters{};p.Nd=3;p.ModelVariant=1;p.DendriteFeedbackDepth=4;
    check(!a.reset(p),"reject feedback beyond the distal tip");
    p.DendriteFeedbackDepth=0;p.SomaResistance=-1.;
    check(!a.reset(p),"reject negative soma resistance");
    p.SomaResistance=0.;p.AdditionalSomaNegativeOffset=-.01;
    check(!a.reset(p),"reject unused additional source");
    p.AdditionalSomaNegativeOffset=0.;
    p.NegativeRestPotential=-.99;p.PositiveRestPotential=1.;
    p.ThresholdOn=.001;p.ThresholdOff=0.;p.FeedbackResistance=1.e8;
    p.FeedbackCoefficient=1.7;p.UseGeneratorInertia=p.ZeroInitialChannels=true;
    auto autonomous=[&](){
        if(!a.reset(p)) throw std::runtime_error("pacemaker configuration");
        int count=0;
        for(int i=0;i<4000;++i) {
            if(!a.step(.000125,&zero,1)) throw std::runtime_error("pacemaker integration");
            count+=a.eventCount;
        }
        return count;
    };
    for(int count:{28,18,13,11}) {
        check(autonomous()==count,"N02 autonomous discharge count by feedback depth");
        ++p.DendriteFeedbackDepth;
    }
    p.DendriteFeedbackDepth=0;p.SomaResistance=1.e8;
    check(autonomous()==4,"N02 slow pacemaker");
    p.SomaResistance=0.;p.Ns=4;p.FeedbackCoefficient=.9;p.AdditionalSomaNegativeOffset=-.01;
    check(autonomous()==16,"N02 four soma sections with independent sources");
    p=Parameters{};p.ModelVariant=4;p.Mode=1;p.Nd=2;
    check(!a.reset(p),"N02 multistate requires zero integrator initialization");
    p.ZeroInitialChannels=true;p.PositiveRestPotential=1.;
    check(a.reset(p),"N02 multistate initialization");
    // Without synaptic input the positive components solve A'=1-B-A,
    // B'=1+A-B in units of RC. Both negative components have opposite sign.
    for(int i=0;i<1000;++i)
        if(!a.step(.00001,&zero,1)) throw std::runtime_error("multistate integration");
    check(std::abs(a.channel(3)-std::exp(-1.)*std::sin(1.))<1e-12 &&
          std::abs(a.channel(4)-(1.-std::exp(-1.)*std::cos(1.)))<1e-12 &&
          std::abs(a.voltage())<1.e-12,"N02 coupled ionic channels at t=RC");
    p.ModelVariant=5;
    check(!a.reset(p),"N02 electric coupling rejects extra compartments");
    p.Nd=0;
    check(a.reset(p) && b.reset(p),"N02 electric initialization");
    for(int i=0;i<1000;++i)
        if(!a.step(.00001,&zero,1,0.,1.) || !b.step(.00001,&zero,1))
            throw std::runtime_error("electric integration");
    check(std::abs(a.voltage()-.5*(1.-std::exp(-1.)))<1.e-12 &&
          std::abs(b.voltage())<1e-12,"N02 electric drive and zero input at t=RC");
    check(!a.step(.00001,&zero,1,NAN,0.),"reject nonfinite electric drive");
}
