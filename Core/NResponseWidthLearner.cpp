#include "NResponseWidthLearner.h"
#include <cmath>

namespace NMSDK {
using MultiInput::require;

NResponseWidthLearner* NResponseWidthLearner::New() { return new NResponseWidthLearner; }
UComponent* NResponseWidthLearner::NewStatic() { return new NResponseWidthLearner; }

bool NResponseWidthLearner::ADefault() {
    alignedPhase_=false;
    targets_.clear();
    widths_.clear();
    waves_.clear();
    choices_.clear();
    return NFixedTopologyLearner::ADefault();
}

UEPtr<NPulseNeuron> NResponseWidthLearner::BeginWidth(
        const MultiInput::Pattern& sample,const std::vector<int>& toleranceTicks) {
    const auto plan=NSegmentedPatternLearner::CalculatePaths(sample);
    require(!plan.empty() && toleranceTicks.size()==plan.size(),"one width request per path");
    for (int target:toleranceTicks)
        require(target==0 || target==10 || target==20,"unsupported width profile");
    auto neuron=Begin(sample,'H');
    mode_='W';
    targets_=toleranceTicks;
    choices_.resize(paths_.size());
    for (size_t i=0;i<paths_.size();++i) {
        auto& c=choices_[i];
        c.seed=targets_[i]==20?25:(targets_[i]==10?3:0);
        c.widthError=c.ampError=std::numeric_limits<double>::infinity();
    }
    save();
    return neuron;
}

void NResponseWidthLearner::StartWidthProbe() {
    require(mode_=='W' && choices_.size()==paths_.size(),"no width search");
    StartProbe();
    waves_.assign(paths_.size(),{});
    for (auto& row:waves_) row.reserve(1600);
}

void NResponseWidthLearner::ObserveWidthProbe() {
    require(recording_ && waves_.size()==paths_.size(),"missing width probe");
    ObserveProbe();
    for (size_t i=0;i<paths_.size();++i)
        waves_[i].push_back(somas_[i]->SumPotential(0,0));
}

bool NResponseWidthLearner::AdjustWidth(const Drivers& sources) {
    require(mode_=='W' && bound_ && recording_ && step_==1600 &&
            waves_.size()==paths_.size() && choices_.size()==paths_.size(),"incomplete width probe");
    widths_.clear();
    for (size_t i=0;i<paths_.size();++i) {
        const auto& row=waves_[i];
        const auto peak=peaks_[i];
        require(row.size()==1600 && peak.tick>0 && peak.tick<1599 && peak.value>0.,"invalid maximum");
        const auto d=2.*peak.value-row[peak.tick-1]-row[peak.tick+1];
        require(d>0. && std::isfinite(d),"invalid curvature");
        widths_.push_back(std::sqrt(peak.value/d));
    }
    recording_=false;
    ++probes_;
    auto next=paths_;
    decisions_.assign(paths_.size(),"held");
    if (!alignedPhase_) {
        for (size_t i=0;i<paths_.size();++i) {
            auto& c=choices_[i];
            auto& p=next[i];
            if (c.done) continue;
            if (probes_==1) {
                c.unit=peaks_[i].value;
                if (!c.seed) { c.done=true; decisions_[i]="anchor"; continue; }
                p.length=c.depth=c.seed-1;
                decisions_[i]="depth";
                continue;
            }
            const double error=std::abs(peaks_[i].value-c.unit);
            if (error<c.ampError) {
                c.ampError=error;
                c.heightChoice=p;
                c.bestWidth=widths_[i];
            }
            if (peaks_[i].value<c.unit && p.contacts<3) {
                ++p.contacts;
                decisions_[i]="contact";
                continue;
            }
            const double widthError=std::abs(c.bestWidth-1.4*targets_[i]);
            if (widthError<c.widthError) {
                c.widthError=widthError;
                c.chosen=c.heightChoice;
            }
            if (c.depth<c.seed+1) {
                p.length=++c.depth;
                p.contacts=1;
                c.ampError=std::numeric_limits<double>::infinity();
                decisions_[i]="depth";
            } else {
                p=c.chosen;
                decisions_[i]="select";
                c.done=true;
            }
        }
        alignedPhase_=std::all_of(choices_.begin(),choices_.end(),[](const auto& c){return c.done;});
    } else {
        // Remove the current axonal contribution before normalizing the
        // earliest relay. A path with zero nominal lag can itself need delays.
        std::vector<int> residual;
        for (size_t i=0;i<paths_.size();++i)
            residual.push_back(paths_[i].lag-(peaks_[i].tick-paths_[i].relays));
        const int offset=*std::min_element(residual.begin(),residual.end());
        for (size_t i=0;i<paths_.size();++i) {
            const int target=1+residual[i]-offset;
            require(target>=1 && target<=641,"requested relay length outside profile");
            auto& p=next[i];
            decisions_[i]=target==p.relays?"aligned":"time";
            p.relays+=std::clamp(target-p.relays,-64,64);
        }
        finished_=next==paths_;
    }
    require(finished_ || probes_<20,"width search budget reached");
    if (paths_!=next) wire(sources,next,true);
    return finished_;
}
} // namespace NMSDK
