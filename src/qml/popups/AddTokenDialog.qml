import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

// Adds a token by its id, so the wallet looks for it under every public account. What is added
// this way is unverified: an id names one token exactly and says nothing of what it is worth.
LogosDialog {
    id: root

    // While the parent waits for the backend's answer.
    property bool busy: false
    property string errorText: ""
    // No program is known that keeps people's holdings on this network: the person gives it.
    property bool needsProgram: false

    signal addRequested(string mint, string holdingProgram)

    // The backend's tokenAdded code (LEZWalletBackend.rep).
    function answered(code) {
        root.busy = false
        switch (code) {
        case "":
            root.close()
            return
        case "need_program":
            root.needsProgram = true
            root.errorText = ""
            programField.forceActiveFocus()
            return
        case "known":       root.errorText = qsTr("The wallet already looks for this token."); return
        case "bad_mint":    root.errorText = qsTr("That isn't a token id."); return
        case "bad_program": root.errorText = qsTr("That isn't a program id."); return
        case "not_token":   root.errorText = qsTr("That account isn't a token. Paste the token's id, not a holder's address."); return
        default:            root.errorText = qsTr("No such token on this network, or the sequencer didn't answer.")
        }
    }

    modal: true
    dim: true
    title: qsTr("Add token")
    closePolicy: root.busy ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
    anchors.centerIn: parent

    onAboutToShow: {
        mintField.text = ""
        programField.text = ""
        root.busy = false
        root.errorText = ""
        root.needsProgram = false
    }
    onOpened: mintField.forceActiveFocus()

    body: ColumnLayout {
        objectName: "addTokenDialog"
        spacing: Theme.spacing.large

        LogosText {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("Anyone can make a token with any name. Paste the id from a source you trust. "
                       + "The token shows under each public account that holds it, marked Unverified.")
        }
        LogosTextField {
            id: mintField
            objectName: "addTokenMint"
            Layout.fillWidth: true
            enabled: !root.busy
            placeholderText: qsTr("Token id")
            onTextChanged: root.errorText = ""
        }
        LogosText {
            Layout.fillWidth: true
            visible: root.needsProgram
            wrapMode: Text.WordWrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("This network doesn't say which program keeps people's tokens. Give the id of the "
                       + "token's holding program, also called its associated token account (ATA) program.")
        }
        LogosTextField {
            id: programField
            objectName: "addTokenProgram"
            Layout.fillWidth: true
            visible: root.needsProgram
            enabled: !root.busy
            placeholderText: qsTr("Holding program id")
            onTextChanged: root.errorText = ""
        }
        LogosText {
            objectName: "addTokenError"
            Layout.fillWidth: true
            visible: root.errorText.length > 0
            wrapMode: Text.WordWrap
            color: Theme.palette.error
            font.pixelSize: Theme.typography.secondaryText
            text: root.errorText
        }
    }

    rightActions: [
        LogosButton {
            objectName: "addTokenCancel"
            text: qsTr("Cancel")
            enabled: !root.busy
            onClicked: root.close()
        },
        LogosButton {
            objectName: "addTokenConfirm"
            text: root.busy ? qsTr("Adding…") : qsTr("Add")
            enabled: !root.busy && mintField.text.trim().length > 0
                     && (!root.needsProgram || programField.text.trim().length > 0)
            onClicked: {
                root.busy = true
                root.errorText = ""
                root.addRequested(mintField.text.trim(), root.needsProgram ? programField.text.trim() : "")
            }
        }
    ]
}
