import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import "../Tokens.js" as Tokens

// A token an account holds, in full, on the account's page: its line, the name it gives itself (a
// claim, so quoted), and the ids that tell it apart from any other token of that name.
Rectangle {
    id: root

    property var token: null

    signal sendRequested

    implicitHeight: layout.implicitHeight + 2 * Theme.spacing.small
    radius: Theme.spacing.radiusMedium
    color: Theme.palette.backgroundSecondary

    ColumnLayout {
        id: layout
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: Theme.spacing.medium
        anchors.rightMargin: Theme.spacing.medium
        spacing: Theme.spacing.tiny

        TokenLine {
            Layout.fillWidth: true
            token: root.token
            textSize: Theme.typography.primaryText
        }
        LogosText {
            objectName: "lezTokenName"
            Layout.fillWidth: true
            visible: !!root.token && root.token.name.length > 0
            text: root.token ? qsTr("Calls itself “%1”").arg(root.token.name) : ""
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
        }
        ShortId {
            objectName: "lezTokenMint"
            Layout.fillWidth: true
            label: qsTr("Token id")
            value: root.token ? root.token.definitionAddress : ""
            copyLabel: qsTr("Copy token id")
        }
        ShortId {
            objectName: "lezTokenProgram"
            Layout.fillWidth: true
            label: qsTr("Token program")
            value: root.token ? root.token.programAddress : ""
            copyLabel: qsTr("Copy token program")
        }
        LogosButton {
            objectName: "lezTokenSend"
            Layout.alignment: Qt.AlignRight
            compact: true
            text: qsTr("Send")
            enabled: !!root.token && root.token.balance !== "0"
            onClicked: root.sendRequested()
        }
    }
}
