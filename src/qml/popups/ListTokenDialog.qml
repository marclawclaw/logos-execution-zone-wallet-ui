import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

// Answers another app's lez.tokens.watch request: the person decides whether the wallet goes by the
// symbol and decimals that app gives a token. The chain has neither, and its name proves nothing,
// so the dialog says whose word it is and shows the token's whole id to check.
RequestDialog {
    id: root

    // The requester's own words, shown as its.
    property string purpose: ""
    property string networkName: ""
    // The backend's tokenOffered: { definitionAddress, symbol, decimals, name, replaces }.
    property var token: ({})

    signal agreed()

    readonly property string app: root.requesterName.length > 0 ? root.requesterName : qsTr("An app")
    readonly property var replaces: root.token.replaces ?? ({})

    function retarget(name, purposeText, networkText, offered) {
        root.requesterName = name
        root.purpose = purposeText
        root.networkName = networkText
        root.token = offered
        root.busy = false
        root.errorText = ""
    }

    title: qsTr("List this token?")

    component Field: ColumnLayout {
        id: field
        property string label: ""
        property string value: ""
        Layout.fillWidth: true
        visible: field.value.length > 0
        spacing: Theme.spacing.tiny
        LogosText {
            text: field.label
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
        }
        LogosSelectableText {
            Layout.fillWidth: true
            text: field.value
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.WrapAnywhere
        }
    }

    body: ColumnLayout {
        objectName: "listTokenDialog"
        spacing: Theme.spacing.large

        LogosText {
            objectName: "listTokenPurpose"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: root.purpose.length > 0
            textFormat: Text.PlainText
            text: qsTr("%1 says: %2").arg(root.app).arg(root.purpose)
        }
        LogosText {
            objectName: "listTokenExplanation"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("The wallet will show this token by the symbol and decimals %1 gives, as “Listed by %1”. "
                       + "Agree only if you trust %1: anyone can make a token with the same name.").arg(root.app)
                  + (root.networkName.length > 0 ? " " + qsTr("Network: %1.").arg(root.networkName) : "")
        }
        Field {
            objectName: "listTokenSymbol"
            label: qsTr("Symbol")
            value: root.token.symbol ?? ""
        }
        Field {
            objectName: "listTokenDecimals"
            label: qsTr("Decimals")
            value: root.token.decimals === undefined ? "" : String(root.token.decimals)
        }
        Field {
            objectName: "listTokenMint"
            label: qsTr("Token id")
            value: root.token.definitionAddress ?? ""
        }
        Field {
            objectName: "listTokenName"
            label: qsTr("What the token calls itself on the chain")
            value: root.token.name ?? ""
        }
        LogosText {
            objectName: "listTokenReplaces"
            Layout.fillWidth: true
            visible: root.replaces.symbol !== undefined
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: Theme.palette.warning
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("This token is listed now as %1 with %2 decimals, by %3. That listing would be replaced.")
                      .arg(root.replaces.symbol ?? "").arg(root.replaces.decimals ?? "").arg(root.replaces.addedBy ?? "")
        }
        LogosText {
            Layout.fillWidth: true
            visible: root.errorText.length > 0
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.palette.error
            font.pixelSize: Theme.typography.secondaryText
            text: root.errorText
        }
    }

    rightActions: [
        LogosButton {
            objectName: "listTokenCancel"
            text: qsTr("Cancel")
            enabled: !root.busy
            onClicked: root.close()
        },
        LogosButton {
            objectName: "listTokenConfirm"
            text: root.busy ? qsTr("Listing…") : qsTr("List token")
            enabled: !root.busy
            onClicked: {
                root.busy = true
                root.errorText = ""
                root.agreed()
            }
        }
    ]
}
