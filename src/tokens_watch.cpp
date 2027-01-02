#include "tokens_watch.h"

#include <cmath>

#include <QJsonDocument>

#include "deposit_target.h"
#include "token_state.h"
#include "wallet_request.h"

namespace tokens_watch {

using wallet_request::badRequest;
using wallet_request::Check;

namespace {

Check readId(const QJsonObject& token, const QString& field, QString& id) {
    id = token.value(field).toString().toLower();
    if (!deposit_target::isHex32(id.toStdString()))
        return badRequest(QStringLiteral("token.%1 is not 64 hex characters").arg(field));
    return std::nullopt;
}

Check read(const QString& paramsJson, qint64 nowSecs, Request& r) {
    const QJsonDocument doc = QJsonDocument::fromJson(paramsJson.toUtf8());
    if (!doc.isObject())
        return badRequest(QStringLiteral("the parameters are not a JSON object"));
    const QJsonObject params = doc.object();
    if (const Check bad = wallet_request::readPurpose(params, r.purpose))
        return bad;

    const QJsonObject token = params.value(QStringLiteral("token")).toObject();
    if (token.value(QStringLiteral("schema")).toString() != QLatin1String("lez.token.v1"))
        return badRequest(QStringLiteral("token.schema is not lez.token.v1"));
    if (const Check bad = wallet_request::readChain(token.value(QStringLiteral("chain")), QStringLiteral("token.chain"), r.chain))
        return bad;
    if (const Check bad = readId(token, QStringLiteral("definition"), r.token.definition))
        return bad;
    if (const Check bad = readId(token, QStringLiteral("program"), r.token.program))
        return bad;
    if (const Check bad = readId(token, QStringLiteral("holdingProgram"), r.token.holdingProgram))
        return bad;
    r.token.symbol = token.value(QStringLiteral("symbol")).toString();
    if (!token_state::validSymbol(r.token.symbol))
        return badRequest(QStringLiteral("token.symbol is not a letter followed by up to 15 letters, digits, \"-\", \"_\" or \".\", or reads as the native token's"));
    const QJsonValue decimals = token.value(QStringLiteral("decimals"));
    if (!decimals.isDouble() || decimals.toDouble() != std::floor(decimals.toDouble())
        || !token_state::validDecimals(decimals.toInt(-1)))
        return badRequest(QStringLiteral("token.decimals is not a whole number from 0 to 30"));
    r.token.decimals = decimals.toInt();

    if (const Check bad = wallet_request::readExpiry(params, r.expiresAt))
        return bad;
    if (wallet_request::expired(r.expiresAt, nowSecs))
        return wallet_request::pastExpiry();
    return std::nullopt;
}

}  // namespace

QString intent() { return QStringLiteral("lez.tokens.watch"); }

Parsed parse(const QString& paramsJson, const QString& app, qint64 nowSecs) {
    Parsed p;
    if (const Check bad = read(paramsJson, nowSecs, p.request))
        return {{}, bad->error, bad->why};
    p.request.token.addedBy = app;
    return p;
}

QJsonObject receipt() { return {{QStringLiteral("state"), QStringLiteral("done")}}; }

}  // namespace tokens_watch
