#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// lez.accounts.automate: another app asks the person to let a module sign some steps of one
// program with one of their public accounts, by itself. Checked here before anything is shown:
// every field is needed and none other is taken, as what the person allows is what the sheet says.
// Qt Core only, so tests/backend/accounts_automate_test.cpp checks it alone.
//
//   params  { purpose, module, account, program, instructions: [..] }
//   answer  { state: "granted", id, module, account, expiresAt: <unix secs> | null }
namespace accounts_automate {

// A request that passed `parse`, as the sheet shows it and the grant names it.
struct Request {
    QString purpose;           // the requester's words: one line, 1 to 256 characters
    QString module;            // the module that would sign
    QString account;           // 64 lowercase hex
    QString program;           // 64 lowercase hex: the only program it may call
    QStringList instructions;  // 1 to 16, each once
};

// `error` is "" when `request` is good, else bad_request, with `why` for the log.
struct Parsed {
    Request request;
    QString error;
    QString why;
};
Parsed parse(const QString& paramsJson);

// The answer once the module took the grant `id`; `expiresAt` 0 for no end date.
QJsonObject granted(const Request& request, const QString& id, qint64 expiresAt);

}  // namespace accounts_automate
