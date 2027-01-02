#include "accounts_automate.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace accounts_automate {

namespace {

constexpr int kMaxPurpose = 256;
constexpr int kMaxInstructions = 16;

Parsed badRequest(const QString& why) { return {{}, QStringLiteral("bad_request"), why}; }

// The whole text, so a line break at its end is no match.
bool matches(const QJsonValue& v, const char* pattern) {
    return QRegularExpression(QRegularExpression::anchoredPattern(QLatin1String(pattern))).match(v.toString()).hasMatch();
}
bool isName(const QJsonValue& v) { return matches(v, "[a-z][a-z0-9_]{0,63}"); }
bool isHex32(const QJsonValue& v) { return matches(v, "[0-9a-f]{64}"); }

// A character that shows nothing, or changes how the text around it shows (a line break, a
// right-to-left override, a zero-width space): the sheet would not read as the requester wrote it.
bool isHidden(char32_t c) {
    switch (QChar::category(c)) {
    case QChar::Other_Control:
    case QChar::Other_Format:
    case QChar::Other_Surrogate:
    case QChar::Other_PrivateUse:
    case QChar::Other_NotAssigned:
    case QChar::Separator_Line:
    case QChar::Separator_Paragraph:
        return true;
    default:
        break;
    }
    // Blank letters and marks, which their category doesn't tell.
    return c == 0x034f || c == 0x115f || c == 0x1160 || c == 0x17b4 || c == 0x17b5 || (c >= 0x180b && c <= 0x180f)
           || c == 0x2800 || c == 0x3164 || (c >= 0xfe00 && c <= 0xfe0f) || c == 0xffa0 || (c >= 0xe0100 && c <= 0xe01ef);
}

}  // namespace

Parsed parse(const QString& paramsJson) {
    const QJsonDocument doc = QJsonDocument::fromJson(paramsJson.toUtf8());
    if (!doc.isObject())
        return badRequest(QStringLiteral("the parameters are not a JSON object"));
    const QJsonObject params = doc.object();
    static const QStringList fields{QStringLiteral("purpose"), QStringLiteral("module"), QStringLiteral("account"),
                                    QStringLiteral("program"), QStringLiteral("instructions")};
    for (const QString& key : params.keys())
        if (!fields.contains(key))
            return badRequest(QStringLiteral("a field this intent doesn't have"));

    Request r;
    r.purpose = params.value(QStringLiteral("purpose")).toString();
    const QList<uint> purpose = r.purpose.toUcs4();
    if (r.purpose.trimmed().isEmpty() || purpose.size() > kMaxPurpose)
        return badRequest(QStringLiteral("purpose is not a text of 1 to 256 characters"));
    for (const uint c : purpose)
        if (isHidden(c))
            return badRequest(QStringLiteral("purpose holds a control or invisible character"));

    if (!isName(params.value(QStringLiteral("module"))))
        return badRequest(QStringLiteral("module is not a module's name"));
    r.module = params.value(QStringLiteral("module")).toString();
    if (!isHex32(params.value(QStringLiteral("account"))))
        return badRequest(QStringLiteral("account is not 64 lowercase hex characters"));
    r.account = params.value(QStringLiteral("account")).toString();
    if (!isHex32(params.value(QStringLiteral("program"))))
        return badRequest(QStringLiteral("program is not 64 lowercase hex characters"));
    r.program = params.value(QStringLiteral("program")).toString();

    const QJsonArray instructions = params.value(QStringLiteral("instructions")).toArray();
    if (instructions.isEmpty() || instructions.size() > kMaxInstructions)
        return badRequest(QStringLiteral("instructions is not a list of 1 to 16 names"));
    for (const QJsonValue& name : instructions) {
        if (!isName(name) || r.instructions.contains(name.toString()))
            return badRequest(QStringLiteral("instructions holds something that isn't a name, or a name twice"));
        r.instructions << name.toString();
    }
    return {r, {}, {}};
}

QJsonObject granted(const Request& request, const QString& id, qint64 expiresAt) {
    return {{QStringLiteral("state"), QStringLiteral("granted")},
            {QStringLiteral("id"), id},
            {QStringLiteral("module"), request.module},
            {QStringLiteral("account"), request.account},
            {QStringLiteral("expiresAt"), expiresAt == 0 ? QJsonValue() : QJsonValue(expiresAt)}};
}

}  // namespace accounts_automate
