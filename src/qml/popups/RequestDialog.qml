import QtQuick
import QtQuick.Controls

import Logos.Theme
import Logos.Controls

// A dialog that answers another app's request, which the top view's RequestPrompt opens and closes:
// it declines when the person closes it, and only then.
LogosDialog {
    id: root

    property string requesterName: ""
    // While the answer is on its way.
    property bool busy: false
    property string errorText: ""

    signal declined()

    // Set when the dialog closes because an answer was sent, so closing doesn't also decline.
    property bool answered: false
    // From the start of the close to its end: the slide out of a sheet, the fade of a dialog.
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
    // Centred by the app, LogosDialog doesn't limit its height: a long list would push the buttons out
    // of the window. Left to centre itself, it opens off screen after a phone's sheet (Basecamp 0.4.1).
    height: parent ? Math.min(implicitHeight, parent.height - 2 * Theme.pageMargin(parent.width)) : implicitHeight
    preferredWidth: 440

    onAboutToShow: {
        root.answered = false
        root.closing = false
        root.busy = false
        root.errorText = ""
    }
    // Declined as the close starts (Cancel, Esc, a press outside, a phone's drag), not once it has
    // finished: a newer request that comes meanwhile is not the one declined.
    onAboutToHide: {
        root.closing = true
        if (root.answered) return
        root.answered = true
        root.declined()
    }
    onClosed: root.closing = false
}
