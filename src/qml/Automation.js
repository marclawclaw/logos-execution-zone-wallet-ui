// How a grant of automatic signing reads: on the sheet that gives it, on its account, in Settings
// and in the notices. A grant is one of LEZWalletBackend.rep's automationGrants.
//
// Not `.pragma library`, as Units.js isn't one.
.import "AccountOrder.js" as AccountOrder

function dateOf(secs) {
    return Qt.formatDate(new Date(secs * 1000), "d MMMM yyyy")
}

// The steps in the requester's names: "register_deposit_key_image" reads "register deposit key image".
function steps(instructions) {
    return instructions.map(function (name) { return name.replace(/_/g, " ") }).join(", ")
}

// The grants that make an account hot. One taken back counts until its module has confirmed it.
function hot(grants, accountId) {
    return grants.filter(function (g) { return g.account === accountId && g.state !== "ended" })
}

function accountOf(grant) {
    return AccountOrder.displayName(grant.name, grant.account)
}

function when(grant) {
    if (grant.state === "revoking") return qsTr("revoked, but not confirmed yet")
    if (grant.state === "ended") return qsTr("ended on %1").arg(dateOf(grant.expiresAt))
    return grant.expiresAt > 0 ? qsTr("until %1").arg(dateOf(grant.expiresAt)) : qsTr("no end date")
}

// "zxmr_module, until 2 April 2027", one after the other.
function summary(grants) {
    return grants.map(function (g) { return qsTr("%1, %2").arg(g.module).arg(when(g)) }).join("; ")
}
