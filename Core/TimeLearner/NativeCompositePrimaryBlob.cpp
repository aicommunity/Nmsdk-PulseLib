#include "NativeCompositePrimaryBlob.h"
#include <QStringList>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <zlib.h>

namespace NMSDK::TimeLearner {
namespace {
void Require(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
std::size_t Count(const QJsonValue& value) {
    Require(value.isDouble(),"composite_blob_count");const auto n=value.toDouble();
    Require(std::isfinite(n) && n>=0. && n<=9007199254740991. &&
        n<=double(std::numeric_limits<std::size_t>::max()) && std::floor(n)==n,"composite_blob_count");
    return std::size_t(n);
}
bool Compressed(const QJsonObject& blob) {
    const bool encoded=blob.contains("encoding");
    auto keys=QString::fromLatin1(encoded?"bytes base64 encoding encoded_bytes":"bytes base64").split(' ');keys.sort();
    Require(blob.keys()==keys && blob["base64"].isString(),"composite_blob_fields");
    if(encoded)Require(blob["encoding"]==QJsonValue(CompositePrimaryZlibEncoding),"composite_blob_encoding");
    return encoded;
}
}
std::size_t NativeCompositePrimaryBlobBytes(const QJsonObject& blob) {
    (void)Compressed(blob);return Count(blob["bytes"]);
}
QJsonObject EncodeNativeCompositePrimaryBlob(const QByteArray& bytes,bool compressed) {
    if(!compressed)return {{"bytes",double(bytes.size())},{"base64",QString::fromLatin1(bytes.toBase64())}};
    Require(bytes.size()>0 && bytes.size()<=std::numeric_limits<int>::max(),"composite_blob_plain_size");
    const auto bound=compressBound(uLong(bytes.size()));
    Require(bound<=uLong(std::numeric_limits<int>::max()),"composite_blob_encoded_size");
    QByteArray encoded;encoded.resize(int(bound));uLongf size=bound;
    const auto code=compress2(reinterpret_cast<Bytef*>(encoded.data()),&size,
        reinterpret_cast<const Bytef*>(bytes.constData()),uLong(bytes.size()),Z_BEST_SPEED);
    Require(code==Z_OK,"composite_blob_compression_failed");encoded.resize(int(size));
    return {{"bytes",double(bytes.size())},{"encoding",CompositePrimaryZlibEncoding},
        {"encoded_bytes",double(encoded.size())},{"base64",QString::fromLatin1(encoded.toBase64())}};
}
QByteArray DecodeNativeCompositePrimaryBlob(const QJsonObject& blob,std::size_t maximumBytes) {
    const bool compressed=Compressed(blob);const auto size=Count(blob["bytes"]);
    Require(size<=maximumBytes && size<=std::size_t(std::numeric_limits<int>::max()),"composite_blob_plain_budget");
    const auto stored=compressed?Count(blob["encoded_bytes"]):size;
    Require(stored<=std::size_t(std::numeric_limits<int>::max()),"composite_blob_encoded_size");
    const auto text=blob["base64"].toString();
    Require(std::size_t(text.size())==4*((stored+2)/3),"composite_blob_base64_size");
    const auto encoded=text.toLatin1();const auto packed=QByteArray::fromBase64(encoded);
    Require(std::size_t(packed.size())==stored && packed.toBase64()==encoded,"composite_blob_base64");
    if(!compressed)return packed;
    Require(size>0 && stored>0,"composite_blob_empty_compressed");
    // Fixed output allocation: a false declared length cannot cause unbounded
    // growth. Reject truncation, over-expansion, concatenation and trailing data.
    QByteArray plain;plain.resize(int(size));z_stream stream{};
    stream.next_in=reinterpret_cast<Bytef*>(const_cast<char*>(packed.constData()));stream.avail_in=uInt(packed.size());
    stream.next_out=reinterpret_cast<Bytef*>(plain.data());stream.avail_out=uInt(plain.size());
    Require(inflateInit(&stream)==Z_OK,"composite_blob_inflate_init");
    const auto code=inflate(&stream,Z_FINISH);
    const bool complete=code==Z_STREAM_END && stream.total_out==size && stream.avail_in==0;
    const auto ended=inflateEnd(&stream);
    Require(complete && ended==Z_OK,"composite_blob_compressed_content");return plain;
}
}
