#pragma once
#include "NSegmentedPatternLearner.h"
#include "NAxoneRelayChain.h"
#include <tuple>

namespace NMSDK {
// One fixed set of addressed paths per example. The variable banks, cables
// and axonal relays are real native elements. No input event selection.
class RDK_LIB_TYPE NFixedTopologyLearner : public UNet {
public:
    using Drivers=NSegmentedPatternLearner::Drivers;
    struct Path {
        int address, lag, length, contacts, relays;
        bool operator==(const Path& b) const {
            return address==b.address && lag==b.lag && length==b.length &&
                   contacts==b.contacts && relays==b.relays;
        }
    };
    struct Peak { int tick=-1; double value=0.; };
    NFixedTopologyLearner();
    NFixedTopologyLearner* New() override;
    static UComponent* NewStatic();
    UProperty<std::string,NFixedTopologyLearner,ptPubState> Design;
    UEPtr<NPulseNeuron> Begin(const MultiInput::Pattern& demonstrated,char mode);
    UEPtr<NPulseNeuron> RestoreDesign(const std::string& design);
    void Attach(const Drivers& sources);
    void StartProbe();
    void ObserveProbe();
    // Call once between presentations, after recording one isolated impulse.
    bool Adjust(const Drivers& sources);
    const std::vector<Path>& Paths() const { return paths_; }
    const std::vector<Peak>& Peaks() const { return peaks_; }
    const std::vector<std::string>& Decisions() const { return decisions_; }
    int Presentations() const { return probes_; }
    bool Finished() const { return finished_; }
protected:
    bool ADefault() override;
private:
    friend class NResponseWidthLearner;
    struct Track {
        Path best{};
        double cost=std::numeric_limits<double>::infinity();
        std::vector<Path> tried;
        bool done=false;
    };
    char mode_=0;
    int probes_=0,step_=0;
    bool bound_=false,finished_=false,recording_=false;
    std::vector<Track> tracks_;
    std::vector<int> ids_;
    std::vector<Path> paths_;
    std::vector<Peak> peaks_;
    std::vector<std::string> decisions_;
    std::vector<UEPtr<NPulseMembrane>> somas_;
    UEPtr<NPulseNeuron> create();
    void save();
    void wire(const Drivers& sources,const std::vector<Path>& next,bool edit);
};
} // namespace NMSDK
