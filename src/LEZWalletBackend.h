#ifndef LEZ_WALLET_BACKEND_H
#define LEZ_WALLET_BACKEND_H

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QString>

#include "rep_LEZWalletBackend_source.h"
#include "logos_module_context.h"

#include "LEZAccountFilterModel.h"
#include "explorer/ExplorerService.h"
#include "LEZWalletAccountModel.h"
#include "network_presets.h"
#include "lez_automation.h"
#include "lez_intents.h"
#include "token_book.h"
#include "token_holdings.h"
#include "token_send.h"

class LogosAPI;
struct LogosModules;

// Source-side implementation of the LEZWalletBackend .rep interface.
// Inheriting from LEZWalletBackendSimpleSource gives us the generated PROPs
// and SLOTs from LEZWalletBackend.rep — all the simple ones flow over QtRO.
// It runs as the core module phi_lez_wallet_ui_backend ("backend": "module").
class LEZWalletBackend : public LEZWalletBackendSimpleSource,
                         public LogosModuleContext {
    Q_OBJECT
    Q_PROPERTY(LEZWalletAccountModel* accountModel READ accountModel CONSTANT)
    Q_PROPERTY(LEZAccountFilterModel* filteredAccountModel READ filteredAccountModel CONSTANT)
    Q_PROPERTY(LEZAccountFilterModel* privateAccountModel READ privateAccountModel CONSTANT)

public:
    explicit LEZWalletBackend(QObject* parent = nullptr);
    ~LEZWalletBackend() override;

    // modules() is live from here: reads the network presets, opens the wallet if one is saved,
    // starts the Explorer.
    void onContextReady() override;

    /// intents_module's delivery, through the generated glue, which takes it from intents_module
    /// only: lez.choose_deposit_account, lez.accounts.select, lez.accounts.automate and lez.tokens.watch,
    /// which wait for the person (depositRequest, selectRequest, automateRequest, tokenRequest). LezIntents keeps them.
    QString deliver(const QString& dispatch, const QString& intent, const QString& paramsJson,
                    const QString& requester);

    LEZWalletAccountModel* accountModel() const { return m_accountModel; }
    LEZAccountFilterModel* filteredAccountModel() const { return m_filteredAccountModel; }
    LEZAccountFilterModel* privateAccountModel() const { return m_privateAccountModel; }

public slots:
    // Overrides of the pure-virtual slots generated from the .rep.
    QString createAccountPublic() override;
    QString createAccountPrivate() override;
    void refreshAccounts() override;
    QString getBalance(QString accountIdHex, bool isPublic) override;
    void refreshBalances() override;
    QString getPublicAccountKey(QString accountIdHex) override;
    QString publicAccountOnChain(QString accountIdHex) override;
    QString getPrivateAccountKeys(QString accountIdHex) override;
    bool syncToBlock(quint64 blockId) override;
    QString transferPublic(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferPrivate(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferPrivateOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferShielded(QString fromHex, QString toKeysJson, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferShieldedOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferDeshielded(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString bridgeWithdraw(QString fromHex, QString bedrockAccountPkHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString createNew(QString password, QString sequencerAddr, QString depositChannelId) override;
    QString setDepositChannel(QString channelIdHex) override;
    QString openExisting(QString configPath, QString storagePath, QString password) override;
    QString unlockSaved(QString password) override;
    QStringList defaultWalletFiles() override;
    void copyToClipboard(QString text) override;
    bool checkLabelAvailable(QString label) override;
    QString addLabel(QString label, QString accountIdHex, bool isPublic) override;
    void addToken(int ticket, QString mint, QString holdingProgram) override;
    void findTokenRecipient(int ticket, QString fromHex, QString token, QString toHex) override;
    QString transferToken(QString fromHex, QString token, QString toHoldingHex, QString amount, QString feeParamsJson, bool dryRun) override;
    QString createTokenHolding(QString fromHex, QString token, QString ownerHex, QString feeParamsJson, bool dryRun) override;

    // Explorer tab: forwarded to m_explorer, answered by its signals.
    void explorerApplyConfigJson(QString json) override;
    void explorerResetSequencerCache() override;
    void explorerLoadMoreBlocks() override;
    void explorerLoadPage(QString key, QString type, QString param) override;
    void explorerSearch(int ticket, QString query) override;

    // Intents, through intents_module.
    QString presentDepositRequest(QString request) override;
    QString answerDepositRequest(QString request, QString accountIdHex) override;
    void declineDepositRequest(QString request) override;
    QString presentSelectRequest(QString request) override;
    QString answerSelectRequest(QString request, QString accountIdsJson) override;
    void declineSelectRequest(QString request) override;
    QString presentAutomateRequest(QString request) override;
    QString allowAutomateRequest(QString request, qlonglong expiresAt) override;
    void declineAutomateRequest(QString request) override;
    void revokeAutomation(QString id) override;
    void dismissAutomation(QString id) override;
    QString presentTokenRequest(QString request) override;
    QString answerTokenRequest(QString request) override;
    void declineTokenRequest(QString request) override;
    void askBridge(QString accountIdHex, QString label) override;
    void askReceiveAddress() override;
    void askOpenBlockchainApp() override;

protected:
    // The app is closing: polls stop, the Explorer stops the follower it started, the deposit
    // request waiting is answered cancelled, and the asks withdrawn. Done once every answer and
    // withdrawal has settled (LezIntents::close()).
    LogosShutdown aboutToUnload() override;

private slots:
    void syncNextChunk();

private:
    void persistConfigPath(const QString& path);
    void persistStoragePath(const QString& path);
    void forwardExplorerState();
    ExplorerService* m_explorer = nullptr;
    void resolveStartup(int attempt);
    void lookForDefaultWallet();
    void clearSavedPaths();
    void reportNotice(const QString& message);
    QString openErrorText(qint64 err);
    bool isAnotherWalletOpen(qint64 err);
    void forgetUnreadableWallet(qint64 err);
    bool isIgnoredDefaultWallet(const QString& storage) const;
    QString defaultWalletDir();
    void applySequencerAddrToConfig(const QString& configPath, const QString& sequencerAddr);
    qint64 openWalletAt(const QString& localConfigPath, const QString& localStoragePath, const QString& password);
    void fetchAndUpdateBlockHeights();
    void startChunkedSync();
    QVariantList buildEnrichedAccountList();

    void updateBalances();
    void refreshSequencerAddr();
    void loadNetworkPresets();
    // "testnet" or "devnet" when `bareAddr` is that preset's sequencer, else "".
    QString presetKeyFor(const QString& bareAddr) const;
    // The channel the person set for a sequencer that isn't a preset, "" if none.
    QString savedDepositChannel(const QString& sequencerAddr) const;
    ExplorerService::Network explorerNetworkFor(const QString& sequencerAddr) const;
    void saveDepositChannel(const QString& sequencerAddr, const QString& channelIdHex);
    void saveWallet();
    void finishOpeningWallet();

    bool m_syncing = false;
    // The app is closing (aboutToUnload): no queued startup step, sync chunk or balance read runs
    // from then, as lez_core stays up after this backend goes.
    bool m_unloading = false;
    // Re-reads heights and balances while a wallet is open, so the Balance tab and the network
    // badge keep up without a Refresh button (incoming deposits, transfers to us).
    QTimer* m_pollTimer = nullptr;
    // The one pending retry of a balance read that failed (see updateBalances).
    QTimer* m_balanceRetry = nullptr;
    quint64 m_syncTarget = 0;

    LEZWalletAccountModel* m_accountModel;
    LEZAccountFilterModel* m_filteredAccountModel;
    LEZAccountFilterModel* m_privateAccountModel;

    // The tokens under each public account (the model's `tokens` role).
    TokenBook m_tokenBook;
    TokenHoldings* m_tokens = nullptr;
    TokenSend* m_tokenSend = nullptr;

    // modules() and its LogosAPI, once the context is ready. The raw calls
    // (unbounded proofs) go through that same LogosAPI.
    LogosAPI* m_logosAPI = nullptr;
    LogosModules* m_logos = nullptr;

    // metadata.json's lez_networks (loadNetworkPresets()).
    NetworkPresets m_presets;
    bool m_explorerShutDown = false;

    // ---- intents ----
    LezIntents* m_intents = nullptr;
    // The automation grants, and the calls that hand them to their modules.
    LezAutomation* m_automation = nullptr;
    void callModule(const QString& module, const QString& method, const QString& argument,
                    const LezAutomation::Reply& reply);
    void showAutomation();
    bool ownsPublicAccount(const QString& accountIdHex);
    // A public account of this wallet: its deposit target, {account_id, account_id_hex,
    // key_commitment_hex, deposit_code, channel_id, sequencer?}. Empty when it isn't one, its key
    // couldn't be read, or the network has no deposit channel.
    QJsonObject depositTargetOf(const QString& accountIdHex);
    // Each public account's key commitment, as read for the view: an ask from a click doesn't
    // wait on lez_core, which a proof can keep busy for minutes. An account's key never changes.
    QHash<QString, QString> m_commitments;
};

#endif // LEZ_WALLET_BACKEND_H
