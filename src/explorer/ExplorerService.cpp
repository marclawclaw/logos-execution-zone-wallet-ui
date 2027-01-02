#include "ExplorerService.h"

#include "explorer_data.h"
#include "sync_status.h"

#include <algorithm>
#include <memory>
#include <utility>

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

// Generated umbrella: LogosModules (behind modules()) built from metadata.json#dependencies, the
// Qt-typed wrappers for lez_core.
#include "logos_sdk.h"

using namespace explorer;

namespace {

constexpr int kPollIntervalMs = 2000;
// The core module process can come up well after our onContextReady (tens of seconds), and a
// typed call made before it listens returns a default 0: so the first start is tried again on
// this many polls while lez_core says nothing.
constexpr int kAutoStartRetries = 45;
// Polls between attempts to start again after a failed start, such as one made before the node
// was up.
constexpr int kFailedStartRetryPolls = 5;
// After a proof: the calls queued behind it come back refused for a moment.
constexpr qint64 kLezBusyGraceMs = 30000;
// Above this gap the feed is rebuilt rather than grown.
constexpr quint64 kGapRebuildThreshold = 8;
// Blocks per feed read, and transactions on an account page.
constexpr int kFeedPage = 10;
constexpr quint64 kAccountTxs = 10;
// The newest-transactions probe's bound on reads (2*log2 of 10^19 is about 128).
constexpr int kProbeMaxReads = 140;
constexpr int kIndexerTimeoutMs = 8000;
constexpr int kNodeProbeTimeoutMs = 2000;
// A poll whose answer never came (lez_core went away mid-call) stops holding the slot after this.
constexpr qint64 kPollStuckMs = 60000;

// The explorer only follows a channel, so it never inscribes and its Bedrock funding key is never
// used; setting a home up still takes a valid one (as lez-explorer-ui does).
const char* const kUnusedFundingPublicKey = "0000000000000000000000000000000000000000000000000000000000000000";

// Rust logging is off unless this names a level (off, error, warn, info, debug, trace). It is
// process-wide in lez_core and includes the wallet, whose key types print their secrets with
// Debug: never on by default (review on #72).
const char* const kRustLogEnv = "LEZ_EXPLORER_RUST_LOG";

QString setupArgs(const QString& configPath) {
    return compactJson(QJsonObject{
        {QStringLiteral("config"), configPath},
        {QStringLiteral("funding_public_key"), QString::fromLatin1(kUnusedFundingPublicKey)},
    });
}

} // namespace

ExplorerService::ExplorerService(LogosModules* modules, QObject* parent)
    : QObject(parent), m_modules(modules) {
    publishStatus(SyncStatus{ExplorerState::Waiting});
}

ExplorerService::~ExplorerService() {
    if (m_pollTimer) {
        m_pollTimer->stop();
    }
}

QString ExplorerService::defaultConfig() const {
    return defaultSequencerConfig(m_network.channelId.isEmpty() ? m_defaultChannelId : m_network.channelId);
}

void ExplorerService::attach(LogosModules* modules, const QString& dataDir, const QString& defaultChannelId) {
    m_modules = modules;
    m_dataDir = dataDir;
    m_defaultChannelId = defaultChannelId;
    m_configFilePath.clear();
}

void ExplorerService::start() {
    migrateLegacyConfig();
    // A follower an earlier run of this app started may still run in lez_core (shutdown leaves
    // one whose node is catching up): its config was recorded when its start was sent.
    QFile follower(followerRecordPath());
    if (follower.open(QIODevice::ReadOnly)) {
        m_followerNodeUrl = nodeUrlOf(QString::fromUtf8(follower.readAll()));
        m_followerNodeKnown = true;
    }
    // The saved config, or on first launch the default, so the editor shows what the follower
    // will use.
    QString saved = readConfigFile();
    if (saved.trimmed().isEmpty() && writeConfigFile(defaultConfig())) {
        saved = defaultConfig();
    }
    setConfigText(saved);

    // lez_core pushes no events: poll the tip for live head updates.
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(kPollIntervalMs);
    connect(m_pollTimer, &QTimer::timeout, this, &ExplorerService::pollTip);
    m_pollTimer->start();

    // On quit the host SIGTERMs lez_core, which stops its follower: stop asking it anything.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
        if (m_pollTimer) {
            m_pollTimer->stop();
        }
    });
}

void ExplorerService::setNetwork(const Network& network) {
    const int source = !network.indexerUrl.isEmpty() ? kSourceIndexer
                     : !network.channelId.isEmpty()  ? kSourceNode
                     : network.key.isEmpty()         ? kSourceWaiting
                                                     : kSourceUnavailable;
    const bool sameNetwork = network.key == m_network.key && network.channelId == m_network.channelId
                          && network.indexerUrl == m_network.indexerUrl && network.chainId == m_network.chainId;
    if (sameNetwork && source == m_source) {
        return;
    }
    const int previous = m_source;
    m_network = network;
    m_source = source;
    ++m_generation;
    m_pollInFlight = false; // an answer for the old source is dropped when it arrives
    m_loadMoreInFlight = false;
    m_probeInFlight = false;
    m_node = ExplorerNode::Unchecked;
    m_nodeUrl.clear();
    m_nodeChainId.clear();
    m_lastStartError = 0;
    m_autoStartRetriesLeft = 0;
    m_startWanted = false;
    resetPollBaseline();
    clearBlockFeed();

    if (source == kSourceNode) {
        // Started (again) on the network's channel once the node is online (startIfWanted);
        // restarted from scratch when the channel changed, as the follower's store is per channel.
        m_autoStartRetriesLeft = kAutoStartRetries;
        m_startWanted = true;
        m_stopWanted = false; // the restart stops it first
    } else if (previous == kSourceNode || m_followerStarted) {
        // Nothing reads the follower now: the indexer is the source, or there is none.
        requestStop();
    }

    publishStatus(SyncStatus{source == kSourceWaiting       ? ExplorerState::Waiting
                             : source == kSourceUnavailable ? ExplorerState::Unavailable
                                                            : ExplorerState::Starting});
    emit stateChanged();
    pollTip();
    // The old check's answer is dropped: whatever waited for it waits for a new one.
    if (!m_probeWaiters.empty() && !m_probeInFlight) {
        probeNode();
    }
}

void ExplorerService::shutdown() {
    if (m_pollTimer) {
        m_pollTimer->stop();
    }
    ++m_generation;
    m_startWanted = false;
    m_stopWanted = false;
    if ((m_followerStarted || m_startInFlight) && followerCallsSafe()) {
        // Fire and forget: the reply would come to an object that is going away. The client
        // skips a call with no callback, so it gets one that does nothing.
        m_modules->lez_core.stop_sequencerAsync([](qlonglong) {});
        m_followerStarted = false;
    }
    // Otherwise it is left running: stopped while its node catches up, it would hold lez_core,
    // the wallet included, until the node is online. The next start stops it first. There is no
    // poll left to check the node again, so this goes by the last check (at most a poll old).
}

// ---- State ----------------------------------------------------------------------------------

void ExplorerService::setRecentBlocks(const QVariantList& v) {
    m_recentBlocks = v;
    emit stateChanged();
}
void ExplorerService::setChainHeight(qlonglong v) {
    if (m_chainHeight != v) {
        m_chainHeight = v;
        emit stateChanged();
    }
}
void ExplorerService::setSyncStatus(const QVariantMap& v) {
    if (m_syncStatus != v) {
        m_syncStatus = v;
        emit stateChanged();
    }
}
void ExplorerService::setConfigText(const QString& v) {
    if (m_configText != v) {
        m_configText = v;
        emit stateChanged();
    }
}

void ExplorerService::publishStatus(const SyncStatus& parsed) {
    SyncStatus shown = parsed;
    if (m_source == kSourceNode) {
        // A stopped follower doesn't say why: the reason the last start gave is kept.
        if (shown.state == ExplorerState::Stopped && m_lastStartError != 0) {
            shown.state = ExplorerState::StartFailed;
            shown.startError = m_lastStartError;
        }
        // While the first start waits for the node or is tried against a booting lez_core,
        // silence is expected.
        if (shown.state == ExplorerState::Stopped
            && (m_autoStartRetriesLeft > 0 || m_startInFlight || m_startWanted)) {
            shown.state = ExplorerState::Starting;
        }
    }
    QVariantMap status;
    status.insert(QStringLiteral("state"), shown.state);
    status.insert(QStringLiteral("blockId"), static_cast<qulonglong>(shown.blockId));
    status.insert(QStringLiteral("replayedSlot"), static_cast<qulonglong>(shown.replayedSlot));
    status.insert(QStringLiteral("targetSlot"), static_cast<qulonglong>(shown.targetSlot));
    status.insert(QStringLiteral("startError"), shown.startError);
    insertNode(status);
    setSyncStatus(status);
}

void ExplorerService::publishNode(int node) {
    m_node = node;
    QVariantMap status = m_syncStatus;
    insertNode(status);
    setSyncStatus(status);
}

// The node check as the view gets it: only for a follower that reads the Blockchain app's node.
void ExplorerService::insertNode(QVariantMap& status) const {
    const int node = m_source == kSourceNode && needsNodeCheck() ? m_node : int(ExplorerNode::Unchecked);
    status.insert(QStringLiteral("node"), node);
    status.insert(QStringLiteral("nodeUrl"), m_source == kSourceNode ? m_nodeUrl : QString());
    status.insert(QStringLiteral("nodeChainId"), node != ExplorerNode::Unchecked ? m_nodeChainId : QString());
}

void ExplorerService::setLezBusy(bool busy) {
    m_lezBusy = busy;
    if (!busy) {
        m_lezBusyUntilMs = QDateTime::currentMSecsSinceEpoch() + kLezBusyGraceMs;
    }
}

// ---- Settings -------------------------------------------------------------------------------

void ExplorerService::applyConfigJson(const QString& json) {
    const QString trimmed = json.trimmed();
    if (trimmed.isEmpty()) {
        emit settingsAnswered(QStringLiteral("save"), QStringLiteral("empty"), 0);
        return;
    }
    // Invalid JSON is refused up front, so the follower never starts from garbage.
    QJsonParseError parseError;
    QJsonDocument::fromJson(trimmed.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        emit settingsAnswered(QStringLiteral("save"), QStringLiteral("bad_json"), parseError.offset);
        return;
    }
    if (!writeConfigFile(json)) {
        emit settingsAnswered(QStringLiteral("save"), QStringLiteral("write_failed"), 0);
        return;
    }
    setConfigText(json);

    // Only the follower reads this config. With the network's indexer as the source (or no
    // source), it is saved for when the wallet moves to a network that uses the follower, and
    // nothing is started.
    if (m_source != kSourceNode) {
        emit settingsAnswered(QStringLiteral("save"), QStringLiteral("saved"), 0);
        return;
    }
    // The edit may point the follower at another node: its store and tip start over.
    resetPollBaseline();
    clearBlockFeed();
    // The restart is a stop, then a start on the saved node: like any start, it waits for the
    // node, checked now.
    auto restart = [this]() {
        if (m_source != kSourceNode) {
            emit settingsAnswered(QStringLiteral("save"), QStringLiteral("saved"), 0);
            return;
        }
        if (!mayStart()) {
            m_startWanted = true;
            emit settingsAnswered(QStringLiteral("save"), QStringLiteral("waits_for_node"), 0);
            return;
        }
        startFollower([this](int startError) {
            emit settingsAnswered(QStringLiteral("save"),
                                  startError == 0                                ? QStringLiteral("started")
                                  : startError == ExplorerStartError::WaitsForNode ? QStringLiteral("waits_for_node")
                                                                                   : QStringLiteral("start_failed"),
                                  startError);
        });
    };
    if (needsNodeCheck()) {
        probeNode(restart);
    } else {
        restart();
    }
}

void ExplorerService::resetSequencerCache() {
    // reset_storage reads the channel from the saved config: without one there is nothing to
    // reset against.
    if (readConfigFile().trimmed().isEmpty()) {
        emit settingsAnswered(QStringLiteral("reset_cache"), QStringLiteral("no_config"), 0);
        return;
    }
    // reset_storage stops the follower, so like any stop it waits for the node, checked now.
    if (needsNodeCheck()) {
        probeNode([this]() { resetStorage(); });
    } else {
        resetStorage();
    }
}

void ExplorerService::resetStorage() {
    if (!followerCallsSafe()) {
        emit settingsAnswered(QStringLiteral("reset_cache"), QStringLiteral("waits_for_node"), 0);
        return;
    }
    // reset_storage stops the follower and deletes its store. In node mode it is started again
    // from the saved config and re-reads the chain from scratch: the way out of a store left
    // stale by a chain reset. Otherwise the follower isn't used here and stays stopped.
    const QPointer<ExplorerService> self(this);
    const quint64 gen = m_generation;
    m_modules->lez_core.reset_storageAsync(configFilePath(), false, [self, gen](qlonglong code) {
        if (!self) {
            return;
        }
        if (code != 0) {
            emit self->settingsAnswered(QStringLiteral("reset_cache"), QStringLiteral("reset_failed"), code);
            return;
        }
        self->m_followerStarted = false;
        if (self->m_source != kSourceNode || gen != self->m_generation) {
            emit self->settingsAnswered(QStringLiteral("reset_cache"), QStringLiteral("deleted"), 0);
            return;
        }
        self->resetPollBaseline();
        self->clearBlockFeed();
        if (!self->mayStart()) {
            self->m_startWanted = true; // started once the node is online, like any start
            emit self->settingsAnswered(QStringLiteral("reset_cache"), QStringLiteral("deleted"), 0);
            return;
        }
        self->startFollower([self](int startError) {
            if (self) {
                emit self->settingsAnswered(QStringLiteral("reset_cache"),
                                            startError == 0 ? QStringLiteral("restarted")
                                            : startError == ExplorerStartError::WaitsForNode ? QStringLiteral("deleted")
                                                                                             : QStringLiteral("start_failed"),
                                            startError);
            }
        });
    });
}

// ---- The follower ---------------------------------------------------------------------------

void ExplorerService::initRustLoggerIfAsked() {
    if (m_loggerInitialised) {
        return;
    }
    m_loggerInitialised = true;
    const QString level = qEnvironmentVariable(kRustLogEnv).trimmed();
    if (!level.isEmpty()) {
        qInfo() << "ExplorerService: Rust logging on at" << level << "(" << kRustLogEnv << ")";
        m_modules->lez_core.init_loggerAsync(level, []() {});
    }
}

// Start (or restart) the follower from the saved config, on the network's channel. One start at
// a time: a start asked for meanwhile runs when this one ends, and every caller's `done` gets the
// outcome of the last (0, or a startError).
void ExplorerService::startFollower(std::function<void(int)> done) {
    m_startWanted = false;
    if (done) {
        m_startWaiters.push_back(std::move(done));
    }
    if (m_startInFlight) {
        m_startAgain = true;
        return;
    }
    m_startInFlight = true;
    m_startAgain = false;
    const quint64 gen = m_generation;
    const QPointer<ExplorerService> self(this);

    normalizeConfigFile();
    // The config this start was allowed for, as lez_core gets it: a copy, as lez_core reads the
    // file later, on its own thread, and a save meanwhile could name a node not checked for it.
    const QString config = snapshotConfig();
    if (config.isEmpty()) {
        finishStart(gen, ExplorerStartError::HomeSetupFailed);
        return;
    }
    initRustLoggerIfAsked();

    // stop_sequencer, then start_sequencer with the config: a restart that picks up Settings
    // edits. The rpc server gets a port the kernel picks: the Explorer reads through lez_core,
    // and the default 127.0.0.1:3040 is where a local LEZ sequencer (the wallet's "Local"
    // network) listens.
    auto run = [self, gen, config]() {
        self->m_modules->lez_core.stop_sequencerAsyncResult([self, gen, config](logos::AsyncResult<qlonglong> stopped) {
            if (!self) {
                return;
            }
            // Answered, whatever its code (an error when nothing ran), lez_core has let go of the
            // follower it ran. Not answered, that follower may still run: no start, and the
            // record of it stays.
            if (!stopped.ok()) {
                self->finishStart(gen, ExplorerStartError::NotReady);
                return;
            }
            if (!self->recordFollower(config)) {
                self->finishStart(gen, ExplorerStartError::HomeSetupFailed);
                return;
            }
            const QString overrides = compactJson(QJsonObject{
                {QStringLiteral("config"), config},
                {QStringLiteral("rpc_listen_address"), QStringLiteral("127.0.0.1:0")},
            });
            self->m_modules->lez_core.start_sequencerAsync(QString(), overrides, [self, gen, config](qlonglong code) {
                if (!self) {
                    return;
                }
                if (code != 4) {
                    self->finishStart(gen, static_cast<int>(code));
                    return;
                }
                // 4 covers a refused config and an unreachable node alike. lez_core has no config
                // check, so set up a throwaway home from it: that parses it and starts nothing.
                auto scratch = std::make_shared<QTemporaryDir>();
                if (!scratch->isValid()) {
                    self->finishStart(gen, 4);
                    return;
                }
                self->m_modules->lez_core.setup_sequencerAsync(
                    scratch->filePath(QStringLiteral("home")), setupArgs(config),
                    [self, gen, scratch](QString result) {
                        if (self) {
                            self->finishStart(gen, result.isEmpty() ? int(ExplorerStartError::ConfigRefused) : 4);
                        }
                    });
            });
        });
    };

    // lez_core 0.8 runs the follower out of its own home (an empty home means its
    // sequencer_dir(), where reset_storage looks too). The home is set up once: it holds the
    // channel signing key start_sequencer asks for.
    auto setUpThenRun = [self, gen, config, run]() {
        self->m_modules->lez_core.is_sequencer_set_upAsync(QString(), [self, gen, config, run](bool setUp) {
            if (!self) {
                return;
            }
            if (setUp) {
                run();
                return;
            }
            self->m_modules->lez_core.setup_sequencerAsync(QString(), setupArgs(config), [self, gen, run](QString result) {
                if (!self) {
                    return;
                }
                if (result.isEmpty()) {
                    self->finishStart(gen, ExplorerStartError::HomeSetupFailed);
                } else {
                    run();
                }
            });
        });
    };
    // A call made before lez_core listens comes back as a default (false, "", 0), which would
    // read as a failed setup: version() is "" then, so it is asked first.
    m_modules->lez_core.versionAsync([self, gen, setUpThenRun](QString version) {
        if (!self) {
            return;
        }
        if (version.isEmpty()) {
            self->finishStart(gen, ExplorerStartError::NotReady);
        } else {
            setUpThenRun();
        }
    });
}

void ExplorerService::finishStart(quint64 gen, int startError) {
    m_startInFlight = false;
    if (startError == 0) {
        m_followerStarted = true;
    }
    if (m_source != kSourceNode) {
        // The network moved on while this start ran: nothing reads the follower now.
        if (startError == 0) {
            requestStop();
        }
    } else if (gen == m_generation && startError != ExplorerStartError::NotReady) {
        // Not ready isn't a failure: the launch retries go on.
        m_lastStartError = startError;
        if (startError != 0) {
            m_autoStartRetriesLeft = 0;
        }
    }
    if (m_startAgain && m_source == kSourceNode) {
        // Asked for while this one ran, perhaps on another config: allowed again on a new check,
        // like any start.
        m_startAgain = false;
        auto again = [this, startError]() {
            if (m_startInFlight) {
                return; // started meanwhile: its end answers the callers
            }
            if (m_source != kSourceNode) {
                answerStartWaiters(startError);
            } else if (mayStart()) {
                startFollower();
            } else {
                m_startWanted = true;
                answerStartWaiters(ExplorerStartError::WaitsForNode);
            }
        };
        if (needsNodeCheck()) {
            probeNode(again);
        } else {
            again();
        }
        return;
    }
    m_startAgain = false;
    answerStartWaiters(startError);
}

void ExplorerService::answerStartWaiters(int startError) {
    auto waiters = std::move(m_startWaiters);
    m_startWaiters.clear();
    for (const auto& waiter : waiters) {
        waiter(startError);
    }
}

// sequencer_config.start.json beside the saved config. The last start's copy is replaced: that
// start has returned, and lez_core read its copy as it began.
QString ExplorerService::startCopyPath() {
    return QFileInfo(configFilePath()).dir().filePath(QStringLiteral("sequencer_config.start.json"));
}

// sequencer_config.follower.json: what the follower that may run was started on, kept for a
// reopen too. Replaced only once the follower before it is stopped, as its start is sent.
QString ExplorerService::followerRecordPath() {
    return QFileInfo(configFilePath()).dir().filePath(QStringLiteral("sequencer_config.follower.json"));
}

bool ExplorerService::recordFollower(const QString& startCopy) {
    const QString record = followerRecordPath();
    QFile::remove(record);
    QFile copy(startCopy);
    if (!copy.open(QIODevice::ReadOnly) || !QFile::copy(startCopy, record)) {
        qWarning() << "ExplorerService: can't record the follower's config in" << record;
        return false;
    }
    m_followerNodeUrl = nodeUrlOf(QString::fromUtf8(copy.readAll()));
    m_followerNodeKnown = true;
    return true;
}

QString ExplorerService::snapshotConfig() {
    const QString live = configFilePath();
    const QString copy = startCopyPath();
    QFile::remove(copy);
    if (!QFile::copy(live, copy)) {
        qWarning() << "ExplorerService: can't copy the follower's config to" << copy;
        return QString();
    }
    return copy;
}

namespace {
bool isLocalUrl(const QString& url) {
    const QString host = QUrl(url).host();
    return host.isEmpty() || host == QLatin1String("localhost") || host == QLatin1String("127.0.0.1")
        || host == QLatin1String("::1");
}
} // namespace

// The node check is the Blockchain app's node, on this computer: it says nothing about a node
// elsewhere set in Settings, which is taken as it comes. Asked of the saved config (what the next
// start reads) and of the follower: what the last start sent was started on (stopped since or
// not: it may still run), else the saved config.
bool ExplorerService::followsLocalNode() const {
    return isLocalUrl(nodeUrlFromConfig());
}

bool ExplorerService::followerOnLocalNode() const {
    return isLocalUrl(m_followerNodeKnown ? m_followerNodeUrl : nodeUrlFromConfig());
}

bool ExplorerService::needsNodeCheck() const {
    return followsLocalNode() || followerOnLocalNode();
}

// Whether lez_core may be asked anything that reaches the follower: its status, a read, a stop.
// Not while its node catches up: the follower waits for the node inside lez_core, and lez_core
// runs one call at a time, so the wallet's calls would wait too (logos-execution-zone-module#96).
// Known once the node has been checked.
bool ExplorerService::followerCallsSafe() const {
    return !followerOnLocalNode() || (m_nodeChecked && m_followerSafe);
}

// A start (a stop, then a start on the saved node) also needs that node online, on this network.
bool ExplorerService::mayStart() const {
    return followerCallsSafe() && (!followsLocalNode() || (m_nodeChecked && m_node == ExplorerNode::Answering));
}

// A start waited for or under way means the follower that may run is the one being replaced.
bool ExplorerService::readsFollower() const {
    return m_source == kSourceNode && !m_startWanted && !m_startInFlight && followerCallsSafe();
}

void ExplorerService::startIfWanted() {
    if (m_startWanted && m_source == kSourceNode && mayStart()) {
        startFollower();
    }
}

// A stop once a check of the node says it is safe: that one, or a later poll's (pollTip).
void ExplorerService::requestStop() {
    if (!needsNodeCheck()) {
        stopFollower();
        return;
    }
    m_stopWanted = true;
    checkStopWanted();
}

void ExplorerService::checkStopWanted() {
    probeNode([this]() {
        if (m_stopWanted && m_source != kSourceNode && followerCallsSafe()) {
            stopFollower();
        }
    });
}

void ExplorerService::stopFollower() {
    m_followerStarted = false;
    m_stopWanted = false;
    // The client skips a call with no callback: this one has one that does nothing.
    m_modules->lez_core.stop_sequencerAsync([](qlonglong) {});
}

// ---- The tip poll ---------------------------------------------------------------------------

void ExplorerService::pollTip() {
    if (m_stopWanted && m_source != kSourceNode && !m_probeInFlight) {
        checkStopWanted();
    }
    if (m_pollInFlight && QDateTime::currentMSecsSinceEpoch() - m_pollStartedMs < kPollStuckMs) {
        return; // the previous poll is still waiting for its answer
    }
    m_pollStartedMs = QDateTime::currentMSecsSinceEpoch();
    if (m_source == kSourceIndexer) {
        pollIndexer();
    } else if (m_source == kSourceNode) {
        pollNode();
    }
    // Waiting / Unavailable: nothing to read; setNetwork published the state.
}

void ExplorerService::endPoll(quint64 gen) {
    if (gen != m_generation) {
        return; // setNetwork freed the slot already, and a newer poll may hold it
    }
    m_pollInFlight = false;
    if (m_pollAgain) {
        m_pollAgain = false;
        pollTip();
    }
}

// The indexer's tip and status, asked together and published once both have answered: one
// status per poll, so the chip never flips between the two (review on #72).
void ExplorerService::pollIndexer() {
    m_pollInFlight = true;
    const quint64 gen = m_generation;
    struct Answers {
        int pending = 2;
        bool tipOk = false;
        quint64 tip = 0;
        bool statusOk = false;
        QJsonObject status;
    };
    auto answers = std::make_shared<Answers>();
    auto finish = [this, gen, answers]() {
        if (gen != m_generation || --answers->pending > 0) {
            return;
        }
        if (!answers->tipOk) {
            // No answer: say so, and keep the feed and height shown until it answers again.
            publishStatus(SyncStatus{ExplorerState::Unreachable});
            endPoll(gen);
            return;
        }
        SyncStatus status = parseIndexerStatus(answers->statusOk, answers->status);
        if (!answers->statusOk) {
            status.state = ExplorerState::Error;
        }
        if (status.blockId == 0) {
            status.blockId = answers->tip;
        }
        publishStatus(status);
        advanceFeed(answers->tip, gen, [this, gen]() { endPoll(gen); });
    };
    indexerCall(QStringLiteral("getLastFinalizedBlockId"), QJsonArray{}, [answers, finish](bool ok, const QJsonValue& v) {
        answers->tipOk = ok && !v.isNull();
        answers->tip = jsonU64(v);
        finish();
    });
    indexerCall(QStringLiteral("getStatus"), QJsonArray{}, [answers, finish](bool ok, const QJsonValue& v) {
        answers->statusOk = ok && v.isObject();
        answers->status = v.toObject();
        if (answers->statusOk) {
            const QString err = jsonStr(answers->status.value(QStringLiteral("last_error")));
            const QString stall = jsonStr(answers->status.value(QStringLiteral("stall_reason")));
            if (!err.isEmpty() || !stall.isEmpty()) {
                qInfo() << "ExplorerService: indexer reports" << err << stall;
            }
        }
        finish();
    });
}

void ExplorerService::pollNode() {
    m_pollInFlight = true;
    const quint64 gen = m_generation;
    if (!needsNodeCheck()) {
        m_nodeChecked = false; // a check made now and then goes stale
        pollFollower(gen);
        return;
    }
    // The node first, then the follower on what the node says now: asked alongside, the status
    // would be read on the last poll's answer, after the node may have fallen behind.
    probeNode([this, gen]() {
        if (gen == m_generation) {
            pollFollower(gen);
        }
    });
}

void ExplorerService::pollFollower(quint64 gen) {
    if (!followerCallsSafe()) {
        endPoll(gen);
        return;
    }
    startIfWanted();
    if (m_startWanted || m_startInFlight) {
        // The start waits for the node, or runs: the follower that may run is the one it replaces.
        publishStatus(SyncStatus{ExplorerState::Starting});
        endPoll(gen);
        return;
    }
    const QPointer<ExplorerService> self(this);
    // lez_core 0.8's getStatus says whether the follower runs (Starting, Bootstrapping, Online)
    // even before it has a finalized block. State queries fail until it is online, so only then
    // is the tip asked for.
    m_modules->lez_core.getStatusAsync([self, gen](QString json) {
        if (!self || gen != self->m_generation) {
            return;
        }
        if (self->m_startWanted || self->m_startInFlight) {
            self->endPoll(gen); // asked of the follower a start since began replacing
            return;
        }
        const bool lezBusy = self->m_lezBusy || QDateTime::currentMSecsSinceEpoch() < self->m_lezBusyUntilMs;
        // lez_core is proving: no answer is not "stopped". Keep what is shown.
        if (json.isEmpty() && lezBusy) {
            self->endPoll(gen);
            return;
        }
        const SyncStatus status = parseSyncStatus(json);
        if (status.state == ExplorerState::StartFailed) {
            // A start that failed after start_sequencer returned is reported only here.
            self->m_lastStartError = status.startError;
        }

        // The launch start: an empty status means no follower runs, either because lez_core
        // was still booting when it was asked (the call returns a default then) or because the
        // start failed. Tried on every poll while lez_core says nothing; then, after a failed
        // start, every few polls, so a node that comes up later is picked up. Only while the
        // node is online: a start that comes up against a node still catching up holds lez_core.
        const bool mayStart = self->mayStart();
        if (self->m_autoStartRetriesLeft > 0) {
            if (!json.isEmpty()) {
                self->m_autoStartRetriesLeft = 0;
            } else if (mayStart && !self->m_startWanted && !self->m_startInFlight
                       && --self->m_autoStartRetriesLeft > 0) {
                self->startFollower();
            }
        } else if ((status.state == ExplorerState::Stopped || status.state == ExplorerState::StartFailed)
                   && self->m_lastStartError != 0) {
            if (mayStart && ++self->m_pollsSinceFailedStart >= kFailedStartRetryPolls && !self->m_startInFlight) {
                self->m_pollsSinceFailedStart = 0;
                self->startFollower();
            }
        } else {
            self->m_pollsSinceFailedStart = 0;
        }

        self->publishStatus(status);
        if (status.state != ExplorerState::UpToDate) {
            self->advanceFeed(0, gen, [self, gen]() { if (self) self->endPoll(gen); });
            return;
        }
        if (!self->followerCallsSafe()) {
            self->endPoll(gen);
            return;
        }
        self->m_modules->lez_core.getLastFinalizedBlockIdAsync([self, gen](QString tipText) {
            if (!self || gen != self->m_generation) {
                return;
            }
            self->advanceFeed(tipText.trimmed().toULongLong(), gen, [self, gen]() { if (self) self->endPoll(gen); });
        });
    });
}

void ExplorerService::advanceFeed(quint64 tip, quint64 gen, const std::function<void()>& done) {
    // The tip is published on every poll, 0 included: the follower's store is per channel, so
    // after a switch the previous channel's height would claim a block it no longer has.
    setChainHeight(static_cast<qlonglong>(tip));

    if (tip == 0) {
        // No finalized block yet (starting, catching up from genesis, or stopped). Drop any feed
        // left from before, so the list agrees with the height, and start over at the next block.
        if (m_polledOnce || !m_recentBlocks.isEmpty()) {
            m_lastPolledTip = 0;
            m_polledOnce = false;
            clearBlockFeed();
        }
        done();
        return;
    }
    // First poll with a tip, a tip that went back (the store was wiped or the chain reset), or a
    // gap too big to fill block by block: rebuild the feed.
    if (!m_polledOnce || tip < m_lastPolledTip || tip - m_lastPolledTip > kGapRebuildThreshold) {
        m_polledOnce = true;
        m_lastPolledTip = tip;
        rebuildFeed(gen, done);
        return;
    }
    if (tip == m_lastPolledTip) {
        done();
        return;
    }
    // Contiguous growth: the new heads in one read (getBlocks answers newest first, ids < before).
    const quint64 from = m_lastPolledTip;
    readBlocks(QString::number(tip + 1), static_cast<int>(tip - from), [this, gen, tip, done](bool ok, const QString& json) {
        if (gen != m_generation) {
            return;
        }
        if (ok) {
            QVariantList fresh;
            for (const QVariant& entry : blockArrayJsonToList(json)) {
                // Never the same block twice: one already in the feed stays where it is.
                const quint64 id = entry.toMap().value(QStringLiteral("blockId")).toULongLong();
                if (id > m_newestLoadedId) {
                    fresh.append(entry);
                }
            }
            if (!fresh.isEmpty()) {
                m_newestLoadedId = fresh.first().toMap().value(QStringLiteral("blockId")).toULongLong();
                if (m_oldestLoadedId == 0) {
                    m_oldestLoadedId = fresh.last().toMap().value(QStringLiteral("blockId")).toULongLong();
                }
                setRecentBlocks(fresh + m_recentBlocks);
            }
            m_lastPolledTip = tip; // a failed read is tried again at the next poll
        }
        done();
    });
}

void ExplorerService::rebuildFeed(quint64 gen, const std::function<void()>& done) {
    readBlocks(QString(), kFeedPage, [this, gen, done](bool ok, const QString& json) {
        if (gen != m_generation) {
            return;
        }
        if (!ok) {
            m_polledOnce = false; // tried again at the next poll
            done();
            return;
        }
        const QVariantList blocks = blockArrayJsonToList(json);
        m_newestLoadedId = 0;
        m_oldestLoadedId = 0;
        for (const QVariant& entry : blocks) {
            const quint64 id = entry.toMap().value(QStringLiteral("blockId")).toULongLong();
            m_newestLoadedId = std::max(m_newestLoadedId, id);
            if (m_oldestLoadedId == 0 || id < m_oldestLoadedId) {
                m_oldestLoadedId = id;
            }
        }
        setRecentBlocks(blocks);
        done();
    });
}

void ExplorerService::refreshBlocks() {
    // The next poll rebuilds the feed; now, unless one is in flight (then right after it).
    m_polledOnce = false;
    if (m_pollInFlight) {
        m_pollAgain = true;
    } else {
        pollTip();
    }
}

void ExplorerService::loadMoreBlocks() {
    if (m_loadMoreInFlight || m_oldestLoadedId <= 1) {
        return; // one at a time; nothing older than genesis
    }
    m_loadMoreInFlight = true;
    const quint64 gen = m_generation;
    const quint64 oldest = m_oldestLoadedId;
    readBlocks(QString::number(oldest), kFeedPage, [this, gen, oldest](bool ok, const QString& json) {
        if (gen != m_generation) {
            return;
        }
        m_loadMoreInFlight = false;
        // The feed was rebuilt meanwhile: these don't continue it.
        if (!ok || oldest != m_oldestLoadedId) {
            return;
        }
        QVariantList older;
        for (const QVariant& entry : blockArrayJsonToList(json)) {
            const quint64 id = entry.toMap().value(QStringLiteral("blockId")).toULongLong();
            if (id != 0 && id < m_oldestLoadedId) {
                older.append(entry);
                m_oldestLoadedId = id;
            }
        }
        if (!older.isEmpty()) {
            setRecentBlocks(m_recentBlocks + older);
        }
    });
}

void ExplorerService::resetPollBaseline() {
    m_lastPolledTip = 0;
    m_polledOnce = false;
    // The height is published, so it goes too: else the previous chain's tip stays shown until a
    // poll on the new one overwrites it.
    setChainHeight(0);
}

void ExplorerService::clearBlockFeed() {
    m_newestLoadedId = 0;
    m_oldestLoadedId = 0;
    if (!m_recentBlocks.isEmpty()) {
        setRecentBlocks({});
    }
}

// ---- Pages and search -----------------------------------------------------------------------

void ExplorerService::loadPage(const QString& key, const QString& type, const QString& param) {
    const quint64 gen = m_generation;
    // An answer from a source that has since changed is dropped: the view asks again for the
    // page shown when the source changes.
    const auto answer = [this, gen, key](const QString& part, const QVariant& value) {
        if (gen == m_generation) {
            emit pageLoaded(key, part, value);
        }
    };
    if (type == QLatin1String("block")) {
        readBlockById(param, [answer](bool, const QString& json) { answer(QStringLiteral("value"), blockJsonToMap(json)); });
    } else if (type == QLatin1String("tx")) {
        readTransaction(param, [answer](bool, const QString& json) { answer(QStringLiteral("value"), txJsonToMap(json)); });
    } else if (type == QLatin1String("account")) {
        readAccount(param, [answer, param](bool, const QString& json) {
            answer(QStringLiteral("value"), accountJsonToMap(param, json));
        });
        readNewestTxs(param, [answer](const QVariantList& txs) { answer(QStringLiteral("txs"), txs); });
    } else {
        answerLater([answer](bool, const QString&) { answer(QStringLiteral("value"), QVariantMap()); });
    }
}

void ExplorerService::search(int ticket, const QString& query) {
    // Every lookup the query could be, all at once; one answer when the last returns.
    struct Results {
        int pending = 0;
        QVariantMap blockByHash;
        QVariantMap blockById;
        QVariantMap tx;
        QVariantMap account;
    };
    auto results = std::make_shared<Results>();
    const QPointer<ExplorerService> self(this);
    auto finish = [self, results, ticket, query]() {
        if (!self || --results->pending > 0) {
            return;
        }
        QVariantList blocks;
        if (!results->blockByHash.isEmpty()) {
            blocks.append(results->blockByHash);
        }
        if (!results->blockById.isEmpty()
            && results->blockById.value(QStringLiteral("blockId")) != results->blockByHash.value(QStringLiteral("blockId"))) {
            blocks.append(results->blockById);
        }
        QVariantMap out;
        out.insert(QStringLiteral("blocks"), blocks);
        out.insert(QStringLiteral("transactions"), results->tx.isEmpty() ? QVariantList() : QVariantList{results->tx});
        // The account map always names the id asked for: only more than that means it was found.
        out.insert(QStringLiteral("accounts"),
                   results->account.size() > 1 ? QVariantList{results->account} : QVariantList());
        emit self->searchAnswered(ticket, query, out);
    };

    const QString trimmed = query.trimmed();
    static const QRegularExpression hashRegex(QStringLiteral("^[0-9a-fA-F]{64}$"));
    const bool isHash = hashRegex.match(trimmed).hasMatch();
    const QString accountId = accountIdOrEmpty(trimmed);
    bool isNumber = false;
    const quint64 blockId = trimmed.toULongLong(&isNumber);
    results->pending = 1 + (isHash ? 2 : 0) + (accountId.isEmpty() ? 0 : 1) + (isNumber ? 1 : 0);

    if (isHash) {
        readBlockByHash(trimmed, [results, finish](bool, const QString& json) {
            results->blockByHash = blockJsonToMap(json);
            finish();
        });
        readTransaction(trimmed, [results, finish](bool, const QString& json) {
            results->tx = txJsonToMap(json);
            finish();
        });
    }
    // Account ids are Base58 only: a hex string is a block or transaction hash.
    if (!accountId.isEmpty()) {
        readAccount(accountId, [results, finish, accountId](bool, const QString& json) {
            results->account = accountJsonToMap(accountId, json);
            finish();
        });
    }
    if (isNumber) {
        readBlockById(QString::number(blockId), [results, finish](bool, const QString& json) {
            results->blockById = blockJsonToMap(json);
            finish();
        });
    }
    // The extra count taken above: the answer never goes before every read has been asked.
    answerLater([finish](bool, const QString&) { finish(); });
}

bool ExplorerService::upToDate() const {
    return m_syncStatus.value(QStringLiteral("state")).toInt() == ExplorerState::UpToDate;
}

// See explorer::NewestTxsProbe.
void ExplorerService::readNewestTxs(const QString& accountId, std::function<void(const QVariantList&)> done) {
    auto probe = std::make_shared<NewestTxsProbe>(kAccountTxs);
    auto reads = std::make_shared<int>(0);
    auto lastPage = std::make_shared<QPair<quint64, QVariantList>>(0, QVariantList());
    auto step = std::make_shared<std::function<void()>>();
    const QPointer<ExplorerService> self(this);
    const auto finishWith = [done](QVariantList txs) {
        std::reverse(txs.begin(), txs.end());
        done(txs);
    };
    *step = [self, accountId, probe, reads, lastPage, step, finishWith]() {
        if (!self) {
            return;
        }
        if (probe->done()) {
            const quint64 offset = probe->finalOffset();
            const quint64 want = std::min(probe->count(), probe->limit());
            if (lastPage->first == offset && static_cast<quint64>(lastPage->second.size()) == want) {
                finishWith(lastPage->second);
                *step = nullptr; // break the cycle
                return;
            }
            self->readTxsByAccount(accountId, offset, probe->limit(), [finishWith, step](bool, const QString& json) {
                finishWith(txArrayJsonToList(json));
                *step = nullptr;
            });
            return;
        }
        if (++*reads > kProbeMaxReads) {
            finishWith(lastPage->second);
            *step = nullptr;
            return;
        }
        const quint64 offset = probe->nextOffset();
        self->readTxsByAccount(accountId, offset, probe->limit(), [probe, lastPage, step, offset](bool, const QString& json) {
            const QVariantList txs = txArrayJsonToList(json);
            *lastPage = qMakePair(offset, txs);
            probe->answered(offset, static_cast<quint64>(txs.size()));
            if (*step) {
                (*step)();
            }
        });
    };
    (*step)();
}

// ---- The reads, from the current source ------------------------------------------------------

void ExplorerService::answerLater(JsonDone done) {
    QTimer::singleShot(0, this, [done = std::move(done)]() { done(false, QString()); });
}

namespace {
// lez_core answers "" when it couldn't read (not started, not found, a call that failed).
std::function<void(QString)> coreDone(const QPointer<ExplorerService>& self, std::function<void(bool, const QString&)> done) {
    return [self, done = std::move(done)](QString json) {
        if (self) {
            done(!json.trimmed().isEmpty(), json);
        }
    };
}
} // namespace

void ExplorerService::askFollower(JsonDone done, std::function<void(JsonDone)> ask) {
    auto go = [this, done = std::move(done), ask = std::move(ask)]() {
        if (readsFollower()) {
            ask(done);
        } else {
            answerLater(done);
        }
    };
    if (needsNodeCheck()) {
        probeNode(std::move(go));
    } else {
        go();
    }
}

void ExplorerService::readBlocks(const QString& before, int limit, JsonDone done) {
    if (m_source == kSourceNode) {
        askFollower(std::move(done), [this, before, limit](JsonDone done) {
            m_modules->lez_core.getBlocksAsync(before, QString::number(limit), coreDone(this, std::move(done)));
        });
    } else if (m_source == kSourceIndexer) {
        QJsonArray params{before.isEmpty() ? QJsonValue() : QJsonValue(before.toLongLong()), limit};
        indexerCall(QStringLiteral("getBlocks"), params, [done = std::move(done)](bool ok, const QJsonValue& v) {
            QJsonArray out;
            for (const auto& b : v.toArray()) {
                out.append(indexerBlockToCore(b.toObject()));
            }
            done(ok && v.isArray(), compactJson(out));
        });
    } else {
        answerLater(std::move(done));
    }
}

void ExplorerService::readBlockById(const QString& id, JsonDone done) {
    if (m_source == kSourceNode) {
        askFollower(std::move(done), [this, id](JsonDone done) {
            m_modules->lez_core.getBlockByIdAsync(id, coreDone(this, std::move(done)));
        });
    } else if (m_source == kSourceIndexer) {
        indexerCall(QStringLiteral("getBlockById"), QJsonArray{id.toLongLong()}, [done = std::move(done)](bool ok, const QJsonValue& v) {
            done(ok && v.isObject(), compactJson(indexerBlockToCore(v.toObject())));
        });
    } else {
        answerLater(std::move(done));
    }
}

void ExplorerService::readBlockByHash(const QString& hash, JsonDone done) {
    if (m_source == kSourceNode) {
        askFollower(std::move(done), [this, hash](JsonDone done) {
            m_modules->lez_core.getBlockByHashAsync(hash, coreDone(this, std::move(done)));
        });
    } else if (m_source == kSourceIndexer) {
        indexerCall(QStringLiteral("getBlockByHash"), QJsonArray{hash}, [done = std::move(done)](bool ok, const QJsonValue& v) {
            done(ok && v.isObject(), compactJson(indexerBlockToCore(v.toObject())));
        });
    } else {
        answerLater(std::move(done));
    }
}

void ExplorerService::readTransaction(const QString& hash, JsonDone done) {
    if (m_source == kSourceNode) {
        askFollower(std::move(done), [this, hash](JsonDone done) {
            m_modules->lez_core.getTransactionAsync(hash, coreDone(this, std::move(done)));
        });
    } else if (m_source == kSourceIndexer) {
        indexerCall(QStringLiteral("getTransaction"), QJsonArray{hash}, [done = std::move(done)](bool ok, const QJsonValue& v) {
            done(ok && v.isObject(), compactJson(indexerTxToCore(v.toObject())));
        });
    } else {
        answerLater(std::move(done));
    }
}

void ExplorerService::readAccount(const QString& accountId, JsonDone done) {
    if (m_source == kSourceNode) {
        askFollower(std::move(done), [this, accountId](JsonDone done) {
            m_modules->lez_core.getAccountAsync(accountId, coreDone(this, std::move(done)));
        });
    } else if (m_source == kSourceIndexer) {
        indexerCall(QStringLiteral("getAccountSummary"), QJsonArray{accountId}, [done = std::move(done)](bool ok, const QJsonValue& v) {
            done(ok && v.isObject(), compactJson(indexerAccountToCore(v.toObject())));
        });
    } else {
        answerLater(std::move(done));
    }
}

void ExplorerService::readTxsByAccount(const QString& accountId, quint64 offset, quint64 limit, JsonDone done) {
    if (m_source == kSourceNode) {
        askFollower(std::move(done), [this, accountId, offset, limit](JsonDone done) {
            m_modules->lez_core.getTransactionsByAccountAsync(accountId, QString::number(offset), QString::number(limit),
                                                              coreDone(this, std::move(done)));
        });
    } else if (m_source == kSourceIndexer) {
        const QJsonArray params{accountId, static_cast<qint64>(offset), static_cast<qint64>(limit)};
        indexerCall(QStringLiteral("getTransactionsByAccount"), params, [done = std::move(done)](bool ok, const QJsonValue& v) {
            QJsonArray out;
            for (const auto& t : v.toArray()) {
                out.append(indexerTxToCore(t.toObject()));
            }
            done(ok && v.isArray(), compactJson(out));
        });
    } else {
        answerLater(std::move(done));
    }
}

// TODO: the indexer is a stopgap. lez_core reads only from the follower it runs in-process and
// can't read a remote indexer; upstream has since removed the indexer in favour of the
// sequencer's own RPC (logos-execution-zone PR #1184). Once lez_core can read a network's
// sequencer RPC (to be filed on logos-execution-zone-module), these reads move there and this
// client goes.
void ExplorerService::indexerCall(const QString& method, const QJsonArray& params,
                                  std::function<void(bool, QJsonValue)> done) {
    if (m_source != kSourceIndexer || m_network.indexerUrl.isEmpty()) {
        QTimer::singleShot(0, this, [done = std::move(done)]() { done(false, {}); });
        return;
    }
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
    }
    QNetworkRequest req{QUrl(m_network.indexerUrl)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(kIndexerTimeoutMs);
    const QJsonObject body{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), 1},
        {QStringLiteral("method"), method},
        {QStringLiteral("params"), params},
    };
    QNetworkReply* reply = m_net->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    // The reply belongs to this object's thread and dies with it: no callback outlives `this`.
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done(false, {});
            return;
        }
        const QJsonObject resp = parseExact(reply->readAll()).object();
        if (resp.contains(QStringLiteral("error")) || !resp.contains(QStringLiteral("result"))) {
            done(false, {});
            return;
        }
        done(true, resp.value(QStringLiteral("result")));
    });
}

// ---- The Blockchain node ---------------------------------------------------------------------

QString ExplorerService::nodeUrlFromConfig() const {
    return nodeUrlOf(readConfigFile());
}

QString ExplorerService::nodeUrlOf(const QString& configJson) {
    QString url = QJsonDocument::fromJson(configJson.toUtf8())
                      .object()
                      .value(QStringLiteral("bedrock_config"))
                      .toObject()
                      .value(QStringLiteral("node_url"))
                      .toString()
                      .trimmed();
    while (url.endsWith(QLatin1Char('/'))) {
        url.chop(1);
    }
    return url;
}

// lez_core reports a missing Blockchain node only in its log (getStatus stays "Starting"), so the
// node is asked about through the Blockchain app's own module, blockchain_module, an optional
// dependency: get_cryptarchia_info says whether its node runs ("The node is not running."), and an
// unavailable module means the Blockchain app isn't open. get_chain_id then says which network the
// node is on, compared with this network's chain id from metadata.json. The answer goes out as
// syncStatus.node (and nodeChainId). Its mode also says whether the follower may be asked anything
// (followerCallsSafe). `then` runs once it has answered: a check already out answers it too.
void ExplorerService::probeNode(std::function<void()> then) {
    if (then) {
        m_probeWaiters.push_back(std::move(then));
    }
    if (m_probeInFlight) {
        return;
    }
    m_nodeUrl = nodeUrlFromConfig();
    m_probeInFlight = true;
    const quint64 gen = m_generation;
    const QPointer<ExplorerService> self(this);
    const QString expected = m_network.chainId;
    m_modules->blockchain_module.get_cryptarchia_infoAsyncResult(
        [self, gen, expected](logos::AsyncResult<LogosResult> info) {
            if (!self || gen != self->m_generation) {
                return;
            }
            const QString callError = QString::fromStdString(info.error.code);
            const bool running = info.ok() && info.value.success;
            const QString mode = running ? cryptarchiaMode(info.value.value) : QString();
            // Safe: the module isn't loaded, its node is off, or the node is online (no mode said:
            // as before modes were read). A module that doesn't answer may be busy with a node
            // that is catching up. Not tied to the network: the node is the same.
            self->m_nodeChecked = true;
            self->m_followerSafe = callError.isEmpty() ? !running || mode.isEmpty() || mode == QLatin1String("Online")
                                                       : callError != QLatin1String("timeout");
            if (!callError.isEmpty() || !running || expected.isEmpty()) {
                self->m_nodeChainId.clear();
                self->endProbe(nodeVerdict(callError, running, mode, QString(), expected));
                return;
            }
            self->m_modules->blockchain_module.get_chain_idAsyncResult(
                [self, gen, expected, mode](logos::AsyncResult<LogosResult> chain) {
                    if (!self || gen != self->m_generation) {
                        return;
                    }
                    if (chain.error.code == "timeout") {
                        self->m_followerSafe = false; // as for get_cryptarchia_info
                    }
                    self->m_nodeChainId = chain.ok() && chain.value.success
                                              ? chain.value.value.toString().trimmed() : QString();
                    self->endProbe(nodeVerdict(QString::fromStdString(chain.error.code), true, mode,
                                               self->m_nodeChainId, expected));
                },
                Timeout(kNodeProbeTimeoutMs));
        },
        Timeout(kNodeProbeTimeoutMs));
}

void ExplorerService::endProbe(int node) {
    m_probeInFlight = false;
    publishNode(node);
    auto waiters = std::move(m_probeWaiters);
    m_probeWaiters.clear();
    for (const auto& waiter : waiters) {
        waiter();
    }
}

// ---- The saved config ------------------------------------------------------------------------

namespace {
// Where the edited config is kept and the follower started from, so the view never deals with
// paths: the module's data folder.
QString resolveConfigFilePath(const QString& dataDir) {
    QString dir = dataDir;
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    }
    if (dir.isEmpty()) {
        dir = QDir::tempPath();
    }
    return QDir(dir).filePath(QStringLiteral("sequencer_config.json"));
}

// Where the backend kept it while it ran in ui-host: that process's AppLocalDataLocation,
// "Logos/ui-host".
QString legacyConfigFilePath() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty()) {
        return {};
    }
    return QDir(base).filePath(QStringLiteral("Logos/ui-host/sequencer_config.json"));
}
} // namespace

QString ExplorerService::configFilePath() {
    if (m_configFilePath.isEmpty()) {
        m_configFilePath = resolveConfigFilePath(m_dataDir);
    }
    return m_configFilePath;
}

void ExplorerService::migrateLegacyConfig() {
    const QString path = configFilePath();
    const QString legacy = legacyConfigFilePath();
    // Not through a link: only the file the old backend wrote.
    if (m_dataDir.isEmpty() || QFile::exists(path) || legacy.isEmpty() || !QFileInfo(legacy).isFile()
        || QFileInfo(legacy).isSymLink()) {
        return;
    }
    // Copied, not moved: an older version still reads the old one.
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (QFile::copy(legacy, path)) {
        qInfo().noquote() << "phi_lez_wallet_ui: the Explorer's saved config was copied from" << legacy;
    } else {
        qWarning().noquote() << "phi_lez_wallet_ui: could not copy the Explorer's saved config from" << legacy;
    }
}

bool ExplorerService::writeConfigFile(const QString& json) {
    const QString path = configFilePath();
    const QDir dir = QFileInfo(path).dir();
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return false;
    }
    const QByteArray bytes = json.toUtf8();
    return file.write(bytes) == bytes.size();
}

QString ExplorerService::readConfigFile() const {
    QFile file(m_configFilePath.isEmpty() ? resolveConfigFilePath(m_dataDir) : m_configFilePath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

// Before every start: the saved config in this LEZ version's shape, with the channel of the
// wallet's network, whatever the file said (explorer::normalizedSequencerConfig).
bool ExplorerService::normalizeConfigFile() {
    const QJsonDocument doc = QJsonDocument::fromJson(readConfigFile().toUtf8());
    const QJsonObject before = doc.isObject() ? doc.object()
                                              : QJsonDocument::fromJson(defaultConfig().toUtf8()).object();
    const QJsonObject after = normalizedSequencerConfig(before, m_network.channelId);
    if (doc.isObject() && after == before) {
        return true;
    }
    const QString out = QString::fromUtf8(QJsonDocument(after).toJson(QJsonDocument::Indented));
    if (!writeConfigFile(out)) {
        return false;
    }
    setConfigText(out);
    return true;
}
