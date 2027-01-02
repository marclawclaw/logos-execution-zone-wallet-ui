#include "token_send.h"

#include <QVariantMap>

#include "logos_sdk.h"

#include "LEZWalletAccountModel.h"
#include "token_holdings.h"

using token_state::Account;

namespace {
// lez_core simulates the transaction, then sends it: both on the sequencer's time.
constexpr int kSendTimeoutMs = 180000;
}  // namespace

TokenSend::TokenSend(const LEZWalletAccountModel* accounts, TokenHoldings* tokens, QObject* parent)
    : QObject(parent), m_accounts(accounts), m_tokens(tokens) {}

TokenSend::Source TokenSend::sourceOf(const QString& from, const QString& token) const {
    for (const QVariant& entry : m_accounts->tokensOf(from)) {
        const QVariantMap row = entry.toMap();
        const auto text = [&row](const char* field) { return row.value(QLatin1String(field)).toString(); };
        if (text("key") != token)
            continue;
        const QString definition = text("definition"), program = text("program"), keeper = text("holdingProgram");
        return {definition, program, text("holding"), keeper, m_tokens->newHoldingProgram(program, definition, keeper)};
    }
    return {};
}

void TokenSend::look(const QString& accountId, const QString& witness, std::function<void(Read, const Account&)> done) {
    m_tokens->fetch(accountId, [this, accountId, witness, done = std::move(done)](bool, const Account& account) {
        if (account.found) {
            done(Read::Found, account);
            return;
        }
        m_tokens->fetch(witness, [this, accountId, done](bool, const Account& present) {
            if (!present.found) {
                done(Read::Unreadable, {});
                return;
            }
            m_tokens->fetch(accountId, [done](bool answered, const Account& again) {
                done(again.found ? Read::Found : answered ? Read::Missing : Read::Unreadable, again);
            });
        });
    });
}

void TokenSend::findRecipient(int ticket, const QString& from, const QString& token, const QString& to) {
    const auto refuse = [this, ticket](const char* state) { emit recipientFound(ticket, QLatin1String(state), {}); };
    const Source source = sourceOf(from, token);
    const QString owner = token_state::idFromText(to);
    if (!source.valid() || owner.isEmpty()) {
        refuse(owner.isEmpty() ? "bad_address" : "gone");
        return;
    }
    if (owner == from || owner == source.holding) {
        refuse("self");
        return;
    }
    // Answered here: asking about the account, or its holding, would tell the sequencer whose it is.
    if (!m_accounts->isPublicAccount(owner, true)) {
        refuse("private");
        return;
    }
    look(owner, source.holding, [this, ticket, source, owner, refuse](Read read, const Account& account) {
        if (read == Read::Unreadable) {
            refuse("unreadable");
            return;
        }
        const auto holding = account.holdingUnder(source.program);
        if (holding && holding->definition == source.definition) {
            emit recipientFound(ticket, QStringLiteral("ready"), owner);
            return;
        }
        // Only an account that somebody holds a key of can spend what its associated holding gets. The
        // wallet's own do; anyone else's must be on chain, as one that isn't may be a private account,
        // and be none of the accounts that no key signs for.
        if (!m_accounts->publicAccountIds().contains(owner)) {
            const char* problem = read == Read::Missing      ? "unseen"
                                  : account.isProgram()        ? "program"
                                  : account.isSomeDefinition() ? "token"
                                  : account.isSomeHolding()    ? "other_token"
                                  : account.looksProgramOwned() ? "program_owned"
                                                               : nullptr;
            if (problem) {
                refuse(problem);
                return;
            }
        }
        findHolding(ticket, source, owner);
    });
}

void TokenSend::findHolding(int ticket, const Source& source, const QString& owner) {
    // Made only under the first, but one that is there already under the sender's own is paid too.
    QStringList programs{source.recipientProgram, source.holdingProgram};
    programs.removeDuplicates();
    programs.removeAll(QString());
    lookForHolding(ticket, source, owner, programs);
}

void TokenSend::lookForHolding(int ticket, const Source& source, const QString& owner, QStringList programs) {
    if (programs.isEmpty()) {
        emit recipientFound(ticket, QLatin1String(source.recipientProgram.isEmpty() ? "no_program" : "create"), {});
        return;
    }
    const QString address = token_state::holdingAddress(programs.takeFirst(), source.program, owner, source.definition);
    look(address, source.holding, [this, ticket, source, owner, programs, address](Read read, const Account& account) {
        const auto holding = account.holdingUnder(source.program);
        if (holding && holding->definition == source.definition)
            emit recipientFound(ticket, QStringLiteral("ready"), address);
        else if (read == Read::Unreadable || holding)
            emit recipientFound(ticket, QLatin1String(holding ? "other_token" : "unreadable"), {});
        else
            lookForHolding(ticket, source, owner, programs);
    });
}

QString TokenSend::transfer(const QString& from, const QString& token, const QString& toHolding, const QString& amount,
                            const QString& feeParamsJson, bool dryRun) {
    const Source source = sourceOf(from, token);
    if (!source.valid())
        return tr("This account doesn't hold that token any more.");
    if (source.holdingProgram.isEmpty())
        return send({{from, source.program, true}, {toHolding, source.program}},
                    token_state::transferMessage(toHolding, amount), feeParamsJson, dryRun);
    return send({{from, source.holdingProgram, true}, {source.holding, source.program}, {toHolding, source.program}},
                token_state::ataTransferMessage(source.program, source.definition, toHolding, amount), feeParamsJson,
                dryRun);
}

QString TokenSend::createHolding(const QString& from, const QString& token, const QString& owner,
                                 const QString& feeParamsJson, bool dryRun) {
    const Source source = sourceOf(from, token);
    if (!source.valid())
        return tr("This account doesn't hold that token any more.");
    const QString address = token_state::holdingAddress(source.recipientProgram, source.program, owner, source.definition);
    if (address.isEmpty())
        return tr("The program that keeps people's holdings of this token isn't known.");
    return send({{from, source.recipientProgram, true}, {address, source.program}, {source.definition, source.program}},
                token_state::ataCreateMessage(source.program, owner, source.definition), feeParamsJson, dryRun);
}

QString TokenSend::send(const QList<Mention>& mentions, const QByteArray& message, const QString& feeParamsJson,
                        bool dryRun) {
    if (message.isEmpty())
        return tr("Invalid amount or recipient.");
    if (!m_modules)
        return tr("The wallet isn't ready yet.");
    QStringList accounts, programs;
    QList<bool> signers;
    for (const Mention& m : mentions) {
        accounts << m.account;
        programs << m.program;
        signers << m.signs;
    }
    logos::CallError failed;
    const QString result = m_modules->lez_core.send_generic_public_transaction(
        accounts, 0, signers, message, mentions.first().account, programs, feeParamsJson, dryRun, &failed,
        Timeout(kSendTimeoutMs));
    if (failed.ok() && !result.isEmpty())
        return result;
    return dryRun ? tr("The wallet didn't answer.")
                  : tr("The wallet didn't answer. This may have been sent all the same: look at the balance before "
                       "you send it again.");
}
