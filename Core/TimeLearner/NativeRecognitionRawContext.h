#pragma once
#include "NativeRecognitionTrial.h"
#include <cstring>
#include <istream>
#include <ostream>
#include <limits>

namespace NMSDK::TimeLearner {
namespace detail {
inline void RawContextCheck(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
inline void RawContextPut(std::ostream& output,std::uint64_t value) {
    char bytes[8];for(int i=0;i<8;++i)bytes[i]=char((value>>(8*i))&255);
    output.write(bytes,8);RawContextCheck(bool(output),"recognition_raw_context_write");
}
inline std::uint64_t RawContextGet(std::istream& input) {
    char bytes[8];input.read(bytes,8);RawContextCheck(input.gcount()==8,"recognition_raw_context_truncated");
    std::uint64_t value=0;for(int i=0;i<8;++i)value|=std::uint64_t(static_cast<unsigned char>(bytes[i]))<<(8*i);return value;
}
inline void RawContextNumber(std::ostream& output,double value) {
    std::uint64_t bits;std::memcpy(&bits,&value,8);RawContextPut(output,bits);
}
inline double RawContextNumber(std::istream& input) {
    const auto bits=RawContextGet(input);double value;std::memcpy(&value,&bits,8);return value;
}
}
// Small numeric context outside the repeated sample stream. Streaming encoding
// retains signed zero in clocks/pattern/events without embedding hex arrays in
// JSON. A capsule can tile these bytes using nmrec Snapshot records.
inline void WriteNativeRecognitionRawContext(const NativeRecognitionTrialObservation& o,std::ostream& output) {
    static_assert(sizeof(double)==8,"recognition context requires binary64");
    static_assert(std::numeric_limits<double>::is_iec559,"recognition context requires IEEE754");
    output.write("NMRCTX01",8);detail::RawContextCheck(bool(output),"recognition_raw_context_write");
    const auto& q=o.request;
    detail::RawContextCheck(q.pattern.GetRows()>=0 && q.pattern.GetCols()>=0,"recognition_raw_context_pattern_shape");
    detail::RawContextPut(output,q.pattern.GetRows());detail::RawContextPut(output,q.pattern.GetCols());
    detail::RawContextPut(output,o.stimulusTimes.size());detail::RawContextPut(output,o.spikeTimes.size());
    for(double value:{q.duration,o.begin,o.end,o.closedAt,o.frequencyHz})detail::RawContextNumber(output,value);
    for(int row=0;row<q.pattern.GetRows();++row)for(int col=0;col<q.pattern.GetCols();++col)
        detail::RawContextNumber(output,q.pattern(row,col));
    for(double value:o.stimulusTimes)detail::RawContextNumber(output,value);
    for(double value:o.spikeTimes)detail::RawContextNumber(output,value);
}
// Destination shapes/counts come from the independently declared request and
// observation metadata. Untrusted lengths never trigger allocation or resize.
// The resolver's caller must additionally check semantic equality, scientific
// validity and raw content ID; reading this context alone proves none of them.
inline void RestoreNativeRecognitionRawContext(NativeRecognitionTrialObservation& o,std::istream& input) {
    char magic[8];input.read(magic,8);
    detail::RawContextCheck(input.gcount()==8 && std::memcmp(magic,"NMRCTX01",8)==0,"recognition_raw_context_magic");
    auto& q=o.request;
    detail::RawContextCheck(q.pattern.GetRows()>=0 && q.pattern.GetCols()>=0,"recognition_raw_context_pattern_shape");
    detail::RawContextCheck(detail::RawContextGet(input)==std::uint64_t(q.pattern.GetRows()) &&
        detail::RawContextGet(input)==std::uint64_t(q.pattern.GetCols()),"recognition_raw_context_pattern_shape");
    detail::RawContextCheck(detail::RawContextGet(input)==o.stimulusTimes.size() &&
        detail::RawContextGet(input)==o.spikeTimes.size(),"recognition_raw_context_event_shape");
    q.duration=detail::RawContextNumber(input);o.begin=detail::RawContextNumber(input);
    o.end=detail::RawContextNumber(input);o.closedAt=detail::RawContextNumber(input);o.frequencyHz=detail::RawContextNumber(input);
    for(int row=0;row<q.pattern.GetRows();++row)for(int col=0;col<q.pattern.GetCols();++col)
        q.pattern(row,col)=detail::RawContextNumber(input);
    for(auto& value:o.stimulusTimes)value=detail::RawContextNumber(input);
    for(auto& value:o.spikeTimes)value=detail::RawContextNumber(input);
    detail::RawContextCheck(input.peek()==std::char_traits<char>::eof() && !input.bad(),"recognition_raw_context_trailing_bytes");
}
}
