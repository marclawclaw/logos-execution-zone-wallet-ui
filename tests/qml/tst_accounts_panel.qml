// The Accounts tab's list (src/qml/views/AccountsPanel.qml): searching, sorting and hiding empty
// accounts, and what stays true under a filter. Run as tst_select_account_dialog.qml says.
import QtQuick
import QtTest

import "../../src/qml/views"

Item {
    id: host
    width: 700
    height: 900

    readonly property string savings: "a3".repeat(32)
    readonly property string rent: "c0".repeat(32)
    readonly property string bills: "17".repeat(32)
    readonly property string hidden: "5e".repeat(32)
    readonly property string gifts: "88".repeat(32)
    readonly property var publicIds: [savings, rent, bills]
    readonly property var privateIds: [hidden, gifts]

    ListModel { id: publicAccounts }
    ListModel { id: privateAccounts }

    Component {
        id: panelComponent
        AccountsPanel {
            publicAccountModel: publicAccounts
            privateAccountModel: privateAccounts
        }
    }

    SignalSpy { id: dismissedSpy; signalName: "dismissAutomationRequested" }

    TestCase {
        id: test
        name: "AccountsPanel"
        when: windowShown

        property var panel: null

        function account(name, accountId, balance, isPublic) {
            return { name: name, accountId: accountId, balance: balance, isPublic: isPublic, keysJson: "" }
        }

        function init() {
            // A binding loop, or two rows in one cell of the grid, is only a warning.
            failOnWarning(/.?/)
            publicAccounts.clear()
            privateAccounts.clear()
            publicAccounts.append(account("Savings", host.savings, "9007199254740992", true))
            publicAccounts.append(account("Rent", host.rent, "9007199254740993", true))
            publicAccounts.append(account("bills", host.bills, "0", true))
            privateAccounts.append(account("Hidden", host.hidden, "", false))
            privateAccounts.append(account("Gifts", host.gifts, "4000000000", false))
            panel = createTemporaryObject(panelComponent, host, { width: 700, height: 900 })
            shows("bills, Rent, Savings", "Gifts, Hidden")
            // The models' own order, so that each test sees its own change.
            item("lezAccountSort").currentIndex = 1
            shows("Savings, Rent, bills", "Hidden, Gifts")
        }

        function item(objectName) {
            const found = findChild(panel, objectName)
            verify(found, objectName)
            return found
        }
        // The names on screen, top to bottom, each row clear of the one above.
        function namesOf(ids) {
            const rows = ids.map(id => panel.rowFor(id)).filter(row => row && row.visible)
            rows.sort((a, b) => a.mapToItem(panel, 0, 0).y - b.mapToItem(panel, 0, 0).y)
            for (let i = 1; i < rows.length; ++i)
                if (rows[i].mapToItem(panel, 0, 0).y < rows[i - 1].mapToItem(panel, 0, rows[i - 1].height).y)
                    return "overlapping rows"
            return rows.map(row => row.name).join(", ")
        }
        function shows(publicNames, privateNames) {
            tryVerify(() => namesOf(host.publicIds) === publicNames, 2000,
                      "public: " + namesOf(host.publicIds) + ", not " + publicNames)
            tryVerify(() => namesOf(host.privateIds) === privateNames, 2000,
                      "private: " + namesOf(host.privateIds) + ", not " + privateNames)
        }
        function search(text) {
            mouseClick(item("lezAccountSearch"))
            for (const key of text) keyClick(key)
        }
        function sortBy(label) {
            const box = item("lezAccountSort")
            mouseClick(box)
            tryVerify(() => box.popupItem.opened)
            const entry = ["Name", "Wallet order", "Balance"].indexOf(label)
            tryVerify(() => box.popupListView.itemAtIndex(entry))
            mouseClick(box.popupListView.itemAtIndex(entry))
            tryVerify(() => !box.popupItem.visible)
            compare(box.displayText, label)
        }

        function test_search_filters_each_section() {
            search("sav")
            shows("Savings", "")
            compare(item("lezNoPrivateMatch").visible, true)
            compare(item("lezNoPrivateMatch").text, "No private accounts match.")
            compare(item("lezNoPublicMatch").visible, false)
        }

        function test_clear_filters_brings_everything_back() {
            mouseClick(item("lezAccountHideEmpty"))
            search("zzz")
            shows("", "")
            sortBy("Name")
            mouseClick(item("lezPublicClearFilters"))
            shows("bills, Rent, Savings", "Gifts, Hidden")
            compare(item("lezAccountSearch").text, "")
            compare(item("lezAccountHideEmpty").checked, false)
            compare(item("lezNoPublicMatch").visible, false)
        }

        function test_sort_by_name_and_back() {
            sortBy("Name")
            shows("bills, Rent, Savings", "Gifts, Hidden")
            sortBy("Wallet order")
            shows("Savings, Rent, bills", "Hidden, Gifts")
        }

        // Savings and Rent are one lepton apart, past what a Number can tell; Hidden's is unknown.
        function test_sort_by_balance() {
            sortBy("Balance")
            shows("Rent, Savings, bills", "Gifts, Hidden")
        }

        function test_hide_empty_keeps_an_unknown_balance() {
            mouseClick(item("lezAccountHideEmpty"))
            shows("Savings, Rent", "Hidden, Gifts")
        }

        function test_a_balance_change_reorders_and_keeps_the_rows() {
            const row = panel.rowFor(host.bills)
            sortBy("Balance")
            publicAccounts.setProperty(2, "balance", "9007199254740994")
            shows("bills, Rent, Savings", "Gifts, Hidden")
            privateAccounts.setProperty(0, "balance", "4000000001")
            shows("bills, Rent, Savings", "Hidden, Gifts")
            compare(panel.rowFor(host.bills), row)
        }

        function test_a_hidden_account_that_gets_a_balance_appears() {
            mouseClick(item("lezAccountHideEmpty"))
            shows("Savings, Rent", "Hidden, Gifts")
            publicAccounts.setProperty(2, "balance", "1")
            shows("Savings, Rent, bills", "Hidden, Gifts")
        }

        function test_a_renamed_account_moves() {
            sortBy("Name")
            publicAccounts.setProperty(0, "name", "Alpha")
            shows("Alpha, bills, Rent", "Gifts, Hidden")
        }

        function test_a_new_account_takes_its_place() {
            sortBy("Name")
            publicAccounts.remove(1)
            shows("bills, Savings", "Gifts, Hidden")
            publicAccounts.append(account("Rent", host.rent, "", true))
            shows("bills, Rent, Savings", "Gifts, Hidden")
        }

        // A remote model makes its rows before it knows what is in them.
        function test_rows_whose_data_comes_later() {
            publicAccounts.clear()
            for (let i = 0; i < 3; ++i) publicAccounts.append(account("", "", "", true))
            compare(item("lezNoPublicMatch").visible, false)
            publicAccounts.set(0, account("Savings", host.savings, "", true))
            publicAccounts.set(1, account("Rent", host.rent, "", true))
            publicAccounts.set(2, account("bills", host.bills, "", true))
            shows("Savings, Rent, bills", "Hidden, Gifts")
        }

        // The open account's page is fed from its row.
        function test_a_filtered_out_account_keeps_its_row() {
            search("rent")
            shows("Rent", "")
            const row = panel.rowFor(host.savings)
            verify(row)
            compare(row.visible, false)
            publicAccounts.setProperty(0, "balance", "7")
            compare(row.balance, "7")
        }

        function test_one_account_has_no_bar_and_no_filter() {
            search("zzz")
            shows("", "")
            privateAccounts.clear()
            publicAccounts.remove(1, 2)
            tryCompare(item("lezAccountListBar"), "visible", false)
            shows("Savings", "")
            privateAccounts.append(account("Gifts", host.gifts, "", false))
            tryCompare(item("lezAccountListBar"), "visible", true)
        }

        function test_a_section_with_no_accounts_says_so_under_a_filter_too() {
            privateAccounts.clear()
            search("sav")
            shows("Savings", "")
            compare(item("lezNoPrivateMatch").visible, false)
            tryVerify(() => findText(panel, "No private accounts yet."))
        }
        function findText(parent, text) {
            if (!parent.visible) return false
            if (parent.text === text) return true
            for (let i = 0; i < parent.children.length; ++i)
                if (findText(parent.children[i], text)) return true
            return false
        }

        function grant(id, account, state, endsSoon) {
            return { id: id, module: "zxmr_module", account: account, name: "Savings", requester: "zxmr_ui",
                     instructions: [], expiresAt: 1806624000, state: state, endsSoon: endsSoon }
        }
        // Hot while a module may sign with it, a revoke not yet confirmed included; no longer once it ended.
        function test_a_granted_account_is_hot_and_names_its_module() {
            const hot = id => findChild(panel.rowFor(id), "lezAccountHot").visible
            const by = id => findChild(panel.rowFor(id), "lezAccountHotBy").text
            compare(hot(host.savings), false)
            panel.automationGrants = [grant("g1", host.savings, "live", false)]
            compare(hot(host.savings), true)
            compare(by(host.savings), "zxmr_module, until " + Qt.formatDate(new Date(1806624000000), "d MMMM yyyy"))
            compare(hot(host.rent), false)
            panel.automationGrants = [grant("g1", host.savings, "revoking", false)]
            compare(by(host.savings), "zxmr_module, revoked, but not confirmed yet")
            panel.automationGrants = [grant("g1", host.savings, "ended", false)]
            compare(hot(host.savings), false)
        }
        function test_an_end_is_said_before_and_after() {
            compare(findChild(panel, "lezAutomationEnd"), null)
            panel.automationGrants = [grant("g1", host.savings, "live", false), grant("g2", host.rent, "revoking", false)]
            compare(findChild(panel, "lezAutomationEnd"), null)
            panel.automationGrants = [grant("g1", host.savings, "live", true)]
            const soon = item("lezAutomationEnd")
            compare(soon.title, "zxmr_module soon stops signing with Savings by itself")
            verify(soon.message.indexOf("ask again from zxmr_ui") > 0, soon.message)
            compare(soon.closable, false)
            panel.automationGrants = [grant("g1", host.savings, "ended", false)]
            const ended = item("lezAutomationEnd")
            compare(ended.title, "zxmr_module no longer signs with Savings by itself")
            dismissedSpy.target = panel
            verify(waitForPolish(host.Window.window))
            mouseClick(ended.closeButtonItem)
            compare(dismissedSpy.count, 1)
            compare(dismissedSpy.signalArguments[0][0], "g1")
        }

        // What the app gets in a 390 px window beside Basecamp's sidebar.
        function test_the_bar_fits_a_phone() {
            panel.width = 290
            const names = ["lezAccountSearch", "lezAccountSort", "lezAccountHideEmpty"]
            tryVerify(() => names.every(name => {
                const control = item(name)
                const left = control.mapToItem(panel, 0, 0).x
                return control.visible && control.width >= 100 && left >= 16 && left + control.width <= 290 - 16
            }))
            const label = item("lezAccountHideEmpty").labelItem
            compare(label.lineCount, 1)
        }
    }
}
