#pragma once

#include <QJsonObject>
#include <QString>

#include "token_book.h"

// lez.tokens.watch: another app asks the person to list a token, so the wallet shows its symbol
// and decimals, which the chain doesn't have. What the request must hold; Qt Core only, so
// tests/backend/tokens_watch_test.cpp checks it alone. LezIntents holds the request, the person
// decides, and the token joins the TokenBook.
//
//   params  { purpose, token: { schema: "lez.token.v1", chain: "lez:<network>", definition,
//             program, holdingProgram, symbol, decimals }, expiresAt? }
//           definition (the mint), program (its token program) and holdingProgram (the program
//           that derives people's holdings of it) are 64 hex characters, symbol is a letter
//           and up to 15 more ASCII letters, digits, "-", "_" or ".", and doesn't read as the native
//           token's, decimals 0 to 30, expiresAt seconds since the epoch
//   result  { state: "done" }
//
// Errors: bad_request (a value that doesn't parse), failed (another chain than the wallet's, or no
// such token on it), cancelled (the person declined, or expiresAt passed). A token listed with the
// same values already is answered done without asking again.
namespace tokens_watch {

// The intent, as metadata.json provides it.
QString intent();

struct Request {
    QString purpose;
    QString chain;
    TokenBook::Token token;  // addedBy is the asking app
    qint64 expiresAt = 0;    // seconds since the epoch; 0 for none
};

// `error` is an intents_module error, or "" when `request` is good; `why` says so for the log.
struct Parsed {
    Request request;
    QString error;
    QString why;
};
Parsed parse(const QString& paramsJson, const QString& app, qint64 nowSecs);

QJsonObject receipt();

}  // namespace tokens_watch
