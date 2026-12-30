#pragma once
#include "NFixedTopologyLearner.h"
#include <algorithm>
#include <locale>
#include <sstream>
#include <utility>

namespace NMSDK {
// One common clock per stable run. The controller never installs a computed
// endpoint. Only observed local errors drive the individual unit changes.
class NRelayDeadlineLearner {
public:
    using Path=NFixedTopologyLearner::Path;
    enum class Rule { PresentationsFirst, EditsFirst };
    // "first" contains only the pre-edit probe responses used in this estimate.
    // A cached estimate must be discarded when upstream timing changes.
    static int Estimate(int deadline,const std::vector<int>& first,int guard=0,
                        int cap=20,int left=520,int right=1020) {
        MultiInput::require(left>=0 && right>=left && deadline>=left && deadline<=right &&
                            guard>=0 && cap>=0 && !first.empty(),"deadline probes");
        int latest=left;
        for (int tick:first) {
            if (tick<left || tick>right) return 0;
            latest=std::max(tick,latest);
        }
        const int room=std::max(0,deadline-latest);
        return std::min(cap,std::max(0,room-guard));
    }
    enum class State { Running, Aligned, MissingEvent, EmptyWindow, Reprobe, Budget };

    NRelayDeadlineLearner(std::vector<int> reference,std::vector<Path> current,
                        int offset,Rule rule,int slack,int budget=40,int ticks=1600):
            paths_(std::move(current)),ref_(std::move(reference)),clock_(offset),
            rule_(rule),slack_(slack),budget_(budget),ticks_(ticks) {
        using MultiInput::require;
        require(rule==Rule::PresentationsFirst || rule==Rule::EditsFirst,"deadline criterion");
        require(!paths_.empty() && paths_.size()==ref_.size() && ticks>0 && slack>=0 &&
                offset>=0 && offset<ticks && budget>0,"window schema");
        for (size_t j=0;j<paths_.size();++j) {
            const auto& p=paths_[j];
            require(p.relays>=1 && p.relays<=641 && (!j || paths_[j-1].address<=p.address),
                    "paths in address order");
            if (!j || paths_[j-1].address!=p.address) addresses_.push_back(p.address);
            require(ref_[j]>=0 && ref_[j]<ticks-offset,"reference outside record");
        }
    }

    State Observe(const std::vector<int>& arrivals) {
        MultiInput::require(state_==State::Running && arrivals.size()==paths_.size(),"presentation");
        ++steps_;
        changed_=ack_=signal_=-1;
        std::vector<int> incoming;
        for (size_t j=0;j<paths_.size();++j) {
            if (arrivals[j]<0 || arrivals[j]>=ticks_) return state_=State::MissingEvent;
            incoming.push_back(arrivals[j]-paths_[j].relays);
        }
        if (!previous_.empty()) changed_=int(incoming!=previous_);
        previous_.swap(incoming);
        if (changed_==1) {
            target_=-1;
            return state_=State::Reprobe;
        }
        if (changed_!=0 || !ready_) {
            target_=-1;
            ready_=changed_==0;
            if (steps_==budget_) state_=State::Budget;
            return state_;
        }
        if (target_<0) {
            target_=selectClock(arrivals);
            if (target_<0) return state_=State::EmptyWindow;
            signal_=target_;
        }
        if (clock_==target_) {
            ack_=1;
            for (size_t j=0;j<paths_.size();++j)
                if (arrivals[j]!=ref_[j]+clock_) ack_=0;
            if (ack_) return state_=State::Aligned;
        }
        if (steps_==budget_) return state_=State::Budget;
        // Incoming times are unchanged since the vote. The chosen interval
        // guarantees that the monotone unit steps stay within [1,641].
        for (size_t j=0;j<paths_.size();++j)
            paths_[j].relays+=sign(ref_[j]+target_-arrivals[j]);
        clock_+=sign(target_-clock_);
        return state_;
    }

    int Changed() const { return changed_; }
    int Ack() const { return ack_; }
    int Signal() const { return signal_; } // -1 unless broadcasting a new target
    int Target() const { return target_; }
    int Offset() const { return clock_; }
    State Status() const { return state_; }
    int Presentations() const { return steps_; }
    const std::vector<Path>& Paths() const { return paths_; }

    std::string Design() const {
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s<<"U05W1 W "<<addresses_.size();
        for (int id:addresses_) s<<' '<<id;
        s<<' '<<paths_.size();
        for (const auto& p:paths_)
            s<<' '<<p.address<<' '<<p.lag<<' '<<p.length<<' '<<p.contacts<<' '<<p.relays;
        return s.str();
    }
private:
    int selectClock(const std::vector<int>& arrivals) const {
        long long low=0,high=ticks_-1,first=clock_,last=clock_;
        std::vector<int> votes;
        for (size_t j=0;j<paths_.size();++j) {
            const long long z=arrivals[j]-ref_[j];
            low=std::max(low,z-paths_[j].relays+1);
            high=std::min({high,z-paths_[j].relays+641,1LL*ticks_-1-ref_[j]});
            votes.push_back(int(z));
            first=std::min(first,z);
            last=std::max(last,z);
        }
        high=std::min(high,low+slack_);
        if (low>high) return -1;

        // The entire interval of minimizers is needed for the second
        // criterion. Project its endpoints onto the remaining interval.
        auto restrictTo=[&](long long a,long long b) {
            const long long l=std::min(high,std::max(low,a));
            const long long u=std::min(high,std::max(low,b));
            low=l;
            high=u;
        };
        std::sort(votes.begin(),votes.end());
        auto edits=[&] { restrictTo(votes[(votes.size()-1)/2],votes[votes.size()/2]); };
        auto presentations=[&] { restrictTo(first+(last-first)/2,last-(last-first)/2); };
        if (rule_==Rule::PresentationsFirst) { presentations(); edits(); }
        else { edits(); presentations(); }
        return int(low);
    }
    static int sign(int x) { return int(x>0)-int(x<0); }
    std::vector<Path> paths_;
    std::vector<int> ref_,previous_,addresses_;
    int clock_;
    Rule rule_;
    int slack_,budget_,ticks_,steps_=0,changed_=-1,ack_=-1,signal_=-1,target_=-1;
    bool ready_=false;
    State state_=State::Running;
};
} // namespace NMSDK
