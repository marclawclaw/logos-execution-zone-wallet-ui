#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QVector>

// lez.accounts.select, LIP 601 (LEZ-WALLET-INTENTS) on the envelope of ACTION-INTENTS: another app
// asks the person to choose which of their accounts it may name. What the request must hold, what
// the wallet serves, and the receipt that answers it. Qt Core only, so tests/backend/
// accounts_select_test.cpp checks it alone; LezIntents holds the request and the backend picks.
//
//   params   { purpose, effect: { schema: "lez.accounts.v1", chain: "lez:<network>", kinds?, count?,
//              id? }, expect?, exact?, refs?, expiresAt?, ... }
//   receipt  { state: "done", effect: <effect digest>, accounts: [{ ref, kind: "public", label? }],
//              disclosed: [], refs: [...] }
//
// Only public accounts are offered: a private account's handle is derived from the wallet's seed,
// which the LEZ App does not hold, so a request for private accounts alone is refused and one for
// both gets the public ones.
namespace accounts_select {

// The intent, as metadata.json provides it.
QString intent();
// The effect's schema id.
QString schema();

// One account the person picked: its id (64 hex) and its name in the wallet ("" for none).
struct Account {
    QString idHex;
    QString label;
};

// A request that passed `parse`, as the dialog and the receipt need it.
struct Request {
    QString purpose;        // the requester's words, 1 to 256 characters
    QString chain;          // as the requester wrote it: "lez:<reference>"
    bool many = false;      // count: "many"; the default is one
    QString id;             // "", "handle" or "account": only a private account's ref differs
    QJsonObject effect;
    QString digest;         // the effect digest, hex
    QJsonArray refs;        // the requester's opaque strings, returned in the receipt
    qint64 expiresAt = 0;   // seconds since the epoch; 0 for none
};

// `error` is an intents_module error, or "" when `request` is good: bad_request (a value that does
// not parse, a digest that does not match `expect.effect`), failed (well-formed, but this wallet
// serves nothing of it: legs, or kinds without "public"), cancelled (past `expiresAt`). `why`
// says so for the log.
struct Parsed {
    Request request;
    QString error;
    QString why;
};
Parsed parse(const QString& paramsJson, qint64 nowSecs);

// Past `expiresAt`: the provider must not act, and answers cancelled.
bool expired(const Request& request, qint64 nowSecs);

// Whether this wallet serves `chain` on its network (metadata.json's / Settings' names: testnet,
// devnet, local, custom; "" before a wallet is open). zXMR names its chain by its own network, and
// its regtest is a local chain, so "lez:regtest" is also local's. Anything else is refused.
bool servesChain(const QString& chain, const QString& networkKey);

// The effect digest: SHA-256 of the deterministic CBOR (dCBOR) of
// ["logos.action.effect.v1", {"intent": <intent>, "effect": <effect>}], hex. Empty when the effect
// holds a number that is not an integer within +-(2^53-1).
QString effectDigest(const QString& intentName, const QJsonObject& effect);
// dCBOR of a JSON value: map keys sorted bytewise by their encoding, shortest integers, definite
// lengths, text in NFC. Empty (and `ok` false) for a number that is no integer in range.
QByteArray dcbor(const QJsonValue& value, bool* ok = nullptr);

// The receipt for the accounts the person picked. Empty, with `error` set (count: one allows one,
// many at least one; no account twice; an id that is not 64 hex), when the picks break the request.
QJsonObject receipt(const Request& request, const QVector<Account>& picked, QString* error = nullptr);

}  // namespace accounts_select
