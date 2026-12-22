#include "accounts_select.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include "deposit_target.h"

namespace accounts_select {

namespace {

const QString kIntent = QStringLiteral("lez.accounts.select");
const QString kSchema = QStringLiteral("lez.accounts.v1");
constexpr int kMaxPurpose = 256;
constexpr int kMaxRefs = 8;
constexpr int kMaxRefLength = 128;
// The integers a JSON number may be: +-(2^53-1), as the host's plain data allows.
constexpr double kMaxInteger = 9007199254740991.0;

Parsed refuse(const QString& error, const QString& why) {
    Parsed p;
    p.error = error;
    p.why = why;
    return p;
}
Parsed badRequest(const QString& why) { return refuse(QStringLiteral("bad_request"), why); }

// One CBOR head: the major type (0 to 7) and its argument, in the shortest form.
void head(QByteArray& out, int major, quint64 n) {
    const char m = static_cast<char>(major << 5);
    const auto be = [&](int bytes) {
        for (int i = bytes - 1; i >= 0; --i)
            out.append(static_cast<char>((n >> (8 * i)) & 0xff));
    };
    if (n < 24) {
        out.append(static_cast<char>(m | static_cast<char>(n)));
    } else if (n <= 0xff) {
        out.append(static_cast<char>(m | 24));
        be(1);
    } else if (n <= 0xffff) {
        out.append(static_cast<char>(m | 25));
        be(2);
    } else if (n <= 0xffffffffULL) {
        out.append(static_cast<char>(m | 26));
        be(4);
    } else {
        out.append(static_cast<char>(m | 27));
        be(8);
    }
}

bool encode(QByteArray& out, const QJsonValue& v) {
    switch (v.type()) {
    case QJsonValue::Null:
        out.append(static_cast<char>(0xf6));
        return true;
    case QJsonValue::Bool:
        out.append(static_cast<char>(v.toBool() ? 0xf5 : 0xf4));
        return true;
    case QJsonValue::Double: {
        const double d = v.toDouble();
        if (!std::isfinite(d) || d != std::floor(d) || std::fabs(d) > kMaxInteger)
            return false;
        if (d >= 0)
            head(out, 0, static_cast<quint64>(d));
        else
            head(out, 1, static_cast<quint64>(-1.0 - d));
        return true;
    }
    case QJsonValue::String: {
        const QByteArray text = v.toString().normalized(QString::NormalizationForm_C).toUtf8();
        head(out, 3, static_cast<quint64>(text.size()));
        out.append(text);
        return true;
    }
    case QJsonValue::Array: {
        const QJsonArray a = v.toArray();
        head(out, 4, static_cast<quint64>(a.size()));
        for (const QJsonValue& item : a)
            if (!encode(out, item))
                return false;
        return true;
    }
    case QJsonValue::Object: {
        const QJsonObject o = v.toObject();
        QVector<std::pair<QByteArray, QByteArray>> entries;
        for (auto it = o.begin(); it != o.end(); ++it) {
            QByteArray key, value;
            if (!encode(key, QJsonValue(it.key())) || !encode(value, it.value()))
                return false;
            entries.append({key, value});
        }
        // Bytewise by the encoded key: the shorter keys first, then by their bytes.
        std::sort(entries.begin(), entries.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        head(out, 5, static_cast<quint64>(entries.size()));
        for (const auto& e : entries) {
            out.append(e.first);
            out.append(e.second);
        }
        return true;
    }
    case QJsonValue::Undefined:
        break;
    }
    return false;
}

bool isNumber(const QJsonValue& v) { return v.type() == QJsonValue::Double && std::isfinite(v.toDouble()); }

}  // namespace

QString intent() { return kIntent; }
QString schema() { return kSchema; }

QByteArray dcbor(const QJsonValue& value, bool* ok) {
    QByteArray out;
    const bool good = encode(out, value);
    if (ok)
        *ok = good;
    return good ? out : QByteArray();
}

QString effectDigest(const QString& intentName, const QJsonObject& effect) {
    const QJsonArray record{QStringLiteral("logos.action.effect.v1"),
                            QJsonObject{{QStringLiteral("intent"), intentName}, {QStringLiteral("effect"), effect}}};
    bool ok = false;
    const QByteArray bytes = dcbor(record, &ok);
    if (!ok)
        return QString();
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

bool servesChain(const QString& chain, const QString& networkKey) {
    QStringList names;
    if (networkKey == QLatin1String("testnet") || networkKey == QLatin1String("devnet")
        || networkKey == QLatin1String("custom"))
        names << networkKey;
    else if (networkKey == QLatin1String("local"))
        names << QStringLiteral("local") << QStringLiteral("regtest");
    for (const QString& name : names)
        if (chain == QLatin1String("lez:") + name)
            return true;
    return false;
}

bool expired(const Request& request, qint64 nowSecs) {
    return request.expiresAt > 0 && nowSecs >= request.expiresAt;
}

Parsed parse(const QString& paramsJson, qint64 nowSecs) {
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(paramsJson.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return badRequest(QStringLiteral("the parameters are not a JSON object"));
    const QJsonObject params = doc.object();

    Request r;
    const QJsonValue purpose = params.value(QStringLiteral("purpose"));
    if (!purpose.isString() || purpose.toString().trimmed().isEmpty() || purpose.toString().size() > kMaxPurpose)
        return badRequest(QStringLiteral("purpose is not a text of 1 to 256 characters"));
    r.purpose = purpose.toString().trimmed();

    if (!params.value(QStringLiteral("effect")).isObject())
        return badRequest(QStringLiteral("effect is not an object"));
    r.effect = params.value(QStringLiteral("effect")).toObject();
    if (r.effect.value(QStringLiteral("schema")).toString() != kSchema)
        return badRequest(QStringLiteral("effect.schema is not lez.accounts.v1"));

    static const QRegularExpression chainForm(QStringLiteral("^lez:[-_a-zA-Z0-9]{1,32}$"));
    const QJsonValue chain = r.effect.value(QStringLiteral("chain"));
    if (!chain.isString() || !chainForm.match(chain.toString()).hasMatch())
        return badRequest(QStringLiteral("effect.chain is not lez:<reference>"));
    r.chain = chain.toString();

    bool publicKind = true;
    if (r.effect.contains(QStringLiteral("kinds"))) {
        const QJsonValue kinds = r.effect.value(QStringLiteral("kinds"));
        if (!kinds.isArray() || kinds.toArray().isEmpty())
            return badRequest(QStringLiteral("effect.kinds is not a list of one or more kinds"));
        publicKind = false;
        for (const QJsonValue& k : kinds.toArray()) {
            const QString kind = k.toString();
            if (kind != QLatin1String("public") && kind != QLatin1String("private"))
                return badRequest(QStringLiteral("effect.kinds holds a kind that is neither public nor private"));
            publicKind = publicKind || kind == QLatin1String("public");
        }
    }
    if (r.effect.contains(QStringLiteral("count"))) {
        const QString count = r.effect.value(QStringLiteral("count")).toString();
        if (count != QLatin1String("one") && count != QLatin1String("many"))
            return badRequest(QStringLiteral("effect.count is neither one nor many"));
        r.many = count == QLatin1String("many");
    }
    if (r.effect.contains(QStringLiteral("id"))) {
        const QString id = r.effect.value(QStringLiteral("id")).toString();
        if (id != QLatin1String("handle") && id != QLatin1String("account"))
            return badRequest(QStringLiteral("effect.id is neither handle nor account"));
        r.id = id;
    }

    if (params.contains(QStringLiteral("exact")) && !params.value(QStringLiteral("exact")).isBool())
        return badRequest(QStringLiteral("exact is not a boolean"));
    if (params.contains(QStringLiteral("refs"))) {
        const QJsonValue refs = params.value(QStringLiteral("refs"));
        if (!refs.isArray() || refs.toArray().size() > kMaxRefs)
            return badRequest(QStringLiteral("refs is not a list of at most 8 texts"));
        for (const QJsonValue& ref : refs.toArray())
            if (!ref.isString() || ref.toString().isEmpty() || ref.toString().size() > kMaxRefLength)
                return badRequest(QStringLiteral("a ref is not a text of 1 to 128 characters"));
        r.refs = refs.toArray();
    }
    if (params.contains(QStringLiteral("expiresAt"))) {
        const QJsonValue at = params.value(QStringLiteral("expiresAt"));
        if (!isNumber(at) || at.toDouble() < 0)
            return badRequest(QStringLiteral("expiresAt is not a time in seconds"));
        // 0 is the epoch itself: long past.
        if (at.toDouble() < 1)
            return refuse(QStringLiteral("cancelled"), QStringLiteral("expiresAt has passed"));
        r.expiresAt = static_cast<qint64>(at.toDouble());
    }

    r.digest = effectDigest(kIntent, r.effect);
    if (r.digest.isEmpty())
        return badRequest(QStringLiteral("the effect holds a number that is not an integer"));
    if (params.contains(QStringLiteral("expect"))) {
        if (!params.value(QStringLiteral("expect")).isObject())
            return badRequest(QStringLiteral("expect is not an object"));
        const QJsonObject expect = params.value(QStringLiteral("expect")).toObject();
        // This intent has no materialization, so one named can only be a mistake.
        if (expect.contains(QStringLiteral("materialization")))
            return badRequest(QStringLiteral("expect.materialization: this intent has none"));
        if (expect.contains(QStringLiteral("effect"))
            && expect.value(QStringLiteral("effect")).toString().toLower() != r.digest)
            return badRequest(QStringLiteral("expect.effect is not the digest of the effect"));
    }

    // Well-formed, but nothing here serves it. Nothing is shown and nothing is revealed.
    const QJsonValue legs = params.value(QStringLiteral("legs"));
    if (legs.isArray() && !legs.toArray().isEmpty())
        return refuse(QStringLiteral("failed"), QStringLiteral("legs: this wallet decides one effect at a time"));
    if (!publicKind)
        return refuse(QStringLiteral("failed"), QStringLiteral("kinds: only private accounts, which this wallet does not offer"));

    Parsed p;
    p.request = r;
    if (expired(r, nowSecs))
        return refuse(QStringLiteral("cancelled"), QStringLiteral("expiresAt has passed"));
    return p;
}

QJsonObject receipt(const Request& request, const QVector<Account>& picked, QString* error) {
    const auto fail = [&](const QString& why) {
        if (error)
            *error = why;
        return QJsonObject();
    };
    if (picked.isEmpty())
        return fail(QStringLiteral("no account was picked"));
    if (!request.many && picked.size() != 1)
        return fail(QStringLiteral("count is one: exactly one account may be picked"));
    QJsonArray accounts;
    QSet<QString> seen;
    for (const Account& a : picked) {
        const std::string hex = deposit_target::lower(a.idHex.toStdString());
        if (!deposit_target::isHex32(hex))
            return fail(QStringLiteral("an account id is not 32 bytes of hex"));
        if (seen.contains(QString::fromStdString(hex)))
            return fail(QStringLiteral("an account was picked twice"));
        seen.insert(QString::fromStdString(hex));
        QJsonObject entry{
            {QStringLiteral("ref"), request.chain + QLatin1Char(':') + QString::fromStdString(deposit_target::base58FromHex(hex))},
            {QStringLiteral("kind"), QStringLiteral("public")}};
        if (!a.label.trimmed().isEmpty())
            entry.insert(QStringLiteral("label"), a.label.trimmed());
        accounts.append(entry);
    }
    return QJsonObject{{QStringLiteral("state"), QStringLiteral("done")},
                       {QStringLiteral("effect"), request.digest},
                       {QStringLiteral("accounts"), accounts},
                       {QStringLiteral("disclosed"), QJsonArray()},
                       {QStringLiteral("refs"), request.refs}};
}

}  // namespace accounts_select
