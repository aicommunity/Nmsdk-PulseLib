#pragma once
#include <cmath>
#include <stdexcept>

// Options of the refined training on one temporal pattern, PacketRefined.h.
// Everything is off by default, then the previous modes are not affected.
namespace NMSDK::TimeLearner::ShortPacket::Refined {
constexpr int MaximumTransfers=64, MaximumTrim=20;
enum Scheme { Previous=0, Common=1, Independent=2 };
struct Settings {
    // Dendrites only. 0: common branch with single synapses,
    // 1: common branch, 2: four independent dendrites. 1 and 2 select the counts.
    int scheme=Previous;
    // 17 difficult patterns instead of two frames, and a scan of close pairs.
    bool hardPanel=false;
    // Measurements allowed in one search of positions or lengths. 0: no search.
    int transfers=0;
    // Axon only. Intermediate branches are shortened by this number of ticks.
    int trim=0;
    // Axon only. Feedback gain of the common segment, 0: unchanged.
    double gain=0;

    bool active() const { return scheme!=Previous || hardPanel || transfers || trim || gain!=0; }
    bool operator==(const Settings& x) const {
        return scheme==x.scheme && hardPanel==x.hardPanel && transfers==x.transfers &&
               trim==x.trim && gain==x.gain;
    }
    void validate(bool axon) const {
        const auto check=[](bool valid,const char* why){if(!valid)throw std::invalid_argument(why);};
        check(scheme>=Previous && scheme<=Independent && transfers>=0 && transfers<=MaximumTransfers &&
              trim>=0 && trim<=MaximumTrim && std::isfinite(gain) &&
              (gain==0 || (gain>=1.6 && gain<=2.4)),"packet_refined_range");
        check(axon ? scheme==Previous : !trim && gain==0,"packet_refined_method");
    }
};
}
