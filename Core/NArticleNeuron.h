#pragma once
#include "../../../Rdk/Deploy/Include/rdk.h"
#include "Article2022.h"

namespace NMSDK {
using namespace RDK;

// CSNM potential is dimensionless. Physical inputs use SI units. Published settings are ordinary editable
// properties. A change invalidates the previous integration state.
class NArticleNeuron final : public UNet {
    Article2022::Neuron cell;
    Article2022::Parameters active;
    bool configured=false;

    template<class T> bool changed(const T &) {
        configured=false;
        Ready=false;
        ConfigurationValid=false;
        return true;
    }
    // Keep the published widths on failure. Never allocate from rejected dimensions.
    static void clearRow(MDMatrix<double> &row) {
        if(row.GetRows()==1)
            for(int i=0;i<row.GetCols();++i) row(0,i)=0.;
    }
    bool fail(const char *reason) {
        Ready=false;
        configured=false;
        ConfigurationValid=false;
        Output.Assign(1,3,0.);
        Output(0,2)=-1;
        NegativeOutput.Assign(1,1,0.);
        PositiveOutput.Assign(1,1,0.);
        Signal.Assign(1,1,0.);
        SwitchOffset.Assign(1,2,-1.);
        GeneratorTrace.Assign(1,1,0.);
        clearRow(*Channels);
        clearRow(*Transmitter);
        clearRow(*Conductance);
        GeneratorPotential=0.;
        EventCount=0;
        MembraneTau=0.;
        DendriteTau=0.;
        LogMessageEx(RDK_EX_ERROR,__FUNCTION__,GetFullName()+": "+reason);
        return false;
    }
public:
    UProperty<int,NArticleNeuron,ptPubParameter> Ns{"Ns",this,&NArticleNeuron::changed<int>};
    UProperty<int,NArticleNeuron,ptPubParameter> Nd{"Nd",this,&NArticleNeuron::changed<int>};
    UProperty<int,NArticleNeuron,ptPubParameter> Nsyn{"Nsyn",this,&NArticleNeuron::changed<int>};
    UProperty<int,NArticleNeuron,ptPubParameter> Mode{"Mode",this,&NArticleNeuron::changed<int>};
    UProperty<int,NArticleNeuron,ptPubParameter> ModelVariant{"ModelVariant",this,&NArticleNeuron::changed<int>};
    UProperty<int,NArticleNeuron,ptPubParameter> IntegrationMethod{"IntegrationMethod",this,&NArticleNeuron::changed<int>};
    UProperty<int,NArticleNeuron,ptPubParameter> Substeps{"Substeps",this,&NArticleNeuron::changed<int>};
    UProperty<bool,NArticleNeuron,ptPubParameter> UseAveragePotential{"UseAveragePotential",this,&NArticleNeuron::changed<bool>};
    UProperty<bool,NArticleNeuron,ptPubParameter> UsePresynapticInhibition{"UsePresynapticInhibition",this,&NArticleNeuron::changed<bool>};
    UProperty<bool,NArticleNeuron,ptPubParameter> UseGeneratorInertia{"UseGeneratorInertia",this,&NArticleNeuron::changed<bool>};
    UProperty<bool,NArticleNeuron,ptPubParameter> EnableSpikeGeneration{"EnableSpikeGeneration",this,&NArticleNeuron::changed<bool>};
    UProperty<bool,NArticleNeuron,ptPubParameter> ZeroInitialChannels{"ZeroInitialChannels",this,&NArticleNeuron::changed<bool>};
    UProperty<bool,NArticleNeuron,ptPubParameter> UseInitialPotential{"UseInitialPotential",this,&NArticleNeuron::changed<bool>};
    UProperty<bool,NArticleNeuron,ptPubParameter> LocateConductanceCuts{"LocateConductanceCuts",this,&NArticleNeuron::changed<bool>};
    UProperty<bool,NArticleNeuron,ptPubParameter> LocateEvents{"LocateEvents",this,&NArticleNeuron::changed<bool>};
    UProperty<double,NArticleNeuron,ptPubParameter> Gain{"Gain",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> SecretionTC{"SecretionTC",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> DissociationTC{"DissociationTC",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> SynapseResistance{"SynapseResistance",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> SynapseEMF{"SynapseEMF",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> SynapseWeight{"SynapseWeight",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> InhibitionCoeff{"InhibitionCoeff",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> PulseAmplitude{"PulseAmplitude",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> MembraneResistance{"MembraneResistance",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> FeedbackResistance{"FeedbackResistance",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> MembraneCapacity{"MembraneCapacity",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> PositiveRestPotential{"PositiveRestPotential",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> NegativeRestPotential{"NegativeRestPotential",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> InitialPotential{"InitialPotential",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> ThresholdOn{"ThresholdOn",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> ThresholdOff{"ThresholdOff",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> GeneratorTimeConstant{"GeneratorTimeConstant",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> FeedbackCoefficient{"FeedbackCoefficient",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> OutputAmplitude{"OutputAmplitude",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> IaFTauM{"IaFTauM",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> IaFCm{"IaFCm",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> IaFRestPotential{"IaFRestPotential",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> IaFResetPotential{"IaFResetPotential",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> IaFThreshold{"IaFThreshold",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> IaFRestCurrent{"IaFRestCurrent",this,&NArticleNeuron::changed<double>};
    UProperty<int,NArticleNeuron,ptPubParameter> DendriteFeedbackDepth{"DendriteFeedbackDepth",this,&NArticleNeuron::changed<int>};
    UProperty<double,NArticleNeuron,ptPubParameter> SomaResistance{"SomaResistance",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> AdditionalSomaNegativeOffset{"AdditionalSomaNegativeOffset",this,&NArticleNeuron::changed<double>};
    UProperty<double,NArticleNeuron,ptPubParameter> DendriteCapacity{"DendriteCapacity",this,&NArticleNeuron::changed<double>};
    UProperty<std::vector<double>,NArticleNeuron,ptPubParameter> MaskInhibitionCoefficients{"MaskInhibitionCoefficients",this,&NArticleNeuron::changed<std::vector<double>>};
    UProperty<double,NArticleNeuron,ptPubState> DendriteTau{"DendriteTau",this};
    UProperty<std::vector<int>,NArticleNeuron,ptPubParameter> SynapseSites{"SynapseSites",this,&NArticleNeuron::changed<std::vector<int>>};

    UProperty<MDMatrix<double>,NArticleNeuron,ptInput | ptPubState> Input{"Input",this};
    // Separate return path for a pair of connected cells. The signed site
    // of the second input is still defined by the editable SynapseSites.
    UProperty<MDMatrix<double>,NArticleNeuron,ptInput | ptPubState> ReturnInput{"ReturnInput",this};
    // Electric synapses exchange the two ionic contributions of the
    // distal membrane, independently of chemical transmitter release.
    UProperty<MDMatrix<double>,NArticleNeuron,ptInput | ptPubState> NegativeInput{"NegativeInput",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptInput | ptPubState> PositiveInput{"PositiveInput",this};
    // Legacy output columns: end potential, event flag, first event offset (-1 if none).
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> Output{"Output",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> NegativeOutput{"NegativeOutput",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> PositiveOutput{"PositiveOutput",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> SwitchOffset{"SwitchOffset",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> Signal{"Signal",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> Channels{"Channels",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> Transmitter{"Transmitter",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> Conductance{"Conductance",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> GeneratorTrace{"GeneratorTrace",this};
    UProperty<double,NArticleNeuron,ptPubState> GeneratorPotential{"GeneratorPotential",this};
    UProperty<double,NArticleNeuron,ptPubState> MembraneTau{"MembraneTau",this};
    UProperty<int,NArticleNeuron,ptPubState> EventCount{"EventCount",this};
    UProperty<bool,NArticleNeuron,ptPubState> ConfigurationValid{"ConfigurationValid",this};

    NArticleNeuron *New() override { return new NArticleNeuron; }
    // UContainer ignores the return values of ABuild and AReset.
    bool Build() override {
        const bool ok=UNet::Build() && configured;
        if(!ok) Ready=false;
        return ok;
    }
    bool Reset() override {
        return UNet::Reset() && configured;
    }
    Article2022::Parameters parameters() const {
        Article2022::Parameters values;
        values.Ns=Ns.GetData();
        values.Nd=Nd.GetData();
        values.Nsyn=Nsyn.GetData();
        values.Mode=Mode.GetData();
        values.ModelVariant=ModelVariant.GetData();
        values.IntegrationMethod=IntegrationMethod.GetData();
        values.Substeps=Substeps.GetData();
        values.UseAveragePotential=UseAveragePotential.GetData();
        values.UsePresynapticInhibition=UsePresynapticInhibition.GetData();
        values.UseGeneratorInertia=UseGeneratorInertia.GetData();
        values.EnableSpikeGeneration=EnableSpikeGeneration.GetData();
        values.ZeroInitialChannels=ZeroInitialChannels.GetData();
        values.UseInitialPotential=UseInitialPotential.GetData();
        values.LocateEvents=LocateEvents.GetData();
        values.LocateConductanceCuts=LocateConductanceCuts.GetData();
        values.Gain=Gain.GetData();
        values.SecretionTC=SecretionTC.GetData();
        values.DissociationTC=DissociationTC.GetData();
        values.SynapseResistance=SynapseResistance.GetData();
        values.SynapseEMF=SynapseEMF.GetData();
        values.SynapseWeight=SynapseWeight.GetData();
        values.InhibitionCoeff=InhibitionCoeff.GetData();
        values.PulseAmplitude=PulseAmplitude.GetData();
        values.MembraneResistance=MembraneResistance.GetData();
        values.FeedbackResistance=FeedbackResistance.GetData();
        values.MembraneCapacity=MembraneCapacity.GetData();
        values.PositiveRestPotential=PositiveRestPotential.GetData();
        values.NegativeRestPotential=NegativeRestPotential.GetData();
        values.InitialPotential=InitialPotential.GetData();
        values.ThresholdOn=ThresholdOn.GetData();
        values.ThresholdOff=ThresholdOff.GetData();
        values.GeneratorTimeConstant=GeneratorTimeConstant.GetData();
        values.FeedbackCoefficient=FeedbackCoefficient.GetData();
        values.OutputAmplitude=OutputAmplitude.GetData();
        values.IaFTauM=IaFTauM.GetData();
        values.IaFCm=IaFCm.GetData();
        values.IaFRestPotential=IaFRestPotential.GetData();
        values.IaFResetPotential=IaFResetPotential.GetData();
        values.IaFThreshold=IaFThreshold.GetData();
        values.IaFRestCurrent=IaFRestCurrent.GetData();
        values.DendriteFeedbackDepth=DendriteFeedbackDepth.GetData();
        values.SomaResistance=SomaResistance.GetData();
        values.AdditionalSomaNegativeOffset=AdditionalSomaNegativeOffset.GetData();
        values.DendriteCapacity=DendriteCapacity.GetData();
        values.MaskInhibitionCoefficients=MaskInhibitionCoefficients.GetData();
        values.SynapseSites=SynapseSites.GetData();
        return values;
    }
protected:
    bool ADefault() override {
        const Article2022::Parameters defaults;
        Ns=defaults.Ns;
        Nd=defaults.Nd;
        Nsyn=defaults.Nsyn;
        Mode=defaults.Mode;
        ModelVariant=defaults.ModelVariant;
        IntegrationMethod=defaults.IntegrationMethod;
        Substeps=defaults.Substeps;
        UseAveragePotential=defaults.UseAveragePotential;
        UsePresynapticInhibition=defaults.UsePresynapticInhibition;
        UseGeneratorInertia=defaults.UseGeneratorInertia;
        EnableSpikeGeneration=defaults.EnableSpikeGeneration;
        ZeroInitialChannels=defaults.ZeroInitialChannels;
        UseInitialPotential=defaults.UseInitialPotential;
        LocateEvents=defaults.LocateEvents;
        LocateConductanceCuts=defaults.LocateConductanceCuts;
        Gain=defaults.Gain;
        SecretionTC=defaults.SecretionTC;
        DissociationTC=defaults.DissociationTC;
        SynapseResistance=defaults.SynapseResistance;
        SynapseEMF=defaults.SynapseEMF;
        SynapseWeight=defaults.SynapseWeight;
        InhibitionCoeff=defaults.InhibitionCoeff;
        PulseAmplitude=defaults.PulseAmplitude;
        MembraneResistance=defaults.MembraneResistance;
        FeedbackResistance=defaults.FeedbackResistance;
        MembraneCapacity=defaults.MembraneCapacity;
        PositiveRestPotential=defaults.PositiveRestPotential;
        NegativeRestPotential=defaults.NegativeRestPotential;
        InitialPotential=defaults.InitialPotential;
        ThresholdOn=defaults.ThresholdOn;
        ThresholdOff=defaults.ThresholdOff;
        GeneratorTimeConstant=defaults.GeneratorTimeConstant;
        FeedbackCoefficient=defaults.FeedbackCoefficient;
        OutputAmplitude=defaults.OutputAmplitude;
        IaFTauM=defaults.IaFTauM;
        IaFCm=defaults.IaFCm;
        IaFRestPotential=defaults.IaFRestPotential;
        IaFResetPotential=defaults.IaFResetPotential;
        IaFThreshold=defaults.IaFThreshold;
        IaFRestCurrent=defaults.IaFRestCurrent;
        DendriteFeedbackDepth=defaults.DendriteFeedbackDepth;
        SomaResistance=defaults.SomaResistance;
        AdditionalSomaNegativeOffset=defaults.AdditionalSomaNegativeOffset;
        DendriteCapacity=defaults.DendriteCapacity;
        MaskInhibitionCoefficients=defaults.MaskInhibitionCoefficients;
        SynapseSites=defaults.SynapseSites;
        return true;
    }
    bool ABuild() override {
        if(!UNet::ABuild()) return fail("base network build failed");
        return initialize();
    }
    bool AReset() override { return initialize(); }
    bool initialize() {
        active=parameters();
        if(const char *error=active.error()) return fail(error);
        if(active.ModelVariant!=5 && (NegativeInput.IsConnected() || PositiveInput.IsConnected()))
            return fail("electric inputs require ModelVariant=5");
        if(!cell.reset(active)) return fail("reset failed");
        Output.Assign(1,3,0.);
        NegativeOutput.Assign(1,1,0.);
        PositiveOutput.Assign(1,1,0.);
        Signal.Assign(1,1,0.);
        SwitchOffset.Assign(1,2,-1.);
        GeneratorTrace.Assign(1,1,0.);
        Channels.Assign(1,2*(active.Ns+active.Nd),0.);
        Conductance.Assign(1,2*(active.Ns+active.Nd),0.);
        Transmitter.Assign(1,cell.inputs(),0.);
        DendriteTau=active.Nd?active.MembraneResistance*active.capacity(0):0.;
        MembraneTau=active.Mode==2?active.IaFTauM:active.resistance(active.Nd)*active.MembraneCapacity;
        ConfigurationValid=true;
        configured=true;
        publish();
        return true;
    }
    void publish() {
        Output(0,0)=cell.voltage();
        Output(0,1)=cell.first>=0 ? 1. : 0.;
        Output(0,2)=cell.first;
        if(active.Mode!=2) {
            NegativeOutput(0,0)=cell.channel(0);
            PositiveOutput(0,0)=cell.channel(active.Ns+active.Nd);
        }
        Signal(0,0)=cell.level();
        SwitchOffset(0,0)=cell.first;
        SwitchOffset(0,1)=cell.firstOff;
        EventCount=cell.eventCount;
        GeneratorPotential=cell.generator();
        GeneratorTrace(0,0)=cell.generator();
        for(int i=0;i<cell.inputs();++i) Transmitter(0,i)=cell.rho(i);
        for(int i=0;i<2*(active.Ns+active.Nd);++i) {
            Channels(0,i)=cell.channel(i);
            Conductance(0,i)=cell.conductance(i);
        }
    }
    bool ACalculate() override {
        if(!configured) return false;
        if(!Input.IsConnected() || Input->GetRows()!=1 || !Input->GetCols())
            return fail("expected a row of input amplitudes");
        const double *samples=&(*Input)(0,0);
        double pair[2];
        if(ReturnInput.IsConnected()) {
            if(cell.inputs()!=2 || Input->GetCols()!=1 || ReturnInput->GetSize()!=1)
                return fail("ReturnInput requires two explicit sites and two scalar signals");
            pair[0]=samples[0];
            pair[1]=(*ReturnInput)(0,0);
            samples=pair;
        } else if(Input->GetCols()!=cell.inputs())
            return fail("Input width must equal 1 or the explicit SynapseSites count");
        if((NegativeInput.IsConnected() && NegativeInput->GetSize()!=1)
           || (PositiveInput.IsConnected() && PositiveInput->GetSize()!=1))
            return fail("expected scalar electric inputs");
        const double negative=NegativeInput.IsConnected()?(*NegativeInput)(0,0):0.;
        const double positive=PositiveInput.IsConnected()?(*PositiveInput)(0,0):0.;
        if(TimeStep<=0 || !cell.step(1./TimeStep,samples,cell.inputs(),negative,positive))
            return fail("invalid input, step size or unstable integration");
        publish();
        return true;
    }
};
} // namespace NMSDK
