#include "LEZWalletBackend.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <QAbstractItemModel>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include "logos_api.h"
#include "logos_api_client.h"
#include "logos_sdk.h"

#include "accounts_automate.h"
#include "accounts_select.h"
#include "deposit_target.h"
#include "explorer/explorer_data.h"
#include "sync_chunks.h"

namespace {
constexpr int POLL_INTERVAL_MS = 15000;
// syncProblem's codes (see the .rep).
constexpr int SYNC_OK = 0;
constexpr int SYNC_SEQUENCER_UNREACHABLE = 1;
constexpr int SYNC_STALLED = 2;
// A balance that didn't load is read again this much later.
constexpr int BALANCE_RETRY_MS = 3000;
// How long a module has to take an automation grant, or a revoke.
constexpr int AUTOMATION_CALL_MS = 10000;
    const char SETTINGS_ORG[] = "Logos";
    const char SETTINGS_APP[] = "ExecutionZoneWalletUI";
    const char CONFIG_PATH_KEY[] = "configPath";
    const char STORAGE_PATH_KEY[] = "storagePath";
    const char LEZ_MODULE[] = "lez_core";
    // The presets, testnet and devnet, come from metadata.json's lez_networks
    // (loadNetworkPresets()). Devnet is the developers' pre-release network; users get testnet by
    // default.
    const char LOCALHOST_URL[] = "http://127.0.0.1:3040";
    // The sequencer of the wallet last opened: the Explorer reads that network until a wallet
    // says otherwise.
    const char LAST_SEQUENCER_KEY[] = "lastSequencer";
    const int WALLET_FFI_SUCCESS = 0;
    // wallet_ffi_open: the storage did not decrypt (wrong password, or a damaged file).
    const int WALLET_FFI_WRONG_PASSWORD = 25;
    // lez_core's open(): an internal error, which is also its answer when it already has a
    // wallet open (it can't close one). get_sequencer_addr() tells the two apart.
    const int WALLET_FFI_INTERNAL_ERROR = 99;
    // A wallet in the default folder that lez_core couldn't read, and the file's modification
    // time then: it isn't offered again at startup until the file changes.
    const char IGNORED_STORAGE_KEY[] = "ignoredStoragePath";
    const char IGNORED_STORAGE_MTIME_KEY[] = "ignoredStorageModified";
    // Finding the default wallet at startup waits for lez_core: 50 ms x up to 100 tries.
    const int DEFAULT_WALLET_LOOKUP_RETRY_MS = 50;
    const int DEFAULT_WALLET_LOOKUP_ATTEMPTS = 100;
    // Proof generation time is unbounded on commodity hardware.
    // Timeout(-1) means "wait indefinitely", matching Qt's own convention
    // for infinite waits (e.g. QRemoteObjectPendingCall::waitForFinished(-1)).
    const Timeout NO_TIMEOUT{-1};

    // One token is 10^9 lepta. The chain deals only in lepta; the UI shows and
    // accepts only tokens. Kept in step with DECIMALS in qml/Units.js, which
    // converts the other way — if these two ever disagree, every amount in the
    // app is wrong by the difference.
    constexpr int kTokenDecimals = 9;

    // Canonical tokens ("1.5", as Units.normalizeInput leaves it) to lepta digits.
    // String arithmetic, not toDouble(): a u128 lepta figure runs far past the
    // 2^53 where a double starts dropping the digits that matter. Returns empty
    // for anything it cannot represent EXACTLY — including more decimal places
    // than the chain has, which is a refusal rather than a silent truncation of
    // someone's transfer.
    QString leptaFromToken(const QString& canonical) {
        const QString t = canonical.trimmed();
        if (t.isEmpty()) return QString();
        const int dot = t.indexOf(QLatin1Char('.'));
        const QString whole = dot < 0 ? t : t.left(dot);
        QString frac = dot < 0 ? QString() : t.mid(dot + 1);
        if (whole.isEmpty() && frac.isEmpty()) return QString();
        for (const QChar c : whole) if (!c.isDigit()) return QString();
        for (const QChar c : frac)  if (!c.isDigit()) return QString();
        if (frac.size() > kTokenDecimals) return QString();
        frac += QString(kTokenDecimals - frac.size(), QLatin1Char('0'));
        QString out = (whole.isEmpty() ? QStringLiteral("0") : whole) + frac;
        int firstSignificant = 0;
        while (firstSignificant < out.size() - 1 && out.at(firstSignificant) == QLatin1Char('0'))
            ++firstSignificant;
        return out.mid(firstSignificant);
    }

    // Convert a canonical token amount to 32-char hex (16 bytes little-endian)
    // for transfer_public/transfer_private/transfer_private_owned.
    QString amountToLe16Hex(const QString& amountStr) {
        const QString lepta = leptaFromToken(amountStr);
        if (lepta.isEmpty()) return QString();
        // Decimal string -> u128, rejecting anything that will not fit rather
        // than wrapping. The module requires __uint128_t for the same reason.
        __uint128_t value = 0;
        for (const QChar c : lepta) {
            const __uint128_t next = value * 10 + static_cast<unsigned>(c.digitValue());
            if (next < value) return QString();   // overflowed u128
            value = next;
        }
        uint8_t bytes[16] = {0};
        for (int i = 0; i < 16; ++i)
            bytes[i] = static_cast<uint8_t>((value >> (i * 8)) & 0xff);
        return QByteArray(reinterpret_cast<const char*>(bytes), 16).toHex();
    }

    // Normalise file:// URLs and OS paths to a plain local path.
    QString toLocalPath(const QString& path) {
        QString p = path.trimmed();
        if (p.startsWith(QLatin1Char('~')))
            return QDir::homePath() + p.mid(1);
        if (p.startsWith(QLatin1String("file://")))
            return QUrl(p).toLocalFile();
        return p;
    }

    // Last resort when lez_core reports no persistence directory -- see
    // LEZWalletBackend::defaultWalletDir()
    QString fallbackWalletDir() {
        QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (base.isEmpty())
            base = QDir::tempPath();
        return QDir(base).filePath(QStringLiteral("lez_wallet"));
    }

    // Deposit channels the person set, by sequencer (Local, Custom).
    const char DEPOSIT_CHANNELS_GROUP[] = "depositChannels";

    // A channel id as a deposit names it: 64 hex, lowercase; "" for anything else.
    QString normalizedChannel(const QString& value) {
        static const QRegularExpression hex64(QStringLiteral("^[0-9a-fA-F]{64}$"));
        const QString v = value.trimmed();
        return hex64.match(v).hasMatch() ? v.toLower() : QString();
    }

    // A sequencer URL as the presets are compared: trimmed, without trailing slashes.
    QString bareUrl(QString url) {
        url = url.trimmed();
        while (url.endsWith(QLatin1Char('/')))
            url.chop(1);
        return url;
    }

    // createNew()'s reply shape (see the .rep): the recovery phrase has to reach
    // the view, so success cannot be signalled by an empty string the way the
    // other slots do.
    QString createResult(bool success, const QString& key, const QString& value) {
        QJsonObject obj;
        obj[QStringLiteral("success")] = success;
        obj[key] = value;
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }
    QString createFailed(const QString& error)    { return createResult(false, QStringLiteral("error"), error); }
    // A failure the view words itself (see the .rep): a code, and the folder it is about.
    QString createFailedCode(const QString& code, const QString& folder = QString()) {
        QJsonObject obj;
        obj[QStringLiteral("success")] = false;
        obj[QStringLiteral("error_code")] = code;
        if (!folder.isEmpty())
            obj[QStringLiteral("folder")] = folder;
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }
    QString createSucceeded(const QString& words) { return createResult(true, QStringLiteral("mnemonic"), words); }
}

LEZWalletBackend::LEZWalletBackend(QObject* parent)
    : LEZWalletBackendSimpleSource(parent),
      m_accountModel(new LEZWalletAccountModel(this)),
      m_filteredAccountModel(new LEZAccountFilterModel(this)),
      m_privateAccountModel(new LEZAccountFilterModel(this)),
      m_tokenBook(QLatin1String(SETTINGS_ORG), QLatin1String(SETTINGS_APP))
{
    // Feed the transfer/withdraw "from"/"to" account-picker combo boxes.
    m_filteredAccountModel->setSourceModel(m_accountModel);
    m_privateAccountModel->setFilterByPublic(false);
    m_privateAccountModel->setSourceModel(m_accountModel);

    // Initialise PROP defaults via the generated setters.
    setIsWalletOpen(false);
    setLastSyncedBlock(0);
    setCurrentBlockHeight(0);
    setTestnetUrl(QString());
    setNetworkKey(QString());
    setDepositChannelId(QString());
    setLocalhostUrl(QString::fromLatin1(LOCALHOST_URL));
    setDevnetUrl(QString());
    setSyncProblem(SYNC_OK);
    setDepositRequest(QString());
    setDepositRequester(QString());
    setSelectRequest(QString());
    setSelectRequester(QString());
    setSelectPurpose(QString());
    setSelectMany(false);
    setSelectChain(QString());
    setAutomateRequest(QString());
    setAutomateRequester(QString());
    setAutomationProblem(QString());
    setSelectPublic(false);
    setSelectPrivate(false);
    setTokenRequest(QString());
    setTokenRequester(QString());
    setTokenPurpose(QString());
    setTokenOffered({});

    // Load persisted config/storage paths.
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    setConfigPath(s.value(CONFIG_PATH_KEY).toString());
    setStoragePath(s.value(STORAGE_PATH_KEY).toString());
    // A wallet here opens with its password (lez_core 0.6 encrypts the storage), so the home
    // screen asks for it. "Here" is the last wallet used, else the files in lez_core's default
    // wallet folder: a lost setting must not hide a wallet that is still on disk.
    setNeedsPassword(false);
    setIsStartupResolved(false);

    // The Explorer tab: works with no wallet open; owns the read-only follower. It reads the
    // network of the wallet last used (testnet before any), and follows the open wallet's once
    // one is open (refreshSequencerAddr): never a network the wallet isn't on. It reaches
    // lez_core once the context is ready.
    m_explorer = new ExplorerService(nullptr, this);
    connect(m_explorer, &ExplorerService::stateChanged, this, &LEZWalletBackend::forwardExplorerState);
    connect(m_explorer, &ExplorerService::pageLoaded, this, &LEZWalletBackend::explorerPageLoaded);
    connect(m_explorer, &ExplorerService::searchAnswered, this, &LEZWalletBackend::explorerSearchAnswered);
    connect(m_explorer, &ExplorerService::settingsAnswered, this, &LEZWalletBackend::explorerSettingsAnswered);
    forwardExplorerState();

    m_tokens = new TokenHoldings(
        m_accountModel, &m_tokenBook,
        {[this] { return m_explorer->upToDate(); },
         [this](const QString& account, std::function<void(const QVariantList&)> done) {
             m_explorer->readNewestTxs(account, std::move(done));
         }},
        this);
    connect(m_tokens, &TokenHoldings::added, this, &LEZWalletBackend::tokenAdded);
    m_tokenSend = new TokenSend(m_accountModel, m_tokens, this);
    connect(m_tokenSend, &TokenSend::recipientFound, this, &LEZWalletBackend::tokenRecipientFound);

    // Intents through intents_module: the view shows the deposit request waiting and what an
    // ask came to.
    m_intents = new LezIntents(this);
    connect(m_intents, &LezIntents::depositRequestChanged, this,
            [this](const QString& request, const QString& requester) {
                setDepositRequester(requester);
                setDepositRequest(request);
            });
    connect(m_intents, &LezIntents::selectRequestChanged, this,
            [this](const QString& request, const QString& requester, const QString& purpose, bool many,
                   const QString& chain) {
                setSelectRequester(requester);
                setSelectPurpose(purpose);
                setSelectMany(many);
                setSelectChain(chain);
                setSelectPublic(m_intents->selectAsked().publicKind);
                setSelectPrivate(m_intents->selectAsked().privateKind);
                setSelectRequest(request);
            });
    connect(m_intents, &LezIntents::automateRequestChanged, this,
            [this](const QString& request, const QString& requester, const accounts_automate::Request& asked) {
                setAutomateRequester(requester);
                setAutomateAsked({{QStringLiteral("purpose"), asked.purpose},
                                  {QStringLiteral("module"), asked.module},
                                  {QStringLiteral("account"), asked.account},
                                  {QStringLiteral("program"), asked.program},
                                  {QStringLiteral("instructions"), asked.instructions}});
                setAutomateRequest(request);
            });
    m_automation = new LezAutomation([this](const QString& module, const QString& method, const QString& argument,
                                            const LezAutomation::Reply& reply) { callModule(module, method, argument, reply); });
    m_automation->setParent(this);
    connect(m_automation, &LezAutomation::changed, this, &LEZWalletBackend::showAutomation);
    // The grants name their accounts as the wallet does.
    connect(m_accountModel, &QAbstractItemModel::modelReset, this, &LEZWalletBackend::showAutomation);
    connect(m_intents, &LezIntents::tokenRequestChanged, this, [this](const QString& request, const QString& requester) {
        setTokenOffered({});
        setTokenRequester(requester);
        setTokenPurpose(m_intents->tokenRequest().purpose);
        setTokenRequest(request);
    });
    setAskOutcomes(m_intents->outcomes());
    connect(m_intents, &LezIntents::asked, this, [this] { setAskOutcomes(m_intents->outcomes()); });
    connect(m_intents, &LezIntents::closed, this, [this] { unloadFinished(); });

    // On quit: stop polling first, so no tick runs against a lez_core that is shutting down
    // (and holds the window behind the IPC timeout), then save. The host may not call
    // destructors, so this is best-effort.
    connect(qApp, &QCoreApplication::aboutToQuit, this,
            [this]() {
                if (m_pollTimer)
                    m_pollTimer->stop();
                if (m_balanceRetry)
                    m_balanceRetry->stop();
                saveWallet();
            }, Qt::DirectConnection);
}

LEZWalletBackend::~LEZWalletBackend()
{
    saveWallet();
}

void LEZWalletBackend::onContextReady()
{
    m_logos = &modules();
    m_logosAPI = modules().api;
    m_tokens->attach(m_logos);
    m_tokenSend->attach(m_logos);
    loadNetworkPresets();
    m_explorer->attach(m_logos, QString::fromStdString(instancePersistencePath()), m_presets.testnet.channelId);
    forwardExplorerState();

    // The context arrives synchronously, before the module is published to the view. Any
    // blocking call here (open, list_accounts, block-height queries) would hold that up, so
    // the startup and the Explorer start on the next turn of the event loop.
    QTimer::singleShot(0, this, [this]() { resolveStartup(0); });
    QTimer::singleShot(0, this, [this]() {
        if (m_unloading)
            return;
        m_explorer->start();
        const QString last = QSettings(SETTINGS_ORG, SETTINGS_APP).value(LAST_SEQUENCER_KEY).toString();
        if (m_explorer->networkKey().isEmpty())
            m_explorer->setNetwork(explorerNetworkFor(last.isEmpty() ? m_presets.testnet.sequencer : last));
    });

    m_intents->attach(m_logos);
    const QString dir = QString::fromStdString(instancePersistencePath());
    m_automation->start(dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("automation.json")));
}

// metadata.json's lez_networks, from this module's own metadata.json (the builder copies it
// there). A preset that is missing or malformed is logged: a network without a sequencer isn't
// offered, and one without a valid channel names none, as nothing about a deposit is guessed.
void LEZWalletBackend::loadNetworkPresets()
{
    const QString dir = QString::fromStdString(modulePath());
    const QString path = dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("metadata.json"));
    QFile f(path);
    if (path.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        qWarning() << "LEZWalletBackend: could not read the module's metadata.json" << path
                   << "- no network presets and no deposit channel.";
        return;
    }
    QStringList problems;
    m_presets = readNetworkPresets(QJsonDocument::fromJson(f.readAll()).object(), problems);
    for (const QString& problem : problems)
        qWarning().noquote() << "LEZWalletBackend:" << path << problem;
    qInfo().noquote() << "LEZWalletBackend: lez_networks read from" << path
                      << "- testnet" << m_presets.testnet.sequencer << "channel" << m_presets.testnet.channelId
                      << "- devnet" << m_presets.devnet.sequencer << "channel" << m_presets.devnet.channelId;
    setTestnetUrl(m_presets.testnet.sequencer);
    setDevnetUrl(m_presets.devnet.sequencer);
}

QString LEZWalletBackend::presetKeyFor(const QString& bareAddr) const
{
    if (bareAddr.isEmpty())
        return QString();
    if (!m_presets.testnet.sequencer.isEmpty() && bareAddr == bareUrl(m_presets.testnet.sequencer))
        return QStringLiteral("testnet");
    if (!m_presets.devnet.sequencer.isEmpty() && bareAddr == bareUrl(m_presets.devnet.sequencer))
        return QStringLiteral("devnet");
    return QString();
}

void LEZWalletBackend::saveWallet()
{
    if (!isWalletOpen())
        return;

    const qint64 err = m_logos->lez_core.save();
    if (err == WALLET_FFI_SUCCESS)
        return;

    qWarning() << "LEZWalletBackend: failed to save wallet, error" << err
               << "storage:" << storagePath();
    reportNotice(tr("Could not save your wallet to %1 (error %2). Recent changes "
                         "may be lost if you quit.")
                          .arg(storagePath(), QString::number(err)));
}

void LEZWalletBackend::persistConfigPath(const QString& path)
{
    const QString localPath = toLocalPath(path);
    setConfigPath(localPath);
    QSettings(SETTINGS_ORG, SETTINGS_APP).setValue(CONFIG_PATH_KEY, localPath);
}

void LEZWalletBackend::persistStoragePath(const QString& path)
{
    const QString localPath = toLocalPath(path);
    setStoragePath(localPath);
    QSettings(SETTINGS_ORG, SETTINGS_APP).setValue(STORAGE_PATH_KEY, localPath);
}

QString LEZWalletBackend::defaultWalletDir()
{
    const QString fromModule = m_logos->lez_core.wallet_dir();

    if (fromModule.isEmpty()) {
        qWarning() << "LEZWalletBackend: lez_core did not answer wallet_dir();"
                   << "not guessing a wallet location.";
        return QString();
    }

    // Reachable, but running without host-provisioned persistence -- a bare
    // logoscore, say. The fallback is unmanaged, so say so loudly.
    if (fromModule == QLatin1String("-")) {
        qWarning() << "LEZWalletBackend: lez_core has no persistence directory;"
                   << "falling back to" << fallbackWalletDir();
        return fallbackWalletDir();
    }

    return fromModule;
}

// Blank the value first so a failure that repeats verbatim still emits a change.
// Without this a second identical save failure would set the same string, QtRO
// would see no change, and the notice would never reach the view -- which is the
// only reason this ever needed a clear-from-the-view slot.
void LEZWalletBackend::reportNotice(const QString& message)
{
    setNotice(QString());
    setNotice(message);
}

void LEZWalletBackend::clearSavedPaths()
{
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    s.remove(CONFIG_PATH_KEY);
    s.remove(STORAGE_PATH_KEY);
    setConfigPath(QString());
    setStoragePath(QString());
}

qint64 LEZWalletBackend::openWalletAt(const QString& localConfigPath, const QString& localStoragePath, const QString& password)
{
    return m_logos->lez_core.open(localConfigPath, localStoragePath, password, true);
}

// Tags each private account with the NPK of the key group it belongs to (plus that
// group's {nullifier_public_key, viewing_public_key} JSON), so the model can section
// accounts by key group instead of listing them flat. Public accounts are untouched.
QVariantList LEZWalletBackend::buildEnrichedAccountList()
{
    QVariantList raw = m_logos->lez_core.list_accounts();
    QVariantList enriched;
    enriched.reserve(raw.size());
    for (const QVariant& v : raw) {
        QVariantMap map = v.toMap();
        const QString accountId = map.value(QStringLiteral("account_id")).toString();
        const bool isPublic = map.value(QStringLiteral("is_public"), true).toBool();
        if (!isPublic) {
            const QString keysJson = getPrivateAccountKeys(accountId);
            const QJsonDocument doc = QJsonDocument::fromJson(keysJson.toUtf8());
            if (doc.isObject()) {
                map[QStringLiteral("npk")] = doc.object().value(QStringLiteral("nullifier_public_key")).toString();
                map[QStringLiteral("keys_json")] = keysJson;
            }
        }
        const QStringList labels = m_logos->lez_core.get_all_labels_for_account(accountId, !isPublic);
        if (!labels.isEmpty())
            map[QStringLiteral("name")] = labels.join(QStringLiteral(", "));
        enriched.append(map);
    }
    return enriched;
}

void LEZWalletBackend::finishOpeningWallet()
{
    // The network and its deposit channel before the wallet reads as open: a deposit request
    // waiting for it is shown then, and refused if no channel is known yet. The reads below
    // ask the sequencer, seconds on testnet.
    refreshSequencerAddr();
    setNeedsPassword(false);
    setIsWalletOpen(true);
    if (!m_pollTimer) {
        m_pollTimer = new QTimer(this);
        m_pollTimer->setInterval(POLL_INTERVAL_MS);
        connect(m_pollTimer, &QTimer::timeout, this, [this]() {
            if (isWalletOpen() && !m_syncing)
                refreshBalances();
        });
    }
    m_pollTimer->start();
    QTimer::singleShot(0, this, [this]() {
        if (m_unloading)
            return;
        m_accountModel->replaceFromVariantList(buildEnrichedAccountList());
        m_tokens->discover();
        fetchAndUpdateBlockHeights();
        startChunkedSync();
    });
}

void LEZWalletBackend::refreshAccounts()
{
    m_accountModel->replaceFromVariantList(buildEnrichedAccountList());
    m_tokens->discover();
    fetchAndUpdateBlockHeights();
    if (!m_syncing)
        startChunkedSync();
}

void LEZWalletBackend::refreshBalances()
{
    fetchAndUpdateBlockHeights();
    if (!m_syncing)
        startChunkedSync();
}

void LEZWalletBackend::startChunkedSync()
{
    if (m_unloading)
        return;
    m_syncTarget = static_cast<quint64>(currentBlockHeight());
    if (m_syncTarget == 0 || static_cast<quint64>(lastSyncedBlock()) >= m_syncTarget) {
        updateBalances();
        return;
    }
    m_syncing = true;
    syncNextChunk();
}

void LEZWalletBackend::syncNextChunk()
{
    if (m_unloading) {
        m_syncing = false;
        return;
    }
    const quint64 synced = static_cast<quint64>(lastSyncedBlock());
    if (synced >= m_syncTarget) {
        m_syncing = false;
        // Sync may have discovered new private accounts (e.g. shielded transfers to a
        // foreign NPK/VPK); re-list so the model picks them up without a restart.
        m_accountModel->replaceFromVariantList(buildEnrichedAccountList());
        fetchAndUpdateBlockHeights();
        updateBalances();
        return;
    }
    const quint64 next = sync_chunks::nextBlock(synced, m_syncTarget);
    m_logos->lez_core.sync_to_block(next);
    // Only read lastSyncedBlock between chunks — avoids a sequencer network
    // call (get_current_block_height) on every iteration.
    const int lastVal = m_logos->lez_core.get_last_synced_block();

    if (static_cast<quint64>(lastVal) <= synced) {
        qWarning() << "LEZWalletBackend: sync made no progress at block" << synced
                   << "(target" << m_syncTarget << "), stopping.";
        // lez_core logs the cause (often a parse error: a sequencer on another LEZ version)
        // but returns no text; the view says what the person can check.
        setSyncProblem(SYNC_STALLED);
        m_syncing = false;
        updateBalances();
        return;
    }

    setLastSyncedBlock(lastVal);
    setSyncProblem(SYNC_OK);
    QTimer::singleShot(0, this, &LEZWalletBackend::syncNextChunk);
}

void LEZWalletBackend::updateBalances()
{
    if (!m_accountModel || m_unloading) return;
    bool anyFailed = false;
    bool sequencerAnswered = false;
    for (int i = 0; i < m_accountModel->count(); ++i) {
        const QModelIndex idx = m_accountModel->index(i, 0);
        const QString addr = m_accountModel->data(idx, LEZWalletAccountModel::AccountIdRole).toString();
        const bool isPub = m_accountModel->data(idx, LEZWalletAccountModel::IsPublicRole).toBool();
        const QString bal = getBalance(addr, isPub);
        if (!bal.isEmpty())
            m_accountModel->setBalanceByAccountId(addr, bal);
        else
            anyFailed = true;
        sequencerAnswered = sequencerAnswered || (isPub && !bal.isEmpty());
    }
    if (sequencerAnswered)
        m_tokens->read();
    // A failed read is tried again in 3 s, by one timer: the 15 s poll calls this too, so a
    // retry per call would start a new endless chain on every tick while the sequencer is
    // down. Restarting the one timer keeps a single retry pending.
    if (anyFailed) {
        if (!m_balanceRetry) {
            m_balanceRetry = new QTimer(this);
            m_balanceRetry->setSingleShot(true);
            m_balanceRetry->setInterval(BALANCE_RETRY_MS);
            connect(m_balanceRetry, &QTimer::timeout, this, &LEZWalletBackend::updateBalances);
        }
        m_balanceRetry->start();
        return;
    }
    if (m_balanceRetry)
        m_balanceRetry->stop();
    saveWallet();
}

void LEZWalletBackend::fetchAndUpdateBlockHeights()
{
    const int lastVal = m_logos->lez_core.get_last_synced_block();
    const int currentVal = m_logos->lez_core.get_current_block_height();
    if (lastSyncedBlock() != lastVal)
        setLastSyncedBlock(lastVal);
    if (currentBlockHeight() != currentVal)
        setCurrentBlockHeight(currentVal);
    // Height 0 from an open wallet: the sequencer didn't answer.
    if (isWalletOpen() && currentVal <= 0)
        setSyncProblem(SYNC_SEQUENCER_UNREACHABLE);
    else if (currentVal > 0 && syncProblem() == SYNC_SEQUENCER_UNREACHABLE)
        setSyncProblem(SYNC_OK);
}


void LEZWalletBackend::refreshSequencerAddr()
{
    const QString addr = m_logos->lez_core.get_sequencer_addr();
    if (sequencerAddr() != addr)
        setSequencerAddr(addr);

    // The network is the preset whose sequencer this is; the deposit channel is that preset's.
    // Any other sequencer's channel isn't guessed: "" means unknown.
    const QString a = bareUrl(addr);
    QString key = presetKeyFor(a);
    QString channel;
    if (a.isEmpty()) {
        key = QString();
    } else if (key == QLatin1String("testnet")) {
        channel = m_presets.testnet.channelId;
    } else if (key == QLatin1String("devnet")) {
        channel = m_presets.devnet.channelId;
    } else {
        // Not a preset: the channel the person set for this sequencer, if any.
        key = a == bareUrl(QString::fromLatin1(LOCALHOST_URL)) ? QStringLiteral("local")
                                                               : QStringLiteral("custom");
        channel = savedDepositChannel(a);
    }
    if (networkKey() != key)
        setNetworkKey(key);
    if (depositChannelId() != channel)
        setDepositChannelId(channel);

    m_tokens->setNetwork(a, key == QLatin1String("testnet")  ? m_presets.testnet.ataProgram
                            : key == QLatin1String("devnet") ? m_presets.devnet.ataProgram
                                                             : QString());

    // The Explorer reads the open wallet's network, and the next launch starts there too.
    if (!a.isEmpty()) {
        QSettings(SETTINGS_ORG, SETTINGS_APP).setValue(LAST_SEQUENCER_KEY, a);
        m_explorer->setNetwork(explorerNetworkFor(a));
    }
}

// The Explorer's source for a sequencer: the network's indexer when metadata.json names one,
// else its channel (testnet's and devnet's from metadata.json; for Local and Custom the deposit
// channel set in Settings), else none. The follower reads the channel through the local
// Blockchain node, so a channel on a network with an indexer isn't used.
ExplorerService::Network LEZWalletBackend::explorerNetworkFor(const QString& sequencerAddr) const
{
    const QString a = bareUrl(sequencerAddr);
    ExplorerService::Network n;
    if (a.isEmpty())
        return n;
    const QString preset = presetKeyFor(a);
    if (!preset.isEmpty()) {
        const NetworkPreset& p = preset == QLatin1String("testnet") ? m_presets.testnet : m_presets.devnet;
        n.key = preset;
        n.channelId = p.channelId;
        n.indexerUrl = p.indexerUrl;
        n.chainId = p.chainId;
    } else {
        n.key = a == bareUrl(QString::fromLatin1(LOCALHOST_URL)) ? QStringLiteral("local") : QStringLiteral("custom");
        n.channelId = savedDepositChannel(a);
    }
    return n;
}

QString LEZWalletBackend::savedDepositChannel(const QString& sequencerAddr) const
{
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    s.beginGroup(QLatin1String(DEPOSIT_CHANNELS_GROUP));
    return normalizedChannel(
        s.value(QString::fromLatin1(QUrl::toPercentEncoding(bareUrl(sequencerAddr)))).toString());
}

void LEZWalletBackend::saveDepositChannel(const QString& sequencerAddr, const QString& channelIdHex)
{
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    s.beginGroup(QLatin1String(DEPOSIT_CHANNELS_GROUP));
    const QString key = QString::fromLatin1(QUrl::toPercentEncoding(bareUrl(sequencerAddr)));
    if (channelIdHex.isEmpty())
        s.remove(key);
    else
        s.setValue(key, channelIdHex);
}

QString LEZWalletBackend::setDepositChannel(QString channelIdHex)
{
    const QString addr = m_logos->lez_core.get_sequencer_addr();
    if (addr.isEmpty())
        return QStringLiteral("no_wallet");
    refreshSequencerAddr();
    if (networkKey() == QLatin1String("testnet") || networkKey() == QLatin1String("devnet"))
        return QStringLiteral("preset");
    const QString channel = normalizedChannel(channelIdHex);
    if (channel.isEmpty() && !channelIdHex.trimmed().isEmpty())
        return QStringLiteral("bad_channel");
    saveDepositChannel(addr, channel);
    refreshSequencerAddr();
    return QString();
}

QString LEZWalletBackend::createAccountPublic()
{
    QString result = m_logos->lez_core.create_account_public();
    if (!result.isEmpty())
        refreshAccounts();
    return result;
}

QString LEZWalletBackend::createAccountPrivate()
{
    QString result = m_logos->lez_core.create_account_private();
    if (!result.isEmpty())
        refreshAccounts();
    return result;
}

QString LEZWalletBackend::getBalance(QString accountIdHex, bool isPublic)
{
    return m_logos->lez_core.get_balance(accountIdHex, isPublic);
}

QString LEZWalletBackend::getPublicAccountKey(QString accountIdHex)
{
    const QString key = m_logos->lez_core.get_public_account_initial_key(accountIdHex);
    const QString commitment = key.trimmed().toLower();
    if (deposit_target::isHex32(commitment.toStdString()))
        m_commitments.insert(accountIdHex.trimmed().toLower(), commitment);
    return key;
}

QString LEZWalletBackend::publicAccountOnChain(QString accountIdHex)
{
    // get_account_public asks the sequencer for the account: JSON when the chain has it. It
    // can't say "no": lez_core 0.8.0 maps both AccountNotFound and NetworkError to "", so an
    // empty answer may only mean the sequencer is unreachable.
    const QString json = m_logos->lez_core.get_account_public(accountIdHex).trimmed();
    return json.startsWith(QLatin1Char('{')) ? QStringLiteral("yes") : QStringLiteral("unknown");
}

QString LEZWalletBackend::getPrivateAccountKeys(QString accountIdHex)
{
    return m_logos->lez_core.get_private_account_keys(accountIdHex);
}

bool LEZWalletBackend::syncToBlock(quint64 blockId)
{
    int err = m_logos->lez_core.sync_to_block(blockId);
    return err == WALLET_FFI_SUCCESS;
}

QString LEZWalletBackend::transferPublic(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    return m_logos->lez_core.transfer_public(fromHex, toHex, amountHex, feeParamsJson, dryRun);
}

namespace {
// Marks lez_core busy for the Explorer while a send makes its proof (not for a dry run,
// which proves nothing), so its polls don't read the silence as "sequencer not running".
class LezBusyGuard {
public:
    LezBusyGuard(ExplorerService* explorer, bool proving) : m_explorer(proving ? explorer : nullptr)
    {
        if (m_explorer) m_explorer->setLezBusy(true);
    }
    ~LezBusyGuard() { if (m_explorer) m_explorer->setLezBusy(false); }
private:
    ExplorerService* m_explorer;
};
} // namespace

QString LEZWalletBackend::transferPrivate(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");

    QString keysPayload = toHex.trimmed();
    if (!keysPayload.startsWith(QLatin1Char('{'))) {
        qDebug() << "LEZWalletBackend::transferPrivate: resolving keys via get_private_account_keys";
        const QString resolved = getPrivateAccountKeys(keysPayload);
        if (!resolved.isEmpty())
            keysPayload = resolved;
    }

    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_private",
        QVariantList{fromHex.trimmed(), keysPayload, amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferPrivateOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_private_owned",
        QVariantList{fromHex.trimmed(), toHex.trimmed(), amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferShielded(QString fromHex, QString toKeysJson, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");

    QString keysPayload = toKeysJson.trimmed();
    if (!keysPayload.startsWith(QLatin1Char('{'))) {
        qDebug() << "LEZWalletBackend::transferShielded: resolving keys via get_private_account_keys";
        const QString resolved = getPrivateAccountKeys(keysPayload);
        if (!resolved.isEmpty())
            keysPayload = resolved;
    }

    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_shielded",
        QVariantList{fromHex.trimmed(), keysPayload, amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferShieldedOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_shielded_owned",
        QVariantList{fromHex.trimmed(), toHex.trimmed(), amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferDeshielded(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_deshielded",
        QVariantList{fromHex.trimmed(), toHex.trimmed(), amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::bridgeWithdraw(QString fromHex, QString bedrockAccountPkHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    // Canonical tokens from the view; bridge_withdraw takes lepta, and as a u64
    // rather than the u128 the transfers use — so an amount the chain could
    // express is still refused here rather than wrapped.
    const QString lepta = leptaFromToken(amountStr);
    bool ok = false;
    const quint64 amount = lepta.isEmpty() ? 0 : lepta.toULongLong(&ok);
    if (!ok || amount == 0)
        return QStringLiteral("Error: Invalid amount.");
    return m_logos->lez_core.bridge_withdraw(fromHex, bedrockAccountPkHex, amount, feeParamsJson, dryRun);
}

void LEZWalletBackend::applySequencerAddrToConfig(const QString& configPath, const QString& sequencerAddr)
{
    QJsonObject obj;
    QFile file(configPath);
    if (file.open(QIODevice::ReadOnly)) {
        obj = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
    }

    if (obj.isEmpty()) {
        obj[QStringLiteral("seq_poll_timeout")]          = QStringLiteral("30s");
        obj[QStringLiteral("seq_tx_poll_max_blocks")]    = 15;
        obj[QStringLiteral("seq_poll_max_retries")]      = 10;
        obj[QStringLiteral("seq_block_poll_max_amount")] = 100;
    }

    QJsonObject sequencerEntry;
    sequencerEntry[QStringLiteral("sequencer_addr")] = sequencerAddr;
    sequencerEntry[QStringLiteral("basic_auth")]     = QJsonValue::Null;
    obj[QStringLiteral("sequencer")] = sequencerEntry;

    QDir().mkpath(QFileInfo(configPath).absolutePath());
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

QString LEZWalletBackend::createNew(QString password, QString sequencerAddr, QString depositChannelId)
{
    // Checked before anything is written: a channel that isn't 64 hex is refused, not dropped.
    const QString channel = normalizedChannel(depositChannelId);
    if (channel.isEmpty() && !depositChannelId.trimmed().isEmpty())
        return createFailedCode(QStringLiteral("bad_channel"));

    const QString defaultDir = defaultWalletDir();
    if (defaultDir.isEmpty())
        return createFailed(tr("Could not reach the wallet module. Please try again."));

    // A second wallet (another network, say) goes next to the first, in wallet-2,
    // wallet-3, ...: never over an existing one. The first stays where it is, and
    // "I already have a wallet" still finds it in the default folder.
    QString walletDir = defaultDir;
    for (int n = 2; QFile::exists(QDir(walletDir).filePath(QStringLiteral("storage.json"))); ++n) {
        if (n > 99)
            return createFailedCode(QStringLiteral("too_many_wallets"), defaultDir);
        walletDir = defaultDir + QStringLiteral("-%1").arg(n);
    }
    if (walletDir != defaultDir)
        qInfo() << "LEZWalletBackend: a wallet already exists at" << defaultDir
                << "-- creating the new one at" << walletDir;

    const QString localConfigPath = QDir(walletDir).filePath(QStringLiteral("config.json"));
    const QString localStoragePath = QDir(walletDir).filePath(QStringLiteral("storage.json"));

    if (QFile::exists(localStoragePath)) {
        qWarning() << "LEZWalletBackend: refusing to create over existing storage at"
                   << localStoragePath;
        return createFailed(tr("A wallet already exists at %1. Move or remove those "
                               "files before creating a new wallet here, or choose "
                               "\"I already have a wallet\" to open it.")
                                .arg(localStoragePath));
    }

    if (!QDir().mkpath(walletDir))
        return createFailed(tr("Could not create the wallet folder at %1.").arg(walletDir));

    // create_new reads the sequencer out of this file, so it has to exist first.
    const bool configExisted = QFile::exists(localConfigPath);
    if (!sequencerAddr.isEmpty())
        applySequencerAddrToConfig(localConfigPath, sequencerAddr);

    const QString mnemonic = m_logos->lez_core.create_new(
        localConfigPath, localStoragePath, password, true);
    if (mnemonic.isEmpty()) {
        qWarning() << "LEZWalletBackend: create_new returned no mnemonic. config:"
                   << localConfigPath << "storage:" << localStoragePath;
        if (!configExisted)
            QFile::remove(localConfigPath);
        return createFailed(tr("Failed to create the wallet at %1.").arg(walletDir));
    }

    const qint64 saveErr = m_logos->lez_core.save();
    if (saveErr != WALLET_FFI_SUCCESS || !QFile::exists(localStoragePath)) {
        qWarning() << "LEZWalletBackend: wallet created but not persisted. save error"
                   << saveErr << "storage:" << localStoragePath;
        return createFailed(tr("The wallet was created but could not be written to %1. "
                               "Nothing has been saved -- try again.")
                                .arg(localStoragePath));
    }

    persistConfigPath(localConfigPath);
    persistStoragePath(localStoragePath);
    // Only for a sequencer that isn't a preset: a preset's channel ships with the release.
    const QString b = bareUrl(sequencerAddr);
    if (!channel.isEmpty() && presetKeyFor(b).isEmpty())
        saveDepositChannel(sequencerAddr, channel);
    finishOpeningWallet();
    return createSucceeded(mnemonic);
}

QString LEZWalletBackend::openExisting(QString configPath, QString storagePath, QString password)
{
    const QString localConfigPath = toLocalPath(configPath);
    const QString localStoragePath = toLocalPath(storagePath);

    if (localConfigPath.isEmpty() || localStoragePath.isEmpty())
        return tr("Select both a config file and a storage file.");

    if (!QFile::exists(localConfigPath))
        return tr("No config file at %1.").arg(localConfigPath);
    if (!QFile::exists(localStoragePath))
        return tr("No storage file at %1.").arg(localStoragePath);

    const qint64 err = openWalletAt(localConfigPath, localStoragePath, password);
    if (err != WALLET_FFI_SUCCESS) {
        qWarning() << "LEZWalletBackend: openExisting failed, error" << err
                   << "config:" << localConfigPath << "storage:" << localStoragePath;
        return openErrorText(err);
    }

    persistConfigPath(localConfigPath);
    persistStoragePath(localStoragePath);
    finishOpeningWallet();
    return QString();
}

void LEZWalletBackend::copyToClipboard(QString text)
{
    if (QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setText(text);
}

bool LEZWalletBackend::checkLabelAvailable(QString label)
{
    return m_logos->lez_core.check_label_available(label.trimmed());
}

QString LEZWalletBackend::addLabel(QString label, QString accountIdHex, bool isPublic)
{
    const QString trimmedLabel = label.trimmed();
    if (trimmedLabel.isEmpty())
        return QStringLiteral("Error: Label cannot be empty.");

    const int err = m_logos->lez_core.add_label(trimmedLabel, accountIdHex.trimmed(), !isPublic);
    if (err != WALLET_FFI_SUCCESS)
        return QStringLiteral("Error: wallet FFI error %1").arg(err);

    refreshAccounts();
    return QString();
}

QString LEZWalletBackend::unlockSaved(QString password)
{
    if (!needsPassword())
        return QString();
    // An empty password is passed on: lez_core still keeps a wallet created without one
    // unencrypted, and only it can say whether this one is.
    // The first call to lez_core can race the capability handshake and come back as a default
    // 0, which reads as success for open(). version() is "" on that same rejection: ask it first.
    if (m_logos->lez_core.version().isEmpty())
        return tr("The wallet module isn't ready yet. Try again in a moment.");

    const qint64 err = openWalletAt(configPath(), storagePath(), password);
    if (err == WALLET_FFI_SUCCESS) {
        persistConfigPath(configPath());
        persistStoragePath(storagePath());
        finishOpeningWallet();
        return QString();
    }
    qWarning() << "LEZWalletBackend: could not open the saved wallet, error" << err
               << "storage:" << storagePath();
    // A password can fix only 25, and a wallet already open in lez_core needs a restart: the
    // rest is about the files, so this card would come back on every launch. Say why, forget the
    // location, go on to setup.
    if (err != WALLET_FFI_WRONG_PASSWORD && !isAnotherWalletOpen(err)) {
        forgetUnreadableWallet(err);
        return QString();
    }
    return openErrorText(err);
}

bool LEZWalletBackend::isAnotherWalletOpen(qint64 err)
{
    return err == WALLET_FFI_INTERNAL_ERROR && !m_logos->lez_core.get_sequencer_addr().isEmpty();
}

QString LEZWalletBackend::openErrorText(qint64 err)
{
    // 25: the storage didn't decrypt. lez_core can't tell a wrong password from a damaged file.
    if (err == WALLET_FFI_WRONG_PASSWORD)
        return tr("Wrong password, or the wallet file is damaged.");
    if (isAnotherWalletOpen(err))
        return tr("Another wallet is already open. Quit Basecamp and open it again to use this one.");
    return tr("Could not open the wallet (error %1).").arg(err);
}

void LEZWalletBackend::forgetUnreadableWallet(qint64 err)
{
    reportNotice(tr("Your saved wallet could not be opened (error %1), so the saved "
                    "location has been forgotten.\nConfig: %2\nStorage: %3")
                     .arg(QString::number(err), configPath(), storagePath()));
    // The default folder's wallet would be offered again at the next launch: skip it until
    // the file changes.
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    s.setValue(IGNORED_STORAGE_KEY, storagePath());
    s.setValue(IGNORED_STORAGE_MTIME_KEY, QFileInfo(storagePath()).lastModified());
    clearSavedPaths();
    setNeedsPassword(false);
}

bool LEZWalletBackend::isIgnoredDefaultWallet(const QString& storage) const
{
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    return s.value(IGNORED_STORAGE_KEY).toString() == storage
           && s.value(IGNORED_STORAGE_MTIME_KEY).toDateTime() == QFileInfo(storage).lastModified();
}

QStringList LEZWalletBackend::defaultWalletFiles()
{
    const QString dir = defaultWalletDir();
    if (dir.isEmpty())
        return {};
    const QString config = QDir(dir).filePath(QStringLiteral("config.json"));
    const QString storage = QDir(dir).filePath(QStringLiteral("storage.json"));
    if (!QFile::exists(config) || !QFile::exists(storage))
        return {};
    return {config, storage};
}

void LEZWalletBackend::resolveStartup(int attempt)
{
    if (m_unloading)
        return;
    // The first call to lez_core can race the capability handshake: version() is "" until it
    // has settled, so ask that first and try again shortly.
    if (m_logos->lez_core.version().isEmpty()) {
        if (attempt < DEFAULT_WALLET_LOOKUP_ATTEMPTS) {
            QTimer::singleShot(DEFAULT_WALLET_LOOKUP_RETRY_MS, this,
                               [this, attempt]() { resolveStartup(attempt + 1); });
            return;
        }
        // Still no answer: lez_core can't say whether a wallet is open, and its default folder
        // can't be asked for. A saved wallet whose files are here is still offered (Unlock asks
        // the module again); anything else says so rather than passing for a first run.
        qWarning() << "LEZWalletBackend: lez_core did not answer at startup.";
        if (!configPath().isEmpty() && !storagePath().isEmpty()
            && QFile::exists(configPath()) && QFile::exists(storagePath())) {
            setNeedsPassword(true);
        } else {
            reportNotice(tr("The wallet module didn't answer, so this app can't tell whether "
                            "there is a wallet here yet. Close the app and open it again."));
        }
        setIsStartupResolved(true);
        return;
    }
    // lez_core outlives this view: closing the app's tab unloads only the UI, so the wallet can
    // still be open (and unlocked) in the core. Then there is nothing to ask: show it.
    // get_sequencer_addr() is "" with no wallet open.
    if (!m_logos->lez_core.get_sequencer_addr().isEmpty()) {
        finishOpeningWallet();
        setIsStartupResolved(true);
        return;
    }
    if (!configPath().isEmpty() && !storagePath().isEmpty()) {
        if (QFile::exists(configPath()) && QFile::exists(storagePath())) {
            setNeedsPassword(true);
            setIsStartupResolved(true);
            return;
        }
        qWarning() << "LEZWalletBackend: saved wallet files missing, clearing saved paths."
                   << "config:" << configPath() << "storage:" << storagePath();
        reportNotice(tr("Your saved wallet files were not found, so they have been "
                        "forgotten.\nConfig: %1\nStorage: %2")
                         .arg(configPath(), storagePath()));
        clearSavedPaths();
    }
    lookForDefaultWallet();
}

void LEZWalletBackend::lookForDefaultWallet()
{
    const QStringList files = defaultWalletFiles();
    if (files.size() == 2 && !isIgnoredDefaultWallet(files.at(1))) {
        const QString& config = files.at(0);
        const QString& storage = files.at(1);
        // Offered, not remembered: it becomes the last used once it opens.
        setConfigPath(config);
        setStoragePath(storage);
        setNeedsPassword(true);
    }
    setIsStartupResolved(true);
}

void LEZWalletBackend::addToken(int ticket, QString mint, QString holdingProgram)
{
    m_tokens->add(ticket, mint, holdingProgram);
}

void LEZWalletBackend::findTokenRecipient(int ticket, QString fromHex, QString token, QString toHex)
{
    m_tokenSend->findRecipient(ticket, fromHex, token, toHex);
}

QString LEZWalletBackend::transferToken(QString fromHex, QString token, QString toHoldingHex, QString amount, QString feeParamsJson, bool dryRun)
{
    return m_tokenSend->transfer(fromHex, token, toHoldingHex, amount, feeParamsJson, dryRun);
}

QString LEZWalletBackend::createTokenHolding(QString fromHex, QString token, QString ownerHex, QString feeParamsJson, bool dryRun)
{
    return m_tokenSend->createHolding(fromHex, token, ownerHex, feeParamsJson, dryRun);
}

// ---- Explorer tab ----------------------------------------------------------

void LEZWalletBackend::forwardExplorerState()
{
    setExplorerNetworkKey(m_explorer->networkKey());
    setExplorerSource(m_explorer->source());
    setExplorerChannelId(m_explorer->channelId());
    setExplorerIndexerUrl(m_explorer->indexerUrl());
    setExplorerRecentBlocks(m_explorer->recentBlocks());
    setExplorerChainHeight(m_explorer->chainHeight());
    setExplorerSyncStatus(m_explorer->syncStatus());
    setExplorerConfigText(m_explorer->configText());
    setExplorerDefaultConfig(m_explorer->defaultConfig());
}

void LEZWalletBackend::explorerApplyConfigJson(QString json) { m_explorer->applyConfigJson(json); }
void LEZWalletBackend::explorerResetSequencerCache() { m_explorer->resetSequencerCache(); }
void LEZWalletBackend::explorerLoadMoreBlocks() { m_explorer->loadMoreBlocks(); }
void LEZWalletBackend::explorerLoadPage(QString key, QString type, QString param) { m_explorer->loadPage(key, type, param); }
void LEZWalletBackend::explorerSearch(int ticket, QString query) { m_explorer->search(ticket, query); }

// ---- Intents, through intents_module (LezIntents) ---------------------------------------------

QString LEZWalletBackend::deliver(const QString& dispatch, const QString& intent, const QString& paramsJson,
                                  const QString& requester)
{
    return m_intents->deliver(dispatch, intent, paramsJson, requester);
}

// A deposit into a network without a channel goes wherever the Blockchain app's own channel
// points, which on any network but its own never arrives here: no answer without one. Refused
// failed: intents_module keeps unavailable for itself (no provider), and turns it into failed.
QString LEZWalletBackend::presentDepositRequest(QString request)
{
    if (request.isEmpty() || request != depositRequest())
        return QStringLiteral("replaced");
    if (!depositChannelId().isEmpty())
        return QString();
    m_intents->refuseDeposit(request, QStringLiteral("failed"), QStringLiteral("this network has no deposit channel"));
    return QStringLiteral("no_channel");
}

QString LEZWalletBackend::answerDepositRequest(QString request, QString accountIdHex)
{
    if (!request.isEmpty() && request == depositRequest() && depositChannelId().isEmpty())
        return QStringLiteral("no_channel");
    return m_intents->answerDeposit(request, [this, accountIdHex] { return depositTargetOf(accountIdHex); });
}

void LEZWalletBackend::declineDepositRequest(QString request)
{
    m_intents->declineDeposit(request);
}

// lez.accounts.select names a chain, and the wallet serves the one it is on: a request for another
// is answered failed without showing anything (LIP 601).
QString LEZWalletBackend::presentSelectRequest(QString request)
{
    return m_intents->presentSelect(request, networkKey());
}

// Only accounts the person picked, and only this wallet's own; their names are the labels
// the wallet shows. What the requester learns is in the receipt (src/accounts_select.h).
QString LEZWalletBackend::answerSelectRequest(QString request, QString accountIdsJson)
{
    const QJsonDocument doc = QJsonDocument::fromJson(accountIdsJson.toUtf8());
    if (!doc.isArray())
        return QStringLiteral("invalid");
    QVector<accounts_select::Account> picked;
    for (const QJsonValue& v : doc.array()) {
        const QString id = v.toString().trimmed().toLower();
        const LEZWalletAccountEntry* account = m_accountModel->find(id);
        if (!account)
            return QStringLiteral("unknown");
        picked.append({id, account->name, !account->isPublic});
    }
    return m_intents->answerSelect(request, picked);
}

void LEZWalletBackend::declineSelectRequest(QString request)
{
    m_intents->declineSelect(request);
}

// The account is looked up as the request is shown, as that takes an open wallet. The wallet module is
// asked when the list doesn't have it: a wallet just opened is listed a moment later.
bool LEZWalletBackend::ownsPublicAccount(const QString& accountIdHex)
{
    if (const LEZWalletAccountEntry* account = m_accountModel->find(accountIdHex))
        return account->isPublic;
    for (const QVariant& v : m_logos->lez_core.list_accounts()) {
        const QVariantMap account = v.toMap();
        if (account.value(QStringLiteral("is_public"), true).toBool()
            && account.value(QStringLiteral("account_id")).toString().compare(accountIdHex, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QString LEZWalletBackend::presentAutomateRequest(QString request)
{
    if (request.isEmpty() || request != automateRequest())
        return QStringLiteral("replaced");
    return m_intents->presentAutomate(request, ownsPublicAccount(automateAsked().value(QStringLiteral("account")).toString()));
}

QString LEZWalletBackend::allowAutomateRequest(QString request, qlonglong expiresAt)
{
    return m_intents->allowAutomate(request, [&](const accounts_automate::Request& asked, const QString& requester) {
        return m_automation->allow(asked, requester, expiresAt, [this, request, asked, expiresAt](const QString& error, const QString& id) {
            m_intents->finishAutomate(request, error.isEmpty() ? accounts_automate::granted(asked, id, expiresAt) : QJsonObject());
            emit automateAnswered(request, error);
        });
    });
}

void LEZWalletBackend::declineAutomateRequest(QString request)
{
    m_intents->declineAutomate(request);
}

void LEZWalletBackend::revokeAutomation(QString id) { m_automation->revoke(id); }
void LEZWalletBackend::dismissAutomation(QString id) { m_automation->dismiss(id); }

void LEZWalletBackend::showAutomation()
{
    QVariantList grants;
    for (const QVariant& v : m_automation->list()) {
        QVariantMap grant = v.toMap();
        const LEZWalletAccountEntry* account = m_accountModel->find(grant.value(QStringLiteral("account")).toString());
        grant.insert(QStringLiteral("name"), account ? account->name : QString());
        grants.append(grant);
    }
    setAutomationGrants(grants);
    const QStringList kept = m_automation->keptAside();
    setAutomationProblem(!kept.isEmpty() ? tr("The record of what may sign by itself couldn't be read, so a module may still be "
                                              "signing that isn't listed here. Turn automatic signing off in the apps you "
                                              "allowed, then delete %1.").arg(kept.join(QStringLiteral(", ")))
                         : m_automation->unsaved() ? tr("The last change to what may sign by itself couldn't be saved yet. Keep this "
                                                        "app open: it tries again every 30 seconds.")
                         : QString());
}

// Asked of the module by its name, as no contract for it is built in here. It waits for the module
// without holding this thread, which a plain call to one that went away does; and it always ends, in
// time, with one reply.
void LEZWalletBackend::callModule(const QString& module, const QString& method, const QString& argument,
                                  const LezAutomation::Reply& reply)
{
    LogosAPIClient* client = m_logosAPI->getClient(module);
    const auto ended = std::make_shared<bool>(false);
    const auto end = [this, ended, reply](const QString& json) {
        if (!std::exchange(*ended, true))
            QTimer::singleShot(0, this, [reply, json] { reply(json); });
    };
    const quint64 waiting = client->whenObjectAvailable(module, [=](bool ready) {
        if (*ended)
            return;
        if (!ready) {
            end(QString());
            return;
        }
        client->invokeRemoteMethodAsync(module, method, QVariantList{argument},
            [end](QVariant answer, const logos::CallError& error) { end(error.ok() ? answer.toString() : QString()); },
            Timeout(AUTOMATION_CALL_MS));
    });
    QTimer::singleShot(AUTOMATION_CALL_MS, this, [client, waiting, end] {
        client->cancelEventSubscription(waiting);
        end(QString());
    });
}


QString LEZWalletBackend::presentTokenRequest(QString request)
{
    const QString why = m_intents->presentToken(request, networkKey());
    if (!why.isEmpty())
        return why;
    const TokenBook::Token token = m_intents->tokenRequest().token;
    if (m_tokenBook.lists(token)) {
        m_intents->answerToken(request, [] {});
        return QStringLiteral("listed");
    }
    if (tokenOffered().value(QStringLiteral("request")).toString() == request)
        return QString();
    m_tokens->readName(token.program, token.definition, [this, request, token](const QString* name) {
        if (request != tokenRequest())
            return;
        if (!name) {
            reportNotice(tr("%1 asked to list %2, but there is no such token on this network, or the "
                            "sequencer didn't answer.").arg(token.addedBy, token.symbol));
            m_intents->refuseToken(request, QStringLiteral("failed"), QStringLiteral("no such token on chain"));
            return;
        }
        QVariantMap offered = m_tokens->offer(token, *name);
        offered.insert(QStringLiteral("request"), request);
        setTokenOffered(offered);
    });
    // Asked and answered without waiting when the name was known already.
    return tokenOffered().value(QStringLiteral("request")).toString() == request ? QString() : QStringLiteral("checking");
}

QString LEZWalletBackend::answerTokenRequest(QString request)
{
    const TokenBook::Token token = m_intents->tokenRequest().token;
    return m_intents->answerToken(request, [this, token] {
        m_tokenBook.list(token);
        m_tokens->readAgain();
    });
}

void LEZWalletBackend::declineTokenRequest(QString request)
{
    m_intents->declineToken(request);
}

void LEZWalletBackend::askBridge(QString accountIdHex, QString label)
{
    QJsonObject target = m_intents->closing() ? QJsonObject() : depositTargetOf(accountIdHex);
    // The account's name, which the Blockchain app shows for the recipient instead of its id.
    if (!target.isEmpty() && !label.trimmed().isEmpty())
        target.insert(QStringLiteral("label"), label.trimmed());
    m_intents->askBridge(target);
}

void LEZWalletBackend::askReceiveAddress()
{
    m_intents->askReceiveAddress();
}

void LEZWalletBackend::askOpenBlockchainApp()
{
    m_intents->askOpenBlockchainApp();
}

QJsonObject LEZWalletBackend::depositTargetOf(const QString& accountIdHex)
{
    const QString id = accountIdHex.trimmed().toLower();
    // Only this wallet's public accounts: deposits arrive public.
    if (!m_logos || !deposit_target::isHex32(id.toStdString())
        || !(m_accountModel->isPublicAccount(accountIdHex.trimmed(), false)
             || m_accountModel->isPublicAccount(id, false)))
        return {};
    QString commitment = m_commitments.value(id);
    if (commitment.isEmpty()) {
        getPublicAccountKey(id);
        commitment = m_commitments.value(id);
    }
    const std::string code = deposit_target::depositCode(commitment.toStdString());
    // No channel, no target: see presentDepositRequest().
    if (code.empty() || depositChannelId().isEmpty())
        return {};
    QJsonObject target{
        {QStringLiteral("account_id"), QString::fromStdString(deposit_target::base58FromHex(id.toStdString()))},
        {QStringLiteral("account_id_hex"), id},
        {QStringLiteral("key_commitment_hex"), commitment},
        {QStringLiteral("deposit_code"), QString::fromStdString(code)},
        // A preset's channel ships with the release; Local's and Custom's are set in Settings.
        {QStringLiteral("channel_id"), depositChannelId()},
    };
    if (!sequencerAddr().isEmpty())
        target.insert(QStringLiteral("sequencer"), sequencerAddr());
    return target;
}

// Nothing new starts: no wallet or Explorer poll, and no queued startup step, sync chunk or
// balance read (m_unloading). lez_core stays up, so the follower this app started is stopped
// rather than left syncing for nobody (lez-explorer-ui#46). LezIntents answers and withdraws what
// it holds.
LogosShutdown LEZWalletBackend::aboutToUnload()
{
    m_unloading = true;
    if (m_pollTimer)
        m_pollTimer->stop();
    if (m_balanceRetry)
        m_balanceRetry->stop();
    m_tokens->stop();
    saveWallet();
    if (m_logos && !m_explorerShutDown) {
        m_explorerShutDown = true;
        m_explorer->shutdown();
    }
    m_automation->stop();
    return m_intents->close();
}
