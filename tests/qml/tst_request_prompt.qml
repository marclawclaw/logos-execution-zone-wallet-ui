// Other apps' requests on screen (src/qml/controls/RequestPrompt.qml) and the one that lists a
// token (ListTokenDialog). Run as tst_select_account_dialog.qml says.
import QtQuick
import QtTest

import "../../src/qml/controls"
import "../../src/qml/popups"

Item {
    id: host
    width: 600
    height: 700

    readonly property var offered: ({ request: "t1", definitionAddress: "3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy9x2Zu5Nz5o",
                                      symbol: "zXMR-1", decimals: 12, name: "zXMR market 1", replaces: {} })

    ListTokenDialog {
        id: dialog
        parent: host
        onDeclined: prompt.declineShown()
    }
    RequestPrompt {
        id: prompt
        property var asked: []       // [request, done] of each present()
        property var declined: []
        property int fills: 0
        property bool held: false
        dialog: dialog
        blocked: held || dialog.visible
        function present(request, done, failed) { asked.push([request, done]) }
        function decline(request) { declined.push(request) }
        function fill() {
            ++fills
            dialog.retarget(prompt.requester, "Show your zXMR.", "Local", host.offered)
        }
    }
    SignalSpy { id: refusals; target: prompt; signalName: "refused" }

    TestCase {
        name: "RequestPrompt"
        when: windowShown

        function init() {
            failOnWarning(/.?/)
            prompt.request = ""
            tryVerify(() => !dialog.visible)
            prompt.held = false
            prompt.presenting = ""
            prompt.takesOver = true
            prompt.requester = "zxmr_ui"
            prompt.asked = []
            prompt.declined = []
            prompt.fills = 0
            refusals.clear()
        }
        function open(request) {
            prompt.request = request
            prompt.asked.pop()[1]("")
            tryVerify(() => dialog.opened)
        }
        function text(name) { return findChild(dialog.contentItem, name) }

        function test_it_opens_once_the_backend_agrees() {
            prompt.request = "r1"
            prompt.sync()
            compare(prompt.asked.length, 1)
            verify(!dialog.visible)
            prompt.asked[0][1]("")
            tryVerify(() => dialog.opened)
            compare(prompt.shown, "r1")
        }

        function test_a_code_is_passed_on_and_it_may_be_asked_again() {
            prompt.request = "r1"
            prompt.asked[0][1]("checking")
            verify(!dialog.visible)
            compare(refusals.signalArguments[0][0], "checking")
            compare(refusals.signalArguments[0][1], "zxmr_ui")
            prompt.sync()
            compare(prompt.asked.length, 2)
        }

        function test_an_answer_for_a_request_that_went_opens_nothing() {
            prompt.request = "r1"
            prompt.request = "r2"
            prompt.asked[0][1]("")
            verify(!dialog.visible)
            prompt.asked[1][1]("")
            tryVerify(() => dialog.opened)
            compare(prompt.shown, "r2")
        }

        function test_blocked_it_waits() {
            prompt.held = true
            prompt.request = "r1"
            compare(prompt.asked.length, 0)
            prompt.held = false
            compare(prompt.asked.length, 1)
        }

        function test_closing_declines_and_the_request_going_does_not() {
            open("r1")
            dialog.close()
            compare(prompt.declined.join(), "r1")
            prompt.request = ""
            tryVerify(() => !dialog.visible)
            open("r2")
            prompt.request = ""
            tryVerify(() => !dialog.visible)
            compare(prompt.declined.join(), "r1")
        }

        function test_a_newer_request_takes_over_or_opens_again() {
            open("r1")
            prompt.request = "r2"
            compare(prompt.shown, "r2")
            compare(prompt.fills, 2)
            verify(dialog.visible)
            prompt.takesOver = false
            prompt.request = "r3"
            tryVerify(() => !dialog.visible)
            tryCompare(prompt.asked, "length", 1)
            compare(prompt.asked[0][0], "r3")
            compare(prompt.declined.length, 0)
            compare(prompt.fills, 2)
        }

        function test_an_answer() {
            open("r1")
            dialog.busy = true
            prompt.answer((request, done) => done("bad"), code => code === "bad" ? "No." : "")
            verify(dialog.visible)
            compare(dialog.errorText, "No.")
            verify(!dialog.busy)
            prompt.answer((request, done) => { compare(request, "r1"); done("") }, () => "")
            tryVerify(() => !dialog.visible)
            compare(prompt.declined.length, 0)
        }

        // ---- ListTokenDialog ----

        function test_the_token_is_shown_in_full_and_as_the_apps_word() {
            open("t1")
            verify(text("listTokenPurpose").text.indexOf("zxmr_ui says: Show your zXMR.") === 0)
            verify(text("listTokenExplanation").text.indexOf("Listed by zxmr_ui") > 0)
            compare(text("listTokenSymbol").value, "zXMR-1")
            compare(text("listTokenDecimals").value, "12")
            compare(text("listTokenMint").value, host.offered.definitionAddress)
            compare(text("listTokenName").value, "zXMR market 1")
            verify(!text("listTokenReplaces").visible)
            for (const name of ["listTokenPurpose", "listTokenExplanation", "listTokenReplaces"])
                compare(text(name).textFormat, Text.PlainText)
        }

        function test_it_says_what_it_replaces() {
            open("t1")
            dialog.token = Object.assign({}, host.offered, { replaces: { symbol: "zXMR", decimals: 9, addedBy: "other_ui" } })
            verify(text("listTokenReplaces").visible)
            compare(text("listTokenReplaces").text, "This token is listed now as zXMR with 9 decimals, by other_ui. That listing would be replaced.")
        }
    }
}
