import QtQml

import "../Tokens.js" as Tokens

// Prices and sends a token. A holding of the token is paid, not an account, so each starts by
// looking up who gets it. Where the recipient has no holding, sending makes one first, a
// transaction of its own, and transfers once a block includes it. Every step can be repeated: one
// that failed or was given up on is found done, or not, by the next send's lookup.
//
// `args` is [from, token key, recipient account, amount in base units]. The owner defines call()
// and look(), which reach the backend, and passes on its answers to look() with found().
QtObject {
    id: root

    // What the send under way is doing: "" none, "making" the recipient's holding, "sending".
    property string step: ""
    property int pollMs: 3000
    // A block is made about once a minute.
    property int giveUpMs: 300000
    // A lookup isn't answered when the wallet moves to another network meanwhile.
    property int lookMs: 30000

    // Runs a backend slot with the fee params and dry-run flag added: done(its answer).
    function call(slot, args, feeParams, dryRun, done) {}
    function look(ticket, from, token, to) {}

    function found(ticket, state, holding) {
        const done = d.looks[ticket]
        if (!done) return
        delete d.looks[ticket]
        done(state, holding)
    }

    // A dry run of the next transaction a send makes: done(state, raw), raw "" when there is none
    // because the recipient can't be paid. `state` is the backend's tokenRecipientFound's.
    function price(args, feeParams, done) {
        d.lookUp(args, function (state, holding) {
            if (state === "ready") d.transfer(args, holding, feeParams, true, raw => done(state, raw))
            else if (state === "create") d.make(args, feeParams, true, raw => done(state, raw))
            else done(state, "")
        })
    }

    // mayMake: the person was told that the recipient's holding is made first, at their cost.
    // done(raw): the transfer's answer, or the failed step's.
    function send(args, feeParams, mayMake, done) {
        if (root.step.length > 0) return
        root.step = "sending"
        d.finish = raw => { root.step = ""; done(raw) }
        d.pay = holding => {
            root.step = "sending"
            d.transfer(args, holding, feeParams, false, raw => d.finish(raw))
        }
        d.args = args
        d.lookUp(args, function (state, holding) {
            if (state === "ready") {
                d.pay(holding)
            } else if (state === "create" && mayMake) {
                root.step = "making"
                d.make(args, feeParams, false, function (raw) {
                    if (!d.sent(raw)) { d.finish(raw); return }
                    d.waitedMs = 0
                    d.poll.start()
                })
            } else {
                d.finish(Tokens.recipientProblem(state))
            }
        })
    }

    readonly property QtObject d: QtObject {
        id: d
        property int lastTicket: 0
        property var looks: ({})
        property var args: []
        property var finish: null
        property var pay: null
        property int waitedMs: 0

        function lookUp(args, done) {
            const ticket = ++d.lastTicket
            d.looks[ticket] = done
            d.lost.restart()
            root.look(ticket, args[0], args[1], args[2])
        }
        function transfer(args, holding, feeParams, dryRun, done) {
            root.call("transferToken", [args[0], args[1], holding, args[3]], feeParams, dryRun, done)
        }
        function make(args, feeParams, dryRun, done) {
            root.call("createTokenHolding", [args[0], args[1], args[2]], feeParams, dryRun, done)
        }
        function sent(raw) {
            try { return JSON.parse(raw).success === true } catch (e) { return false }
        }

        readonly property Timer poll: Timer {
            interval: root.pollMs
            onTriggered: d.lookUp(d.args, function (state, holding) {
                d.waitedMs += root.pollMs
                if (state === "ready")
                    d.pay(holding)
                else if (d.waitedMs < root.giveUpMs && (state === "create" || state === "unreadable"))
                    d.poll.start()
                else if (state === "create" || state === "unreadable")
                    d.finish(qsTr("The recipient's token account isn't in a block yet, so the token wasn't sent. Try again in a few minutes."))
                else
                    d.finish(Tokens.recipientProblem(state))
            })
        }
        readonly property Timer lost: Timer {
            interval: root.lookMs
            onTriggered: {
                for (const ticket in d.looks) root.found(ticket, "unreadable", "")
            }
        }
    }
}
