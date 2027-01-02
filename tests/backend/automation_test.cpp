// LezAutomation against a fake module: a grant is live only once the module took it, and whatever
// the module may hold without that is taken back until it says so, across a restart too.
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include "lez_automation.h"

namespace {
constexpr int kTickMs = 50;
constexpr qint64 kDay = 24 * 60 * 60;
const QString kOk = QStringLiteral("{\"ok\":true}");
const QString kRefusal = QStringLiteral("{\"ok\":false,\"error\":\"another program\"}");
const QString kNoReply;

accounts_automate::Request request() {
    return {"Register key images on time.", "zxmr_module", QStringLiteral("ab").repeated(32), QStringLiteral("0c").repeated(32),
            {"open_justification", "settle_justification"}};
}
qint64 now() { return QDateTime::currentSecsSinceEpoch(); }
}  // namespace

class AutomationTest : public QObject {
    Q_OBJECT

    QTemporaryDir *dir = nullptr;
    LezAutomation *a = nullptr;
    // What the module answers, and what it was asked: [module, method, argument].
    QString toGrant, toRevoke;
    bool hold = false;
    QList<std::function<void()>> held;
    QList<QStringList> calls;

    void startApp() {
        a = new LezAutomation(
            [this](const QString &module, const QString &method, const QString &argument, const LezAutomation::Reply &reply) {
                calls << QStringList{module, method, argument};
                const QString answer = method == "lez_automation_grant" ? toGrant : toRevoke;
                const auto answerIt = [reply, answer] { reply(answer); };
                if (hold) held << answerIt;
                else QTimer::singleShot(0, this, answerIt);
            },
            kTickMs);
        a->start(path());
    }
    void stopApp() {
        a->stop();
        delete a;
        a = nullptr;
    }
    QString path() const { return dir->filePath("automation.json"); }
    QStringList states() const {
        QStringList out;
        for (const QVariant &g : a->list()) out << g.toMap().value("state").toString();
        return out;
    }
    QVariantMap first() const { return a->list().value(0).toMap(); }
    int count(const QString &method) const {
        int n = 0;
        for (const QStringList &c : calls) n += c.at(1) == method;
        return n;
    }
    // Allows `request()`; returns {how it ended, its id}.
    QStringList allow(qint64 expiresAt = 0) {
        QStringList ended;
        const QString why = a->allow(request(), "zxmr_ui", expiresAt,
                                     [&](const QString &error, const QString &id) { ended = {error, id}; });
        if (!why.isEmpty()) return {why};
        [&] { QTRY_VERIFY_WITH_TIMEOUT(!ended.isEmpty(), 5000); }();
        return ended;
    }

private slots:
    void init() {
        dir = new QTemporaryDir;
        toGrant = toRevoke = kOk;
        hold = false;
        held.clear();
        calls.clear();
        startApp();
    }
    void cleanup() {
        delete a;
        a = nullptr;
        delete dir;
    }

    void theModuleGetsWhatWasAllowed() {
        const qint64 end = now() + 90 * kDay;
        const QStringList ended = allow(end);
        QCOMPARE(ended.at(0), QString());
        QCOMPARE(calls.size(), 1);
        QCOMPARE(calls[0].mid(0, 2), (QStringList{"zxmr_module", "lez_automation_grant"}));
        QJsonObject grant = QJsonDocument::fromJson(calls[0].at(2).toUtf8()).object();
        QVERIFY(qAbs(grant.take("grantedAt").toInteger() - now()) < 10);
        QCOMPARE(grant, (QJsonObject{{"id", ended.at(1)}, {"account", request().account}, {"program", request().program},
                                     {"instructions", QJsonArray{"open_justification", "settle_justification"}},
                                     {"expiresAt", end}}));
        QCOMPARE(states(), QStringList{"live"});
        QCOMPARE(first().value("requester").toString(), QStringLiteral("zxmr_ui"));
        QCOMPARE(first().value("endsSoon").toBool(), false);
    }

    void noEndDateIsNull() {
        allow(0);
        QVERIFY(QJsonDocument::fromJson(calls[0].at(2).toUtf8()).object().value("expiresAt").isNull());
        QCOMPARE(first().value("expiresAt").toLongLong(), 0);
    }

    void itIsNotListedUntilTheModuleTookIt() {
        hold = true;
        QString error = "none";
        QCOMPARE(a->allow(request(), "zxmr_ui", 0, [&](const QString &e, const QString &) { error = e; }), QString());
        QTest::qWait(3 * kTickMs);
        QCOMPARE(states(), QStringList());
        QCOMPARE(count("lez_automation_revoke"), 0);
        held.takeFirst()();
        QCOMPARE(error, QString());
        QCOMPARE(states(), QStringList{"live"});
    }

    void aPastEndIsNotSent() {
        QCOMPARE(allow(now()), QStringList{"expiry"});
        QCOMPARE(calls.size(), 0);
    }

    // Refused or unanswered, it isn't granted, and it is taken back until the module says it is gone.
    void whatTheModuleDidNotTakeIsTakenBack_data() {
        QTest::addColumn<QString>("reply");
        QTest::addColumn<QString>("error");
        QTest::newRow("refused") << kRefusal << "refused";
        QTest::newRow("no reply") << kNoReply << "no_reply";
        QTest::newRow("no answer") << "{}" << "no_reply";
    }
    void whatTheModuleDidNotTakeIsTakenBack() {
        QFETCH(QString, reply);
        QFETCH(QString, error);
        toGrant = reply;
        toRevoke = kNoReply;
        const QStringList ended = allow();
        QCOMPARE(ended.at(0), error);
        QCOMPARE(states(), QStringList{"revoking"});
        QTRY_VERIFY_WITH_TIMEOUT(count("lez_automation_revoke") >= 3, 5000);
        QCOMPARE(states(), QStringList{"revoking"});
        QCOMPARE(calls.last(), (QStringList{"zxmr_module", "lez_automation_revoke", ended.at(1)}));
        toRevoke = kOk;
        QTRY_COMPARE_WITH_TIMEOUT(states(), QStringList(), 5000);
        const int sent = count("lez_automation_revoke");
        QTest::qWait(3 * kTickMs);
        QCOMPARE(count("lez_automation_revoke"), sent);
    }

    // The renewal was refused: the module still holds the grant before it.
    void aRefusedRenewalLeavesTheGrant() {
        const QString id = allow().at(1);
        toGrant = kRefusal;
        QCOMPARE(allow().at(0), QStringLiteral("refused"));
        QTRY_COMPARE_WITH_TIMEOUT(states(), QStringList{"live"}, 5000);
        QCOMPARE(first().value("id").toString(), id);
    }
    // Unanswered, the module may have put it in place of the one before it: neither counts.
    void anUnansweredRenewalTakesBothBack() {
        allow();
        toGrant = kNoReply;
        toRevoke = kNoReply;
        QCOMPARE(allow().at(0), QStringLiteral("no_reply"));
        QCOMPARE(states(), (QStringList{"revoking", "revoking"}));
        toRevoke = kOk;
        QTRY_COMPARE_WITH_TIMEOUT(states(), QStringList(), 5000);
    }

    void aRevokeShowsAtOnceAndIsSentAgainAfterARestart() {
        const QString id = allow().at(1);
        toRevoke = kNoReply;
        a->revoke(id);
        QCOMPARE(states(), QStringList{"revoking"});
        QCOMPARE(calls.last(), (QStringList{"zxmr_module", "lez_automation_revoke", id}));
        stopApp();
        calls.clear();
        toRevoke = kOk;
        startApp();
        QCOMPARE(states(), QStringList{"revoking"});
        QCOMPARE(calls.value(0), (QStringList{"zxmr_module", "lez_automation_revoke", id}));
        QTRY_COMPARE_WITH_TIMEOUT(states(), QStringList(), 5000);
    }

    // Closed while the grant is on its way: taken back, whatever the module then answers.
    void theCloseTakesBackWhatIsOnItsWay() {
        hold = true;
        bool done = false;
        QCOMPARE(a->allow(request(), "zxmr_ui", 0, [&](const QString &, const QString &) { done = true; }), QString());
        a->stop();
        QCOMPARE(count("lez_automation_revoke"), 1);
        held.takeFirst()();
        QCOMPARE(done, false);
        QCOMPARE(states(), QStringList{"revoking"});
    }

    void itEndsByItselfAndStaysListedUntilDismissed() {
        allow(now() + 1);
        QCOMPARE(states(), QStringList{"live"});
        QCOMPARE(first().value("endsSoon").toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(states(), QStringList{"ended"}, 5000);
        stopApp();
        startApp();
        QCOMPARE(states(), QStringList{"ended"});
        a->dismiss(first().value("id").toString());
        QCOMPARE(states(), QStringList());
    }

    // What can't be recorded couldn't be taken back after a restart, so it isn't sent.
    void withoutARecordNothingIsSent() {
        QVERIFY(QDir(path()).mkpath("."));  // a folder where the file goes
        QCOMPARE(allow(), QStringList{"unsaved"});
        QCOMPARE(calls.size(), 0);
        QCOMPARE(states(), QStringList());
    }

    void aRevokeThatCouldNotBeSavedIsWrittenLater() {
        const QString id = allow().at(1);
        toRevoke = kNoReply;
        QFile::remove(path());
        QVERIFY(QDir(path()).mkpath("."));
        a->revoke(id);
        QCOMPARE(states(), QStringList{"revoking"});
        QVERIFY(a->unsaved());
        QVERIFY(QDir().rmdir(path()));
        QTRY_VERIFY_WITH_TIMEOUT(!a->unsaved(), 5000);
        QVERIFY(QFile::exists(path()));
    }
};

QTEST_GUILESS_MAIN(AutomationTest)
#include "automation_test.moc"
