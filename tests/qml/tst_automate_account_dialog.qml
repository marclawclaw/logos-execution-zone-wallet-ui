// The sheet for a lez.accounts.automate request (src/qml/popups/AutomateAccountDialog.qml), alone:
// what it says before the person allows a module to sign by itself, and what Allow and Decline send.
// Run as tst_select_account_dialog.qml says.
import QtQuick
import QtTest

import "../../src/qml/popups"

Item {
    id: host
    width: 700
    height: 900

    readonly property string savings: "ab".repeat(32)

    ListModel {
        id: accounts
        ListElement { name: "Rent"; accountId: "0101010101010101010101010101010101010101010101010101010101010101"; balance: "1000000000" }
        ListElement { name: "Savings"; accountId: "abababababababababababababababababababababababababababababababab"; balance: "2500000000" }
    }
    ListModel { id: noAccounts }

    AutomateAccountDialog {
        id: dialog
        parent: host
        readyAfter: 1
    }
    SignalSpy { id: allowedSpy; target: dialog; signalName: "allowed" }
    SignalSpy { id: declinedSpy; target: dialog; signalName: "declined" }

    TestCase {
        name: "AutomateAccountDialog"
        when: windowShown

        function init() {
            failOnWarning(/.?/)
            host.width = 700
            host.height = 900
            dialog.publicAccountModel = accounts
            dialog.requesterName = "zxmr_ui"
            dialog.asked = { purpose: "Register <b>key images</b> on time.", module: "zxmr_module",
                             account: host.savings, program: "0c".repeat(32),
                             instructions: ["register_deposit_key_image", "open_justification"] }
            allowedSpy.clear()
            declinedSpy.clear()
            open()
        }
        function open() {
            dialog.open()
            tryVerify(() => dialog.opened)
            tryVerify(() => dialog.ready)
            verify(waitForPolish(host.Window.window))
        }
        function cleanup() {
            dialog.finish()
            tryVerify(() => !dialog.visible)
        }
        function item(name) {
            const found = findChild(host.Window.contentItem, name)
            verify(found, name)
            return found
        }
        function textOf(name) { return item(name).text }
        function daysFromNow(days) { return Date.now() / 1000 + days * 24 * 60 * 60 }

        function test_it_says_who_asks_who_signs_and_what() {
            compare(dialog.title, "Let zxmr_module sign by itself?")
            compare(textOf("automateRequester"), "zxmr_ui")
            compare(textOf("automateModule"), "zxmr_module")
            tryVerify(() => dialog.account !== null)
            compare(findChild(dialog.account, "automateAccountName").text, "Savings")
            const details = findChild(dialog.account, "automateAccountDetails").text
            verify(details.indexOf("CZ8YUVdk…") === 0, details)
            verify(details.indexOf("2.5") > 0, details)
            compare(textOf("automateSteps"), "register deposit key image, open justification")
            compare(textOf("automateProgram"), "0c".repeat(32))
            // The requester's own words, and only as text.
            compare(textOf("automatePurpose"), "zxmr_ui says: Register <b>key images</b> on time.")
            compare(item("automatePurpose").textFormat, Text.PlainText)
        }

        function test_allow_sends_the_end_it_shows() {
            const end = dialog.offeredEnd
            verify(Math.abs(end - daysFromNow(90)) < 60)
            compare(textOf("automate90Days"),
                    "90 days (ends " + Qt.formatDate(new Date(end * 1000), "d MMMM yyyy") + ")")
            compare(item("automate90Days").checked, true)
            compare(textOf("automateAllow"), "Allow, and mark the account hot")
            mouseClick(item("automateAllow"))
            compare(allowedSpy.count, 1)
            compare(allowedSpy.signalArguments[0][0], end)
            // It waits for the module: neither button answers again, and it can't be closed.
            compare(item("automateAllow").enabled, false)
            compare(item("automateDecline").enabled, false)
            keyClick(Qt.Key_Escape)
            compare(dialog.opened, true)
            dialog.finish()
            compare(declinedSpy.count, 0)
        }

        function test_no_end_date_is_sent_as_none() {
            mouseClick(item("automateNoEnd"))
            compare(item("automate90Days").checked, false)
            mouseClick(item("automateAllow"))
            compare(allowedSpy.signalArguments[0][0], 0)
            // Opened again, it starts from the 90 days.
            dialog.finish()
            tryVerify(() => !dialog.visible)
            open()
            compare(item("automate90Days").checked, true)
            compare(item("automateNoEnd").checked, false)
        }

        // A click meant for the sheet before it does not allow this one.
        function test_allow_works_only_once_the_sheet_was_up_for_a_moment() {
            dialog.finish()
            tryVerify(() => !dialog.visible)
            dialog.readyAfter = 300
            dialog.open()
            tryVerify(() => dialog.opened)
            mouseClick(item("automateAllow"))
            compare(allowedSpy.count, 0)
            tryCompare(item("automateAllow"), "enabled", true)
            dialog.readyAfter = 1
        }

        function test_what_it_replaces_is_said() {
            verify(!item("automateReplaces").visible)
            const held = { module: "zxmr_module", account: host.savings, instructions: ["settle_justification"], expiresAt: 0, state: "live" }
            dialog.grants = [Object.assign({}, held, { module: "another" }), Object.assign({}, held, { state: "ended" }), held]
            compare(textOf("automateReplaces"), "This replaces what you allow zxmr_module with this account now: settle justification, no end date.")
            verify(item("automateReplaces").visible)
            dialog.grants = []
        }

        function test_decline_and_escape_decline_once() {
            mouseClick(item("automateDecline"))
            tryVerify(() => !dialog.visible)
            compare(declinedSpy.count, 1)
            open()
            keyClick(Qt.Key_Escape)
            tryVerify(() => !dialog.visible)
            compare(declinedSpy.count, 2)
            compare(allowedSpy.count, 0)
        }

        function test_an_account_not_shown_cannot_be_allowed() {
            dialog.publicAccountModel = noAccounts
            tryCompare(item("automateAllow"), "enabled", false)
            dialog.publicAccountModel = accounts
            tryCompare(item("automateAllow"), "enabled", true)
        }

        function test_a_failure_is_said_and_allow_works_again() {
            mouseClick(item("automateAllow"))
            dialog.fail("This couldn't be saved.")
            compare(textOf("automateError"), "This couldn't be saved.")
            compare(item("automateAllow").enabled, true)
        }

        function test_the_risk_is_right_above_the_buttons_data() {
            return [{ tag: "window", width: 700, height: 900 }, { tag: "small window", width: 700, height: 420 },
                    { tag: "phone", width: 320, height: 640 }]
        }
        function test_the_risk_is_right_above_the_buttons(data) {
            dialog.finish()
            tryVerify(() => !dialog.visible)
            const window = host.Window.window
            const was = Qt.size(window.width, window.height)
            window.width = host.width = data.width
            window.height = host.height = data.height
            open()
            const risk = item("automateRisk")
            const allow = item("automateAllow")
            const decline = item("automateDecline")
            verify(risk.title.indexOf("zxmr_module signs with this account without asking you") > 0, risk.title)
            verify(risk.message.indexOf("the module keeps to them itself") > 0, risk.message)
            const top = risk.mapToItem(host, 0, 0).y
            const bottom = risk.mapToItem(host, 0, risk.height).y
            const firstButton = Math.min(allow.mapToItem(host, 0, 0).y, decline.mapToItem(host, 0, 0).y)
            verify(top >= 0, "the risk starts at " + top)
            verify(bottom <= firstButton && firstButton - bottom < 40, bottom + " to " + firstButton)
            for (const button of [allow, decline]) {
                const end = button.mapToItem(host, button.width, button.height)
                verify(end.y <= data.height && end.x <= data.width, "a button ends at " + end)
            }
            window.width = was.width
            window.height = was.height
        }
    }
}
