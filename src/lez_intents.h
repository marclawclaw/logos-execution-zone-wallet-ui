#pragma once

#include <atomic>
#include <cstdint>
#include <functional>

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantMap>
#include <QVector>

#include "logos_module_context.h"
#include "accounts_automate.h"
#include "accounts_select.h"
#include "deposit_requests.h"
#include "intent_replies.h"

struct LogosModules;

// The LEZ app's intents, through intents_module: what its backend answers
// (lez.choose_deposit_account, lez.accounts.select, lez.accounts.automate) and asks (blockchain.bridge,
// blockchain.receive_address, basecamp.apps.launch). The backend owns one, forwards its slots and deliveries here, and shows
// what it reports; the view shows it. It reaches intents_module only, so tests/backend drives it
// against a fake of that alone.
class LezIntents : public QObject {
    Q_OBJECT
public:
    explicit LezIntents(QObject* parent = nullptr);

    // intents_module, once the backend's context is ready.
    void attach(LogosModules* modules);

    // lez.choose_deposit_account, lez.accounts.select and lez.accounts.automate, from intents_module (the
    // generated glue takes it from intents_module only). Each waits for the person, one at a time per intent: a
    // newer one of the same intent replaces it, answered cancelled. One taken while the app closes is answered cancelled, and the close waits for
    // each answer; once the close is done, one is refused.
    QString deliver(const QString& dispatch, const QString& intent, const QString& paramsJson,
                    const QString& requester);
    // The person picked an account for `request`; `target` is its deposit target, built by the
    // backend (`targetOf` runs only if `request` is the one waiting, and may run the event loop).
    // "" when the answer went out, "replaced" when `request` isn't the one waiting, "key" when
    // there is no target.
    QString answerDeposit(const QString& request, const std::function<QJsonObject()>& targetOf);
    void declineDeposit(const QString& request);
    // `request` is answered `error` (`why` for the log), if it is the one waiting.
    void refuseDeposit(const QString& request, const QString& error, const QString& why);

    // lez.accounts.select (LIP 601; src/accounts_select.h). The request is checked when it is
    // delivered, so one that is malformed, expired, or asks for what this wallet doesn't offer is
    // answered at once (bad_request, cancelled, failed), without showing anything.
    // The view is about to show `request` with the wallet on `networkKey`: "" to show it,
    // "replaced" when it isn't the one waiting (or is past its expiresAt, answered cancelled),
    // "chain" when the wallet's network isn't the chain it names (answered failed, nothing shown).
    QString presentSelect(const QString& request, const QString& networkKey);
    // The person picked `picked` for `request`: "" when the receipt went out, "replaced" when it
    // isn't the one waiting, "expired" when its expiresAt passed (answered cancelled), "invalid"
    // when the picks break its count (it still waits).
    QString answerSelect(const QString& request, const QVector<accounts_select::Account>& picked);
    void declineSelect(const QString& request);

    // lez.accounts.automate (src/accounts_automate.h), checked when it is delivered like the one above.
    // The view is about to show `request`: "" to show it, "replaced" when it isn't the one waiting, and
    // "account" when its account isn't a public one of this wallet (`owned`; answered failed).
    QString presentAutomate(const QString& request, bool owned);
    // The person allowed `request`: `start` sends the grant to its module, and returns why it can't ("" when
    // it is on its way). "replaced" when `request` isn't the one waiting, else what `start` returned: on
    // "" it waits no more, and finishAutomate() answers it; otherwise it still waits.
    QString allowAutomate(const QString& request,
                          const std::function<QString(const accounts_automate::Request&, const QString& requester)>& start);
    // The module's answer came: granted with `data`, or failed when that is empty.
    void finishAutomate(const QString& request, const QJsonObject& data);
    void declineAutomate(const QString& request);

    // Asks from the person's click. A newer ask of the same intent withdraws the older one. An
    // empty bridge target is "no_target" at once.
    void askBridge(const QJsonObject& target);
    void askReceiveAddress();
    void askOpenBlockchainApp();

    // The app is closing: the deposit request waiting is answered cancelled, and the asks
    // withdrawn. Asynchronous until every answer and withdrawal has settled (each call has a short
    // timeout), then closed().
    LogosShutdown close();
    bool closing() const { return m_unloading; }

    // The last outcome of each intent asked, as LEZWalletBackend.rep's askOutcomes: {instance,
    // <intent>: {n, outcome, data}}. `n` counts the intent's outcomes since this backend started, and
    // `instance` names this backend, so a view connected again shows what ended while it was away
    // and tells a backend that came back, counting from 1 again.
    QVariantMap outcomes() const { return m_outcomes; }

signals:
    // The deposit request waiting for the person, "" when none, and the asking app.
    void depositRequestChanged(const QString& request, const QString& requester);
    // The lez.accounts.select request waiting for the person, "" when none: the asking app, its
    // purpose (the requester's words), whether it takes many accounts, and the chain it names.
    void selectRequestChanged(const QString& request, const QString& requester, const QString& purpose,
                              bool many, const QString& chain);
    // The lez.accounts.automate request waiting for the person, "" when none, and the asking app.
    void automateRequestChanged(const QString& request, const QString& requester,
                                const accounts_automate::Request& asked);
    // An ask ended; outcomes() has it.
    void asked(const QString& intent, const QString& outcome, const QString& dataJson);
    // The close is done.
    void closed();

private:
    void showDepositRequest();
    void answerDeposits(const DepositRequests::Answers& answers);
    void showSelectRequest();
    void answerSelects(const DepositRequests::Answers& answers);
    void takeSelect(const QString& dispatch, const QString& paramsJson, const QString& app);
    void showAutomateRequest();
    void answerAutomates(const DepositRequests::Answers& answers);
    void takeAutomate(const QString& dispatch, const QString& paramsJson, const QString& app);
    qint64 now();
    // Ends a delivery: its answer is settled once intents_module replied, or its last try failed.
    void respond(const QString& dispatch, bool ok, const QJsonObject& data, const QString& error);
    // One try at handing intents_module an answer. A reply either way is final; a call that got
    // no reply is tried again, a few times. `last`: no try after this one (the app closes).
    void sendAnswer(const QString& dispatch, bool ok, const QString& dataJson, const QString& error,
                    int attempt, bool last);
    // intents_module's subscription, as LpClient reports it (logos::SubStatus), on the event's
    // own thread.
    void subscriptionChanged(int status, std::uint64_t generation);
    // intents_module went away (`gone`: for good): what it delivered and held is gone.
    void restarted(bool gone);
    // `what` doesn't start, as the app is closing; the log says so.
    bool refuseWhileClosing(const char* what) const;
    // A delivery taken, or a call the close waits for: held until it settles. The close is done
    // when nothing is held.
    void hold() { ++m_held; }
    void release();
    void withdraw(const QString& handle, const QString& receipt);
    void withdrawOnUnload(const QString& handle, const QString& receipt);
    // The ask of `intent` that a newer one replaces: withdrawn now if it is open, else when its
    // request() reply comes. Returns the newer one's number.
    int replaceAsk(const QString& intent);
    void ask(const QString& intent, const QJsonObject& params);
    void requested(const QString& intent, int number, bool answered, const QJsonObject& reply);
    // A read with no reply is tried again, a few times, before the ask ends as failed.
    void fetchResult(const QString& handle, int attempt = 1);
    void rereadAsks();
    void finishAsk(const QString& intent, const QString& outcome, const QJsonObject& data = {});

    LogosModules* m_modules = nullptr;
    // The request waiting for the person; m_expiry drops it at intents_module's deadline.
    DepositRequests m_deposits;
    QTimer m_expiry;
    // The same for lez.accounts.select: its tracker, the request waiting as it was checked, and
    // the timer for the sooner of intents_module's deadline and the request's expiresAt.
    DepositRequests m_selects;
    accounts_select::Request m_selectShown;
    QTimer m_selectExpiry;
    // The same for lez.accounts.automate, and the requests allowed whose module hasn't answered yet.
    DepositRequests m_automates;
    accounts_automate::Request m_automateShown;
    QTimer m_automateExpiry;
    QSet<QString> m_automating;
    QElapsedTimer m_clock;
    // Deliveries taken and not handled yet: they are handled on the next turn of the event loop,
    // unless intents_module went away since they were taken (m_epoch moved).
    QSet<QString> m_arriving;
    std::atomic<std::uint64_t> m_epoch{0};
    // Answers whose last try got no reply, until they are sent again.
    struct DueAnswer { bool ok = false; QString dataJson; QString error; int attempt = 1; };
    QHash<QString, DueAnswer> m_answersDue;
    // Every delivery taken, from deliver() until its answer settles or it is dropped unanswered,
    // and the close's own calls. The close is done once m_held is 0, and from then (m_unloadDone)
    // deliver() refuses.
    int m_held = 0;
    bool m_unloading = false;
    bool m_unloadDone = false;
    bool m_inClose = false;
    // The subscription: the generation last armed, and whether it went since (lost or
    // abandoned), so a restart is handled once. On the event's thread only.
    std::uint64_t m_generation = 0;
    bool m_down = false;
    // The requests this app asked, one per intent; `number` tells a replaced one's replies, and
    // `asking` holds those whose request() reply hasn't come.
    struct Ask { int number = 0; QString handle; QString receipt; Asking asking; };
    QHash<QString, Ask> m_asks;
    // Re-reads open asks, against a settled event that never came.
    QTimer m_reread;
    QVariantMap m_outcomes;
};
