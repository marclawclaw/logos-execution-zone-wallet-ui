#pragma once

#include <optional>

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

// What the requests the person decides here have in common (lez.accounts.select,
// lez.tokens.watch): the requester's words, the chain it means, and when it stops waiting. Qt Core
// only; accounts_select.* and tokens_watch.* read the rest of each.
namespace wallet_request {

// Why a request isn't shown: an intents_module error, and why, for the log.
struct Refusal {
    QString error;
    QString why;
};
using Check = std::optional<Refusal>;

Refusal badRequest(const QString& why);
Refusal pastExpiry();

// `purpose`: the requester's words, 1 to 256 characters, trimmed.
Check readPurpose(const QJsonObject& params, QString& purpose);
// A chain id, "lez:<reference>"; `name` is the field's, for the log.
Check readChain(const QJsonValue& value, const QString& name, QString& chain);
// `expiresAt`: seconds since the epoch, 0 when absent. It may have passed: see expired().
Check readExpiry(const QJsonObject& params, qint64& expiresAt);

// Past `expiresAt`: the provider must not act, and answers cancelled.
bool expired(qint64 expiresAt, qint64 nowSecs);

// Whether this wallet serves `chain` on its network (metadata.json's / Settings' names: testnet,
// devnet, local, custom; "" before a wallet is open). zXMR names its chain by its own network, and
// its regtest is a local chain, so "lez:regtest" is also local's. Anything else is refused.
bool servesChain(const QString& chain, const QString& networkKey);

}  // namespace wallet_request
