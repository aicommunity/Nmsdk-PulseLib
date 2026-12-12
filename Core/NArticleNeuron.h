#pragma once
#include "../../../Rdk/Deploy/Include/rdk.h"
#include "Article2022.h"

namespace NMSDK {
using namespace RDK;

// Reference block for the 2022 experiment. Existing neuron classes are unchanged.
class NArticleNeuron final : public UNet {
    Article2022::Neuron cell;
public:
    // Mode: 0 relay, 1 blocked relay, 2 IaF, 3 CSNM from reset (Fig. 5).
    UProperty<int,NArticleNeuron,ptPubParameter> Ns{"Ns",this}, Nd{"Nd",this},
        Nsyn{"Nsyn",this}, Mode{"Mode",this};
    UProperty<double,NArticleNeuron,ptPubParameter> Gain{"Gain",this};
    UProperty<MDMatrix<double>,NArticleNeuron,ptInput | ptPubState> Input{"Input",this};
    // Output columns: volts, spike event, within-step crossing time (seconds).
    UProperty<MDMatrix<double>,NArticleNeuron,ptOutput | ptPubState> Output{"Output",this};

    NArticleNeuron *New() override { return new NArticleNeuron; }

protected:
    bool ADefault() override {
        Ns=1; Nd=0; Nsyn=1; Mode=0; Gain=1.;
        Output.Assign(1,3,0.);
        return true;
    }
    bool ABuild() override { return true; }
    bool AReset() override {
        cell = {};
        cell.ns=Ns.GetData();
        cell.nd=Nd.GetData();
        cell.synapses=Nsyn.GetData();
        cell.gain=Gain.GetData();
        cell.iaf=Mode == 2;
        cell.subthreshold=Mode == 1;
        if (!cell.valid() || Mode<0 || Mode>3 || ((cell.iaf || Mode==3) && (cell.ns!=1 || cell.nd!=0)))
            return false;
        if (cell.iaf || Mode==3) cell.state[1]=cell.off-cell.rest;
        Output.Assign(1,3,0.);
        Output(0,0)=cell.voltage(cell.state);
        Output(0,2)=-1;
        return true;
    }
    bool ACalculate() override {
        if (!Input.IsConnected() || Input->GetRows()<1 || Input->GetCols()<1 || TimeStep<2000) return false;
        const double input=(*Input)(0,0);
        if (!std::isfinite(input) || input<0 || input>1) return false;
        const double event=cell.step(1./TimeStep, input);
        Output(0,0)=cell.voltage(cell.state);
        Output(0,1)=event>=0 ? 1. : 0.;
        Output(0,2)=event;
        return true;
    }
};
} // namespace NMSDK
