// Pure canonical JSON identity encoding, independent of graph capture.
#include "ModelIdentity.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace NmsdkTools {
namespace {
QString F64(double value)
{
    static_assert(sizeof(double) == sizeof(std::uint64_t) && std::numeric_limits<double>::is_iec559,
                  "Model identity requires IEEE754 binary64");
    if(!std::isfinite(value)) throw std::runtime_error("nonfinite_parameter");
    if(value == 0.) value = 0.; // canonicalize negative zero
    std::uint64_t bits; std::memcpy(&bits, &value, sizeof(bits));
    return QString::number(static_cast<qulonglong>(bits), 16).rightJustified(16, QLatin1Char('0'));
}

// Length-framed UTF8 and explicit value tags avoid Qt5/Qt6 JSON number-format
// differences, locale dependence, compiler typeid names and ambiguous joins.
void Frame(QCryptographicHash& destination, const QByteArray& bytes)
{
    destination.addData(QByteArray::number(bytes.size()));
    destination.addData(":", 1);
    destination.addData(bytes);
}

// Feed exactly the original canonical byte sequence to SHA256. Retaining that
// sequence as one QByteArray makes a portable training export allocate another
// document-sized buffer while raw observations and decoded proofs are live.
void Canonical(QCryptographicHash& bytes, const QJsonValue& value)
{
    if(value.isObject())
    {
        bytes.addData("o", 1); const auto object = value.toObject();
        Frame(bytes, QByteArray::number(object.size()));
        for(auto i = object.begin(); i != object.end(); ++i)
        { Frame(bytes, i.key().toUtf8()); Canonical(bytes, i.value()); }
    }
    else if(value.isArray())
    {
        bytes.addData("a", 1); const auto array = value.toArray(); Frame(bytes, QByteArray::number(array.size()));
        for(const auto& element : array) Canonical(bytes, element);
    }
    else if(value.isString()) { bytes.addData("s", 1); Frame(bytes, value.toString().toUtf8()); }
    else if(value.isBool()) bytes.addData(value.toBool() ? "t" : "f", 1);
    else if(value.isDouble()) { bytes.addData("d", 1); Frame(bytes, F64(value.toDouble()).toLatin1()); }
    else if(value.isNull()) bytes.addData("n", 1);
    else throw std::runtime_error("undefined_identity_value");
}

}

QString CanonicalModelDataSha256(const QJsonValue& data)
{
    QCryptographicHash canonical(QCryptographicHash::Sha256); Canonical(canonical, data);
    return QString::fromLatin1(canonical.result().toHex());
}

QString CanonicalModelDataArraySha256(const QJsonObject& data,const QString& key,
    std::size_t count,const std::function<QJsonValue()>& next)
{
    if(!data.contains(key) || !data[key].isArray() || !data[key].toArray().isEmpty() || !next ||
       count>9007199254740991ULL)throw std::invalid_argument("invalid_streamed_identity_array");
    QCryptographicHash canonical(QCryptographicHash::Sha256);
    canonical.addData("o",1);Frame(canonical,QByteArray::number(data.size()));
    for(auto i=data.begin();i!=data.end();++i) {
        Frame(canonical,i.key().toUtf8());
        if(i.key()!=key)Canonical(canonical,i.value());
        else {
            canonical.addData("a",1);Frame(canonical,QByteArray::number(qulonglong(count)));
            for(std::size_t n=0;n<count;++n)Canonical(canonical,next());
        }
    }
    return QString::fromLatin1(canonical.result().toHex());
}

}
