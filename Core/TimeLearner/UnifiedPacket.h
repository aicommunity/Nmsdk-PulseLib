#pragma once

#include "PacketBaselines.h"
#include "PacketPresentation.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

// U03. Equation-level replay of the DT3/AT3 presentation search.
// The caller supplies measured onsets in their original presentation order.
// Neither the centre of a task nor any evaluation examples enter the search.
namespace NMSDK::UnifiedPacket {

using Packet = std::array<int,4>;
struct Example {
    Packet ticks;
    bool positive;
};
struct Model {
    bool axon = false;
    Packet sites{};
    double high = 0, low = 0, threshold = 0;
    bool ready = false;
    int passes = 0;
};

namespace detail {
namespace S = NMSDK::TimeLearner::ShortPacket;
namespace P = S::Presentation;
namespace L = S::Limits;

inline void validatePacket(const Packet& t) {
    // Bound both inner times before subtracting them in valid().
    S::check(t[1] <= 440 && t[2] >= 100 && S::valid(t), "unified_packet_grid");
}

inline Packet sites(const P::State& s) {
    if (!s.dendrite) return s.a.delays;
    return {s.b.extension, s.b.length, s.b.site, 1};
}

inline L::TrainingPeak observe(const P::State& s, const Example& e) {
    const auto v = S::Baseline::signal(s, e.ticks, S::DevelopmentSamples);
    const int split = e.ticks.back();
    // A positive must peak in [520,1020]. A negative must stay quiet
    // for the entire record, including the tail after tick 1020.
    const int end = e.positive ? split + L::ResponseWindow + 1 : S::DevelopmentSamples;
    return {e.ticks, e.positive ? L::Label::Positive : L::Label::Negative,
            v[S::peak(v, 0, split)], v[S::peak(v, split, end)]};
}

inline P::Epoch measure(const P::State& s, const std::vector<Example>& train, bool initial) {
    P::Epoch pass;
    for (const auto& e : train) {
        const auto row = observe(s, e);
        const int i = pass.count++;
        pass.bounds.observe(i, row.label, row.before, row.after);
        pass.contactPeaks.push_back(row);
        if (pass.bounds.lowerRow == i) pass.negativeLimits = !e.positive;
        if (s.dendrite) {
            for (int j = 0; j < 3; ++j) {
                const int lag = e.ticks[3] - e.ticks[j];
                if (pass.bounds.upperRow == i) pass.weakest[j] = lag;
                if (pass.bounds.lowerRow == i) pass.distractor[j] = lag;
                if (e.positive) pass.residual[j] += lag;
            }
        } else if (initial && e.positive) {
            // The common 40-link suffix cancels in the arrival difference.
            const auto rise = S::stem(e.ticks, s.a).rise;
            for (int j = 0; j < 3; ++j)
                pass.residual[j] += (rise[3] + s.a.delays[3]) - (rise[j] + s.a.delays[j]);
        }
    }
    return pass;
}

inline Model fit(const std::vector<Example>& train, const std::vector<Example>& calibration,
                 bool axon, bool pair, bool groups) {
    S::check(!pair || (!axon && !groups), "unified_packet_variant");
    S::check(train.size() >= 2 && train.size() <= 24 && !calibration.empty() &&
             calibration.size() <= 32 - train.size(), "unified_packet_count");
    std::vector<Packet> seen;
    for (const auto* rows : {&train, &calibration}) {
        for (const auto& e : *rows) {
            validatePacket(e.ticks);
            S::check(std::find(seen.begin(), seen.end(), e.ticks) == seen.end(),
                     "unified_packet_duplicate");
            seen.push_back(e.ticks);
        }
    }
    auto state = P::initial(axon);
    auto best = measure(state, train, true);
    S::check(best.bounds.positives && best.bounds.negatives, "unified_packet_classes");
    std::vector<Packet> tried{sites(state)};
    const auto test = [&](const P::State& candidate) {
        tried.push_back(sites(candidate));
        auto pass = measure(candidate, train, false);
        if (pass.margin() <= best.margin()) return false;
        state = candidate;
        best = std::move(pass);
        return true;
    };

    const auto aligned = P::align(state, best);
    if (sites(aligned) != sites(state)) test(aligned);
    if (best.margin() <= 0.) {
        const auto parent = state;
        if (axon) {
            if (!test(P::adjacent(parent, 1, -1)) && best.margin() <= 0.)
                test(P::adjacent(parent, 1, 1));
        } else {
            if (P::canMove(parent, 2, -1)) test(P::moveContact(parent, 2, -1));
            if (best.margin() <= 0. && P::canMove(parent, 2, 1))
                test(P::moveContact(parent, 2, 1));
        }
    }
    if (!axon && best.margin() <= 0.) {
        const auto move = P::separatingMove(best);
        const auto parent = state;
        const int step = move.step > 0 ? 1 : -1;
        if (P::canMove(parent, move.path, step) && test(P::moveContact(parent, move.path, step)) &&
            best.margin() <= 0. && std::abs(move.step) > 1 && P::canMove(parent, move.path, move.step))
            test(P::moveContact(parent, move.path, move.step));
    }
    if (pair) {
        // The two single moves and the joint move start from the same parent.
        const auto parent = state;
        const auto plan = P::directions(best);
        const int a = plan.sign[0], b = plan.sign[1];
        const bool first = P::canMove(parent, 1, a), second = P::canMove(parent, 2, b);
        const auto probe = [&](const P::State& candidate) {
            return std::find(tried.begin(), tried.end(), sites(candidate)) == tried.end() &&
                   test(candidate);
        };
        bool improved = false;
        if (first) improved = probe(P::moveContact(parent, 1, a));
        if (second) improved |= probe(P::moveContact(parent, 2, b));
        if (first && second && (improved || plan.conflict)) {
            const auto one = P::moveContact(parent, 1, a);
            if (P::canMove(one, 2, b)) probe(P::moveContact(one, 2, b));
        }
    }

    // Calibration may narrow the admissible interval, never change the sites.
    auto bounds = best.bounds;
    for (const auto& e : calibration) {
        const auto row = observe(state, e);
        bounds.observe(bounds.positives + bounds.negatives, row.label, row.before, row.after);
    }
    Model result{axon, sites(state), bounds.high, bounds.low, 0., false, int(tried.size())};
    if (bounds.low >= bounds.high) return result;
    result.threshold = groups ? L::estimateShift(best.contactPeaks).choose(bounds.low, bounds.high)
                              : bounds.threshold();
    S::check(bounds.low < result.threshold && result.threshold < bounds.high &&
             result.threshold > 0. && result.threshold < 1., "unified_packet_threshold");
    result.ready = true;
    return result;
}
} // namespace detail

inline Model Train(const std::vector<Example>& train, const std::vector<Example>& calibration,
                   bool axon, bool pair, bool groups) {
    return detail::fit(train, calibration, axon, pair, groups);
}

inline void ValidateModel(const Model& m) {
    namespace S = NMSDK::TimeLearner::ShortPacket;
    S::check(m.ready && m.passes > 0 && std::isfinite(m.high) && std::isfinite(m.low) &&
             0. <= m.low && m.low < m.threshold && m.threshold < m.high && m.threshold < 1.,
             "unified_packet_not_ready");
    const auto& p = m.sites;
    S::check(p[0] > p[1] && p[1] > p[2] && p[2] > p[3] &&
             p[3] == (m.axon ? 40 : 1) && p[0] <= (m.axon ? 1023 : 512),
             "unified_packet_geometry");
}

// First threshold crossing only. Early and late events must remain visible
// to the caller. This observable does not certify absence of repeat spikes.
inline int First(const Model& m, Packet ticks) {
    namespace S = NMSDK::TimeLearner::ShortPacket;
    ValidateModel(m);
    detail::validatePacket(ticks);
    const auto& p = m.sites;
    auto state = S::Presentation::initial(m.axon);
    if (m.axon) state.a.delays = p;
    else {
        state.b.extension = p[0];
        state.b.length = p[1];
        state.b.site = p[2];
    }
    const auto v = S::Baseline::signal(state, ticks, S::DevelopmentSamples);
    for (int i = 0; i < S::DevelopmentSamples; ++i)
        if (v[i] >= m.threshold) return i;
    return -1;
}

} // namespace NMSDK::UnifiedPacket
