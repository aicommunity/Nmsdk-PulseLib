#pragma once
#include <algorithm>
#include <cstddef>
#include <map>
#include <stdexcept>
#include <vector>
#include "NLocalContactLearner.h"

namespace NMSDK {
// Fixed, repeated demonstration, starting with one unit delay per input.
// The allocation of a path to each recorded event is made here. During
// recognition every path conducts the WHOLE train at its address.
class NPresentedPatternLearner {
public:
    using Train = std::vector<int>;
    struct Path {
        int address;
        std::size_t ordinal;
        int delay;
    };
    using State = NLocalContactLearner::State;

    explicit NPresentedPatternLearner(const std::map<int,Train>& unitArrivals) {
        for (const auto& entry : unitArrivals) {
            if (entry.first<0) throw std::invalid_argument("negative address");
            Validate(entry.second);
            for (std::size_t i=0; i<entry.second.size(); ++i) {
                reference_=std::max(reference_,entry.second[i]);
                paths_.push_back({entry.first,i,1});
                rules_.emplace_back(NLocalContactLearner::Rule::Difference);
            }
        }
        if (paths_.empty()) throw std::invalid_argument("silent demonstration");
        baseline_=unitArrivals;
    }
    const std::vector<Path>& Paths() const { return paths_; }
    int Reference() const { return reference_; }
    int Probes() const { return probes_; }
    State Status() const { return state_; }

    // One trace per path, in Paths() order. Reject partial or changed
    // demonstrations before updating any of the paths.
    State Observe(const std::vector<Train>& arrivals) {
        if (state_!=State::Probing) throw std::logic_error("already stopped");
        if (arrivals.size()!=paths_.size()) throw std::invalid_argument("path count");
        for (std::size_t i=0; i<paths_.size(); ++i) {
            const auto& p=paths_[i];
            const auto& source=baseline_.at(p.address);
            const auto& observed=arrivals[i];
            Validate(observed);
            if (observed.size()!=source.size()) throw std::invalid_argument("pulse count");
            for (std::size_t j=0; j<source.size(); ++j)
                if (observed[j]!=source[j]+p.delay-1)
                    throw std::invalid_argument("expected repeated input and pure delay");
        }
        ++probes_;
        state_=State::Matched;
        for (std::size_t i=0; i<paths_.size(); ++i) {
            auto& p=paths_[i];
            auto& rule=rules_[i];
            if (rule.Status()==State::Probing)
                rule.ObserveDifference(reference_,arrivals[i][p.ordinal]);
            p.delay=rule.Delay();
            if (rule.Status()==State::Exhausted) state_=State::Exhausted;
            else if (rule.Status()==State::Probing && state_==State::Matched) state_=State::Probing;
        }
        return state_;
    }

private:
    static void Validate(const Train& events) {
        int last=-20;
        for (int tick : events) {
            if (tick<=last+20 || tick>=1600) throw std::invalid_argument("invalid terminal train");
            last=tick;
        }
    }
    std::map<int,Train> baseline_;
    std::vector<Path> paths_;
    std::vector<NLocalContactLearner> rules_;
    int reference_=0, probes_=0;
    State state_=State::Probing;
};
} // namespace NMSDK
