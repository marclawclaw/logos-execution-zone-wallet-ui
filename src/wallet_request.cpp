#include "wallet_request.h"

#include <cmath>

#include <QRegularExpression>

namespace wallet_request {

namespace {
constexpr int kMaxPurpose = 256;
}

Refusal badRequest(const QString& why) { return {QStringLiteral("bad_request"), why}; }
Refusal pastExpiry() { return {QStringLiteral("cancelled"), QStringLiteral("expiresAt has passed")}; }

Check readPurpose(const QJsonObject& params, QString& purpose) {
    const QJsonValue v = params.value(QStringLiteral("purpose"));
    if (!v.isString() || v.toString().trimmed().isEmpty() || v.toString().size() > kMaxPurpose)
        return badRequest(QStringLiteral("purpose is not a text of 1 to 256 characters"));
    purpose = v.toString().trimmed();
    return std::nullopt;
}

Check readChain(const QJsonValue& value, const QString& name, QString& chain) {
    static const QRegularExpression form(QStringLiteral("^lez:[-_a-zA-Z0-9]{1,32}$"));
    if (!value.isString() || !form.match(value.toString()).hasMatch())
        return badRequest(QStringLiteral("%1 is not lez:<reference>").arg(name));
    chain = value.toString();
    return std::nullopt;
}

Check readExpiry(const QJsonObject& params, qint64& expiresAt) {
    const QJsonValue at = params.value(QStringLiteral("expiresAt"));
    if (at.isUndefined())
        return std::nullopt;
    if (!at.isDouble() || !std::isfinite(at.toDouble()) || at.toDouble() < 0)
        return badRequest(QStringLiteral("expiresAt is not a time in seconds"));
    // 0 is the epoch itself, long past, and not expiresAt's "none".
    if (at.toDouble() < 1)
        return pastExpiry();
    expiresAt = static_cast<qint64>(at.toDouble());
    return std::nullopt;
}

bool expired(qint64 expiresAt, qint64 nowSecs) { return expiresAt > 0 && nowSecs >= expiresAt; }

bool servesChain(const QString& chain, const QString& networkKey) {
    if (networkKey == QLatin1String("local"))
        return chain == QLatin1String("lez:local") || chain == QLatin1String("lez:regtest");
    for (const QLatin1String known : {QLatin1String("testnet"), QLatin1String("devnet"), QLatin1String("custom")})
        if (networkKey == known)
            return chain == QLatin1String("lez:") + known;
    return false;
}

}  // namespace wallet_request
