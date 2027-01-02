// The automation grants' store (src/automation_grants.h): what each step does to a grant, and that
// the file brings back what was true, the app stopped in the middle included.
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "automation_grants.h"

using automation_grants::Grant;
using automation_grants::State;
using automation_grants::Store;

namespace {
const QString kAccount = QStringLiteral("ab").repeated(32);
const QString kOther = QStringLiteral("cd").repeated(32);

Grant grant(const QString &id, const QString &account = kAccount, qint64 expiresAt = 2000) {
    return {id, "zxmr_module", account, QStringLiteral("0c").repeated(32), {"open_justification"}, "zxmr_ui", 1000, expiresAt,
            State::Live};
}
// "id:state", oldest first.
QStringList states(const Store &s) {
    QStringList out;
    for (const Grant &g : s.grants()) out << g.id + ":" + automation_grants::stateName(g.state);
    return out;
}
}  // namespace

class AutomationGrantsTest : public QObject {
    Q_OBJECT
    QTemporaryDir *dir = nullptr;
    QString path;

    void write(const QByteArray &bytes) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(bytes);
    }
    // What a start after this one finds.
    QStringList afterRestart(const Store &s) {
        if (!s.save()) return {"not saved"};
        Store next;
        next.load(path);
        return states(next);
    }

private slots:
    void init() {
        dir = new QTemporaryDir;
        path = dir->filePath("backend/automation.json");
    }
    void cleanup() { delete dir; }

    void aGrantIsLiveOnlyOnceItsModuleTookIt() {
        Store s;
        s.load(path);
        s.add(grant("a"));
        QCOMPARE(states(s), QStringList{"a:revoking"});
        s.confirm("a");
        QCOMPARE(states(s), QStringList{"a:live"});
    }

    void oneSentAfterAnotherOutlivesItsAnswer() {
        Store s;
        s.load(path);
        s.add(grant("a"));
        s.add(grant("b"));
        s.confirm("a");
        QCOMPARE(states(s), (QStringList{"a:live", "b:revoking"}));
        s.confirm("b");
        QCOMPARE(states(s), QStringList{"b:live"});
    }

    void aRevokeNeverConfirmedEndsWithItsGrant() {
        Store s;
        s.load(path);
        s.add(grant("a"));
        QVERIFY(s.expire(2000));
        QCOMPARE(states(s), QStringList{"a:ended"});
    }

    void aRevokeWaitsForItsAcknowledgement() {
        Store s;
        s.load(path);
        s.add(grant("a"));
        s.confirm("a");
        s.acknowledge("a");  // nothing was to be taken back
        QCOMPARE(states(s), QStringList{"a:live"});
        s.revoke("a");
        QCOMPARE(states(s), QStringList{"a:revoking"});
        QCOMPARE(afterRestart(s), QStringList{"a:revoking"});
        s.acknowledge("a");
        QCOMPARE(states(s), QStringList());
    }

    void aNewGrantReplacesTheOneForItsModuleAndAccount() {
        Store s;
        s.load(path);
        for (const Grant &g : {grant("old"), grant("other", kOther), grant("new")}) {
            s.add(g);
            s.confirm(g.id);
        }
        QCOMPARE(states(s), (QStringList{"other:live", "new:live"}));
    }

    void aGrantEndsAtItsEnd() {
        Store s;
        s.load(path);
        s.add(grant("a", kAccount, 2000));
        s.confirm("a");
        s.add(grant("forever", kOther, 0));
        s.confirm("forever");
        s.expire(1999);
        QCOMPARE(states(s), (QStringList{"a:live", "forever:live"}));
        s.expire(2000);
        QCOMPARE(states(s), (QStringList{"a:ended", "forever:live"}));
        QCOMPARE(afterRestart(s), (QStringList{"a:ended", "forever:live"}));
        s.dismiss("forever");
        s.dismiss("a");
        QCOMPARE(states(s), QStringList{"forever:live"});
    }

    void grantedAgainAnEndedOneGoes() {
        Store s;
        s.load(path);
        s.add(grant("a"));
        s.confirm("a");
        s.expire(2000);
        s.add(grant("b", kAccount, 3000));
        QCOMPARE(states(s), (QStringList{"a:ended", "b:revoking"}));
        s.confirm("b");
        QCOMPARE(states(s), QStringList{"b:live"});
    }

    void theLast20EndedAreKept() {
        Store s;
        s.load(path);
        for (int i = 0; i < 25; ++i) {
            const QString id = QString::number(i);
            s.add(grant(id, QStringLiteral("%1").arg(i, 64, 10, QLatin1Char('0'))));
            s.confirm(id);
        }
        s.expire(2000);
        QCOMPARE(s.grants().size(), 20);
        QCOMPARE(states(s).first(), QStringLiteral("5:ended"));
        QCOMPARE(states(s).last(), QStringLiteral("24:ended"));
    }

    void everyFieldComesBack() {
        Store s;
        s.load(path);
        s.add(grant("a"));
        s.confirm("a");
        QVERIFY(s.save());
        Store next;
        next.load(path);
        QCOMPARE(next.grants().size(), 1);
        const Grant g = next.grants().first();
        QCOMPARE(g.module, QStringLiteral("zxmr_module"));
        QCOMPARE(g.account, kAccount);
        QCOMPARE(g.program, QStringLiteral("0c").repeated(32));
        QCOMPARE(g.instructions, QStringList{"open_justification"});
        QCOMPARE(g.requester, QStringLiteral("zxmr_ui"));
        QCOMPARE(g.grantedAt, 1000);
        QCOMPARE(g.expiresAt, 2000);
    }

    // The app stopped before the module answered: the module may hold the new one, and no longer
    // the one it replaced, so both are taken back.
    void stoppedOnTheWayBothAreTakenBack() {
        Store s;
        s.load(path);
        s.add(grant("old"));
        s.confirm("old");
        s.add(grant("other", kOther));
        s.confirm("other");
        s.add(grant("new"));
        QCOMPARE(afterRestart(s), (QStringList{"old:revoking", "other:live", "new:revoking"}));
    }

    void noFileIsNoGrants() {
        Store s;
        s.load(path);
        QCOMPARE(states(s), QStringList());
        QCOMPARE(s.keptAside(), QStringList());
    }

    void anUnreadableFileIsKeptBeside_data() {
        QTest::addColumn<QByteArray>("bytes");
        Store s;
        s.load(path);
        s.add(grant("a"));
        QVERIFY(s.save());
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray good = f.readAll();
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("cut short") << good.left(good.size() / 2);
        QTest::newRow("another version") << QByteArray(good).replace("\"version\": 1", "\"version\": 2");
        QTest::newRow("a state it doesn't know") << QByteArray(good).replace("revoking", "paused");
        QTest::newRow("no end given") << QByteArray(good).replace("\"expiresAt\": 2000,", "");
        QTest::newRow("an end that isn't a time") << QByteArray(good).replace("2000", "2000.5");
    }
    void anUnreadableFileIsKeptBeside() {
        QFETCH(QByteArray, bytes);
        QDir().mkpath(QFileInfo(path).path());
        write(bytes);
        Store s;
        s.load(path);
        QCOMPARE(states(s), QStringList());
        QCOMPARE(s.keptAside(), QStringList{path + ".unreadable"});
        // New grants go to a new file, and the next start still says so.
        s.add(grant("b"));
        QCOMPARE(afterRestart(s), QStringList{"b:revoking"});
        QFile kept(path + ".unreadable");
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), bytes);
        Store next;
        next.load(path);
        QCOMPARE(next.keptAside(), QStringList{path + ".unreadable"});
        // A second one doesn't take the first one's place.
        write("x");
        next.load(path);
        QCOMPARE(next.keptAside().size(), 2);
    }

    void withNowhereToWriteItSaysSo() {
        Store s;
        QVERIFY(!s.save());
        s.load("/proc/nowhere/automation.json");
        QVERIFY(!s.save());
    }
};

QTEST_GUILESS_MAIN(AutomationGrantsTest)
#include "automation_grants_test.moc"
