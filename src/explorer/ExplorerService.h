#pragma once

#include <QJsonArray>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <vector>

class QNetworkAccessManager;
class QTimer;
struct LogosModules;
struct SyncStatus;

/**
 * @brief The LEZ block explorer's backend logic, inside the LEZ app's module.
 *
 * Ported from lez-explorer-ui's LezExplorerUiBackend. A Basecamp module has one .rep backend, so
 * the explorer can't come in as its own module: the wallet backend owns one of these, forwards
 * its state to `explorer*` PROPs and its reads to `explorer*` SLOTs.
 *
 * Nothing here waits. A QtRO slot can only answer by returning, so a read that waited for its
 * answer would hold the backend's thread (and every other call into it) for as long as the
 * indexer or lez_core takes. Every read is asynchronous instead: lez_core's `…Async` calls and
 * QNetworkReply callbacks, with the answer delivered later by a signal (pageLoaded,
 * searchAnswered, settingsAnswered) or a PROP (the block feed, the status).
 *
 * Where it reads from follows the wallet's network (setNetwork): the network's indexer when it
 * has one, else the in-app follower on the network's channel through the local Blockchain node,
 * else nothing (Local or Custom without a channel). Each change of source starts a new
 * generation; an answer from an older one is dropped when it arrives.
 */
class ExplorerService : public QObject {
    Q_OBJECT
public:
    // A network, as the wallet knows it (metadata.json's lez_networks for the presets).
    struct Network {
        QString key;        // testnet, devnet, local, custom; "" unknown
        QString channelId;  // the channel the follower reads; "" none
        QString indexerUrl; // the network's indexer; "" none
        QString chainId;    // the Blockchain node's chain id on this network; "" unchecked
    };

    explicit ExplorerService(LogosModules* modules, QObject* parent = nullptr);
    ~ExplorerService() override;

    // lez_core, the module's data folder the follower's config is kept in, and the channel the
    // default config names on a network without one (testnet's), once the backend's context is
    // ready. Before start().
    void attach(LogosModules* modules, const QString& dataDir, const QString& defaultChannelId);

    // Start the tip poll. Nothing is read until setNetwork names a network.
    void start();
    // The network to read: picks the source, and (re)starts or stops the follower.
    void setNetwork(const Network& network);
    // The backend is going away (the app's window closed): stop polling and stop the follower
    // this app started, without waiting for the answer. lez_core outlives this app's view, and
    // a follower nobody reads would keep syncing in it (lez-explorer-ui#46).
    void shutdown();

    // A private send's proof keeps lez_core busy for minutes and its status call returns nothing
    // meanwhile. While busy (and a short while after, for the calls queued behind the proof), an
    // empty answer keeps what is shown instead of reading as "not running".
    void setLezBusy(bool busy);

    // Settings: both answer with settingsAnswered.
    void applyConfigJson(const QString& json);
    void resetSequencerCache();
    // The block feed: the PROP changes when the answer arrives.
    void refreshBlocks();
    void loadMoreBlocks();
    // A page's data: pageLoaded(key, "value", map) and, for an account, pageLoaded(key, "txs",
    // its newest transactions first).
    void loadPage(const QString& key, const QString& type, const QString& param);
    // Every lookup the query could be, in parallel, answered once: searchAnswered.
    void search(int ticket, const QString& query);

    // Whether the source follows the chain's tip: what a read finds is then what there is.
    bool upToDate() const;
    // An account's (Base58) newest transactions, newest first; none when the source can't be read.
    void readNewestTxs(const QString& accountId, std::function<void(const QVariantList&)> done);

    QVariantList recentBlocks() const { return m_recentBlocks; }
    qlonglong chainHeight() const { return m_chainHeight; }
    QVariantMap syncStatus() const { return m_syncStatus; }
    QString configText() const { return m_configText; }
    QString defaultConfig() const;
    QString indexerUrl() const { return m_source == kSourceIndexer ? m_network.indexerUrl : QString(); }
    int source() const { return m_source; }
    QString networkKey() const { return m_network.key; }
    QString channelId() const { return m_network.channelId; }

signals:
    void stateChanged();
    void pageLoaded(const QString& key, const QString& part, const QVariant& value);
    void searchAnswered(int ticket, const QString& query, const QVariantMap& results);
    // action "save" | "reset_cache"; code and detail as documented in LEZWalletBackend.rep.
    void settingsAnswered(const QString& action, const QString& code, qlonglong detail);

private:
    // ExplorerSource's values, kept here so the header needs no sync_status.h.
    static constexpr int kSourceWaiting = 0;
    static constexpr int kSourceNode = 1;
    static constexpr int kSourceIndexer = 2;
    static constexpr int kSourceUnavailable = 3;

    using JsonDone = std::function<void(bool ok, const QString& coreJson)>;

    void setRecentBlocks(const QVariantList& v);
    void setChainHeight(qlonglong v);
    void setSyncStatus(const QVariantMap& v);
    void setConfigText(const QString& v);

    // The tip poll, one at a time.
    void pollTip();
    void pollIndexer();
    void pollNode();
    void pollFollower(quint64 gen);
    void endPoll(quint64 gen);
    // The tail of a poll: given the tip, grow, rebuild or clear the block feed; then `done`.
    void advanceFeed(quint64 tip, quint64 gen, const std::function<void()>& done);
    void rebuildFeed(quint64 gen, const std::function<void()>& done);
    void publishStatus(const SyncStatus& parsed);
    void insertNode(QVariantMap& status) const;
    void resetPollBaseline();
    void clearBlockFeed();

    // The reads, from whichever source is current; `done(ok, json in lez_core's shape)`.
    void readBlocks(const QString& before, int limit, JsonDone done);
    void readBlockById(const QString& id, JsonDone done);
    void readBlockByHash(const QString& hash, JsonDone done);
    void readTransaction(const QString& hash, JsonDone done);
    void readAccount(const QString& accountId, JsonDone done);
    void readTxsByAccount(const QString& accountId, quint64 offset, quint64 limit, JsonDone done);
    void answerLater(JsonDone done);
    // A read from the follower: `ask` once the node has been checked and the follower may be
    // asked, else `done` gets nothing.
    void askFollower(JsonDone done, std::function<void(JsonDone)> ask);

    // The network indexer: JSON-RPC over HTTP, numbers read exactly (explorer::parseExact).
    void indexerCall(const QString& method, const QJsonArray& params,
                     std::function<void(bool, QJsonValue)> done);

    // The follower (node mode).
    void startFollower(std::function<void(int startError)> done = {});
    void finishStart(quint64 gen, int startError);
    void answerStartWaiters(int startError);
    QString snapshotConfig();
    QString startCopyPath();
    QString followerRecordPath();
    bool recordFollower(const QString& startCopy);
    void stopFollower();
    void resetStorage();
    void initRustLoggerIfAsked();
    // Checks the Blockchain node; `then` runs once it has answered (with any others waiting).
    void probeNode(std::function<void()> then = {});
    void endProbe(int node);
    void publishNode(int node);
    // The follower is started, stopped and asked only while its node is online, each on a node
    // check made just before: while the node catches up, a call that reaches the follower holds
    // lez_core, the wallet's calls included.
    bool followsLocalNode() const;
    bool followerOnLocalNode() const;
    bool needsNodeCheck() const;
    bool followerCallsSafe() const;
    bool mayStart() const;
    bool readsFollower() const;
    // A start asked for (a new source, a save) runs once the node is ready; a stop, once it is safe.
    void startIfWanted();
    void requestStop();
    void checkStopWanted();

    QString configFilePath();
    // A config the backend saved while it ran in ui-host, copied once into the data folder.
    void migrateLegacyConfig();
    bool writeConfigFile(const QString& json);
    QString readConfigFile() const;
    // Bring the saved config to this LEZ version's shape, on the network's channel.
    bool normalizeConfigFile();
    QString nodeUrlFromConfig() const;
    static QString nodeUrlOf(const QString& configJson);

    LogosModules* m_modules = nullptr;
    Network m_network;
    int m_source = kSourceWaiting;
    // Bumped on every change of source: callbacks from an older one are dropped.
    quint64 m_generation = 1;

    QVariantList m_recentBlocks;
    qlonglong m_chainHeight = 0;
    QVariantMap m_syncStatus;
    QString m_configText;
    QString m_configFilePath;
    QString m_dataDir;
    QString m_defaultChannelId;

    // The follower's start.
    bool m_startInFlight = false;
    bool m_startAgain = false;
    bool m_startWanted = false;
    bool m_stopWanted = false;
    std::vector<std::function<void(int)>> m_startWaiters;
    bool m_followerStarted = false;
    int m_lastStartError = 0;
    int m_autoStartRetriesLeft = 0;
    int m_pollsSinceFailedStart = 0;
    bool m_loggerInitialised = false;
    bool m_lezBusy = false;
    qint64 m_lezBusyUntilMs = 0;

    // The Blockchain node behind the follower (ExplorerNode).
    int m_node = 0;
    bool m_probeInFlight = false;
    std::vector<std::function<void()>> m_probeWaiters;
    // What the last check said about the follower: whether it may be asked (followerCallsSafe).
    bool m_nodeChecked = false;
    bool m_followerSafe = false;
    QString m_nodeUrl;
    // The node of the last start sent (this run's, or an earlier run's record).
    QString m_followerNodeUrl;
    bool m_followerNodeKnown = false;
    // The chain id the Blockchain app's node reported, "" when not asked or not answered.
    QString m_nodeChainId;

    // The feed.
    quint64 m_newestLoadedId = 0;
    quint64 m_oldestLoadedId = 0;
    quint64 m_lastPolledTip = 0;
    bool m_polledOnce = false;
    bool m_loadMoreInFlight = false;
    QTimer* m_pollTimer = nullptr;
    // One poll at a time: an indexer that doesn't answer takes the full timeout, and a second
    // poll started meanwhile would fetch and prepend the same blocks again.
    bool m_pollInFlight = false;
    bool m_pollAgain = false;
    qint64 m_pollStartedMs = 0;

    QNetworkAccessManager* m_net = nullptr;
};
