import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

// The unlocked LEZ app's wallet pages, one per tab: Accounts, Send, Bridge, Settings
// (Explorer is the frame's own). Each is a centred column, at most pageMaxWidth wide, as in
// the other wallet apps.
Item {
    id: root

    // The page column's cap, as in the Blockchain app's Send.
    readonly property int pageMaxWidth: 560

    // "balance", "send", "bridge" or "settings".
    property string page: "balance"

    // --- inputs ---
    property var accountModel: null
    property var publicAccountModel: null
    property var privateAccountModel: null
    // A new account of that kind is being made: its New account button waits.
    property bool creatingPublicAccount: false
    property bool creatingPrivateAccount: false
    property string transferResult: ""
    property string transferTxHash: ""
    property bool transferResultIsError: false
    property bool transferPending: false
    // A private send makes a proof first: the pending line says so.
    property bool transferProving: false
    // A token send makes the recipient's token account first.
    property bool transferMaking: false
    // The Send tab's fee choice (Low / Market / Fast) as fee params, "" for the defaults.
    readonly property string feeParams: sendPanel.feeParams
    // The app answers feeEstimateRequested with feeEstimated() (the Send form's inline fee).
    property bool estimatesFees: false
    property int lastSyncedBlock: 0
    property int currentBlockHeight: 0
    property string sequencerAddr: ""
    property string syncProblem: ""
    // The wallet's network: its key ("testnet", "devnet", "local", "custom") and its name in words.
    property string networkKey: ""
    property string networkName: ""
    property string storagePath: ""
    // The LEZ channel on the Logos Blockchain this wallet's sequencer posts to (hex), "" if unknown.
    property string channelId: ""
    // Why the last Save of a deposit channel in Settings didn't go through, "" if it did.
    property string channelSaveError: ""
    // The backend confirmed the last Save of a deposit channel.
    property bool channelSaved: false
    // Public accounts by account id (hex): { commitment, initialKey, onChain }, as the top view
    // learns them (ask with accountInfoWanted).
    property var accountInfo: ({})
    // How the last L1 → LEZ bridge request went, in words ("" for none yet).
    property string bridgeInNote: ""
    property bool bridgeInNoteIsError: false
    // The Blockchain app's answer to LEZ → L1's Choose in Blockchain app.
    property var receiveAddressAnswer: null
    // The Explorer's block in Settings: see SettingsView.
    property string explorerIndexerUrl: ""
    // The LEZ channel the Explorer follows, from the wallet's network (set by the top view).
    property string explorerChannelId: ""
    property string explorerConfigText: ""
    property string explorerDefaultConfig: ""
    property var explorerSettingsReply: ({})

    // What the person let sign by itself: see LEZWalletBackend.rep's automationGrants and automationProblem.
    property var automationGrants: []
    property string automationProblem: ""

    // --- outputs ---
    signal createPublicAccountRequested
    signal createPrivateAccountRequested
    signal fetchBalancesRequested
    signal transferPublicRequested(string fromAccountId, string toAddress, string amount)
    signal transferTokenRequested(string fromAccountId, string token, string toAccountId, string baseUnits, bool makesHolding)
    signal transferPrivateRequested(string fromAccountId, string toKeysJsonOrAddress, string amount)
    signal transferPrivateOwnedRequested(string fromAccountId, string toAccountId, string amount)
    signal transferShieldedRequested(string fromAccountId, string toKeysJsonOrAddress, string amount)
    signal transferShieldedOwnedRequested(string fromAccountId, string toAccountId, string amount)
    signal transferDeshieldedRequested(string fromAccountId, string toAccountId, string amount)
    signal bridgeWithdrawRequested(string fromAccountId, string bedrockAccountPkHex, string amount)
    signal labelRequested(string accountId, bool isPublic)
    signal addTokenRequested
    // A public account's key and on-chain state are wanted (they arrive in accountInfo).
    signal accountInfoWanted(string accountIdHex)
    // Open the Blockchain app's Bridge with this public account as the recipient.
    // label: the account's name, which the Blockchain app shows as the recipient.
    signal bridgeInRequested(string accountIdHex, string label)
    signal receiveAddressRequested()
    // Open a sent transaction, or a public account, in the Explorer tab.
    signal viewTxInExplorerRequested(string txHash)
    signal viewAccountInExplorerRequested(string accountIdBase58)
    signal explorerSaveRequested(string json)
    signal explorerResetCacheRequested()
    signal revokeAutomationRequested(string id)
    signal dismissAutomationRequested(string id)
    // A tab the page wants shown, e.g. Send from an account's page.
    signal tabRequested(string key)
    // Settings: the deposit channel for a network that isn't a preset (64 hex, or "" to clear).
    signal depositChannelSaveRequested(string channelIdHex)
    // A dry run of a send, for the Send form's fee: answer with feeEstimated(ticket, result).
    signal feeEstimateRequested(int ticket, string slotName, var slotArgs, string feeParamsJson)

    function feeEstimated(ticket, result) {
        sendPanel.feeEstimated(ticket, result);
    }

    // The account whose page is open on the Accounts tab; "" shows the list. Leaving the tab
    // closes it, as a detail screen closes when another tab is chosen in the other wallets.
    property string openAccountId: ""
    onPageChanged: openAccountId = ""

    // The form a transfer was made from ("send:<type>" or "bridge:<direction>"): only that form
    // shows its progress and result, not every Send and Bridge tab. Sending starts on the press,
    // so the page and sub-tab open at that moment are the ones that sent.
    property string resultOrigin: ""
    onTransferPendingChanged: if (transferPending)
        resultOrigin = root.page === "bridge" ? bridgePanel.formKey : sendPanel.formKey

    StackLayout {
        anchors.fill: parent
        currentIndex: ["balance", "send", "bridge", "settings"].indexOf(root.page)

        // ---- Accounts ----
        // The list and the account page scroll, and their bars belong at the tab's edge,
        // so each centres its own column inside a full-width scroll view.
        Item {
            objectName: "lezPageBalance"
            AccountsPanel {
                id: accountsPanel
                anchors.fill: parent
                visible: root.openAccountId.length === 0
                publicAccountModel: root.publicAccountModel
                privateAccountModel: root.privateAccountModel
                lastSyncedBlock: root.lastSyncedBlock
                currentBlockHeight: root.currentBlockHeight
                syncProblem: root.syncProblem
                automationGrants: root.automationGrants
                automationProblem: root.automationProblem
                onDismissAutomationRequested: id => root.dismissAutomationRequested(id)
                creatingPublic: root.creatingPublicAccount
                creatingPrivate: root.creatingPrivateAccount
                onCreatePublicAccountRequested: root.createPublicAccountRequested()
                onCreatePrivateAccountRequested: root.createPrivateAccountRequested()
                onLabelRequested: (accountId, isPublic) => root.labelRequested(accountId, isPublic)
                onViewAccountInExplorerRequested: id => root.viewAccountInExplorerRequested(id)
                onAccountOpened: id => root.openAccountId = id
            }
            AccountPage {
                objectName: "lezAccountPage"
                anchors.fill: parent
                visible: root.openAccountId.length > 0
                row: root.openAccountId.length > 0 ? accountsPanel.rowFor(root.openAccountId) : null
                accountInfo: root.accountInfo
                onAccountInfoWanted: accountIdHex => root.accountInfoWanted(accountIdHex)
                onBackRequested: root.openAccountId = ""
                onSendRequested: (id, isPublic) => {
                    root.tabRequested("send");
                    sendPanel.preselect(id, isPublic);
                }
                onSendTokenRequested: (id, token) => {
                    root.tabRequested("send");
                    sendPanel.preselect(id, true, token);
                }
                onLabelRequested: (accountId, isPublic) => root.labelRequested(accountId, isPublic)
                onViewInExplorerRequested: (id) => root.viewAccountInExplorerRequested(id)
                onAddTokenRequested: root.addTokenRequested()
            }
        }

        // ---- Send ----
        // Scrolls like Bridge: with Advanced open the form outgrows a laptop screen.
        LogosScrollView {
            id: sendScroll
            objectName: "lezPageSend"
            contentWidth: availableWidth
            contentHeight: sendColumn.implicitHeight + 2 * Theme.spacing.large

            ColumnLayout {
                id: sendColumn
                x: Math.round((sendScroll.availableWidth - width) / 2)
                y: Theme.spacing.large
                width: Math.min(root.pageMaxWidth, sendScroll.availableWidth - 2 * Theme.pageMargin(sendScroll.availableWidth))
                spacing: Theme.spacing.medium

                TransferTypesPanel {
                    id: sendPanel
                    Layout.fillWidth: true
                    publicAccountModel: root.publicAccountModel
                    privateAccountModel: root.privateAccountModel
                    transferPending: root.transferPending
                    transferProving: root.transferProving
                    transferMaking: root.transferMaking
                    estimatesFees: root.estimatesFees
                    onFeeEstimateRequested: (ticket, slotName, slotArgs, feeParamsJson) => root.feeEstimateRequested(ticket, slotName, slotArgs, feeParamsJson)
                    lastSendSucceeded: root.resultOrigin.indexOf("send:") === 0 && !root.transferResultIsError && root.transferResult.length > 0
                    onTransferPublicRequested: (fromId, toAddress, amount) => root.transferPublicRequested(fromId, toAddress, amount)
                    onTransferTokenRequested: (fromId, token, toId, baseUnits, makesHolding) => root.transferTokenRequested(fromId, token, toId, baseUnits, makesHolding)
                    onTransferPrivateRequested: (fromId, toKeys, amount) => root.transferPrivateRequested(fromId, toKeys, amount)
                    onTransferPrivateOwnedRequested: (fromId, toId, amount) => root.transferPrivateOwnedRequested(fromId, toId, amount)
                    onTransferShieldedRequested: (fromId, toKeys, amount) => root.transferShieldedRequested(fromId, toKeys, amount)
                    onTransferShieldedOwnedRequested: (fromId, toId, amount) => root.transferShieldedOwnedRequested(fromId, toId, amount)
                    onTransferDeshieldedRequested: (fromId, toId, amount) => root.transferDeshieldedRequested(fromId, toId, amount)
                }
                TransferResult {
                    Layout.fillWidth: true
                    fromHere: root.resultOrigin === sendPanel.formKey
                    transferResult: root.transferResult
                    transferTxHash: root.transferTxHash
                    transferResultIsError: root.transferResultIsError
                    transferPending: root.transferPending
                    transferProving: root.transferProving
                    onViewInExplorerRequested: (h) => root.viewTxInExplorerRequested(h)
                }
            }
        }

        // ---- Bridge ----
        // The deposit steps run long, and the scroll bar belongs at the
        // tab's edge, so the column is centred inside a full-width scroll view.
        LogosScrollView {
            id: bridgeScroll
            objectName: "lezPageBridge"
            contentWidth: availableWidth
            contentHeight: bridgeColumn.implicitHeight + 2 * Theme.spacing.large

            ColumnLayout {
                id: bridgeColumn
                x: Math.round((bridgeScroll.availableWidth - width) / 2)
                y: Theme.spacing.large
                width: Math.min(root.pageMaxWidth, bridgeScroll.availableWidth - 2 * Theme.pageMargin(bridgeScroll.availableWidth))
                spacing: Theme.spacing.medium

                BridgePanel {
                    id: bridgePanel
                    Layout.fillWidth: true
                    channelId: root.channelId
                    accountInfo: root.accountInfo
                    bridgeInNote: root.bridgeInNote
                    bridgeInNoteIsError: root.bridgeInNoteIsError
                    networkKey: root.networkKey
                    networkName: root.networkName
                    publicAccountModel: root.publicAccountModel
                    transferPending: root.transferPending
                    onBridgeWithdrawRequested: (fromId, pk, amount) => root.bridgeWithdrawRequested(fromId, pk, amount)
                    onAccountInfoWanted: accountIdHex => root.accountInfoWanted(accountIdHex)
                    onBridgeInRequested: (accountIdHex, label) => root.bridgeInRequested(accountIdHex, label)
                    receiveAddressAnswer: root.receiveAddressAnswer
                    onReceiveAddressRequested: root.receiveAddressRequested()
                }
                TransferResult {
                    Layout.fillWidth: true
                    fromHere: root.resultOrigin === bridgePanel.formKey
                    transferResult: root.transferResult
                    transferTxHash: root.transferTxHash
                    transferResultIsError: root.transferResultIsError
                    transferPending: root.transferPending
                    transferProving: root.transferProving
                    onViewInExplorerRequested: (h) => root.viewTxInExplorerRequested(h)
                }
            }
        }

        // ---- Settings ----
        // Full-width scroll with the column centred, as Bridge.
        LogosScrollView {
            id: settingsScroll
            objectName: "lezPageSettings"
            contentWidth: availableWidth
            contentHeight: settingsColumn.implicitHeight + 2 * Theme.spacing.large

            ColumnLayout {
                id: settingsColumn
                x: Math.round((settingsScroll.availableWidth - width) / 2)
                y: Theme.spacing.large
                width: Math.min(root.pageMaxWidth, settingsScroll.availableWidth - 2 * Theme.pageMargin(settingsScroll.availableWidth))

                SettingsView {
                    Layout.fillWidth: true
                    networkKey: root.networkKey
                    networkName: root.networkName
                    channelId: root.channelId
                    channelSaveError: root.channelSaveError
                    channelSaved: root.channelSaved
                    onDepositChannelSaveRequested: channelIdHex => root.depositChannelSaveRequested(channelIdHex)
                    sequencerAddr: root.sequencerAddr
                    storagePath: root.storagePath
                    automationGrants: root.automationGrants
                    automationProblem: root.automationProblem
                    onRevokeAutomationRequested: id => root.revokeAutomationRequested(id)
                    onDismissAutomationRequested: id => root.dismissAutomationRequested(id)
                    explorerIndexerUrl: root.explorerIndexerUrl
                    explorerChannelId: root.explorerChannelId
                    explorerConfigText: root.explorerConfigText
                    explorerDefaultConfig: root.explorerDefaultConfig
                    explorerSettingsReply: root.explorerSettingsReply
                    onExplorerSaveRequested: (json) => root.explorerSaveRequested(json)
                    onExplorerResetCacheRequested: root.explorerResetCacheRequested()
                }
            }
        }
    }
}
