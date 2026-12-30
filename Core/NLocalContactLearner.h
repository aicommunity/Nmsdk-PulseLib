#pragma once
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace NMSDK {
// Local signals only. The caller supplies one terminal's two event trains
// from reset and, optionally, the earlier somatic discharge time.
// No access to a task, path id, lag, labels, output threshold or input map.
class NLocalContactLearner {
public:
    using Train = std::vector<int>;
    struct Change {
        int event = -1;
        int offset = 0;
        bool measured = false;
    };
    static constexpr int limit = 641;
    static constexpr int maxProbes = 20;
    static constexpr int window = 48;
    static constexpr int tolerance = 24;

    // Find one unmatched local arrival; the remaining pairs must agree
    // under one bounded translation. Ambiguous matches produce no vote.
    static Change Difference(const Train& longer, const Train& shorter) {
        Validate(longer);
        Validate(shorter);
        if (longer.size() != shorter.size()+1) return {};
        Change result;
        for (size_t j=0; j<longer.size(); ++j) {
            int drift=0;
            bool matched=true;
            for (size_t i=0; i<shorter.size(); ++i) {
                const int d=shorter[i]-longer[i+(i>=j)];
                if (std::abs(d)>tolerance || (i && d!=drift)) {
                    matched=false;
                    break;
                }
                drift=d;
            }
            if (!matched) continue;
            if (result.event>=0) return {};
            result={longer[j],drift,!shorter.empty()};
        }
        return result;
    }

    static bool Vote(const Change& lost, int discharge=-1) {
        if (discharge < -1 || discharge >= 1600)
            throw std::invalid_argument("invalid discharge");
        if (lost.event<0) return false;
        return discharge<0 || (lost.event<=discharge && discharge-lost.event<=window);
    }

    enum class Rule { Difference, Direction, Reward };
    enum class State { Probing, Matched, Exhausted };
    explicit NLocalContactLearner(Rule rule):rule_(rule) {}
    int Delay() const { return delay_; }
    int Probes() const { return probes_; }
    State Status() const { return state_; }

    void ObserveDifference(int expected, int actual) {
        if (rule_!=Rule::Difference || expected<0 || expected>=1600 || actual<0 || actual>=1600)
            throw std::invalid_argument("timing input");
        const int residual=expected-actual;
        Advance(!residual,delay_+std::clamp(residual,-64,64));
    }
    void ObserveDirection(int sign) {
        if (rule_!=Rule::Direction || sign < -1 || sign > 1)
            throw std::invalid_argument("direction input");
        if (state_!=State::Probing) throw std::logic_error("already stopped");
        if (sign>0) low_=delay_+1;
        if (sign<0) high_=delay_-1;
        const int next=std::clamp((low_+high_)/2,delay_-64,delay_+64);
        Advance(!sign,next);
    }
    void ObserveReward(bool success) {
        if (rule_!=Rule::Reward) throw std::invalid_argument("reward input");
        Advance(success,delay_+32);
    }

    // A removable edge is proposed only when the chosen observation
    // did not occur on any of the protected episodes.
    enum class Evidence { Activity, PrecedesSpike, Unpaired };
    static bool Protect(Evidence mode, const Train& extra, const Train& peer={}, int discharge=-1) {
        Validate(extra);
        Validate(peer);
        if (mode==Evidence::PrecedesSpike && (discharge<0 || discharge>=1600))
            throw std::invalid_argument("missing discharge");
        for (int tick:extra) {
            if (mode==Evidence::Activity) return true;
            if (mode==Evidence::PrecedesSpike && tick<=discharge && discharge-tick<=window) return true;
            if (mode==Evidence::Unpaired && std::none_of(peer.begin(),peer.end(),
                    [tick](int t){ return std::abs(tick-t)<=5; })) return true;
        }
        return false;
    }

private:
    static void Validate(const Train& ts) {
        int previous=-21;
        for (int t:ts) {
            if (t<=previous+20 || t>=1600) throw std::invalid_argument("invalid train");
            previous=t;
        }
    }
    void Advance(bool success, int proposal) {
        if (state_!=State::Probing) throw std::logic_error("already stopped");
        ++probes_;
        if (success) state_=State::Matched;
        else if (probes_>=maxProbes || low_>high_ || proposal<1 ||
                 proposal>limit || proposal==delay_) state_=State::Exhausted;
        else delay_=proposal;
    }
    Rule rule_;
    State state_=State::Probing;
    int delay_=1, probes_=0, low_=1, high_=limit;
};
} // namespace NMSDK
