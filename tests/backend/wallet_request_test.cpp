// What the requests the person decides share (src/wallet_request.*), and lez.tokens.watch's own
// (src/tokens_watch.*), with Qt Core alone.
#include <QtTest>

#include "token_state.h"
#include "tokens_watch.h"
#include "wallet_request.h"

using namespace wallet_request;

namespace {
constexpr qint64 kNow = 1800000000;
const QString kMint = QStringLiteral("22").repeated(32);

QJsonObject token() {
    return {{"schema", "lez.token.v1"}, {"chain", "lez:regtest"}, {"definition", kMint},
            {"program", QStringLiteral("d7").repeated(32)}, {"holdingProgram", QStringLiteral("B1").repeated(32)},
            {"symbol", "zXMR-1"}, {"decimals", 12}};
}
QJsonObject params(const QJsonObject &t = token()) { return {{"purpose", " Show your zXMR. "}, {"token", t}}; }
tokens_watch::Parsed parsed(const QJsonObject &o) {
    return tokens_watch::parse(QString::fromUtf8(QJsonDocument(o).toJson()), "zxmr_ui", kNow);
}
}  // namespace

class WalletRequestTest : public QObject {
    Q_OBJECT
private slots:
    // The chain is the wallet's own network: its name, after "lez:". zXMR's regtest is a local chain.
    void theChainMustBeTheWalletsNetwork() {
        QVERIFY(servesChain("lez:testnet", "testnet"));
        QVERIFY(servesChain("lez:devnet", "devnet"));
        QVERIFY(servesChain("lez:local", "local"));
        QVERIFY(servesChain("lez:regtest", "local"));
        QVERIFY(servesChain("lez:custom", "custom"));
        QVERIFY(!servesChain("lez:testnet", "devnet"));
        QVERIFY(!servesChain("lez:regtest", "testnet"));
        QVERIFY(!servesChain("lez:regtest", "custom"));
        QVERIFY(!servesChain("lez:mainnet", "local"));
        QVERIFY(!servesChain("lez:Testnet", "testnet"));
        QVERIFY(!servesChain("eip155:1", "testnet"));
        QVERIFY(!servesChain("testnet", "testnet"));
        QVERIFY(!servesChain("lez:", "local"));
        // No wallet open, or a network this release does not know: nothing is served.
        QVERIFY(!servesChain("lez:testnet", ""));
        QVERIFY(!servesChain("lez:", ""));
        QVERIFY(!servesChain("lez:other", "other"));
    }

    void expiryIsTheFirstSecondNotToAct() {
        QVERIFY(!expired(kNow + 60, kNow + 59));
        QVERIFY(expired(kNow + 60, kNow + 60));
        QVERIFY(!expired(0, kNow));
    }

    void aTokenToListIsRead() {
        QJsonObject o = params();
        o["expiresAt"] = double(kNow + 60);
        o["unknownField"] = "x";
        const tokens_watch::Parsed p = parsed(o);
        QCOMPARE(p.error, QString());
        QCOMPARE(p.request.purpose, QStringLiteral("Show your zXMR."));
        QCOMPARE(p.request.chain, QStringLiteral("lez:regtest"));
        QCOMPARE(p.request.expiresAt, kNow + 60);
        QCOMPARE(p.request.token.definition, kMint);
        QCOMPARE(p.request.token.holdingProgram, QStringLiteral("b1").repeated(32));
        QCOMPARE(p.request.token.symbol, QStringLiteral("zXMR-1"));
        QCOMPARE(p.request.token.decimals, 12);
        QCOMPARE(p.request.token.addedBy, QStringLiteral("zxmr_ui"));
    }

    void aTokenThatDoesNotParseIsABadRequest_data() {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QJsonValue>("value");
        const auto row = [](const char *name, const char *field, const QJsonValue &v) { QTest::newRow(name) << QString(field) << v; };
        for (const auto &key : token().keys())
            row(qPrintable("no " + key), qPrintable(key), QJsonValue(QJsonValue::Undefined));
        row("another schema", "schema", "lez.token.v2");
        row("a chain of another kind", "chain", "eip155:1");
        row("a mint in Base58", "definition", "3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy9x2Zu5Nz5o");
        row("a program one digit short", "program", QString(63, 'a'));
        row("an empty symbol", "symbol", "");
        row("a symbol of 17", "symbol", QString(17, 'a'));
        row("a symbol with a line break", "symbol", "a\nb");
        row("a symbol that turns the text around", "symbol", QString::fromUtf8("a\u202eb"));
        row("a symbol with space around it", "symbol", " zXMR");
        row("the native token's symbol", "symbol", "TestToken");
        row("the native token's symbol in another case", "symbol", "TESTTOKEN");
        row("the native token's symbol with punctuation", "symbol", "Test.Token-");
        row("a symbol that starts with a digit", "symbol", "1zXMR");
        row("a symbol that starts with punctuation", "symbol", "-zXMR");
        row("a symbol with a space in it", "symbol", "z XMR");
        row("a symbol with a sign in it", "symbol", "zXMR$");
        row("a symbol with another alphabet's letter", "symbol", QString::fromUtf8("z\u0425MR"));
        row("a symbol with a line break after it", "symbol", "zXMR\n");
        row("decimals as text", "decimals", "12");
        row("half a decimal", "decimals", 12.5);
        row("31 decimals", "decimals", 31);
        row("negative decimals", "decimals", -1);
        row("decimals past an int", "decimals", 4294967308.0);
    }
    void aTokenThatDoesNotParseIsABadRequest() {
        QFETCH(QString, field);
        QFETCH(QJsonValue, value);
        QJsonObject t = token();
        if (value.isUndefined()) t.remove(field); else t[field] = value;
        QCOMPARE(parsed(params(t)).error, QStringLiteral("bad_request"));
    }

    void theNativeSymbolIsTheOneTheViewShows() {
        QFile units(QStringLiteral(UNITS_JS));
        QVERIFY(units.open(QIODevice::ReadOnly));
        QVERIFY(units.readAll().contains(QStringLiteral("var SYMBOL = \"%1\"").arg(token_state::NATIVE_SYMBOL).toUtf8()));
    }

    void theRestOfARequestIsCheckedToo() {
        QCOMPARE(tokens_watch::parse("[]", "a", kNow).error, QStringLiteral("bad_request"));
        QJsonObject o = params();
        o["purpose"] = "  ";
        QCOMPARE(parsed(o).error, QStringLiteral("bad_request"));
        o["purpose"] = QString(257, 'a');
        QCOMPARE(parsed(o).error, QStringLiteral("bad_request"));
        o = params();
        o["token"] = "zXMR";
        QCOMPARE(parsed(o).error, QStringLiteral("bad_request"));
        o = params();
        o["expiresAt"] = "soon";
        QCOMPARE(parsed(o).error, QStringLiteral("bad_request"));
        o["expiresAt"] = double(kNow);
        QCOMPARE(parsed(o).error, QStringLiteral("cancelled"));
        o["expiresAt"] = 0;
        QCOMPARE(parsed(o).error, QStringLiteral("cancelled"));
    }
};

QTEST_GUILESS_MAIN(WalletRequestTest)
#include "wallet_request_test.moc"
