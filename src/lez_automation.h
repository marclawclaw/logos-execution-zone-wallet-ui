#pragma once

#include <functional>

#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include "accounts_automate.h"
#include "automation_grants.h"

// Hands automation grants to the modules they name, and takes them back. lez_core checks no
// caller, so the module holds the grant and keeps itself to it: a grant is live only once its
// module took it, and a revoke is sent again until the module acknowledges it, also after a restart.
// It reaches the modules through `Call` alone, so tests/backend drives it with a fake one.
class LezAutomation : public QObject {
    Q_OBJECT
public:
    // `method` of `module` with one argument. `reply` comes later, from the event loop, always and
    // once: the module's answer, or "" when none came in time.
    using Reply = std::function<void(const QString& json)>;
    using Call = std::function<void(const QString& module, const QString& method, const QString& argument, const Reply& reply)>;
    // How a grant ended: `error` is "" when the module took it, "refused" when it said no and
    // "no_reply" when nobody knows whether it did.
    using Done = std::function<void(const QString& error, const QString& id)>;

    // Revokes are sent again, and ends looked for, every `tickMs`.
    explicit LezAutomation(Call call, int tickMs = 30000, QObject* parent = nullptr);

    // Reads the grants kept in `path`, and takes up the revokes an earlier start left.
    void start(const QString& path);
    // The app is closing: a grant still on its way is taken back, as nobody hears its answer.
    void stop();

    // The person allowed `request` until `expiresAt` (seconds, 0 for no end date). "" when the grant is on its
    // way, and `done` comes; "expiry" when that time has passed and "unsaved" when it can't be
    // recorded, which would leave a grant nobody can take back (then nothing was sent).
    QString allow(const accounts_automate::Request& request, const QString& requester, qint64 expiresAt, const Done& done);
    void revoke(const QString& id);
    void dismiss(const QString& id);

    // Each grant as the view shows it: {id, module, account, program, instructions, requester, grantedAt,
    // expiresAt, state ("live", "revoking", "ended"), endsSoon}. One still on its way isn't listed.
    QVariantList list() const;
    // Records that couldn't be read, kept where they are (paths).
    QStringList keptAside() const { return m_store.keptAside(); }
    // The last change couldn't be written yet: a restart would bring back what was before it.
    bool unsaved() const { return m_unsaved; }

signals:
    void changed();

private:
    void sendRevoke(const automation_grants::Grant& grant);
    void sendRevokes();
    // Ends what is past its end, sends the revokes again and writes what couldn't be written.
    void tick();
    void save();

    Call m_call;
    automation_grants::Store m_store;
    // Grants whose module hasn't answered yet.
    QSet<QString> m_onTheirWay;
    bool m_unsaved = false;
    QTimer m_tick;
};
