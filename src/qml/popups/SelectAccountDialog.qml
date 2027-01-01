import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

import "../controls"
import "../AccountOrder.js" as AccountOrder
import "../Base58.js" as Base58
import "../Format.js" as Format

// Answers another app's lez.accounts.select request (LIP 601): the person chooses which of their
// public accounts the app may name. The wallet hands back only the accounts picked, each with its
// address and its name here; the app learns nothing about the others, not even how many there
// are. Nothing is chosen until the person picks: Choose stays off until one is (with count
// "many", at least one).
LogosDialog {
    id: root

    // Set by the parent right before open().
    property string requesterName: ""
    // The requester's own words, shown as its.
    property string purpose: ""
    // The network the request names, as the wallet calls it.
    property string networkName: ""
    // count: "many": any number, at least one. Otherwise exactly one.
    property bool many: false
    property var publicAccountModel: null
    // While the parent builds the answer.
    property bool busy: false
    property string errorText: ""
    // The ids (hex) picked, in the order they were picked.
    property var chosen: []

    signal accountsChosen(string accountIdsJson)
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

    // A newer request took this dialog's place while it was open: it answers that one now. What
    // was picked for the older one is dropped, so an account picked for one app never answers another.
    function retarget(name, purposeText, networkText, manyAccounts) {
        root.requesterName = name
        root.purpose = purposeText
        root.networkName = networkText
        root.many = manyAccounts
        root.chosen = []
        listBar.reset()
        root.busy = false
        root.errorText = ""
    }

    function fail(message) {
        root.busy = false
        root.errorText = message
    }

    function isChosen(accountId) {
        return root.chosen.indexOf(accountId) >= 0
    }
    function toggle(accountId) {
        if (root.busy) return
        root.errorText = ""
        if (!root.many) {
            root.chosen = root.isChosen(accountId) ? [] : [accountId]
            return
        }
        root.chosen = root.isChosen(accountId)
                      ? root.chosen.filter(function (id) { return id !== accountId })
                      : root.chosen.concat([accountId])
    }

    readonly property int accountCount: rows.count

    modal: true
    dim: true
    closePolicy: root.busy ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
    anchors.centerIn: parent
    // Centred by the app, LogosDialog doesn't limit its height: a long list would push Choose out of
    // the window. Left to centre itself, it opens off screen after a phone's sheet (Basecamp 0.4.1).
    height: parent ? Math.min(implicitHeight, parent.height - 2 * Theme.pageMargin(parent.width)) : implicitHeight
    preferredWidth: 440
    title: root.requesterName.length > 0
           ? qsTr("Choose an account for %1").arg(root.requesterName)
           : qsTr("Choose an account")

    onAboutToShow: {
        root.answered = false
        root.closing = false
        root.busy = false
        root.errorText = ""
        root.chosen = []
        listBar.reset()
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

    body: ColumnLayout {
        objectName: "selectAccountDialog"
        spacing: Theme.spacing.large

        LogosText {
            Layout.fillWidth: true
            objectName: "selectAccountPurpose"
            wrapMode: Text.WordWrap
            visible: root.purpose.length > 0
            textFormat: Text.PlainText
            text: root.requesterName.length > 0
                  ? qsTr("%1 says: %2").arg(root.requesterName).arg(root.purpose)
                  : qsTr("The app says: %1").arg(root.purpose)
        }

        LogosText {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: (root.many ? qsTr("Choose the accounts it may use.") : qsTr("Choose the account it may use."))
                  + " " + qsTr("It will see the name and address of what you choose, and nothing about your other accounts.")
                  + (root.networkName.length > 0 ? " " + qsTr("Network: %1.").arg(root.networkName) : "")
        }

        AccountListBar {
            id: listBar
            Layout.fillWidth: true
            visible: root.accountCount > 1
            withBalances: false
            namePrefix: "selectAccount"
        }

        AccountList {
            id: rows
            Layout.fillWidth: true
            rowSpacing: 0
            model: root.publicAccountModel
            query: root.accountCount > 1 ? listBar.query : AccountOrder.EVERYTHING
            // Choose never sends an account the person can't see.
            alwaysShown: root.chosen

            delegate: LogosListRow {
                id: row
                required property int index
                required property string name
                required property string accountId
                objectName: "selectAccountRow" + row.index
                visible: row.accountId in rows.ranks
                Layout.row: rows.ranks[row.accountId] ?? 0
                Layout.column: 0
                Layout.fillWidth: true
                enabled: !root.busy
                title: AccountOrder.displayName(row.name, row.accountId)
                subtitle: Format.shortenMiddle(Base58.encode(row.accountId), 8, 6)
                subtitleElide: Text.ElideMiddle
                selected: root.isChosen(row.accountId)
                value: row.selected ? qsTr("Chosen") : ""
                onClicked: root.toggle(row.accountId)
            }
        }

        LogosText {
            objectName: "selectAccountNoMatch"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: root.accountCount > 1 && rows.shownCount === 0 && AccountOrder.isFiltering(listBar.query)
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("No accounts match.")
        }

        LogosText {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: root.accountCount === 0
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("This wallet has no public account yet. Create one on the Accounts tab, then try again.")
        }

        LogosSelectableText {
            Layout.fillWidth: true
            wrapMode: TextEdit.WordWrap
            font.pixelSize: Theme.typography.secondaryText
            color: Theme.palette.error
            visible: root.errorText.length > 0
            text: root.errorText
        }
    }

    rightActions: [
        LogosButton {
            objectName: "selectAccountCancel"
            text: qsTr("Cancel")
            enabled: !root.busy
            onClicked: root.close()
        },
        LogosButton {
            objectName: "selectAccountConfirm"
            text: root.busy ? qsTr("Choosing…") : qsTr("Choose")
            enabled: !root.busy && root.chosen.length > 0
            onClicked: {
                root.busy = true
                root.errorText = ""
                root.accountsChosen(JSON.stringify(root.chosen))
            }
        }
    ]
}
