pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts
import "views"
import "popups"
import "explorer"
import "explorer/ExplorerStatus.js" as ExplorerStatus

Rectangle {
    id: root
    objectName: "lezWalletRoot"

    readonly property var backend: logos.module("phi_lez_wallet_ui")
    readonly property var accountModel: logos.model("phi_lez_wallet_ui", "accountModel")
    readonly property var publicAccountModel: logos.model("phi_lez_wallet_ui", "filteredAccountModel")
    readonly property var privateAccountModel: logos.model("phi_lez_wallet_ui", "privateAccountModel")
    property bool ready: false

    Connections {
        target: logos
        function onViewModuleReadyChanged(moduleName, isReady) {
            if (moduleName === "phi_lez_wallet_ui")
                root.ready = isReady && root.backend !== null
        }
    }

    // Map wallet FFI error codes to user-facing strings. Matches lssa/core-ffi FfiOperationError enum.
    QtObject {
        id: ffiErrors
        readonly property var codeToMessage: ({
            0: qsTr("Success"),
            1: qsTr("Invalid argument (null pointer)"),
            2: qsTr("Invalid UTF-8 string"),
            3: qsTr("Invalid argument (malformed or unappiable)"),
            4: qsTr("Sequencer not initialized"),
            5: qsTr("Wallet not initialized"),
            6: qsTr("Configuration error"),
            7: qsTr("Storage or persistence error"),
            8: qsTr("Network or RPC error"),
            9: qsTr("Query failed"),
            10: qsTr("Account not found"),
            11: qsTr("Key not found for account"),
            12: qsTr("Insufficient funds"),
            13: qsTr("Invalid account ID format"),
            14: qsTr("Runtime error"),
            15: qsTr("Password required but not provided"),
            16: qsTr("Block synchronization error"),
            17: qsTr("Serialization error"),
            18: qsTr("Invalid type conversion"),
            19: qsTr("Invalid key value"),
            20: qsTr("Invalid program bytecode"),
            // Fee-admission refusal: distinct from 9, which is the transfer amount check.
            21: qsTr("Insufficient balance to cover the transaction fee"),
            22: qsTr("Not supported"),
            23: qsTr("Response too big"),
            24: qsTr("Message not found"),
            25: qsTr("Wrong password, does not open the wallet storage, or the storage is corrupted"),
            26: qsTr("Would revert"),
            99: qsTr("Internal error")
        })
        function format(errorMessage) {
            if (!errorMessage || typeof errorMessage !== "string")
                return errorMessage || ""
            var match = errorMessage.match(/wallet FFI error (\d+)/)
            if (match) {
                var code = match[1]
                var msg = codeToMessage[code]
                if (msg)
                    return msg
                return qsTr("Wallet error (code %1)").arg(code)
            }
            return errorMessage
        }

        // Parse a transfer result JSON string and write it to the app view.
        function applyTransferResult(view, raw) {
            var msg = raw || ""
            var isError = false
            try {
                var obj = JSON.parse(raw)
                if (obj.success) {
                    msg = obj.tx_hash ? qsTr("Success. Tx: %1").arg(obj.tx_hash) : qsTr("Success.")
                } else if (obj.error) {
                    msg = ffiErrors.format(obj.error)
                    isError = true
                }
            } catch (e) {
                if (msg.length > 0) isError = true
            }
            view.transferResult = msg
            view.transferResultIsError = isError
            view.transferTxHash = (obj && obj.tx_hash) ? obj.tx_hash : ""
        }
    }

    QtObject {
        id: d
        readonly property bool isWalletOpen: root.backend && root.backend.isWalletOpen
        // A new account is being made: its New account button says Creating… until the
        // account shows in its list (a private one takes ~20 s after the call returns), the
        // call fails, or two minutes pass.
        property bool creatingPublicAccount: false
        property bool creatingPrivateAccount: false
        property int publicCountAtCreate: 0
        property int privateCountAtCreate: 0
        // Seconds each create has waited, each its own: starting one doesn't reset the other.
        property int publicCreateTicks: 0
        property int privateCreateTicks: 0
        readonly property int createTimeoutTicks: 120
        function countOf(model) { return model && model.rowCount ? model.rowCount() : 0 }
        // lez_core answers "" when it couldn't make the account: that is a failure, not a
        // success with the account still to come.
        function createFailed(isPublic, error) {
            if (isPublic) d.creatingPublicAccount = false
            else d.creatingPrivateAccount = false
            console.warn(isPublic ? "createAccountPublic failed:" : "createAccountPrivate failed:", error || "")
            d.showNotice(LogosNotice.Error, isPublic ? qsTr("Couldn't create a public account. Try again in a moment.")
                                                     : qsTr("Couldn't create a private account. Try again in a moment."))
        }
        // Until this is true the backend has not finished deciding whether there
        // is a wallet to open, so "not open" carries no information yet.
        readonly property bool isStartupResolved: root.backend !== null && root.backend.isStartupResolved
        // A saved wallet waits for its password before it can open.
        readonly property bool needsPassword: root.backend !== null && root.backend.needsPassword

        onIsStartupResolvedChanged: if (root.ready) updateStack(isWalletOpen)
        onNeedsPasswordChanged: if (root.ready) updateStack(isWalletOpen)

        property var currentComponent: null
        // The app itself is on screen: the wallet is open and its recovery phrase, if it was
        // just made, has been acknowledged. Until then the way in stays full screen.
        readonly property bool appShown: currentComponent === mainView
        onAppShownChanged: d.syncPrompts()
        // Another app's request is on screen: one at a time, whichever intent it is of.
        readonly property bool requestShown: receiveDepositDialog.visible || selectAccountDialog.visible
                                             || automateAccountDialog.visible
        function syncPrompts() {
            depositPrompt.sync()
            selectPrompt.sync()
            automatePrompt.sync()
        }

        function updateStack(walletOpen) {
            const target = !isStartupResolved ? loadingView
                         : (walletOpen ? mainView : onboardingView)
            if (currentComponent === target)
                return
            currentComponent = target
            stackView.replace(target)
        }

        // Why the last Save of a deposit channel in Settings didn't go through, "" if it did,
        // and whether the backend confirmed it.
        property string channelSaveError: ""
        property bool channelSaved: false

        property string noticeMessage: ""
        property int noticeSeverity: LogosNotice.Error
        function showNotice(severity, message) {
            if (!message || message.length === 0) {
                noticeMessage = ""
                bottomNotice.shown = false
                return
            }
            noticeSeverity = severity
            noticeMessage = message
            bottomNotice.show()
        }
    }

    // A notice raised at startup (saved files gone, a wallet that can't be read) can come before
    // the view is connected: show what the backend holds once it is ready.
    onReadyChanged: {
        d.syncPrompts()
        if (!ready) return
        asks.attach(root.backend.askOutcomes)
        d.updateStack(d.isWalletOpen)
        d.showNotice(LogosNotice.Error, root.backend.notice)
    }

    Component.onCompleted: {
        root.ready = root.backend !== null
            && logos.isViewModuleReady("phi_lez_wallet_ui")
        if (root.ready) d.updateStack(d.isWalletOpen)
        if (root.backend)
            d.showNotice(LogosNotice.Error, root.backend.notice)
    }

    Connections {
        target: root.backend
        enabled: root.backend !== null
        function onNoticeChanged() {
            d.showNotice(LogosNotice.Error, root.backend.notice)
        }
    }

    color: Theme.palette.background

    // Dry runs for the Send form's inline fee: the same backend slot a send would use, with
    // dryRun set. Every request is answered; the form drops answers it no longer needs, so an
    // estimate and a Max running at once can't swallow each other's answer.
    QtObject {
        id: estimator

        function run(slotName, slotArgs, feeParamsJson, onResult) {
            if (!root.backend || typeof root.backend[slotName] !== "function") {
                onResult({ ok: false, error: "", report: null })
                return
            }
            logos.watch(root.backend[slotName](slotArgs[0], slotArgs[1], slotArgs[2], feeParamsJson, true),
                function(raw) {
                    var obj = null
                    try { obj = JSON.parse(raw) } catch (e) {}
                    if (obj && obj.success && obj.is_dry_run) {
                        onResult({ ok: true, report: obj, error: "", code: 0 })
                    } else {
                        var message = obj && obj.error ? obj.error : raw
                        var m = String(message || "").match(/wallet FFI error (\d+)/)
                        // detail: the wallet's own words, which the code alone loses.
                        onResult({ ok: false, report: null, error: ffiErrors.format(message),
                                   code: m ? parseInt(m[1]) : -1, detail: String(message || "") })
                    }
                },
                function(error) {
                    onResult({ ok: false, report: null, error: qsTr("Error: %1").arg(error) })
                })
        }
    }

    // One send at a time, with the fee the Send form shows (Low / Market / Fast and any
    // Advanced overrides): the form estimates it inline, so there is no review step.
    QtObject {
        id: sendFlow

        property var dashboard: null
        // The backend slot and its (from, to, amount) arguments.
        property string slot: ""
        property var args: []
        // Whether the real send generates a proof, which takes a while.
        property bool proves: false

        function begin(view, slotName, slotArgs, generatesProof) {
            if (!root.backend) return
            dashboard = view
            slot = slotName
            args = slotArgs
            proves = generatesProof
            send(view.feeParams || "")
        }

        function send(feeParamsJson) {
            // Pending for every send, so the button is off and the page says so until the
            // result: a public send makes no proof but still takes a few seconds.
            dashboard.transferPending = true
            dashboard.transferProving = proves
            root.walletProving = proves
            logos.watch(root.backend[slot](args[0], args[1], args[2], feeParamsJson, false),
                function(raw) { sendFlow.finish(raw) },
                function(error) { sendFlow.finish(JSON.stringify({ success: false, error: qsTr("Error: %1").arg(error) })) })
        }

        function finish(raw) {
            root.walletProving = false
            dashboard.transferPending = false
            ffiErrors.applyTransferResult(dashboard, raw)
        }
    }

    // What the views show about a public account, keyed by its account id (hex): its initial key,
    // and whether the chain has it yet. Views ask with accountInfoWanted; answers land here.
    //   commitment: the 32-byte key commitment (64 hex), "" until known
    //   initialKey: what the LEZ command-line wallet's --to-initial-key takes: borsh SigningKeyState,
    //               00 (Schnorr, the only kind this wallet makes) + commitment; "" until known
    //   onChain:    "yes" once the sequencer returns the account; "unknown" otherwise (lez_core
    //               can't tell "not on chain" from "unreachable"); "" while the first check runs
    QtObject {
        id: accountInfoStore

        property var entries: ({})

        function put(accountIdHex, fields) {
            const next = Object.assign({}, accountInfoStore.entries)
            next[accountIdHex] = Object.assign({ commitment: "", initialKey: "", onChain: "" },
                                               next[accountIdHex] || {}, fields)
            accountInfoStore.entries = next
        }

        function want(accountIdHex) {
            const id = String(accountIdHex || "")
            if (!root.backend || !/^[0-9a-fA-F]{64}$/.test(id)) return
            const known = accountInfoStore.entries[id]
            if (!known) accountInfoStore.put(id, {})
            if (!known || known.commitment.length === 0) {
                // Kept per account id, so a reply that arrives after the picker moved on lands
                // on its own account and never shows under another.
                deposit.lookup(id,
                    function (commitment) {
                        accountInfoStore.put(id, { commitment: commitment, initialKey: "00" + commitment })
                    },
                    function (message) { console.warn("deposit key lookup failed:", message) })
            }
            if (!known || known.onChain !== "yes") accountInfoStore.checkOnChain(id)
        }

        function checkOnChain(id) {
            logos.watch(root.backend.publicAccountOnChain(id),
                function (answer) { accountInfoStore.put(id, { onChain: answer === "yes" ? "yes" : "unknown" }) },
                function (err) { accountInfoStore.put(id, { onChain: "unknown" }) })
        }

        // A sync can bring an account its first credit: ask again for the ones not seen yet.
        function refresh() {
            if (!root.backend) return
            for (const id in accountInfoStore.entries)
                if (accountInfoStore.entries[id].onChain !== "yes") accountInfoStore.checkOnChain(id)
        }
    }

    Connections {
        target: root.backend
        enabled: root.backend !== null
        // Once a sync has caught up, not on every chunk of it.
        function onLastSyncedBlockChanged() {
            if (root.backend.lastSyncedBlock >= root.backend.currentBlockHeight)
                accountInfoStore.refresh()
        }
    }

    // What the backend's asks came to (askOutcomes): it asks other apps through intents_module,
    // from the person's click; the words are here. The backend keeps the last outcome of each
    // intent, counted, so what ended while the view wasn't connected shows once it is again.
    QtObject {
        id: asks

        // The backend whose outcomes these are, and how many of each intent's were shown.
        property string instance: ""
        property var shown: ({})
        // Connected before: then an outcome the backend holds may be new to this view.
        property bool connectedBefore: false

        // The view is connected. The first time, what the backend holds is from before this view,
        // and isn't shown; after that, what ended meanwhile is.
        function attach(held) {
            if (connectedBefore) {
                sync(held)
                return
            }
            connectedBefore = true
            instance = (held && held.instance) || ""
            const counts = {}
            for (const intent in (held || {}))
                if (intent !== "instance") counts[intent] = held[intent].n || 0
            shown = counts
        }

        // Each outcome the view hasn't shown. A backend that came back counts from 1 again.
        function sync(held) {
            if (!held) return
            if ((held.instance || "") !== instance) {
                instance = held.instance || ""
                shown = {}
            }
            const counts = Object.assign({}, shown)
            for (const intent in held) {
                const o = held[intent]
                if (intent === "instance" || !o || (o.n || 0) <= (counts[intent] || 0)) continue
                counts[intent] = o.n
                shown = counts
                show(intent, o.outcome, o.data || {})
            }
        }

        function show(intent, outcome, data) {
            if (intent === "blockchain.bridge") {
                bridgeIn.answered(outcome)
            } else if (intent === "blockchain.receive_address") {
                root.receiveAddressAnswer = { n: (root.receiveAddressAnswer ? root.receiveAddressAnswer.n : 0) + 1,
                                              outcome: outcome, address: data.address || "", label: data.label || "" }
            } else if (intent === "basecamp.apps.launch") {
                console.log("[lez] basecamp.apps.launch blockchain_ui:", outcome)
            }
        }
    }

    Connections {
        target: root.backend
        enabled: root.backend !== null && root.ready
        function onAskOutcomesChanged() { asks.sync(root.backend.askOutcomes) }
    }

    // LEZ → L1's "Choose in Blockchain app" (blockchain.receive_address): {n, outcome, address,
    // label}, n counting the answers.
    property var receiveAddressAnswer: null

    // L1 → LEZ from the Bridge tab: opens the Blockchain app's Bridge with this account as the
    // recipient (blockchain.bridge, asked by the backend with the account's deposit code). The
    // outcome goes back to the tab as a note.
    QtObject {
        id: bridgeIn

        property string note: ""
        property bool noteIsError: false

        function setNote(text, isError) {
            bridgeIn.note = text
            bridgeIn.noteIsError = isError
        }

        // label: the account's name, which the Blockchain app shows for the recipient instead
        // of a raw id.
        function request(accountIdHex, label) {
            bridgeIn.setNote("", false)
            if (root.backend)
                root.backend.askBridge(accountIdHex, label)
        }

        function answered(outcome) {
            if (outcome === "ok")
                bridgeIn.setNote(qsTr("Opened in the Blockchain app: choose the amount there and confirm."), false)
            else if (outcome === "cancelled")
                bridgeIn.setNote(qsTr("Cancelled."), false)
            else if (outcome === "no_target")
                bridgeIn.setNote(qsTr("Couldn't read this account's key or the deposit channel yet. Try again in a moment."), true)
            else if (outcome === "unavailable")
                bridgeIn.setNote(qsTr("The Blockchain app isn't installed. Install it from Package Manager, then try again."), true)
            else if (outcome === "failed" || outcome === "timeout")
                bridgeIn.setNote(qsTr("Couldn't reach the Blockchain app. It may still open; if not, try again."), true)
            else
                bridgeIn.setNote(qsTr("The Blockchain app didn't open: %1").arg(outcome), true)
        }
    }

    // A public account's key commitment, checked to be 64 hex characters, for the Bridge tab
    // (accountInfoStore). The backend reads it again for what it hands other apps.
    QtObject {
        id: deposit

        function lookup(accountIdHex, onCommitment, onError) {
            if (!root.backend) { onError(qsTr("Wallet backend unavailable.")); return }
            logos.watch(root.backend.getPublicAccountKey(accountIdHex),
                function (key) {
                    const commitment = String(key || "").trim().toLowerCase()
                    if (/^[0-9a-f]{64}$/.test(commitment))
                        onCommitment(commitment)
                    else
                        onError(qsTr("Couldn't read this account's key. Is the account synced?"))
                },
                function (err) { onError(qsTr("Error: %1").arg(err)) })
        }
    }

    // Another app asks where a deposit from the Logos Blockchain should land
    // (lez.choose_deposit_account). The backend holds the request (depositRequest, one at a time:
    // a newer one replaces the one waiting) and answers it; the person picks a public account
    // here, and the answer carries its deposit code and the network's deposit channel, so the
    // requester never builds either. A request that arrives before the app is shown waits until
    // it is; on a network without a deposit channel it is refused, and a notice says so.
    QtObject {
        id: depositPrompt

        objectName: "depositPrompt"

        readonly property string request: root.backend ? root.backend.depositRequest : ""
        readonly property string requester: root.backend ? root.backend.depositRequester : ""
        // The request the dialog answers.
        property string shown: ""
        // The request the backend is asked about before the dialog opens for it.
        property string presenting: ""

        onRequestChanged: sync()

        function sync() {
            // Up from open() on, sliding in included, until it starts to close.
            const showing = receiveDepositDialog.visible && !receiveDepositDialog.closing
            if (request.length === 0) {
                // Answered, replaced and gone, given up on by intents_module, or the app closes.
                if (showing)
                    receiveDepositDialog.finish()     // closes without declining
                shown = ""
                return
            }
            if (showing) {
                // A newer request took the dialog: it names that app now, and answers it.
                if (shown !== request) {
                    shown = request
                    receiveDepositDialog.retarget(requester)
                }
                return
            }
            // Closing: shown once it has closed (onClosed), after its decline went out.
            if (d.requestShown || !root.ready || !d.appShown
                    || presenting === request)
                return
            // The network has no deposit channel: the backend refuses rather than answer without
            // one, and this says where to set it.
            const req = request
            const asker = requester
            presenting = req
            logos.watch(root.backend.presentDepositRequest(req),
                function (why) {
                    if (presenting === req) presenting = ""
                    if (why === "no_channel") {
                        d.showNotice(LogosNotice.Warning,
                                     qsTr("%1 asked for an account to deposit into, but no deposit channel is set for %2. Set it in Settings, then try again.")
                                         .arg(asker.length > 0 ? asker : qsTr("An app"))
                                         .arg(root.networkNameOf(root.networkKey) || qsTr("this network")))
                        return
                    }
                    if (why !== "" || req !== request || d.requestShown)
                        return
                    shown = req
                    receiveDepositDialog.requesterName = asker
                    receiveDepositDialog.open()
                },
                function (err) {
                    if (presenting === req) presenting = ""
                    console.warn("presentDepositRequest failed:", err)
                })
        }

        function answer(accountIdHex) {
            const req = shown
            logos.watch(root.backend.answerDepositRequest(req, accountIdHex),
                function (why) {
                    if (req !== shown) return
                    if (why === "")
                        receiveDepositDialog.finish()
                    else if (why === "key")
                        receiveDepositDialog.fail(qsTr("Couldn't read this account's key. Is the account synced?"))
                    else if (why === "no_channel")
                        receiveDepositDialog.fail(qsTr("No deposit channel is set for this network. Set it in Settings."))
                    // "replaced": the request is gone, and sync() closes or retargets the dialog.
                },
                function (err) { if (req === shown) receiveDepositDialog.fail(qsTr("Error: %1").arg(err)) })
        }

        function decline() {
            if (shown.length > 0 && root.backend)
                root.backend.declineDepositRequest(shown)
        }
    }

    // Another app asks the person to choose which of their accounts it may name
    // (lez.accounts.select, LIP 601). As above: the backend holds the request (selectRequest, one at
    // a time) and answers it; the person picks here, from the public accounts, none chosen to start
    // with, and the answer names only what was picked. A request that arrives before the app is
    // shown waits until it is, so a locked wallet is unlocked first; on a network other than the
    // chain the request names the backend refuses it, and a notice says so.
    QtObject {
        id: selectPrompt

        objectName: "selectPrompt"

        readonly property string request: root.backend ? root.backend.selectRequest : ""
        readonly property string requester: root.backend ? root.backend.selectRequester : ""
        readonly property string purpose: root.backend ? root.backend.selectPurpose : ""
        readonly property bool many: root.backend ? root.backend.selectMany : false
        // The request the dialog answers.
        property string shown: ""
        // The request the backend is asked about before the dialog opens for it.
        property string presenting: ""

        onRequestChanged: sync()

        function sync() {
            const showing = selectAccountDialog.visible && !selectAccountDialog.closing
            if (request.length === 0) {
                // Answered, replaced and gone, expired, given up on by intents_module, or the app closes.
                if (showing)
                    selectAccountDialog.finish()     // closes without declining
                shown = ""
                return
            }
            if (showing) {
                // A newer request took the dialog: it names that app now, and answers it.
                if (shown !== request) {
                    shown = request
                    selectAccountDialog.retarget(requester, purpose, root.networkNameOf(root.networkKey), many)
                }
                return
            }
            // Closing: shown once it has closed (onClosed), after its decline went out.
            if (d.requestShown || !root.ready || !d.appShown
                    || presenting === request)
                return
            const req = request
            const asker = requester
            const words = purpose
            const takesMany = many
            presenting = req
            logos.watch(root.backend.presentSelectRequest(req),
                function (why) {
                    if (presenting === req) presenting = ""
                    if (why === "chain") {
                        d.showNotice(LogosNotice.Warning,
                                     qsTr("%1 asked for an account on another network than %2, so it was refused.")
                                         .arg(asker.length > 0 ? asker : qsTr("An app"))
                                         .arg(root.networkNameOf(root.networkKey) || qsTr("this one")))
                        return
                    }
                    if (why !== "" || req !== request || d.requestShown)
                        return
                    shown = req
                    selectAccountDialog.requesterName = asker
                    selectAccountDialog.purpose = words
                    selectAccountDialog.networkName = root.networkNameOf(root.networkKey)
                    selectAccountDialog.many = takesMany
                    selectAccountDialog.open()
                },
                function (err) {
                    if (presenting === req) presenting = ""
                    console.warn("presentSelectRequest failed:", err)
                })
        }

        function answer(accountIdsJson) {
            const req = shown
            logos.watch(root.backend.answerSelectRequest(req, accountIdsJson),
                function (why) {
                    if (req !== shown) return
                    if (why === "")
                        selectAccountDialog.finish()
                    else if (why === "unknown" || why === "invalid")
                        selectAccountDialog.fail(qsTr("That choice isn't possible. Choose again."))
                    // "replaced" and "expired": the request is gone, and sync() closes or retargets the dialog.
                },
                function (err) { if (req === shown) selectAccountDialog.fail(qsTr("Error: %1").arg(err)) })
        }

        function decline() {
            if (shown.length > 0 && root.backend)
                root.backend.declineSelectRequest(shown)
        }
    }

    // Another app asks the person to let a module sign with one of their accounts by itself
    // (lez.accounts.automate). As above, but a newer request never takes the sheet over: it is closed, and
    // the newer one opens its own, so that Allow answers what the person read.
    QtObject {
        id: automatePrompt

        objectName: "automatePrompt"

        readonly property string request: root.backend ? root.backend.automateRequest : ""
        // The request the sheet answers.
        property string shown: ""
        // The request the backend is asked about before the sheet opens for it.
        property string presenting: ""

        onRequestChanged: sync()

        function sync() {
            if (automateAccountDialog.visible) {
                // Allowed: it stays until the module answered, and then closes.
                if (!automateAccountDialog.closing && !(automateAccountDialog.busy && root.ready) && shown !== request)
                    automateAccountDialog.finish()
                return
            }
            if (request.length === 0 || d.requestShown || !root.ready || !d.appShown || presenting === request)
                return
            const req = request
            const asker = root.backend.automateRequester
            const asked = root.backend.automateAsked
            presenting = req
            logos.watch(root.backend.presentAutomateRequest(req),
                function (why) {
                    if (presenting === req) presenting = ""
                    if (why === "account") {
                        d.showNotice(LogosNotice.Warning,
                                     qsTr("%1 asked to sign with an account this wallet doesn't have, so it was refused.")
                                         .arg(asker.length > 0 ? asker : qsTr("An app")))
                        return
                    }
                    if (why !== "" || req !== request || d.requestShown)
                        return
                    shown = req
                    automateAccountDialog.requesterName = asker
                    automateAccountDialog.asked = asked
                    automateAccountDialog.open()
                },
                function (err) {
                    if (presenting === req) presenting = ""
                    console.warn("presentAutomateRequest failed:", err)
                })
        }

        function allow(expiresAt) {
            const req = shown
            logos.watch(root.backend.allowAutomateRequest(req, expiresAt),
                function (why) {
                    if (req !== shown || why === "") return     // on its way: answered() ends it
                    automateAccountDialog.fail(why === "expiry" ? qsTr("That end has passed. Decline, and ask again.")
                                             : why === "unsaved" ? qsTr("This couldn't be saved on this computer, so nothing was allowed.")
                                             : qsTr("This request is over. Ask again from %1.").arg(automateAccountDialog.appName))
                    sync()
                },
                function (err) { if (req === shown) automateAccountDialog.fail(qsTr("Error: %1").arg(err)) })
        }

        // The module answered, or didn't in time.
        function answered(req, outcome) {
            if (req === shown && automateAccountDialog.busy)
                automateAccountDialog.finish()
            if (outcome === "refused")
                d.showNotice(LogosNotice.Error, qsTr("%1 refused this, so nothing new was allowed.")
                                                    .arg(automateAccountDialog.moduleName))
            else if (outcome === "no_reply")
                d.showNotice(LogosNotice.Error, qsTr("%1 didn't answer, so this was taken back. Settings shows it until the module confirms that.")
                                                    .arg(automateAccountDialog.moduleName))
        }

        function decline() {
            if (shown.length > 0 && root.backend)
                root.backend.declineAutomateRequest(shown)
        }
    }

    Connections {
        target: root.backend
        ignoreUnknownSignals: true
        function onAutomateAnswered(request, outcome) { automatePrompt.answered(request, outcome) }
    }

    // A request waiting for the wallet to open is shown once it is.
    Connections {
        target: d
        function onIsWalletOpenChanged() { d.syncPrompts() }
    }

    ReceiveDepositDialog {
        id: receiveDepositDialog
        publicAccountModel: root.publicAccountModel
        onAccountChosen: (accountIdHex) => depositPrompt.answer(accountIdHex)
        onDeclined: depositPrompt.decline()
        // A request that came while it closed.
        onClosed: d.syncPrompts()
    }

    SelectAccountDialog {
        id: selectAccountDialog
        publicAccountModel: root.publicAccountModel
        onAccountsChosen: (accountIdsJson) => selectPrompt.answer(accountIdsJson)
        onDeclined: selectPrompt.decline()
        // A request that came while it closed.
        onClosed: d.syncPrompts()
    }

    AutomateAccountDialog {
        id: automateAccountDialog
        publicAccountModel: root.publicAccountModel
        grants: root.backend ? root.backend.automationGrants : []
        onAllowed: (expiresAt) => automatePrompt.allow(expiresAt)
        onDeclined: automatePrompt.decline()
        // A request that came while it closed.
        onClosed: d.syncPrompts()
    }

    SetLabelDialog {
        id: setLabelDialog

        onCheckAvailabilityRequested: (label) => {
            if (!root.backend) return
            logos.watch(root.backend.checkLabelAvailable(label),
                function(available) {
                    // The user may have kept typing while this round-trip was in
                    // flight — only apply the result if it still matches the
                    // current text, otherwise it's stale.
                    if (label === setLabelDialog.trimmedText) {
                        setLabelDialog.checkingAvailability = false
                        setLabelDialog.labelAvailable = available
                    }
                },
                function(error) {
                    console.warn("checkLabelAvailable failed:", error)
                    if (label === setLabelDialog.trimmedText) {
                        setLabelDialog.checkingAvailability = false
                        // Fail open — addLabel() itself still validates on submit.
                        setLabelDialog.labelAvailable = true
                    }
                })
        }

        onSaveRequested: (accountId, isPublic, label) => {
            if (!root.backend) {
                setLabelDialog.reportSaveError(qsTr("Wallet backend unavailable."))
                return
            }
            logos.watch(root.backend.addLabel(label, accountId, isPublic),
                function(errorMessage) {
                    // The dialog may have been reopened for a different account while
                    // this round-trip was in flight — only apply the result if it's
                    // still about the same account, otherwise it's stale.
                    if (setLabelDialog.accountId !== accountId || setLabelDialog.isPublic !== isPublic)
                        return
                    if (errorMessage)
                        setLabelDialog.reportSaveError(ffiErrors.format(errorMessage))
                    else
                        setLabelDialog.closeOnSaveSuccess()
                },
                function(error) {
                    if (setLabelDialog.accountId !== accountId || setLabelDialog.isPublic !== isPublic)
                        return
                    setLabelDialog.reportSaveError(error)
                })
        }
    }

    LogosToast {
        id: bottomNotice
        objectName: "lezNotice"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacing.large
        z: 10
        severity: d.noticeSeverity
        message: d.noticeMessage
        duration: 8000
        onDismissed: d.noticeMessage = ""
    }

    // ---- The LEZ app's frame: title, network chip, Wallet / Explorer -------

    // createNew()'s failure in words: the backend's error_code, or the sentence it sent.
    function createErrorText(result) {
        switch (result.error_code) {
        case "bad_channel": return qsTr("The deposit channel is 64 hex characters, or leave it empty.")
        case "too_many_wallets": return qsTr("Too many wallets next to %1. Move some away and try again.").arg(result.folder || "")
        default:            return result.error || qsTr("Failed to create wallet.")
        }
    }

    // The open wallet's network (the backend's networkKey), in words; "" with no wallet open.
    function networkNameOf(key) {
        switch (key) {
        case "testnet": return qsTr("Testnet")
        case "devnet":  return qsTr("Devnet")
        case "local":   return qsTr("Local")
        case "custom":  return qsTr("Custom")
        default:        return ""
        }
    }
    readonly property string networkKey: root.backend ? root.backend.networkKey : ""
    // ---- Tabs, by key. Unlocked: the app's six; on the way in: back to the wallet, or Explorer.
    property string currentTab: "wallet"
    // The header's chips: the network, then the wallet and the Explorer, which sync
    // separately (the wallet against the network, the Explorer through the local Blockchain
    // node). Beside the title, or under it when the header is too narrow for both.
    readonly property var explorerStatus: root.backend && root.backend.explorerSyncStatus
                                          ? root.backend.explorerSyncStatus : ({})
    readonly property int explorerSource: root.backend ? root.backend.explorerSource : 0
    // The network the Explorer reads (the open wallet's, else the last one used), in words.
    readonly property string explorerNetworkName: root.networkNameOf(root.backend ? root.backend.explorerNetworkKey : "")
    // The Explorer's status in words, for the chip and the Explorer's own status bar alike.
    readonly property var explorerWords: ExplorerStatus.describe(root.explorerStatus, root.explorerSource,
                                                                 root.backend ? root.backend.explorerChainHeight : 0,
                                                                 root.explorerNetworkName)

    component NetworkChip: LogosBadge {
        readonly property string name: root.networkNameOf(root.networkKey)
        Layout.alignment: Qt.AlignVCenter
        visible: d.appShown && name.length > 0
        text: name
        color: Theme.palette.accentOrange
        HoverHandler { id: networkChipHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: root.currentTab = "settings" }
        LogosToolTip {
            visible: networkChipHover.hovered
            delay: 400
            placement: LogosToolTip.Bottom
            text: root.backend ? root.backend.sequencerAddr : ""
        }
    }

    // A private send's proof keeps lez_core busy for minutes. It doesn't answer the height
    // poll meanwhile, which the backend reads as "can't reach the sequencer": not a fault. While
    // the proof runs, and for a short while after (the next poll clears it), no sync problem
    // shows and the wallet chip says Proving.
    property bool walletProving: false
    property bool proofGrace: false
    onWalletProvingChanged: {
        if (walletProving) proofGrace = true
        else proofGraceTimer.restart()
    }
    Timer {
        id: proofGraceTimer
        interval: 30000
        onTriggered: root.proofGrace = false
    }
    // The backend's syncProblem code, in words ("" for none).
    function syncProblemText(code) {
        if (!root.backend) return ""
        switch (code) {
        case 1: return qsTr("Can't reach the sequencer at %1. Balances may be out of date.").arg(root.backend.sequencerAddr)
        case 2: return qsTr("Sync stopped at block %1 of %2. The sequencer's blocks don't read as this wallet's LEZ version: check the network.")
                           .arg(root.backend.lastSyncedBlock).arg(root.backend.currentBlockHeight)
        default: return ""
        }
    }
    readonly property string syncProblemShown: root.proofGrace || !root.backend ? "" : root.syncProblemText(root.backend.syncProblem)

    component WalletChip: LogosBadge {
        id: walletChip
        readonly property bool problem: root.syncProblemShown.length > 0
        // A few blocks behind is normal between polls: only a real catch-up reads as syncing.
        readonly property bool syncing: root.backend !== null && root.backend.currentBlockHeight > 0
                                        && root.backend.currentBlockHeight - root.backend.lastSyncedBlock > 10
        readonly property int percent: root.backend && root.backend.currentBlockHeight > 0
            ? Math.min(99, Math.floor(100 * root.backend.lastSyncedBlock / root.backend.currentBlockHeight)) : 0
        Layout.alignment: Qt.AlignVCenter
        visible: d.appShown
        text: qsTr("Wallet") + " · " + (problem ? qsTr("Not syncing")
                                        : root.walletProving ? qsTr("Proving…")
                                        : syncing ? qsTr("Syncing %1%").arg(percent) : qsTr("Synced"))
        color: problem ? Theme.palette.error
             : root.walletProving || syncing ? Theme.palette.warning : Theme.palette.success
        HoverHandler { id: walletChipHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: root.currentTab = "balance" }
        LogosToolTip {
            visible: walletChipHover.hovered
            delay: 400
            placement: LogosToolTip.Bottom
            text: walletChip.problem ? root.syncProblemShown
                : root.walletProving ? qsTr("Making the proof for your private send. The wallet syncs again when it's done.")
                : qsTr("Scanned block %1 of %2").arg(root.backend ? root.backend.lastSyncedBlock : 0)
                                                .arg(root.backend ? root.backend.currentBlockHeight : 0)
        }
    }

    component ExplorerChip: LogosBadge {
        id: explorerChip
        readonly property var words: root.explorerWords
        Layout.alignment: Qt.AlignVCenter
        text: qsTr("Explorer") + " · " + explorerChip.words.chip
        color: explorerChip.words.tone === "error" ? Theme.palette.error
             : explorerChip.words.tone === "ok" ? Theme.palette.success : Theme.palette.warning
        HoverHandler { id: explorerChipHover; cursorShape: Qt.PointingHandCursor }
        TapHandler {
            onTapped: {
                if (explorerChip.words.nodeOffline) {
                    nodeOfflineDialog.open()
                } else {
                    root.currentTab = "explorer"
                }
            }
        }
        LogosToolTip {
            visible: explorerChipHover.hovered
            delay: 400
            placement: LogosToolTip.Bottom
            text: explorerChip.words.nodeOffline ? qsTr("The Blockchain node isn't answering. Click for help.")
                : root.explorerNetworkName.length > 0
                  ? qsTr("The Explorer reads %1 from %2.").arg(root.explorerNetworkName).arg(ExplorerStatus.sourceText(root.explorerSource))
                  : qsTr("The Explorer is waiting for the wallet's network.")
        }
    }

    // ---- The Explorer's calls ----------------------------------------------
    // The Explorer tab (ExplorerView) and its block in Settings take data and send signals;
    // every backend call and intent they need is made here, and the answers go back as data:
    //   page:          the shown Explorer page's data, { key, loaded, value, txs, txsLoaded },
    //                  for the page ExplorerView last asked for (pageDataWanted)
    //   settingsReply: how the last Settings save or cache delete went,
    //                  { text, isError, savedJson }
    // Nothing waits on the backend: a read is a void call, and its answer arrives as a signal
    // (Connections below), filed by the key it was asked with.
    QtObject {
        id: explorerStore

        property var page: ({})
        property var settingsReply: ({})
        // The page asked for last ({ key, type, param }), asked again when the source changes.
        property var asked: null
        // Each page request is numbered: an answer to an earlier request for the same page
        // (asked again while the first was out) is not filed over a later one.
        property int requests: 0
        // The JSON a save sent, for the form once it is saved.
        property string savingJson: ""

        // An answer counts only for the request still waited for.
        function put(requestKey, fields) {
            if (explorerStore.page.requestKey === requestKey)
                explorerStore.page = Object.assign({}, explorerStore.page, fields)
        }

        function load(page, quietly) {
            if (!root.backend || !page)
                return
            explorerStore.asked = page
            const requestKey = page.key + "#" + (++explorerStore.requests)
            // Asked again for the page shown: keep what it shows until the answer comes.
            if (!quietly || explorerStore.page.key !== page.key)
                explorerStore.page = { key: page.key, requestKey: requestKey, loaded: false, value: ({}), txs: [], txsLoaded: false }
            else
                explorerStore.page = Object.assign({}, explorerStore.page, { requestKey: requestKey })
            root.backend.explorerLoadPage(requestKey, page.type, String(page.param))
        }

        // explorerPageLoaded: part "value" (the page's map) or "txs" (an account's transactions).
        function pageLoaded(requestKey, part, value) {
            if (part === "txs")
                explorerStore.put(requestKey, { txsLoaded: true, txs: value || [] })
            else
                explorerStore.put(requestKey, { loaded: true, value: value || ({}) })
        }

        // The view numbers its searches and keeps only the answer to its latest.
        function search(ticket, query) {
            if (root.backend)
                root.backend.explorerSearch(ticket, query)
        }

        function loadMore() {
            if (root.backend)
                root.backend.explorerLoadMoreBlocks()  // void slot: the blocks arrive in the PROP
        }

        // Raise whoever can manage the node: the backend asks Basecamp (basecamp.apps.launch).
        function launchBlockchainApp() {
            if (root.backend)
                root.backend.askOpenBlockchainApp()
        }

        function reply(text, isError, savedJson) {
            explorerStore.settingsReply = { text: text, isError: isError, savedJson: savedJson || "" }
        }

        function saveSettings(json) {
            if (!root.backend)
                return
            explorerStore.savingJson = json
            explorerStore.reply(qsTr("Saving…"), false)
            root.backend.explorerApplyConfigJson(json)
        }

        function resetCache() {
            if (!root.backend)
                return
            explorerStore.reply(qsTr("Deleting cache…"), false)
            root.backend.explorerResetSequencerCache()
        }

        // explorerSettingsAnswered, in words; a config that was written goes back to the form.
        function settingsAnswered(action, code, detail) {
            const r = ExplorerStatus.settingsReplyText(action, code, detail)
            const written = action === "save" && (code === "started" || code === "saved" || code === "start_failed")
            explorerStore.reply(r.text, r.isError, written ? explorerStore.savingJson : "")
        }
    }
    // The source changed (another network, or a channel set): the page shown is asked for again,
    // from the new source. The backend drops answers from the old one.
    readonly property string explorerSourceKey: root.backend
        ? root.backend.explorerNetworkKey + "|" + root.backend.explorerSource + "|" + root.backend.explorerChannelId : ""
    onExplorerSourceKeyChanged: if (explorerStore.asked) explorerStore.load(explorerStore.asked, false)
    Connections {
        target: root.backend
        ignoreUnknownSignals: true
        function onExplorerPageLoaded(key, part, value) { explorerStore.pageLoaded(key, part, value) }
        function onExplorerSearchAnswered(ticket, query, results) {
            const view = explorerLoader.item as ExplorerView
            if (view)
                view.searchAnswered(ticket, query, results)
        }
        function onExplorerSettingsAnswered(action, code, detail) { explorerStore.settingsAnswered(action, code, detail) }
    }

    NodeOfflineDialog {
        id: nodeOfflineDialog
        nodeUrl: root.explorerStatus.nodeUrl || ""
        onOpenBlockchainAppRequested: explorerStore.launchBlockchainApp()
    }

    signal tabReselected(string key)
    readonly property var tabKeys: d.appShown
        ? ["balance", "send", "bridge", "explorer", "settings"]
        : ["wallet", "explorer"]
    readonly property var tabTitles: ({ balance: qsTr("Accounts"), send: qsTr("Send"), bridge: qsTr("Bridge"),
                                        explorer: qsTr("Explorer"),
                                        settings: qsTr("Settings"), wallet: qsTr("Wallet") })
    // A tab that isn't on the bar any more (the wallet opened or closed) falls back to the first.
    onTabKeysChanged: if (tabKeys.indexOf(currentTab) < 0) currentTab = tabKeys[0]
    onCurrentTabChanged: if (currentTab === "explorer") explorerLoader.active = true

    // The Explorer, at a page: it loads on its first visit.
    function showInExplorer(open) {
        root.currentTab = "explorer"
        explorerLoader.active = true
        Qt.callLater(function () { if (explorerLoader.item) open(explorerLoader.item) })
    }

    // The frame belongs to the app, not to the way in: the welcome, unlock and setup screens,
    // and the recovery phrase of a wallet just made, stay full screen (their card offers the
    // Explorer instead).
    readonly property bool frameShown: d.appShown || currentTab === "explorer"

    ColumnLayout {
        id: frameHeader
        visible: root.frameShown
        height: visible ? implicitHeight : 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: Theme.pageMargin(root.width)
        anchors.rightMargin: Theme.pageMargin(root.width)
        anchors.topMargin: Theme.spacing.large
        spacing: Theme.spacing.medium

        // Title row as in the other wallet apps: the name and its help, a line under it, and the
        // chips at the end; under it, wrapping, when the subtitle would no longer fit beside them.
        LogosItemLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing.small
            minimumContentWidth: appSubtitle.implicitWidth

            ColumnLayout {
                spacing: Theme.spacing.tiny
                RowLayout {
                    spacing: Theme.spacing.small
                    LogosText {
                        objectName: "lezAppTitle"
                        text: qsTr("LEZ")
                        color: Theme.palette.text
                        font.pixelSize: Theme.typography.titleText
                        font.weight: Theme.typography.weightBold
                    }
                    LogosInfoButton {
                        objectName: "lezAppHelp"
                        title: qsTr("LEZ")
                        Accessible.name: qsTr("Help: LEZ")
                        text: qsTr("Your wallet on the Logos Execution Zone and an explorer for it. "
                                   + "Public accounts are visible on chain; private ones are known only "
                                   + "to you, and transfers between them are proved on this computer. "
                                   + "The Explorer needs no wallet: it reads the chain from your node.")
                    }
                    Item { Layout.fillWidth: true }
                }
                LogosText {
                    id: appSubtitle
                    objectName: "lezAppSubtitle"
                    Layout.fillWidth: true
                    text: qsTr("Your LEZ accounts, transfers and the chain.")
                    wrapMode: Text.WordWrap
                    color: Theme.palette.textSecondary
                    font.pixelSize: Theme.typography.secondaryText
                }
            }

            meta: [
                NetworkChip { objectName: "lezNetworkChip" },
                WalletChip { objectName: "lezWalletChip" },
                ExplorerChip { objectName: "lezExplorerChip" }
            ]
        }

        LogosTabBar {
            id: appTabs
            objectName: "lezAppTabs"
            Layout.fillWidth: true
            currentIndex: Math.max(0, root.tabKeys.indexOf(root.currentTab))
            Repeater {
                model: root.tabKeys
                LogosTabButton {
                    required property string modelData
                    objectName: "lezTab_" + modelData
                    text: root.tabTitles[modelData]
                    // At least its label's width; on a narrow window the bar scrolls sideways.
                    width: Math.max(implicitWidth + Theme.spacing.large,
                                    appTabs.availableWidth / Math.max(1, root.tabKeys.length))
                    // Clicking the tab you're on goes to its start (an account's page back to
                    // the list), as a tab does in the other wallets.
                    onClicked: {
                        if (root.currentTab === modelData) root.tabReselected(modelData)
                        root.currentTab = modelData
                    }
                }
            }
        }
    }

    // The Explorer tab: works with no wallet open; loaded on its first visit.
    Loader {
        id: explorerLoader
        objectName: "lezExplorerLoader"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: frameHeader.bottom
        anchors.bottom: parent.bottom
        visible: root.currentTab === "explorer"
        active: false
        sourceComponent: ExplorerView {
            recentBlocks: root.backend ? root.backend.explorerRecentBlocks : []
            chainHeight: root.backend ? root.backend.explorerChainHeight : 0
            connectionStatus: root.explorerWords.readable ? "Connected" : ""
            status: root.explorerWords
            sourceLine: root.explorerNetworkName.length > 0
                        ? root.explorerNetworkName + " · " + ExplorerStatus.sourceText(root.explorerSource)
                        : ExplorerStatus.sourceText(root.explorerSource)
            pageData: explorerStore.page
            onPageDataWanted: (page, quietly) => explorerStore.load(page, quietly)
            onSearchRequested: (ticket, query) => explorerStore.search(ticket, query)
            onLoadMoreRequested: explorerStore.loadMore()
            onOpenBlockchainAppRequested: explorerStore.launchBlockchainApp()
        }
    }

    StackView {
        id: stackView
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: root.frameShown ? frameHeader.bottom : parent.top
        anchors.topMargin: root.frameShown ? Theme.spacing.small : 0
        anchors.bottom: parent.bottom
        visible: root.currentTab !== "explorer"

        Component {
            id: loadingView
            LoadingView {}
        }

        Component {
            id: onboardingView
            OnboardingView {
                id: onboarding

                devnetUrl: root.backend ? root.backend.devnetUrl : ""
                testnetUrl: root.backend ? root.backend.testnetUrl : ""
                localhostUrl: root.backend ? root.backend.localhostUrl : ""
                // A saved wallet: the home screen asks for its password; "I already have a
                // wallet" starts from its paths.
                savedWallet: d.needsPassword
                savedConfigPath: root.backend ? root.backend.configPath : ""
                savedStoragePath: root.backend ? root.backend.storagePath : ""

                onUnlockWallet: function(password) {
                    if (!root.backend) return
                    onboarding.unlockBusy = true
                    // "" on success, the reason otherwise; a wrong password stays on the home screen.
                    logos.watch(root.backend.unlockSaved(password),
                        function(errorMessage) {
                            onboarding.unlockBusy = false
                            if (errorMessage) onboarding.unlockFailed(errorMessage)
                            else d.updateStack(d.isWalletOpen)
                        },
                        function(error) {
                            onboarding.unlockBusy = false
                            onboarding.unlockFailed(qsTr("Error opening wallet: %1").arg(error))
                        }
                    )
                }
                onExploreRequested: root.showInExplorer(function (ex) { ex.goHome() })
                onDefaultPathsWanted: {
                    if (!root.backend) return
                    logos.watch(root.backend.defaultWalletFiles(),
                        function(files) {
                            if (files && files.length === 2) onboarding.offerDefaultPaths(files[0], files[1])
                        },
                        function(error) {})
                }

                onCreateWallet: function(password, sequencerUrl, depositChannelId) {
                    if (!root.backend) return
                    onboarding.createError = ""
                    onboarding.busyMessage = qsTr("Creating your wallet…")
                    onboarding.busy = true
                    logos.watch(root.backend.createNew(password, sequencerUrl, depositChannelId),
                        function(raw) {
                            onboarding.busy = false
                            var result = {}
                            try {
                                result = JSON.parse(raw)
                            } catch (e) {
                                onboarding.createError = qsTr("Unexpected response while creating wallet.")
                                d.updateStack(d.isWalletOpen)
                                return
                            }
                            if (!result.success) {
                                onboarding.createError = root.createErrorText(result)
                                d.updateStack(d.isWalletOpen)
                                return
                            }
                            onboarding.showRecoveryPhrase(result.mnemonic || "")
                        },
                        function(error) {
                            onboarding.busy = false
                            onboarding.createError = qsTr("Error creating wallet: %1").arg(error)
                            d.updateStack(d.isWalletOpen)
                        }
                    )
                }

                onOpenWallet: function(configPath, storagePath, password) {
                    if (!root.backend) return
                    onboarding.openError = ""
                    onboarding.busyMessage = qsTr("Opening your wallet…")
                    onboarding.busy = true
                    // Empty string on success, human-readable message otherwise.
                    logos.watch(root.backend.openExisting(configPath, storagePath, password),
                        function(errorMessage) {
                            onboarding.busy = false
                            if (errorMessage)
                                onboarding.openError = errorMessage
                            else
                                d.updateStack(d.isWalletOpen)
                        },
                        function(error) {
                            onboarding.busy = false
                            onboarding.openError = qsTr("Error opening wallet: %1").arg(error)
                        }
                    )
                }

                onMnemonicAcknowledged: d.updateStack(d.isWalletOpen)
            }
        }

        Component {
            id: mainView
            AppView {
                id: appView
                estimatesFees: true
                onFeeEstimateRequested: (ticket, slotName, slotArgs, feeParamsJson) =>
                    estimator.run(slotName, slotArgs, feeParamsJson,
                                  function (result) { appView.feeEstimated(ticket, result) })
                page: root.currentTab
                networkKey: root.networkKey
                networkName: root.networkNameOf(root.networkKey)
                storagePath: root.backend ? root.backend.storagePath : ""
                accountModel: root.accountModel
                publicAccountModel: root.publicAccountModel
                privateAccountModel: root.privateAccountModel
                lastSyncedBlock: root.backend ? root.backend.lastSyncedBlock : 0
                currentBlockHeight: root.backend ? root.backend.currentBlockHeight : 0
                onTabRequested: (key) => root.currentTab = key
                Connections {
                    target: root
                    function onTabReselected(key) { if (key === "balance") appView.openAccountId = "" }
                }
                onViewTxInExplorerRequested: (txHash) => root.showInExplorer(function (ex) { ex.navigateTx(txHash) })
                onViewAccountInExplorerRequested: (id) => root.showInExplorer(function (ex) { ex.navigateAccount(id) })
                sequencerAddr: root.backend ? root.backend.sequencerAddr : ""
                channelId: root.backend ? root.backend.depositChannelId : ""
                channelSaveError: d.channelSaveError
                channelSaved: d.channelSaved
                onDepositChannelSaveRequested: (channelIdHex) => {
                    if (!root.backend) return
                    d.channelSaveError = ""
                    d.channelSaved = false
                    logos.watch(root.backend.setDepositChannel(channelIdHex),
                        function (code) {
                            d.channelSaved = code === ""
                            d.channelSaveError = code === "" ? ""
                                : code === "bad_channel" ? qsTr("A channel ID is 64 hex characters.")
                                : code === "preset" ? qsTr("This network's channel comes with the app.")
                                : qsTr("Open a wallet first.")
                        },
                        function (error) { d.channelSaveError = qsTr("Error: %1").arg(error) })
                }
                accountInfo: accountInfoStore.entries
                explorerIndexerUrl: root.backend ? root.backend.explorerIndexerUrl : ""
                explorerChannelId: root.backend ? root.backend.explorerChannelId : ""
                explorerConfigText: root.backend ? root.backend.explorerConfigText : ""
                explorerDefaultConfig: root.backend ? root.backend.explorerDefaultConfig : ""
                explorerSettingsReply: explorerStore.settingsReply
                onExplorerSaveRequested: (json) => explorerStore.saveSettings(json)
                onExplorerResetCacheRequested: explorerStore.resetCache()
                automationGrants: root.backend ? root.backend.automationGrants : []
                automationProblem: root.backend ? root.backend.automationProblem : ""
                onRevokeAutomationRequested: (id) => { if (root.backend) root.backend.revokeAutomation(id) }
                onDismissAutomationRequested: (id) => { if (root.backend) root.backend.dismissAutomation(id) }
                bridgeInNote: bridgeIn.note
                bridgeInNoteIsError: bridgeIn.noteIsError
                onAccountInfoWanted: (accountIdHex) => accountInfoStore.want(accountIdHex)
                onBridgeInRequested: (accountIdHex, label) => bridgeIn.request(accountIdHex, label)
                receiveAddressAnswer: root.receiveAddressAnswer
                onReceiveAddressRequested: { if (root.backend) root.backend.askReceiveAddress() }
                syncProblem: root.syncProblemShown

                creatingPublicAccount: d.creatingPublicAccount
                creatingPrivateAccount: d.creatingPrivateAccount
                onCreatePublicAccountRequested: {
                    if (!root.backend) { console.warn("root.backend is null"); return }
                    if (d.creatingPublicAccount) return
                    d.publicCountAtCreate = d.countOf(root.publicAccountModel)
                    d.publicCreateTicks = 0
                    d.creatingPublicAccount = true
                    // accountModel updates via NOTIFY when the backend's refreshAccounts()
                    // runs after creation.
                    logos.watch(root.backend.createAccountPublic(),
                        function(accountId) { if (!accountId) d.createFailed(true, "") },
                        function(error) { d.createFailed(true, error) })
                }
                onCreatePrivateAccountRequested: {
                    if (!root.backend) { console.warn("root.backend is null"); return }
                    if (d.creatingPrivateAccount) return
                    d.privateCountAtCreate = d.countOf(root.privateAccountModel)
                    d.privateCreateTicks = 0
                    d.creatingPrivateAccount = true
                    logos.watch(root.backend.createAccountPrivate(),
                        function(accountId) { if (!accountId) d.createFailed(false, "") },
                        function(error) { d.createFailed(false, error) })
                }
                onFetchBalancesRequested: {
                    if (!root.backend) { console.warn("root.backend is null"); return }
                    root.backend.refreshBalances()  // void slot, fire-and-forget
                }
                onTransferPublicRequested: (fromId, toAddress, amount) =>
                    sendFlow.begin(appView, "transferPublic", [fromId, toAddress, amount], false)
                onTransferPrivateRequested: (fromId, toKeysJsonOrAddress, amount) =>
                    sendFlow.begin(appView, "transferPrivate", [fromId, toKeysJsonOrAddress, amount], true)
                onTransferPrivateOwnedRequested: (fromId, toAccountId, amount) =>
                    sendFlow.begin(appView, "transferPrivateOwned", [fromId, toAccountId, amount], true)
                onTransferShieldedRequested: (fromId, toKeysJsonOrAddress, amount) =>
                    sendFlow.begin(appView, "transferShielded", [fromId, toKeysJsonOrAddress, amount], true)
                onTransferShieldedOwnedRequested: (fromId, toAccountId, amount) =>
                    sendFlow.begin(appView, "transferShieldedOwned", [fromId, toAccountId, amount], true)
                onTransferDeshieldedRequested: (fromId, toAccountId, amount) =>
                    sendFlow.begin(appView, "transferDeshielded", [fromId, toAccountId, amount], true)
                onBridgeWithdrawRequested: (fromId, bedrockAccountPkHex, amount) =>
                    sendFlow.begin(appView, "bridgeWithdraw", [fromId, bedrockAccountPkHex, amount], false)
                onLabelRequested: (accountId, isPublic) => {
                    setLabelDialog.accountId = accountId
                    setLabelDialog.isPublic = isPublic
                    setLabelDialog.open()
                }
            }
        }
    }

    // Clears a New account's Creating… once the account is in its list (see d.creatingPublicAccount),
    // or says so when it hasn't shown up in two minutes.
    Timer {
        interval: 1000
        repeat: true
        running: d.creatingPublicAccount || d.creatingPrivateAccount
        onTriggered: {
            if (d.creatingPublicAccount) {
                d.publicCreateTicks += 1
                if (d.countOf(root.publicAccountModel) > d.publicCountAtCreate) {
                    d.creatingPublicAccount = false
                } else if (d.publicCreateTicks >= d.createTimeoutTicks) {
                    d.creatingPublicAccount = false
                    d.showNotice(LogosNotice.Warning, qsTr("The new public account hasn't appeared after two minutes."))
                }
            }
            if (d.creatingPrivateAccount) {
                d.privateCreateTicks += 1
                if (d.countOf(root.privateAccountModel) > d.privateCountAtCreate) {
                    d.creatingPrivateAccount = false
                } else if (d.privateCreateTicks >= d.createTimeoutTicks) {
                    d.creatingPrivateAccount = false
                    d.showNotice(LogosNotice.Warning, qsTr("The new private account hasn't appeared after two minutes."))
                }
            }
        }
    }
}
