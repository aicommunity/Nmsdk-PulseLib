#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <cstddef>

namespace NMSDK::TimeLearner {
// Transport only. The blob key and all primary references still hash the exact
// uncompressed CSV, and every record must undergo its ordinary semantic replay.
inline constexpr const char* CompositePrimaryZlibEncoding="zlib-rfc1950-base64-v1";
QJsonObject EncodeNativeCompositePrimaryBlob(const QByteArray&,bool compressed=false);
std::size_t NativeCompositePrimaryBlobBytes(const QJsonObject&);
QByteArray DecodeNativeCompositePrimaryBlob(const QJsonObject&,std::size_t maximumBytes);
}
