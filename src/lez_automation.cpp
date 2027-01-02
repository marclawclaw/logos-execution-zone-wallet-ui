#include "lez_automation.h"

#include <utility>

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

using automation_grants::Grant;
using automation_grants::State;

namespace {
// The Accounts tab says that a grant ends from this long before.
constexpr qint64 kEndsSoonSecs = 14 * 24 * 60 * 60;

QString grantJson(const Grant& g) {
    const QJsonObject o{{QStringLiteral("id"), g.id},
                        {QStringLiteral("account"), g.account},
                        {QStringLiteral("program"), g.program},
                        {QStringLiteral("instructions"), QJsonArray::fromStringList(g.instructions)},
                        {QStringLiteral("grantedAt"), g.grantedAt},
                        {QStringLiteral("expiresAt"), g.expiresAt == 0 ? QJsonValue() : QJsonValue(g.expiresAt)}};
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
// The module's {ok}: undefined when it isn't an answer.
QJsonValue okOf(const QString& json) {
    return QJsonDocument::fromJson(json.toUtf8()).object().value(QStringLiteral("ok"));
}
}  // namespace

LezAutomation::LezAutomation(Call call, int tickMs, QObject* parent) : QObject(parent), m_call(std::move(call)) {
    m_tick.setInterval(tickMs);
    connect(&m_tick, &QTimer::timeout, this, &LezAutomation::tick);
}

void LezAutomation::start(const QString& path) {
    m_store.load(path);
    for (const QString& file : m_store.keptAside())
        qWarning().noquote() << "phi_lez_wallet_ui: automation grants that can't be read are kept in" << file;
    m_tick.start();
    tick();
}

void LezAutomation::stop() {
    m_tick.stop();
    m_onTheirWay.clear();
    sendRevokes();
}

QString LezAutomation::allow(const accounts_automate::Request& request, const QString& requester, qint64 expiresAt,
                             const Done& done) {
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (expiresAt != 0 && expiresAt <= now)
        return QStringLiteral("expiry");
    const Grant grant{QUuid::createUuid().toString(QUuid::WithoutBraces), request.module, request.account, request.program,
                      request.instructions, requester, now, expiresAt};
    m_store.add(grant);
    if (!m_store.save()) {
        m_store.acknowledge(grant.id);
        return QStringLiteral("unsaved");
    }
    m_onTheirWay.insert(grant.id);
    m_call(grant.module, QStringLiteral("lez_automation_grant"), grantJson(grant), [this, grant, done](const QString& json) {
        if (!m_onTheirWay.remove(grant.id))
            return;  // stopped, and taken back
        const QJsonValue ok = okOf(json);
        const QString error = !ok.isBool() ? QStringLiteral("no_reply") : ok.toBool() ? QString() : QStringLiteral("refused");
        qInfo().noquote() << "phi_lez_wallet_ui:" << grant.module << "was sent an automation grant:"
                          << (error.isEmpty() ? QStringLiteral("ok") : error + " " + json.left(200));
        if (error.isEmpty())
            m_store.confirm(grant.id);
        else if (error == QLatin1String("no_reply"))
            m_store.revokeReplacedBy(grant.id);
        save();
        if (!error.isEmpty())
            sendRevokes();
        emit changed();
        done(error, grant.id);
    });
    return QString();
}

void LezAutomation::revoke(const QString& id) {
    m_store.revoke(id);
    save();
    emit changed();
    sendRevokes();
}

void LezAutomation::dismiss(const QString& id) {
    // Out of sight here, it must be gone there: a clock set back could bring it back to life.
    for (const Grant& g : m_store.grants())
        if (g.id == id && g.state == State::Ended)
            m_call(g.module, QStringLiteral("lez_automation_revoke"), g.id, [](const QString&) {});
    m_store.dismiss(id);
    save();
    emit changed();
}

QVariantList LezAutomation::list() const {
    const qint64 soon = QDateTime::currentSecsSinceEpoch() + kEndsSoonSecs;
    QVariantList out;
    for (const Grant& g : m_store.grants()) {
        if (m_onTheirWay.contains(g.id))
            continue;
        out.append(QVariantMap{{QStringLiteral("id"), g.id},
                               {QStringLiteral("module"), g.module},
                               {QStringLiteral("account"), g.account},
                               {QStringLiteral("program"), g.program},
                               {QStringLiteral("instructions"), g.instructions},
                               {QStringLiteral("requester"), g.requester},
                               {QStringLiteral("grantedAt"), g.grantedAt},
                               {QStringLiteral("expiresAt"), g.expiresAt},
                               {QStringLiteral("state"), automation_grants::stateName(g.state)},
                               {QStringLiteral("endsSoon"), g.state == State::Live && g.expiresAt != 0 && g.expiresAt <= soon}});
    }
    return out;
}

void LezAutomation::sendRevoke(const Grant& grant) {
    m_call(grant.module, QStringLiteral("lez_automation_revoke"), grant.id, [this, grant](const QString& json) {
        if (!okOf(json).toBool()) {
            qInfo().noquote() << "phi_lez_wallet_ui:" << grant.module << "did not acknowledge a revoke, which is sent again";
            return;
        }
        m_store.acknowledge(grant.id);
        save();
        emit changed();
    });
}

void LezAutomation::sendRevokes() {
    const QVector<Grant> grants = m_store.grants();
    for (const Grant& g : grants)
        if (g.state == State::Revoking && !m_onTheirWay.contains(g.id))
            sendRevoke(g);
}

void LezAutomation::tick() {
    if (m_store.expire(QDateTime::currentSecsSinceEpoch()) || m_unsaved)
        save();
    emit changed();
    sendRevokes();
}

void LezAutomation::save() {
    m_unsaved = !m_store.save();
    if (m_unsaved)
        qWarning() << "phi_lez_wallet_ui: could not save the automation grants; trying again";
}
