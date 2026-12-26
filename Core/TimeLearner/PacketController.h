#pragma once
#include "../../../../Rdk/Deploy/Include/rdk.h"
#include "PacketRefinedSettings.h"
#include <memory>
#include <string>

namespace NMSDK::TimeLearner {
// One call per outer model tick. Private clocks restart at each presentation.
class PacketController {
    struct Session;
    std::unique_ptr<Session> session;
    bool latched=false;
public:
    PacketController();
    ~PacketController();
    void reset();
    struct Result {
        std::string phase="Idle",error,model,responses,prefixTicks,evidence,exportError;
        bool exportAttempted=false;
        int completed=0,spikes=0;
        double threshold=0,output=0,potential=0,stimulus=0;
        bool calibrated=false,prefixMatch=false;
    } result;
    void step(RDK::UNet& owner,bool axon,bool request,const std::string& target,
              const std::string& calibration,const std::string& patterns,const std::string& model,
              const std::string& traceDirectory,bool robust=false,int baseline=0,bool prefixWindow=false,
              const std::string& exportDirectory={},const ShortPacket::Refined::Settings& refined={});
};

template<class Owner> struct PacketProperties {
    template<class T> using Parameter=RDK::UProperty<T,Owner,::ptPubParameter>;
    template<class T> using State=RDK::UProperty<T,Owner,::ptPubState>;
    Parameter<bool> enabled,robust,prefixWindow;
    // 0 original, 1 structure only, 2 structure plus synapse/dendrite R,C.
    Parameter<int> baseline;
    // Refined training, see PacketRefinedSettings.h. All off by default.
    Parameter<int> scheme,transfers,trim;
    Parameter<bool> hardPanel;
    Parameter<double> stemGain;
    Parameter<bool> direct,section;
    Parameter<int> tolerance;
    Parameter<std::string> target,calibration,patterns,model,traceDirectory,exportDirectory;
    Parameter<std::string> phase,error,responses,prefixTicks,evidence,exportError;
    Parameter<int> completed,spikes;
    State<double> threshold,potential,stimulus;
    State<bool> calibrated,prefixMatch;
    PacketController control;
    explicit PacketProperties(Owner* o):
        enabled("PacketMode",o),robust("PacketRobustness",o),prefixWindow("PacketPrefixWindow",o),baseline("PacketBaseline",o),
        scheme("PacketDendriteScheme",o),transfers("PacketTransferLimit",o),trim("PacketPathTrim",o),
        hardPanel("PacketHardPanel",o),stemGain("PacketStemGain",o),
        direct("PacketDirectBranches",o),section("PacketSectionSearch",o),tolerance("PacketTolerance",o),target("PacketTarget",o),calibration("PacketCalibration",o),
        patterns("PacketInputs",o),model("PacketModel",o),
        traceDirectory("PacketTraceDirectory",o),exportDirectory("PacketExportDirectory",o),phase("PacketPhase",o),
        error("PacketError",o),responses("PacketResponses",o),prefixTicks("PacketPrefixTicks",o),evidence("PacketEvidence",o),
        exportError("PacketExportError",o),
        completed("PacketWindows",o),
        spikes("PacketSpikes",o),threshold("PacketThreshold",o),potential("PacketPotential",o),
        stimulus("PacketStimulus",o),calibrated("PacketCalibrated",o),prefixMatch("PacketPrefixMatch",o){}
    void defaults(){
        enabled=false;robust=false;prefixWindow=false;baseline=0;
        scheme=0;transfers=0;trim=0;hardPanel=false;stemGain=0.;
        direct=false;section=false;tolerance=0;target="";calibration="";patterns="";model="";traceDirectory="";
        exportDirectory="";
        reset();
    }
    void reset(){
        control.reset();
        exportError="";
        phase="Idle";error="";evidence="";responses="";prefixTicks="";prefixMatch=false;
        completed=0;spikes=0;threshold=0.;
        potential=0.;stimulus=0.;calibrated=false;
    }
    bool calculate(Owner& owner,bool axon,bool autoClear=true){
        auto& flag=owner.IsNeedToTrain;
        const ShortPacket::Refined::Settings refined{scheme.GetData(),hardPanel.GetData(),
            transfers.GetData(),trim.GetData(),stemGain.GetData(),direct.GetData(),section.GetData(),
            tolerance.GetData()};
        control.step(owner,axon,flag.GetData(),target.GetData(),calibration.GetData(),
                     patterns.GetData(),model.GetData(),traceDirectory.GetData(),robust.GetData(),baseline.GetData(),
                     prefixWindow.GetData(),exportDirectory.GetData(),refined);
        const auto& r=control.result;
        if(phase.GetData()!=r.phase)phase=r.phase;
        if(error.GetData()!=r.error)error=r.error;
        if(evidence.GetData()!=r.evidence)evidence=r.evidence;
        if(responses.GetData()!=r.responses)responses=r.responses;
        if(prefixTicks.GetData()!=r.prefixTicks)prefixTicks=r.prefixTicks;
        prefixMatch=r.prefixMatch;
        // A new fit replaces the previous saved classifier only after both confirmations.
        if(r.calibrated && model.GetData()!=r.model)model.SetDataDirect(r.model);
        if(exportError.GetData()!=r.exportError)exportError=r.exportError;
        if(r.exportAttempted && !exportDirectory.GetData().empty())exportDirectory.SetDataDirect("");
        if(autoClear && flag.GetData() && !flag.IsConnected() &&
           (r.calibrated || r.phase=="AwaitTeacher" || !r.error.empty()))
            flag.SetDataDirect(false);
        completed=r.completed;spikes=r.spikes;threshold=r.threshold;calibrated=r.calibrated;
        potential=r.potential;stimulus=r.stimulus;
        if(owner.Output.GetData().GetSize()!=1)owner.Output.Assign(1,1,0.);
        owner.Output(0,0)=r.output;
        return true;
    }
};
}
