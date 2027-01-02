import QtQml

// Shows another app's requests of one intent in their dialog, a RequestDialog. The backend holds
// the request (one at a time: a newer one replaces the one waiting) and answers it; the person
// decides in the dialog. A request that arrives before the app is shown waits until it is. Each
// prompt defines present(), decline() and fill().
QtObject {
    id: root

    property var dialog: null
    // The request waiting in the backend, "" when none, and the asking app.
    property string request: ""
    property string requester: ""
    // Nothing can be shown now: no wallet on screen, or a request's dialog is up, this one's included.
    property bool blocked: false

    // Asks the backend whether `request` may be shown: done("") to show it, else done(code).
    function present(request, done, failed) {}
    // Tells the backend that the person closed the dialog for `request`.
    function decline(request) {}
    // Puts the request waiting in the dialog, dropping what was there for an older one.
    function fill() {}
    // A newer request takes an open dialog over at once; else the dialog closes and opens again
    // for it, once it has been presented.
    property bool takesOver: true

    // The backend answered it itself, for `code`: say why, if the person should know.
    signal refused(string code, string requester)

    // The request the dialog answers.
    property string shown: ""
    // The request the backend is asked about before the dialog opens for it.
    property string presenting: ""

    onRequestChanged: root.sync()
    onBlockedChanged: if (!root.blocked) root.sync()

    function sync() {
        // Up from open() on, sliding in included, until it starts to close.
        const showing = root.dialog.visible && !root.dialog.closing
        if (root.request.length === 0) {
            // Answered, replaced and gone, expired, given up on by intents_module, or the app closes.
            if (showing)
                root.dialog.finish()     // closes without declining
            root.shown = ""
            return
        }
        if (showing) {
            if (root.shown === root.request) return
            if (root.takesOver) {
                root.shown = root.request
                root.fill()
            } else {
                root.dialog.finish()
            }
            return
        }
        // Closing: shown once it has closed and nothing is blocked, after its decline went out.
        if (root.dialog.visible || root.blocked || root.presenting === root.request)
            return
        const asked = root.request
        const asker = root.requester
        root.presenting = asked
        root.present(asked, function (code) {
            if (root.presenting === asked) root.presenting = ""
            if (code !== "") {
                root.refused(code, asker)
                return
            }
            if (asked !== root.request || root.dialog.visible || root.blocked) return
            root.shown = asked
            root.fill()
            root.dialog.open()
        }, function (error) {
            if (root.presenting === asked) root.presenting = ""
            console.warn("presenting a request failed:", error)
        })
    }

    // Sends the person's answer with `send(request, done, failed)`. done(""): it went out. Any
    // other code goes through `words`, to what the dialog says; "" when the request is gone, as
    // sync() then closes the dialog or shows the next one.
    function answer(send, words) {
        const asked = root.shown
        send(asked, function (code) {
            if (asked !== root.shown) return
            const problem = code === "" ? "" : words(code)
            if (code === "") root.dialog.finish()
            else if (problem.length > 0) root.dialog.fail(problem)
        }, function (error) {
            if (asked === root.shown) root.dialog.fail(qsTr("Error: %1").arg(error))
        })
    }

    function declineShown() {
        if (root.shown.length > 0) root.decline(root.shown)
    }
}
