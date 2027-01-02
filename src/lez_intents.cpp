#include "lez_intents.h"

#include <utility>

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QUuid>

#include "logos_sdk.h"
#include "deposit_target.h"

// The only path: the view neither asks nor answers on Basecamp's QML intent path.

namespace {
const QString kIntentsModule = QStringLiteral("intents_module");
// Provided (metadata.json `provides`).
const QString kChooseDepositIntent = QStringLiteral("lez.choose_deposit_account");
const QString kSelectIntent = QStringLiteral("lez.accounts.select");
const QString kAutomateIntent = QStringLiteral("lez.accounts.automate");
// Asked (metadata.json `uses`).
const QString kBridgeIntent = QStringLiteral("blockchain.bridge");
const QString kReceiveAddressIntent = QStringLiteral("blockchain.receive_address");
const QString kLaunchIntent = QStringLiteral("basecamp.apps.launch");
// The app the Explorer's node-offline help opens.
const QString kBlockchainApp = QStringLiteral("blockchain_ui");
// intents_module's budget for a call: it answers at once.
constexpr int kIntentsCallMs = 10000;
// An answer whose call got no reply is sent again, this many tries in all, this far apart; a
// result read likewise.
constexpr int kAttempts = 3;
constexpr int kRetryMs = 2000;
// A call made as the app closes, which waits for it: kept short.
constexpr int kUnloadCallMs = 2000;
// Open asks are read again this often, against a settled event that never came.
constexpr int kAskRereadMs = 15000;

QString compact(const QJsonObject& o) {
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
QJsonObject parseObject(const QString& s) {
    return QJsonDocument::fromJson(s.toUtf8()).object();
}
// The asking app, as Basecamp shows it: an app asks through its backend, `<app>_backend`.
QString appOf(const QString& module) {
    const QString suffix = QStringLiteral("_backend");
    return module.endsWith(suffix) ? module.left(module.size() - suffix.size()) : module;
}
}  // namespace

LezIntents::LezIntents(QObject* parent) : QObject(parent) {
    m_outcomes.insert(QStringLiteral("instance"), QUuid::createUuid().toString(QUuid::WithoutBraces));
    // intents_module has given up on the request waiting: nobody waits for its answer.
    m_expiry.setSingleShot(true);
    m_expiry.setTimerType(Qt::PreciseTimer);
    connect(&m_expiry, &QTimer::timeout, this, [this] {
        const bool dropped = m_deposits.expire(now());
        if (dropped)
            qInfo().noquote() << "phi_lez_wallet_ui:" << kChooseDepositIntent << "dropped: intents_module gave up on it";
        showDepositRequest();
        if (dropped)
            release();
    });
    // The same for lez.accounts.select, which also ends at the request's own expiresAt.
    m_selectExpiry.setSingleShot(true);
    m_selectExpiry.setTimerType(Qt::PreciseTimer);
    connect(&m_selectExpiry, &QTimer::timeout, this, [this] {
        if (accounts_select::expired(m_selectShown, QDateTime::currentSecsSinceEpoch())) {
            // Its requester's own bound: no action after it, and cancelled.
            const std::string request = m_selects.shown();
            answerSelects(m_selects.refuse(request, "cancelled", "expiresAt has passed"));
            return;
        }
        const bool dropped = m_selects.expire(now());
        if (dropped)
            qInfo().noquote() << "phi_lez_wallet_ui:" << kSelectIntent << "dropped: intents_module gave up on it";
        showSelectRequest();
        if (dropped)
            release();
    });
    m_automateExpiry.setSingleShot(true);
    m_automateExpiry.setTimerType(Qt::PreciseTimer);
    connect(&m_automateExpiry, &QTimer::timeout, this, [this] {
        const bool dropped = m_automates.expire(now());
        if (dropped)
            qInfo().noquote() << "phi_lez_wallet_ui:" << kAutomateIntent << "dropped: intents_module gave up on it";
        showAutomateRequest();
        if (dropped)
            release();
    });
    m_reread.setInterval(kAskRereadMs);
    connect(&m_reread, &QTimer::timeout, this, [this] { rereadAsks(); });
}

void LezIntents::attach(LogosModules* modules) {
    m_modules = modules;
    // A request this app asked settled: its result is read off the event's stack.
    m_modules->bind_intents(kIntentsModule).onSettled([this](const QString& handle) {
        QTimer::singleShot(0, this, [this, handle] { fetchResult(handle); });
    });
    // Noted on the event's own thread, so a delivery the new instance makes before the loss is
    // handled is taken under the new epoch.
    m_modules->bind_intents(kIntentsModule).onSubscriptionStatus(
        [this](logos::SubStatus status, std::uint64_t generation) {
            subscriptionChanged(static_cast<int>(status), generation);
        });
}

// ---- lez.choose_deposit_account, lez.accounts.select, lez.accounts.automate -----------------------

QString LezIntents::deliver(const QString& dispatch, const QString& intent, const QString& paramsJson,
                            const QString& requester) {
    if ((intent != kChooseDepositIntent && intent != kSelectIntent && intent != kAutomateIntent) || !m_modules)
        return QStringLiteral("{\"ok\":false}");
    // The close is done: the host may tear the backend down before an answer goes out, so it is
    // refused instead of taken.
    if (m_unloadDone) {
        qInfo().noquote() << "phi_lez_wallet_ui: refused" << intent << "for" << requester << "as the app has closed";
        return QStringLiteral("{\"ok\":false}");
    }
    // Held from here until its answer settles: the close waits for it.
    hold();
    if (m_unloading) {
        // Answered cancelled. Refused instead, intents_module wouldn't end the request, and its
        // asker would wait for the broker's deadline.
        qInfo().noquote() << "phi_lez_wallet_ui:" << intent << "for" << requester << "answered cancelled: the app is closing";
        QTimer::singleShot(0, this, [this, dispatch] { respond(dispatch, false, {}, QStringLiteral("cancelled")); });
        return QStringLiteral("{\"ok\":true}");
    }
    // Taken at once and handled after this call returns, unless the app closes first.
    m_arriving.insert(dispatch);
    const QString app = appOf(requester);
    const std::uint64_t epoch = m_epoch;
    QTimer::singleShot(0, this, [this, dispatch, intent, paramsJson, app, epoch] {
        if (!m_arriving.remove(dispatch))
            return;
        // intents_module went away since: nobody waits for the answer.
        if (epoch != m_epoch) {
            qInfo().noquote() << "phi_lez_wallet_ui:" << intent << "for" << app
                              << "dropped: intents_module went away";
            release();
            return;
        }
        if (intent == kSelectIntent) {
            takeSelect(dispatch, paramsJson, app);
            return;
        }
        if (intent == kAutomateIntent) {
            takeAutomate(dispatch, paramsJson, app);
            return;
        }
        qInfo().noquote() << "phi_lez_wallet_ui:" << kChooseDepositIntent << "for" << app << "waits for the person";
        answerDeposits(m_deposits.take(dispatch.toStdString(), app.toStdString(), now()));
    });
    return QStringLiteral("{\"ok\":true}");
}

QString LezIntents::answerDeposit(const QString& request, const std::function<QJsonObject()>& targetOf) {
    const auto waiting = [&] { return !m_unloading && !request.isEmpty() && request.toStdString() == m_deposits.shown(); };
    if (!waiting())
        return QStringLiteral("replaced");
    const QJsonObject target = targetOf();
    // Building it can run the event loop: the request may have been replaced, dropped or closed
    // meanwhile, and was then answered already.
    if (!waiting())
        return QStringLiteral("replaced");
    if (target.isEmpty())
        return QStringLiteral("key");
    m_deposits.answer(request.toStdString());
    qInfo().noquote() << "phi_lez_wallet_ui:" << kChooseDepositIntent << "answered with a public account";
    respond(request, true, target, {});
    showDepositRequest();
    return QString();
}

void LezIntents::declineDeposit(const QString& request) {
    answerDeposits(m_deposits.decline(request.toStdString()));
}

void LezIntents::refuseDeposit(const QString& request, const QString& error, const QString& why) {
    answerDeposits(m_deposits.refuse(request.toStdString(), error.toStdString(), why.toStdString()));
}

// The request is checked first: a bad one is answered at once, as the person has nothing to decide.
void LezIntents::takeSelect(const QString& dispatch, const QString& paramsJson, const QString& app) {
    const accounts_select::Parsed parsed = accounts_select::parse(paramsJson, QDateTime::currentSecsSinceEpoch());
    if (!parsed.error.isEmpty()) {
        qInfo().noquote() << "phi_lez_wallet_ui:" << kSelectIntent << "for" << app << "answered" << parsed.error
                          << "(" + parsed.why + ")";
        respond(dispatch, false, {}, parsed.error);
        return;
    }
    qInfo().noquote() << "phi_lez_wallet_ui:" << kSelectIntent << "for" << app << "waits for the person";
    const DepositRequests::Answers replaced = m_selects.take(dispatch.toStdString(), app.toStdString(), now());
    m_selectShown = parsed.request;
    answerSelects(replaced);
}

QString LezIntents::presentSelect(const QString& request, const QString& networkKey) {
    if (m_unloading || request.isEmpty() || request.toStdString() != m_selects.shown())
        return QStringLiteral("replaced");
    if (accounts_select::expired(m_selectShown, QDateTime::currentSecsSinceEpoch())) {
        answerSelects(m_selects.refuse(request.toStdString(), "cancelled", "expiresAt has passed"));
        return QStringLiteral("replaced");
    }
    if (!accounts_select::servesChain(m_selectShown.chain, networkKey)) {
        answerSelects(m_selects.refuse(request.toStdString(), "failed",
                                       "this wallet's network is not the chain the request names"));
        return QStringLiteral("chain");
    }
    return QString();
}

QString LezIntents::answerSelect(const QString& request, const QVector<accounts_select::Account>& picked) {
    if (m_unloading || request.isEmpty() || request.toStdString() != m_selects.shown())
        return QStringLiteral("replaced");
    if (accounts_select::expired(m_selectShown, QDateTime::currentSecsSinceEpoch())) {
        answerSelects(m_selects.refuse(request.toStdString(), "cancelled", "expiresAt has passed"));
        return QStringLiteral("expired");
    }
    QString why;
    const QJsonObject receipt = accounts_select::receipt(m_selectShown, picked, &why);
    if (receipt.isEmpty()) {
        qInfo().noquote() << "phi_lez_wallet_ui:" << kSelectIntent << "not answered:" << why;
        return QStringLiteral("invalid");
    }
    m_selects.answer(request.toStdString());
    qInfo().noquote() << "phi_lez_wallet_ui:" << kSelectIntent << "answered with" << picked.size() << "account(s) the person picked";
    respond(request, true, receipt, {});
    showSelectRequest();
    return QString();
}

void LezIntents::declineSelect(const QString& request) {
    answerSelects(m_selects.decline(request.toStdString()));
}

void LezIntents::answerSelects(const DepositRequests::Answers& answers) {
    for (const auto& a : answers) {
        qInfo().noquote() << "phi_lez_wallet_ui:" << kSelectIntent << "answered"
                          << QString::fromStdString(a.error) << "(" + QString::fromStdString(a.why) + ")";
        respond(QString::fromStdString(a.dispatch), false, {}, QString::fromStdString(a.error));
    }
    showSelectRequest();
}

void LezIntents::showSelectRequest() {
    if (m_selects.shown().empty())
        m_selectShown = {};
    emit selectRequestChanged(QString::fromStdString(m_selects.shown()), QString::fromStdString(m_selects.requester()),
                              m_selectShown.purpose, m_selectShown.many, m_selectShown.chain);
    qint64 due = m_selects.deadline();
    if (due != 0 && m_selectShown.expiresAt > 0) {
        // The wall clock's expiresAt, on the clock that only goes forward.
        const qint64 left = m_selectShown.expiresAt * 1000 - QDateTime::currentMSecsSinceEpoch();
        due = qMin(due, now() + qMax<qint64>(0, left));
    }
    if (due == 0 || m_unloading) {
        m_selectExpiry.stop();
        return;
    }
    m_selectExpiry.start(int(qMax<qint64>(0, due - now())));
}

void LezIntents::takeAutomate(const QString& dispatch, const QString& paramsJson, const QString& app) {
    const accounts_automate::Parsed parsed = accounts_automate::parse(paramsJson);
    if (!parsed.error.isEmpty()) {
        qInfo().noquote() << "phi_lez_wallet_ui:" << kAutomateIntent << "for" << app << "answered" << parsed.error
                          << "(" + parsed.why + ")";
        respond(dispatch, false, {}, parsed.error);
        return;
    }
    qInfo().noquote() << "phi_lez_wallet_ui:" << kAutomateIntent << "for" << app << "waits for the person";
    const DepositRequests::Answers replaced = m_automates.take(dispatch.toStdString(), app.toStdString(), now());
    m_automateShown = parsed.request;
    answerAutomates(replaced);
}

QString LezIntents::presentAutomate(const QString& request, bool owned) {
    if (m_unloading || request.isEmpty() || request.toStdString() != m_automates.shown())
        return QStringLiteral("replaced");
    if (owned)
        return QString();
    answerAutomates(m_automates.refuse(request.toStdString(), "failed", "the account is not a public one of this wallet"));
    return QStringLiteral("account");
}

QString LezIntents::allowAutomate(const QString& request,
                                  const std::function<QString(const accounts_automate::Request&, const QString&)>& start) {
    if (m_unloading || request.isEmpty() || request.toStdString() != m_automates.shown())
        return QStringLiteral("replaced");
    const QString why = start(m_automateShown, QString::fromStdString(m_automates.requester()));
    if (!why.isEmpty())
        return why;
    m_automates.answer(request.toStdString());
    m_automating.insert(request);
    showAutomateRequest();
    return QString();
}

void LezIntents::finishAutomate(const QString& request, const QJsonObject& data) {
    // Answered as the app closed, or nobody waits any more.
    if (!m_automating.remove(request))
        return;
    qInfo().noquote() << "phi_lez_wallet_ui:" << kAutomateIntent << "answered" << (data.isEmpty() ? "failed" : "granted");
    respond(request, !data.isEmpty(), data, QStringLiteral("failed"));
}

void LezIntents::declineAutomate(const QString& request) {
    answerAutomates(m_automates.decline(request.toStdString()));
}

void LezIntents::answerAutomates(const DepositRequests::Answers& answers) {
    for (const auto& a : answers) {
        qInfo().noquote() << "phi_lez_wallet_ui:" << kAutomateIntent << "answered"
                          << QString::fromStdString(a.error) << "(" + QString::fromStdString(a.why) + ")";
        respond(QString::fromStdString(a.dispatch), false, {}, QString::fromStdString(a.error));
    }
    showAutomateRequest();
}

void LezIntents::showAutomateRequest() {
    if (m_automates.shown().empty())
        m_automateShown = {};
    emit automateRequestChanged(QString::fromStdString(m_automates.shown()),
                                QString::fromStdString(m_automates.requester()), m_automateShown);
    const qint64 due = m_automates.deadline();
    if (due == 0 || m_unloading) {
        m_automateExpiry.stop();
        return;
    }
    m_automateExpiry.start(int(qMax<qint64>(0, due - now())));
}

// Sends each answer, then shows what waits, and when intents_module gives up on it.
void LezIntents::answerDeposits(const DepositRequests::Answers& answers) {
    for (const auto& a : answers) {
        qInfo().noquote() << "phi_lez_wallet_ui:" << kChooseDepositIntent << "answered"
                          << QString::fromStdString(a.error) << "(" + QString::fromStdString(a.why) + ")";
        respond(QString::fromStdString(a.dispatch), false, {}, QString::fromStdString(a.error));
    }
    showDepositRequest();
}

void LezIntents::showDepositRequest() {
    emit depositRequestChanged(QString::fromStdString(m_deposits.shown()),
                               QString::fromStdString(m_deposits.requester()));
    const qint64 due = m_deposits.deadline();
    if (due == 0 || m_unloading) {
        m_expiry.stop();
        return;
    }
    m_expiry.start(int(qMax<qint64>(0, due - now())));
}

// A clock that only goes forward: the deadline is not moved by changes to the system time.
qint64 LezIntents::now() {
    if (!m_clock.isValid())
        m_clock.start();
    return m_clock.elapsed();
}

void LezIntents::respond(const QString& dispatch, bool ok, const QJsonObject& data, const QString& error) {
    sendAnswer(dispatch, ok, ok ? compact(data) : QStringLiteral("{}"), ok ? QString() : error, 1, false);
}

// While the app closes, a try that got no reply goes once more at once, as the last; the close
// waits for it.
void LezIntents::sendAnswer(const QString& dispatch, bool ok, const QString& dataJson, const QString& error,
                            int attempt, bool last) {
    if (dispatch.isEmpty() || !m_modules) {
        qWarning().noquote() << "phi_lez_wallet_ui: no intents_module to answer" << dispatch;
        release();
        return;
    }
    m_modules->bind_intents(kIntentsModule).respondAsyncResult(dispatch, ok, dataJson, error,
        [this, dispatch, ok, dataJson, error, attempt, last](logos::AsyncResult<QString> res) {
            QTimer::singleShot(0, this, [this, dispatch, ok, dataJson, error, attempt, last, res] {
                // A reply either way is final. Refused means intents_module no longer waits for
                // this answer (answered already, withdrawn by its asker, or past its deadline).
                if (res.ok() && !res.value.isEmpty()) {
                    if (!parseObject(res.value).value(QStringLiteral("ok")).toBool())
                        qInfo().noquote() << "phi_lez_wallet_ui: intents_module did not take the answer to" << dispatch;
                    release();
                    return;
                }
                // No reply: the answer may not have arrived. Sending it again is safe, because a
                // second copy of one that did arrive is refused.
                if (last || attempt >= kAttempts) {
                    qWarning().noquote() << "phi_lez_wallet_ui: could not answer" << dispatch << "after" << attempt << "tries";
                    release();
                    return;
                }
                if (m_unloading) {
                    sendAnswer(dispatch, ok, dataJson, error, attempt + 1, true);
                    return;
                }
                // Kept until then, so a close in the meantime sends it at once.
                m_answersDue.insert(dispatch, {ok, dataJson, error, attempt});
                QTimer::singleShot(kRetryMs * attempt, this, [this, dispatch] {
                    if (!m_answersDue.contains(dispatch))
                        return;
                    const DueAnswer due = m_answersDue.take(dispatch);
                    sendAnswer(dispatch, due.ok, due.dataJson, due.error, due.attempt + 1, false);
                });
            });
        },
        Timeout(m_unloading ? kUnloadCallMs : kIntentsCallMs));
}

// ---- intents_module's lifecycle ----------------------------------------------------------------

// Lost or abandoned: intents_module went, and with it what it delivered and held. Armed under a
// new generation with no loss seen: it started over. Handled once per restart. The epoch moves
// here, on the event's thread, and the rest is queued, so a delivery taken after this, the new
// instance's, stays. Every Armed reads the open asks again: one may have settled before the
// subscription was up.
void LezIntents::subscriptionChanged(int status, std::uint64_t generation) {
    const auto s = static_cast<logos::SubStatus>(status);
    if (s == logos::SubStatus::Lost || s == logos::SubStatus::Abandoned) {
        const bool gone = s == logos::SubStatus::Abandoned;
        if (!m_down || gone) {
            ++m_epoch;
            QTimer::singleShot(0, this, [this, gone] { restarted(gone); });
        }
        m_down = true;
        return;
    }
    if (s != logos::SubStatus::Armed)
        return;
    const bool renewed = m_generation != 0 && generation != m_generation;
    m_generation = generation;
    if (renewed && !m_down) {
        ++m_epoch;
        QTimer::singleShot(0, this, [this] { restarted(false); });
    }
    m_down = false;
    QTimer::singleShot(0, this, [this] { rereadAsks(); });
}

void LezIntents::restarted(bool gone) {
    if (m_unloading)
        return;
    qInfo() << "phi_lez_wallet_ui: intents_module went away; its requests are gone";
    // Delivered: no asker is left to answer, so the request waiting comes down unanswered.
    const std::size_t dropped = m_deposits.forget() + m_selects.forget() + m_automates.forget()
                                + std::exchange(m_automating, {}).size();
    showDepositRequest();
    showSelectRequest();
    showAutomateRequest();
    for (std::size_t i = 0; i < dropped; ++i)
        release();
    // Taken and not handled yet: those from before the loss are dropped on their turn (m_epoch).
    // Asked: none of it settles now. Gone for good, nor does an ask whose request() reply is still
    // to come. Started over, that ask may have gone to the new one, and a reply from the old one
    // ends it as failed anyway.
    for (const QString& intent : m_asks.keys()) {
        Ask& a = m_asks[intent];
        if (!a.handle.isEmpty()) {
            finishAsk(intent, QStringLiteral("failed"));
        } else if (gone && a.asking.waiting(a.number)) {
            ++a.number;
            finishAsk(intent, QStringLiteral("failed"));
        }
    }
}

// Every delivery taken is answered, or waits for an answer already sent; each answer's last try
// is short. Done once all of them, and the withdrawals, have settled: each call has a timeout, so
// the close ends.
LogosShutdown LezIntents::close() {
    m_unloading = true;
    // Held until this returns, so no reply can finish the close before then; done by then, it
    // reports Synchronous instead of closed().
    hold();
    m_inClose = true;
    m_expiry.stop();
    m_selectExpiry.stop();
    m_automateExpiry.stop();
    m_reread.stop();
    // Taken, not handled yet: nothing here will handle them now.
    for (const QString& dispatch : std::exchange(m_arriving, QSet<QString>()))
        respond(dispatch, false, {}, QStringLiteral("cancelled"));
    // Waiting to be sent again: a last try now.
    const QHash<QString, DueAnswer> due = std::exchange(m_answersDue, {});
    for (auto it = due.cbegin(); it != due.cend(); ++it)
        sendAnswer(it.key(), it->ok, it->dataJson, it->error, it->attempt + 1, true);
    for (const DepositRequests::Answer& a : m_deposits.closeAll("the app closed"))
        respond(QString::fromStdString(a.dispatch), false, {}, QStringLiteral("cancelled"));
    showDepositRequest();
    for (const DepositRequests::Answer& a : m_selects.closeAll("the app closed"))
        respond(QString::fromStdString(a.dispatch), false, {}, QStringLiteral("cancelled"));
    showSelectRequest();
    for (const DepositRequests::Answer& a : m_automates.closeAll("the app closed"))
        respond(QString::fromStdString(a.dispatch), false, {}, QStringLiteral("cancelled"));
    showAutomateRequest();
    for (const QString& dispatch : std::exchange(m_automating, {}))
        respond(dispatch, false, {}, QStringLiteral("cancelled"));
    for (auto it = m_asks.begin(); it != m_asks.end(); ++it) {
        // A reply still to come, replaced or not, is waited for and withdraws what intents_module
        // took (requested()); an open request is withdrawn now.
        m_held += it->asking.close();
        withdrawOnUnload(it->handle, it->receipt);
        ++it->number;
        it->handle.clear();
        it->receipt.clear();
    }
    release();
    m_inClose = false;
    return m_unloadDone ? LogosShutdown::Synchronous : LogosShutdown::Asynchronous;
}

bool LezIntents::refuseWhileClosing(const char* what) const {
    if (!m_unloading)
        return false;
    qInfo().noquote() << "phi_lez_wallet_ui:" << what << "not asked: the app is closing";
    return true;
}

void LezIntents::release() {
    if (m_held > 0)
        --m_held;
    if (!m_unloading || m_held > 0 || m_unloadDone)
        return;
    m_unloadDone = true;
    if (!m_inClose)
        emit closed();
}

void LezIntents::withdrawOnUnload(const QString& handle, const QString& receipt) {
    if (handle.isEmpty() || !m_modules)
        return;
    hold();
    m_modules->bind_intents(kIntentsModule).cancelAsyncResult(handle, receipt,
        [this](logos::AsyncResult<QString>) { QTimer::singleShot(0, this, [this] { release(); }); },
        Timeout(kUnloadCallMs));
}

void LezIntents::withdraw(const QString& handle, const QString& receipt) {
    if (handle.isEmpty() || !m_modules)
        return;
    m_modules->bind_intents(kIntentsModule).cancelAsync(handle, receipt, [](QString) {}, Timeout(kIntentsCallMs));
}

// ---- asks --------------------------------------------------------------------------------------

void LezIntents::askBridge(const QJsonObject& target) {
    if (refuseWhileClosing("blockchain.bridge"))
        return;
    if (target.isEmpty()) {
        replaceAsk(kBridgeIntent);
        finishAsk(kBridgeIntent, QStringLiteral("no_target"));
        return;
    }
    ask(kBridgeIntent, target);
}

void LezIntents::askReceiveAddress() {
    if (refuseWhileClosing("blockchain.receive_address"))
        return;
    ask(kReceiveAddressIntent, QJsonObject{});
}

void LezIntents::askOpenBlockchainApp() {
    if (refuseWhileClosing("basecamp.apps.launch"))
        return;
    ask(kLaunchIntent, QJsonObject{{QStringLiteral("app"), kBlockchainApp}});
}

int LezIntents::replaceAsk(const QString& intent) {
    Ask& a = m_asks[intent];
    withdraw(a.handle, a.receipt);
    a.handle.clear();
    a.receipt.clear();
    return ++a.number;
}

void LezIntents::ask(const QString& intent, const QJsonObject& params) {
    const int number = replaceAsk(intent);
    Ask& a = m_asks[intent];
    if (!m_modules) {
        finishAsk(intent, QStringLiteral("failed"));
        return;
    }
    a.asking.sent(number);
    m_modules->bind_intents(kIntentsModule).requestAsyncResult(intent, compact(params),
        [this, intent, number](logos::AsyncResult<QString> reply) {
            const bool answered = reply.ok();
            const QJsonObject r = parseObject(reply.value);
            QTimer::singleShot(0, this, [this, intent, number, answered, r] { requested(intent, number, answered, r); });
        },
        Timeout(kIntentsCallMs));
}

// request()'s reply to ask `number`.
void LezIntents::requested(const QString& intent, int number, bool answered, const QJsonObject& r) {
    Ask& a = m_asks[intent];
    const QString handle = r.value(QStringLiteral("handle")).toString();
    const QString receipt = r.value(QStringLiteral("receipt")).toString();
    const bool awaited = a.asking.replied(number);  // by the close
    switch (requestReply(number, a.number, answered, r.value(QStringLiteral("ok")).toBool(), !handle.isEmpty())) {
    case RequestReply::Withdraw:
        if (awaited)
            withdrawOnUnload(handle, receipt);
        else
            withdraw(handle, receipt);
        break;
    case RequestReply::Ignore:
        break;
    case RequestReply::Ended: {
        const QString why = answered ? r.value(QStringLiteral("error")).toString() : QString();
        finishAsk(intent, why.isEmpty() ? QStringLiteral("failed") : why);
        break;
    }
    case RequestReply::Waiting:
        a.handle = handle;
        a.receipt = receipt;
        if (!m_reread.isActive())
            m_reread.start();
        fetchResult(handle);  // it may have settled before this reply
        break;
    }
    if (awaited)
        release();
}

void LezIntents::rereadAsks() {
    if (m_unloading)
        return;
    bool open = false;
    for (auto it = m_asks.cbegin(); it != m_asks.cend(); ++it) {
        if (it->handle.isEmpty())
            continue;
        open = true;
        fetchResult(it->handle);
    }
    if (!open)
        m_reread.stop();
}

// Unsettled, it waits for the settled event; settled twice (event and reply), it ends once.
void LezIntents::fetchResult(const QString& handle, int attempt) {
    if (handle.isEmpty() || !m_modules || m_unloading)
        return;
    for (auto it = m_asks.cbegin(); it != m_asks.cend(); ++it) {
        if (it->handle != handle)
            continue;
        const QString intent = it.key();
        m_modules->bind_intents(kIntentsModule).resultAsyncResult(handle, it->receipt,
            [this, intent, handle, attempt](logos::AsyncResult<QString> reply) {
                const bool answered = reply.ok();
                const QJsonObject r = parseObject(reply.value);
                QTimer::singleShot(0, this, [this, intent, handle, attempt, answered, r] {
                    if (m_unloading || m_asks.value(intent).handle != handle)
                        return;
                    switch (resultReply(answered, r.value(QStringLiteral("ok")).toBool(),
                                        r.value(QStringLiteral("state")).toString().toStdString(), attempt, kAttempts)) {
                    case ResultReply::Pending:
                        return;
                    case ResultReply::ReadAgain:
                        QTimer::singleShot(kRetryMs * attempt, this,
                                           [this, handle, attempt] { fetchResult(handle, attempt + 1); });
                        return;
                    case ResultReply::Failed:
                        // It may still be open in intents_module, and nothing will read it now.
                        withdraw(handle, m_asks.value(intent).receipt);
                        finishAsk(intent, QStringLiteral("failed"));
                        return;
                    case ResultReply::Settled:
                        break;
                    }
                    const QJsonObject result = r.value(QStringLiteral("result")).toObject();
                    const QString error = result.value(QStringLiteral("error")).toString();
                    if (result.value(QStringLiteral("ok")).toBool())
                        finishAsk(intent, QStringLiteral("ok"), result.value(QStringLiteral("data")).toObject());
                    else
                        finishAsk(intent, error.isEmpty() ? QStringLiteral("failed") : error);
                });
            },
            Timeout(kIntentsCallMs));
        return;
    }
}

// The answer goes to the view as data, checked here: a Logos Blockchain public key is 64 hex
// characters, and anything else is no answer. The label is the other app's text, passed as is.
void LezIntents::finishAsk(const QString& intent, const QString& outcome, const QJsonObject& data) {
    Ask& a = m_asks[intent];
    a.handle.clear();
    a.receipt.clear();
    QString result = outcome;
    QJsonObject shown;
    if (outcome == QLatin1String("ok") && intent == kReceiveAddressIntent) {
        QString key = data.value(QStringLiteral("address")).toString().trimmed().toLower();
        if (key.startsWith(QLatin1String("0x")))
            key = key.mid(2);
        if (deposit_target::isHex32(key.toStdString())) {
            shown.insert(QStringLiteral("address"), key);
            shown.insert(QStringLiteral("label"), data.value(QStringLiteral("label")).toString());
        } else {
            result = QStringLiteral("bad_answer");
        }
    }
    qInfo().noquote() << "phi_lez_wallet_ui:" << intent << "asked:" << result;
    const int n = m_outcomes.value(intent).toMap().value(QStringLiteral("n")).toInt() + 1;
    m_outcomes.insert(intent, QVariantMap{{QStringLiteral("n"), n},
                                          {QStringLiteral("outcome"), result},
                                          {QStringLiteral("data"), shown.toVariantMap()}});
    emit asked(intent, result, compact(shown));
}
