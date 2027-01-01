import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

// Finds an account in a list: a search, the order and, where the list shows balances, a way to
// hide the empty accounts. It only holds the query: an AccountList applies it.
ColumnLayout {
    id: root

    // Off for a list that shows no balances: no order by balance, no Hide empty.
    property bool withBalances: true
    // The start of its controls' objectNames.
    property string namePrefix: "lezAccount"

    readonly property var query: ({
        text: searchBar.text,
        sort: d.sorts[sortBox.currentIndex].key,
        hideEmpty: hideEmptyBox.checked
    })

    // Shows every account again, in the order chosen.
    function clearFilters() {
        searchBar.text = ""
        hideEmptyBox.checked = false
    }
    function reset() {
        root.clearFilters()
        sortBox.currentIndex = 0
        // A dialog opened again gives focus back to its last field: on a phone, its keyboard too.
        searchBar.textInput.focus = false
    }

    QtObject {
        id: d
        readonly property var sorts: [
            { key: "name", label: qsTr("Name") },
            { key: "wallet", label: qsTr("Wallet order") }
        ].concat(root.withBalances ? [{ key: "balance", label: qsTr("Balance") }] : [])
    }

    spacing: Theme.spacing.small

    LogosSearchBar {
        id: searchBar
        objectName: root.namePrefix + "Search"
        Layout.fillWidth: true
        placeholderText: qsTr("Search by name or address")
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spacing.medium

        LogosComboBox {
            id: sortBox
            objectName: root.namePrefix + "Sort"
            Accessible.name: qsTr("Sort accounts by")
            Layout.fillWidth: true
            Layout.maximumWidth: 180
            model: d.sorts
            textRole: "label"
        }
        LogosCheckbox {
            id: hideEmptyBox
            objectName: root.namePrefix + "HideEmpty"
            visible: root.withBalances
            text: qsTr("Hide empty")
        }
    }
}
