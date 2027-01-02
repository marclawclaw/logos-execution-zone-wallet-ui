#pragma once

#include <functional>
#include <memory>

#include <QHash>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QVariantList>

#include "token_book.h"
#include "token_state.h"

class LEZWalletAccountModel;
struct LogosModules;

// What tokens each public account holds, read from the sequencer into the account model's `tokens`
// role. The sequencer has no list of an account's holdings, so three places are looked at:
//   - the account's own state: an account can itself be a holding;
//   - its associated holding (an address the ATA program derives) of every token in the book;
//   - its newest transactions, once the Explorer can read them: a holding named there joins the
//     book if its address proves it is this account's.
//
// A private account is never asked about, nor is a holding derived from one: the question alone
// would tell the sequencer whose it is. Accounts come from the model's public ones only, and
// fetch() refuses a private one's id wherever it came from.
//
// Nothing here waits: every read is one of lez_core's asynchronous calls, one at a time, so the
// wallet's own calls run in between. lez_core answers "" both for an account that isn't on chain
// and for a read that failed, so an empty answer keeps what was shown.
class TokenHoldings : public QObject {
    Q_OBJECT
public:
    // The Explorer's reads: whether its source is up to date, and an account's (Base58) newest
    // transactions, as maps with `accounts` [{accountId, programAccountId}].
    struct Transactions {
        std::function<bool()> ready;
        std::function<void(const QString& account, std::function<void(const QVariantList&)> done)> newest;
    };

    TokenHoldings(LEZWalletAccountModel* accounts, TokenBook* book, Transactions transactions, QObject* parent = nullptr);

    void attach(LogosModules* modules) { m_modules = modules; }
    // The open wallet's sequencer (bare URL), and the ATA program its network ships with ("" none).
    // Another network's tokens are taken off the list.
    void setNetwork(const QString& sequencer, const QString& ataProgram);

    // Read every public account's tokens; nothing while a read is under way.
    void read();
    // As read(), and again after the one under way: something changed that it may have missed.
    void readAgain();
    // Look through each public account's transactions too, once, when they can be read.
    void discover();
    // The app is closing: nothing is asked or answered from here on.
    void stop();

    // Follow a token by its mint id, as typed, kept by `holdingProgram` ("" for the network's, or
    // one in the book). Answered by added(ticket, code), as LEZWalletBackend.rep says.
    void add(int ticket, const QString& mint, const QString& holdingProgram);

    // One account from the sequencer. `answered` is false when the call itself failed; not found
    // is an account that isn't there or couldn't be read.
    using Fetched = std::function<void(bool answered, const token_state::Account& account)>;
    void fetch(const QString& accountId, Fetched done);

    // The ATA program for `program`'s tokens: the network's, else one the person typed or approved
    // for that token program; "" when none is known.
    QString holdingProgramFor(const QString& program) const;
    // Whether `holdingProgram` is one of those, and not only found on chain.
    bool trusts(const QString& program, const QString& holdingProgram) const;

    // What the person is asked before `token`, called `name` on the chain, is listed: as
    // LEZWalletBackend.rep's tokenOffered, without the request.
    QVariantMap offer(const TokenBook::Token& token, const QString& name) const;

    // The name of the token `definition` under `program`; null when there is no such token, or it
    // couldn't be read.
    void readName(const QString& program, const QString& definition, std::function<void(const QString* name)> done);

signals:
    void added(int ticket, const QString& code);

private:
    struct Holding {
        QString address, program, holdingProgram, definition, balance;
    };
    // One account's read, in steps; the callbacks share it.
    struct Reading {
        QString account;
        QVector<Holding> found;
        // From its transactions: accounts that may be holdings, with the programs named on each,
        // and the programs that may have derived them.
        QVector<QPair<QString, QStringList>> candidates;
        QStringList holdingPrograms;
        QVector<TokenBook::Token> associated;
        qsizetype at = 0;  // in the step's list
    };

    void nextAccount();
    void readOwnState(const std::shared_ptr<Reading>& r);
    void lookAtTransactions(const std::shared_ptr<Reading>& r);
    void checkCandidates(const std::shared_ptr<Reading>& r);
    void readAssociated(const std::shared_ptr<Reading>& r);
    void readNextAssociated(const std::shared_ptr<Reading>& r);
    void nameDefinitions(const std::shared_ptr<Reading>& r);
    void publish(const Reading& r);
    // What the model already shows at `address`, for an answer that says nothing.
    QVector<Holding> lastKnown(const QString& account, const QString& address) const;
    // lez_core doesn't answer: the rest waits for the next read().
    void endRound();

    LEZWalletAccountModel* m_accounts;
    TokenBook* m_book;
    Transactions m_transactions;
    LogosModules* m_modules = nullptr;
    QString m_network, m_ataProgram;
    // Bumped when the network changes or the app closes: an answer from before is dropped.
    quint64 m_generation = 0;
    bool m_stopped = false;

    bool m_reading = false;
    bool m_again = false;
    QQueue<QString> m_queue;
    QSet<QString> m_undiscovered;
    // A definition's name never changes: read once per token, by "<program>:<definition>".
    QHash<QString, QString> m_names;
};
