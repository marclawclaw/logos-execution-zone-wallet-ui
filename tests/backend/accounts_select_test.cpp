// lez.accounts.select's request and receipt (src/accounts_select.*), with Qt Core alone: what a
// request must hold to be shown, what a refusal is called, the effect digest, and the receipt that
// names only what the person picked. Built and run by `nix build .#checks.<system>.backend`.
#include <QtTest>

#include "accounts_select.h"

using namespace accounts_select;

namespace {
const QString kHexA = QStringLiteral("ab").repeated(32);
const QString kHexB = QStringLiteral("0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20");
// Bitcoin's base58 of kHexA (32 bytes of 0xab), as the LEZ App shows an account id.
const QString kBase58A = QStringLiteral("CZ8YUVdk7znjrUmnb5n7kgySk9yRAsQDYmyCxzfSky9t");
constexpr qint64 kNow = 1800000000;

QJsonObject effect(const QString &chain = QStringLiteral("lez:local")) {
    return QJsonObject{{"schema", "lez.accounts.v1"}, {"chain", chain}, {"kinds", QJsonArray{"public"}}, {"count", "one"}};
}
QJsonObject params(const QJsonObject &eff = effect()) {
    return QJsonObject{{"purpose", "Choose the account the curator acts as."}, {"effect", eff}};
}
QString json(const QJsonObject &o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
Parsed parsed(const QJsonObject &o) { return parse(json(o), kNow); }
// The params with one top-level field set (or, with a null value, removed).
QString with(const QString &key, const QJsonValue &value, QJsonObject base = params()) {
    if (value.isNull()) base.remove(key); else base.insert(key, value);
    return json(base);
}
}  // namespace

class AccountsSelectTest : public QObject {
    Q_OBJECT

private slots:
    // ---- the request ----

    // What zXMR sends: the envelope's purpose, and the effect for one public account.
    void aRequestOfOnePublicAccountIsTaken() {
        const Parsed p = parsed(params());
        QCOMPARE(p.error, QString());
        QCOMPARE(p.request.purpose, QStringLiteral("Choose the account the curator acts as."));
        QCOMPARE(p.request.chain, QStringLiteral("lez:local"));
        QVERIFY(!p.request.many);
        QCOMPARE(p.request.id, QString());
        QCOMPARE(p.request.expiresAt, qint64(0));
    }

    // kinds and count are optional; many and id are honoured, and fields it does not know pass.
    void theOptionalFieldsAreRead() {
        QJsonObject e = effect();
        e.remove("kinds");
        e.remove("count");
        QVERIFY(!parsed(params(e)).request.many);
        QCOMPARE(parsed(params(e)).error, QString());
        e["count"] = "many";
        e["id"] = "account";
        e["somethingNew"] = 7;
        QJsonObject o = params(e);
        o["manifest"] = QJsonObject{{"touches", QJsonArray()}};
        o["exact"] = true;
        o["unknownField"] = "x";
        const Parsed p = parsed(o);
        QCOMPARE(p.error, QString());
        QVERIFY(p.request.many);
        QCOMPARE(p.request.id, QStringLiteral("account"));
    }

    // Private accounts are not offered: with both kinds the public ones are, private alone fails
    // (nothing is shown, nothing said about what the wallet holds).
    void kindsWithoutPublicAreFailed() {
        QJsonObject e = effect();
        e["kinds"] = QJsonArray{"private"};
        const Parsed p = parsed(params(e));
        QCOMPARE(p.error, QStringLiteral("failed"));
        e["kinds"] = QJsonArray{"public", "private"};
        QCOMPARE(parsed(params(e)).error, QString());
    }

    // A value that does not parse is bad_request, never guessed.
    void aValueThatDoesNotParseIsABadRequest_data() {
        QTest::addColumn<QString>("params");
        QJsonObject e;
        QTest::newRow("not JSON") << QStringLiteral("{nope");
        QTest::newRow("not an object") << QStringLiteral("[1]");
        QTest::newRow("no purpose") << with("purpose", QJsonValue());
        QTest::newRow("empty purpose") << with("purpose", "  ");
        QTest::newRow("purpose past 256") << with("purpose", QString(257, 'a'));
        QTest::newRow("purpose not text") << with("purpose", 7);
        QTest::newRow("no effect") << with("effect", QJsonValue());
        QTest::newRow("effect not an object") << with("effect", "x");
        e = effect(); e["schema"] = "lez.address.v1";
        QTest::newRow("another schema") << json(params(e));
        e = effect(); e.remove("chain");
        QTest::newRow("no chain") << json(params(e));
        QTest::newRow("chain of another family") << json(params(effect("eip155:1")));
        QTest::newRow("chain with no reference") << json(params(effect("lez:")));
        QTest::newRow("chain reference too long") << json(params(effect("lez:" + QString(33, 'a'))));
        e = effect(); e["kinds"] = QJsonArray();
        QTest::newRow("no kinds") << json(params(e));
        e = effect(); e["kinds"] = QJsonArray{"shielded"};
        QTest::newRow("unknown kind") << json(params(e));
        e = effect(); e["count"] = "two";
        QTest::newRow("unknown count") << json(params(e));
        e = effect(); e["id"] = "everything";
        QTest::newRow("unknown id") << json(params(e));
        e = effect(); e["n"] = 1.5;
        QTest::newRow("a number that is no integer") << json(params(e));
        QTest::newRow("exact not a boolean") << with("exact", "yes");
        QTest::newRow("refs not a list") << with("refs", "a");
        QTest::newRow("nine refs") << with("refs", QJsonArray{"1", "2", "3", "4", "5", "6", "7", "8", "9"});
        QTest::newRow("an empty ref") << with("refs", QJsonArray{""});
        QTest::newRow("a ref past 128") << with("refs", QJsonArray{QString(129, 'r')});
        QTest::newRow("expiresAt not a number") << with("expiresAt", "soon");
        QTest::newRow("expect not an object") << with("expect", "x");
        QTest::newRow("expect.effect of another effect") << with("expect", QJsonObject{{"effect", QString(64, 'a')}});
        QTest::newRow("expect.materialization of an intent with none") << with("expect", QJsonObject{{"materialization", "ab"}});
    }
    void aValueThatDoesNotParseIsABadRequest() {
        QFETCH(QString, params);
        const Parsed p = parse(params, kNow);
        QCOMPARE(p.error, QStringLiteral("bad_request"));
        QVERIFY(!p.why.isEmpty());
    }

    // expect.effect binds the provider to the effect it was asked about.
    void expectEffectMustMatchTheDigest() {
        const QString digest = parsed(params()).request.digest;
        QCOMPARE(parse(with("expect", QJsonObject{{"effect", digest}}), kNow).error, QString());
        QCOMPARE(parse(with("expect", QJsonObject{{"effect", digest.toUpper()}}), kNow).error, QString());
        QCOMPARE(parse(with("expect", QJsonObject{{"effect", QString(64, '0')}}), kNow).error, QStringLiteral("bad_request"));
    }

    // Legs would have to be decided together with this one; this wallet decides one effect.
    void legsAreFailed() {
        QCOMPARE(parse(with("legs", QJsonArray{QJsonObject{{"effect", effect()}}}), kNow).error, QStringLiteral("failed"));
        QCOMPARE(parse(with("legs", QJsonArray()), kNow).error, QString());
    }

    // After expiresAt the provider acts no more and answers cancelled.
    void aRequestPastItsExpiryIsCancelled() {
        QCOMPARE(parse(with("expiresAt", double(kNow + 60)), kNow).error, QString());
        QCOMPARE(parse(with("expiresAt", double(kNow)), kNow).error, QStringLiteral("cancelled"));
        QCOMPARE(parse(with("expiresAt", double(kNow - 1)), kNow).error, QStringLiteral("cancelled"));
        const Request r = parse(with("expiresAt", double(kNow + 60)), kNow).request;
        QVERIFY(!expired(r, kNow + 59));
        QVERIFY(expired(r, kNow + 60));
        QVERIFY(!expired(parsed(params()).request, kNow * 2));
    }

    void theRefsAreKept() {
        const Request r = parse(with("refs", QJsonArray{"curator", "role-1"}), kNow).request;
        QCOMPARE(r.refs, (QJsonArray{"curator", "role-1"}));
    }

    // ---- the chain ----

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

    // ---- the effect digest ----

    // Deterministic CBOR: shortest heads, maps sorted bytewise by their encoded keys (the shorter
    // key first), so JSON spelling and key order do not matter.
    void dcborIsDeterministic() {
        bool ok = false;
        // ["a", {"b": 1, "a": [true, null]}]: 82 61 61 | a2 61 61 82 f5 f6 61 62 01
        const QJsonArray v{"a", QJsonObject{{"b", 1}, {"a", QJsonArray{true, QJsonValue()}}}};
        QCOMPARE(dcbor(v, &ok).toHex(), QByteArray("826161a2616182f5f6616201"));
        QVERIFY(ok);
        // "aa" encodes to 62 61 61, after "b" (61 62): the shorter key sorts first.
        QCOMPARE(dcbor(QJsonObject{{"aa", 0}, {"b", 0}}, &ok).toHex(), QByteArray("a2616200626161" "00"));
        // Integers in their shortest form, negative ones as major type 1.
        QCOMPARE(dcbor(QJsonArray{0, 23, 24, 255, 256, 65535, 65536, -1, -25, 4294967296.0}, &ok).toHex(),
                 QByteArray("8a" "00" "17" "1818" "18ff" "190100" "19ffff" "1a00010000" "20" "3818" "1b0000000100000000"));
        QVERIFY(ok);
        // Text is UTF-8 in NFC: "e" and a combining acute is the one letter "é" (c3 a9).
        QCOMPARE(dcbor(QString::fromUtf8("e\xcc\x81"), &ok).toHex(), QByteArray("62c3a9"));
        // A number that is no integer, or past 2^53 - 1, has no encoding.
        QVERIFY(dcbor(1.5, &ok).isEmpty() && !ok);
        QVERIFY(dcbor(9007199254740992.0, &ok).isEmpty() && !ok);
        QVERIFY(dcbor(QJsonArray{1, QJsonObject{{"x", 0.25}}}, &ok).isEmpty() && !ok);
        QVERIFY(dcbor(9007199254740991.0, &ok).size() == 9 && ok);
    }

    // SHA-256 over dCBOR of ["logos.action.effect.v1", {"intent", "effect"}]. The value was computed
    // independently (Python's hashlib over bytes assembled by hand from the encoding rules above).
    void theEffectDigestIsKnown() {
        QCOMPARE(effectDigest("lez.accounts.select", effect()),
                 QStringLiteral("762b2cc41faab3be5015688630f832b0b5f3f5e742445d10d97097fac2346f7d"));
        // Key order in the request makes no difference.
        const Parsed p = parse(QStringLiteral(
            R"({"effect":{"count":"one","kinds":["public"],"chain":"lez:local","schema":"lez.accounts.v1"},"purpose":"x"})"), kNow);
        QCOMPARE(p.request.digest, QStringLiteral("762b2cc41faab3be5015688630f832b0b5f3f5e742445d10d97097fac2346f7d"));
        // Another effect, another digest; another intent name too.
        QVERIFY(effectDigest("lez.accounts.select", effect("lez:testnet")) != p.request.digest);
        QVERIFY(effectDigest("lez.addresses.share", effect()) != p.request.digest);
        QCOMPARE(effectDigest("lez.accounts.select", QJsonObject{{"n", 1.5}}), QString());
    }

    // ---- the receipt ----

    // Only what the person picked: its CAIP-10 ref on the chain as asked, the kind, the wallet's
    // name for it when it has one, the effect's digest, and the requester's refs.
    void theReceiptNamesTheAccountPicked() {
        const Request r = parse(with("refs", QJsonArray{"r1"}), kNow).request;
        QString error;
        const QJsonObject rc = receipt(r, {{kHexA, "Savings"}}, &error);
        QCOMPARE(error, QString());
        QCOMPARE(rc.value("state").toString(), QStringLiteral("done"));
        QCOMPARE(rc.value("effect").toString(), r.digest);
        QCOMPARE(rc.value("disclosed").toArray(), QJsonArray());
        QCOMPARE(rc.value("refs").toArray(), QJsonArray{"r1"});
        const QJsonArray accounts = rc.value("accounts").toArray();
        QCOMPARE(accounts.size(), 1);
        QCOMPARE(accounts.at(0).toObject(),
                 (QJsonObject{{"ref", "lez:local:" + kBase58A}, {"kind", "public"}, {"label", "Savings"}}));
        // Exactly the fields the LIP lists, nothing else (no balance, no count, no other account).
        QCOMPARE(rc.keys(), (QStringList{"accounts", "disclosed", "effect", "refs", "state"}));
    }

    // The ref is on the chain the requester named, so a receipt answers the request it came with.
    void theRefIsOnTheChainAsked() {
        const Request r = parse(json(params(effect("lez:regtest"))), kNow).request;
        const QJsonObject rc = receipt(r, {{kHexA, ""}});
        QCOMPARE(rc.value("accounts").toArray().at(0).toObject().value("ref").toString(), "lez:regtest:" + kBase58A);
    }

    // The label is the account's name in the wallet, if any: none, or blanks, leave it out.
    void noNameNoLabel() {
        const Request r = parsed(params()).request;
        QVERIFY(!receipt(r, {{kHexA, ""}}).value("accounts").toArray().at(0).toObject().contains("label"));
        QVERIFY(!receipt(r, {{kHexA, "   "}}).value("accounts").toArray().at(0).toObject().contains("label"));
        QCOMPARE(receipt(r, {{kHexA, " Faucet, Main "}}).value("accounts").toArray().at(0).toObject().value("label").toString(),
                 QStringLiteral("Faucet, Main"));
    }

    // The id may come in either case; the ref is the same.
    void anIdInUpperCaseIsTheSameAccount() {
        const Request r = parsed(params()).request;
        QCOMPARE(receipt(r, {{kHexA.toUpper(), ""}}), receipt(r, {{kHexA, ""}}));
    }

    // count: one allows exactly one; many, one or more, each once. Nothing picked is no receipt.
    void theCountRuleHolds() {
        const Request one = parsed(params()).request;
        QString error;
        QVERIFY(receipt(one, {}, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        error.clear();
        QVERIFY(receipt(one, {{kHexA, ""}, {kHexB, ""}}, &error).isEmpty());
        QVERIFY(!error.isEmpty());

        QJsonObject e = effect();
        e["count"] = "many";
        const Request many = parsed(params(e)).request;
        QCOMPARE(receipt(many, {{kHexA, "A"}, {kHexB, "B"}}).value("accounts").toArray().size(), 2);
        QCOMPARE(receipt(many, {{kHexA, "A"}}).value("accounts").toArray().size(), 1);
        error.clear();
        QVERIFY(receipt(many, {}, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        error.clear();
        QVERIFY(receipt(many, {{kHexA, "A"}, {kHexA, "A"}}, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    // An id that is not 32 bytes is no account.
    void anIdThatIsNotAnAccountIsRefused() {
        const Request r = parsed(params()).request;
        QString error;
        QVERIFY(receipt(r, {{"abcd", ""}}, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(receipt(r, {{QString(64, 'z'), ""}}).isEmpty());
        QVERIFY(receipt(r, {{kHexA + "00", ""}}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(AccountsSelectTest)
#include "accounts_select_test.moc"
