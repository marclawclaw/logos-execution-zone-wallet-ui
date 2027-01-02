import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

import "../controls"
import "../AccountOrder.js" as AccountOrder
import "../Automation.js" as Automation
import "../Base58.js" as Base58
import "../Format.js" as Format
import "../Units.js" as Units

// Another app's lez.accounts.automate request: the person lets a module sign some steps of one
// program with one public account, by itself, until an end they see here. What is granted is what
// this sheet shows. The risk is part of the footer, right above the buttons, so it stays in sight
// when the rest scrolls.
LogosDialog {
    id: root

    // Set by the parent right before open().
    property string requesterName: ""
    // {purpose, module, account (hex), program (hex), instructions}
    property var asked: ({})
    property var publicAccountModel: null
    // The backend's automationGrants.
    property var grants: []
    // Allowed, and waiting for the module to take it.
    property bool busy: false
    property string errorText: ""
    // The end offered, fixed as the sheet opens: seconds since the epoch.
    property real offeredEnd: 0
    property bool noEnd: false

    readonly property string moduleName: root.asked.module ?? ""
    // The permission this one takes the place of: the module holds one an account.
    readonly property var replaced: root.grants.find(g => g.state === "live" && g.module === root.asked.module
                                                         && g.account === root.asked.account) ?? null
    // Not yet while the sheet has just opened: a click meant for what was there before is no answer to it.
    property bool ready: false
    property int readyAfter: 800
    Timer {
        interval: root.readyAfter
        running: root.opened && !root.ready
        onTriggered: root.ready = true
    }
    readonly property string appName: root.requesterName.length > 0 ? root.requesterName : qsTr("The app")
    // The account's row, once the wallet has listed it: nothing is allowed for one not shown.
    readonly property var account: accounts.rowFor(root.asked.account ?? "")

    // expiresAt: seconds since the epoch, 0 for no end date.
    signal allowed(real expiresAt)
    signal declined()

    // Set when the dialog closes because it was answered, so closing doesn't also decline.
    property bool answered: false
    property bool closing: false

    function finish() {
        root.answered = true
        root.busy = false
        root.close()
    }

    function fail(message) {
        root.busy = false
        root.errorText = message
    }

    modal: true
    dim: true
    closePolicy: root.busy ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
    anchors.centerIn: parent
    // As SelectAccountDialog.
    height: parent ? Math.min(implicitHeight, parent.height - 2 * Theme.pageMargin(parent.width)) : implicitHeight
    preferredWidth: 480
    title: qsTr("Let %1 sign by itself?").arg(root.moduleName)

    onAboutToShow: {
        root.answered = false
        root.closing = false
        root.busy = false
        root.errorText = ""
        root.ready = false
        root.offeredEnd = Math.floor(Date.now() / 1000) + 90 * 24 * 60 * 60
        root.noEnd = false
    }
    onAboutToHide: {
        root.closing = true
        if (root.answered) return
        root.answered = true
        root.declined()
    }
    onClosed: root.closing = false

    component Label: LogosText {
        Layout.alignment: Qt.AlignTop
        color: Theme.palette.textSecondary
        font.pixelSize: Theme.typography.secondaryText
    }
    component Value: LogosText {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        font.pixelSize: Theme.typography.secondaryText
    }

    body: ColumnLayout {
        objectName: "automateAccountDialog"
        spacing: Theme.spacing.large

        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: Theme.spacing.medium
            rowSpacing: Theme.spacing.small

            Label { text: qsTr("Asked by") }
            Value { objectName: "automateRequester"; text: root.appName }

            Label { text: qsTr("Would sign") }
            Value { objectName: "automateModule"; text: root.moduleName }

            Label { text: qsTr("Account") }
            AccountList {
                id: accounts
                Layout.fillWidth: true
                model: root.publicAccountModel
                delegate: ColumnLayout {
                    id: row
                    required property string name
                    required property string accountId
                    required property string balance
                    visible: row.accountId === root.asked.account
                    spacing: Theme.spacing.tiny
                    Value {
                        objectName: "automateAccountName"
                        text: AccountOrder.displayName(row.name, row.accountId)
                        font.bold: true
                    }
                    Value {
                        objectName: "automateAccountDetails"
                        text: qsTr("%1 · %2").arg(Format.shortenMiddle(Base58.encode(row.accountId), 8, 6))
                                             .arg(row.balance.length > 0 ? Units.format(row.balance) : "—")
                    }
                }
            }

            Label { text: qsTr("May send") }
            Value { objectName: "automateSteps"; text: Automation.steps(root.asked.instructions ?? []) }

            Label { text: qsTr("To program") }
            LogosSelectableText {
                objectName: "automateProgram"
                Layout.fillWidth: true
                wrapMode: TextEdit.WrapAnywhere
                font.pixelSize: Theme.typography.secondaryText
                text: root.asked.program ?? ""
            }
        }

        LogosText {
            objectName: "automatePurpose"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: qsTr("%1 says: %2").arg(root.appName).arg(root.asked.purpose ?? "")
        }

        LogosText {
            objectName: "automateReplaces"
            Layout.fillWidth: true
            visible: root.replaced !== null
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: root.replaced === null ? "" : qsTr("This replaces what you allow %1 with this account now: %2, %3.")
                                                    .arg(root.moduleName).arg(Automation.steps(root.replaced.instructions))
                                                    .arg(Automation.when(root.replaced))
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Label { text: qsTr("How long") }
            LogosRadioButton {
                objectName: "automate90Days"
                text: qsTr("90 days (ends %1)").arg(Automation.dateOf(root.offeredEnd))
                checked: !root.noEnd
                enabled: !root.busy
                onClicked: root.noEnd = false
            }
            LogosRadioButton {
                objectName: "automateNoEnd"
                text: qsTr("No end date")
                checked: root.noEnd
                enabled: !root.busy
                onClicked: root.noEnd = true
            }
        }
    }

    footer: Control {
        padding: Theme.spacing.large
        topPadding: Theme.spacing.medium
        contentItem: ColumnLayout {
            spacing: Theme.spacing.medium

            LogosSelectableText {
                objectName: "automateError"
                Layout.fillWidth: true
                wrapMode: TextEdit.WordWrap
                font.pixelSize: Theme.typography.secondaryText
                color: Theme.palette.error
                visible: root.errorText.length > 0
                text: root.errorText
            }

            LogosNotice {
                objectName: "automateRisk"
                Layout.fillWidth: true
                severity: LogosNotice.Warning
                title: qsTr("While this lasts, %1 signs with this account without asking you, and pays the fees from it.")
                       .arg(root.moduleName)
                message: qsTr("The LEZ wallet can't hold the module to these limits yet: the module keeps to them itself. "
                              + "Allow it only for a module you trust.")
            }

            LogosButtonRow {
                Layout.fillWidth: true
                leftActions: [
                    LogosButton {
                        objectName: "automateDecline"
                        text: qsTr("Decline")
                        enabled: !root.busy
                        onClicked: root.close()
                    }
                ]
                rightActions: [
                    LogosButton {
                        objectName: "automateAllow"
                        text: root.busy ? qsTr("Waiting for the module…") : qsTr("Allow, and mark the account hot")
                        enabled: root.ready && !root.busy && root.account !== null
                        onClicked: {
                            root.busy = true
                            root.errorText = ""
                            root.allowed(root.noEnd ? 0 : root.offeredEnd)
                        }
                    }
                ]
            }
        }
    }
}
