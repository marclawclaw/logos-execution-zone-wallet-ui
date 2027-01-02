#pragma once

// Stands in for the logos_sdk.h the builder generates: intents_module as bind_intents() binds it,
// lez_core and blockchain_module as ExplorerService calls them, all answered by the test, so
// tests/backend drives LezIntents and the Explorer with no Basecamp.

#include <cstdint>
#include <functional>
#include <string>

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariant>

struct Timeout {
    Timeout() = default;
    explicit Timeout(int ms) : ms(ms) {}
    int ms = 20000;
};

namespace logos {
struct CallError {
    std::string code, message, origin;
    bool ok() const { return code.empty(); }
};
template <typename T>
struct AsyncResult {
    T value{};
    CallError error;
    bool ok() const { return error.ok(); }
};
enum class SubStatus { Armed, Lost, Abandoned };
}  // namespace logos

// intents_module. Every respond, request and cancel is recorded. `replies` says, in turn, what each
// respond gets back: taken, refused (it no longer waits for the delivery), a call that failed (no
// reply in time), or one of those held until release() lets it through; once they run out, it is
// taken. `requestReplies` does the same for request(). result() answers `results[handle]`, else
// pending. Replies arrive from the event loop.
class FakeIntents {
public:
    enum Reply { Take, Refuse, Fail, Hold, HoldFail };
    struct Respond {
        QString dispatch;
        bool ok = false;
        QString dataJson, error;
        int timeoutMs = 0;
    };
    struct Request {
        QString intent, paramsJson, handle;
    };
    QList<Respond> responds;
    QList<Reply> replies;
    QList<Reply> requestReplies;
    QList<Request> requests;
    QStringList cancels;
    QHash<QString, QString> results;
    int resultReads = 0;
    std::function<void(QString)> settled;
    std::function<void(logos::SubStatus, std::uint64_t)> subscription;
    QList<std::function<void()>> held;
    QObject ctx;

    Reply next() { return replies.isEmpty() ? Take : replies.takeFirst(); }
    void release() {
        const auto h = held;
        held.clear();
        for (const auto &f : h) f();
    }
    // The provider answered the request `handle`; `result` is its {ok, data, error}. `announce`:
    // the settled event fires.
    void settle(const QString &handle, const QString &result, bool announce = true) {
        results[handle] = QStringLiteral("{\"ok\":true,\"state\":\"settled\",\"result\":%1}").arg(result);
        if (announce && settled) settled(handle);
    }
};

class IntentsClient {
public:
    explicit IntentsClient(FakeIntents *f) : f(f) {}
    void onSettled(std::function<void(QString)> cb) { f->settled = std::move(cb); }
    void onSubscriptionStatus(std::function<void(logos::SubStatus, std::uint64_t)> cb) { f->subscription = std::move(cb); }
    void requestAsyncResult(const QString &intent, const QString &params, std::function<void(logos::AsyncResult<QString>)> cb, Timeout) {
        const QString handle = QStringLiteral("h%1").arg(f->requests.size() + 1);
        f->requests.push_back({intent, params, handle});
        logos::AsyncResult<QString> res;
        const FakeIntents::Reply r = f->requestReplies.isEmpty() ? FakeIntents::Take : f->requestReplies.takeFirst();
        if (r == FakeIntents::Fail || r == FakeIntents::HoldFail)
            res.error = {"timeout", "no reply from intents_module", "intents_module"};
        else if (r == FakeIntents::Refuse)
            res.value = QStringLiteral("{\"ok\":false,\"error\":\"not_declared\"}");
        else
            res.value = QStringLiteral("{\"ok\":true,\"handle\":\"%1\",\"receipt\":\"r\"}").arg(handle);
        if (r == FakeIntents::Hold || r == FakeIntents::HoldFail) { f->held << [cb, res] { cb(res); }; return; }
        later([cb, res] { cb(res); });
    }
    void resultAsyncResult(const QString &handle, const QString &, std::function<void(logos::AsyncResult<QString>)> cb, Timeout) {
        ++f->resultReads;
        const QString reply = f->results.value(handle, QStringLiteral("{\"ok\":true,\"state\":\"pending\"}"));
        later([cb, reply] { cb({reply, {}}); });
    }
    void cancelAsync(const QString &handle, const QString &, std::function<void(QString)> cb, Timeout) {
        f->cancels << handle;
        later([cb] { cb(QStringLiteral("{\"ok\":true}")); });
    }
    void cancelAsyncResult(const QString &handle, const QString &, std::function<void(logos::AsyncResult<QString>)> cb, Timeout) {
        f->cancels << handle;
        later([cb] { cb({QStringLiteral("{\"ok\":true}"), {}}); });
    }
    void respondAsyncResult(const QString &dispatch, bool ok, const QString &data, const QString &error,
                            std::function<void(logos::AsyncResult<QString>)> cb, Timeout t) {
        f->responds.push_back({dispatch, ok, data, error, t.ms});
        const FakeIntents::Reply r = f->next();
        logos::AsyncResult<QString> res;
        if (r == FakeIntents::Fail || r == FakeIntents::HoldFail)
            res.error = {"timeout", "no reply from intents_module", "intents_module"};
        else
            res.value = r == FakeIntents::Refuse ? QStringLiteral("{\"ok\":false}") : QStringLiteral("{\"ok\":true}");
        if (r == FakeIntents::Hold || r == FakeIntents::HoldFail) { f->held << [cb, res] { cb(res); }; return; }
        later([cb, res] { cb(res); });
    }

private:
    FakeIntents *f;
    void later(std::function<void()> fn) { QTimer::singleShot(0, &f->ctx, std::move(fn)); }
};

struct LogosResult {
    bool success = false;
    QVariant value;
    QString error;
};

// lez_core. Every call is recorded by name and answered from the event loop with what the fields
// say; `status` is getStatus's answer (lez_core's JSON, "" when no follower runs). Each
// start_sequencer reads the config it is given, as lez_core does: `startedOn` keeps its node_url.
// A call named in `holdCalls` waits for release().
class FakeLezCore {
public:
    QStringList calls;
    QStringList startedOn;
    QStringList holdCalls;
    QList<std::function<void()>> held;
    std::string stopCallError; // stop_sequencer's call fails (no answer from lez_core)
    // get_account_public: the chain's accounts by hex id ("" for the others), every id asked
    // about, and whether the calls themselves fail.
    QHash<QString, QString> accounts;
    QStringList accountReads;
    std::string accountCallError;
    void release() {
        const auto h = held;
        held.clear();
        for (const auto &f : h) f();
    }
    QString version = QStringLiteral("0.8.1");
    qlonglong startCode = 0;
    QString status;
    int count(const QString &name) const { return calls.count(name); }

    void versionAsync(std::function<void(QString)> cb) { answer("version", cb, version); }
    void is_sequencer_set_upAsync(const QString &, std::function<void(bool)> cb) { answer("is_sequencer_set_up", cb, true); }
    void setup_sequencerAsync(const QString &, const QString &, std::function<void(QString)> cb) {
        answer("setup_sequencer", cb, QStringLiteral("ab"));
    }
    void start_sequencerAsync(const QString &, const QString &overrides, std::function<void(qlonglong)> cb) {
        QFile config(QJsonDocument::fromJson(overrides.toUtf8()).object().value(QStringLiteral("config")).toString());
        config.open(QIODevice::ReadOnly);
        startedOn << QJsonDocument::fromJson(config.readAll())
                         .object()
                         .value(QStringLiteral("bedrock_config"))
                         .toObject()
                         .value(QStringLiteral("node_url"))
                         .toString();
        answer("start_sequencer", cb, startCode);
    }
    void stop_sequencerAsync(std::function<void(qlonglong)> cb) { answer("stop_sequencer", cb, qlonglong(0)); }
    void stop_sequencerAsyncResult(std::function<void(logos::AsyncResult<qlonglong>)> cb, Timeout = Timeout()) {
        logos::AsyncResult<qlonglong> res;
        res.error.code = stopCallError;
        answer("stop_sequencer", cb, res);
    }
    void reset_storageAsync(const QString &, bool, std::function<void(qlonglong)> cb) { answer("reset_storage", cb, qlonglong(0)); }
    void init_loggerAsync(const QString &, std::function<void()> cb) {
        calls << QStringLiteral("init_logger");
        QTimer::singleShot(0, [cb] { cb(); });
    }
    void getStatusAsync(std::function<void(QString)> cb) { answer("getStatus", cb, status); }
    void getLastFinalizedBlockIdAsync(std::function<void(QString)> cb) { answer("getLastFinalizedBlockId", cb, QString()); }
    void getBlocksAsync(const QString &, const QString &, std::function<void(QString)> cb) { answer("getBlocks", cb, QString()); }
    void getBlockByIdAsync(const QString &, std::function<void(QString)> cb) { answer("getBlockById", cb, QString()); }
    void getBlockByHashAsync(const QString &, std::function<void(QString)> cb) { answer("getBlockByHash", cb, QString()); }
    void getTransactionAsync(const QString &, std::function<void(QString)> cb) { answer("getTransaction", cb, QString()); }
    void getAccountAsync(const QString &, std::function<void(QString)> cb) { answer("getAccount", cb, QString()); }
    void getTransactionsByAccountAsync(const QString &, const QString &, const QString &, std::function<void(QString)> cb) {
        answer("getTransactionsByAccount", cb, QString());
    }

    void get_account_publicAsyncResult(const QString &id, std::function<void(logos::AsyncResult<QString>)> cb, Timeout = Timeout()) {
        accountReads << id;
        logos::AsyncResult<QString> res;
        res.error.code = accountCallError;
        if (res.ok()) res.value = accounts.value(id);
        answer("get_account_public", cb, res);
    }

    // Every public transaction sent or simulated; `sendCallError` fails the call itself.
    struct Sent {
        QStringList accounts;
        qulonglong root = 0;
        QList<bool> signers;
        QByteArray message;
        QString payer;
        QStringList programs;
        QString feeParams;
        bool dryRun = false;
    };
    QList<Sent> sent;
    std::string sendCallError;
    QString send_generic_public_transaction(const QStringList &accountIds, qulonglong root, const QList<bool> &signers,
                                            QByteArray message, const QString &payer, const QStringList &programs,
                                            const QString &feeParams, bool dryRun, logos::CallError *err = nullptr,
                                            Timeout = Timeout()) {
        sent << Sent{accountIds, root, signers, message, payer, programs, feeParams, dryRun};
        if (err) err->code = sendCallError;
        return sendCallError.empty() ? QStringLiteral(R"({"success":true,"tx_hash":"ab"})") : QString();
    }

private:
    template <typename T>
    void answer(const char *name, std::function<void(T)> cb, T value) {
        calls << QString::fromLatin1(name);
        if (holdCalls.contains(QString::fromLatin1(name))) {
            held << [cb, value] { cb(value); };
            return;
        }
        QTimer::singleShot(0, [cb, value] { cb(value); });
    }
};

// The Blockchain app's blockchain_module: its node runs or not, in `mode`, on `chainId`;
// `callError` set means the module isn't loaded ("object_unavailable"); `chainCallError` fails
// get_chain_id alone. With `hold`, the node
// check's first answer waits for release(), and says what the fields say then, as a slow check
// would.
class FakeBlockchainModule {
public:
    int infoCalls = 0;
    bool running = true;
    QString mode = QStringLiteral("Online");
    QString chainId;
    std::string callError;
    std::string chainCallError;
    bool hold = false;
    QList<std::function<void()>> held;
    QObject ctx;

    void release() {
        const auto h = held;
        held.clear();
        for (const auto &f : h) f();
    }
    void get_cryptarchia_infoAsyncResult(std::function<void(logos::AsyncResult<LogosResult>)> cb, Timeout) {
        ++infoCalls;
        auto deliver = [this, cb] {
            logos::AsyncResult<LogosResult> res;
            res.error.code = callError;
            res.value.success = running;
            if (running)
                res.value.value = QStringLiteral("{\"mode\":\"%1\",\"slot\":10}").arg(mode);
            else
                res.value.error = QStringLiteral("The node is not running.");
            cb(res);
        };
        if (hold) {
            held << deliver;
            return;
        }
        QTimer::singleShot(0, &ctx, deliver);
    }
    void get_chain_idAsyncResult(std::function<void(logos::AsyncResult<LogosResult>)> cb, Timeout) {
        QTimer::singleShot(0, &ctx, [this, cb] {
            logos::AsyncResult<LogosResult> res;
            res.error.code = chainCallError.empty() ? callError : chainCallError;
            res.value.success = !chainId.isEmpty() && res.error.code.empty();
            res.value.value = chainId;
            cb(res);
        });
    }
};

struct LogosModules {
    FakeIntents intents;
    FakeLezCore lez_core;
    FakeBlockchainModule blockchain_module;
    IntentsClient bind_intents(const QString &) { return IntentsClient(&intents); }
};
