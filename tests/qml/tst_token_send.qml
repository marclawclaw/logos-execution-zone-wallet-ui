// Sending a token: the steps (src/qml/controls/TokenSender.qml) and the Send form's asset, amount,
// balance and fee checks for one (TransferTypesPanel). Run as tst_select_account_dialog.qml says.
import QtQuick
import QtTest

import "../../src/qml/controls"
import "../../src/qml/views"
import "../../src/qml/Base58.js" as Base58

Item {
    id: host
    width: 600
    height: 1000

    readonly property string from: "a3".repeat(32)
    readonly property string to: "b4".repeat(32)
    // 2^128 - 1: no amount here may go through a double.
    readonly property string most: "340282366920938463463374607431768211455"
    readonly property string sentRaw: '{"success":true,"tx_hash":"ab"}'

    function token(fields) {
        return Object.assign({ key: "k", definitionAddress: "3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy9x2Zu5Nz5o", holding: "33".repeat(32),
                               symbol: "", name: "zXMR-1", decimals: -1, balance: host.most, addedBy: "" }, fields || {})
    }
    readonly property var listed: token({ key: "l", symbol: "zXMR-1", decimals: 12, addedBy: "zXMR", balance: "1500000000000" })

    TokenSender {
        id: sender
        property var calls: []     // [slot, args, feeParams, dryRun]
        property var looks: []     // each look()'s ticket
        property var answers: []   // what the calls get back, in turn
        pollMs: 10
        giveUpMs: 50
        function call(slot, args, feeParams, dryRun, done) {
            calls.push([slot, args, feeParams, dryRun])
            done(answers.shift())
        }
        function look(ticket, from, token, to) { looks.push(ticket) }
    }

    // The public accounts' model: one row, whose `tokens` stays an array, as in the real one.
    component Account: QtObject {
        property string name: "Main"
        property string accountId: host.from
        property string balance
        property var tokens
    }
    property list<Account> accounts: [Account { id: main }]
    Component {
        id: panelComponent
        TransferTypesPanel { width: 560; publicAccountModel: host.accounts; estimatesFees: true }
    }
    SignalSpy { id: estimates; signalName: "feeEstimateRequested" }
    SignalSpy { id: sends; signalName: "transferTokenRequested" }
    SignalSpy { id: nativeSends; signalName: "transferPublicRequested" }

    TestCase {
        name: "TokenSender"

        property var done: []
        readonly property var args: [host.from, "k", host.to, host.most]

        function init() {
            failOnWarning(/.?/)
            sender.calls = []
            sender.looks = []
            sender.answers = []
            sender.lookMs = 30000
            sender.giveUpMs = 50
            done = []
        }
        function send(mayMake) { sender.send(args, "fee", mayMake, raw => done.push(raw)) }
        function found(state, holding) { sender.found(sender.looks.shift(), state, holding || "") }

        function test_a_recipient_with_a_holding_is_paid_at_once() {
            sender.answers = [host.sentRaw]
            send(false)
            compare(sender.step, "sending")
            found("ready", "h")
            compare(sender.calls, [["transferToken", [host.from, "k", "h", host.most], "fee", false]])
            compare(done, [host.sentRaw])
            compare(sender.step, "")
        }

        function test_a_holding_is_made_first_and_waited_for() {
            sender.giveUpMs = 10000
            sender.answers = [host.sentRaw, "transferred"]
            send(true)
            found("create")
            compare(sender.step, "making")
            compare(sender.calls, [["createTokenHolding", [host.from, "k", host.to], "fee", false]])
            for (const state of ["create", "unreadable"]) {
                tryVerify(() => sender.looks.length === 1)
                compare(sender.calls.length, 1)
                found(state)
            }
            tryVerify(() => sender.looks.length === 1)
            found("ready", "h")
            compare(sender.calls[1], ["transferToken", [host.from, "k", "h", host.most], "fee", false])
            compare(done, ["transferred"])
        }

        function test_a_holding_is_not_made_unannounced() {
            send(false)
            found("create")
            compare(sender.calls, [])
            verify(done[0].includes("has no account for this token"))
            compare(sender.step, "")
        }

        function test_nothing_is_sent_after_a_failed_make() {
            sender.answers = ['{"success":false,"error":"wallet FFI error 21"}']
            send(true)
            found("create")
            compare(done, ['{"success":false,"error":"wallet FFI error 21"}'])
            wait(30)
            compare(sender.looks, [])
            compare(sender.step, "")
        }

        function test_a_holding_that_never_comes_is_given_up_on() {
            sender.answers = [host.sentRaw]
            send(true)
            found("create")
            while (done.length === 0) {
                tryVerify(() => sender.looks.length === 1)
                found("create")
            }
            verify(done[0].includes("wasn't sent"))
            compare(sender.calls.length, 1)
        }

        function test_a_lookup_without_an_answer_ends() {
            sender.lookMs = 10
            send(true)
            tryVerify(() => done.length === 1)
            verify(done[0].includes("didn't answer"))
        }

        function test_one_send_at_a_time() {
            send(true)
            send(true)
            compare(sender.looks.length, 1)
            found("self")
            compare(done.length, 1)
        }

        function test_the_price_is_of_the_next_transaction() {
            const prices = []
            const price = () => sender.price(args, "", (state, raw) => prices.push([state, raw]))
            sender.answers = ["p1", "p2"]
            price(); found("ready", "h")
            price(); found("create")
            price(); found("other_token")
            compare(sender.calls, [["transferToken", [host.from, "k", "h", host.most], "", true],
                                   ["createTokenHolding", [host.from, "k", host.to], "", true]])
            compare(prices, [["ready", "p1"], ["create", "p2"], ["other_token", ""]])
        }
    }

    TestCase {
        name: "TokenSendForm"
        when: windowShown

        property var panel: null
        readonly property var fee: ({ fee: { kind: "public", max_fee: "3000", gas_limit: 5 }, dry_run: { fee_at_head: "2000" } })

        function init() {
            failOnWarning(/.?/)
            main.balance = "5000"
            main.tokens = [host.token(), host.listed]
            panel = createTemporaryObject(panelComponent, host)
            for (const spy of [estimates, sends, nativeSends]) { spy.target = panel; spy.clear() }
            tryCompare(item("lezSendFrom"), "currentValue", host.from)
        }
        function item(name) { return findChild(panel, name) }
        function pick(key) {
            panel.preselect(host.from, true, key)
            tryCompare(item("lezSendAsset"), "currentValue", key)
        }
        function fillIn(amount, to) {
            item("lezSendTo").text = Base58.encode(to || host.to)
            item("lezSendAmount").text = amount
        }
        // Answers the next estimate the form asks for, and returns what it asked.
        function answer(result) {
            estimates.clear()
            tryVerify(() => estimates.count > 0)
            const asked = estimates.signalArguments[estimates.count - 1]
            panel.feeEstimated(asked[0], result)
            return [asked[1], [...asked[2]]]
        }
        function problem() { return item("lezSendFeeBlock").error }

        function test_a_listed_token_goes_in_its_decimals() {
            pick("l")
            fillIn("1.000000000001")
            compare(answer({ ok: true, report: fee, recipient: "ready" }),
                    ["transferToken", [host.from, "l", host.to, "1000000000001"]])
            compare(problem(), "")
            compare(item("lezSendButton").enabled, true)
            item("lezSendButton").clicked()
            compare([...sends.signalArguments[0]], [host.from, "l", host.to, "1000000000001", false])
            compare(nativeSends.count, 0)
        }

        function test_an_unverified_token_goes_in_base_units_past_2_53() {
            pick("k")
            verify(item("lezSendAsset").displayText.includes("Unverified"))
            verify(!item("lezSendAsset").displayText.includes("zXMR-1"))
            item("lezSendMax").clicked()
            compare(item("lezSendAmount").text, host.most)
            item("lezSendTo").text = Base58.encode(host.to)
            compare(answer({ ok: true, report: fee, recipient: "ready" })[1][3], host.most)
            compare(item("lezSendButton").enabled, true)
            verify(!item("lezSendAmount").validator.regularExpression.test("1.5"))
        }

        function test_the_second_transaction_is_announced() {
            pick("l")
            fillIn("1")
            answer({ ok: true, report: fee, recipient: "create" })
            compare(problem(), "Not enough to cover both fees (about 0.000006\u00a0TestToken).")
            compare(item("lezSendButton").enabled, false)
            main.balance = "6000"
            compare(problem(), "")
            compare(item("lezSendFeeLine").text, "≈ 0.000002\u00a0TestToken for the first of two transactions")
            verify(item("lezSendToField").help.includes("has no zXMR-1 account yet. Sending makes one first, a second transaction with its own fee, paid by you."))
            item("lezSendButton").clicked()
            compare(sends.signalArguments[0][4], true)
        }

        function test_assets_of_one_id_read_differently() {
            const program = { key: "m", programAddress: "9xQeWvG816bUx9EPjHmaT23yvVM2ZWbrrpZb9PusVFin" }
            main.tokens = [host.listed, host.token(program)]
            pick("m")
            compare(item("lezSendAsset").displayText, "3J98t1…Nz5o  ·  program 9xQeWv…VFin  ·  Unverified")
        }

        function test_overspend_is_of_the_token_and_the_fee_of_the_native() {
            pick("l")
            fillIn("1.500000000001")
            verify(problem().startsWith("More than this account holds (1.5 zXMR-1)"))
            compare(item("lezSendButton").enabled, false)
            fillIn("1.5")
            main.balance = "2999"
            answer({ ok: true, report: fee, recipient: "ready" })
            compare(problem(), "Not enough to cover the fee.")
        }

        function test_a_recipient_that_cannot_be_paid() {
            pick("l")
            fillIn("1")
            answer({ ok: false, report: null, error: "That account holds another token.", code: -1 })
            compare(problem(), "That account holds another token.")
            compare(item("lezSendButton").enabled, false)
        }

        function test_an_amount_is_never_carried_to_another_asset() {
            pick("l")
            fillIn("1")
            item("lezSendAsset").currentIndex = 0
            item("lezSendAsset").activated(0)
            compare(item("lezSendAmount").text, "")
            pick("l")
            fillIn("1")
            main.tokens = [host.token()]   // it's gone
            compare(item("lezSendAsset").currentValue, "")
            compare(item("lezSendAmount").text, "")
        }

        function test_a_token_listed_meanwhile_does_not_scale_the_amount() {
            pick("k")
            fillIn("5")
            main.tokens = [Object.assign({}, host.listed, { key: "k" })]
            compare(item("lezSendAsset").currentValue, "k")
            compare(item("lezSendAmount").text, "")
        }

        function test_a_balance_update_keeps_the_asset() {
            pick("l")
            fillIn("1")
            main.tokens = [host.token(), Object.assign({}, host.listed, { balance: "7" })]
            compare(item("lezSendAsset").currentValue, "l")
            compare(item("lezSendAmount").text, "1")
            verify(problem().startsWith("More than this account holds"))
        }

        function test_the_native_token_is_sent_as_before() {
            fillIn("0.000001")
            compare(answer({ ok: true, report: fee }), ["transferPublic", [host.from, host.to, "0.000001"]])
            item("lezSendButton").clicked()
            compare(nativeSends.count, 1)
            compare(sends.count, 0)
        }

        function test_no_asset_to_choose_without_tokens() {
            compare(item("lezSendAsset").visible, true)
            main.tokens = []
            compare(item("lezSendAsset").visible, false)
        }
    }
}
