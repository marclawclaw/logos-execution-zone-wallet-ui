pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import "../AccountOrder.js" as AccountOrder

// A column of account rows, searched and sorted by an AccountListBar's query. It sorts and hides
// the rows, not the model: the other lists on the same model keep their order, and a hidden row
// still follows its account. The delegate has accountId and name (and balance, if the query uses
// it), and places itself: visible: accountId in list.ranks; Layout.row: list.ranks[accountId] ?? 0.
GridLayout {
    id: root

    property alias model: repeater.model
    property alias delegate: repeater.delegate
    readonly property alias count: repeater.count
    property var query: AccountOrder.EVERYTHING
    // Ids never filtered out.
    property var alwaysShown: []

    // Each shown account's position, by id. Worked out once for all the changes of a turn:
    // balances arrive one by one, and a new list row by row.
    property var ranks: ({})
    readonly property int shownCount: Object.keys(ranks).length

    // The row of an account, shown or not; a binding looks again when rows come or go.
    function rowFor(accountId) {
        return d.rows().find(row => row.accountId === accountId) ?? null
    }

    QtObject {
        id: d
        property int rowsVersion: 0
        function rows() {
            void d.rowsVersion
            const made = []
            for (let i = 0; i < repeater.count; ++i) {
                const row = repeater.itemAt(i)
                if (row) made.push(row)
            }
            return made
        }
        function rank() {
            // A remote model fills in a row's data after the row: one with no id yet waits.
            root.ranks = AccountOrder.ranks(d.rows().filter(row => row.accountId), root.query, root.alwaysShown)
        }
        function rankLater() { Qt.callLater(d.rank) }
    }
    onQueryChanged: d.rankLater()
    onAlwaysShownChanged: d.rankLater()

    columns: 1
    visible: shownCount > 0

    Repeater {
        id: repeater
        onItemAdded: (index, row) => {
            for (const role of ["accountId", "name", "balance"])
                row[role + "Changed"]?.connect(d.rankLater)
            d.rowsVersion++
            d.rankLater()
        }
        onItemRemoved: {
            d.rowsVersion++
            d.rankLater()
        }
    }
}
