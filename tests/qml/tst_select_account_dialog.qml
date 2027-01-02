// The Choose an account dialog (src/qml/popups/SelectAccountDialog.qml), alone: what it shows for a
// lez.accounts.select request, that nothing is chosen to start with, and what Choose sends.
// Run offscreen, with the design system's modules on the import path:
//   QT_QPA_PLATFORM=offscreen qmltestrunner -import <logos-design-system>/src/qml -input tests/qml
import QtQuick
import QtTest

import "../../src/qml/popups"

Item {
    id: host
    width: 600
    height: 700

    ListModel {
        id: accounts
        ListElement { name: "Savings"; accountId: "abababababababababababababababababababababababababababababababab" }
        ListElement { name: ""; accountId: "0101010101010101010101010101010101010101010101010101010101010101" }
    }

    ListModel {
        id: hidden
        ListElement { name: "Hidden"; accountId: "2222222222222222222222222222222222222222222222222222222222222222" }
    }

    SelectAccountDialog {
        id: dialog
        parent: host
        publicAccountModel: accounts
        requesterName: "zXMR"
        purpose: "Choose the account the curator acts as."
        networkName: "Local network"
    }
    ListModel { id: manyAccounts }
    SignalSpy { id: chosenSpy; target: dialog; signalName: "accountsChosen" }
    SignalSpy { id: declinedSpy; target: dialog; signalName: "declined" }

    TestCase {
        name: "SelectAccountDialog"
        when: windowShown

        function init() {
            dialog.many = false
            dialog.requesterName = "zXMR"
            dialog.purpose = "Choose the account the curator acts as."
            dialog.networkName = "Local network"
            dialog.publicAccountModel = accounts
            dialog.privateAccountModel = null
            dialog.takesPublic = true
            dialog.takesPrivate = false
            chosenSpy.clear()
            declinedSpy.clear()
            dialog.open()
            tryVerify(function () { return dialog.opened })
            // Its rows are laid out just before its first frame.
            verify(waitForPolish(host.Window.window))
        }
        function cleanup() {
            dialog.answered = true
            dialog.close()
            tryVerify(function () { return !dialog.visible })
        }
        function test_title_and_purpose_name_the_requester() {
            compare(dialog.title, "Choose an account for zXMR")
            const purpose = findChild(host.Window.contentItem, "selectAccountPurpose")
            verify(purpose)
            compare(purpose.text, "zXMR says: Choose the account the curator acts as.")
        }

        function test_lists_the_public_accounts_with_none_chosen() {
            compare(dialog.accountCount, 2)
            compare(dialog.chosen.length, 0)
            const first = findChild(host.Window.contentItem, "selectAccountRow0")
            const second = findChild(host.Window.contentItem, "selectAccountRow1")
            verify(first && second)
            compare(first.title, "Savings")
            compare(first.selected, false)
            // An account with no name is shown as the LEZ App shows it, by the head of its address.
            verify(second.title.indexOf("Account ") === 0)
            compare(findChild(host.Window.contentItem, "selectAccountConfirm").enabled, false)
        }

        function item(name) { return findChild(host.Window.contentItem, name) }
        // Every account is listed, and what the app can't use says why once and can't be picked.
        function test_private_accounts_are_listed_apart_and_greyed_when_not_asked_for() {
            dialog.privateAccountModel = hidden
            tryCompare(dialog, "accountCount", 3)
            tryVerify(() => item("selectPrivateAccountRow0").visible)
            compare(item("selectAccountRowTitle").text, "Public")
            compare(item("selectAccountRowReason").visible, false)
            compare(item("selectPrivateAccountRowTitle").text, "Private")
            compare(item("selectPrivateAccountRowReason").text, "zXMR can't act from a private account for this yet.")
            verify(item("selectPrivateAccountRowReason").visible)
            waitForPolish(host.Window.window)
            mouseClick(item("selectPrivateAccountRow0"))
            compare(dialog.chosen.length, 0)
        }
        function test_a_request_that_takes_private_accounts_gets_one() {
            dialog.privateAccountModel = hidden
            dialog.retarget("zXMR", "Redeem.", "Local network", false, false, true)
            tryVerify(() => item("selectPrivateAccountRow0").visible)
            compare(item("selectPrivateAccountRowReason").visible, false)
            compare(item("selectAccountRowReason").text, "zXMR asks for a private account.")
            waitForPolish(host.Window.window)
            mouseClick(item("selectAccountRow0"))
            compare(dialog.chosen.length, 0)
            mouseClick(item("selectPrivateAccountRow0"))
            compare(dialog.chosen, ["22".repeat(32)])
        }

        function test_choose_waits_for_a_pick_and_sends_only_it() {
            const row = findChild(host.Window.contentItem, "selectAccountRow0")
            mouseClick(row)
            compare(dialog.chosen.length, 1)
            compare(row.selected, true)
            const choose = findChild(host.Window.contentItem, "selectAccountConfirm")
            compare(choose.enabled, true)
            mouseClick(choose)
            compare(chosenSpy.count, 1)
            compare(chosenSpy.signalArguments[0][0],
                    JSON.stringify(["abababababababababababababababababababababababababababababababab"]))
            // The parent closes it once the wallet answered; until then it waits.
            compare(dialog.busy, true)
            dialog.finish()
            compare(declinedSpy.count, 0)
        }

        function test_count_one_takes_exactly_one() {
            const a = findChild(host.Window.contentItem, "selectAccountRow0")
            const b = findChild(host.Window.contentItem, "selectAccountRow1")
            mouseClick(a)
            mouseClick(b)
            compare(dialog.chosen.length, 1)
            compare(a.selected, false)
            compare(b.selected, true)
            // Picked again, it is let go: nothing chosen, Choose off.
            mouseClick(b)
            compare(dialog.chosen.length, 0)
            compare(findChild(host.Window.contentItem, "selectAccountConfirm").enabled, false)
        }

        function test_count_many_takes_one_or_more() {
            dialog.many = true
            const a = findChild(host.Window.contentItem, "selectAccountRow0")
            const b = findChild(host.Window.contentItem, "selectAccountRow1")
            mouseClick(a)
            mouseClick(b)
            compare(dialog.chosen.length, 2)
            mouseClick(a)
            compare(dialog.chosen.length, 1)
            compare(b.selected, true)
        }

        // More accounts than the window is high: the list scrolls and the buttons stay in the window.
        function test_many_accounts_scroll_and_choose_stays_in_reach() {
            for (let i = manyAccounts.count; i < 30; ++i)
                manyAccounts.append({ name: "Account number " + i, accountId: (i + 16).toString(16).repeat(32) })
            dialog.publicAccountModel = manyAccounts
            const choose = findChild(host.Window.contentItem, "selectAccountConfirm")
            tryVerify(function () { return dialog.accountCount === 30 })
            tryVerify(function () { return dialog.implicitHeight > host.height })
            verify(dialog.y >= 0)
            verify(choose.mapToItem(host, 0, choose.height).y <= host.height)

            const last = findChild(host.Window.contentItem, "selectAccountRow29")
            const list = dialog.scrollViewItem
            tryVerify(function () {
                mouseWheel(list, list.width / 2, list.height / 2, 0, -1200)
                return last.mapToItem(list, 0, last.height).y <= list.height + 1
            })
            tryCompare(list.contentItem, "moving", false)
            mouseClick(last)
            compare(last.selected, true)
            mouseClick(choose)
            compare(chosenSpy.count, 1)
            compare(chosenSpy.signalArguments[0][0], JSON.stringify([manyAccounts.get(29).accountId]))
        }

        // A sheet on a phone, closed, then opened again in a wider window: back in the middle of it.
        function test_reopened_wide_after_a_phone_sheet_is_in_the_window() {
            dialog.close()
            tryVerify(function () { return !dialog.visible })
            const window = host.Window.window
            const wide = window.width
            window.width = 390
            host.width = 390
            dialog.open()
            tryVerify(function () { return dialog.opened && dialog.sheet })
            dialog.answered = true
            dialog.close()
            tryVerify(function () { return !dialog.visible })
            window.width = 1000
            host.width = 1000
            dialog.open()
            tryVerify(function () { return dialog.opened && !dialog.sheet })
            const choose = findChild(window.contentItem, "selectAccountConfirm")
            const top = dialog.y, bottom = choose.mapToItem(host, 0, choose.height).y
            window.width = wide
            host.width = 600
            verify(top >= 0, "its top at " + top)
            verify(bottom <= host.height, "Choose ends at " + bottom + " of " + host.height)
        }

        function shownRows() {
            const rows = []
            for (let i = 0; i < dialog.accountCount; ++i) {
                const row = findChild(host.Window.contentItem, "selectAccountRow" + i)
                if (row.visible) rows.push(row)
            }
            rows.sort((a, b) => a.y - b.y)
            return rows.map(row => row.title).join(", ")
        }
        function search(text) {
            mouseClick(findChild(host.Window.contentItem, "selectAccountSearch"))
            for (const key of text) keyClick(key)
        }
        function test_search_and_sort_find_an_account() {
            compare(shownRows(), "Savings, Account 4vJ9")
            compare(findChild(host.Window.contentItem, "selectAccountHideEmpty").visible, false)
            const sort = findChild(host.Window.contentItem, "selectAccountSort")
            compare(sort.count, 2)
            search("savi")
            tryVerify(() => shownRows() === "Savings")
            search("zz")
            tryVerify(() => shownRows() === "")
            compare(findChild(host.Window.contentItem, "selectAccountNoMatch").visible, true)
            // How many accounts there are is not what the search found.
            compare(dialog.accountCount, 2)
        }

        // A wallet made for testing holds dozens of accounts with no name.
        function test_named_accounts_come_first() {
            manyAccounts.clear()
            manyAccounts.append({ name: "", accountId: "01".repeat(32) })
            manyAccounts.append({ name: "User", accountId: "22".repeat(32) })
            manyAccounts.append({ name: "Curator", accountId: "33".repeat(32) })
            dialog.publicAccountModel = manyAccounts
            tryVerify(() => shownRows() === "Curator, User, Account 4vJ9")
            findChild(host.Window.contentItem, "selectAccountSort").currentIndex = 1
            tryVerify(() => shownRows() === "Account 4vJ9, User, Curator")
            manyAccounts.clear()
        }

        // Choose never sends an account that is out of sight.
        function test_a_chosen_account_stays_in_sight() {
            mouseClick(findChild(host.Window.contentItem, "selectAccountRow0"))
            search("account")
            tryVerify(() => shownRows() === "Savings, Account 4vJ9")
            search("zzz")
            tryVerify(() => shownRows() === "Savings")
            compare(findChild(host.Window.contentItem, "selectAccountNoMatch").visible, false)
        }

        function test_opened_again_it_shows_every_account() {
            findChild(host.Window.contentItem, "selectAccountSort").currentIndex = 1
            search("savi")
            tryVerify(() => shownRows() === "Savings")
            dialog.close()
            tryVerify(() => !dialog.visible)
            dialog.open()
            tryVerify(() => shownRows() === "Savings, Account 4vJ9")
            compare(findChild(host.Window.contentItem, "selectAccountSearch").text, "")
        }

        function test_a_newer_request_shows_every_account() {
            findChild(host.Window.contentItem, "selectAccountSort").currentIndex = 1
            search("savi")
            tryVerify(() => shownRows() === "Savings")
            dialog.retarget("another_app", "Other words.", "Local network", false, true, false)
            tryVerify(() => shownRows() === "Savings, Account 4vJ9")
            compare(findChild(host.Window.contentItem, "selectAccountSearch").text, "")
        }

        // On a phone it would bring the keyboard up over the list.
        function test_the_search_waits_to_be_pressed() {
            const field = findChild(host.Window.contentItem, "selectAccountSearch").textInput
            compare(field.activeFocus, false)
            search("s")
            compare(field.activeFocus, true)
            dialog.close()
            tryVerify(() => !dialog.visible)
            dialog.open()
            tryVerify(() => dialog.opened)
            compare(field.activeFocus, false)
        }

        function test_one_account_has_no_search() {
            manyAccounts.clear()
            manyAccounts.append({ name: "Only", accountId: "22".repeat(32) })
            dialog.publicAccountModel = manyAccounts
            tryVerify(() => shownRows() === "Only")
            compare(findChild(host.Window.contentItem, "selectAccountSearch").visible, false)
            manyAccounts.clear()
        }

        function test_cancel_declines() {
            mouseClick(findChild(host.Window.contentItem, "selectAccountCancel"))
            tryCompare(declinedSpy, "count", 1)
            compare(chosenSpy.count, 0)
        }

        function test_a_newer_request_drops_what_was_picked() {
            mouseClick(findChild(host.Window.contentItem, "selectAccountRow0"))
            compare(dialog.chosen.length, 1)
            dialog.retarget("another_app", "Other words.", "Local network", false, true, false)
            compare(dialog.chosen.length, 0)
            compare(dialog.title, "Choose an account for another_app")
            compare(findChild(host.Window.contentItem, "selectAccountConfirm").enabled, false)
        }
    }
}
