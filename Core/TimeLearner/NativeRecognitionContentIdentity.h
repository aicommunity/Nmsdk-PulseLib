#pragma once
#include "NativeRecognitionTrial.h"
#include <QCryptographicHash>
#include <array>
#include <cstring>
#include <limits>

namespace NMSDK::TimeLearner {
namespace detail {
// Fixed little-endian wire, independent of JSON number formatting and the
// physical nmrec container. A small staging buffer also bounds hashing memory.
class RecognitionContentHash {
    QCryptographicHash hash{QCryptographicHash::Sha256};
    std::array<char,65536> buffer{};
    std::size_t used=0;
public:
    void Flush(){if(used){hash.addData(buffer.data(),int(used));used=0;}}
    void Byte(unsigned char value){buffer[used++]=char(value);if(used==buffer.size())Flush();}
    void Count(std::uint64_t value){for(int i=0;i<8;++i)Byte((value>>(8*i))&255);}
    void Number(double value){std::uint64_t bits;std::memcpy(&bits,&value,8);Count(bits);}
    void Text(const std::string& value){Count(value.size());for(unsigned char byte:value)Byte(byte);}
    void Numbers(const std::vector<double>& values){Count(values.size());for(double value:values)Number(value);}
    QString Finish(){Flush();return QString::fromLatin1(hash.result().toHex());}
};
}
// Content/schema1 is a raw scientific-observation identity. It deliberately
// excludes file paths, stream/seq IDs, codec and the ephemeral output adapter.
// Scientific validity is checked separately; NaN payloads are not normalized.
inline QString NativeRecognitionContentId(const NativeRecognitionTrialObservation& o)
{
    static_assert(sizeof(double)==8,"recognition content requires binary64");
    static_assert(std::numeric_limits<double>::is_iec559,"recognition content requires IEEE754");
    detail::RecognitionContentHash h;
    h.Text("nmrec-recognition-content/schema1");
    const auto& q=o.request;
    h.Text(q.runId);h.Text(q.trialId);h.Text(q.sampleId);h.Text(q.label);h.Text(q.patternHash);
    if(q.pattern.GetRows()<0 || q.pattern.GetCols()<0)throw std::invalid_argument("recognition_content_pattern_shape");
    h.Count(q.pattern.GetRows());h.Count(q.pattern.GetCols());
    for(int row=0;row<q.pattern.GetRows();++row)for(int col=0;col<q.pattern.GetCols();++col)h.Number(q.pattern(row,col));
    h.Number(q.duration);h.Count(q.maximumSamples);
    if(q.resetPolicy!=RecognitionResetPolicy::PerTrial && q.resetPolicy!=RecognitionResetPolicy::PreserveNeuronDynamics)
        throw std::invalid_argument("recognition_content_reset_policy");
    h.Byte(q.resetPolicy==RecognitionResetPolicy::PerTrial?0:1);h.Byte(q.recordThresholdPotential?1:0);
    h.Text(o.modelBefore);h.Text(o.modelAfter);h.Text(o.reason);
    h.Text(o.thresholdPotentialPath);h.Text(o.thresholdPotentialClass);
    h.Number(o.begin);h.Number(o.end);h.Number(o.closedAt);h.Number(o.frequencyHz);
    h.Byte(o.armed?1:0);h.Byte(o.complete?1:0);h.Byte(o.valid?1:0);
    h.Numbers(o.stimulusTimes);h.Numbers(o.spikeTimes);
    h.Count(q.recording?o.recordedSampleCount:o.samples.size());
    NativeRecognitionSampleCursor cursor(o);
    while(const auto* sample=cursor.Next()) {
        h.Number(sample->time);h.Number(sample->stimulus);h.Number(sample->ltOutput);
        if(q.recordThresholdPotential)h.Number(sample->thresholdPotential);
        h.Numbers(sample->somaPotentials);h.Numbers(sample->stimulusHistory);h.Numbers(sample->spikeHistory);
    }
    return h.Finish();
}
}
