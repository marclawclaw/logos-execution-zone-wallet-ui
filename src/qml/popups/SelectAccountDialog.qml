pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

import "../controls"
import "../AccountOrder.js" as AccountOrder
import "../Base58.js" as Base58
import "../Format.js" as Format

// Answers another app's lez.accounts.select request (LIP 601): the person chooses which of their
// accounts the app may name. The wallet hands back only the accounts picked, each with its
// address and its name here; the app learns nothing about the others, not even how many there
// are. Nothing is chosen until the person picks: Choose stays off until one is (with count
// "many", at least one). Accounts of a kind the app can't use are listed too, greyed out, so that
// nobody looks for one that isn't there.
RequestDialog {
    id: root

    // The requester's own words, shown as its.
    property string purpose: ""
    // The network the request names, as the wallet calls it: "Local network".
    property string networkName: ""
    // count: "many": any number, at least one. Otherwise exactly one.
    property bool many: false
    // The kinds the request takes.
    property bool takesPublic: true
    property bool takesPrivate: false
    property var publicAccountModel: null
    property var privateAccountModel: null
    // The ids (hex) picked, in the order they were picked.
    property var chosen: []

    signal accountsChosen(string accountIdsJson)

    // A newer request took this dialog's place while it was open: it answers that one now. What
    // was picked for the older one is dropped, so an account picked for one app never answers another.
    function retarget(name, purposeText, networkText, manyAccounts, publicKind, privateKind) {
        root.requesterName = name
        root.purpose = purposeText
        root.networkName = networkText
        root.many = manyAccounts
        root.takesPublic = publicKind
        root.takesPrivate = privateKind
        root.chosen = []
        listBar.reset()
        root.busy = false
        root.errorText = ""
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

    readonly property int accountCount: publicRows.count + privateRows.count
    // The app, as a sentence starts with it.
    readonly property string app: root.requesterName.length > 0 ? root.requesterName : qsTr("The app")

    component Accounts: ColumnLayout {
        id: kind
        property alias model: list.model
        readonly property alias count: list.count
        readonly property alias shownCount: list.shownCount
        required property string title
        required property string rowName
        // The app can use this kind; else the reason stands once under the title.
        required property bool taken
        required property string reason

        Layout.fillWidth: true
        visible: list.shownCount > 0
        spacing: Theme.spacing.tiny

        LogosText {
            objectName: kind.rowName + "Title"
            text: kind.title
            font.weight: Theme.typography.weightMedium
        }
        LogosText {
            objectName: kind.rowName + "Reason"
            Layout.fillWidth: true
            visible: !kind.taken
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: kind.reason
        }
        AccountList {
            id: list
            Layout.fillWidth: true
            rowSpacing: 0
            query: root.accountCount > 1 ? listBar.query : AccountOrder.EVERYTHING
            // Choose never sends an account the person can't see.
            alwaysShown: root.chosen

            delegate: LogosListRow {
                id: row
                required property int index
                required property string name
                required property string accountId
                objectName: kind.rowName + row.index
                visible: row.accountId in list.ranks
                Layout.row: list.ranks[row.accountId] ?? 0
                Layout.column: 0
                Layout.fillWidth: true
                enabled: kind.taken && !root.busy
                opacity: kind.taken ? 1 : 0.5
                title: AccountOrder.displayName(row.name, row.accountId)
                subtitle: Format.shortenMiddle(Base58.encode(row.accountId), 8, 6)
                subtitleElide: Text.ElideMiddle
                selected: root.isChosen(row.accountId)
                value: row.selected ? qsTr("Chosen") : ""
                onClicked: root.toggle(row.accountId)
            }
        }
    }

    title: root.requesterName.length > 0
           ? qsTr("Choose an account for %1").arg(root.requesterName)
           : qsTr("Choose an account")

    onAboutToShow: {
        root.chosen = []
        listBar.reset()
    }

    body: ColumnLayout {
        objectName: "selectAccountDialog"
        spacing: Theme.spacing.large

        LogosText {
            Layout.fillWidth: true
            objectName: "selectAccountPurpose"
            wrapMode: Text.WordWrap
            visible: root.purpose.length > 0
            textFormat: Text.PlainText
            text: qsTr("%1 says: %2").arg(root.app).arg(root.purpose)
        }

        LogosText {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: (root.many ? qsTr("Choose the accounts it may use.") : qsTr("Choose the account it may use."))
                  + " " + qsTr("It will see the name and address of what you choose, and nothing about your other accounts.")
                  + (root.networkName.length > 0 ? " " + qsTr("%1.").arg(root.networkName) : "")
        }

        AccountListBar {
            id: listBar
            Layout.fillWidth: true
            visible: root.accountCount > 1
            withBalances: false
            namePrefix: "selectAccount"
        }

        Accounts {
            id: publicRows
            model: root.publicAccountModel
            title: qsTr("Public")
            rowName: "selectAccountRow"
            taken: root.takesPublic
            reason: qsTr("%1 asks for a private account.").arg(root.app)
        }
        Accounts {
            id: privateRows
            model: root.privateAccountModel
            title: qsTr("Private")
            rowName: "selectPrivateAccountRow"
            taken: root.takesPrivate
            reason: qsTr("%1 can't act from a private account for this yet.").arg(root.app)
        }

        LogosText {
            objectName: "selectAccountNoMatch"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: root.accountCount > 1 && publicRows.shownCount + privateRows.shownCount === 0 && AccountOrder.isFiltering(listBar.query)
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
            text: qsTr("This wallet has no account yet. Create one on the Accounts tab, then try again.")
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
