#pragma once
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace NMSDK::TimeLearner {
// New revisions bind an exact tolerance in seconds to the existing signed
// protocol, e.g. ".../sample-grid-v1/1/10000". Other revisions keep their
// original continuous measurements, including the historic boundary decision.
struct SampleTimingRule {
    std::uint64_t numerator,denominator,frequency;
    void CheckTolerance(double seconds) const {
        if(!std::isfinite(seconds) || seconds!=double(numerator)/double(denominator))
            throw std::invalid_argument("sample_grid_tolerance_mismatch");
    }
};

inline std::optional<SampleTimingRule> ParseSampleTiming(std::string_view revision,
                                                        double frequency,double maximumGap) {
    constexpr std::string_view prefix="/sample-grid-v1/";
    auto pos=revision.find("/sample-grid-");
    if(pos==std::string_view::npos)return {};
    if(!pos || !revision.substr(pos).starts_with(prefix))
        throw std::invalid_argument("unsupported_sample_grid_revision");
    auto ratio=revision.substr(pos+prefix.size());
    auto split=ratio.find('/');
    const auto parse=[](std::string_view text) {
        std::uint64_t result=0;
        if(text.empty() || (text.size()>1 && text.front()=='0'))
            throw std::invalid_argument("invalid_sample_grid_ratio");
        const auto read=std::from_chars(text.data(),text.data()+text.size(),result);
        if(read.ec!=std::errc{} || read.ptr!=text.data()+text.size() || result>1000000000)
            throw std::invalid_argument("invalid_sample_grid_ratio");
        return result;
    };
    if(split==std::string_view::npos)throw std::invalid_argument("missing_sample_grid_denominator");
    const auto p=parse(ratio.substr(0,split)),q=parse(ratio.substr(split+1));
    if(!q || !std::isfinite(frequency) || frequency<1. || frequency>1000000000 ||
       frequency!=std::floor(frequency) || maximumGap!=1./frequency)
        throw std::invalid_argument("invalid_sample_grid_clock");
    return SampleTimingRule{p,q,static_cast<std::uint64_t>(frequency)};
}

struct SamplePlateau {
    std::uint64_t origin,first,last,frequency;
};
struct TimingComparison {
    double low,high;
    bool within;
};

// Relative indices are nonnegative and fit int64_t. Their signed difference
// cannot reach INT64_MIN. Neither a timestamp nor an interpolated crossing
// can be converted into a sample number here.
inline TimingComparison CompareTiming(const std::optional<SampleTimingRule>& rule,double tolerance,
        double arrival,double end,const std::optional<SamplePlateau>& sample,
        double reference,double referenceEnd,const std::optional<SamplePlateau>& anchor,bool self=false) {
    if(!rule) {
        if(sample || anchor)throw std::invalid_argument("unexpected_sample_grid_observation");
        const double low=self?0.:arrival-referenceEnd,high=self?0.:end-reference;
        return {low,high,std::max(std::fabs(low),std::fabs(high))<=tolerance};
    }
    const auto& r=*rule;
    r.CheckTolerance(tolerance);
    const auto check=[&](const std::optional<SamplePlateau>& item) {
        if(!item || !r.frequency || !r.denominator || item->frequency!=r.frequency ||
           item->first<item->origin || item->last<item->first ||
           item->last-item->origin>std::uint64_t(std::numeric_limits<std::int64_t>::max()))
            throw std::invalid_argument("invalid_sample_grid_plateau");
    };
    check(sample);check(anchor);
    const auto low=self?0:std::int64_t(sample->first-sample->origin)-std::int64_t(anchor->last-anchor->origin);
    const auto high=self?0:std::int64_t(sample->last-sample->origin)-std::int64_t(anchor->first-anchor->origin);
    const auto steps=std::uint64_t(std::max(std::abs(low),std::abs(high)));
    constexpr auto maximum=std::numeric_limits<std::uint64_t>::max();
    if(steps>maximum/r.denominator || r.numerator>maximum/r.frequency)
        throw std::overflow_error("sample_grid_product_overflow");
    return {double(low)/r.frequency,double(high)/r.frequency,steps*r.denominator<=r.numerator*r.frequency};
}
}
