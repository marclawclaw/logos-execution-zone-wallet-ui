import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts
import Logos.Icons
import "../AccountOrder.js" as AccountOrder
import "../Automation.js" as Automation
import "../Base58.js" as Base58
import "../Format.js" as Format
import "../Tokens.js" as Tokens
import "../Units.js" as Units

// One account on the Accounts tab, laid out as the Keycard and Signer apps lay out an account
// (accountkit's AccountDetails): a rounded row, the name in bold with the edit pencil beside
// it, then labelled lines in small text with mono values and copy buttons. The balance sits at
// the right, as the Ethereum wallet shows a token's. A private account adds its keys line: the
// pair someone needs to send to it privately.
Rectangle {
    id: root

    property string name: ""
    property string accountId: ""
    property string balance: ""
    property bool isPublic: true
    property string keysJson: ""
    // The grants that let a module sign with it by itself.
    property var hotGrants: []
    // What it holds besides the native token (the account model's `tokens` role).
    property var tokens: []
    signal labelRequested(string accountId, bool isPublic)
    signal viewInExplorerRequested(string accountIdBase58)
    // A click on the row itself (not on one of its buttons): open the account's page.
    signal opened

    readonly property string address: Base58.encode(root.accountId)
    readonly property var keys: {
        try {
            return JSON.parse(root.keysJson || "{}");
        } catch (e) {
            return {};
        }
    }

    readonly property var orderedTokens: Tokens.ordered(root.tokens)
    // The rest is a click away, on the account's page.
    readonly property int tokenLines: 4

    implicitHeight: layout.implicitHeight + 2 * Theme.spacing.small
    radius: Theme.spacing.radiusMedium
    color: rowHover.hovered ? Theme.palette.backgroundTertiary : Theme.palette.backgroundSecondary
    Behavior on color {
        ColorAnimation {
            duration: 120
        }
    }
    HoverHandler {
        id: rowHover
        cursorShape: Qt.PointingHandCursor
    }
    // Under the buttons: they take their own clicks, so only the rest of the row opens it.
    TapHandler {
        onTapped: root.opened()
    }

    RowLayout {
        id: layout
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: Theme.spacing.medium
        anchors.rightMargin: Theme.spacing.medium
        spacing: Theme.spacing.medium

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            spacing: Theme.spacing.tiny

            // The name and the balance on one line; the balance under the name when the name
            // would otherwise be squeezed to "Acc…".
            LogosItemLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing.small
                minimumContentWidth: Math.min(nameRow.implicitWidth, 240)

                RowLayout {
                    id: nameRow
                    spacing: Theme.spacing.small
                    LogosText {
                        id: nameText
                        objectName: "lezAccountName"
                        // Its own width; it elides only when the row truly runs out of room
                        // (a long name), never because a spacer took half of it.
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: Math.ceil(implicitWidth)
                        Layout.maximumWidth: Math.ceil(implicitWidth)
                        text: AccountOrder.displayName(root.name, root.accountId)
                        textFormat: Text.PlainText
                        font.bold: true
                        elide: Text.ElideRight
                        HoverHandler {
                            id: nameHover
                        }
                        LogosToolTip {
                            visible: nameText.truncated && nameHover.hovered
                            text: nameText.text
                        }
                    }
                    // Only an unnamed account: the core adds labels and can't rename or remove
                    // one, so a second save would append a name rather than change it.
                    LogosIconButton {
                        id: editNameButton
                        objectName: "lezEditNameButton"
                        Accessible.name: qsTr("Name this account")
                        visible: !root.name
                        flat: true
                        size: Theme.size.controlXSmall
                        iconSize: Theme.size.iconSmall
                        iconSource: Qt.resolvedUrl("../icons/edit.svg")
                        iconColor: hovered ? Theme.palette.text : Theme.palette.textTertiary
                        onClicked: root.labelRequested(root.accountId, root.isPublic)
                        LogosToolTip {
                            text: qsTr("Name this account")
                            visible: editNameButton.hovered
                            delay: 400
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }

                meta: LogosText {
                    objectName: "lezAccountBalance"
                    text: root.balance.length > 0 ? Units.format(root.balance) : "—"
                    textFormat: Text.PlainText
                    color: Theme.palette.primary
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing.small
                LogosText {
                    text: qsTr("Address")
                    color: Theme.palette.textSecondary
                    font.pixelSize: Theme.typography.secondaryText
                }
                LogosText {
                    objectName: "lezAccountAddress"
                    // Its own width; it elides only when a phone-wide row runs out of room.
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    text: Format.shortenMiddle(root.address)
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    font.pixelSize: Theme.typography.secondaryText
                }
                LogosCopyButton {
                    id: copyAddressButton
                    objectName: "lezAccountCopy"
                    visible: root.address.length > 0
                    value: root.address
                    Accessible.name: qsTr("Copy address")
                    LogosToolTip {
                        text: qsTr("Copy address")
                        visible: copyAddressButton.hovered
                        delay: 400
                    }
                }
                Item {
                    Layout.fillWidth: true
                }
                // Public accounts only: private ones aren't on chain in the clear.
                LogosIconButton {
                    id: viewInExplorerButton
                    objectName: "lezViewAccountInExplorerButton"
                    visible: root.isPublic
                    flat: true
                    size: Theme.size.controlXSmall
                    iconSize: Theme.size.iconSmall
                    iconSource: Qt.resolvedUrl("../icons/explorer.svg")
                    iconColor: hovered ? Theme.palette.text : Theme.palette.textTertiary
                    Accessible.name: qsTr("View in explorer")
                    onClicked: root.viewInExplorerRequested(root.address)
                    LogosToolTip {
                        text: qsTr("View in explorer")
                        visible: viewInExplorerButton.hovered
                        delay: 400
                    }
                }
            }

            Repeater {
                model: root.orderedTokens.slice(0, root.tokenLines)
                TokenLine {
                    required property var modelData
                    objectName: "lezAccountToken"
                    Layout.fillWidth: true
                    token: modelData
                }
            }
            LogosText {
                objectName: "lezAccountMoreTokens"
                visible: root.orderedTokens.length > root.tokenLines
                text: qsTr("and %1 more").arg(root.orderedTokens.length - root.tokenLines)
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
            }

            RowLayout {
                Layout.fillWidth: true
                visible: root.hotGrants.length > 0
                spacing: Theme.spacing.small
                LogosBadge {
                    objectName: "lezAccountHot"
                    Layout.alignment: Qt.AlignTop
                    text: qsTr("Hot")
                    color: Theme.palette.warning
                }
                LogosText {
                    objectName: "lezAccountHotBy"
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    wrapMode: Text.Wrap
                    text: Automation.summary(root.hotGrants)
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.typography.secondaryText
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: !root.isPublic && !!root.keys.nullifier_public_key
                spacing: Theme.spacing.small
                LogosText {
                    text: qsTr("Keys")
                    color: Theme.palette.textSecondary
                    font.pixelSize: Theme.typography.secondaryText
                }
                LogosText {
                    objectName: "lezAccountKeys"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    elide: Text.ElideRight
                    text: qsTr("Npk %1 · Vpk %2").arg(Format.shortenMiddle(root.keys.nullifier_public_key || "")).arg(Format.shortenMiddle(root.keys.viewing_public_key || ""))
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.typography.secondaryText
                }
                LogosCopyButton {
                    id: copyKeysButton
                    objectName: "lezAccountKeysCopy"
                    value: root.keysJson
                    Accessible.name: qsTr("Copy keys")
                    LogosToolTip {
                        text: qsTr("Copy keys: what someone needs to send to this account privately")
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
}
