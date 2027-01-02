import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts
import "../Tokens.js" as Tokens

// A token an account holds, on one line: what it goes by, who vouches for it, how much. The amount
// goes under the rest when the line is too narrow, and wraps rather than lose a digit.
LogosItemLayout {
    id: root

    // One entry of the account model's `tokens` role (Tokens.js).
    property var token: null
    property int textSize: Theme.typography.secondaryText

    spacing: Theme.spacing.small
    minimumContentWidth: Math.min(titleRow.implicitWidth, 240)

    ColumnLayout {
        spacing: Theme.spacing.tiny
        RowLayout {
            id: titleRow
            Layout.fillWidth: true
            spacing: Theme.spacing.small
            LogosText {
                objectName: "lezTokenTitle"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: Math.ceil(implicitWidth)
                Layout.maximumWidth: Math.ceil(implicitWidth)
                text: Tokens.title(root.token)
                textFormat: Text.PlainText
                elide: Text.ElideRight
                font.pixelSize: root.textSize
                font.bold: true
            }
            LogosText {
                objectName: "lezTokenStanding"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: Tokens.standing(root.token)
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Tokens.isListed(root.token) ? Theme.palette.textSecondary : Theme.palette.warning
                font.pixelSize: Theme.typography.secondaryText
            }
        }
        LogosText {
            objectName: "lezTokenWhere"
            Layout.fillWidth: true
            visible: text.length > 0
            text: Tokens.whereKept(root.token)
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
        }
    }

    meta: LogosText {
        objectName: "lezTokenAmount"
        Layout.fillWidth: true
        Layout.maximumWidth: Math.ceil(implicitWidth)
        text: root.token ? Tokens.amount(root.token.balance, root.token) : ""
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.palette.primary
        font.pixelSize: root.textSize
    }
}
