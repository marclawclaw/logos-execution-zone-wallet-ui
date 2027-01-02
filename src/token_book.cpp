#include "token_book.h"

#include <algorithm>

#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QUrl>

#include "deposit_target.h"
#include "token_state.h"

namespace {
const char TOKENS_GROUP[] = "tokens";

QString settingsKey(const QString& sequencer) { return QString::fromLatin1(QUrl::toPercentEncoding(sequencer)); }
}  // namespace

TokenBook::TokenBook(const QString& organization, const QString& application)
    : m_organization(organization), m_application(application) {}

void TokenBook::setNetwork(const QString& sequencer) {
    if (sequencer == m_network)
        return;
    m_network = sequencer;
    m_tokens.clear();
    if (sequencer.isEmpty())
        return;
    QSettings s(m_organization, m_application);
    s.beginGroup(QLatin1String(TOKENS_GROUP));
    for (const QJsonValue& entry : QJsonDocument::fromJson(s.value(settingsKey(sequencer)).toByteArray()).array()) {
        const Token token = fromJson(entry.toObject());
        if (valid(token) && !has(token) && !(token.listed() && listing(token.program, token.definition)))
            m_tokens.append(token);
    }
}

bool TokenBook::has(const Token& token) const {
    return std::any_of(m_tokens.cbegin(), m_tokens.cend(), [&](const Token& t) { return t.sameAs(token); });
}

const TokenBook::Token* TokenBook::listing(const QString& program, const QString& definition) const {
    const auto it = std::find_if(m_tokens.cbegin(), m_tokens.cend(),
                                 [&](const Token& t) { return t.listed() && t.isToken(program, definition); });
    return it == m_tokens.cend() ? nullptr : &*it;
}

bool TokenBook::lists(const Token& token) const {
    const Token* known = listing(token.program, token.definition);
    return known && known->sameAs(token) && known->symbol == token.symbol && known->decimals == token.decimals;
}

QString TokenBook::holdingProgramFor(const QString& program, const QString& definition) const {
    if (const Token* listed = listing(program, definition))
        return listed->holdingProgram;
    const auto typed = std::find_if(m_tokens.crbegin(), m_tokens.crend(), [&](const Token& t) {
        return t.isToken(program, definition) && t.source == Source::Typed;
    });
    return typed == m_tokens.crend() ? QString() : typed->holdingProgram;
}

bool TokenBook::trusts(const QString& program, const QString& definition, const QString& holdingProgram) const {
    return std::any_of(m_tokens.cbegin(), m_tokens.cend(), [&](const Token& t) {
        return t.isToken(program, definition) && t.holdingProgram == holdingProgram && t.source != Source::Discovered;
    });
}

QVector<TokenBook::Token> TokenBook::others(const Token& token) const {
    QVector<Token> found;
    for (const Token& t : m_tokens)
        if (t.definition == token.definition && !t.sameAs(token))
            found.append(t);
    return found;
}

bool TokenBook::follow(const QString& definition, const QString& program, const QString& holdingProgram, Source source) {
    const Token token{definition, program, holdingProgram, {}, -1, {}, source};
    if (m_network.isEmpty() || !valid(token))
        return false;
    const auto known = std::find_if(m_tokens.cbegin(), m_tokens.cend(), [&](const Token& t) { return t.sameAs(token); });
    if (known != m_tokens.cend()) {
        if (known->source != Source::Discovered || source != Source::Typed)
            return false;
        m_tokens.erase(known);
    }
    m_tokens.append(token);
    save();
    return true;
}

bool TokenBook::list(const Token& token) {
    if (m_network.isEmpty() || !token.listed() || !valid(token))
        return false;
    // The replaced listing's holding program isn't the approved one any more.
    for (Token& t : m_tokens)
        if (t.listed() && t.isToken(token.program, token.definition))
            t = Token{t.definition, t.program, t.holdingProgram, {}, -1, {}, Source::Discovered};
    m_tokens.removeIf([&](const Token& t) { return t.sameAs(token); });
    m_tokens.append(token);
    m_tokens.last().source = Source::Approved;
    save();
    return true;
}

bool TokenBook::valid(const Token& t) {
    for (const QString& id : {t.definition, t.program, t.holdingProgram})
        if (id != id.toLower() || !deposit_target::isHex32(id.toStdString()))
            return false;
    return t.listed() ? token_state::validSymbol(t.symbol) && token_state::validDecimals(t.decimals)
                      : t.symbol.isEmpty() && t.decimals == -1;
}

QJsonObject TokenBook::toJson(const Token& t) {
    QJsonObject o{{QStringLiteral("definition"), t.definition},
                  {QStringLiteral("program"), t.program},
                  {QStringLiteral("holdingProgram"), t.holdingProgram},
                  {QStringLiteral("source"), t.source == Source::Approved ? QStringLiteral("approved")
                                             : t.source == Source::Typed  ? QStringLiteral("typed")
                                                                          : QStringLiteral("discovered")}};
    if (t.listed()) {
        o.insert(QStringLiteral("symbol"), t.symbol);
        o.insert(QStringLiteral("decimals"), t.decimals);
        o.insert(QStringLiteral("addedBy"), t.addedBy);
    }
    return o;
}

TokenBook::Token TokenBook::fromJson(const QJsonObject& o) {
    Token t{o.value(QStringLiteral("definition")).toString(), o.value(QStringLiteral("program")).toString(),
            o.value(QStringLiteral("holdingProgram")).toString(), o.value(QStringLiteral("symbol")).toString(),
            o.value(QStringLiteral("decimals")).toInt(-1), o.value(QStringLiteral("addedBy")).toString()};
    t.source = t.listed()                                                                 ? Source::Approved
               : o.value(QStringLiteral("source")).toString() == QLatin1String("typed") ? Source::Typed
                                                                                          : Source::Discovered;
    return t;
}

void TokenBook::save() const {
    QJsonArray entries;
    for (const Token& t : m_tokens)
        entries.append(toJson(t));
    QSettings s(m_organization, m_application);
    s.beginGroup(QLatin1String(TOKENS_GROUP));
    s.setValue(settingsKey(m_network), QJsonDocument(entries).toJson(QJsonDocument::Compact));
}
