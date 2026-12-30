#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace NMSDK {
// One proposal at a time. The owner realizes the candidate in a fresh native
// graph between trials and retains the parent until validation succeeds.
class NTopologyGrowthLearner {
public:
    enum class Kind { Dendrite, Contact, Branch, Collateral };
    struct Edge {
        Kind kind;
        int source;      // Address in the observed demonstration
        int recipient;   // -1 for a new soma compartment, existing slot otherwise
        int delay;       // Total axonal propagation delay in ticks
        int shared;      // Prefix used also by the earlier axonal output
    };
    struct Interval {
        double lower, upper, threshold;
        bool feasible;
    };
    enum class State { Idle, Growing, Checking, Accepted, Rejected, Exhausted };

    State Status() const { return state_; }
    const Edge& Candidate() const {
        if (state_ == State::Idle) throw std::logic_error("no proposed edge");
        return edge_;
    }
    const std::vector<Edge>& History() const { return history_; }
    int Probes() const { return probes_; }

    // Only the added address and the desired relative time are taken from
    // the example. No direct delay formula is used in the growth mode.
    void Propose(Kind kind, int source, int recipient, int shared, int lag) {
        if (state_ != State::Idle) throw std::logic_error("proposal already active");
        if (source < 0 || lag < 0 || lag > 572 || shared < 0 || shared > 640 ||
            (kind == Kind::Dendrite ? recipient != -1 : recipient < 0) ||
            (kind == Kind::Collateral ? shared == 0 : shared != 0))
            throw std::invalid_argument("invalid growth request");
        edge_ = {kind, source, recipient, shared+1, shared};
        lag_ = lag;
        history_.push_back(edge_);
        state_ = State::Growing;
    }

    // Simultaneous isolated probes on the new and reference inputs.
    void Observe(int peak, int reference) {
        if (state_ != State::Growing) throw std::logic_error("probe out of order");
        if (peak < 0 || peak >= 1600 || reference < 0 || reference >= 1600)
            throw std::invalid_argument("missing probe peak");
        ++probes_;
        const int error = lag_-(peak-reference);
        if (!error) { state_ = State::Checking; return; }
        const int next = std::clamp(edge_.delay+std::clamp(error,-64,64),edge_.shared+1,641);
        if (probes_ >= 20 || std::any_of(history_.begin(),history_.end(),
                [next](const Edge& e){ return e.delay == next; })) {
            state_ = State::Exhausted;
            return;
        }
        edge_.delay = next;
        history_.push_back(edge_);
    }

    // All prior and new teaching constraints are presented again. Neither
    // test records nor a previous optimum can expand a feasible interval.
    static Interval Calibrate(double negativeMax, double positiveMin) {
        if (!std::isfinite(negativeMax) || !std::isfinite(positiveMin) ||
            negativeMax < 0 || positiveMin < 0)
            throw std::invalid_argument("nonfinite or negative peak");
        const double t = .5*negativeMax+.5*positiveMin;
        return {negativeMax,positiveMin,t,negativeMax < t && t < positiveMin};
    }
    bool Decide(const Interval& v) {
        if (state_ != State::Checking) throw std::logic_error("candidate not aligned");
        const auto verified = Calibrate(v.lower,v.upper);
        if (v.threshold != verified.threshold || v.feasible != verified.feasible)
            throw std::invalid_argument("inconsistent decision");
        state_ = verified.feasible ? State::Accepted : State::Rejected;
        return state_ == State::Accepted;
    }

    // Pruning may free a contact, an entire dendrite or the last axonal
    // tail. Only the tested deletion is committed. Never count the shared
    // trunk as removed while it still feeds another terminal.
    static bool KeepDeletion(double negativeMax, double positiveMin,
                             int removedContacts, int removedSegments, int removedRelays) {
        if (removedContacts < 0 || removedSegments < 0 || removedRelays < 0)
            throw std::invalid_argument("invalid deletion cost");
        return (removedContacts || removedSegments || removedRelays) &&
               Calibrate(negativeMax,positiveMin).feasible;
    }
private:
    State state_ = State::Idle;
    Edge edge_{Kind::Dendrite,-1,-1,0,0};
    int lag_ = 0, probes_ = 0;
    std::vector<Edge> history_;
};
} // namespace NMSDK
