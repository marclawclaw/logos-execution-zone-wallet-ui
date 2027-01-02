import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import "../controls"
import "../AccountOrder.js" as AccountOrder
import "../Automation.js" as Automation

// The Balance tab: a section for public accounts and one for private ones, each a title, what
// it is for and an add button, then a row per account as the Keycard and Signer apps show one
// (accountkit's AccountDetails). No header of its own: the
// network is the badge in the app's title row, and the wallet refreshes itself. With more than
// one account, a bar above both sections searches, sorts and filters each.
Item {
    id: root

    // The page column's cap, as on the other tabs and in the Blockchain app's Send.
    readonly property int pageMaxWidth: 560

    // --- Public API: data in ---
    property var publicAccountModel: null
    property var privateAccountModel: null
    // A new account of that kind is being made: its New account button says Creating….
    property bool creatingPublic: false
    property bool creatingPrivate: false
    property int lastSyncedBlock: 0
    property int currentBlockHeight: 0
    // Why the wallet isn't keeping up, in words; "" when it is.
    property string syncProblem: ""
    // What the person let sign by itself, and what is wrong with the record of it ("" for nothing).
    property var automationGrants: []
    property string automationProblem: ""

    // A few blocks behind is normal between polls (every 15 s): only a real catch-up shows.
    readonly property bool syncing: currentBlockHeight > 0 && currentBlockHeight - lastSyncedBlock > 10
    property int syncStartBlock: 0
    onSyncingChanged: if (syncing) syncStartBlock = lastSyncedBlock

    // --- Public API: signals out ---
    signal createPublicAccountRequested()
    signal createPrivateAccountRequested()
    signal labelRequested(string accountId, bool isPublic)
    signal viewAccountInExplorerRequested(string accountIdBase58)
    signal accountOpened(string accountId)
    signal dismissAutomationRequested(string id)

    // An account's row, shown or filtered out, so its page can follow its name and balance live.
    // Rows are rebuilt when the account list changes (a new or renamed account): a binding
    // through rowFor() looks again then.
    function rowFor(accountId) {
        return publicCard.list.rowFor(accountId) || privateCard.list.rowFor(accountId)
    }

    readonly property int accountCount: publicCard.list.count + privateCard.list.count
    readonly property var query: accountCount > 1 ? listBar.query : AccountOrder.EVERYTHING

    component AccountsCard: ColumnLayout {
        id: card
        property string title: ""
        property string description: ""
        property string addLabel: ""
        property string emptyText: ""
        property string noMatchText: ""
        property var accountsModel: null
        property bool isPublic: true
        property bool creating: false
        signal addClicked()
        readonly property alias list: accountList

        Layout.fillWidth: true
        spacing: Theme.spacing.small

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing.small
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing.tiny
                LogosText {
                    text: card.title
                    font.pixelSize: Theme.typography.titleText
                    font.weight: Theme.typography.weightBold
                }
                LogosText {
                    Layout.fillWidth: true
                    text: card.description
                    wrapMode: Text.WordWrap
                    color: Theme.palette.textSecondary
                    font.pixelSize: Theme.typography.secondaryText
                }
            }
            LogosButton {
                objectName: card.isPublic ? "lezCreatePublicButton" : "lezCreatePrivateButton"
                Layout.alignment: Qt.AlignTop
                compact: true
                text: card.creating ? qsTr("Creating…") : card.addLabel
                enabled: !card.creating
                onClicked: card.addClicked()
            }
        }

        LogosText {
            visible: accountList.count === 0
            Layout.topMargin: Theme.spacing.small
            text: card.emptyText
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
        }

        RowLayout {
            visible: accountList.count > 0 && accountList.shownCount === 0 && AccountOrder.isFiltering(root.query)
            Layout.fillWidth: true
            Layout.topMargin: Theme.spacing.small
            spacing: Theme.spacing.small
            LogosText {
                objectName: card.isPublic ? "lezNoPublicMatch" : "lezNoPrivateMatch"
                Layout.fillWidth: true
                text: card.noMatchText
                wrapMode: Text.WordWrap
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
            }
            LogosButton {
                objectName: card.isPublic ? "lezPublicClearFilters" : "lezPrivateClearFilters"
                compact: true
                text: qsTr("Clear filters")
                onClicked: listBar.clearFilters()
            }
        }

        AccountList {
            id: accountList
            Layout.fillWidth: true
            rowSpacing: Theme.spacing.small
            model: card.accountsModel
            query: root.query
            delegate: AccountRow {
                visible: accountId in accountList.ranks
                Layout.row: accountList.ranks[accountId] ?? 0
                Layout.column: 0
                Layout.fillWidth: true
                name: model.name ?? ""
                accountId: model.accountId ?? ""
                balance: model.balance ?? ""
                isPublic: model.isPublic ?? card.isPublic
                keysJson: model.keysJson ?? ""
                hotGrants: Automation.hot(root.automationGrants, accountId)
                tokens: model.tokens ?? []
                onLabelRequested: (id, pub) => root.labelRequested(id, pub)
                onViewInExplorerRequested: (id) => root.viewAccountInExplorerRequested(id)
                onOpened: root.accountOpened(accountId)
            }
        }
    }

    LogosScrollView {
        id: scroll
        anchors.fill: parent
        // The scroll view spans the tab, so its bar sits at the window's edge; the content is
        // the page column, centred, as on the other tabs.
        contentWidth: availableWidth
        contentHeight: column.implicitHeight + 2 * Theme.spacing.large

        ColumnLayout {
            id: column
            x: Math.round((scroll.availableWidth - width) / 2)
            y: Theme.spacing.large
            width: Math.min(root.pageMaxWidth, scroll.availableWidth - 2 * Theme.pageMargin(scroll.availableWidth))
            spacing: Theme.spacing.xlarge

            LogosNotice {
                objectName: "lezSyncProblem"
                Layout.fillWidth: true
                visible: message.length > 0
                severity: LogosNotice.Warning
                message: root.syncProblem
                shown: message.length > 0
            }

            LogosNotice {
                objectName: "lezAutomationProblem"
                Layout.fillWidth: true
                severity: LogosNotice.Warning
                message: root.automationProblem
                shown: message.length > 0
            }

            // Automatic signing that ends soon, or has: whoever relies on it has to ask again.
            Repeater {
                model: root.automationGrants.filter(g => g.endsSoon || g.state === "ended")
                LogosNotice {
                    required property var modelData
                    objectName: "lezAutomationEnd"
                    Layout.fillWidth: true
                    severity: LogosNotice.Warning
                    title: (modelData.state === "ended" ? qsTr("%1 no longer signs with %2 by itself")
                                                        : qsTr("%1 soon stops signing with %2 by itself"))
                           .arg(modelData.module).arg(Automation.accountOf(modelData))
                    message: (modelData.state === "ended" ? qsTr("It ended on %1. To renew it, ask again from %2.")
                                                          : qsTr("It ends on %1. To renew it, ask again from %2."))
                             .arg(Automation.dateOf(modelData.expiresAt)).arg(modelData.requester)
                    closable: modelData.state === "ended"
                    onDismissed: root.dismissAutomationRequested(modelData.id)
                }
            }

            // A strip, as the Keycard card shows a connection: only while the wallet scans,
            // because private accounts and their balances fill in as it goes.
            Rectangle {
                objectName: "lezSyncProgress"
                Layout.fillWidth: true
                visible: root.syncing
                radius: Theme.spacing.radiusMedium
                color: Theme.palette.backgroundSecondary
                implicitHeight: syncColumn.implicitHeight + 2 * Theme.spacing.small
                ColumnLayout {
                    id: syncColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: Theme.spacing.medium
                    anchors.rightMargin: Theme.spacing.medium
                    spacing: Theme.spacing.tiny
                    RowLayout {
                        Layout.fillWidth: true
                        LogosText {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Scanning blocks: private accounts and balances may be "
                                       + "missing until it finishes.")
                            color: Theme.palette.textSecondary
                            font.pixelSize: Theme.typography.secondaryText
                        }
                        LogosText {
                            text: root.lastSyncedBlock + " / " + root.currentBlockHeight
                            color: Theme.palette.textSecondary
                            font.pixelSize: Theme.typography.secondaryText
                        }
                    }
                    LogosProgressBar {
                        Layout.fillWidth: true
                        from: root.syncStartBlock
                        to: Math.max(root.currentBlockHeight, root.syncStartBlock + 1)
                        value: root.lastSyncedBlock
                        trackColor: Theme.palette.backgroundElevated
                    }
                }
            }

            AccountListBar {
                id: listBar
                objectName: "lezAccountListBar"
                Layout.fillWidth: true
                visible: root.accountCount > 1
            }

            AccountsCard {
                id: publicCard
                objectName: "lezPublicAccountsCard"
                title: qsTr("Public")
                description: qsTr("Seen on chain. Use one to receive deposits and public transfers.")
                addLabel: qsTr("New account")
                emptyText: qsTr("No public accounts yet.")
                noMatchText: qsTr("No public accounts match.")
                accountsModel: root.publicAccountModel
                isPublic: true
                creating: root.creatingPublic
                onAddClicked: root.createPublicAccountRequested()
            }

            AccountsCard {
                id: privateCard
                objectName: "lezPrivateAccountsCard"
                Layout.topMargin: Theme.spacing.large
                title: qsTr("Private")
                description: qsTr("Hidden on chain. To receive privately, share an account's keys.")
                addLabel: qsTr("New account")
                emptyText: root.syncing ? qsTr("Looking for your private accounts…")
                                        : qsTr("No private accounts yet.")
                noMatchText: qsTr("No private accounts match.")
                accountsModel: root.privateAccountModel
                isPublic: false
                creating: root.creatingPrivate
                onAddClicked: root.createPrivateAccountRequested()
            }

            Item { Layout.preferredHeight: Theme.spacing.small }
        }
    }
}
