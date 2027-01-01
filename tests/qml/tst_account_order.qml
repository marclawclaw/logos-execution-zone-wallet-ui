// Which accounts a list shows and in what order (src/qml/AccountOrder.js). Run as
// tst_select_account_dialog.qml says.
import QtQuick
import QtTest

import "../../src/qml/AccountOrder.js" as AccountOrder

TestCase {
    name: "AccountOrder"

    // Base58: C1nBL5… and DyRkUp…
    readonly property string savings: "a3".repeat(32)
    readonly property string unnamed: "c0".repeat(32)
    readonly property string bills: "17".repeat(32)
    readonly property string anna: "5e".repeat(32)

    readonly property var wallet: [
        { accountId: savings, name: "Savings", balance: "9007199254740992" },
        { accountId: unnamed, name: "", balance: "" },
        { accountId: bills, name: "bills", balance: "0" },
        { accountId: anna, name: "Anna", balance: "9007199254740993" }
    ]

    // The ids shown, first to last.
    function shown(query, alwaysShown) {
        const ranks = AccountOrder.ranks(wallet, Object.assign({ text: "", sort: "wallet", hideEmpty: false }, query),
                                         alwaysShown)
        const ids = []
        for (const id in ranks) ids[ranks[id]] = id
        return ids
    }

    function test_an_unnamed_account_is_shown_by_its_address() {
        compare(AccountOrder.displayName("Savings", savings), "Savings")
        compare(AccountOrder.displayName("", unnamed), "Account DyRk")
    }

    function test_everything_is_the_wallets_list() {
        compare(shown({}), [savings, unnamed, bills, anna])
    }

    function test_search_data() {
        return [
            { tag: "a name, in any case", text: "sAvInG", ids: [savings] },
            { tag: "spaces around it", text: "  bills ", ids: [bills] },
            { tag: "the name shown for an unnamed account", text: "account dy", ids: [unnamed] },
            { tag: "the start of an address", text: "C1nBL5", ids: [savings] },
            { tag: "an address in lower case", text: "c1nbl5", ids: [savings] },
            { tag: "a whole hex id", text: "17".repeat(32), ids: [bills] },
            { tag: "the start of a hex id, in upper case", text: "A3A3A3", ids: [savings] },
            { tag: "only spaces", text: "   ", ids: [savings, unnamed, bills, anna] },
            { tag: "nothing like it", text: "no such account", ids: [] }
        ]
    }
    function test_search(data) {
        compare(shown({ text: data.text }), data.ids)
    }

    function test_by_name_ignores_case_and_puts_unnamed_ones_last() {
        compare(shown({ sort: "name" }), [anna, bills, savings, unnamed])
    }

    // 9007199254740993 and ...992 are the same Number.
    function test_by_balance_is_exact_and_puts_an_unknown_one_last() {
        compare(shown({ sort: "balance" }), [anna, savings, bills, unnamed])
    }

    function test_a_tie_keeps_the_wallets_order() {
        const rows = []
        for (let i = 0; i < 40; ++i)
            rows.push({ accountId: (i + 16).toString(16).repeat(32), name: i < 20 ? "Same" : "", balance: "5" })
        for (const sort of ["name", "balance"]) {
            const ranks = AccountOrder.ranks(rows, { text: "", sort: sort, hideEmpty: false })
            for (let i = 0; i < 40; ++i)
                compare(ranks[rows[i].accountId], i, sort)
        }
    }

    function test_hide_empty_keeps_an_unknown_balance() {
        compare(shown({ hideEmpty: true }), [savings, unnamed, anna])
    }

    function test_search_hide_empty_and_sort_together() {
        compare(shown({ sort: "balance", hideEmpty: true }), [anna, savings, unnamed])
        compare(shown({ text: "bills", hideEmpty: true }), [])
    }

    function test_always_shown_passes_every_filter() {
        compare(shown({ text: "anna", hideEmpty: true }, [bills]), [bills, anna])
    }
}
