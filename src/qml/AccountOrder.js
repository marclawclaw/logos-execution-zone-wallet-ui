// Which accounts a list shows, and in what order: the Accounts tab and the Choose an account
// dialog, each over its own list. The wallet's models keep their order, which the Send and Bridge
// pickers show.
//
// The accounts the person named come first, by name: they are the ones a person looks for, and a
// wallet can hold dozens of others.
//
// A row is { accountId (hex), name, balance (a lepta string, "" while unknown) }. A query is
// { text, sort (a key of _sorts), hideEmpty }.
//
// Not `.pragma library`, as Units.js isn't one.
.import "Base58.js" as Base58
.import "Format.js" as Format
.import "Units.js" as Units

// The query of a list with no filter and the wallet's own order.
var EVERYTHING = { text: "", sort: "wallet", hideEmpty: false }

// Each compares two of ranks()'s entries; a tie keeps the wallet's order.
var _sorts = {
    name: function (a, b) {
        if (!a.named || !b.named) return (a.named ? 0 : 1) - (b.named ? 0 : 1)
        return a.name.toLowerCase().localeCompare(b.name.toLowerCase())
    },
    wallet: function () { return 0 },
    balance: function (a, b) {
        // Units.compareLepta reads "" as 0, but here it is a balance not known yet.
        if (!a.balance || !b.balance) return (a.balance ? 0 : 1) - (b.balance ? 0 : 1)
        return Units.compareLepta(b.balance, a.balance)
    }
}

// Each address is encoded once: a list ranks its rows again at every balance that arrives.
var _addresses = {}
function _address(accountId) {
    return _addresses[accountId] || (_addresses[accountId] = Base58.encode(accountId))
}

// An account's name as shown: its own, or the head of its address.
function displayName(name, accountId) {
    return name || qsTr("Account %1").arg(Format.shortenHead(_address(accountId)))
}

function isFiltering(query) {
    return query.text.trim().length > 0 || query.hideEmpty
}

// The hex id is never shown, so a short text in the middle of one would match by surprise.
function _matches(entry, text) {
    return text.length === 0
        || entry.name.toLowerCase().indexOf(text) >= 0
        || _address(entry.accountId).toLowerCase().indexOf(text) >= 0
        || entry.accountId.toLowerCase().indexOf(text) === 0
}

// Each shown account's position, by account id. An account the query filters out has none;
// those in alwaysShown (account ids) are never filtered out.
function ranks(rows, query, alwaysShown) {
    var text = query.text.trim().toLowerCase()
    var shown = []
    for (var i = 0; i < rows.length; ++i) {
        var entry = { index: i, accountId: rows[i].accountId, balance: rows[i].balance,
                      named: !!rows[i].name,
                      name: displayName(rows[i].name, rows[i].accountId) }
        var empty = entry.balance && Units.compareLepta(entry.balance, "0") === 0
        if ((alwaysShown || []).indexOf(entry.accountId) >= 0
                || (_matches(entry, text) && !(query.hideEmpty && empty)))
            shown.push(entry)
    }
    shown.sort(function (a, b) { return _sorts[query.sort](a, b) || a.index - b.index })
    var positions = {}
    shown.forEach(function (entry, position) { positions[entry.accountId] = position })
    return positions
}
