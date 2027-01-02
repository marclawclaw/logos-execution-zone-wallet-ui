import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import "../Format.js" as Format

// A labelled id in small text: both ends of it, and a button that copies the whole.
RowLayout {
    id: root

    property string label: ""
    property string value: ""
    property string copyLabel: ""

    spacing: Theme.spacing.small

    LogosText {
        text: root.label
        color: Theme.palette.textSecondary
        font.pixelSize: Theme.typography.secondaryText
    }
    LogosText {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.maximumWidth: Math.ceil(implicitWidth)
        text: Format.shortenMiddle(root.value)
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font.pixelSize: Theme.typography.secondaryText
    }
    LogosCopyButton {
        id: copyButton
        value: root.value
        Accessible.name: root.copyLabel
        LogosToolTip {
            text: root.copyLabel
            visible: copyButton.hovered
            delay: 400
        }
    }
    Item {
        Layout.fillWidth: true
    }
}
