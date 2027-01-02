#include "token_state.h"

#include <algorithm>

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtEndian>

#include "deposit_target.h"
#include "explorer/explorer_data.h"

namespace token_state {

namespace {

constexpr int kIdBytes = 32;
constexpr int kAmountBytes = 16;
constexpr int kMaxIdText = 44;  // 32 bytes in Base58
constexpr int kMaxDecimals = 30;
constexpr int kMaxShownName = 64;
// token_core::TokenState's tags.
constexpr char kDefinitionTag = 0;
constexpr char kHoldingTag = 1;
// token_core::Message's and ata_core::Message's.
constexpr char kTokenTransfer = 2;
constexpr char kAtaCreate = 0;
constexpr char kAtaTransfer = 1;

// Borsh, read from the front. A read past the end fails, and every one after it.
class Reader {
public:
    explicit Reader(const QByteArray& bytes) : m_bytes(bytes) {}
    QByteArray take(qint64 n) {
        if (!m_ok || n > m_bytes.size() - m_at) {
            m_ok = false;
            return {};
        }
        const QByteArray out = m_bytes.mid(m_at, n);
        m_at += n;
        return out;
    }
    char byte() {
        const QByteArray b = take(1);
        return b.isEmpty() ? '\xff' : b.at(0);
    }
    QByteArray string() {
        const QByteArray size = take(4);
        return m_ok ? take(qFromLittleEndian<quint32>(size.constData())) : QByteArray();
    }
    bool ok() const { return m_ok; }
    bool consumed() const { return m_ok && m_at == m_bytes.size(); }

private:
    const QByteArray& m_bytes;
    qint64 m_at = 0;
    bool m_ok = true;
};

QByteArray idBytes(const QString& hex) {
    return deposit_target::isHex32(hex.toStdString()) ? QByteArray::fromHex(hex.toLatin1()) : QByteArray();
}

QString amountText(const QByteArray& le16) {
    QString digits;
    return explorer::decodeNativeBalance(le16, digits) ? digits : QStringLiteral("0");
}

// 16 bytes little-endian; empty for what isn't a u128.
QByteArray amountBytes(const QString& digits) {
    constexpr __uint128_t kMax = ~static_cast<__uint128_t>(0);
    if (digits.isEmpty())
        return {};
    __uint128_t value = 0;
    for (const QChar c : digits) {
        if (c < QLatin1Char('0') || c > QLatin1Char('9'))
            return {};
        const unsigned digit = c.unicode() - '0';
        if (value > (kMax - digit) / 10)
            return {};
        value = value * 10 + digit;
    }
    QByteArray out(kAmountBytes, '\0');
    for (int i = 0; i < kAmountBytes; ++i)
        out[i] = static_cast<char>((value >> (8 * i)) & 0xff);
    return out;
}

// `tag`, then the fields; empty when a field is.
QByteArray message(char tag, std::initializer_list<QByteArray> fields) {
    QByteArray out(1, tag);
    for (const QByteArray& field : fields) {
        if (field.isEmpty())
            return {};
        out.append(field);
    }
    return out;
}

QByteArray sha256(const QByteArray& bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256); }

}  // namespace

std::optional<Definition> decodeDefinition(const QByteArray& state) {
    Reader r(state);
    if (r.byte() != kDefinitionTag)
        return std::nullopt;
    const QByteArray name = r.string();
    r.take(kAmountBytes);  // total_supply
    const char hasAuthority = r.byte();
    if (hasAuthority == 1)
        r.take(kIdBytes);
    else if (hasAuthority != 0)
        return std::nullopt;
    if (!r.consumed() || !name.isValidUtf8())
        return std::nullopt;
    return Definition{QString::fromUtf8(name)};
}

std::optional<Holding> decodeHolding(const QByteArray& state) {
    Reader r(state);
    if (r.byte() != kHoldingTag)
        return std::nullopt;
    const QByteArray definition = r.take(kIdBytes);
    const QByteArray balance = r.take(kAmountBytes);
    if (!r.consumed())
        return std::nullopt;
    return Holding{QString::fromLatin1(definition.toHex()), amountText(balance)};
}

std::optional<Definition> Account::definitionUnder(const QString& program) const {
    for (const ActorState& s : states)
        if (s.program == program)
            return decodeDefinition(s.data);
    return std::nullopt;
}

std::optional<Holding> Account::holdingUnder(const QString& program) const {
    for (const ActorState& s : states)
        if (s.program == program)
            return decodeHolding(s.data);
    return std::nullopt;
}

bool Account::isProgram() const {
    return std::any_of(states.cbegin(), states.cend(), [](const ActorState& s) { return s.program == PROGRAM_LOADER; });
}

bool Account::isSomeDefinition() const {
    return std::any_of(states.cbegin(), states.cend(), [](const ActorState& s) { return decodeDefinition(s.data).has_value(); });
}

bool Account::isSomeHolding() const {
    return std::any_of(states.cbegin(), states.cend(), [](const ActorState& s) { return decodeHolding(s.data).has_value(); });
}

bool Account::looksProgramOwned() const {
    return !signedOnce && std::any_of(states.cbegin(), states.cend(), [](const ActorState& s) { return !s.data.isEmpty(); });
}

Account readAccount(const QString& json) {
    Account account;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject())
        return account;
    account.found = true;
    const QString nonce = doc.object().value(QStringLiteral("nonce")).toString();
    account.signedOnce = !nonce.isEmpty() && nonce != QLatin1String("0");
    for (const QJsonValue& entry : doc.object().value(QStringLiteral("actor_states")).toArray()) {
        const QString program = entry.toObject().value(QStringLiteral("program")).toString().toLower();
        if (program == QLatin1String(explorer::nativeTokenProgramHex()) || idBytes(program).isEmpty())
            continue;
        account.states.append(
            {program, QByteArray::fromHex(entry.toObject().value(QStringLiteral("data")).toString().toLatin1())});
    }
    return account;
}

QString idFromText(const QString& text) {
    const QString t = text.trimmed();
    if (deposit_target::isHex32(t.toStdString()))
        return t.toLower();
    QByteArray bytes;
    return t.size() <= kMaxIdText && explorer::base58Decode(t, bytes) && bytes.size() == kIdBytes ? QString::fromLatin1(bytes.toHex()) : QString();
}

QString holdingAddress(const QString& holdingProgram, const QString& tokenProgram, const QString& owner,
                       const QString& definition) {
    // LEZ's AccountId::for_public_pda: sha256(prefix || program || seed), the prefix zero-padded to 32 bytes.
    static const QByteArray kPdaPrefix = QByteArrayLiteral("/LEE/v0.2/AccountId/PDA/").leftJustified(kIdBytes, '\0');
    const QByteArray program = idBytes(holdingProgram), token = idBytes(tokenProgram), holder = idBytes(owner),
                     mint = idBytes(definition);
    if (program.isEmpty() || token.isEmpty() || holder.isEmpty() || mint.isEmpty())
        return {};
    return QString::fromLatin1(sha256(kPdaPrefix + program + sha256(token + holder + mint)).toHex());
}

QByteArray transferMessage(const QString& toHolding, const QString& amount) {
    return message(kTokenTransfer, {idBytes(toHolding), amountBytes(amount)});
}

QByteArray ataTransferMessage(const QString& tokenProgram, const QString& definition, const QString& toHolding,
                              const QString& amount) {
    return message(kAtaTransfer, {idBytes(tokenProgram), idBytes(definition), idBytes(toHolding), amountBytes(amount)});
}

QByteArray ataCreateMessage(const QString& tokenProgram, const QString& owner, const QString& definition) {
    return message(kAtaCreate, {idBytes(tokenProgram), idBytes(owner), idBytes(definition)});
}

bool validSymbol(const QString& symbol) {
    static const QRegularExpression allowed(QStringLiteral("\\A[A-Za-z][A-Za-z0-9._-]{0,15}\\z"));
    return allowed.match(symbol).hasMatch() && !sameSymbol(symbol, NATIVE_SYMBOL);
}

bool sameSymbol(const QString& a, const QString& b) {
    const auto read = [](QString symbol) {
        symbol.removeIf([](QChar c) { return c == u'-' || c == u'_' || c == u'.'; });
        return symbol.toLower();
    };
    return read(a) == read(b);
}

bool validDecimals(int decimals) { return decimals >= 0 && decimals <= kMaxDecimals; }

QString shownName(const QString& name) {
    QString out;
    for (const char32_t c : name.toUcs4()) {
        if (out.size() >= kMaxShownName)
            break;
        if (QChar::isSpace(c))
            out.append(QLatin1Char(' '));
        else if (QChar::isPrint(c))
            out.append(QString::fromUcs4(&c, 1));
    }
    return out.simplified();
}

}  // namespace token_state
