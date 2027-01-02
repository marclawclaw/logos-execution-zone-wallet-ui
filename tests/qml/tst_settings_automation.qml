// Settings' Automatic signing (src/qml/views/SettingsView.qml): what is listed, and what Revoke and
// Dismiss ask for. Run as tst_select_account_dialog.qml says.
import QtQuick
import QtTest

import "../../src/qml/views"

Item {
    id: host
    width: 560
    height: 900

    SettingsView {
        id: settings
        width: parent.width
    }
    SignalSpy { id: revokeSpy; target: settings; signalName: "revokeAutomationRequested" }
    SignalSpy { id: dismissSpy; target: settings; signalName: "dismissAutomationRequested" }

    TestCase {
        name: "SettingsAutomation"
        when: windowShown

        function grant(id, state, expiresAt) {
            return { id: id, module: "zxmr_module", account: "ab".repeat(32), name: "Savings", requester: "zxmr_ui",
                     instructions: ["open_justification"], expiresAt: expiresAt, state: state, endsSoon: false }
        }
        function show(grants) {
            settings.automationGrants = grants
            verify(waitForPolish(host.Window.window))
        }
        function init() {
            revokeSpy.clear()
            dismissSpy.clear()
        }

        function test_revoke_asks_for_the_live_grant() {
            show([grant("g1", "live", 0)])
            compare(findChild(settings, "lezAutomationGrant").text, "zxmr_module with Savings, no end date")
            verify(findText(settings, "May send: open justification"))
            mouseClick(findChild(settings, "lezAutomationRevoke"))
            compare(revokeSpy.count, 1)
            compare(revokeSpy.signalArguments[0][0], "g1")
        }
        // Revoked, it stays listed, with nothing more to press, until the module confirms.
        function test_a_revoke_not_confirmed_is_said() {
            show([grant("g1", "revoking", 0)])
            compare(findChild(settings, "lezAutomationGrant").text, "zxmr_module with Savings, revoked, but not confirmed yet")
            verify(findText(settings, "zxmr_module hasn't confirmed that it stopped. It is asked again until it does, while this app is open."))
            compare(findChild(settings, "lezAutomationRevoke"), null)
            compare(findChild(settings, "lezAutomationDismiss").visible, false)
        }
        function test_dismiss_asks_for_the_ended_grant() {
            show([grant("g2", "ended", 1806624000)])
            verify(findText(settings, "To renew it, ask again from zxmr_ui."))
            mouseClick(findChild(settings, "lezAutomationDismiss"))
            compare(dismissSpy.count, 1)
            compare(dismissSpy.signalArguments[0][0], "g2")
            compare(revokeSpy.count, 0)
        }
        function test_a_record_that_cannot_be_read_is_said_with_no_grants() {
            show([])
            settings.automationProblem = "The record couldn't be read."
            compare(findChild(settings, "lezSettingsAutomation").errorItem.text, "The record couldn't be read.")
            compare(findChild(settings, "lezSettingsAutomation").errorItem.visible, true)
        }
        function findText(parent, text) {
            if (!parent.visible) return false
            if (parent.text === text) return true
            for (let i = 0; i < parent.children.length; ++i)
                if (findText(parent.children[i], text)) return true
            return false
        }
    }
}
