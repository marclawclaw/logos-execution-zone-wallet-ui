// lez.accounts.automate's request (src/accounts_automate.h): what it must hold, and that anything
// else is refused before the person sees it.
#include <QJsonArray>
#include <QJsonDocument>
#include <QtTest>

#include "accounts_automate.h"

namespace {
const QString kAccount = QStringLiteral("ab").repeated(32);
const QString kProgram = QStringLiteral("0c").repeated(32);

QJsonObject good() {
    return {{"purpose", "Register key images before their deadlines."},
            {"module", "zxmr_module"},
            {"account", kAccount},
            {"program", kProgram},
            {"instructions", QJsonArray{"register_deposit_key_image", "open_justification"}}};
}
QJsonObject with(const QString &key, const QJsonValue &value) {
    QJsonObject o = good();
    o.insert(key, value);
    return o;
}
QJsonArray names(int n) {
    QJsonArray a;
    for (int i = 0; i < n; ++i) a << QStringLiteral("step_%1").arg(i);
    return a;
}
accounts_automate::Parsed parse(const QJsonObject &o) {
    return accounts_automate::parse(QString::fromUtf8(QJsonDocument(o).toJson()));
}
}  // namespace

class AccountsAutomateTest : public QObject {
    Q_OBJECT
private slots:
    void aGoodRequestIsReadAsItIs() {
        const accounts_automate::Parsed p = parse(good());
        QCOMPARE(p.error, QString());
        QCOMPARE(p.request.purpose, QStringLiteral("Register key images before their deadlines."));
        QCOMPARE(p.request.module, QStringLiteral("zxmr_module"));
        QCOMPARE(p.request.account, kAccount);
        QCOMPARE(p.request.program, kProgram);
        QCOMPARE(p.request.instructions, (QStringList{"register_deposit_key_image", "open_justification"}));
    }

    void theLimitsAreTaken() {
        QCOMPARE(parse(with("purpose", QStringLiteral("é").repeated(256))).error, QString());
        // Counted in characters, not in the two units a character outside the first plane takes.
        QCOMPARE(parse(with("purpose", QStringLiteral("🔥").repeated(256))).error, QString());
        QCOMPARE(parse(with("module", "a" + QStringLiteral("b").repeated(63))).error, QString());
        QCOMPARE(parse(with("instructions", names(16))).error, QString());
    }

    void anythingElseIsABadRequest_data() {
        QTest::addColumn<QJsonObject>("params");
        for (const QString &key : good().keys()) {
            QJsonObject without = good();
            without.remove(key);
            QTest::newRow(qPrintable("no " + key)) << without;
            QTest::newRow(qPrintable(key + " a number")) << with(key, 1);
        }
        QTest::newRow("a field more") << with("expiresAt", 1);
        QTest::newRow("purpose empty") << with("purpose", "");
        QTest::newRow("purpose blank") << with("purpose", "   ");
        QTest::newRow("purpose too long") << with("purpose", QStringLiteral("a").repeated(257));
        QTest::newRow("purpose two lines") << with("purpose", "a\nb");
        QTest::newRow("purpose line separator") << with("purpose", QString("a") + QChar(0x2028) + "b");
        QTest::newRow("purpose zero width") << with("purpose", QString("a") + QChar(0x200b) + "b");
        QTest::newRow("purpose right to left") << with("purpose", QString("a") + QChar(0x202e) + "b");
        QTest::newRow("purpose wide space") << with("purpose", QString("a") + QChar(0x00a0) + "b");
        QTest::newRow("purpose spaces in a row") << with("purpose", "a  b");
        QTest::newRow("purpose stacked accents") << with("purpose", QString("a") + QString(QChar(0x0301)).repeated(3));
        QTest::newRow("purpose blank letter") << with("purpose", QString(QChar(0x3164)));
        QTest::newRow("module empty") << with("module", "");
        QTest::newRow("module capital") << with("module", "Zxmr_module");
        QTest::newRow("module digit first") << with("module", "1module");
        QTest::newRow("module too long") << with("module", QStringLiteral("a").repeated(65));
        QTest::newRow("module line break") << with("module", "zxmr_module\n");
        QTest::newRow("account capitals") << with("account", kAccount.toUpper());
        QTest::newRow("account short") << with("account", kAccount.left(62));
        QTest::newRow("account line break") << with("account", kAccount + "\n");
        QTest::newRow("program 0x") << with("program", "0x" + kProgram.left(62));
        QTest::newRow("instructions empty") << with("instructions", QJsonArray{});
        QTest::newRow("17 instructions") << with("instructions", names(17));
        QTest::newRow("an instruction twice") << with("instructions", QJsonArray{"a", "a"});
        QTest::newRow("an instruction with a space") << with("instructions", QJsonArray{"a b"});
        QTest::newRow("an instruction a number") << with("instructions", QJsonArray{1});
    }
    void anythingElseIsABadRequest() {
        QFETCH(QJsonObject, params);
        QCOMPARE(parse(params).error, QStringLiteral("bad_request"));
    }

    void theAnswerNamesTheGrant() {
        const accounts_automate::Request r = parse(good()).request;
        QCOMPARE(accounts_automate::granted(r, "g1", 2000),
                 (QJsonObject{{"state", "granted"}, {"id", "g1"}, {"module", "zxmr_module"}, {"account", kAccount},
                              {"expiresAt", 2000}}));
        QVERIFY(accounts_automate::granted(r, "g1", 0).value("expiresAt").isNull());
    }

    void whatIsNoObjectIsABadRequest() {
        for (const QString &json : {QString(), QStringLiteral("[]"), QStringLiteral("{"), QStringLiteral("null")})
            QCOMPARE(accounts_automate::parse(json).error, QStringLiteral("bad_request"));
    }
};

QTEST_GUILESS_MAIN(AccountsAutomateTest)
#include "accounts_automate_test.moc"
