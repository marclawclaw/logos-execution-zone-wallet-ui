pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts

import "../Automation.js" as Automation

// Settings, as form fields like Send and Bridge: the wallet's network and file (set when it
// was created, shown so they can be checked), how to use another wallet or network, and the
// Explorer's settings.
ColumnLayout {
    id: root

    property string networkKey: ""
    property string networkName: ""
    property string sequencerAddr: ""
    property string storagePath: ""
    // The deposit channel (64 hex, "" if unknown), and why the last Save of one didn't go through.
    property string channelId: ""
    property string channelSaveError: ""
    // The backend confirmed the last Save: "Saved" shows until the field is edited again.
    property bool channelSaved: false

    // Local / Custom: save this deposit channel for the wallet's sequencer (64 hex, "" clears it).
    signal depositChannelSaveRequested(string channelIdHex)

    QtObject {
        id: d
        // A preset's channel ships with the release; any other sequencer's is the person's to set.
        readonly property bool channelEditable: root.networkKey === "local" || root.networkKey === "custom"
        readonly property string typed: channelField.text.trim()
        readonly property bool typedValid: typed.length === 0 || /^[0-9a-fA-F]{64}$/.test(typed)
        readonly property bool savedShown: root.channelSaved && root.channelSaveError.length === 0
                                           && typed.toLowerCase() === root.channelId
    }

    // The Explorer's: the network indexer it reads from ("" when it runs its own sequencer),
    // its sequencer's config in effect and the default, and how the last save or cache
    // delete went ({ text, isError, savedJson }).
    property string explorerIndexerUrl: ""
    // The LEZ channel the Explorer follows, from the wallet's network (64 hex, "" if unknown).
    property string explorerChannelId: ""
    property string explorerConfigText: ""
    property string explorerDefaultConfig: ""
    property var explorerSettingsReply: ({})

    // What the person let sign by itself, and what is wrong with the record of it ("" for nothing).
    property var automationGrants: []
    property string automationProblem: ""
    signal revokeAutomationRequested(string id)
    signal dismissAutomationRequested(string id)

    signal explorerSaveRequested(string json)
    signal explorerResetCacheRequested()

    spacing: Theme.spacing.large

    // A value to check or copy: the design system's LogosCopyableText, its middle elided to the
    // width it gets (the copy button copies it whole); "Unknown" with nothing to copy.
    component Value: LogosCopyableText {
        id: valueText
        property string value: ""
        Layout.fillWidth: true
        text: valueText.value.length > 0 ? valueMetrics.elidedText : qsTr("Unknown")
        copyText: valueText.value
        showCopyButton: valueText.value.length > 0
        textColor: valueText.value.length > 0 ? Theme.palette.text : Theme.palette.textTertiary
        TextMetrics {
            id: valueMetrics
            font.family: Theme.typography.publicSans
            font.pixelSize: Theme.typography.primaryText
            text: valueText.value
            elide: Text.ElideMiddle
            elideWidth: Math.max(0, valueText.availableWidth - valueText.buttonSize - Theme.spacing.small)
        }
    }

    LogosFormField {
        objectName: "lezSettingsNetwork"
        Layout.fillWidth: true
        label: root.networkName.length ? qsTr("Network: %1").arg(root.networkName) : qsTr("Network")
        help: qsTr("The sequencer this wallet talks to.")
        Value {
            value: root.sequencerAddr
        }
    }

    LogosFormField {
        objectName: "lezSettingsChannel"
        Layout.fillWidth: true
        label: qsTr("Deposit channel")
        help: !d.channelEditable ? qsTr("Where a deposit into this wallet goes on the Logos Blockchain. It comes with the app for %1.").arg(root.networkName.length > 0 ? root.networkName : qsTr("this network"))
            : root.channelId.length > 0 ? qsTr("The channel this sequencer posts to on the Logos Blockchain. Deposits into this wallet go there.")
            : qsTr("The channel this sequencer posts to on the Logos Blockchain. Bridging in is off until it is set.")
        error: !d.typedValid ? qsTr("A channel ID is 64 hex characters.") : root.channelSaveError

        Value {
            visible: !d.channelEditable
            value: root.channelId
        }
        RowLayout {
            Layout.fillWidth: true
            visible: d.channelEditable
            spacing: Theme.spacing.small
            LogosTextField {
                id: channelField
                objectName: "lezSettingsChannelField"
                Layout.fillWidth: true
                text: root.channelId
                placeholderText: qsTr("64 hex characters")
            }
            LogosButton {
                objectName: "lezSettingsChannelSave"
                text: qsTr("Save")
                enabled: d.typedValid && d.typed.toLowerCase() !== root.channelId
                onClicked: root.depositChannelSaveRequested(d.typed)
            }
        }
        LogosText {
            objectName: "lezSettingsChannelSaved"
            visible: d.channelEditable && d.savedShown
            text: qsTr("Saved")
            color: Theme.palette.success
            font.pixelSize: Theme.typography.secondaryText
        }
    }

    LogosFormField {
        objectName: "lezSettingsFile"
        Layout.fillWidth: true
        label: qsTr("Wallet file")
        help: qsTr("Where this wallet is kept on this computer.")
        Value {
            value: root.storagePath
        }
    }

    LogosFormField {
        objectName: "lezSettingsAutomation"
        Layout.fillWidth: true
        label: qsTr("Automatic signing")
        help: root.automationGrants.length > 0
              ? qsTr("Revoking stops what a module does from now on, not what it already sent.")
              : qsTr("No module signs by itself. An app asks for it, and you allow it here.")
        error: root.automationProblem
        ColumnLayout {
            spacing: Theme.spacing.medium
            Repeater {
                model: root.automationGrants
                RowLayout {
                    id: grantRow
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.spacing.small
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacing.tiny
                        LogosText {
                            objectName: "lezAutomationGrant"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: qsTr("%1 with %2, %3").arg(grantRow.modelData.module)
                                                        .arg(Automation.accountOf(grantRow.modelData))
                                                        .arg(Automation.when(grantRow.modelData))
                        }
                        LogosText {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            color: Theme.palette.textSecondary
                            font.pixelSize: Theme.typography.secondaryText
                            text: grantRow.modelData.state === "revoking"
                                  ? qsTr("%1 hasn't confirmed that it stopped. It is asked again until it does, while this app is open.").arg(grantRow.modelData.module)
                                  : grantRow.modelData.state === "ended"
                                  ? qsTr("To renew it, ask again from %1.").arg(grantRow.modelData.requester)
                                  : qsTr("May send: %1").arg(Automation.steps(grantRow.modelData.instructions))
                        }
                    }
                    LogosButton {
                        readonly property bool live: grantRow.modelData.state === "live"
                        objectName: live ? "lezAutomationRevoke" : "lezAutomationDismiss"
                        Layout.alignment: Qt.AlignTop
                        visible: grantRow.modelData.state !== "revoking"
                        compact: true
                        text: live ? qsTr("Revoke") : qsTr("Dismiss")
                        onClicked: live ? root.revokeAutomationRequested(grantRow.modelData.id)
                                        : root.dismissAutomationRequested(grantRow.modelData.id)
                    }
                }
            }
        }
    }

    // No button yet: the wallet core can't close an open wallet, so opening or creating
    // another one from here would fail. Once it can, this becomes a button to the start screen.
    LogosFormField {
        objectName: "lezSettingsSwitch"
        Layout.fillWidth: true
        label: qsTr("Another wallet or network")
        LogosText {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            textFormat: Text.StyledText
            text: qsTr("A wallet stays open until you quit Basecamp. To use another wallet, or " + "a wallet on another network: quit Basecamp, open it again, open LEZ and " + "choose <b>Create new or unlock other wallet</b>.")
        }
    }

    // The Explorer's settings. The form reads its config once, as it is created: so only once
    // there is one to give.
    LogosFormField {
        id: explorerField
        objectName: "lezSettingsExplorer"
        Layout.fillWidth: true
        label: qsTr("Explorer")
        // On a network with a known indexer the Explorer reads from it, and the settings
        // below (its own sequencer) aren't used.
        readonly property string indexer: root.explorerIndexerUrl
        ColumnLayout {
            spacing: Theme.spacing.small
            LogosText {
                Layout.fillWidth: true
                visible: explorerField.indexer.length > 0
                wrapMode: Text.WordWrap
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
                text: qsTr("Reading from this network's indexer:")
            }
            Value {
                visible: explorerField.indexer.length > 0
                value: explorerField.indexer
            }
            LogosText {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
                text: explorerField.indexer.length > 0
                      ? qsTr("Without an indexer the Explorer rebuilds LEZ blocks itself from a Logos "
                             + "Blockchain node, with these settings:")
                      : qsTr("The Explorer rebuilds LEZ blocks from a Logos Blockchain node and the LEZ "
                             + "channel on it. It starts with these settings; Save restarts it.")
            }
            Loader {
                Layout.fillWidth: true
                active: root.explorerDefaultConfig.length > 0
                sourceComponent: ExplorerSettingsForm {
                    configText: root.explorerConfigText
                    defaultConfig: root.explorerDefaultConfig
                    reply: root.explorerSettingsReply
                    channelId: root.explorerChannelId
                    usesIndexer: explorerField.indexer.length > 0
                    onSaveRequested: (json) => root.explorerSaveRequested(json)
                    onResetCacheRequested: root.explorerResetCacheRequested()
                }
            }
        }
    }
}
