// LezIntents end to end against a fake intents_module (fakes/logos_sdk.h): what the LEZ app's
// backend answers to lez.choose_deposit_account and what it asks. An answer ends another app's
// request, so it has to arrive, once, and the app's close has to wait for it.
#include <QDateTime>
#include <QtTest>

#include "logos_sdk.h"
#include "lez_intents.h"

namespace {
QJsonObject parse(const QString &s) { return QJsonDocument::fromJson(s.toUtf8()).object(); }
const QString kTaken = QStringLiteral("{\"ok\":true}");
const QString kRefused = QStringLiteral("{\"ok\":false}");
const QString kChoose = QStringLiteral("lez.choose_deposit_account");
const QString kSelect = QStringLiteral("lez.accounts.select");
const QString kAutomate = QStringLiteral("lez.accounts.automate");
const QString kHexB = QStringLiteral("01").repeated(32);
const QString kBase58A = QStringLiteral("CZ8YUVdk7znjrUmnb5n7kgySk9yRAsQDYmyCxzfSky9t");

// A lez.accounts.select request, as zXMR sends it: the effect for one public account on `chain`.
QString selectParams(const QString &chain = QStringLiteral("lez:local"), const QString &count = QStringLiteral("one"),
                     const QJsonObject &extra = {}) {
    QJsonObject o{{"purpose", "Choose the account the curator acts as in zXMR."},
                  {"effect", QJsonObject{{"schema", "lez.accounts.v1"}, {"chain", chain},
                                         {"kinds", QJsonArray{"public"}}, {"count", count}}}};
    for (auto it = extra.begin(); it != extra.end(); ++it) o.insert(it.key(), it.value());
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
const QString kHex = QStringLiteral("ab").repeated(32);

// A lez.accounts.automate request, as zXMR sends it.
QString automateParams(const QString &purpose = QStringLiteral("Register key images on time.")) {
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"purpose", purpose}, {"module", "zxmr_module"}, {"account", kHex},
                                                       {"program", kHexB}, {"instructions", QJsonArray{"open_justification"}}})
                                 .toJson(QJsonDocument::Compact));
}
// What the backend's grant says when it is on its way to the module.
const auto kOnItsWay = [](const accounts_automate::Request &, const QString &) { return QString(); };

QJsonObject target() {
    return QJsonObject{{"account_id", "CZ8YUVdk7znjrUmnb5n7kgySk9yRAsQDYmyCxzfSky9t"},
                       {"account_id_hex", kHex},
                       {"key_commitment_hex", kHex},
                       {"deposit_code", "6nfTYfwrnWUH4CCm1eoxz3YQB7joLbwMoxMATcWRrFw3Htn"}};
}
}  // namespace

class BackendTest : public QObject {
    Q_OBJECT

    LogosModules *m = nullptr;
    LezIntents *in = nullptr;
    int closed = 0;
    QString request, requester;
    QString selectRequest, selectRequester, selectPurpose, selectChain;
    QString tokenRequest;
    bool selectMany = false;
    QString automateRequest, automateRequester;
    accounts_automate::Request automateAsked;
    QList<QStringList> asks;  // intent, outcome, dataJson

    FakeIntents &intents() { return m->intents; }
    int answers(const QString &dispatch) const {
        int n = 0;
        for (const FakeIntents::Respond &r : m->intents.responds) n += r.dispatch == dispatch;
        return n;
    }
    FakeIntents::Respond answer(const QString &dispatch) const {
        for (const FakeIntents::Respond &r : m->intents.responds)
            if (r.dispatch == dispatch) return r;
        return {};
    }
    // A deposit request from `requester`, waiting for the person.
    void waiting(const QString &dispatch, const QString &from = QStringLiteral("blockchain_ui_backend")) {
        QCOMPARE(in->deliver(dispatch, kChoose, "{}", from), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(request, dispatch, 5000);
    }
    // A lez.accounts.select request from `from`, waiting for the person.
    void selecting(const QString &dispatch, const QString &params = selectParams(),
                   const QString &from = QStringLiteral("zxmr_ui_backend")) {
        QCOMPARE(in->deliver(dispatch, kSelect, params, from), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(selectRequest, dispatch, 5000);
    }
    // A lez.accounts.automate request, waiting for the person.
    void automating(const QString &dispatch) {
        QCOMPARE(in->deliver(dispatch, kAutomate, automateParams(), "zxmr_ui_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(automateRequest, dispatch, 5000);
    }

    // A lez.tokens.watch request from zXMR, waiting for the person.
    void watching(const QString &dispatch, const QJsonObject &extra = {}) {
        QJsonObject o = extra;
        o.insert("purpose", "Show your zXMR.");
        o.insert("token", QJsonObject{{"schema", "lez.token.v1"}, {"chain", "lez:local"}, {"definition", kHex},
                                      {"program", kHexB}, {"holdingProgram", kHexB}, {"symbol", "zXMR-1"}, {"decimals", 12}});
        QCOMPARE(in->deliver(dispatch, "lez.tokens.watch", QString::fromUtf8(QJsonDocument(o).toJson()), "zxmr_ui_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(tokenRequest, dispatch, 5000);
    }
    QStringList lastAsk() const { return asks.isEmpty() ? QStringList() : asks.last(); }

private slots:
    void init() {
        m = new LogosModules;
        in = new LezIntents;
        closed = 0;
        request.clear();
        requester.clear();
        selectRequest.clear();
        selectRequester.clear();
        selectPurpose.clear();
        selectChain.clear();
        selectMany = false;
        automateRequest.clear();
        automateRequester.clear();
        automateAsked = {};
        asks.clear();
        connect(in, &LezIntents::automateRequestChanged, this,
                [this](const QString &r, const QString &who, const accounts_automate::Request &asked) {
                    automateRequest = r;
                    automateRequester = who;
                    automateAsked = asked;
                });
        connect(in, &LezIntents::selectRequestChanged, this,
                [this](const QString &r, const QString &who, const QString &purpose, bool many, const QString &chain) {
                    selectRequest = r;
                    selectRequester = who;
                    selectPurpose = purpose;
                    selectMany = many;
                    selectChain = chain;
                });
        tokenRequest.clear();
        connect(in, &LezIntents::tokenRequestChanged, this, [this](const QString &r, const QString &) { tokenRequest = r; });
        connect(in, &LezIntents::depositRequestChanged, this, [this](const QString &r, const QString &who) {
            request = r;
            requester = who;
        });
        connect(in, &LezIntents::asked, this, [this](const QString &i, const QString &o, const QString &d) {
            asks << QStringList{i, o, d};
        });
        connect(in, &LezIntents::closed, this, [this] { ++closed; });
        in->attach(m);
    }
    void cleanup() {
        delete in;
        delete m;
    }

    // ---- lez.choose_deposit_account ----

    // It waits for the person, named by the asking app (its backend's name without _backend), and
    // the account picked answers it with the deposit target.
    void aPickAnswersTheRequestWithItsTarget() {
        waiting("d1");
        QCOMPARE(requester, QStringLiteral("blockchain_ui"));
        QVERIFY(intents().responds.isEmpty());
        QCOMPARE(in->answerDeposit("d1", [] { return target(); }), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QVERIFY(answer("d1").ok);
        QCOMPARE(parse(answer("d1").dataJson), target());
        QCOMPARE(request, QString());
        // Picked again, it answers nothing more.
        QCOMPARE(in->answerDeposit("d1", [] { return target(); }), QStringLiteral("replaced"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 1);
    }

    void onlyLezChooseDepositAccountIsTaken() {
        QCOMPARE(in->deliver("d1", "blockchain.bridge", "{}", "x_backend"), kRefused);
        QTest::qWait(50);
        QCOMPARE(request, QString());
    }

    // A newer request takes the dialog; the older is answered cancelled, and a pick made for the
    // older answers nothing.
    void aNewerRequestReplacesTheOlder() {
        waiting("d1", "a_backend");
        waiting("d2", "b_backend");
        QCOMPARE(requester, QStringLiteral("b"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(in->answerDeposit("d1", [] { return target(); }), QStringLiteral("replaced"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 1);
        QCOMPARE(answers("d2"), 0);
    }

    // Building the target can run the event loop (a lez_core call). A newer request arriving
    // meanwhile takes the dialog: the older is answered cancelled once, never with the account.
    void aRequestReplacedWhileItsTargetIsBuiltGetsNoAccount() {
        waiting("d1", "a_backend");
        const QString out = in->answerDeposit("d1", [this] {
            in->deliver("d2", kChoose, "{}", "b_backend");
            QTest::qWait(100);
            return target();
        });
        QCOMPARE(out, QStringLiteral("replaced"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").ok, false);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(request, QStringLiteral("d2"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 1);
    }

    // No target (the account's key couldn't be read): the request still waits, unanswered.
    void noTargetLeavesTheRequestWaiting() {
        waiting("d1");
        QCOMPARE(in->answerDeposit("d1", [] { return QJsonObject(); }), QStringLiteral("key"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 0);
        QCOMPARE(request, QStringLiteral("d1"));
    }

    // Closing the dialog answers cancelled; closing one it no longer shows answers nothing.
    void declineAnswersCancelled() {
        waiting("d1");
        in->declineDeposit("other");
        QTest::qWait(50);
        QCOMPARE(answers("d1"), 0);
        in->declineDeposit("d1");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(request, QString());
    }

    // A refusal (the network has no deposit channel) answers the request waiting with its error.
    void refuseAnswersWithItsError() {
        waiting("d1");
        in->refuseDeposit("other", QStringLiteral("failed"), QStringLiteral("no channel"));
        QTest::qWait(50);
        QCOMPARE(answers("d1"), 0);
        in->refuseDeposit("d1", QStringLiteral("failed"), QStringLiteral("no channel"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").error, QStringLiteral("failed"));
        QVERIFY(!answer("d1").ok);
        QCOMPARE(request, QString());
    }

    // An answer whose call got no reply is sent again, and one intents_module refused is not.
    void anAnswerIsSentAgainOnlyWhenItsCallFailed() {
        intents().replies = {FakeIntents::Fail};
        waiting("d1");
        in->answerDeposit("d1", [] { return target(); });
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 2, 8000);
        QVERIFY(answer("d1").ok);
        intents().replies = {FakeIntents::Refuse};
        waiting("d2");
        in->declineDeposit("d2");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d2"), 1, 5000);
        QTest::qWait(2500);
        QCOMPARE(answers("d2"), 1);
        QCOMPARE(answers("d1"), 2);
    }

    // ---- lez.accounts.select ----

    // It waits for the person, named by the asking app and with the requester's own words; nothing
    // is answered until a pick, and the receipt names only the account picked.
    void aSelectRequestWaitsAndAPickAnswersItWithTheReceipt() {
        selecting("s1");
        QCOMPARE(selectRequester, QStringLiteral("zXMR"));
        QCOMPARE(selectPurpose, QStringLiteral("Choose the account the curator acts as in zXMR."));
        QCOMPARE(selectChain, QStringLiteral("lez:local"));
        QVERIFY(!selectMany);
        QCOMPARE(in->presentSelect("s1", "local"), QString());
        QTest::qWait(50);
        QVERIFY(intents().responds.isEmpty());
        QCOMPARE(in->answerSelect("s1", {{kHex, "Savings"}}), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 5000);
        QVERIFY(answer("s1").ok);
        const QJsonObject receipt = parse(answer("s1").dataJson);
        QCOMPARE(receipt.value("state").toString(), QStringLiteral("done"));
        QCOMPARE(receipt.value("accounts").toArray(),
                 (QJsonArray{QJsonObject{{"ref", "lez:local:" + kBase58A}, {"kind", "public"}, {"label", "Savings"}}}));
        QCOMPARE(receipt.value("effect").toString().size(), 64);
        QCOMPARE(selectRequest, QString());
        // Picked again, it answers nothing more.
        QCOMPARE(in->answerSelect("s1", {{kHex, ""}}), QStringLiteral("replaced"));
        QTest::qWait(100);
        QCOMPARE(answers("s1"), 1);
    }

    // Both intents are taken, each held on its own: one never answers or replaces the other.
    void aDepositRequestAndASelectRequestWaitSideBySide() {
        waiting("d1");
        selecting("s1");
        QCOMPARE(request, QStringLiteral("d1"));
        QCOMPARE(selectRequest, QStringLiteral("s1"));
        QTest::qWait(100);
        QVERIFY(intents().responds.isEmpty());
        QCOMPARE(in->answerDeposit("s1", [] { return target(); }), QStringLiteral("replaced"));
        QCOMPARE(in->answerSelect("d1", {{kHex, ""}}), QStringLiteral("replaced"));
        in->declineSelect("s1");
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 5000);
        QCOMPARE(answers("d1"), 0);
        QCOMPARE(request, QStringLiteral("d1"));
    }

    // A request is checked before the person sees it: what doesn't parse is bad_request, and what
    // this wallet doesn't offer is failed, both answered at once, with nothing shown.
    void aBadRequestIsAnsweredAtOnceAndNeverShown() {
        const QStringList bad{QStringLiteral("{}"), QStringLiteral("nope"),
                              selectParams("eip155:1"),
                              selectParams("lez:local", "two")};
        int n = 0;
        for (const QString &params : bad) {
            const QString d = QStringLiteral("b%1").arg(++n);
            QCOMPARE(in->deliver(d, kSelect, params, "zxmr_ui_backend"), kTaken);
            QTRY_COMPARE_WITH_TIMEOUT(answers(d), 1, 5000);
            QCOMPARE(answer(d).error, QStringLiteral("bad_request"));
            QVERIFY(!answer(d).ok);
        }
        const QString privateOnly = QStringLiteral(
            R"({"purpose":"x","effect":{"schema":"lez.accounts.v1","chain":"lez:local","kinds":["private"]}})");
        QCOMPARE(in->deliver("p1", kSelect, privateOnly, "zxmr_ui_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers("p1"), 1, 5000);
        QCOMPARE(answer("p1").error, QStringLiteral("failed"));
        QVERIFY(!in->selectAsked().privateKind);
        // A request past its expiresAt: cancelled.
        QCOMPARE(in->deliver("e1", kSelect, selectParams("lez:local", "one", {{"expiresAt", 1}}), "zxmr_ui_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers("e1"), 1, 5000);
        QCOMPARE(answer("e1").error, QStringLiteral("cancelled"));
        QCOMPARE(selectRequest, QString());
    }

    // A request names a chain, and the wallet serves its own: another is refused failed before the
    // dialog, whatever the wallet holds. zXMR's regtest is the local chain.
    void aRequestForAnotherChainIsRefusedFailed() {
        selecting("s1", selectParams("lez:testnet"));
        QCOMPARE(in->presentSelect("s1", "local"), QStringLiteral("chain"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 5000);
        QCOMPARE(answer("s1").error, QStringLiteral("failed"));
        QCOMPARE(selectRequest, QString());
        // No wallet open: nothing is served.
        selecting("s2");
        QCOMPARE(in->presentSelect("s2", ""), QStringLiteral("chain"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("s2"), 1, 5000);
        QCOMPARE(answer("s2").error, QStringLiteral("failed"));
        selecting("s3", selectParams("lez:regtest"));
        QCOMPARE(in->presentSelect("s3", "local"), QString());
        QCOMPARE(in->presentSelect("s3", "testnet"), QStringLiteral("chain"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("s3"), 1, 5000);
        // Not the one waiting: nothing to present.
        QCOMPARE(in->presentSelect("s3", "local"), QStringLiteral("replaced"));
    }

    // The receipt's refs are on the chain as the requester wrote it.
    void aRegtestRequestIsAnsweredOnRegtest() {
        selecting("s1", selectParams("lez:regtest"));
        QCOMPARE(in->answerSelect("s1", {{kHex, ""}}), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 5000);
        const QJsonObject account = parse(answer("s1").dataJson).value("accounts").toArray().at(0).toObject();
        QCOMPARE(account.value("ref").toString(), "lez:regtest:" + kBase58A);
        QVERIFY(!account.contains("label"));
    }

    // count: one takes exactly one account; many takes one or more. A pick that breaks it is not
    // answered, and the request still waits.
    void theCountDecidesWhatMayBePicked() {
        selecting("s1");
        QCOMPARE(in->answerSelect("s1", {}), QStringLiteral("invalid"));
        QCOMPARE(in->answerSelect("s1", {{kHex, ""}, {kHexB, ""}}), QStringLiteral("invalid"));
        QCOMPARE(in->answerSelect("s1", {{"nope", ""}}), QStringLiteral("invalid"));
        QTest::qWait(100);
        QCOMPARE(answers("s1"), 0);
        QCOMPARE(selectRequest, QStringLiteral("s1"));

        selecting("s2", selectParams("lez:local", "many"));
        QVERIFY(selectMany);
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 5000);
        QCOMPARE(in->answerSelect("s2", {{kHex, "A"}, {kHexB, "B"}}), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("s2"), 1, 5000);
        QCOMPARE(parse(answer("s2").dataJson).value("accounts").toArray().size(), 2);
    }

    // A newer request takes the dialog; the older is answered cancelled, and a pick made for the
    // older answers nothing: an account picked for one app never answers another.
    void aNewerSelectRequestReplacesTheOlder() {
        selecting("s1", selectParams(), "a_backend");
        selecting("s2", selectParams(), "b_backend");
        QCOMPARE(selectRequester, QStringLiteral("b"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 5000);
        QCOMPARE(answer("s1").error, QStringLiteral("cancelled"));
        QCOMPARE(in->answerSelect("s1", {{kHex, ""}}), QStringLiteral("replaced"));
        QTest::qWait(100);
        QCOMPARE(answers("s1"), 1);
        QCOMPARE(answers("s2"), 0);
    }

    // Closing the dialog answers cancelled; closing one it no longer shows answers nothing.
    void closingTheSelectDialogAnswersCancelled() {
        selecting("s1");
        in->declineSelect("other");
        QTest::qWait(50);
        QCOMPARE(answers("s1"), 0);
        in->declineSelect("s1");
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 5000);
        QCOMPARE(answer("s1").error, QStringLiteral("cancelled"));
        QVERIFY(!answer("s1").ok);
        QCOMPARE(selectRequest, QString());
    }

    // The requester's expiresAt is its bound: once past, the request is answered cancelled, on its
    // own and without a pick; one picked after it is cancelled too.
    void aRequestIsAnsweredCancelledAtItsExpiry() {
        const qint64 soon = QDateTime::currentSecsSinceEpoch() + 2;
        selecting("s1", selectParams("lez:local", "one", {{"expiresAt", double(soon)}}));
        QTRY_COMPARE_WITH_TIMEOUT(answers("s1"), 1, 6000);
        QCOMPARE(answer("s1").error, QStringLiteral("cancelled"));
        QCOMPARE(selectRequest, QString());
        QCOMPARE(in->answerSelect("s1", {{kHex, ""}}), QStringLiteral("replaced"));
        QCOMPARE(answers("s1"), 1);
    }

    // The app closing answers the request waiting cancelled, and the close waits for it.
    void theCloseCancelsTheSelectRequest() {
        selecting("s1");
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QCOMPARE(answers("s1"), 1);
        QCOMPARE(answer("s1").error, QStringLiteral("cancelled"));
        QCOMPARE(selectRequest, QString());
        QCOMPARE(in->answerSelect("s1", {{kHex, ""}}), QStringLiteral("replaced"));
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
    }

    // ---- lez.accounts.automate ----

    // It waits for the person with what it asked for; allowed, it is answered once the module took the grant.
    void anAllowedAutomationAnswersOnceTheModuleTookIt() {
        automating("a1");
        QCOMPARE(automateRequester, QStringLiteral("zxmr_ui"));
        QCOMPARE(automateAsked.module, QStringLiteral("zxmr_module"));
        QCOMPARE(in->presentAutomate("a1", true), QString());
        QString granted, asker;
        QCOMPARE(in->allowAutomate("a1", [&](const accounts_automate::Request &r, const QString &who) {
            granted = r.account;
            asker = who;
            return QString();
        }), QString());
        QCOMPARE(granted, kHex);
        QCOMPARE(asker, QStringLiteral("zxmr_ui"));
        QCOMPARE(automateRequest, QString());
        QTest::qWait(50);
        QCOMPARE(answers("a1"), 0);
        in->finishAutomate("a1", QJsonObject{{"state", "granted"}, {"id", "g1"}});
        QTRY_COMPARE_WITH_TIMEOUT(answers("a1"), 1, 5000);
        QVERIFY(answer("a1").ok);
        QCOMPARE(parse(answer("a1").dataJson).value("id").toString(), QStringLiteral("g1"));
        // Allowed again, it starts nothing.
        QCOMPARE(in->allowAutomate("a1", kOnItsWay), QStringLiteral("replaced"));
    }

    void anAutomationTheModuleDidNotTakeIsAnsweredFailed() {
        automating("a1");
        QCOMPARE(in->allowAutomate("a1", kOnItsWay), QString());
        in->finishAutomate("a1", {});
        QTRY_COMPARE_WITH_TIMEOUT(answers("a1"), 1, 5000);
        QVERIFY(!answer("a1").ok);
        QCOMPARE(answer("a1").error, QStringLiteral("failed"));
    }

    // A grant that couldn't start leaves the request waiting, to be allowed again or declined.
    void anAutomationThatCouldNotStartStillWaits() {
        automating("a1");
        QCOMPARE(in->allowAutomate("a1", [](const accounts_automate::Request &, const QString &) { return QStringLiteral("unsaved"); }),
                 QStringLiteral("unsaved"));
        QCOMPARE(automateRequest, QStringLiteral("a1"));
        in->declineAutomate("a1");
        QTRY_COMPARE_WITH_TIMEOUT(answers("a1"), 1, 5000);
        QCOMPARE(answer("a1").error, QStringLiteral("cancelled"));
    }

    void aMalformedAutomationIsAnsweredAtOnce() {
        QCOMPARE(in->deliver("a1", kAutomate, automateParams("two\nlines"), "zxmr_ui_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers("a1"), 1, 5000);
        QCOMPARE(answer("a1").error, QStringLiteral("bad_request"));
        QCOMPARE(automateRequest, QString());
    }

    void anAutomationForAnAccountNotHereIsAnsweredFailed() {
        automating("a1");
        QCOMPARE(in->presentAutomate("a1", false), QStringLiteral("account"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("a1"), 1, 5000);
        QCOMPARE(answer("a1").error, QStringLiteral("failed"));
        QCOMPARE(automateRequest, QString());
    }

    // A newer one replaces the one waiting, but not one the person already allowed.
    void aNewerAutomationReplacesOnlyTheOneWaiting() {
        automating("a1");
        QCOMPARE(in->allowAutomate("a1", kOnItsWay), QString());
        automating("a2");
        automating("a3");
        QTRY_COMPARE_WITH_TIMEOUT(answers("a2"), 1, 5000);
        QCOMPARE(answer("a2").error, QStringLiteral("cancelled"));
        QCOMPARE(in->allowAutomate("a2", kOnItsWay), QStringLiteral("replaced"));
        QCOMPARE(answers("a1"), 0);
        in->finishAutomate("a1", QJsonObject{{"id", "g1"}});
        QTRY_COMPARE_WITH_TIMEOUT(answers("a1"), 1, 5000);
        QVERIFY(answer("a1").ok);
    }

    // Closed with one waiting and one on its way: both are cancelled once, and the close ends.
    void theCloseCancelsAutomations() {
        automating("a1");
        QCOMPARE(in->allowAutomate("a1", kOnItsWay), QString());
        automating("a2");
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        in->finishAutomate("a1", QJsonObject{{"id", "g1"}});
        QTest::qWait(50);
        for (const QString &dispatch : {QStringLiteral("a1"), QStringLiteral("a2")}) {
            QCOMPARE(answers(dispatch), 1);
            QCOMPARE(answer(dispatch).error, QStringLiteral("cancelled"));
        }
    }

    // ---- lez.tokens.watch ----

    void aListedTokenIsAnsweredDone() {
        watching("t1");
        QCOMPARE(in->tokenRequest().token.symbol, QStringLiteral("zXMR-1"));
        QCOMPARE(in->tokenRequest().token.addedBy, QStringLiteral("zXMR"));
        QCOMPARE(in->presentToken("t1", "local"), QString());
        int listed = 0;
        QCOMPARE(in->answerToken("t2", [&] { ++listed; }), QStringLiteral("replaced"));
        QCOMPARE(listed, 0);
        QCOMPARE(in->answerToken("t1", [&] { ++listed; }), QString());
        QCOMPARE(listed, 1);
        QTRY_COMPARE_WITH_TIMEOUT(answers("t1"), 1, 5000);
        QVERIFY(answer("t1").ok);
        QCOMPARE(answer("t1").dataJson, QStringLiteral("{\"state\":\"done\"}"));
        QCOMPARE(tokenRequest, QString());
        QCOMPARE(in->tokenRequest().token.symbol, QString());
    }

    void aTokenRequestEndsAsASelectRequestDoes() {
        watching("t1");
        QCOMPARE(in->presentToken("t1", "testnet"), QStringLiteral("chain"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("t1"), 1, 5000);
        QCOMPARE(answer("t1").error, QStringLiteral("failed"));

        watching("t2");
        watching("t3");
        QTRY_COMPARE_WITH_TIMEOUT(answers("t2"), 1, 5000);
        QCOMPARE(answer("t2").error, QStringLiteral("cancelled"));
        in->refuseToken("t3", "failed", "no such token");
        QTRY_COMPARE_WITH_TIMEOUT(answers("t3"), 1, 5000);
        QCOMPARE(answer("t3").error, QStringLiteral("failed"));

        watching("t4");
        in->declineToken("t4");
        QTRY_COMPARE_WITH_TIMEOUT(answers("t4"), 1, 5000);
        QCOMPARE(answer("t4").error, QStringLiteral("cancelled"));

        watching("t5", {{"expiresAt", double(QDateTime::currentSecsSinceEpoch() + 2)}});
        QTRY_COMPARE_WITH_TIMEOUT(answers("t5"), 1, 6000);
        QCOMPARE(answer("t5").error, QStringLiteral("cancelled"));
        int listed = 0;
        QCOMPARE(in->answerToken("t5", [&] { ++listed; }), QStringLiteral("replaced"));
        QCOMPARE(listed, 0);

        in->deliver("t6", "lez.tokens.watch", "{}", "zxmr_ui_backend");
        QTRY_COMPARE_WITH_TIMEOUT(answers("t6"), 1, 5000);
        QCOMPARE(answer("t6").error, QStringLiteral("bad_request"));
        QCOMPARE(tokenRequest, QString());
    }

    // ---- the close ----

    // The request waiting is answered cancelled, and the close waits for that answer to settle.
    void theCloseCancelsTheRequestAndWaitsForTheAnswer() {
        waiting("d1");
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QCOMPARE(answers("d1"), 1);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(answer("d1").timeoutMs, 2000);
        QCOMPARE(request, QString());
        QTest::qWait(100);
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
    }

    // Nothing held: done at once, and Synchronous says so without closed().
    void aCloseWithNothingHeldIsSynchronous() {
        QCOMPARE(int(in->close()), int(LogosShutdown::Synchronous));
        QTest::qWait(50);
        QCOMPARE(closed, 0);
        // Done: a delivery now is refused, as the host may tear the backend down.
        QCOMPARE(in->deliver("d9", kChoose, "{}", "a_backend"), kRefused);
    }

    // Taken, its turn not come yet: answered cancelled, and the close waits for it.
    void aDeliveryJustTakenIsAnsweredCancelledByTheClose() {
        QCOMPARE(in->deliver("d1", kChoose, "{}", "a_backend"), kTaken);
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QCOMPARE(answers("d1"), 1);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QTest::qWait(100);
        QCOMPARE(request, QString());
    }

    // A delivery during the close is taken and answered cancelled; the close waits for it too.
    void aDeliveryDuringTheCloseIsAnsweredCancelled() {
        waiting("d1");
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QCOMPARE(in->deliver("d2", kChoose, "{}", "a_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers("d2"), 1, 5000);
        QCOMPARE(answer("d2").error, QStringLiteral("cancelled"));
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
    }

    // An answer whose call got no reply as the app closes gets one last, short try, and the close
    // waits for it.
    void aLostAnswerGetsOneLastTryInTheClose() {
        waiting("d1");
        intents().replies = {FakeIntents::Fail, FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 2, 5000);
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QTest::qWait(2500);
        QCOMPARE(answers("d1"), 2);
    }

    // ---- intents_module restarts ----

    // It went: the request it delivered is dropped unanswered, the dialog comes down, and open
    // asks end failed. Once per restart: armed again under the new generation drops nothing more.
    void aRestartDropsWhatItHeld() {
        intents().subscription(logos::SubStatus::Armed, 1);
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(intents().resultReads > 0, 5000);
        waiting("d1");
        intents().subscription(logos::SubStatus::Lost, 1);
        QTRY_COMPARE_WITH_TIMEOUT(request, QString(), 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("failed"));
        // A delivery from the new instance, before its generation is armed, stays.
        waiting("d2");
        intents().subscription(logos::SubStatus::Armed, 2);
        QTest::qWait(100);
        QCOMPARE(request, QStringLiteral("d2"));
        QCOMPARE(answers("d1"), 0);
        // The close then has nothing of d1 to wait for.
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QCOMPARE(answers("d1"), 0);
    }

    // The loss is handled on a later turn of the event loop than the one that reported it. A
    // delivery from the new instance in between is the new instance's: it stays, and its answer
    // goes out. One taken before the loss is dropped, and the close has none of either to wait for.
    void aDeliveryRightAfterTheLossStays() {
        intents().subscription(logos::SubStatus::Armed, 1);
        QCOMPARE(in->deliver("d1", kChoose, "{}", "a_backend"), kTaken);
        intents().subscription(logos::SubStatus::Lost, 1);
        QCOMPARE(in->deliver("d2", kChoose, "{}", "b_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(request, QStringLiteral("d2"), 5000);
        QTest::qWait(100);
        QCOMPARE(request, QStringLiteral("d2"));
        QCOMPARE(answers("d1"), 0);
        QCOMPARE(in->answerDeposit("d2", [] { return target(); }), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("d2"), 1, 5000);
        QVERIFY(answer("d2").ok);
        QTest::qWait(50);
        QCOMPARE(int(in->close()), int(LogosShutdown::Synchronous));
        QCOMPARE(answers("d1"), 0);
    }

    // Armed under a new generation with no loss seen: it started over.
    void aNewGenerationWithNoLossIsARestart() {
        intents().subscription(logos::SubStatus::Armed, 1);
        waiting("d1");
        intents().subscription(logos::SubStatus::Armed, 2);
        QTRY_COMPARE_WITH_TIMEOUT(request, QString(), 5000);
        QTest::qWait(50);
        QCOMPARE(answers("d1"), 0);
    }

    // ---- asks ----

    // blockchain.receive_address: the answer reaches the view as data, the key checked and
    // lowercased; the label is passed as is.
    void aReceiveAddressAnswerReachesTheView() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(intents().requests[0].intent, QStringLiteral("blockchain.receive_address"));
        QCOMPARE(parse(intents().requests[0].paramsJson), QJsonObject());
        QTest::qWait(50);
        QVERIFY(asks.isEmpty());
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"0x%1\",\"label\":\"Mining <b>\"}}")
                                   .arg(QStringLiteral("AB").repeated(32)));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(0), QStringLiteral("blockchain.receive_address"));
        QCOMPARE(lastAsk().value(1), QStringLiteral("ok"));
        const QJsonObject data = parse(lastAsk().value(2));
        QCOMPARE(data.value("address").toString(), kHex);
        QCOMPARE(data.value("label").toString(), QStringLiteral("Mining <b>"));
    }

    // The outcomes are kept, the last of each intent, counted, for a view that wasn't connected
    // when they came; the instance tells this backend from one before it.
    void theOutcomesAreKeptForAViewConnectedLater() {
        const QVariantMap none = in->outcomes();
        QVERIFY(!none.value("instance").toString().isEmpty());
        QVERIFY(!none.contains("blockchain.receive_address"));
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":false,\"error\":\"cancelled\"}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 2, 5000);
        intents().settle("h2", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"%1\",\"label\":\"Mining\"}}").arg(kHex));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 2, 5000);
        in->askBridge(QJsonObject());
        const QVariantMap held = in->outcomes();
        QCOMPARE(held.value("instance"), none.value("instance"));
        const QVariantMap address = held.value("blockchain.receive_address").toMap();
        QCOMPARE(address.value("n").toInt(), 2);
        QCOMPARE(address.value("outcome").toString(), QStringLiteral("ok"));
        QCOMPARE(address.value("data").toMap(), (QVariantMap{{"address", kHex}, {"label", "Mining"}}));
        const QVariantMap bridge = held.value("blockchain.bridge").toMap();
        QCOMPARE(bridge.value("n").toInt(), 1);
        QCOMPARE(bridge.value("outcome").toString(), QStringLiteral("no_target"));
        LezIntents other;
        QVERIFY(other.outcomes().value("instance") != none.value("instance"));
    }

    // An answer that isn't a public key is no answer.
    void aReceiveAddressThatIsNoKeyIsABadAnswer() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"not a key\"}}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("bad_answer"));
        QCOMPARE(parse(lastAsk().value(2)), QJsonObject());
    }

    // The provider's refusal reaches the view as its error.
    void aProvidersErrorReachesTheView() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":false,\"error\":\"cancelled\"}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("cancelled"));
    }

    // blockchain.bridge carries the deposit target as its params; no target asks nothing.
    void aBridgeAskCarriesTheTarget() {
        in->askBridge(QJsonObject());
        QCOMPARE(lastAsk(), (QStringList{"blockchain.bridge", "no_target", "{}"}));
        QTest::qWait(50);
        QVERIFY(intents().requests.isEmpty());
        in->askBridge(target());
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(intents().requests[0].intent, QStringLiteral("blockchain.bridge"));
        QCOMPARE(parse(intents().requests[0].paramsJson), target());
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{}}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 2, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("ok"));
    }

    // No target replaces the open bridge ask like any newer ask: it is withdrawn, and its late
    // answer reaches nobody.
    void noTargetWithdrawsTheOpenBridgeAsk() {
        in->askBridge(target());
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(intents().resultReads > 0, 5000);
        in->askBridge(QJsonObject());
        QCOMPARE(lastAsk(), (QStringList{"blockchain.bridge", "no_target", "{}"}));
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{}}"));
        QTest::qWait(200);
        QCOMPARE(asks.size(), 1);
    }

    // No target while the open ask's request() reply is still to come: that reply, when it comes,
    // is withdrawn, not taken as the open ask.
    void noTargetWithdrawsABridgeAskStillToBeTaken() {
        intents().requestReplies = {FakeIntents::Hold};
        in->askBridge(target());
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        in->askBridge(QJsonObject());
        QCOMPARE(lastAsk().value(1), QStringLiteral("no_target"));
        intents().release();
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{}}"));
        QTest::qWait(200);
        QCOMPARE(asks.size(), 1);
        QCOMPARE(lastAsk().value(1), QStringLiteral("no_target"));
    }

    // basecamp.apps.launch names the Blockchain app, nothing else.
    void openBlockchainAppAsksForTheBlockchainApp() {
        in->askOpenBlockchainApp();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(intents().requests[0].intent, QStringLiteral("basecamp.apps.launch"));
        QCOMPARE(parse(intents().requests[0].paramsJson), (QJsonObject{{"app", "blockchain_ui"}}));
    }

    // intents_module refused the request itself (not declared, over its rate): it ends at once.
    void aRefusedRequestEndsWithItsError() {
        intents().requestReplies = {FakeIntents::Refuse};
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("not_declared"));
    }

    // A request call that got no reply ends as failed: it may still open, so not "not installed".
    void aRequestWithNoReplyEndsFailed() {
        intents().requestReplies = {FakeIntents::Fail};
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("failed"));
    }

    // A newer ask withdraws the older, whose late answer reaches nobody; only the newer's outcome
    // is reported, and the withdrawal never reads as the provider's "cancelled".
    void aNewerAskWithdrawsTheOlder() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTest::qWait(50);
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 2, 5000);
        QVERIFY(intents().cancels.contains("h1"));
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"%1\"}}").arg(kHex));
        QTest::qWait(200);
        QVERIFY(asks.isEmpty());
        intents().settle("h2", QStringLiteral("{\"ok\":false,\"error\":\"unavailable\"}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("unavailable"));
    }

    // Asked twice before the first request() reply: the first, taken late, is withdrawn.
    void aReplacedAskTakenLateIsWithdrawn() {
        intents().requestReplies = {FakeIntents::Hold};
        in->askReceiveAddress();
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 2, 5000);
        intents().release();
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        QVERIFY(!intents().cancels.contains("h2"));
    }

    // A settled event that never came: the result is read again when the subscription is armed,
    // the first time included.
    void aMissedSettledEventIsCaughtOnArmed() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTest::qWait(50);
        intents().settle("h1", QStringLiteral("{\"ok\":false,\"error\":\"timeout\"}"), false);
        QTest::qWait(100);
        QVERIFY(asks.isEmpty());
        intents().subscription(logos::SubStatus::Armed, 1);
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("timeout"));
    }

    // The close withdraws an open ask and waits for the withdrawal; no ask starts after.
    void theCloseWithdrawsOpenAsks() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTest::qWait(50);
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QVERIFY(intents().cancels.contains("h1"));
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        in->askOpenBlockchainApp();
        QTest::qWait(50);
        QCOMPARE(intents().requests.size(), 1);
    }

    // Closed while a request() reply is still to come: the close waits for it, and withdraws it.
    void theCloseWaitsForARequestReplyStillToCome() {
        intents().requestReplies = {FakeIntents::Hold};
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTest::qWait(100);
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QVERIFY(asks.isEmpty());
    }
};

QTEST_GUILESS_MAIN(BackendTest)
#include "backend_test.moc"
