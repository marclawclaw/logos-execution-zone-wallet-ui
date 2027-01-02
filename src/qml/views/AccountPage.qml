import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Icons
import Logos.Layouts

import "../controls"
import "../Automation.js" as Automation
import "../Format.js" as Format
import "../Units.js" as Units

// One account, opened from its row on the Accounts tab, as the Ethereum wallet opens a token:
// its name, balance and Send, centred; how to receive to it, always shown; then its activity.
// It follows the row on screen (`row`), so a new balance or name shows here as in the list.
Item {
    id: root

    // The page column's cap, as in the Blockchain app's Send.
    readonly property int pageMaxWidth: 560

    // The account's AccountRow on the Accounts tab; null once it is gone.
    property var row: null
    // Public accounts by account id (hex): { commitment, initialKey, onChain }, as the top view
    // learns them. This page asks for its own with accountInfoWanted.
    property var accountInfo: ({})

    signal backRequested
    signal sendRequested(string accountId, bool isPublic)
    signal labelRequested(string accountId, bool isPublic)
    // This public account's initial key and on-chain state are wanted (they arrive in accountInfo).
    signal accountInfoWanted(string accountIdHex)
    // Open this public account in the Explorer tab.
    signal viewInExplorerRequested(string accountIdBase58)
    signal addTokenRequested
    // `token`: the key of one of the account's tokens.
    signal sendTokenRequested(string accountId, string token)

    readonly property bool isPublic: row ? row.isPublic : true
    readonly property string address: row ? row.address : ""

    onRowChanged: if (root.row && root.row.isPublic)
        root.accountInfoWanted(root.row.accountId)

    QtObject {
        id: d
        readonly property var info: root.row ? (root.accountInfo[root.row.accountId] || ({})) : ({})
        // What a sender's LEZ command-line wallet takes with --to-initial-key (66 hex), "" until known.
        readonly property string initialKey: /^00[0-9a-f]{64}$/.test(d.info.initialKey || "") ? d.info.initialKey : ""
        // In v0.4.1 the first transfer to a public account the chain has never seen must carry
        // its initial key; the address alone is refused. So the key shows once the chain has
        // answered without the account ("unknown": lez_core can't tell "not on chain" from
        // "sequencer unreachable", and showing the key is harmless). Nothing shows while the
        // check runs, so a funded account doesn't flash the block.
        readonly property bool showInitialKey: root.isPublic && d.info.onChain === "unknown"
    }
    readonly property string keysJson: row ? row.keysJson : ""
    readonly property var keys: row ? row.keys : ({})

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
            spacing: Theme.spacing.medium

            // ‹ Accounts, the way back: the page header's back button.
            LogosPageHeader {
                objectName: "lezAccountBack"
                Layout.fillWidth: true
                title: qsTr("Accounts")
                canGoBack: true
                onBackRequested: root.backRequested()
            }

            // Name, kind, balance and Send, centred on the column.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: column.width
                spacing: Theme.spacing.tiny
                RowLayout {
                    // A layout inside a layout fills by default; this one is its content's width.
                    Layout.fillWidth: false
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: column.width
                    spacing: Theme.spacing.small
                    LogosText {
                        objectName: "lezAccountPageName"
                        // Its own width, so the row stays as wide as its content and centres;
                        // a long name elides before it pushes the tag out.
                        Layout.maximumWidth: Math.max(0, column.width - kindTag.implicitWidth - Theme.spacing.small)
                        text: root.row ? (root.row.name || qsTr("Account %1").arg(Format.shortenHead(root.address))) : ""
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        font.pixelSize: Theme.typography.titleText
                        font.weight: Theme.typography.weightBold
                    }
                    LogosText {
                        id: kindTag
                        text: root.isPublic ? qsTr("Public") : qsTr("Private")
                        color: Theme.palette.textSecondary
                        font.weight: Theme.typography.weightBold
                        font.pixelSize: Theme.typography.secondaryText
                    }
                }
                LogosText {
                    objectName: "lezAccountPageBalance"
                    Layout.alignment: Qt.AlignHCenter
                    text: root.row && root.row.balance.length > 0 ? Units.format(root.row.balance) : "—"
                    textFormat: Text.PlainText
                    color: Theme.palette.primary
                    font.pixelSize: Theme.typography.titleText
                }
                // Send, the main action, and the account's own secondary one: one row while they
                // fit, stacked full width on a phone (Send last, where the thumb is).
                LogosButtonRow {
                    objectName: "lezAccountPageActions"
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.spacing.small
                    Layout.bottomMargin: renameButton.named ? 0 : Theme.spacing.large
                    alignment: Qt.AlignHCenter
                    // The page column is at most 560 wide, which the row would take for a phone:
                    // stack only when the two don't fit side by side.
                    stackOnPhone: false
                    // The core adds names and can't change or remove one, and an account's name
                    // is all of its names joined: so a named account can't be renamed from here yet.
                    leftActions: [
                        LogosButton {
                            id: renameButton
                            objectName: "lezAccountPageRename"
                            readonly property bool named: !!root.row && root.row.name.length > 0
                            enabled: !named
                            text: named ? qsTr("Rename") : qsTr("Name")
                            onClicked: root.labelRequested(root.row.accountId, root.isPublic)
                        },
                        // Public only: a private account isn't on chain in the clear.
                        LogosButton {
                            objectName: "lezAccountPageExplorer"
                            visible: root.isPublic
                            text: qsTr("View in explorer")
                            onClicked: root.viewInExplorerRequested(root.address)
                        }
                    ]
                    rightActions: [
                        LogosButton {
                            objectName: "lezAccountPageSend"
                            variant: LogosButton.Variant.Primary
                            text: qsTr("Send")
                            onClicked: root.sendRequested(root.row.accountId, root.isPublic)
                        }
                    ]
                }
                // Why Rename is off, said on the page rather than only in a tooltip.
                LogosText {
                    objectName: "lezAccountPageRenameNote"
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: column.width
                    Layout.topMargin: Theme.spacing.small
                    Layout.bottomMargin: Theme.spacing.large
                    visible: renameButton.named
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("A name can't be changed once it is set, yet.")
                    color: Theme.palette.textTertiary
                    font.pixelSize: Theme.typography.secondaryText
                }
            }

            LogosNotice {
                objectName: "lezAccountPageHot"
                Layout.fillWidth: true
                readonly property var grants: root.row ? root.row.hotGrants : []
                shown: grants.length > 0
                severity: LogosNotice.Warning
                title: qsTr("Hot: a module signs with this account by itself")
                message: qsTr("%1. Revoke it in Settings.").arg(Automation.summary(grants))
            }
            // Public accounts only: asking the chain what a private one holds would tell it whose it is.
            ColumnLayout {
                objectName: "lezAccountPageTokens"
                Layout.fillWidth: true
                Layout.bottomMargin: Theme.spacing.medium
                visible: root.isPublic
                spacing: Theme.spacing.small
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacing.small
                    LogosText {
                        Layout.fillWidth: true
                        text: qsTr("Tokens")
                        font.pixelSize: Theme.typography.titleText
                        font.weight: Theme.typography.weightBold
                    }
                    LogosButton {
                        objectName: "lezAddTokenButton"
                        compact: true
                        text: qsTr("Add token")
                        onClicked: root.addTokenRequested()
                    }
                }
                LogosText {
                    objectName: "lezNoTokens"
                    Layout.fillWidth: true
                    visible: tokenRows.count === 0
                    wrapMode: Text.WordWrap
                    text: qsTr("No other tokens found under this account. If you expect one, add it by its token id.")
                    color: Theme.palette.textSecondary
                    font.pixelSize: Theme.typography.secondaryText
                }
                Repeater {
                    id: tokenRows
                    model: root.row ? root.row.orderedTokens : []
                    TokenRow {
                        required property var modelData
                        objectName: "lezTokenRow"
                        Layout.fillWidth: true
                        token: modelData
                        onSendRequested: root.sendTokenRequested(root.row.accountId, modelData.key)
                    }
                }
            }

            // Receive, public: the address is what gets paid, so it is the code, in full and to copy.
            LogosGroupBox {
                objectName: "lezAccountPageReceivePublic"
                visible: root.isPublic
                title: qsTr("Receive public transfer")
                Layout.fillWidth: true

                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    spacing: Theme.spacing.small
                    LogosText {
                        Layout.fillWidth: true
                        text: qsTr("Share this address to receive public transfers. To bring tokens " + "in from the Blockchain app, deposit to it there.")
                        wrapMode: Text.WordWrap
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }

                    QrCode {
                        objectName: "lezAccountPageQr"
                        Layout.alignment: Qt.AlignHCenter
                        visible: root.isPublic
                        // At most 280, and no wider than the box on a phone.
                        targetSize: Math.min(280, parent.width)
                        text: root.address
                    }
                    LogosText {
                        Layout.topMargin: Theme.spacing.small
                        text: qsTr("Address")
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacing.small
                        LogosSelectableText {
                            objectName: "lezAccountPageAddress"
                            // As wide as the address, so copy sits right after it; wraps when narrower.
                            Layout.fillWidth: true
                            Layout.maximumWidth: Math.ceil(implicitWidth)
                            text: root.address
                            wrapMode: Text.WrapAnywhere
                            font.pixelSize: Theme.typography.secondaryText
                        }
                        LogosCopyButton {
                            id: copyAddressButton
                            Accessible.name: qsTr("Copy address")
                            objectName: "lezAccountPageCopyAddress"
                            value: root.address
                            LogosToolTip {
                                text: qsTr("Copy address")
                                visible: copyAddressButton.hovered
                                delay: 400
                            }
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                    // Until the account's first credit: the key a first transfer must carry.
                    ColumnLayout {
                        objectName: "lezAccountPageInitialKeyBlock"
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.spacing.small
                        visible: d.showInitialKey
                        spacing: Theme.spacing.small
                        LogosText {
                            text: qsTr("Initial key")
                            color: Theme.palette.textSecondary
                            font.pixelSize: Theme.typography.secondaryText
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spacing.small
                            LogosSelectableText {
                                objectName: "lezAccountPageInitialKey"
                                Layout.fillWidth: true
                                Layout.maximumWidth: Math.ceil(implicitWidth)
                                text: d.initialKey.length > 0 ? d.initialKey : "…"
                                wrapMode: Text.WrapAnywhere
                                font.pixelSize: Theme.typography.secondaryText
                            }
                            LogosCopyButton {
                                id: copyInitialKeyButton
                                Accessible.name: qsTr("Copy initial key")
                                objectName: "lezAccountPageCopyInitialKey"
                                visible: d.initialKey.length > 0
                                value: d.initialKey
                                LogosToolTip {
                                    text: qsTr("Copy initial key")
                                    visible: copyInitialKeyButton.hovered
                                    delay: 400
                                }
                            }
                            Item {
                                Layout.fillWidth: true
                            }
                        }
                        LogosText {
                            objectName: "lezAccountPageInitialKeyNote"
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            textFormat: Text.PlainText
                            // The wallet holding an account's key counts it as admitted, so a send
                            // from this wallet's own accounts needs no initial key (LEZ v0.4.1,
                            // wallet account_manager); only another wallet's first send does.
                            text: qsTr("This account hasn't received anything yet. Your other accounts " + "in this wallet can send to it as it is. From anywhere else: " + "bridge in from the Blockchain app, or share this key with a " + "sender using the LEZ command-line wallet (--to-initial-key). " + "After the first transfer, the address is enough.")
                            color: Theme.palette.textTertiary
                            font.pixelSize: Theme.typography.secondaryText
                        }
                    }
                }
            }

            // Receive, private: a private transfer is made out to the keys. No QR: the keys run to
            // about 2,500 characters (mostly the viewing key), past what a QR code holds at
            // medium error correction, and no camera reads a code that dense off a screen.
            LogosGroupBox {
                objectName: "lezAccountPageReceivePrivate"
                visible: !root.isPublic
                title: qsTr("Receive private transfer")
                Layout.fillWidth: true

                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    spacing: Theme.spacing.small
                    LogosText {
                        Layout.fillWidth: true
                        text: qsTr("Share these keys to receive privately. A private transfer is " + "made out to them.")
                        wrapMode: Text.WordWrap
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacing.small
                        LogosText {
                            objectName: "lezAccountPageKeys"
                            Layout.minimumWidth: 0
                            Layout.maximumWidth: Math.ceil(implicitWidth)
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            text: qsTr("Npk %1 · Vpk %2").arg(Format.shortenMiddle(root.keys.nullifier_public_key || "")).arg(Format.shortenMiddle(root.keys.viewing_public_key || ""))
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.typography.secondaryText
                        }
                        LogosCopyButton {
                            id: copyKeysButton
                            Accessible.name: qsTr("Copy keys")
                            objectName: "lezAccountPageCopyKeys"
                            value: root.keysJson
                            LogosToolTip {
                                text: qsTr("Copy keys")
                                visible: copyKeysButton.hovered
                                delay: 400
                            }
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                }
            }

            // A private account's address: the wallet's own name for it. It picks the account to
            // spend from and the one to pay between your accounts, but nobody can pay to it.
            LogosGroupBox {
                objectName: "lezAccountPagePrivateAddress"
                visible: !root.isPublic
                title: qsTr("Address")
                Layout.fillWidth: true

                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    spacing: Theme.spacing.small
                    LogosText {
                        Layout.fillWidth: true
                        text: qsTr("For your own reference and for transfers between your accounts. " + "Nobody can send to it, so there is no point sharing it: to be " + "paid privately, share the keys above.")
                        wrapMode: Text.WordWrap
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }

                    LogosSelectableText {
                        Layout.fillWidth: true
                        text: root.address
                        wrapMode: Text.WrapAnywhere
                        font.pixelSize: Theme.typography.secondaryText
                    }
                }
            }
        }
    }
}
