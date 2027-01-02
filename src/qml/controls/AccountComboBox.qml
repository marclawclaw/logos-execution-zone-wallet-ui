pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import "../Base58.js" as Base58
import "../Format.js" as Format
import "../Units.js" as Units

// Picks one of your accounts. Closed: its name and short address. Open: one line per account,
// name, short address and balance; nothing to act on, since picking is the only thing to do
// here (copy and the explorer are on the Accounts tab). An account is picked as soon as there is one, so a form
// never starts on an empty choice: the first, or with preferFunded the one holding the most.
// That pick is made once: a later balance change never moves it, since the person may already
// have filled in the form for the account shown.
LogosComboBox {
    id: root

    // Pick the first account whenever the list fills or changes under an empty choice.
    property bool autoSelectFirst: true
    // Pick the account with the largest balance instead of the first (a form paying from it).
    // Until the first balance is known the first account is shown; the pick is made once the
    // balances have loaded, and then kept.
    property bool preferFunded: false
    // Set while the form using this picker holds input (a recipient, an amount): no automatic
    // pick then, not even the first one by balance.
    property bool keepPick: false
    // Set when the person (or the page that opened the form) chose the account.
    property bool userPicked: false
    onActivated: userPicked = true
    onModelChanged: {
        userPicked = false
        d.settled = false
    }

    QtObject {
        id: d
        // The automatic pick by balance has been made: balance changes leave it alone.
        property bool settled: false
    }

    // The row holding the most, or -1 while no balance is known.
    function fundedIndex() {
        var best = -1, bestBal = ""
        for (var i = 0; i < rowsInfo.count; ++i) {
            var o = rowsInfo.objectAt(i) as AccountInfo
            var b = o ? o.balance : ""
            if (b.length > 0 && (bestBal.length === 0 || Units.compareLepta(b, bestBal) > 0)) { best = i; bestBal = b }
        }
        return best
    }
    function autoPick() {
        if (!autoSelectFirst || count === 0) return
        if (currentIndex < 0) currentIndex = 0
        if (!preferFunded || d.settled || userPicked || keepPick) return
        var i = fundedIndex()
        if (i < 0) return
        d.settled = true
        if (i !== currentIndex) currentIndex = i
    }

    function nameFor(name, accountId) {
        return name && name.length > 0
               ? name : qsTr("Account %1").arg(Format.shortenHead(Base58.encode(accountId || "")))
    }

    // Balance and tokens by account, read from the same model, for "N available" under an amount.
    component AccountInfo: QtObject {
        required property var model
        readonly property string accountId: model.accountId || ""
        readonly property string balance: model.balance || ""
        readonly property var tokens: model.tokens || []
    }
    Instantiator {
        id: rowsInfo
        model: root.model
        delegate: AccountInfo {
            // Only until the pick by balance is made (see autoPick).
            onBalanceChanged: if (!d.settled) Qt.callLater(root.autoPick)
        }
    }
    function infoOf(accountId) {
        for (var i = 0; i < rowsInfo.count; ++i) {
            var o = rowsInfo.objectAt(i) as AccountInfo
            if (o && o.accountId === accountId) return o
        }
        return null
    }
    readonly property AccountInfo currentInfo: { void rowsInfo.count; return currentValue ? infoOf(currentValue) : null }
    readonly property string currentBalance: currentInfo ? currentInfo.balance : ""
    readonly property var currentTokens: currentInfo ? currentInfo.tokens : []

    Component.onCompleted: root.autoPick()

    textRole: "name"
    valueRole: "accountId"
    displayText: currentIndex >= 0 && currentValue
                 ? nameFor(currentText, currentValue) + "  ·  " + Format.shortenMiddle(Base58.encode(currentValue))
                 : ""

    implicitHeight: 40

    onCountChanged: Qt.callLater(root.autoPick)

    // The dropdown at most 300 tall. Not as a sheet: that one has a handle's strip and a bottom
    // margin of its own, which a height of the rows alone would leave no room for the rows in.
    Binding {
        target: root.popupItem
        property: "implicitHeight"
        when: !root.sheet
        value: Math.min(root.popupListView.contentHeight + 2, 300)
    }

    delegate: LogosItemDelegate {
        id: option
        required property int index
        required property var model
        width: root.popupItem ? root.popupItem.availableWidth : root.width
        highlighted: root.highlightedIndex === option.index

        contentItem: RowLayout {
            spacing: Theme.spacing.small
            LogosText {
                Layout.minimumWidth: 0
                Layout.maximumWidth: Math.ceil(implicitWidth)
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: root.nameFor(option.model.name, option.model.accountId)
                textFormat: Text.PlainText
                font.bold: option.index === root.currentIndex
            }
            LogosText {
                text: Format.shortenMiddle(Base58.encode(option.model.accountId || ""))
                textFormat: Text.PlainText
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
            }
            Item { Layout.fillWidth: true }
            LogosText {
                text: option.model.balance && option.model.balance.length > 0
                      ? Units.format(option.model.balance) : "—"
                textFormat: Text.PlainText
                color: Theme.palette.primary
                font.pixelSize: Theme.typography.secondaryText
            }
        }
    }
}
