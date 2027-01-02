pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Icons
import Logos.Layouts

import "../controls"
import "../Base58.js" as Base58
import "../Format.js" as Format
import "../Tokens.js" as Tokens
import "../Units.js" as Units

// Send: the transfer type (which also teaches the four kinds LEZ has), then From, To,
// Amount and the network fee as design-system form fields, then Send.
Item {
    id: root

    // --- Public API: data in ---
    property var publicAccountModel: null
    property var privateAccountModel: null
    property bool transferPending: false
    // A private send makes a proof first, for minutes: the button says so and counts the time.
    property bool transferProving: false
    // A token send makes the recipient's token account first, and waits for it to be in a block.
    property bool transferMaking: false
    Timer {
        interval: 1000
        repeat: true
        running: root.transferPending
        onTriggered: d.pendingSeconds += 1
    }
    // The app answers feeEstimateRequested with feeEstimated(); without that the form shows no
    // estimate and Send works as before.
    property bool estimatesFees: false
    // The last send's outcome (AppView's transfer result): a sent transfer clears the amount.
    property bool lastSendSucceeded: false
    // The fee choice as fee params for the send, "" for the wallet's defaults (Market).
    readonly property string feeParams: d.feeParamsJson()
    // Which form is open, so a result shows only under the transfer type that sent it.
    readonly property string formKey: "send:" + transferTypeBar.currentIndex

    // --- Public API: signals out (match backend: transfer_public, transfer_private, transfer_private_owned, transfer_shielded, transfer_shielded_owned, transfer_deshielded) ---
    signal transferPublicRequested(string fromAccountId, string toAddress, string amount)
    // `token`: the key of one of the account's tokens; the amount is in its base units. makesHolding:
    // the form said that the recipient's token account is made first.
    signal transferTokenRequested(string fromAccountId, string token, string toAccountId, string baseUnits, bool makesHolding)
    signal transferPrivateRequested(string fromAccountId, string toKeysJsonOrAddress, string amount)
    signal transferPrivateOwnedRequested(string fromAccountId, string toAccountId, string amount)
    signal transferShieldedRequested(string fromAccountId, string toKeysJsonOrAddress, string amount)
    signal transferShieldedOwnedRequested(string fromAccountId, string toAccountId, string amount)
    signal transferDeshieldedRequested(string fromAccountId, string toAccountId, string amount)
    // A dry run of a send, for its fee: answer with feeEstimated(ticket, result), result being
    // { ok, report, error, code, detail, recipient }. transferToken's `recipient` is "create" when
    // the report is of the transaction that makes the recipient's token account.
    signal feeEstimateRequested(int ticket, string slotName, var slotArgs, string feeParamsJson)

    // The answer to feeEstimateRequested(ticket, …). Every request gets one; the form drops the
    // ones it no longer needs.
    function feeEstimated(ticket, result) {
        var done = d.pendingEstimates[ticket]
        if (!done) return
        delete d.pendingEstimates[ticket]
        done(result || { ok: false, error: "" })
    }

    // From an account's page: its kind's transfer type (Public, or Private for a private
    // account) with the account as "from", and one of its tokens (its key) when given. The person
    // can still change them.
    function preselect(accountId, isPublic, token) {
        // The form is locked to the send in flight; it opens as it is.
        if (root.transferPending) return
        transferTypeBar.currentIndex = isPublic ? 0 : 1
        // The From list swaps models with the type: pick once it holds the new one.
        Qt.callLater(function () {
            var i = fromCombo.indexOfValue(accountId)
            if (i < 0) return
            fromCombo.currentIndex = i
            fromCombo.userPicked = true
            d.assetKey = d.tokens.some(t => t.key === token) ? token : ""
        })
    }

    QtObject {
        id: d
        // Estimates asked for and not answered yet: ticket → what to do with the answer.
        property int lastTicket: 0
        property var pendingEstimates: ({})
        function requestEstimate(slotName, slotArgs, feeParamsJson, onResult) {
            var ticket = ++d.lastTicket
            d.pendingEstimates[ticket] = onResult
            root.feeEstimateRequested(ticket, slotName, slotArgs, feeParamsJson)
        }
        // Seconds since the send in flight was pressed, for the button's clock.
        property int pendingSeconds: 0
        function clock(sec) {
            var m = Math.floor(sec / 60), s = sec % 60
            return m + ":" + (s < 10 ? "0" : "") + s
        }
        readonly property int fromFilterCount: fromCombo.count
        readonly property bool isPublicTab: transferTypeBar.currentIndex === 0
        readonly property bool isPrivateTab: transferTypeBar.currentIndex === 1
        readonly property bool isShieldedTab: transferTypeBar.currentIndex === 2
        readonly property bool isDeshieldedTab: transferTypeBar.currentIndex === 3
        // Where the money comes from and goes to, for each type.
        readonly property bool fromPrivate: isPrivateTab || isDeshieldedTab
        readonly property bool toPrivate: isPrivateTab || isShieldedTab

        // One of your own accounts picked as the recipient (hex).
        property string ownTo: ""

        readonly property string fromId: d.fromFilterCount > 0 && fromCombo.currentIndex >= 0
                                         ? (fromCombo.currentValue ?? "")
                                         : Base58.decode(manualFromField.text.trim())
        // What is sent: one of the From account's tokens by its key, or "" for the native token.
        property string assetKey: ""
        readonly property var tokens: isPublicTab && fromCombo.visible ? Tokens.ordered(fromCombo.currentTokens) : []
        readonly property var token: tokens.find(t => t.key === assetKey) ?? null
        readonly property int decimals: token ? Tokens.decimals(token) : Units.DECIMALS
        onTokensChanged: dropGoneAsset()
        // Not in the middle of a send: the form stays on what is being sent.
        function dropGoneAsset() {
            if (assetKey.length > 0 && !root.transferPending && !tokens.some(t => t.key === assetKey)) assetKey = ""
        }
        // An amount typed for one asset is another sum in the next one, and so it is in a token that
        // has just been listed, whose decimals were unknown.
        onDecimalsChanged: amountField.text = ""
        onAssetKeyChanged: {
            amountField.text = ""
            root.scheduleEstimate()
        }

        readonly property string typed: toField.text.trim()
        // A pasted recipient: a public address, or private keys as JSON.
        readonly property bool toValid: ownTo.length > 0
            || (toPrivate ? isValidKeysJson(typed) : typed.length > 0)
        readonly property bool sendEnabled: !root.transferPending
                                            && amountField.text.length > 0 && toValid
                                            && fromId.length > 0

        readonly property var descriptions: [
            qsTr("Public to public. Both accounts and the amount are visible on chain."),
            qsTr("Private to private. Nothing about it is visible on chain: not who, not how much."),
            qsTr("Public to private. The amount leaving your public account is visible; who gets it isn't."),
            qsTr("Private to public. The amount arriving at the public account is visible; who sent it isn't.")
        ]

        // --- The fee, estimated as the form is filled in ---
        // Low / Market / Fast, as the Ethereum wallet names them. Market is the wallet's
        // defaults (fee rises covered for 5 blocks); Low covers 2 blocks, so less is held;
        // Fast covers 10 blocks, so more is held.
        //
        // Tips are off until the sequencer orders by them
        // (logos-blockchain/logos-execution-zone#880): today a tip buys nothing, so Fast
        // doesn't add one and the Advanced tip field is hidden. When #880 ships, set
        // tipsCounted to true: Fast then tips about the Market fee again.
        readonly property bool tipsCounted: false
        property string tier: "market"
        property string marketFee: ""     // lepta: what Fast tips (only with tipsCounted)
        property var estimate: null       // the dry run for the form as it is now
        property bool estimating: false
        property bool refreshing: false   // a background update; the shown fee stays
        property bool showAdvanced: false
        property bool awaitingResult: false   // this form sent, and the result isn't in yet
        property string estimateError: ""
        // The wallet's error code when the estimate failed: 12 insufficient funds, 21 can't
        // cover the fee, 26 would revert, each said in plain words. Send waits for a clean
        // estimate whatever the code; a failed one is tried again with the 15 s refresh, so a
        // network hiccup clears by itself.
        property int estimateCode: 0
        // The last estimate for the form as it is failed (and is retried by the refresh).
        readonly property bool estimateFailed: estimate === null && (estimateError.length > 0 || estimateCode !== 0)
        // The wallet's own words for a failed estimate, before they are put plainly.
        property string estimateDetail: ""
        // LEZ v0.4.1: the first public transfer to an account the chain has never seen must
        // carry its initial key, and Send can only send to an address, so the dry run fails.
        // Not for this wallet's own accounts: it holds their keys, so they count as admitted.
        readonly property bool recipientNotAdmitted: /declared public but not admitted/.test(
            revertReason + "\n" + estimateDetail + "\n" + estimateError)
        readonly property var fee: estimate && estimate.fee ? estimate.fee : null
        readonly property var dryRun: estimate && estimate.dry_run ? estimate.dry_run : null
        readonly property bool publicFee: fee !== null && fee.kind === "public"
        readonly property string feeLepta: dryRun ? String(dryRun.fee_at_head || "") : ""
        // What is held from the payer while the send is pending: the cap a public send declares,
        // the reserve a private one carries.
        readonly property string heldLepta: !fee ? "" : String((publicFee ? fee.max_fee : fee.reserve) || "")
        readonly property string revertReason: dryRun && dryRun.revert_reason ? String(dryRun.revert_reason) : ""
        // In the asset's own base units, and, for the native token only, in lepta: a token's amount
        // doesn't add up with the fee.
        readonly property string amountBase: Units.toLepta(Units.normalizeInput(amountField.text.trim()), decimals)
        readonly property string amountLepta: token ? "" : amountBase
        // The recipient has no account for the token: sending makes one first, and pays for both.
        property bool makesHolding: false
        readonly property string totalLepta: feeLepta.length > 0 && amountLepta.length > 0
                                             ? Units.sumLepta([amountLepta, feeLepta]) : ""
        readonly property string balanceLepta: fromCombo.visible ? fromCombo.currentBalance : ""
        readonly property string balanceAfter: totalLepta.length > 0 && balanceLepta.length > 0
                                               ? Units.subLepta(balanceLepta, totalLepta) : ""
        // The sequencer holds the fee cap before it moves the amount, so the account needs the
        // amount plus what's held, not only plus the expected fee.
        readonly property string feeHeldLepta: heldLepta.length > 0 && Units.compareLepta(heldLepta, feeLepta) > 0
                                               ? heldLepta : feeLepta
        // The second transaction's fee isn't known before the first is in a block: about the same.
        readonly property string neededLepta: feeLepta.length === 0 || (!token && amountLepta.length === 0) ? ""
            : Units.sumLepta([amountLepta, feeHeldLepta, makesHolding ? feeHeldLepta : ""])
        // More than the account holds at all: known before any fee, and the dry run itself
        // fails on it (the sequencer's "Insufficient funds"), so say it here in plain words.
        readonly property string assetBalance: token ? token.balance : balanceLepta
        readonly property bool overBalance: amountBase.length > 0 && assetBalance.length > 0
                                            && Units.compareLepta(amountBase, assetBalance) > 0
        function assetAmount(baseUnits) {
            return d.token ? Tokens.amount(baseUnits, d.token) : Units.format(baseUnits)
        }
        readonly property bool cantCover: neededLepta.length > 0 && balanceLepta.length > 0
                                          && Units.subLepta(balanceLepta, neededLepta).length === 0
        // The most this account can send with this fee: what Max fills in.
        readonly property string sendableLepta: token || balanceLepta.length === 0 || feeLepta.length === 0 ? ""
            : Units.subLepta(balanceLepta, feeHeldLepta)
        // The least max fee the sequencer accepts for a public send: under it, it refuses.
        readonly property string leastMaxFee: publicFee && dryRun ? String(dryRun.reserve_at_head || "") : ""
        readonly property string advMaxFee: Units.toLepta(Units.normalizeInput(advMaxFeeField.text.trim()))
        readonly property bool maxFeeTooLow: advMaxFee.length > 0 && leastMaxFee.length > 0
                                             && Units.compareLepta(advMaxFee, leastMaxFee) < 0
        // A send the estimate already knows fails: Send stays off.
        readonly property bool blocked: overBalance || revertReason.length > 0 || cantCover || maxFeeTooLow
                                        || estimateCode === 12 || estimateCode === 21 || estimateCode === 26
                                        || recipientNotAdmitted
        // Ready to send: the form is filled in and the estimate is clean.
        // The fee is calculated (or there's no estimator to calculate it).
        readonly property bool feeReady: !estimating && (estimate !== null || !root.estimatesFees)
        readonly property bool valid: sendEnabled && feeReady && !blocked

        function typedAmount(baseUnits) {
            return Units.canonical(baseUnits, d.decimals).replace(".", Qt.locale().decimalPoint)
        }

        function tierParams() {
            if (tier === "low") return JSON.stringify({ headroom_blocks: "2" })
            if (tier === "fast") {
                var p = { headroom_blocks: "10" }
                if (tipsCounted && marketFee.length > 0) p.tip = marketFee
                return JSON.stringify(p)
            }
            return ""
        }

        // The tier, then whatever is typed under Advanced on top of it.
        function feeParamsJson() {
            var t = tierParams()
            var p = t ? JSON.parse(t) : {}
            if (isPublicTab && advGasLimitField.text.trim().length > 0)
                p.gas_limit = advGasLimitField.text.trim()
            if (isPublicTab && advMaxFee.length > 0)
                p.max_fee = advMaxFee
            var tip = tipsCounted ? Units.toLepta(Units.normalizeInput(advTipField.text.trim())) : ""
            if (tip.length > 0)
                p.tip = tip
            if (advHeadroomField.text.trim().length > 0)
                p.headroom_blocks = advHeadroomField.text.trim()
            return Object.keys(p).length > 0 ? JSON.stringify(p) : ""
        }

        // The backend call Send would make for the form as it is: { slot, args }, or null.
        function currentRequest(amountOverride) {
            var amount = amountOverride !== undefined ? amountOverride
                                                      : Units.normalizeInput(amountField.text.trim())
            var own = ownTo.length > 0
            // A picked account goes by its ID; a pasted public address is decoded from
            // Base58; pasted keys go as they are.
            var to = own ? ownTo : (toPrivate ? typed : Base58.decode(typed))
            if (fromId.length === 0 || !to || to.length === 0 || !amount || amount.length === 0 || !toValid)
                return null
            if (token)
                return amountBase.length > 0 && amountBase !== "0"
                       ? { slot: "transferToken", args: [fromId, assetKey, to, amountBase] } : null
            var slot = isPublicTab ? "transferPublic"
                     : isPrivateTab ? (own ? "transferPrivateOwned" : "transferPrivate")
                     : isShieldedTab ? (own ? "transferShieldedOwned" : "transferShielded")
                     : "transferDeshielded"
            return { slot: slot, args: [fromId, to, amount] }
        }

        // My accounts lists the to-kind's accounts; the sender is among them when both
        // sides are the same kind, and is left out of the menu.
        readonly property bool senderListed: fromPrivate === toPrivate && fromId.length > 0
        readonly property int ownChoices: ownAccounts.count - (senderListed ? 1 : 0)

        // A picked account shows as "Name · short address", read-only, with the clear button.
        function clearTo() {
            ownTo = ""
            toField.text = ""
        }
        function pickOwn(accountId, name) {
            ownTo = accountId
            toField.text = name + "  ·  " + Format.shortenMiddle(Base58.encode(accountId))
        }

        // Private and shielded transfers to someone else are made out to their keys:
        // {nullifier_public_key, viewing_public_key}, as Copy keys on an account gives them.
        function isValidKeysJson(text) {
            var trimmed = (text || "").trim()
            if (trimmed.length === 0) return false
            var obj
            try {
                obj = JSON.parse(trimmed)
            } catch (e) {
                return false
            }
            return !!obj && typeof obj === "object" && !Array.isArray(obj)
                && typeof obj.nullifier_public_key === "string" && obj.nullifier_public_key.length > 0
                && typeof obj.viewing_public_key === "string" && obj.viewing_public_key.length > 0
        }
    }

    // The recipient kind changes with the type, and a picked account may now be the sender.
    Connections {
        target: transferTypeBar
        function onCurrentIndexChanged() { d.clearTo() }
    }
    Connections {
        target: fromCombo
        function onCurrentValueChanged() { if (d.ownTo === fromCombo.currentValue) d.clearTo() }
    }

    // Estimate again a moment after the form stops changing.
    function scheduleEstimate() {
        // During a send the fee shown is the one it pays; a balance refresh mustn't clear it.
        // Pricing again starts when the send is done (onTransferPendingChanged).
        if (root.transferPending) return
        d.estimate = null
        d.estimateError = ""
        d.estimateCode = 0
        d.estimateDetail = ""
        d.makesHolding = false
        d.estimating = d.currentRequest() !== null && root.estimatesFees
        estimateTimer.restart()
    }
    Timer { id: estimateTimer; interval: 700; onTriggered: root.runEstimate() }
    Connections { target: transferTypeBar; function onCurrentIndexChanged() { root.scheduleEstimate() } }
    Connections { target: fromCombo; function onCurrentValueChanged() { root.scheduleEstimate() } }
    Connections { target: d; function onOwnToChanged() { root.scheduleEstimate() } function onTierChanged() { root.scheduleEstimate() } }
    onTransferPendingChanged: {
        if (transferPending) { d.pendingSeconds = 0; return }
        d.dropGoneAsset()
        // The result is applied right after the pending flag drops: read it once it's in.
        if (d.awaitingResult) Qt.callLater(root.finishSend)
        scheduleEstimate()
    }

    // After a send from this form: a sent transfer clears the amount, so the next one starts
    // fresh; a failed one keeps it, to fix and retry.
    function finishSend() {
        d.awaitingResult = false
        if (root.lastSendSucceeded) amountField.text = ""
    }

    // quiet: a refresh of a fee already shown (the timer, the refresh button): the numbers
    // stay up and Send stays usable until the new ones arrive.
    function runEstimate(quiet) {
        var req = d.currentRequest()
        if (!req || !root.estimatesFees || root.transferPending) {
            d.estimating = false
            d.refreshing = false
            return
        }
        var key = JSON.stringify([req.slot, req.args, d.feeParamsJson()])
        // A refresh keeps what is shown, a fee or the last failure, until the answer is in.
        if (quiet && (d.estimate !== null || d.estimateFailed)) d.refreshing = true
        else d.estimating = true
        var finish = function (res) {
            var now = d.currentRequest()
            if (!now || JSON.stringify([now.slot, now.args, d.feeParamsJson()]) !== key) return   // the form moved on
            d.estimating = false
            d.refreshing = false
            d.estimate = res.ok ? res.report : null
            d.estimateError = res.ok ? "" : (res.error || "")
            d.estimateCode = res.ok ? 0 : (res.code || -1)
            d.estimateDetail = res.ok ? "" : String(res.detail || "")
            d.makesHolding = res.recipient === "create"
        }
        if (d.tier === "fast" && d.tipsCounted) {
            // Fast tips about the Market fee: price Market first.
            d.requestEstimate(req.slot, req.args, "", function (m) {
                if (m.ok && m.report && m.report.dry_run)
                    d.marketFee = String(m.report.dry_run.fee_at_head || "")
                key = JSON.stringify([req.slot, req.args, d.feeParamsJson()])   // now with the tip
                d.requestEstimate(req.slot, req.args, d.feeParamsJson(), finish)
            })
        } else {
            d.requestEstimate(req.slot, req.args, d.feeParamsJson(), finish)
        }
    }

    // Fees move with every block: refresh what is shown, like other wallets do. A failed
    // estimate is tried again on the same clock, so Send comes back without an edit.
    Timer {
        id: feeRefreshTimer
        interval: 15000
        repeat: true
        running: root.estimatesFees && (d.estimate !== null || d.estimateFailed)
                 && !d.estimating && !d.refreshing && !root.transferPending && root.visible
        onTriggered: root.runEstimate(true)
    }

    // A sequencer revert reason, short: no rule-engine prefix, no repeated clause, account ids
    // shortened, and the common ones in plain words.
    function plainRevert(reason) {
        var r = String(reason || "")
        if (/holds less than the transferred amount/.test(r))
            return qsTr("the account holds less than the amount.")
        r = r.replace(/^Program violated execution rules:\s*/, "")
        var seen = {}, parts = []
        r.split(/:\s+/).forEach(function (p) {
            if (p.length > 0 && !seen[p]) { seen[p] = true; parts.push(p) }
        })
        r = parts.join(": ")
        r = r.replace(/[1-9A-HJ-NP-Za-km-z]{32,}|[0-9a-fA-F]{40,}/g, function (id) {
            return Format.shortenMiddle(id, 6, 4)
        })
        return r.length > 160 ? r.slice(0, 157) + "…" : r
    }

    // Max: everything but what the fee holds, priced for this recipient and fee choice.
    function fillMax() {
        // A refresh this call overtakes never reaches its finish(): clear its flag here.
        d.refreshing = false
        // The fee isn't paid in the token: all of it can go.
        if (d.token) {
            amountField.text = d.typedAmount(d.token.balance)
            return
        }
        var balance = d.balanceLepta
        var req = d.currentRequest("0.000000001")
        if (!req) {
            d.estimateError = qsTr("Choose who it goes to first: the fee depends on it.")
            return
        }
        d.estimating = true
        // Max is for the account, recipient and fee choice as they are now: an answer that
        // arrives after any of them changed is dropped, so it never fills another account's amount.
        var asked = JSON.stringify([req.slot, req.args[0], req.args[1], d.feeParamsJson()])
        d.requestEstimate(req.slot, req.args, d.feeParamsJson(), function (res) {
            var now = d.currentRequest("0.000000001")
            if (!now || JSON.stringify([now.slot, now.args[0], now.args[1], d.feeParamsJson()]) !== asked) {
                d.estimating = false
                root.scheduleEstimate()
                return
            }
            d.estimating = false
            var f = res.ok && res.report ? res.report.fee : null
            if (!f) { d.estimateError = res.error || ""; return }
            var held = String((f.kind === "public" ? f.max_fee : f.reserve) || "")
            var max = Units.subLepta(balance, held)
            if (!max || max === "0") {
                d.estimateError = qsTr("Not enough to cover the fee.")
                return
            }
            amountField.text = d.typedAmount(max)
        })
    }

    // As tall as its content, so what follows it on the page (the result notice) sits right
    // under the Send button.
    implicitHeight: sendColumn.implicitHeight

    ColumnLayout {
        id: sendColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        spacing: Theme.spacing.large

        // Transfer type toggle — pill-shaped, so this secondary row reads as a
        // level below the underlined section bar above it.
        PillTabBar {
            id: transferTypeBar
            Layout.fillWidth: true
            spacing: Theme.spacing.small
            currentIndex: 0

            // While a send runs, the other types are greyed out and can't be picked: the form
            // stays on the send in flight (lez_core is busy with it and couldn't price another).
            PillTabButton { text: qsTr("Public"); enabled: !root.transferPending || transferTypeBar.currentIndex === 0 }
            PillTabButton { text: qsTr("Private"); enabled: !root.transferPending || transferTypeBar.currentIndex === 1 }
            PillTabButton { text: qsTr("Shielded"); enabled: !root.transferPending || transferTypeBar.currentIndex === 2 }
            PillTabButton { text: qsTr("Deshielded"); enabled: !root.transferPending || transferTypeBar.currentIndex === 3 }
        }

        // What the chosen type does, so the four read as a lesson as well as a choice.
        LogosText {
            objectName: "lezSendTypeDescription"
            Layout.fillWidth: true
            Layout.bottomMargin: Theme.spacing.medium
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: d.descriptions[Math.max(0, transferTypeBar.currentIndex)]
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
        }

        // From: your accounts of the type's sending kind, or an ID typed in when there are none.
        LogosFormField {
            Layout.fillWidth: true
            // Locked to the send in flight while it runs.
            enabled: !root.transferPending
            label: qsTr("From")

            AccountComboBox {
                id: fromCombo
                objectName: "lezSendFrom"
                Layout.fillWidth: true
                model: d.fromPrivate ? root.privateAccountModel : root.publicAccountModel
                // Start on the account that can pay: the first one may hold nothing. Picked once
                // the balances load, and never moved after the form has a recipient or amount.
                preferFunded: true
                keepPick: toField.text.length > 0 || amountField.text.length > 0
                visible: d.fromFilterCount > 0
            }

            LogosTextField {
                id: manualFromField
                Layout.fillWidth: true
                placeholderText: qsTr("Paste or type from account ID")
                visible: d.fromFilterCount === 0
            }
        }

        LogosFormField {
            Layout.fillWidth: true
            visible: d.tokens.length > 0
            // Locked to the send in flight while it runs.
            enabled: !root.transferPending
            label: qsTr("Asset")
            help: d.token && !Tokens.isListed(d.token)
                  ? qsTr("Unverified: anyone can make a token of any name. Check its token id.") : ""

            LogosComboBox {
                id: assetCombo
                objectName: "lezSendAsset"
                Layout.fillWidth: true
                implicitHeight: fromCombo.implicitHeight
                textRole: "label"
                valueRole: "key"
                // Read on every balance update, as the amounts change: kept while the choices are
                // the same, or the open list would close.
                readonly property string choices: JSON.stringify(
                    [{ key: "", label: Units.SYMBOL }].concat(d.tokens.map(
                        t => ({ key: t.key, label: [Tokens.title(t), Tokens.whereKept(t), Tokens.standing(t)]
                                                .filter(part => part.length > 0).join("  ·  ") }))))
                readonly property string assetKey: d.assetKey
                function showAsset() { currentIndex = Math.max(0, indexOfValue(assetKey)) }
                onChoicesChanged: { model = JSON.parse(choices); showAsset() }
                onAssetKeyChanged: showAsset()
                onActivated: d.assetKey = currentValue
            }
        }

        // To: paste someone's address (or keys), or pick one of your own accounts. Either way
        // one recipient, cleared with the x.
        LogosFormField {
            objectName: "lezSendToField"
            Layout.fillWidth: true
            // Locked to the send in flight while it runs.
            enabled: !root.transferPending
            label: qsTr("To")
            error: d.toPrivate && d.ownTo.length === 0 && d.typed.length > 0 && !d.toValid
                   ? qsTr("Paste the recipient's keys, as Copy keys on their private account gives "
                          + "them. A private account's address can't be paid.")
                   : ""
            help: d.makesHolding && d.token
                  ? qsTr("%1 has no %2 account yet. Sending makes one first, a second transaction with its own fee, paid by you.")
                    .arg(Format.shortenMiddle(d.ownTo.length > 0 ? Base58.encode(d.ownTo) : d.typed)).arg(Tokens.title(d.token))
                  : ""

            // The field and My accounts side by side; the button under the field, full width,
            // when the field would be too narrow beside it.
            LogosItemLayout {
                id: toRow
                Layout.fillWidth: true
                spacing: Theme.spacing.small
                minimumContentWidth: 240

                LogosTextField {
                    id: toField
                    objectName: "lezSendTo"
                    Layout.fillWidth: true
                    readOnly: d.ownTo.length > 0
                    onTextChanged: root.scheduleEstimate()
                    rightPadding: clearTo.visible ? clearTo.width + Theme.spacing.medium : Theme.spacing.medium
                    placeholderText: d.toPrivate ? qsTr("Recipient's keys")
                                                 : qsTr("Recipient's address")

                    LogosIconButton {
                        id: clearTo
                        objectName: "lezSendToClear"
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacing.small
                        anchors.verticalCenter: parent.verticalCenter
                        visible: toField.text.length > 0
                        flat: true
                        size: Theme.size.controlXSmall
                        iconSize: Theme.size.iconSmall
                        iconSource: LogosIcons.close
                        onClicked: d.clearTo()
                    }
                }

                meta: LogosButton {
                    id: myAccountsButton
                    objectName: "lezSendMyAccounts"
                    Layout.fillWidth: true
                    text: qsTr("My accounts")
                    enabled: d.ownChoices > 0
                    onClicked: ownAccountsMenu.popupUnder(toField)
                }
            }

            // Your accounts that can receive this type, without the one sending.
            LogosMenu {
                id: ownAccountsMenu
                objectName: "lezSendMyAccountsMenu"
                // As wide as the field it opens under, so the addresses have room; a sheet spans
                // the window on its own.
                onAboutToShow: if (!sheet) width = toField.width
                Instantiator {
                    id: ownAccounts
                    model: d.toPrivate ? root.privateAccountModel : root.publicAccountModel
                    delegate: LogosMenuItem {
                        id: ownItem
                        required property var model
                        readonly property string accountId: ownItem.model.accountId || ""
                        readonly property string name: fromCombo.nameFor(ownItem.model.name, ownItem.accountId)
                        visible: ownItem.accountId !== d.fromId
                        height: visible ? implicitHeight : 0
                        text: ownItem.name + "  ·  " + Format.shortenMiddle(Base58.encode(ownItem.accountId))
                        onTriggered: d.pickOwn(ownItem.accountId, ownItem.name)
                    }
                    onObjectAdded: function (index, object) {
                        ownAccountsMenu.insertItem(index, object)
                    }
                    onObjectRemoved: function (index, object) {
                        ownAccountsMenu.removeItem(object)
                    }
                }
            }
        }

        // Amount, with the token named inside the field and what the sender has under it.
        LogosFormField {
            Layout.fillWidth: true
            // Locked to the send in flight while it runs.
            enabled: !root.transferPending
            label: qsTr("Amount")
            help: fromCombo.visible && d.assetBalance.length > 0
                  ? qsTr("%1 available").arg(d.assetAmount(d.assetBalance)) : ""

            RowLayout {
                objectName: "lezSendAvailable"
                spacing: Theme.spacing.small

                LogosTextField {
                    id: amountField
                    objectName: "lezSendAmount"
                    Layout.fillWidth: true
                    rightPadding: unitLabel.implicitWidth + 2 * Theme.spacing.medium
                    // Follows the locale too: the validator refuses the other
                    // separator, so a hardcoded "0.00" would show an example the
                    // field will not accept wherever ',' is the decimal point.
                    placeholderText: d.decimals > 0 ? "0" + Qt.locale().decimalPoint + "00" : "0"
                    validator: RegularExpressionValidator { regularExpression: Units.inputRegExp(Qt.locale(), d.decimals) }
                    onTextChanged: root.scheduleEstimate()

                    LogosText {
                        id: unitLabel
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacing.medium
                        anchors.verticalCenter: parent.verticalCenter
                        text: !d.token ? Units.SYMBOL : Tokens.isListed(d.token) ? d.token.symbol : qsTr("base units")
                        textFormat: Text.PlainText
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                }

                LogosButton {
                    objectName: "lezSendMax"
                    visible: root.estimatesFees
                    // Waits out a background refresh too: Max and the refresh share the
                    // estimator's generation counter, so Max mid-refresh would drop the
                    // refresh's answer and leave `refreshing` stuck.
                    enabled: !root.transferPending && !d.estimating && !d.refreshing
                    text: qsTr("Max")
                    onClicked: root.fillMax()
                }
            }
        }

        // The fee: a choice like the Ethereum wallet's, then what this send costs, estimated by
        // a dry run as the form is filled in; anything that would stop it is the field's error.
        LogosFormField {
            objectName: "lezSendFeeBlock"
            Layout.fillWidth: true
            // Locked to the send in flight while it runs.
            enabled: !root.transferPending
            label: qsTr("Network fee")
            visible: root.estimatesFees
            // Ours first, in plain words; the sequencer's own reason only when we have none.
            error: d.overBalance ? qsTr("More than this account holds (%1).").arg(d.assetAmount(d.assetBalance))
                 : d.estimating ? ""
                 : d.recipientNotAdmitted
                   ? qsTr("This account hasn't received anything yet. Ask the owner for their initial key, or have them bridge in first.")
                 : d.cantCover
                   ? (d.sendableLepta.length > 0 && d.sendableLepta !== "0"
                      ? qsTr("Not enough for this amount plus the fee. You can send up to %1.").arg(Units.format(d.sendableLepta))
                      : d.makesHolding ? qsTr("Not enough to cover both fees (about %1).").arg(Units.format(d.neededLepta))
                                       : qsTr("Not enough to cover the fee."))
                 : d.maxFeeTooLow ? qsTr("Pay at most is below the least the sequencer accepts (%1).").arg(Units.format(d.leastMaxFee))
                 : d.revertReason.length > 0 ? qsTr("This send would fail: %1").arg(root.plainRevert(d.revertReason))
                 : d.estimateCode === 12 && !d.token ? qsTr("Not enough in this account for this amount.")
                 : d.estimateCode === 21 || d.estimateCode === 12 ? qsTr("Not enough to cover the fee.")
                 : d.estimateError

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing.small

                RowLayout {
                    spacing: Theme.spacing.large
                    Repeater {
                        model: [["low", qsTr("Low")], ["market", qsTr("Market")], ["fast", qsTr("Fast")]]
                        LogosRadioButton {
                            id: tierOption
                            required property var modelData
                            objectName: "lezFeeTier_" + tierOption.modelData[0]
                            text: tierOption.modelData[1]
                            checked: d.tier === tierOption.modelData[0]
                            onClicked: d.tier = tierOption.modelData[0]
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacing.small
                    LogosText {
                        objectName: "lezSendFeeLine"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: d.estimating ? qsTr("Estimating…")
                            : d.feeLepta.length > 0
                              ? (d.makesHolding ? qsTr("≈ %1 for the first of two transactions") : qsTr("≈ %1"))
                                .arg(Units.format(d.feeLepta))
                            : root.transferPending ? qsTr("The fee is estimated again after this send.")
                            : d.sendEnabled ? "" : qsTr("Shown once To and Amount are filled in.")
                        visible: text.length > 0
                        color: d.feeLepta.length > 0 && !d.estimating && !d.refreshing ? Theme.palette.text
                                                                                       : Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    LogosIconButton {
                        id: feeRefresh
                        objectName: "lezFeeRefresh"
                        visible: d.feeLepta.length > 0 || d.estimateError.length > 0
                        enabled: !d.estimating && !d.refreshing && !root.transferPending
                        flat: true
                        size: Theme.size.controlXSmall
                        iconSize: Theme.size.iconSmall
                        iconSource: LogosIcons.refresh
                        onClicked: root.runEstimate(true)
                        LogosToolTip {
                            text: qsTr("Refresh the fee. It also updates every 15 seconds.")
                            visible: feeRefresh.hovered
                            delay: 400
                        }
                    }
                }
                LogosText {
                    objectName: "lezSendTotalLine"
                    Layout.fillWidth: true
                    visible: !d.estimating && d.totalLepta.length > 0 && !d.cantCover
                    wrapMode: Text.WordWrap
                    text: d.balanceAfter.length > 0
                          ? qsTr("Total ≈ %1 · Balance after ≈ %2").arg(Units.format(d.totalLepta)).arg(Units.format(d.balanceAfter))
                          : qsTr("Total ≈ %1").arg(Units.format(d.totalLepta))
                    color: Theme.palette.textSecondary
                    font.pixelSize: Theme.typography.secondaryText
                }
                LogosText {
                    objectName: "lezSendHeldLine"
                    Layout.fillWidth: true
                    visible: !d.estimating && d.heldLepta.length > 0 && d.feeLepta.length > 0
                             && Units.compareLepta(d.heldLepta, d.feeLepta) > 0
                    wrapMode: Text.WordWrap
                    text: qsTr("Up to %1 is held while it's sent; what isn't used comes back.").arg(Units.format(d.heldLepta))
                          + (d.publicFee ? "" : " " + qsTr("Unused amounts under 0.001 go to the block producer."))
                    color: Theme.palette.textTertiary
                    font.pixelSize: Theme.typography.secondaryText
                }
                LogosText {
                    objectName: "lezSendTierHint"
                    Layout.fillWidth: true
                    visible: d.tier !== "market"
                    wrapMode: Text.WordWrap
                    text: d.tier === "low"
                          ? qsTr("Low holds less, but the send fails if fees climb fast before it's in a block.")
                          : qsTr("Fast holds more for the fee, so the send still goes through if fees climb for 10 blocks.")
                    color: Theme.palette.textTertiary
                    font.pixelSize: Theme.typography.secondaryText
                }
                LogosText {
                    objectName: "lezSendPrivateCost"
                    Layout.fillWidth: true
                    visible: !d.isPublicTab
                    wrapMode: Text.WordWrap
                    text: qsTr("Private sends carry a proof, so they cost more than public ones.")
                    color: Theme.palette.textTertiary
                    font.pixelSize: Theme.typography.secondaryText
                }

                LogosButton {
                    objectName: "lezFeeAdvancedToggle"
                    Layout.alignment: Qt.AlignLeft
                    compact: true
                    text: qsTr("Advanced")
                    trailingIcon.source: d.showAdvanced ? LogosIcons.triangleUp : LogosIcons.triangleDown
                    onClicked: d.showAdvanced = !d.showAdvanced
                }

                // The fee's parameters, in plain words; empty keeps what the choice above sets.
                // The placeholders show what the estimate used.
                GridLayout {
                    objectName: "lezFeeAdvanced"
                    Layout.fillWidth: true
                    visible: d.showAdvanced
                    columns: 2
                    columnSpacing: Theme.spacing.medium
                    rowSpacing: Theme.spacing.small

                    LogosText {
                        visible: d.isPublicTab
                        text: qsTr("Gas limit")
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    LogosTextField {
                        id: advGasLimitField
                        objectName: "lezFeeGasLimit"
                        visible: d.isPublicTab
                        Layout.fillWidth: true
                        placeholderText: d.fee && d.fee.gas_limit !== undefined ? String(d.fee.gas_limit) : ""
                        validator: RegularExpressionValidator { regularExpression: /^[0-9]*$/ }
                        onTextChanged: root.scheduleEstimate()
                    }

                    LogosText {
                        visible: d.isPublicTab
                        text: qsTr("Pay at most (%1)").arg(Units.SYMBOL)
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    LogosTextField {
                        id: advMaxFeeField
                        objectName: "lezFeeMaxFee"
                        visible: d.isPublicTab
                        Layout.fillWidth: true
                        placeholderText: d.fee && d.fee.max_fee ? Units.formatPlain(String(d.fee.max_fee)) : ""
                        validator: RegularExpressionValidator { regularExpression: Units.inputRegExp() }
                        onTextChanged: root.scheduleEstimate()
                    }

                    LogosText {
                        visible: d.tipsCounted
                        text: qsTr("Tip to the block producer (%1)").arg(Units.SYMBOL)
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    LogosTextField {
                        id: advTipField
                        objectName: "lezFeeTip"
                        visible: d.tipsCounted
                        Layout.fillWidth: true
                        placeholderText: d.fee && d.fee.tip !== undefined ? Units.formatPlain(String(d.fee.tip)) : ""
                        validator: RegularExpressionValidator { regularExpression: Units.inputRegExp() }
                        onTextChanged: root.scheduleEstimate()
                    }

                    LogosText {
                        text: qsTr("Cover fee rises for (blocks)")
                        color: Theme.palette.textSecondary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    LogosTextField {
                        id: advHeadroomField
                        objectName: "lezFeeHeadroom"
                        Layout.fillWidth: true
                        placeholderText: d.dryRun && d.dryRun.headroom_blocks !== undefined ? String(d.dryRun.headroom_blocks) : ""
                        validator: RegularExpressionValidator { regularExpression: /^[0-9]*$/ }
                        onTextChanged: root.scheduleEstimate()
                    }

                    LogosText {
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        visible: d.leastMaxFee.length > 0
                        wrapMode: Text.WordWrap
                        text: qsTr("The sequencer accepts at least %1 as Pay at most.").arg(Units.format(d.leastMaxFee))
                        color: Theme.palette.textTertiary
                        font.pixelSize: Theme.typography.secondaryText
                    }
                }
            }
        }

        LogosButton {
            id: sendButton
            objectName: "lezSendButton"
            Layout.fillWidth: true
            TextMetrics {
                id: longProofText
                font: sendButton.font
                text: qsTr("Generating proof… %1. It can take several minutes.").arg("00:00")
            }
            // Off and saying so from the press until there is a result to show.
            text: !root.transferPending ? qsTr("Send")
                  : root.transferProving
                    // The shorter words when the longer don't fit, so the clock isn't cut off.
                    // Measured 3:25 and 5:44 on the same machine (2026-12-04): no promise of a
                    // range, the clock shows it's moving.
                    ? (longProofText.advanceWidth + leftPadding + rightPadding <= width
                       ? qsTr("Generating proof… %1. It can take several minutes.")
                       : qsTr("Generating proof… %1")).arg(d.clock(d.pendingSeconds))
                    : root.transferMaking ? qsTr("Making the recipient's account… %1").arg(d.clock(d.pendingSeconds))
                    : qsTr("Sending…")
            font.pixelSize: Theme.typography.secondaryText
            // Off until the fee is calculated, and while it shows a problem.
            enabled: d.sendEnabled && d.feeReady && !d.blocked
            // Primary once the form is filled in and the estimate is clean.
            variant: d.valid ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary
            onClicked: {
                var req = d.currentRequest()
                if (!req) return
                d.awaitingResult = true
                if (d.token) {
                    root.transferTokenRequested(...req.args, d.makesHolding)
                    return
                }
                var fromId = req.args[0]
                var to = req.args[1]
                var amount = req.args[2]
                var own = d.ownTo.length > 0
                if (d.isPublicTab)
                    root.transferPublicRequested(fromId, to, amount)
                else if (d.isPrivateTab)
                    own ? root.transferPrivateOwnedRequested(fromId, to, amount)
                        : root.transferPrivateRequested(fromId, to, amount)
                else if (d.isShieldedTab)
                    own ? root.transferShieldedOwnedRequested(fromId, to, amount)
                        : root.transferShieldedRequested(fromId, to, amount)
                else if (d.isDeshieldedTab)
                    root.transferDeshieldedRequested(fromId, to, amount)
            }
        }

        Item {
            Layout.fillHeight: true
        }
    }
}
