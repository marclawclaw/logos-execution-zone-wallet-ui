#pragma once

#include <functional>

#include <QObject>
#include <QString>
#include <QStringList>

#include "token_state.h"

class LEZWalletAccountModel;
class TokenHoldings;
struct LogosModules;

// Sends a token an account holds. A holding is paid, not an account, so there are two steps: who
// gets it (findRecipient), then the transfer, after the recipient's holding is made where there is
// none. Both are public transactions that the sending account signs and pays the fee of.
//
// `from` is one of the wallet's public accounts and `token` a key from its `tokens` role.
class TokenSend : public QObject {
    Q_OBJECT
public:
    TokenSend(const LEZWalletAccountModel* accounts, TokenHoldings* tokens, QObject* parent = nullptr);

    void attach(LogosModules* modules) { m_modules = modules; }

    // Where `token` sent to the account `to` would land: answered by recipientFound, as
    // LEZWalletBackend.rep says. Not answered when the network changes or the app closes first.
    void findRecipient(int ticket, const QString& from, const QString& token, const QString& to);

    // `amount` in base units. The result is lez_core's JSON, or words for what went wrong here.
    QString transfer(const QString& from, const QString& token, const QString& toHolding, const QString& amount,
                     const QString& feeParamsJson, bool dryRun);
    // Makes `owner`'s associated holding of `token`; one that exists is kept as it is.
    QString createHolding(const QString& from, const QString& token, const QString& owner,
                          const QString& feeParamsJson, bool dryRun);

signals:
    void recipientFound(int ticket, const QString& state, const QString& holding);

private:
    struct Source {
        QString definition, program, holding;
        // The ATA program that keeps this holding and spends it, "" when the account itself is it.
        QString holdingProgram;
        // The one a holding is made under for the recipient (TokenHoldings::newHoldingProgram): never
        // one that was only found on chain, where anyone can put one that takes the tokens back. ""
        // when none is known.
        QString recipientProgram;
        bool valid() const { return !holding.isEmpty(); }
    };
    struct Mention {
        QString account, program;
        bool signs = false;
    };
    enum class Read { Found, Missing, Unreadable };

    Source sourceOf(const QString& from, const QString& token) const;
    // lez_core answers "" both for an account that isn't there and for a read that failed: missing
    // is one still empty after `witness`, which exists, has been read.
    void look(const QString& accountId, const QString& witness,
              std::function<void(Read, const token_state::Account&)> done);
    void findHolding(int ticket, const Source& source, const QString& owner);
    void lookForHolding(int ticket, const Source& source, const QString& owner, QStringList programs);
    // The first mention receives `message`.
    QString send(const QList<Mention>& mentions, const QByteArray& message, const QString& feeParamsJson, bool dryRun);

    const LEZWalletAccountModel* m_accounts;
    TokenHoldings* m_tokens;
    LogosModules* m_modules = nullptr;
};
