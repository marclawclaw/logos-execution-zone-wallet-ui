#include "token_holdings.h"

#include <QPointer>
#include <QVariantMap>

#include "logos_sdk.h"

#include "LEZWalletAccountModel.h"
#include "explorer/explorer_data.h"

using token_state::Account;

namespace {
// Anyone can send a person any number of made-up tokens: the book takes up to this many, found or
// not, before transactions add no more; and this many accounts are looked at per account's read.
constexpr int kMaxFoundTokens = 64;
constexpr int kMaxCandidates = 32;

QString nameKey(const QString& program, const QString& definition) { return program + QLatin1Char(':') + definition; }
}  // namespace

TokenHoldings::TokenHoldings(LEZWalletAccountModel* accounts, TokenBook* book, Transactions transactions, QObject* parent)
    : QObject(parent), m_accounts(accounts), m_book(book), m_transactions(std::move(transactions)) {}

void TokenHoldings::setNetwork(const QString& sequencer, const QString& ataProgram) {
    m_ataProgram = ataProgram;
    if (sequencer == m_network)
        return;
    m_network = sequencer;
    ++m_generation;
    m_names.clear();
    m_undiscovered.clear();
    endRound();
    m_book->setNetwork(sequencer);
    m_accounts->clearTokens();
}

void TokenHoldings::stop() {
    m_stopped = true;
    ++m_generation;
    endRound();
}

void TokenHoldings::read() {
    if (m_reading || m_stopped || !m_modules || m_network.isEmpty())
        return;
    m_reading = true;
    for (const QString& id : m_accounts->publicAccountIds())
        m_queue.enqueue(id);
    nextAccount();
}

void TokenHoldings::readAgain() {
    m_again = m_reading;
    read();
}

void TokenHoldings::discover() {
    const QStringList ids = m_accounts->publicAccountIds();
    m_undiscovered = QSet<QString>(ids.cbegin(), ids.cend());
}

void TokenHoldings::endRound() {
    m_reading = false;
    m_again = false;
    m_queue.clear();
}

void TokenHoldings::fetch(const QString& accountId, Fetched done) {
    if (m_stopped || !m_modules)
        return;
    const QPointer<TokenHoldings> self(this);
    const quint64 generation = m_generation;
    if (!m_accounts->isPublicAccount(accountId, true)) {
        done(true, {});
        return;
    }
    m_modules->lez_core.get_account_publicAsyncResult(
        accountId, [self, generation, done = std::move(done)](const logos::AsyncResult<QString>& answer) {
            if (self && self->m_generation == generation)
                done(answer.ok(), token_state::readAccount(answer.value));
        });
}

void TokenHoldings::nextAccount() {
    if (!m_queue.isEmpty()) {
        const auto r = std::make_shared<Reading>();
        r->account = m_queue.dequeue();
        readOwnState(r);
        return;
    }
    m_reading = false;
    if (m_again) {
        m_again = false;
        read();
    }
}

void TokenHoldings::readOwnState(const std::shared_ptr<Reading>& r) {
    fetch(r->account, [this, r](bool answered, const Account& account) {
        if (!answered) {
            endRound();
            return;
        }
        if (!account.found)
            r->found = lastKnown(r->account, r->account);
        for (const token_state::ActorState& s : account.states)
            if (const auto holding = token_state::decodeHolding(s.data))
                r->found.append({r->account, s.program, {}, holding->definition, holding->balance});
        if (m_undiscovered.contains(r->account) && m_transactions.ready())
            lookAtTransactions(r);
        else
            readAssociated(r);
    });
}

// A transaction names the accounts it touches, each with the program it is touched under. Spending
// or creating an associated holding names (owner, ATA program) and (holding, token program): any
// two such pairs may be this owner's holding, and checkCandidates() proves which are.
void TokenHoldings::lookAtTransactions(const std::shared_ptr<Reading>& r) {
    const QPointer<TokenHoldings> self(this);
    const quint64 generation = m_generation;
    m_transactions.newest(explorer::accountHexToBase58(r->account), [this, self, generation, r](const QVariantList& txs) {
        if (!self || m_generation != generation)
            return;
        QHash<QString, QStringList> touched;
        for (const QVariant& tx : txs) {
            for (const QVariant& entry : tx.toMap().value(QStringLiteral("accounts")).toList()) {
                const QVariantMap account = entry.toMap();
                const QString id = token_state::idFromText(account.value(QStringLiteral("accountId")).toString());
                const QString program = token_state::idFromText(account.value(QStringLiteral("programAccountId")).toString());
                if (id.isEmpty() || program.isEmpty() || program == QLatin1String(explorer::nativeTokenProgramHex()))
                    continue;
                QStringList& programs = id == r->account ? r->holdingPrograms : touched[id];
                if (!programs.contains(program))
                    programs.append(program);
            }
        }
        // A payment in is often sent by somebody else, and names this account's holding only.
        QStringList known{m_ataProgram};
        for (const TokenBook::Token& token : m_book->tokens())
            known.append(token.holdingProgram);
        for (const QString& program : std::as_const(known))
            if (!program.isEmpty() && !r->holdingPrograms.contains(program))
                r->holdingPrograms.append(program);
        for (auto it = touched.cbegin(); it != touched.cend() && r->candidates.size() < kMaxCandidates; ++it)
            r->candidates.append({it.key(), it.value()});
        r->at = 0;
        checkCandidates(r);
    });
}

void TokenHoldings::checkCandidates(const std::shared_ptr<Reading>& r) {
    if (r->at >= r->candidates.size() || m_book->tokens().size() >= kMaxFoundTokens) {
        m_undiscovered.remove(r->account);
        readAssociated(r);
        return;
    }
    fetch(r->candidates.at(r->at).first, [this, r](bool answered, const Account& account) {
        if (!answered) {
            endRound();
            return;
        }
        const auto [address, programs] = r->candidates.at(r->at++);
        for (const QString& program : programs) {
            const auto holding = account.holdingUnder(program);
            if (!holding)
                continue;
            for (const QString& holdingProgram : std::as_const(r->holdingPrograms)) {
                if (token_state::holdingAddress(holdingProgram, program, r->account, holding->definition) != address)
                    continue;
                readName(program, holding->definition, [this, r, program, holdingProgram, holding](const QString* name) {
                    if (name)
                        m_book->follow(holding->definition, program, holdingProgram, TokenBook::Source::Discovered);
                    checkCandidates(r);
                });
                return;
            }
        }
        checkCandidates(r);
    });
}

void TokenHoldings::readAssociated(const std::shared_ptr<Reading>& r) {
    r->associated = m_book->tokens();
    r->at = 0;
    readNextAssociated(r);
}

void TokenHoldings::readNextAssociated(const std::shared_ptr<Reading>& r) {
    if (r->at >= r->associated.size()) {
        r->at = 0;
        nameDefinitions(r);
        return;
    }
    const TokenBook::Token token = r->associated.at(r->at++);
    const QString address = token_state::holdingAddress(token.holdingProgram, token.program, r->account, token.definition);
    fetch(address, [this, r, token, address](bool answered, const Account& account) {
        if (!answered) {
            endRound();
            return;
        }
        const auto holding = account.holdingUnder(token.program);
        if (!account.found)
            r->found.append(lastKnown(r->account, address));
        else if (holding && holding->definition == token.definition)
            r->found.append({address, token.program, token.holdingProgram, token.definition, holding->balance});
        readNextAssociated(r);
    });
}

// Any program can write bytes on an account that read as a Holding. What the account itself holds
// counts only if its mint is a token of that program; the book's tokens were checked when they
// joined it, and keep their row while the name can't be read.
void TokenHoldings::nameDefinitions(const std::shared_ptr<Reading>& r) {
    if (r->at >= r->found.size()) {
        publish(*r);
        nextAccount();
        return;
    }
    const Holding holding = r->found.at(r->at);
    readName(holding.program, holding.definition, [this, r, own = holding.holdingProgram.isEmpty()](const QString* name) {
        if (!name && own)
            r->found.removeAt(r->at);
        else
            ++r->at;
        nameDefinitions(r);
    });
}

void TokenHoldings::readName(const QString& program, const QString& definition, std::function<void(const QString*)> done) {
    const QString key = nameKey(program, definition);
    const auto known = m_names.constFind(key);
    if (known != m_names.cend()) {
        const QString name = *known;
        done(&name);
        return;
    }
    fetch(definition, [this, key, program, done = std::move(done)](bool, const Account& account) {
        const auto token = account.definitionUnder(program);
        if (!token) {
            done(nullptr);
            return;
        }
        const QString name = token_state::shownName(token->name);
        m_names.insert(key, name);
        done(&name);
    });
}

namespace {
QVariantMap described(const TokenBook::Token& t) {
    return {{QStringLiteral("programAddress"), explorer::accountHexToBase58(t.program)},
            {QStringLiteral("holdingProgramAddress"),
             t.holdingProgram.isEmpty() ? QString() : explorer::accountHexToBase58(t.holdingProgram)},
            {QStringLiteral("symbol"), t.symbol},
            {QStringLiteral("decimals"), t.decimals},
            {QStringLiteral("addedBy"), t.addedBy}};
}
}  // namespace

void TokenHoldings::publish(const Reading& r) {
    QVariantList rows;
    for (const Holding& h : r.found) {
        // What was approved is the token in that holding program's keeping: another one could take
        // the tokens back, so a holding of its is shown unverified.
        const TokenBook::Token* listing = m_book->listing(h.program, h.definition);
        if (listing && !h.holdingProgram.isEmpty() && h.holdingProgram != listing->holdingProgram)
            listing = nullptr;
        QVariantList twins;
        for (const TokenBook::Token& other : m_book->others({h.definition, h.program, h.holdingProgram}))
            twins.append(described(other));
        rows.append(QVariantMap{
            {QStringLiteral("key"), h.program + QLatin1Char(':') + h.address},
            {QStringLiteral("definition"), h.definition},
            {QStringLiteral("definitionAddress"), explorer::accountHexToBase58(h.definition)},
            {QStringLiteral("holding"), h.address},
            {QStringLiteral("program"), h.program},
            {QStringLiteral("programAddress"), explorer::accountHexToBase58(h.program)},
            {QStringLiteral("holdingProgram"), h.holdingProgram},
            {QStringLiteral("holdingProgramAddress"),
             h.holdingProgram.isEmpty() ? QString() : explorer::accountHexToBase58(h.holdingProgram)},
            {QStringLiteral("symbol"), listing ? listing->symbol : QString()},
            {QStringLiteral("name"), m_names.value(nameKey(h.program, h.definition))},
            {QStringLiteral("decimals"), listing ? listing->decimals : -1},
            {QStringLiteral("balance"), h.balance},
            {QStringLiteral("addedBy"), listing ? listing->addedBy : QString()},
            {QStringLiteral("twins"), twins},
        });
    }
    m_accounts->setTokensByAccountId(r.account, rows);
}

QVector<TokenHoldings::Holding> TokenHoldings::lastKnown(const QString& account, const QString& address) const {
    QVector<Holding> known;
    for (const QVariant& entry : m_accounts->tokensOf(account)) {
        const QVariantMap row = entry.toMap();
        const auto text = [&row](const char* field) { return row.value(QLatin1String(field)).toString(); };
        if (text("holding") == address)
            known.append({address, text("program"), text("holdingProgram"), text("definition"), text("balance")});
    }
    return known;
}

QString TokenHoldings::newHoldingProgram(const QString& program, const QString& definition, const QString& current) const {
    // A listing doesn't move the tokens kept by the network's own program.
    if (m_book->trusts(program, definition, current) || (!current.isEmpty() && current == m_ataProgram))
        return current;
    const QString chosen = m_book->holdingProgramFor(program, definition);
    return chosen.isEmpty() ? m_ataProgram : chosen;
}

QVariantMap TokenHoldings::offer(const TokenBook::Token& token, const QString& name) const {
    const TokenBook::Token* listed = m_book->listing(token.program, token.definition);
    QVariantList others;
    for (const TokenBook::Token& other : m_book->others(token))
        if (!listed || !other.sameAs(*listed))
            others.append(described(other));
    // A token that an account itself is a holding of needn't be in the book.
    for (const QString& account : m_accounts->publicAccountIds()) {
        for (const QVariant& entry : m_accounts->tokensOf(account)) {
            const QVariantMap held = entry.toMap();
            const QString program = held.value(QStringLiteral("program")).toString();
            if (held.value(QStringLiteral("definition")).toString() != token.definition || program == token.program)
                continue;
            const QString address = explorer::accountHexToBase58(program);
            if (std::none_of(others.cbegin(), others.cend(), [&](const QVariant& other) {
                    return other.toMap().value(QStringLiteral("programAddress")).toString() == address;
                }))
                others.append(described({token.definition, program, {}}));
        }
    }
    QVariantList sameSymbol;
    for (const TokenBook::Token& t : m_book->tokens()) {
        if (!t.listed() || t.definition == token.definition || !token_state::sameSymbol(t.symbol, token.symbol))
            continue;
        QVariantMap other = described(t);
        other.insert(QStringLiteral("definitionAddress"), explorer::accountHexToBase58(t.definition));
        sameSymbol.append(other);
    }
    QVariantMap offered = described(token);
    offered.insert(QStringLiteral("definitionAddress"), explorer::accountHexToBase58(token.definition));
    offered.insert(QStringLiteral("name"), name);
    offered.insert(QStringLiteral("replaces"), listed ? described(*listed) : QVariantMap());
    offered.insert(QStringLiteral("others"), others);
    offered.insert(QStringLiteral("sameSymbol"), sameSymbol);
    offered.insert(QStringLiteral("networkHoldingProgramAddress"),
                   m_ataProgram.isEmpty() || token.holdingProgram == m_ataProgram ? QString()
                                                                                 : explorer::accountHexToBase58(m_ataProgram));
    return offered;
}

void TokenHoldings::add(int ticket, const QString& mint, const QString& holdingProgram) {
    const QString definition = token_state::idFromText(mint);
    const QString typed = token_state::idFromText(holdingProgram);
    if (definition.isEmpty() || (typed.isEmpty() && !holdingProgram.trimmed().isEmpty())) {
        emit added(ticket, definition.isEmpty() ? QStringLiteral("bad_mint") : QStringLiteral("bad_program"));
        return;
    }
    fetch(definition, [this, ticket, definition, typed](bool, const Account& account) {
        if (!account.found) {
            emit added(ticket, QStringLiteral("missing"));
            return;
        }
        QString code = QStringLiteral("not_token");
        for (const token_state::ActorState& s : account.states) {
            if (!token_state::decodeDefinition(s.data))
                continue;
            const QString keeper = typed.isEmpty() ? m_ataProgram : typed;
            if (keeper.isEmpty()) {
                code = QStringLiteral("need_program");
                break;
            }
            if (m_book->follow(definition, s.program, keeper,
                               typed.isEmpty() ? TokenBook::Source::Discovered : TokenBook::Source::Typed))
                code = QString();
            else if (!code.isEmpty())
                code = QStringLiteral("known");
        }
        emit added(ticket, code);
        if (code.isEmpty())
            readAgain();
    });
}
