#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// The automation grants the person gave (lez.accounts.automate), and the file that keeps them.
// lez_core checks no caller, so a grant is held by the module it names, which keeps itself to it;
// this is the LEZ App's record of what it handed out and still has to take back. Qt Core only:
// tests/backend/automation_grants_test.cpp checks it alone, and LezAutomation talks to the modules.
namespace automation_grants {

// Where a grant is. One on its way to its module is kept as Revoking until the module has taken
// it: if the app stops in between, the next start takes it back.
enum class State {
    Live,      // the module took it, and may sign
    Revoking,  // to be taken back: the module may hold it until it acknowledges
    Ended,     // past its end: a record, until dismissed or granted again
};
QString stateName(State state);

struct Grant {
    QString id;
    QString module;
    QString account;  // 64 lowercase hex
    QString program;  // 64 lowercase hex
    QStringList instructions;
    QString requester;     // the app that asked, and asks again to renew
    qint64 grantedAt = 0;  // seconds since the epoch
    qint64 expiresAt = 0;  // 0 for no end date
    State state = State::Revoking;
};

class Store {
public:
    // The grants in `path`. A file that can't be read is moved beside itself, never taken for an
    // empty one or written over (keptAside()).
    void load(const QString& path);
    // Writes the file whole or not at all. False when it couldn't.
    bool save() const;
    // The files that couldn't be read, now or at an earlier start, as long as they are there.
    QStringList keptAside() const;

    const QVector<Grant>& grants() const { return m_grants; }

    // `grant` is about to go to its module: kept as Revoking until confirm().
    void add(Grant grant);
    // The module took it: live, in place of every older one for its module and account, as it
    // replaced there whatever the module held.
    void confirm(const QString& id);
    // A live grant is to be taken back.
    void revoke(const QString& id);
    // The live grant that `id` would have replaced, when nobody knows whether it did.
    void revokeReplacedBy(const QString& id);
    // The module no longer holds it.
    void acknowledge(const QString& id);
    // Ends the grants past their end (no grace), and keeps the last 20 ended. True when one ended.
    bool expire(qint64 nowSecs);
    // The person has seen that it ended.
    void dismiss(const QString& id);

private:
    Grant* find(const QString& id, State state);
    void remove(const QString& id, State state);

    QString m_path;
    bool m_blocked = false;   // an unreadable file is still at m_path: nothing is written over it
    QVector<Grant> m_grants;  // oldest first
};

}  // namespace automation_grants
