#include "StructuralTraining.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <tuple>

namespace NMSDK::structural
{
namespace
{
void require(bool ok, const std::string& why)
{
    if (!ok) throw std::invalid_argument(why);
}
bool valid(double t) { return std::isfinite(t) && t >= 0; }
}

void FeatureEncodingProfile::fit(const std::vector<SpikePattern>& rows)
{
    minimum.clear();
    maximum.clear();
    for (const auto& row : rows)
    {
        if (row.split != Split::Train) continue;
        require(!row.features.empty(), "Missing features: " + row.id);
        if (minimum.empty()) minimum = maximum = row.features;
        require(minimum.size() == row.features.size(), "Feature width: " + row.id);
        for (size_t j = 0; j < minimum.size(); ++j)
        {
            const double v = row.features[j];
            require(std::isfinite(v), "Missing feature: " + row.id);
            minimum[j] = std::min(v, minimum[j]);
            maximum[j] = std::max(v, maximum[j]);
        }
    }
    require(!minimum.empty(), "Empty training split");
    first.resize(minimum.size(), 0);
    last.resize(minimum.size(), calibration);
}

Values FeatureEncodingProfile::encode(const Values& input) const
{
    const size_t n = input.size();
    require(n && n == minimum.size() && n == maximum.size() && n == first.size() &&
        n == last.size() && valid(calibration), "Invalid encoding profile");
    Values result;
    for (size_t i = 0; i < n; ++i)
    {
        require(std::isfinite(input[i]) && valid(first[i]) && valid(last[i]) &&
            std::isfinite(minimum[i]) && std::isfinite(maximum[i]) && minimum[i] <= maximum[i],
            "Invalid feature or delay #" + std::to_string(i + 1));
        require(clamp || (input[i] >= minimum[i] && input[i] <= maximum[i]),
                "Outside training range #" + std::to_string(i + 1));
        const double value = std::clamp(input[i], minimum[i], maximum[i]);
        const double factor = minimum[i] == maximum[i] ? .5 :
            (value - minimum[i]) / (maximum[i] - minimum[i]);
        result.push_back(first[i] + (last[i] - first[i]) * factor);
    }
    result.push_back(calibration);
    return result;
}

void PatternDataset::validate(bool checkLeakage) const
{
    std::set<std::string> ids;
    std::map<Values, Split> delays, features;
    for (const auto& row : rows)
    {
        require(!row.id.empty() && ids.insert(row.id).second, "Missing or duplicate ID: " + row.id);
        require((row.role==Role::Target || row.role==Role::Distractor) &&
                (row.split==Split::Train || row.split==Split::Calibration || row.split==Split::Test),
                "Unknown role or split: "+row.id);
        require(row.seconds.size() >= 2 && row.seconds.size() == rows.front().seconds.size(),
                "Input count: " + row.id);
        require(std::all_of(row.seconds.begin(), row.seconds.end(), valid), "Invalid delay: " + row.id);
        for (double x : row.features) require(std::isfinite(x), "Missing feature: " + row.id);
        if (!checkLeakage) continue;
        require(delays.emplace(row.seconds, row.split).first->second == row.split,
                "Same pattern across splits: " + row.id);
        if (!row.features.empty())
            require(features.emplace(row.features, row.split).first->second == row.split,
                    "Same features across splits: " + row.id);
    }
}

void PatternDataset::stratify(double calibrationShare, double testShare, std::uint32_t seed)
{
    require(valid(calibrationShare) && valid(testShare) && calibrationShare + testShare < 1,
            "Invalid split fractions");
    validate(false);
    std::mt19937 random(seed);
    using Key = std::pair<std::string,Role>;
    std::map<Key,std::vector<Values>> groups;
    std::map<Values,Split> assignment;
    for (auto& row : rows)
    {
        auto key = row.features.empty() ? row.seconds : row.features;
        if (assignment.emplace(key,Split::Train).second) groups[{row.label,row.role}].push_back(key);
    }
    for (auto& group : groups)
    {
        auto& keys = group.second;
        std::shuffle(keys.begin(),keys.end(),random);
        auto count = keys.size();
        auto nc = std::min(count-1, size_t(std::round(count*calibrationShare)));
        auto nt = std::min(count-1-nc, size_t(std::round(count*testShare)));
        for (size_t j = 0; j < nc+nt; ++j)
            assignment[keys[j]] = j < nc ? Split::Calibration : Split::Test;
    }
    for (auto& row : rows)
        row.split = assignment.at(row.features.empty() ? row.seconds : row.features);
}

SpikePattern PatternDataset::average(const std::vector<int>& indices, const std::string& id) const
{
    require(!indices.empty(), "Select patterns");
    auto result = rows.at(indices.front());
    result.id = id;
    result.features.clear();
    std::fill(result.seconds.begin(),result.seconds.end(),0);
    for (int i : indices)
    {
        const auto& row = rows.at(i);
        require(row.seconds.size() == result.seconds.size() && result.split == row.split,
                "Select rows of the same width and split");
        for (size_t j = 0; j < result.seconds.size(); ++j)
            result.seconds[j] += row.seconds[j]/indices.size();
    }
    return result;
}

SpikePattern PatternDataset::jitter(int index, double radius, std::uint32_t seed, const std::string& id) const
{
    require(valid(radius), "Invalid jitter radius");
    auto result = rows.at(index);
    result.id = id;
    result.features.clear();
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> noise(-radius,radius);
    for (size_t j = 0; j+1 < result.seconds.size(); ++j)
        result.seconds[j] = std::max(0., result.seconds[j]+noise(random));
    return result;
}

bool NeuronStructureSnapshot::sameGraph(const NeuronStructureSnapshot& other) const
{
    return lengths == other.lengths && synapses == other.synapses &&
           membrane == other.membrane && transmission == other.transmission;
}

double TrainingIterationRecord::maxTimeError() const
{
    double worst = 0;
    for (double t : times) worst = std::max(worst,std::abs(t-times.back()));
    return worst;
}

double TrainingIterationRecord::maxAmplitudeError() const
{
    double worst = 0;
    for (size_t i = 0; i < peaks.size() && i < structure.target.size(); ++i)
        worst = std::max(worst,std::abs(peaks[i]-structure.target[i]));
    return worst;
}

void ExperimentResult::classifySteps()
{
    effective = 0;
    for (auto& record : history) record.probe = record.rollback = record.effective = false;
    if (history.empty()) return;
    for (bool timing : {true,false})
    {
        const auto field = timing ? &NeuronStructureSnapshot::lengths : &NeuronStructureSnapshot::synapses;
        const size_t width = (history.front().structure.*field).size();
        for (size_t i = 0; i < width; ++i)
        {
            auto value = [&](size_t j){ return (history.at(j).structure.*field).at(i); };
            auto error = [&](size_t j) {
                const auto& r = history.at(j);
                if (timing) return std::abs(r.times.at(i) - r.times.back());
                return std::abs(r.peaks.at(i) - r.structure.target.at(i));
            };
            std::vector<size_t> changes;
            for (size_t j = 1; j < history.size(); ++j)
                if (value(j) != value(j-1)) changes.push_back(j);
            if (complete && changes.size() >= 2)
            {
                const auto j = changes.back();
                if (changes[changes.size()-2]+1 == j && value(j) == value(j-2) &&
                    error(j-1)+1e-12 >= error(j-2))
                {
                    history[j-1].probe = history[j].rollback = true;
                    changes.resize(changes.size()-2);
                }
            }
            for (auto j : changes) history[j].effective = true;
        }
    }
    for (const auto& r : history) if (r.effective) ++effective;
}

void SpikeTrain::observe(double time, double signal, double potential)
{
    const bool active = signal > 1e-5;
    if (active && !high) rises.push_back(time);
    high = active;
    peak = std::max(peak,potential);
}

std::vector<int> PatternResponse::decision(Rule rule) const
{
    std::vector<int> winners;
    double best = 0;
    for (int i = 0; i < int(outputs.size()); ++i)
    {
        const auto& out = outputs[i];
        if (rule==Rule::Potential ? out.peak<=0 : out.rises.empty()) continue;
        double score = 1;
        if (rule == Rule::First) score = -out.rises.front();
        if (rule == Rule::MostSpikes) score = double(out.rises.size());
        if (rule == Rule::Potential) score = out.peak;
        if (winners.empty() || score > best) { winners.clear(); best = score; }
        if (score == best) winners.push_back(i);
    }
    return winners;
}

double ThresholdScore::balanced() const
{
    return tp+fn && tn+fp ? .5*(double(tp)/(tp+fn)+double(tn)/(tn+fp)) : 0;
}

std::vector<ThresholdScore> sweep(const std::vector<PatternResponse>& data, const std::string& target)
{
    std::vector<double> levels;
    std::vector<std::pair<double,bool>> peaks;
    int positives = 0;
    for (const auto& row : data)
    {
        require(row.pattern.split == Split::Calibration && row.outputs.size() == 1,
                "Threshold selection requires held-out single-neuron calibration");
        const auto peak = row.outputs[0].peak;
        require(valid(peak), "Invalid calibration response");
        const bool positive = row.pattern.role == Role::Target &&
            (target.empty() || row.pattern.label == target);
        positives += positive;
        levels.push_back(peak);
        peaks.emplace_back(peak,positive);
    }
    require(positives && positives < int(peaks.size()), "Calibration needs both targets and distractors");
    std::sort(levels.begin(),levels.end());
    levels.erase(std::unique(levels.begin(),levels.end()),levels.end());
    std::vector<ThresholdScore> result;
    for (size_t i = 0; i <= levels.size(); ++i)
    {
        ThresholdScore score;
        score.threshold = i == levels.size() ? levels.back()+std::max(1e-9,levels.back()*.001) :
            (levels[i]+(i ? levels[i-1] : 0))*.5;
        if (score.threshold<=0) continue;
        for (auto [peak,positive] : peaks)
            if (peak > score.threshold) ++(positive ? score.tp : score.fp);
            else ++(positive ? score.fn : score.tn);
        result.push_back(score);
    }
    return result;
}

ThresholdScore choose(const std::vector<ThresholdScore>& scores, Criterion criterion, double maxFpr)
{
    require(maxFpr >= 0 && maxFpr <= 1, "Invalid false positive limit");
    ThresholdScore best;
    bool found = false;
    auto rank = [&](const ThresholdScore& s) {
        const double quality = criterion == Criterion::FewestErrors ? -double(s.fn+s.fp) :
            criterion == Criterion::LimitFalsePositives ? double(s.tp) : s.balanced();
        return std::make_tuple(quality,-s.fp,s.threshold);
    };
    for (const auto& candidate : scores)
    {
        if (criterion == Criterion::LimitFalsePositives &&
            candidate.fp > maxFpr*(candidate.tn+candidate.fp)) continue;
        if (!found || rank(candidate)>rank(best)) { found = true; best = candidate; }
    }
    require(found, "No feasible calibration threshold");
    return best;
}
}

